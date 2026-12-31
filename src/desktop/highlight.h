#pragma once

// Syntax highlighting for code blocks and diffs: one small scanner that knows the comment, string
// and keyword rules of the languages an agent usually writes.

#include <string>
#include <vector>

namespace ui {

enum class Token { Plain, Keyword, String, Comment, Number, Function, Type, Added, Removed };

struct Piece {
    std::string text;
    Token token;
};

// What carries over from one line to the next.
struct ScanState {
    bool comment = false;  // Inside /* ... */ or <!-- ... -->.
    char quote = 0;        // Inside a string that may span lines (` or a Python triple quote).
};

// language is a fence's name ("cpp", "py", ...) or a file name or its ending.
std::vector<Piece> highlight(const std::string& line, const std::string& language, ScanState& state);

}  // namespace ui
