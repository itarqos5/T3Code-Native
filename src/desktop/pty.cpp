#include "pty.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace pty {

// Kept alive by the threads too, which may outlast the session by a moment.
struct Session::Shared {
    std::mutex lock;
    std::condition_variable room, work;
    std::string output;
    std::deque<std::string> input;
    bool posted = false, ended = false, closing = false;
};

namespace {

std::wstring shell() {
    // PowerShell 7 when it is installed, else the one that comes with Windows.
    wchar_t found[MAX_PATH];
    if (SearchPathW(nullptr, L"pwsh.exe", nullptr, MAX_PATH, found, nullptr)) return found;
    if (SearchPathW(nullptr, L"powershell.exe", nullptr, MAX_PATH, found, nullptr)) return found;
    return L"cmd.exe";
}

}  // namespace

std::unique_ptr<Session> Session::start(const std::wstring& folder, int cols, int rows, HWND window,
                                        UINT message) {
    HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&inRead, &inWrite, nullptr, 0)) return nullptr;
    if (!CreatePipe(&outRead, &outWrite, nullptr, 0)) {
        CloseHandle(inRead), CloseHandle(inWrite);
        return nullptr;
    }
    std::unique_ptr<Session> session(new Session);
    session->shared_ = std::make_shared<Shared>();
    HPCON console = nullptr;
    const HRESULT made = CreatePseudoConsole({static_cast<SHORT>(cols), static_cast<SHORT>(rows)}, inRead,
                                             outWrite, 0, &console);
    CloseHandle(inRead), CloseHandle(outWrite);  // The console has its own copies.
    if (FAILED(made)) {
        CloseHandle(outRead);
        return nullptr;
    }
    session->console_ = console;

    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::string storage(size, '\0');
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    InitializeProcThreadAttributeList(attributes, 1, 0, &size);
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console, sizeof(console),
                              nullptr, nullptr);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    // Without this the shell can pick up the app's own handles instead of the console's.
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.lpAttributeList = attributes;
    std::wstring command = L'"' + shell() + L"\" -NoLogo";
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
                                        EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED, nullptr,
                                        folder.c_str(), &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(attributes);
    if (!created) {
        CloseHandle(outRead);
        return nullptr;
    }
    session->job_ = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(session->job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(session->job_, process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    session->process_ = process.hProcess;

    const auto shared = session->shared_;
    const auto tell = [shared, window, message] {
        bool post = false;
        {
            const std::lock_guard guard(shared->lock);
            post = !shared->posted && !shared->closing;
            shared->posted = true;
        }
        if (post) PostMessageW(window, message, 0, 0);
    };
    std::thread([shared, outRead, tell] {
        char buffer[8192];
        DWORD read = 0;
        while (ReadFile(outRead, buffer, sizeof(buffer), &read, nullptr) && read) {
            {
                std::unique_lock guard(shared->lock);
                // A shell that floods the screen waits for it to catch up.
                shared->room.wait(guard, [&] { return shared->output.size() < (1 << 20) || shared->closing; });
                if (!shared->closing) shared->output.append(buffer, read);
            }
            tell();
        }
        CloseHandle(outRead);
    }).detach();
    HANDLE watched = nullptr;
    DuplicateHandle(GetCurrentProcess(), process.hProcess, GetCurrentProcess(), &watched, SYNCHRONIZE, FALSE, 0);
    std::thread([shared, watched, tell] {
        WaitForSingleObject(watched, INFINITE);
        CloseHandle(watched);
        {
            const std::lock_guard guard(shared->lock);
            shared->ended = true;
        }
        tell();
    }).detach();
    // Writing can block while the shell is busy, so it has a thread of its own.
    std::thread([shared, inWrite] {
        for (;;) {
            std::string next;
            {
                std::unique_lock guard(shared->lock);
                shared->work.wait(guard, [&] { return !shared->input.empty() || shared->closing; });
                if (shared->closing) break;
                next = std::move(shared->input.front());
                shared->input.pop_front();
            }
            DWORD written = 0;
            if (!WriteFile(inWrite, next.data(), static_cast<DWORD>(next.size()), &written, nullptr)) break;
        }
        CloseHandle(inWrite);
    }).detach();
    return session;
}

Session::~Session() {
    if (shared_) {
        const std::lock_guard guard(shared_->lock);
        shared_->closing = true;
        shared_->room.notify_all();
        shared_->work.notify_all();
    }
    if (job_) CloseHandle(job_);
    if (console_) ClosePseudoConsole(static_cast<HPCON>(console_));
    if (process_) CloseHandle(process_);
}

void Session::write(const std::string& bytes) {
    if (bytes.empty()) return;
    const std::lock_guard guard(shared_->lock);
    shared_->input.push_back(bytes);
    shared_->work.notify_one();
}

void Session::resize(int cols, int rows) {
    ResizePseudoConsole(static_cast<HPCON>(console_), {static_cast<SHORT>(cols), static_cast<SHORT>(rows)});
}

std::string Session::take() {
    std::string out;
    const std::lock_guard guard(shared_->lock);
    out.swap(shared_->output);
    shared_->posted = false;
    shared_->room.notify_all();
    return out;
}

bool Session::ended() const {
    const std::lock_guard guard(shared_->lock);
    return shared_->ended;
}

}  // namespace pty
