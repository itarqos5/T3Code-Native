#include "terminal.h"

#include <algorithm>

namespace terminal {

Screen::Screen(int columns, int rows)
    : columns_(columns), rows_(rows), cells_(rows, std::u32string(columns, U' ')) {}

void Screen::newLine() {
    if (++y_ < rows_) return;
    cells_.erase(cells_.begin());
    cells_.emplace_back(columns_, U' ');
    y_ = rows_ - 1;
}

void Screen::put(char32_t c) {
    if (x_ >= columns_) x_ = 0, newLine();
    cells_[y_][x_++] = c;
}

// The cursor movement and erasing a pseudoconsole sends; colors and modes are ignored.
void Screen::command(char final) {
    int values[2] = {0, 0};
    int index = 0;
    for (const char c : parameters_) {
        if (c >= '0' && c <= '9') values[index] = std::min(values[index] * 10 + (c - '0'), 10000);
        else if (c == ';' && index == 0) index = 1;
        else if (c == ';') break;
        else return;  // A private sequence.
    }
    const int n = std::max(values[0], 1);
    const auto blank = [&](int row, int from, int to) {
        for (int i = std::max(from, 0); i < std::min(to, columns_); ++i) cells_[row][i] = U' ';
    };
    switch (final) {
        case 'A': y_ -= n; break;
        case 'B': y_ += n; break;
        case 'C': x_ += n; break;
        case 'D': x_ -= n; break;
        case 'G': x_ = n - 1; break;
        case 'd': y_ = n - 1; break;
        case 'H':
        case 'f':
            y_ = n - 1;
            x_ = std::max(values[1], 1) - 1;
            break;
        case 'X': blank(y_, x_, x_ + n); break;
        case 'K':
            blank(y_, values[0] == 0 ? x_ : 0, values[0] == 1 ? x_ + 1 : columns_);
            break;
        case 'J':
            if (values[0] >= 2) {
                for (int row = 0; row < rows_; ++row) blank(row, 0, columns_);
            } else {
                blank(y_, values[0] == 0 ? x_ : 0, values[0] == 1 ? x_ + 1 : columns_);
                for (int row = values[0] == 0 ? y_ + 1 : 0; row < (values[0] == 0 ? rows_ : y_); ++row)
                    blank(row, 0, columns_);
            }
            break;
        default: break;
    }
    x_ = std::clamp(x_, 0, columns_ - 1);
    y_ = std::clamp(y_, 0, rows_ - 1);
}

void Screen::feed(const char* data, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        const unsigned char byte = static_cast<unsigned char>(data[i]);
        switch (state_) {
            case State::Escape:
                if (byte == '[') state_ = State::Control, parameters_.clear();
                else if (byte == ']' || byte == 'P') state_ = State::String;
                else if (byte == '(' || byte == ')') state_ = State::Charset;
                else state_ = State::Text;
                break;
            case State::Charset: state_ = State::Text; break;
            case State::Control:
                if (byte >= 0x40 && byte <= 0x7E) command(static_cast<char>(byte)), state_ = State::Text;
                else if (parameters_.size() < 64) parameters_ += static_cast<char>(byte);
                break;
            case State::String:  // Window titles and the like, ended by BEL or ESC \.
                if (byte == 7) state_ = State::Text;
                else if (byte == 27) state_ = State::Escape;
                break;
            case State::Text:
                if (byte == 27) state_ = State::Escape;
                else if (byte == '\r') x_ = 0;
                else if (byte == '\n') newLine();
                else if (byte == '\b') x_ = std::max(x_ - 1, 0);
                else if (byte < 32) break;
                else if (byte < 0x80) put(byte);
                else if ((byte & 0xC0) == 0x80) {
                    if (remaining_ > 0) {
                        pending_ = (pending_ << 6) | (byte & 0x3F);
                        if (--remaining_ == 0) put(pending_);
                    }
                } else {
                    remaining_ = byte >= 0xF0 ? 3 : byte >= 0xE0 ? 2 : 1;
                    pending_ = byte & (0x3F >> remaining_);
                }
                break;
        }
    }
}

std::vector<std::string> Screen::lines() const {
    std::vector<std::string> out;
    for (const std::u32string& row : cells_) {
        std::string line;
        for (const char32_t c : row) {
            if (c < 0x80) {
                line += static_cast<char>(c);
            } else if (c < 0x800) {
                line += static_cast<char>(0xC0 | (c >> 6));
                line += static_cast<char>(0x80 | (c & 0x3F));
            } else if (c < 0x10000) {
                line += static_cast<char>(0xE0 | (c >> 12));
                line += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                line += static_cast<char>(0x80 | (c & 0x3F));
            } else {
                line += static_cast<char>(0xF0 | (c >> 18));
                line += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
                line += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                line += static_cast<char>(0x80 | (c & 0x3F));
            }
        }
        while (!line.empty() && line.back() == ' ') line.pop_back();
        out.push_back(std::move(line));
    }
    return out;
}

Terminal::~Terminal() {
    if (job_) CloseHandle(job_);  // Kills the whole process tree.
    if (input_) CloseHandle(input_);
    // Drain before closing, or closing the console can wait forever for a reader.
    if (output_) CloseHandle(output_);
    if (console_) ClosePseudoConsole(console_);
    if (process_) CloseHandle(process_);
}

bool Terminal::start(const std::wstring& program, const std::wstring& arguments,
                     const std::wstring& folder) {
    HANDLE inputRead = nullptr, outputWrite = nullptr;
    if (!CreatePipe(&inputRead, &input_, nullptr, 1 << 16)) return false;
    if (!CreatePipe(&output_, &outputWrite, nullptr, 1 << 20)) {
        CloseHandle(inputRead);
        return false;
    }
    const HRESULT made = CreatePseudoConsole({120, 40}, inputRead, outputWrite, 0, &console_);
    CloseHandle(inputRead);
    CloseHandle(outputWrite);
    if (FAILED(made)) return false;

    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::string storage(size, '\0');
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    InitializeProcThreadAttributeList(attributes, 1, 0, &size);
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console_,
                              sizeof(console_), nullptr, nullptr);

    std::wstring application = program;
    std::wstring command = L'"' + program + L"\" " + arguments;
    if (program.ends_with(L".cmd")) {
        wchar_t shell[MAX_PATH];
        if (!GetEnvironmentVariableW(L"ComSpec", shell, MAX_PATH)) return false;
        application = shell;
        command = L"cmd.exe /d /s /c \"" + command + L'"';
    }

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    // Null handles, so the program uses the pseudoconsole and not ours.
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(application.c_str(), command.data(), nullptr, nullptr, FALSE,
                                        CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                        folder.c_str(), &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(attributes);
    if (!created) return false;

    job_ = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job_, process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    process_ = process.hProcess;
    return true;
}

bool Terminal::pump() {
    DWORD available = 0;
    while (PeekNamedPipe(output_, nullptr, 0, nullptr, &available, nullptr) && available) {
        char buffer[8192];
        DWORD read = 0;
        if (!ReadFile(output_, buffer, sizeof(buffer), &read, nullptr) || !read) break;
        screen_.feed(buffer, read);
    }
    return WaitForSingleObject(process_, 0) == WAIT_TIMEOUT;
}

void Terminal::type(const std::string& keys) {
    DWORD written = 0;
    WriteFile(input_, keys.data(), static_cast<DWORD>(keys.size()), &written, nullptr);
}

}  // namespace terminal
