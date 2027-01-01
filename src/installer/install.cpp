#include "install.h"

#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cwchar>
#include <fstream>
#include <vector>

#define WIDE2(x) L##x
#define WIDE(x) WIDE2(x)

namespace install {
namespace {

constexpr const wchar_t* kName = L"T3 Code Native";
constexpr const wchar_t* kApp = L"T3Native.exe";
constexpr const wchar_t* kUninstaller = L"Uninstall.exe";
constexpr const wchar_t* kList = L"files.txt";

// The programs carried inside setup, by resource number.
struct Payload {
    int resource;
    const wchar_t* name;
};
constexpr Payload kPayload[] = {{10, L"T3Native.exe"}};

std::wstring testFolder() {
    wchar_t value[MAX_PATH];
    const DWORD length = GetEnvironmentVariableW(L"T3N_SETUP_TEST", value, MAX_PATH);
    return length > 0 && length < MAX_PATH ? std::wstring(value, length) : std::wstring();
}

std::wstring known(const KNOWNFOLDERID& id, const wchar_t* testName) {
    if (const std::wstring test = testFolder(); !test.empty()) {
        const std::wstring folder = test + L"\\" + testName;
        SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
        return folder;
    }
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &path))) out = path;
    CoTaskMemFree(path);
    return out;
}

// Registry paths under HKCU; a test run keeps to its own branch.
std::wstring registry(const wchar_t* real, const wchar_t* test) {
    return testFolder().empty() ? std::wstring(real) : std::wstring(L"Software\\T3NativeTest\\") + test;
}
std::wstring appKey() { return registry(L"Software\\T3 Code Native", L"App"); }
std::wstring uninstallKey() {
    return registry(L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\T3CodeNative", L"Uninstall");
}
std::wstring runKey() {
    return registry(L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Run");
}

std::wstring readText(const std::wstring& key, const wchar_t* name) {
    wchar_t value[1024];
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, value, &size) !=
        ERROR_SUCCESS)
        return {};
    return value;
}

DWORD readNumber(const std::wstring& key, const wchar_t* name, DWORD fallback) {
    DWORD value = 0, size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_DWORD, nullptr, &value,
                        &size) == ERROR_SUCCESS
               ? value
               : fallback;
}

bool writeText(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                           static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool writeNumber(const std::wstring& key, const wchar_t* name, DWORD value) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_DWORD, &value,
                           sizeof(value)) == ERROR_SUCCESS;
}

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

bool samePath(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

// ---- The running app ----

std::wstring imageOf(DWORD process) {
    const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
    if (!handle) return {};
    wchar_t path[MAX_PATH];
    DWORD length = MAX_PATH;
    const bool ok = QueryFullProcessImageNameW(handle, 0, path, &length);
    CloseHandle(handle);
    return ok ? std::wstring(path, length) : std::wstring();
}

// The app and backend processes started from folder. Others, such as a build folder's, are
// left alone.
std::vector<DWORD> running(const std::wstring& folder) {
    std::vector<DWORD> found;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return found;
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, kApp) != 0 && _wcsicmp(entry.szExeFile, L"backend.exe") != 0)
            continue;
        const std::wstring image = imageOf(entry.th32ProcessID);
        // Earlier versions had the backend in a file of its own.
        if (samePath(image, folder + L"\\" + kApp) || samePath(image, folder + L"\\backend.exe"))
            found.push_back(entry.th32ProcessID);
    }
    CloseHandle(snapshot);
    return found;
}

// Asks the app to close, as its close button would, and ends what will not.
void closeApp(const std::wstring& folder) {
    std::vector<DWORD> processes = running(folder);
    if (processes.empty()) return;
    for (HWND window = nullptr; (window = FindWindowExW(nullptr, window, L"T3Native", nullptr));) {
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        if (std::find(processes.begin(), processes.end(), process) != processes.end()) {
            // The first also closes an app that would only go to the tray on the second.
            PostMessageW(window, RegisterWindowMessageW(L"T3Native.Quit"), 0, 0);
            PostMessageW(window, WM_CLOSE, 0, 0);
        }
    }
    for (int i = 0; i < 50 && !running(folder).empty(); ++i) Sleep(100);
    for (const DWORD process : running(folder)) {
        if (const HANDLE handle = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, process)) {
            TerminateProcess(handle, 0);
            WaitForSingleObject(handle, 3000);
            CloseHandle(handle);
        }
    }
}

// ---- Files ----

bool writeFile(const std::wstring& path, const void* data, DWORD size) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(file, data, size, &written, nullptr) && written == size &&
                    FlushFileBuffers(file);
    CloseHandle(file);
    return ok;
}

bool writePayload(const Payload& payload, const std::wstring& path) {
    const HRSRC found = FindResourceW(nullptr, MAKEINTRESOURCEW(payload.resource), MAKEINTRESOURCEW(10));
    const HGLOBAL loaded = found ? LoadResource(nullptr, found) : nullptr;
    return loaded && writeFile(path, LockResource(loaded), SizeofResource(nullptr, found));
}

std::wstring selfPath() {
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::wstring(path, length);
}

// The file names an installation recorded. Only plain names count, so nothing outside its
// folder can ever be deleted.
std::vector<std::wstring> listed(const std::wstring& folder) {
    std::vector<std::wstring> names;
    std::wifstream file(folder + L"\\" + kList);
    for (std::wstring name; std::getline(file, name);)
        if (!name.empty() && name.find_first_of(L"\\/:") == std::wstring::npos && name != L"." &&
            name != L"..")
            names.push_back(name);
    return names;
}

void removeFiles(const std::wstring& folder, const std::vector<std::wstring>& names) {
    for (const std::wstring& name : names) {
        DeleteFileW((folder + L"\\" + name).c_str());
        DeleteFileW((folder + L"\\" + name + L".old").c_str());
    }
}

// ---- Shortcuts ----

std::wstring desktopLink() { return known(FOLDERID_Desktop, L"desktop") + L"\\" + kName + L".lnk"; }
std::wstring startLink() { return known(FOLDERID_Programs, L"start") + L"\\" + kName + L".lnk"; }

bool shortcut(const std::wstring& link, const std::wstring& target, const std::wstring& folder) {
    IShellLinkW* shell = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell))))
        return false;
    shell->SetPath(target.c_str());
    shell->SetWorkingDirectory(folder.c_str());
    shell->SetDescription(L"Claude Code and Codex, in a native window");
    IPersistFile* file = nullptr;
    bool ok = SUCCEEDED(shell->QueryInterface(IID_PPV_ARGS(&file))) &&
              SUCCEEDED(file->Save(link.c_str(), TRUE));
    if (file) file->Release();
    shell->Release();
    return ok;
}

std::wstring today() {
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t text[16];
    swprintf_s(text, L"%04u%02u%02u", now.wYear, now.wMonth, now.wDay);
    return text;
}

}  // namespace

const wchar_t* version() { return WIDE(T3N_VERSION); }

std::wstring launchPath(const std::wstring& folder) { return folder + L"\\" + kApp; }

Existing existing() {
    Existing out;
    const std::wstring folder = readText(appKey(), L"InstallDir");
    if (!folder.empty() && exists(folder + L"\\" + kApp)) {
        out.found = true;
        out.version = readText(appKey(), L"Version");
        out.choices.folder = folder;
        out.choices.desktop = readNumber(appKey(), L"DesktopShortcut", 1) != 0;
        out.choices.startMenu = readNumber(appKey(), L"StartMenuShortcut", 1) != 0;
        out.choices.signIn = readNumber(appKey(), L"OpenAtSignIn", 0) != 0;
        return out;
    }
    if (const std::wstring test = testFolder(); !test.empty())
        out.choices.folder = test + L"\\app";
    else
        out.choices.folder = known(FOLDERID_LocalAppData, L"") + L"\\Programs\\" + kName;
    return out;
}

int compare(const std::wstring& a, const std::wstring& b) {
    // A plain x.y.z leaves the nightly number at 0.0: it came before that version's nightlies.
    int left[5] = {}, right[5] = {};
    const wchar_t* shape = L"%d.%d.%d-nightly-%d.%d";
    swscanf_s(a.c_str(), shape, &left[0], &left[1], &left[2], &left[3], &left[4]);
    swscanf_s(b.c_str(), shape, &right[0], &right[1], &right[2], &right[3], &right[4]);
    for (int i = 0; i < 5; ++i)
        if (left[i] != right[i]) return left[i] < right[i] ? -1 : 1;
    return 0;
}

bool appRunning(const std::wstring& folder) { return !running(folder).empty(); }

std::wstring run(const Choices& choices, const Progress& progress) {
    const Existing before = existing();
    const std::wstring& folder = choices.folder;

    progress(0.05f, L"Closing T3 Code Native");
    closeApp(folder);
    if (before.found && !samePath(before.choices.folder, folder)) closeApp(before.choices.folder);

    const int made = SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    if (made != ERROR_SUCCESS && made != ERROR_ALREADY_EXISTS && made != ERROR_FILE_EXISTS)
        return L"Can't create the install folder.";

    // Everything is written beside what is there before anything is replaced.
    std::vector<std::wstring> names;
    for (const Payload& file : kPayload) names.push_back(file.name);
    names.push_back(kUninstaller);
    const auto discard = [&] {
        for (const std::wstring& name : names) DeleteFileW((folder + L"\\" + name + L".new").c_str());
    };
    progress(0.2f, L"Copying files");
    for (const Payload& file : kPayload)
        if (!writePayload(file, folder + L"\\" + file.name + L".new")) {
            discard();
            return L"Can't write to the install folder. Is the disk full?";
        }
    if (!CopyFileW(selfPath().c_str(), (folder + L"\\" + kUninstaller + L".new").c_str(), FALSE)) {
        discard();
        return L"Can't write the uninstaller.";
    }

    // Swap them in. A file that is still in use can be renamed, just not overwritten.
    progress(0.55f, before.found ? L"Updating" : L"Installing");
    size_t swapped = 0;
    std::vector<bool> had(names.size(), false);
    for (; swapped < names.size(); ++swapped) {
        const std::wstring target = folder + L"\\" + names[swapped];
        had[swapped] = exists(target);
        if (had[swapped] &&
            !MoveFileExW(target.c_str(), (target + L".old").c_str(), MOVEFILE_REPLACE_EXISTING))
            break;
        if (!MoveFileExW((target + L".new").c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            if (had[swapped]) MoveFileExW((target + L".old").c_str(), target.c_str(), 0);
            break;
        }
    }
    if (swapped < names.size()) {  // Put the previous version back.
        while (swapped-- > 0) {
            const std::wstring target = folder + L"\\" + names[swapped];
            if (had[swapped])
                MoveFileExW((target + L".old").c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING);
            else
                DeleteFileW(target.c_str());
        }
        discard();
        return L"A file is in use. Close T3 Code Native and try again.";
    }
    for (const std::wstring& name : names) DeleteFileW((folder + L"\\" + name + L".old").c_str());

    // Files an earlier version had and this one does not.
    std::vector<std::wstring> dropped = listed(folder);
    std::erase_if(dropped, [&](const std::wstring& name) {
        return std::any_of(names.begin(), names.end(),
                           [&](const std::wstring& kept) { return samePath(kept, name); });
    });
    removeFiles(folder, dropped);
    {
        std::wofstream list(folder + L"\\" + kList, std::ios::trunc);
        for (const std::wstring& name : names) list << name << L"\n";
        if (!list) return L"Can't write the list of installed files.";
    }

    progress(0.75f, L"Creating shortcuts");
    const std::wstring app = launchPath(folder);
    if (choices.desktop) shortcut(desktopLink(), app, folder);
    else DeleteFileW(desktopLink().c_str());
    if (choices.startMenu) shortcut(startLink(), app, folder);
    else DeleteFileW(startLink().c_str());

    progress(0.85f, L"Registering");
    const std::wstring key = appKey();
    const std::wstring list = uninstallKey();
    const std::wstring uninstaller = L"\"" + folder + L"\\" + kUninstaller + L"\" --uninstall";
    ULONGLONG bytes = 0;
    for (const std::wstring& name : names) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (GetFileAttributesExW((folder + L"\\" + name).c_str(), GetFileExInfoStandard, &data))
            bytes += (static_cast<ULONGLONG>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    }
    bool ok = writeText(key, L"InstallDir", folder) && writeText(key, L"Version", version()) &&
              writeNumber(key, L"DesktopShortcut", choices.desktop) &&
              writeNumber(key, L"StartMenuShortcut", choices.startMenu) &&
              writeNumber(key, L"OpenAtSignIn", choices.signIn) &&
              writeText(list, L"DisplayName", kName) && writeText(list, L"DisplayVersion", version()) &&
              writeText(list, L"Publisher", kName) && writeText(list, L"InstallLocation", folder) &&
              writeText(list, L"DisplayIcon", app) && writeText(list, L"UninstallString", uninstaller) &&
              writeText(list, L"QuietUninstallString", uninstaller + L" --silent") &&
              writeText(list, L"InstallDate", today()) &&
              writeNumber(list, L"EstimatedSize", static_cast<DWORD>(bytes / 1024)) &&
              writeNumber(list, L"NoModify", 1) && writeNumber(list, L"NoRepair", 1);
    if (choices.signIn) ok &= writeText(runKey(), kName, L"\"" + app + L"\"");
    else RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey().c_str(), kName);
    if (!ok) return L"Can't write to the registry.";

    // Installed somewhere new: the old place is cleared last, once the new one works.
    if (before.found && !samePath(before.choices.folder, folder)) {
        removeFiles(before.choices.folder, listed(before.choices.folder));
        DeleteFileW((before.choices.folder + L"\\" + kList).c_str());
        RemoveDirectoryW(before.choices.folder.c_str());  // Only if empty.
    }
    progress(1.0f, L"Done");
    return {};
}

std::wstring remove(const Progress& progress) {
    const Existing installed = existing();
    const std::wstring folder = installed.found ? installed.choices.folder : readText(appKey(), L"InstallDir");
    if (folder.empty()) return L"T3 Code Native isn't installed.";

    progress(0.1f, L"Closing T3 Code Native");
    closeApp(folder);
    progress(0.4f, L"Removing files");
    const std::vector<std::wstring> names = listed(folder);
    removeFiles(folder, names);
    for (const std::wstring& name : names)
        if (exists(folder + L"\\" + name)) return L"A file is in use. Close T3 Code Native and try again.";
    DeleteFileW((folder + L"\\" + kList).c_str());
    RemoveDirectoryW(folder.c_str());  // Only if nothing of the person's is left in it.
    // The Tailscale helper the app unpacked. The sign-in and settings beside it stay.
    const std::wstring net = known(FOLDERID_RoamingAppData, L"data") + L"\\T3Native\\net";
    DeleteFileW((net + L"\\t3net.exe").c_str());
    RemoveDirectoryW(net.c_str());

    progress(0.7f, L"Removing shortcuts");
    DeleteFileW(desktopLink().c_str());
    DeleteFileW(startLink().c_str());
    RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey().c_str(), kName);
    RegDeleteKeyW(HKEY_CURRENT_USER, uninstallKey().c_str());
    RegDeleteKeyW(HKEY_CURRENT_USER, appKey().c_str());
    progress(1.0f, L"Done");
    return {};
}

}  // namespace install
