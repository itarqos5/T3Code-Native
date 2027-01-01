#pragma once

// The icon in the tray, and the Windows notifications that come out of it.

#include <windows.h>

#include <string>

namespace notify {

constexpr UINT kMessage = WM_APP + 4;  // The tray icon was used.

// What the window is asked to do. The installer sends the first by the same name.
UINT quitMessage();  // Close for good, not to the tray.
UINT showMessage();  // Come to the front.

void create(HWND window);
void remove(HWND window);
bool present();  // False when there is no tray to close into.

// A notification. tag says what a click on it should open.
void show(HWND window, const std::string& title, const std::string& body, const std::string& tag = {});
// What was clicked: the tag of the last notification.
std::string clicked();

// Handles what the icon reports. Returns what the window should do about it.
enum class Asked { Nothing, Open, OpenNotice, Quit };
Asked onMessage(HWND window, WPARAM wparam, LPARAM lparam);

// Brings the window back from the tray or the taskbar.
void raise(HWND window);

}  // namespace notify
