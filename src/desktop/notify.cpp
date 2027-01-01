#include "notify.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>

namespace notify {
namespace {

constexpr UINT kIcon = 1;
constexpr int kOpen = 1, kQuit = 2;

bool added = false;
std::string tag;

NOTIFYICONDATAW data(HWND window) {
    NOTIFYICONDATAW icon{sizeof(icon)};
    icon.hWnd = window;
    icon.uID = kIcon;
    return icon;
}

// Fills a fixed field, cutting what does not fit at a character's end.
template <size_t N>
void put(wchar_t (&field)[N], const std::string& utf8) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring wide(length, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), length);
    std::replace(wide.begin(), wide.end(), L'\n', L' ');
    std::erase(wide, L'\r');
    if (wide.size() >= N) {
        wide.resize(N - 2);
        if (!wide.empty() && IS_HIGH_SURROGATE(wide.back())) wide.pop_back();
        wide += L'\x2026';
    }
    wcscpy_s(field, wide.c_str());
}

}  // namespace

UINT quitMessage() {
    static const UINT message = RegisterWindowMessageW(L"T3Native.Quit");
    return message;
}

UINT showMessage() {
    static const UINT message = RegisterWindowMessageW(L"T3Native.Show");
    return message;
}

void create(HWND window) {
    NOTIFYICONDATAW icon = data(window);
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    icon.uCallbackMessage = kMessage;
    icon.hIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON),
                                               GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    wcscpy_s(icon.szTip, L"T3 Code Native (T3++)");
    if (GetEnvironmentVariableW(L"T3N_OFFSCREEN", nullptr, 0)) {  // Tests stay out of sight.
        icon.uFlags |= NIF_STATE;
        icon.dwState = icon.dwStateMask = NIS_HIDDEN;
    }
    added = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    if (!added) return;
    icon.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &icon);
}

void remove(HWND window) {
    NOTIFYICONDATAW icon = data(window);
    if (added) Shell_NotifyIconW(NIM_DELETE, &icon);
    added = false;
}

bool present() { return added; }

void show(HWND window, const std::string& title, const std::string& body, const std::string& about) {
    if (!added || GetEnvironmentVariableW(L"T3N_OFFSCREEN", nullptr, 0)) return;
    tag = about;
    NOTIFYICONDATAW icon = data(window);
    icon.uFlags = NIF_INFO | NIF_SHOWTIP;
    icon.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON | NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;
    icon.hBalloonIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1),
                                                      IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                                      GetSystemMetrics(SM_CYICON), LR_SHARED));
    put(icon.szInfoTitle, title);
    put(icon.szInfo, body.empty() ? title : body);  // An empty body shows nothing at all.
    Shell_NotifyIconW(NIM_MODIFY, &icon);
}

std::string clicked() { return tag; }

void raise(HWND window) {
    if (GetEnvironmentVariableW(L"T3N_OFFSCREEN", nullptr, 0)) {  // Tests must not take the keyboard.
        ShowWindow(window, SW_SHOWNOACTIVATE);
        return;
    }
    ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(window);
}

Asked onMessage(HWND window, WPARAM wparam, LPARAM lparam) {
    switch (LOWORD(lparam)) {
        case NIN_SELECT:
        case NIN_KEYSELECT: return Asked::Open;
        case NIN_BALLOONUSERCLICK: return Asked::OpenNotice;
        case WM_CONTEXTMENU: {
            const HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, kOpen, L"Open T3 Code Native");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, kQuit, L"Quit");
            SetMenuDefaultItem(menu, kOpen, FALSE);
            SetForegroundWindow(window);  // So a click elsewhere closes the menu.
            const int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN,
                                              GET_X_LPARAM(wparam), GET_Y_LPARAM(wparam), 0, window, nullptr);
            DestroyMenu(menu);
            return chosen == kOpen ? Asked::Open : chosen == kQuit ? Asked::Quit : Asked::Nothing;
        }
    }
    return Asked::Nothing;
}

}  // namespace notify
