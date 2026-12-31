#pragma once

// A hidden terminal: a Windows pseudoconsole plus just enough of a screen to read text back.

#include <windows.h>

#include <string>
#include <vector>

namespace terminal {

class Screen {
public:
    Screen(int columns, int rows);
    void feed(const char* data, size_t size);
    std::vector<std::string> lines() const;  // UTF-8, trailing spaces removed.

private:
    void put(char32_t c);
    void command(char final);
    void newLine();

    int columns_, rows_;
    int x_ = 0, y_ = 0;
    std::vector<std::u32string> cells_;
    enum class State { Text, Escape, Control, String, Charset } state_ = State::Text;
    std::string parameters_;
    char32_t pending_ = 0;
    int remaining_ = 0;  // Bytes left in the current UTF-8 character.
};

class Terminal {
public:
    Terminal() = default;
    Terminal(const Terminal&) = delete;
    ~Terminal();

    bool start(const std::wstring& program, const std::wstring& arguments,
               const std::wstring& folder);
    bool pump();  // Reads what has arrived. False once the program has exited.
    void type(const std::string& keys);
    std::vector<std::string> lines() const { return screen_.lines(); }

private:
    Screen screen_{120, 40};
    HPCON console_ = nullptr;
    HANDLE input_ = nullptr, output_ = nullptr, process_ = nullptr, job_ = nullptr;
};

}  // namespace terminal
