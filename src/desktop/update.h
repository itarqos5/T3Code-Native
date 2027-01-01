#pragma once

// New versions, from this project's releases on GitHub.

#include <windows.h>

#include <string>

namespace update {

const char* current();  // This build's version.
// Setup replaces the installed copy, so only that copy can update itself.
bool installed();

// Both work on a thread of their own and answer with a Reply of kind Update.
// Tag "check": {"version", "url", "sha256"} of a newer release, or {"error"}, or {} when up to date.
void check(HWND window);
// Downloads that release's setup, checks it and starts it; it closes this app and opens the new one.
// Tag "install": {} once setup is running, or {"error"}.
void install(HWND window, std::string version, std::string url, std::string sha256);

}  // namespace update
