// Claude Code keeps a small status file for every running session. Messages are typed into the
// session's console, exactly as if you had typed them there, by a short-lived helper process
// (a process can only be attached to one console, and the backend keeps its own).

#include "live.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

#include "library.h"
#include "voice.h"

namespace live {
namespace {

namespace fs = std::filesystem;
using json::Value;

struct Session {
    unsigned long pid = 0;
    std::string id, name, cwd, status, waitingFor, entrypoint;
    long long started = 0;  // When the process began this session, ms since 1970.
};

fs::path claudeFolder() {
    wchar_t value[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", value, MAX_PATH);
    if (length > 0 && length < MAX_PATH) return value;
    length = GetEnvironmentVariableW(L"USERPROFILE", value, MAX_PATH);
    return length > 0 && length < MAX_PATH ? fs::path(value) / ".claude" : fs::path();
}

// The status file may outlive its process, and Windows reuses process ids.
bool alive(unsigned long pid, const std::string& started) {
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    FILETIME created{}, ended{}, kernel{}, user{};
    DWORD code = 0;
    const bool ok = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE &&
                    GetProcessTimes(process, &created, &ended, &kernel, &user);
    CloseHandle(process);
    if (!ok || started.empty()) return ok;
    const auto time = (static_cast<unsigned long long>(created.dwHighDateTime) << 32) |
                      created.dwLowDateTime;
    return std::to_string(time) == started;
}

bool ownVoice(const std::string& cwd) {
    const std::u8string folder = fs::path(voice::folder()).u8string();
    return _stricmp(cwd.c_str(), reinterpret_cast<const char*>(folder.c_str())) == 0;
}

std::vector<Session> scan() {
    std::vector<Session> found;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(claudeFolder() / "sessions", error)) {
        if (entry.path().extension() != ".json") continue;
        std::ifstream file(entry.path(), std::ios::binary);
        std::string text{std::istreambuf_iterator<char>(file), {}};
        const Value data = json::parse(text);
        if (data["kind"].str() != "interactive") continue;
        if (data["entrypoint"].str().starts_with("sdk")) continue;  // Headless, such as our own runs.
        Session s;
        s.pid = static_cast<unsigned long>(data["pid"].integer());
        s.id = data["sessionId"].str();
        s.name = data["name"].str();
        s.cwd = data["cwd"].str();
        if (ownVoice(s.cwd)) continue;  // The hidden session that takes dictation.
        s.status = data["status"].str();
        s.waitingFor = data["waitingFor"].str();
        s.entrypoint = data["entrypoint"].str();
        s.started = data["startedAt"].integer();
        if (s.pid && !s.id.empty() && alive(s.pid, data["procStart"].str()))
            found.push_back(std::move(s));
    }
    return found;
}

// The session's conversation file, once it has one.
std::string fileOf(const std::string& id) {
    static std::mutex lock;
    static std::map<std::string, std::string> files;
    std::string file;
    {
        const std::lock_guard guard(lock);
        std::string& known = files[id];
        if (known.empty()) known = library::locate("claude", id);
        file = known;
    }
    return file;
}

// When it was last written, so the app knows to read it again.
long long written(const std::string& file) {
    if (file.empty()) return 0;
    std::error_code error;
    const auto size = fs::file_size(
        fs::path(std::u8string(reinterpret_cast<const char8_t*>(file.data()), file.size())), error);
    return error ? 0 : static_cast<long long>(size);  // It only grows.
}

std::optional<Session> find(const std::string& id) {
    for (Session& s : scan())
        if (s.id == id) return std::move(s);
    return std::nullopt;
}

// Runs this program again as the helper, with input on its stdin. True when it succeeded; what it
// printed goes to output when given.
bool runHelper(const wchar_t* mode, unsigned long pid, const std::string& input,
               std::string* output = nullptr) {
    wchar_t self[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, self, MAX_PATH)) return false;
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 1 << 20)) return false;
    SetHandleInformation(write, HANDLE_FLAG_INHERIT, 0);
    DWORD sent = 0;
    WriteFile(write, input.data(), static_cast<DWORD>(input.size()), &sent, nullptr);
    CloseHandle(write);

    HANDLE outRead = nullptr, outWrite = nullptr;
    if (output) {
        if (!CreatePipe(&outRead, &outWrite, &inherit, 1 << 20)) return CloseHandle(read), false;
        SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    }
    std::wstring command =
        L"\"" + std::wstring(self) + L"\" --backend " + mode + L" " + std::to_wstring(pid);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = read;
    startup.hStdOutput = outWrite;
    PROCESS_INFORMATION process{};
    const bool started = CreateProcessW(self, command.data(), nullptr, nullptr, TRUE,
                                        DETACHED_PROCESS, nullptr, nullptr, &startup, &process);
    CloseHandle(read);
    if (outWrite) CloseHandle(outWrite);
    if (!started) return outRead ? CloseHandle(outRead), false : false;
    DWORD code = 1;
    if (WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0)
        GetExitCodeProcess(process.hProcess, &code);
    else
        TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (outRead) {  // The pipe holds far more than a screen, so the helper never waited for us.
        char buffer[4096];
        for (DWORD got = 0; ReadFile(outRead, buffer, sizeof(buffer), &got, nullptr) && got;)
            output->append(buffer, got);
        CloseHandle(outRead);
    }
    return code == 0;
}

Value failure(const char* why) {
    Value result = Value::object();
    result.set("error", why);
    return result;
}

std::wstring widen(const std::string& s) {
    std::wstring wide(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0),
                      L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), wide.data(),
                        static_cast<int>(wide.size()));
    return wide;
}

// Puts characters into a console's input, as key presses.
bool press(HANDLE console, const std::wstring& keys) {
    std::vector<INPUT_RECORD> records;
    records.reserve(keys.size() * 2);
    for (const wchar_t c : keys) {
        INPUT_RECORD record{};
        record.EventType = KEY_EVENT;
        record.Event.KeyEvent.wRepeatCount = 1;
        record.Event.KeyEvent.uChar.UnicodeChar = c;
        if (c == L'\r') record.Event.KeyEvent.wVirtualKeyCode = VK_RETURN;
        for (const BOOL down : {TRUE, FALSE}) {
            record.Event.KeyEvent.bKeyDown = down;
            records.push_back(record);
        }
    }
    for (size_t at = 0; at < records.size();) {
        DWORD wrote = 0;
        const auto count = static_cast<DWORD>(std::min<size_t>(512, records.size() - at));
        if (!WriteConsoleInputW(console, records.data() + at, count, &wrote) || !wrote) return false;
        at += wrote;
    }
    return true;
}

std::string narrow(const std::wstring& s) {
    std::string out(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0,
                                        nullptr, nullptr),
                    '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(),
                        static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}

// Prints the console's visible rows as JSON, each split where the color changes.
int printScreen(HANDLE out) {
    const HANDLE console = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                       0, nullptr);
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (console == INVALID_HANDLE_VALUE || !GetConsoleScreenBufferInfo(console, &info)) return 3;
    const int width = std::min(400, info.srWindow.Right - info.srWindow.Left + 1);
    Value rows = Value::array();
    std::vector<CHAR_INFO> cells(width);
    for (SHORT y = info.srWindow.Top; y <= info.srWindow.Bottom; ++y) {
        SMALL_RECT area{info.srWindow.Left, y, static_cast<SHORT>(info.srWindow.Left + width - 1), y};
        if (!ReadConsoleOutputW(console, cells.data(), {static_cast<SHORT>(width), 1}, {0, 0}, &area))
            return 4;
        int end = width;
        while (end > 0 && cells[end - 1].Char.UnicodeChar == L' ') --end;
        Value row = Value::array();
        std::wstring run;
        int color = 7;
        const auto flush = [&] {
            if (run.empty()) return;
            Value part = Value::array();
            part.add(Value(narrow(run))).add(Value(static_cast<long long>(color)));
            row.add(std::move(part));
            run.clear();
        };
        for (int x = 0; x < end; ++x) {
            if (cells[x].Attributes & COMMON_LVB_TRAILING_BYTE) continue;
            const int next = cells[x].Attributes & 15;
            if (next != color) flush(), color = next;
            run += cells[x].Char.UnicodeChar;
        }
        flush();
        rows.add(std::move(row));
    }
    CloseHandle(console);
    Value result = Value::object();
    result.set("rows", std::move(rows));
    const std::string text = json::dump(result);
    DWORD written = 0;
    return WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) ? 0 : 5;
}

}  // namespace

Value screen(const std::string& id) {
    const std::optional<Session> session = find(id);
    std::string output;
    if (!session || session->entrypoint != "cli" ||
        !runHelper(L"--read", session->pid, "", &output))
        return Value::object();
    return json::parse(output);
}

Value key(const std::string& id, const std::string& which, const std::string& label) {
    const std::optional<Session> session = find(id);
    if (!session || session->entrypoint != "cli") return failure("That session has ended.");
    std::string press;
    if (which == "esc") {  // At a question, Esc would refuse it, so only while it works.
        if (session->status != "busy") return failure("It isn't working right now.");
        press = "\x1b";
    } else {
        if (which.size() != 1 || which[0] < '1' || which[0] > '9' || label.empty())
            return failure("That isn't an answer.");
        if (session->status != "waiting") return failure("That question was already answered.");
        // The question on screen must still be the one that was clicked.
        std::string shown;
        const Value now = screen(id);
        for (const Value& row : now["rows"].items) {
            std::string line;
            for (const Value& part : row.items)
                if (!part.items.empty()) line += part.items[0].str();
            shown += line + "\n";
        }
        if (shown.find(which + ". " + label) == std::string::npos)
            return failure("The question changed. Look again.");
        press = which;
    }
    if (!runHelper(L"--key", session->pid, press)) return failure("Couldn't reach that session.");
    Value result = Value::object();
    result.set("ok", true);
    return result;
}

Value sessions() {
    Value list = Value::array();
    for (const Session& s : scan()) {
        Value row = Value::object();
        row.set("id", s.id).set("name", s.name).set("cwd", s.cwd).set("status", s.status);
        row.set("waitingFor", s.waitingFor).set("canType", s.entrypoint == "cli");
        const std::string file = fileOf(s.id);
        row.set("written", written(file));
        Value waits = library::unfinished(file, s.started);
        // Once a turn is over, only what was sent to the background can still be going.
        if (s.status == "idle")
            std::erase_if(waits.items, [](const Value& w) { return !w["background"].truth(); });
        row.set("pending", std::move(waits));
        list.add(std::move(row));
    }
    Value result = Value::object();
    result.set("sessions", std::move(list));
    return result;
}

bool running(const std::string& id) { return find(id).has_value(); }

Value type(const std::string& id, const std::string& text) {
    // No control characters: they would act as key presses in the terminal.
    std::string clean;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if ((byte >= 32 && byte != 127) || c == '\n' || c == '\t') clean += c;
    }
    if (clean.find_first_not_of(" \n\t") == std::string::npos) return failure("Nothing to send.");

    static std::mutex one;  // Two messages must not interleave.
    const std::lock_guard guard(one);
    const std::optional<Session> before = find(id);
    if (!before) return failure("That Claude Code session has ended.");
    if (before->entrypoint != "cli")
        return failure("This session isn't running in a terminal, so it can only be watched.");
    // At a permission question, Enter would answer it. Never do that for you.
    if (before->status == "waiting")
        return failure("Claude is waiting for your answer. Answer its question first.");
    if (!runHelper(L"--type", before->pid, clean))
        return failure("Couldn't type into that terminal.");
    Sleep(400);  // Let it take in the text, or Enter counts as part of a paste.
    const std::optional<Session> after = find(id);
    if (!after || after->status == "waiting")
        return failure("Claude asked you something just now. Your text is in its input box.");
    if (!runHelper(L"--enter", after->pid, "")) return failure("Couldn't press Enter there.");
    Value result = Value::object();
    result.set("ok", true);
    return result;
}

int helper(const std::string& mode, unsigned long pid) {
    std::string input;
    if (mode == "--type" || mode == "--key") {
        const HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        char buffer[4096];
        for (DWORD got = 0; ReadFile(in, buffer, sizeof(buffer), &got, nullptr) && got;)
            input.append(buffer, got);
        if (input.empty()) return 1;
    }
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);  // Kept from before changing consoles.
    FreeConsole();
    if (!AttachConsole(pid)) return 2;
    if (mode == "--read") return printScreen(out);
    const HANDLE console = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                       0, nullptr);
    if (console == INVALID_HANDLE_VALUE) return 3;

    std::vector<std::wstring> pastes;  // Pictures first, each by itself, so Claude attaches it.
    if (mode == "--type") {
        constexpr std::string_view kAttached = "\n\nAttached files:\n";
        const size_t at = input.rfind(kAttached);
        if (at != std::string::npos) {
            std::string rest, line;
            std::istringstream files(input.substr(at + kAttached.size()));
            while (std::getline(files, line)) {
                std::string ending = line.substr(line.find_last_of('.') + 1);
                for (char& c : ending)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (line.find("\\attachments\\") != std::string::npos &&
                    (ending == "png" || ending == "jpg" || ending == "jpeg" || ending == "gif" ||
                     ending == "webp"))
                    pastes.push_back(L"\x1b[200~" + widen(line) + L"\x1b[201~");
                else
                    rest += "\n" + line;
            }
            input.erase(at);
            if (!rest.empty()) input += std::string(kAttached) + rest.substr(1);
        }
    }

    std::wstring keys = L"\r";
    if (mode == "--key") keys = widen(input);
    if (mode == "--type") {
        keys = widen(input);
        if (keys.find(L'\n') != std::wstring::npos) {  // As a paste, so lines don't send early.
            std::replace(keys.begin(), keys.end(), L'\n', L'\r');
            keys = L"\x1b[200~" + keys + L"\x1b[201~";
        }
    }
    pastes.push_back(std::move(keys));
    for (size_t i = 0; i < pastes.size(); ++i) {
        if (i) Sleep(500);  // Time to take in the picture before.
        if (!press(console, pastes[i])) return 4;
    }
    CloseHandle(console);
    return 0;
}

}  // namespace live
