#include "process.h"

#include <fstream>
#include <sstream>

#include "json.h"

namespace process {
namespace {


bool isFile(const std::wstring& path);

}  // namespace

std::wstring widen(const std::string& s) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(length, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), length);
    return out;
}

std::wstring environment(const wchar_t* name) {
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (size == 0) return {};
    std::wstring value(size, L'\0');
    value.resize(GetEnvironmentVariableW(name, value.data(), size));
    return value;
}

namespace {

bool isFile(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// The program the user picked in Settings, if any.
std::wstring chosenCommand(const std::wstring& name) {
    std::wstring folder = environment(L"T3N_DATA_DIR");
    if (folder.empty()) folder = environment(L"APPDATA") + L"\\T3Native";
    std::ifstream file(folder + L"\\settings.json", std::ios::binary);
    std::stringstream content;
    content << file.rdbuf();
    const json::Value settings = json::parse(content.str());
    if (name == L"claude") return widen(settings["claudeCommand"].str());
    if (name == L"codex") return widen(settings["codexCommand"].str());
    if (name == L"opencode") return widen(settings["opencodeCommand"].str());
    if (name == L"agy") return widen(settings["antigravityCommand"].str());
    return {};
}

}  // namespace

// Looks through PATH, then the usual install folders, for name.exe or name.cmd.
// A program the user picked in Settings wins.
std::wstring find(const std::wstring& name) {
    if (const std::wstring chosen = chosenCommand(name); !chosen.empty() && isFile(chosen))
        return chosen;
    std::wstring folders = environment(L"PATH");
    folders += L';' + environment(L"USERPROFILE") + L"\\.local\\bin";
    folders += L';' + environment(L"APPDATA") + L"\\npm";
    folders += L';' + environment(L"LOCALAPPDATA") + L"\\agy\\bin";  // Antigravity.

    size_t start = 0;
    while (start <= folders.size()) {
        size_t end = folders.find(L';', start);
        if (end == std::wstring::npos) end = folders.size();
        std::wstring folder = folders.substr(start, end - start);
        start = end + 1;
        std::erase(folder, L'"');
        // Relative entries would let the current folder decide what runs.
        if (folder.size() < 3 || folder[1] != L':') continue;
        for (const wchar_t* extension : {L".exe", L".cmd"}) {
            const std::wstring path = folder + L'\\' + name + extension;
            if (isFile(path)) return path;
        }
    }
    return {};
}

std::wstring quote(const std::string& argument) {
    const std::wstring in = widen(argument);
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : in) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

std::optional<Child> start(const std::wstring& program, const std::wstring& arguments,
                           bool capture, const std::wstring& folder) {
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    Child child;
    HANDLE inputRead = nullptr;
    HANDLE outputWrite = nullptr;
    if (!CreatePipe(&inputRead, &child.input, &inherit, 1 << 20)) return std::nullopt;
    SetHandleInformation(child.input, HANDLE_FLAG_INHERIT, 0);
    if (capture) {
        if (CreatePipe(&child.output, &outputWrite, &inherit, 1 << 16))
            SetHandleInformation(child.output, HANDLE_FLAG_INHERIT, 0);
    } else {
        outputWrite = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &inherit, OPEN_EXISTING,
                                  0, nullptr);
    }

    // .cmd shims (npm installs) need cmd.exe.
    std::wstring application = program;
    std::wstring command = L'"' + program + L"\" " + arguments;
    if (program.ends_with(L".cmd")) {
        application = environment(L"ComSpec");
        command = L"cmd.exe /d /s /c \"" + command + L'"';
    }

    // Pass down only these two handles, never the server's sockets.
    HANDLE handles[] = {inputRead, outputWrite};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::string storage(size, '\0');
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    InitializeProcThreadAttributeList(attributes, 1, 0, &size);
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                              sizeof(handles), nullptr, nullptr);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = inputRead;
    startup.StartupInfo.hStdOutput = outputWrite;
    startup.StartupInfo.hStdError = outputWrite;
    startup.lpAttributeList = attributes;

    // Account checks run from the home folder, so no project's local settings apply.
    const std::wstring home = folder.empty() ? environment(L"USERPROFILE") : folder;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(
        application.c_str(), command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
        home.empty() ? nullptr : home.c_str(), &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(attributes);
    CloseHandle(inputRead);
    if (outputWrite) CloseHandle(outputWrite);
    if (!created) {
        child.close();
        return std::nullopt;
    }

    child.job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(child.job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(child.job, process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    child.process = process.hProcess;
    return child;
}

std::optional<Result> run(const std::wstring& program, const std::wstring& arguments,
                          DWORD timeoutMs, const std::wstring& folder) {
    auto child = start(program, arguments, true, folder);
    if (!child) return std::nullopt;

    Result result{1, {}};
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        const bool exited = WaitForSingleObject(child->process, 10) == WAIT_OBJECT_0;
        DWORD available = 0;
        while (PeekNamedPipe(child->output, nullptr, 0, nullptr, &available, nullptr) && available) {
            char buffer[4096];
            DWORD read = 0;
            if (!ReadFile(child->output, buffer, sizeof(buffer), &read, nullptr) || !read) break;
            if (result.output.size() < (1 << 20)) result.output.append(buffer, read);
        }
        if (exited) break;
        if (GetTickCount64() > deadline) {
            child->close();  // Kills the process tree.
            return std::nullopt;
        }
    }
    GetExitCodeProcess(child->process, &result.exitCode);
    child->close();
    return result;
}

}  // namespace process
