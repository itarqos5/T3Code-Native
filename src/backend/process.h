#pragma once

// Finding and running the command line tools.

#include <windows.h>

#include <optional>
#include <string>

namespace process {

std::wstring environment(const wchar_t* name);
std::wstring widen(const std::string& s);
std::wstring find(const std::wstring& name);  // Empty when not installed.

struct Child {
    HANDLE job = nullptr;  // Owns the whole process tree (cmd, node, ...).
    HANDLE process = nullptr;
    HANDLE output = nullptr;  // Read end of stdout and stderr, if captured.
    HANDLE input = nullptr;   // Write end of stdin, held open.

    void close() {
        for (HANDLE* handle : {&output, &input, &process, &job}) {
            if (*handle) CloseHandle(*handle);
            *handle = nullptr;
        }
    }
};

// capture: collect stdout and stderr. folder: working directory, or empty for the home folder.
std::optional<Child> start(const std::wstring& program, const std::wstring& arguments, bool capture,
                           const std::wstring& folder);

struct Result {
    DWORD exitCode;
    std::string output;
};
// Runs to completion, with a time limit.
// One argument, quoted the way Windows programs take them apart again. Not for .cmd scripts.
std::wstring quote(const std::string& argument);

std::optional<Result> run(const std::wstring& program, const std::wstring& arguments,
                          DWORD timeoutMs = 15000, const std::wstring& folder = {});

}  // namespace process
