#include "client.h"

#include <windows.h>
#include <winhttp.h>

#include <cwchar>
#include <mutex>

namespace client {
namespace {

// 3091, or T3N_PORT for tests beside a running app. The backend reads the same variable.
INTERNET_PORT port() {
    wchar_t chosen[8];
    const DWORD length = GetEnvironmentVariableW(L"T3N_PORT", chosen, 8);
    return length > 0 && length < 8 ? static_cast<INTERNET_PORT>(wcstoul(chosen, nullptr, 10)) : 3091;
}

}  // namespace

void ensureBackend() {
    static std::mutex lock;
    static HANDLE process = nullptr;
    const std::lock_guard guard(lock);
    if (process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT) return;

    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (length == 0 || length == MAX_PATH) return;
    const std::wstring exe(path, length);
    std::wstring command = L"\"" + exe + L"\" --backend";

    // If a backend already runs, this one fails to bind the port and exits.
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &info))
        return;

    // The job handle lives as long as this process, so the backend closes with the app.
    static const HANDLE job = [] {
        HANDLE handle = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        return handle;
    }();
    AssignProcessToJobObject(job, info.hProcess);
    ResumeThread(info.hThread);
    CloseHandle(info.hThread);
    if (process) CloseHandle(process);
    process = info.hProcess;
}

int request(const wchar_t* method, const wchar_t* path, std::string* body, const std::string& send) {
    DWORD status = 0;
    HINTERNET session = WinHttpOpen(L"T3Native", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
    if (!session) return 0;
    WinHttpSetTimeouts(session, 2000, 2000, 5000, 120000);
    HINTERNET connection = WinHttpConnect(session, L"127.0.0.1", port(), 0);
    HINTERNET handle = connection ? WinHttpOpenRequest(connection, method, path, nullptr,
                                                       nullptr, nullptr, 0)
                                  : nullptr;
    if (handle && WinHttpSendRequest(handle, L"X-T3N: 1", static_cast<DWORD>(-1),
                                     const_cast<char*>(send.data()),
                                     static_cast<DWORD>(send.size()),
                                     static_cast<DWORD>(send.size()), 0) &&
        WinHttpReceiveResponse(handle, nullptr)) {
        DWORD size = sizeof(status);
        WinHttpQueryHeaders(handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                            &status, &size, nullptr);
        char buffer[4096];
        DWORD read = 0;
        while (body && WinHttpReadData(handle, buffer, sizeof(buffer), &read) && read)
            body->append(buffer, read);
    }
    if (handle) WinHttpCloseHandle(handle);
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return static_cast<int>(status);
}

void stream(const wchar_t* path, const std::string& send,
            const std::function<void(const std::string&)>& onLine) {
    HINTERNET session = WinHttpOpen(L"T3Native", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
    if (!session) return;
    // A tool can work silently for a long time between lines.
    WinHttpSetTimeouts(session, 2000, 2000, 5000, 30 * 60 * 1000);
    HINTERNET connection = WinHttpConnect(session, L"127.0.0.1", port(), 0);
    HINTERNET handle = connection ? WinHttpOpenRequest(connection, L"POST", path, nullptr, nullptr,
                                                       nullptr, 0)
                                  : nullptr;
    if (handle &&
        WinHttpSendRequest(handle, L"X-T3N: 1", static_cast<DWORD>(-1),
                           const_cast<char*>(send.data()), static_cast<DWORD>(send.size()),
                           static_cast<DWORD>(send.size()), 0) &&
        WinHttpReceiveResponse(handle, nullptr)) {
        std::string pending;
        DWORD available = 0;
        // Ask what has arrived first; reading more than that would wait for it.
        while (WinHttpQueryDataAvailable(handle, &available) && available) {
            const size_t old = pending.size();
            pending.resize(old + available);
            DWORD read = 0;
            if (!WinHttpReadData(handle, pending.data() + old, available, &read)) break;
            pending.resize(old + read);
            size_t end;
            while ((end = pending.find('\n')) != std::string::npos) {
                onLine(pending.substr(0, end));
                pending.erase(0, end + 1);
            }
        }
    }
    if (handle) WinHttpCloseHandle(handle);
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
}

}  // namespace client
