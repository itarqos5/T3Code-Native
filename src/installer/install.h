// Installing, updating and removing T3 Code Native for the current user. No admin rights.
//
// What stays the same between versions, so that a newer setup can simply take over:
//   files      <folder>\T3Native.exe, backend.exe, Uninstall.exe and files.txt (their names)
//   registry   HKCU\Software\T3 Code Native                         folder, version, choices
//              HKCU\...\CurrentVersion\Uninstall\T3CodeNative       Windows' list of apps
//              HKCU\...\CurrentVersion\Run  "T3 Code Native"        open at sign-in
//   shortcuts  "T3 Code Native.lnk" on the desktop and in the Start menu
// The person's settings and history live in %APPDATA%\T3Native, which setup never touches.
//
// T3N_SETUP_TEST=<folder> redirects all of it (files, shortcuts, registry) for testing.

#pragma once

#include <functional>
#include <string>

namespace install {

struct Choices {
    std::wstring folder;
    bool desktop = true;
    bool startMenu = true;
    bool signIn = false;
};

struct Existing {
    bool found = false;
    std::wstring version;
    Choices choices;  // As chosen last time; the defaults when nothing is installed.
};

// Called with how far along (0 to 1) and what is happening.
using Progress = std::function<void(float, const wchar_t*)>;

const wchar_t* version();  // Of what this setup installs.
Existing existing();
// Negative, zero or positive as version a is older than, the same as or newer than b.
int compare(const std::wstring& a, const std::wstring& b);
bool appRunning(const std::wstring& folder);
// Installs, or updates what is there. Returns why it failed, or nothing. On failure the
// previous installation is left as it was.
std::wstring run(const Choices& choices, const Progress& progress);
// Removes what run() put there. The running setup must not be inside folder.
std::wstring remove(const Progress& progress);
std::wstring launchPath(const std::wstring& folder);

}  // namespace install
