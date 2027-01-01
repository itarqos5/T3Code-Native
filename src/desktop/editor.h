#pragma once

// The message box: a native Windows edit control, so selection, clipboard, undo and input
// methods all work as they do everywhere else.

#include <windows.h>

#include <functional>
#include <string>

namespace editor {

struct Events {
    std::function<void()> changed;
    std::function<void()> send;
    std::function<bool()> paste;  // True when it took the clipboard.
    std::function<void()> escape;
    std::function<bool(WPARAM key)> shortcut;  // A Ctrl combination the app may want.
    std::function<bool(WPARAM key)> menu;      // True when an open menu took the key.
    std::function<void()> moved;               // The caret may be somewhere else now.
};

void create(HWND parent, Events events);
HWND handle();
void setSendWithControl(bool control);

// Shows the box over area (window pixels) with these colors (0xRRGGBB), or hides it.
void place(const RECT& area, float fontPixels, unsigned textColor, unsigned background,
           unsigned cueColor);
void hide();

std::string text();  // UTF-8, with \n line ends.
void clear();
void set(const std::string& utf8);  // Replaces everything, cursor at the end.
void insert(const std::string& utf8);  // At the cursor.
// The word being typed at the caret when it opens a menu: '@' or '$' anywhere, '/' only at the
// start of the message. Returns that character, or 0.
char token(std::string& word);
void replaceToken(const std::string& utf8);
int lines();
void focus();
HBRUSH paint(HDC dc);  // For WM_CTLCOLOREDIT.

}  // namespace editor
