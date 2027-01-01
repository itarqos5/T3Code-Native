#pragma once

// Lets agents use the built-in browser. The tool they are given is this program again
// (T3Native.exe --browser-mcp <pipe>), which passes each call to the app over a named pipe. A pipe
// can't be reached from a web page or from another PC.

#include <windows.h>

#include <memory>
#include <string>

namespace agent_browser {

constexpr UINT kMessage = WM_APP + 3;  // A tool needs something done on the window's thread.

void serve(HWND window);       // Starts answering, on a thread of its own.
const std::string& pipe();     // Where to; empty if it could not be started.
void onMessage(LPARAM lparam);

// The other end: speaks MCP on stdin and stdout until the agent closes them.
int mcp(const std::wstring& pipe);

}  // namespace agent_browser
