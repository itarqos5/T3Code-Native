#pragma once

// Files added to a message. Each is copied into the app's own folder, so it is still there when
// the conversation is read again, and only that folder has to be opened to the agent.

#include <windows.h>

#include <filesystem>
#include <string>
#include <vector>

namespace attach {

// Copies a file in and returns where it now is, or empty if it can't be added (too big, a folder).
std::string add(const std::filesystem::path& data, const std::filesystem::path& file);
// The files or the picture on the clipboard, copied in. Empty when it holds neither.
std::vector<std::string> fromClipboard(HWND window, const std::filesystem::path& data);
bool clipboardHasFiles();

}  // namespace attach
