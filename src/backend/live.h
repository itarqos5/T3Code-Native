#pragma once

// Claude Code sessions running on this PC right now, and typing into their terminals.

#include <string>

#include "json.h"

namespace live {

json::Value sessions();                // {"sessions": [...]}
bool running(const std::string& id);   // Whether a session with this id is open.
// Types a message into the session's terminal and presses Enter. {"ok": true} or {"error": ...}.
json::Value type(const std::string& id, const std::string& text);
// Presses a key the user chose: "esc" to interrupt, or the number of an answer to its question.
// label is that answer's text, which must still be on screen. {"ok": true} or {"error": ...}.
json::Value key(const std::string& id, const std::string& which, const std::string& label);
// What the session's terminal shows now: {"rows": [[[text, color], ...], ...]}.
json::Value screen(const std::string& id);
// The helper process: types stdin, presses Enter or reads the screen of another process's console.
int helper(const std::string& mode, unsigned long pid);

}  // namespace live
