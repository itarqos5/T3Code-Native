#include "editor.h"

#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>

namespace editor {
namespace {

HWND box = nullptr;
Events events;
bool sendWithControl = false;
HFONT font = nullptr;
int fontHeight = 0;
HBRUSH brush = nullptr;
COLORREF textColor = 0;
COLORREF backColor = 0;
COLORREF cueColor = 0;
WPARAM taken = 0;       // A key the menu used, whose character must not follow.
DWORD tokenStart = 0;  // Where the word found by token() begins.

COLORREF toRef(unsigned rgb) { return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }

LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR,
                           DWORD_PTR) {
    const bool control = GetKeyState(VK_CONTROL) < 0;
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    if (message == WM_KEYDOWN) {
        if (!control && !shift && events.menu &&
            (wparam == VK_UP || wparam == VK_DOWN || wparam == VK_RETURN || wparam == VK_TAB ||
             wparam == VK_ESCAPE) &&
            events.menu(wparam)) {
            taken = wparam;
            return 0;
        }
        taken = 0;
        if (wparam == VK_RETURN && !shift && control == sendWithControl) {
            events.send();
            return 0;
        }
        if (wparam == VK_ESCAPE) {
            events.escape();
            return 0;
        }
        if (control && wparam == 'A') {
            SendMessageW(window, EM_SETSEL, 0, -1);
            return 0;
        }
        if (control && wparam == VK_BACK) {  // Delete the word before the caret.
            DWORD from = 0, to = 0;
            SendMessageW(window, EM_GETSEL, reinterpret_cast<WPARAM>(&from),
                         reinterpret_cast<LPARAM>(&to));
            if (from == to) {
                std::wstring all(GetWindowTextLengthW(window) + 1, L'\0');
                GetWindowTextW(window, all.data(), static_cast<int>(all.size()));
                while (from > 0 && iswspace(all[from - 1])) --from;
                while (from > 0 && !iswspace(all[from - 1])) --from;
                SendMessageW(window, EM_SETSEL, from, to);
            }
            SendMessageW(window, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L""));
            return 0;
        }
        // Other editing combinations (copy, paste, undo) stay with the box.
        if (control && events.shortcut(wparam)) return 0;
    }
    if (message == WM_CHAR && taken &&
        (wparam == '\r' || wparam == '\n' || wparam == '\t' || wparam == VK_ESCAPE))
        return 0;  // The menu had that key.
    if (message == WM_CHAR) {
        // Swallow the character that follows a key handled above.
        if (wparam == VK_ESCAPE) return 0;
        if ((wparam == '\r' || wparam == '\n') && !shift && control == sendWithControl) return 0;
        if (wparam == 1 || wparam == 127) return 0;  // Ctrl+A and Ctrl+Backspace, done above.
        if (control && wparam < 32 && wparam != 3 && wparam != 22 && wparam != 24 &&
            wparam != 26 && wparam != 8 && wparam != '\r' && wparam != '\n')
            return 0;
    }
    // The box is small; the wheel and the page keys are meant for the conversation.
    if (message == WM_MOUSEWHEEL ||
        (message == WM_KEYDOWN && (wparam == VK_PRIOR || wparam == VK_NEXT)))
        return SendMessageW(GetParent(window), message, wparam, lparam);
    if (message == WM_PASTE && events.paste && events.paste()) return 0;
    if (message == WM_DROPFILES) return SendMessageW(GetParent(window), message, wparam, lparam);
    const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
    if (events.moved && (message == WM_LBUTTONUP ||
                         (message == WM_KEYUP && (wparam == VK_LEFT || wparam == VK_RIGHT ||
                                                  wparam == VK_HOME || wparam == VK_END))))
        events.moved();
    if (message == WM_PAINT && GetWindowTextLengthW(window) == 0) {  // The placeholder.
        HDC dc = GetDC(window);
        const HGDIOBJ old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, cueColor);
        RECT r;
        SendMessageW(window, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&r));
        DrawTextW(dc, L"Ask anything. @ files, $ skills, / commands", -1, &r, DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(window, dc);
    }
    return result;
}

}  // namespace

void create(HWND parent, Events handlers) {
    events = std::move(handlers);
    // Lets the Windows text box use the bundled font, for this process only.
    const HRSRC found = FindResourceW(nullptr, MAKEINTRESOURCEW(2), MAKEINTRESOURCEW(10));
    if (const HGLOBAL loaded = found ? LoadResource(nullptr, found) : nullptr) {
        DWORD count = 0;
        AddFontMemResourceEx(LockResource(loaded), SizeofResource(nullptr, found), nullptr, &count);
    }
    box = CreateWindowExW(0, L"EDIT", L"",
                          WS_CHILD | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN, 0, 0, 10, 10,
                          parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(box, EM_SETLIMITTEXT, 100000, 0);
    SetWindowSubclass(box, procedure, 1, 0);
    DragAcceptFiles(box, TRUE);
}

HWND handle() { return box; }
void setSendWithControl(bool control) { sendWithControl = control; }

void place(const RECT& area, float fontPixels, unsigned text, unsigned background, unsigned cue) {
    const int height = static_cast<int>(fontPixels + 0.5f);
    bool repaint = false;
    if (height != fontHeight) {
        if (font) DeleteObject(font);
        font = CreateFontW(-height, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                           CLEARTYPE_QUALITY, 0, L"Inter");
        fontHeight = height;
        SendMessageW(box, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    if (toRef(text) != textColor || toRef(background) != backColor || !brush) {
        textColor = toRef(text);
        backColor = toRef(background);
        cueColor = toRef(cue);
        if (brush) DeleteObject(brush);
        brush = CreateSolidBrush(backColor);
        repaint = true;
    }
    RECT now;
    GetWindowRect(box, &now);
    MapWindowPoints(nullptr, GetParent(box), reinterpret_cast<POINT*>(&now), 2);
    if (!EqualRect(&now, &area) || !IsWindowVisible(box))
        SetWindowPos(box, nullptr, area.left, area.top, area.right - area.left,
                     area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (repaint) InvalidateRect(box, nullptr, TRUE);
}

void hide() {
    if (!IsWindowVisible(box)) return;
    if (GetFocus() == box) SetFocus(GetParent(box));
    ShowWindow(box, SW_HIDE);
}

std::string text() {
    std::wstring wide(GetWindowTextLengthW(box) + 1, L'\0');
    wide.resize(GetWindowTextW(box, wide.data(), static_cast<int>(wide.size())));
    std::erase(wide, L'\r');
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                         nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), size,
                        nullptr, nullptr);
    return out;
}

void clear() { SetWindowTextW(box, L""); }

void set(const std::string& utf8) {
    SendMessageW(box, EM_SETSEL, 0, -1);
    insert(utf8);
}

void insert(const std::string& utf8) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                                         nullptr, 0);
    std::wstring wide(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), size);
    SendMessageW(box, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(wide.c_str()));
}

char token(std::string& word) {
    DWORD from = 0, to = 0;
    SendMessageW(box, EM_GETSEL, reinterpret_cast<WPARAM>(&from), reinterpret_cast<LPARAM>(&to));
    if (from != to) return 0;
    std::wstring all(GetWindowTextLengthW(box) + 1, L'\0');
    all.resize(GetWindowTextW(box, all.data(), static_cast<int>(all.size())));
    if (to > all.size()) return 0;
    DWORD start = to;
    while (start > 0 && !iswspace(all[start - 1])) --start;
    if (start == to) return 0;
    const wchar_t first = all[start];
    if (first != L'@' && first != L'$' && !(first == L'/' && start == 0)) return 0;
    const std::wstring typed = all.substr(start, to - start);
    if (first == L'/' && typed.find(L'/', 1) != std::wstring::npos) return 0;  // A path.
    tokenStart = start;
    const int size = WideCharToMultiByte(CP_UTF8, 0, typed.data(), static_cast<int>(typed.size()),
                                         nullptr, 0, nullptr, nullptr);
    word.assign(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, typed.data(), static_cast<int>(typed.size()), word.data(), size,
                        nullptr, nullptr);
    return static_cast<char>(first);
}

void replaceToken(const std::string& utf8) {
    DWORD from = 0, to = 0;
    SendMessageW(box, EM_GETSEL, reinterpret_cast<WPARAM>(&from), reinterpret_cast<LPARAM>(&to));
    SendMessageW(box, EM_SETSEL, tokenStart, to);
    insert(utf8);
}

int lines() {
    return std::max(1, static_cast<int>(SendMessageW(box, EM_GETLINECOUNT, 0, 0)));
}

void focus() {
    if (IsWindowVisible(box)) SetFocus(box);
}

HBRUSH paint(HDC dc) {
    SetTextColor(dc, textColor);
    SetBkColor(dc, backColor);
    return brush;
}

}  // namespace editor
