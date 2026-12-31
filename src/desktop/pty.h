#pragma once

// A shell running in a Windows pseudo console.

#include <windows.h>

#include <memory>
#include <string>

namespace pty {

class Session {
public:
    // Starts PowerShell in folder. When it writes or ends, message is posted to window,
    // once until take() is called again.
    static std::unique_ptr<Session> start(const std::wstring& folder, int cols, int rows, HWND window,
                                          UINT message);
    ~Session();  // Ends the shell and everything it started.

    void write(const std::string& bytes);
    void resize(int cols, int rows);
    std::string take();  // What has arrived since the last call.
    bool ended() const;

private:
    struct Shared;
    Session() = default;
    std::shared_ptr<Shared> shared_;
    void* console_ = nullptr;
    HANDLE process_ = nullptr, job_ = nullptr;
};

}  // namespace pty
