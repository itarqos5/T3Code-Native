#pragma once

// A terminal's screen: takes what a shell writes, VT sequences and all, and keeps the grid of
// characters it describes, with what has scrolled off the top.

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace term {

enum : uint8_t { kBold = 1, kDim = 2, kUnderline = 4, kInverse = 8, kWide = 16, kTail = 32 };

// Colors: 0 is the default, 1 to 256 a palette index plus one, and kRgb marks a plain color.
constexpr uint32_t kRgb = 0x01000000;

struct Cell {
    char32_t ch = U' ';
    uint32_t fg = 0, bg = 0;
    uint8_t flags = 0;
};
using Line = std::vector<Cell>;

class Screen {
public:
    void resize(int cols, int rows);
    void write(std::string_view bytes);

    int cols() const { return cols_; }
    int rows() const { return rows_; }
    int history() const { return static_cast<int>(history_.size()); }
    // Line 0 is the oldest kept; history() is the top row of the screen.
    const Line& line(int index) const;
    int cursorRow() const { return row_; }
    int cursorColumn() const { return col_ < cols_ ? col_ : cols_ - 1; }
    bool cursorShown() const { return cursorShown_; }
    bool alternate() const { return alternate_; }  // A full-screen program is running.
    bool applicationKeys() const { return applicationKeys_; }
    bool bracketedPaste() const { return bracketedPaste_; }

    std::string takeReply();  // Answers the program asked for, to send back to it.
    // The text between two points, each a line and a column, the second not included.
    std::string text(int fromLine, int fromColumn, int toLine, int toColumn) const;

private:
    enum class State { Text, Escape, Skip, Control, String, StringEnd };

    void put(char32_t ch);
    void control(char final);
    void style();
    void newline();
    void scrollUp(int count);
    void scrollDown(int count);
    void erase(Line& line, int from, int to);
    Line blank() const;
    int param(size_t index, int otherwise) const;
    void useAlternate(bool on);

    int cols_ = 80, rows_ = 24;
    std::vector<Line> grid_ = std::vector<Line>(24, Line(80));
    std::vector<Line> other_;  // The normal screen while the alternate one shows.
    std::deque<Line> history_;
    int row_ = 0, col_ = 0, top_ = 0, bottom_ = 23;
    int savedRow_ = 0, savedCol_ = 0, mainRow_ = 0, mainCol_ = 0;
    Cell pen_;
    bool cursorShown_ = true, alternate_ = false, applicationKeys_ = false, bracketedPaste_ = false;
    State state_ = State::Text;
    std::string params_, reply_;
    char32_t pending_ = 0;  // A UTF-8 character being put together.
    int need_ = 0;
};

}  // namespace term
