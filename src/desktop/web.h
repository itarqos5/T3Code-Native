#pragma once

// The built-in browser: Edge's WebView2 in a child window over the pane. It is only started when
// the pane is first opened, and closed with it, so it costs nothing otherwise.

#include <windows.h>

#include <functional>
#include <string>

namespace web {

struct Page {
    std::string address, title;
    bool back = false, forward = false, loading = false;
    std::string error;  // Why the browser could not be started.
};

// Starts the browser in parent. changed runs on this thread whenever the page does, and focused
// when the page takes the keyboard.
void open(HWND parent, const std::wstring& profile, std::function<void()> changed,
          std::function<void()> focused);
void close();
bool isOpen();
const Page& page();

void go(const std::string& address);
void back();
void forward();
void reload();
bool ready();  // Started, and able to take the calls below.
// A Chrome DevTools Protocol call. done gets the JSON answer, or false and why.
void devtools(const std::string& method, const std::string& params,
              std::function<void(bool, std::string)> done);
// Where to show it, in pixels; an empty rect hides it.
void place(const RECT& area);
void moved();  // The window moved, so popups need telling.

// What someone meant by what they typed: an address, or words to search for.
std::string addressFor(const std::string& typed);

}  // namespace web
