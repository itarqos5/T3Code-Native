#include "term_screen.h"

#include <algorithm>

namespace term {
namespace {

constexpr size_t kHistory = 3000;

// Characters that take two columns: East Asian ones and emoji.
bool wide(char32_t c) {
    return (c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0xA4CF) || (c >= 0xAC00 && c <= 0xD7A3) ||
           (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF00 && c <= 0xFF60) ||
           (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F300 && c <= 0x1F64F) || (c >= 0x1F900 && c <= 0x1F9FF) ||
           (c >= 0x20000 && c <= 0x3FFFD);
}

// Marks that sit on the character before them.
bool combining(char32_t c) {
    return (c >= 0x0300 && c <= 0x036F) || (c >= 0x200B && c <= 0x200F) || (c >= 0xFE00 && c <= 0xFE0F) ||
           (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x20D0 && c <= 0x20FF);
}

void append(std::string& out, char32_t c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 63));
    } else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 63));
        out += static_cast<char>(0x80 | (c & 63));
    } else {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 63));
        out += static_cast<char>(0x80 | ((c >> 6) & 63));
        out += static_cast<char>(0x80 | (c & 63));
    }
}

}  // namespace

Line Screen::blank() const {
    Cell cell;
    cell.bg = pen_.bg;
    return Line(cols_, cell);
}

const Line& Screen::line(int index) const {
    return index < history() ? history_[index] : grid_[std::clamp(index - history(), 0, rows_ - 1)];
}

void Screen::resize(int cols, int rows) {
    cols = std::clamp(cols, 8, 500);
    rows = std::clamp(rows, 2, 300);
    if (cols == cols_ && rows == rows_) return;
    // A shorter screen gives its top lines to the history, so the newest stay in view.
    while (static_cast<int>(grid_.size()) > rows) {
        if (row_ > 0) {
            if (!alternate_) history_.push_back(std::move(grid_.front()));
            grid_.erase(grid_.begin());
            --row_;
        } else {
            grid_.pop_back();
        }
    }
    cols_ = cols;
    rows_ = rows;
    grid_.resize(rows_);
    for (Line& line : grid_) line.resize(cols_);
    other_.resize(other_.empty() ? 0 : rows_);
    for (Line& line : other_) line.resize(cols_);
    top_ = 0;
    bottom_ = rows_ - 1;
    row_ = std::clamp(row_, 0, rows_ - 1);
    col_ = std::clamp(col_, 0, cols_ - 1);
}

void Screen::scrollUp(int count) {
    for (int i = 0; i < std::min(count, rows_); ++i) {
        if (top_ == 0 && !alternate_) {
            history_.push_back(std::move(grid_[top_]));
            if (history_.size() > kHistory) history_.pop_front();
        }
        grid_.erase(grid_.begin() + top_);
        grid_.insert(grid_.begin() + bottom_, blank());
    }
}

void Screen::scrollDown(int count) {
    for (int i = 0; i < std::min(count, rows_); ++i) {
        grid_.erase(grid_.begin() + bottom_);
        grid_.insert(grid_.begin() + top_, blank());
    }
}

void Screen::newline() {
    if (row_ == bottom_) scrollUp(1);
    else if (row_ < rows_ - 1) ++row_;
}

void Screen::put(char32_t ch) {
    if (combining(ch)) return;
    const int width = wide(ch) ? 2 : 1;
    if (col_ + width > cols_) {
        col_ = 0;
        newline();
    }
    Line& line = grid_[row_];
    Cell cell = pen_;
    cell.ch = ch;
    if (width == 2) cell.flags |= kWide;
    line[col_] = cell;
    if (width == 2) {
        cell.ch = U' ';
        cell.flags = static_cast<uint8_t>(pen_.flags | kTail);
        line[col_ + 1] = cell;
    }
    col_ += width;  // May rest one past the edge until the next character wraps.
}

void Screen::erase(Line& line, int from, int to) {
    Cell cell;
    cell.bg = pen_.bg;
    for (int i = std::max(0, from); i < std::min(cols_, to); ++i) line[i] = cell;
}

int Screen::param(size_t index, int otherwise) const {
    size_t at = 0;
    for (; index > 0; --index) {
        at = params_.find_first_of(";:", at);
        if (at == std::string::npos) return otherwise;
        ++at;
    }
    while (at < params_.size() && (params_[at] < '0' || params_[at] > '9') && params_[at] != ';') ++at;
    if (at >= params_.size() || params_[at] == ';') return otherwise;
    int value = 0;
    for (; at < params_.size() && params_[at] >= '0' && params_[at] <= '9' && value < 100000; ++at)
        value = value * 10 + (params_[at] - '0');
    return value;
}

void Screen::style() {
    const size_t count = 1 + std::count_if(params_.begin(), params_.end(),
                                           [](char c) { return c == ';' || c == ':'; });
    for (size_t i = 0; i < count; ++i) {
        const int n = param(i, 0);
        if (n == 0) pen_ = Cell{};
        else if (n == 1) pen_.flags |= kBold;
        else if (n == 2) pen_.flags |= kDim;
        else if (n == 4) pen_.flags |= kUnderline;
        else if (n == 7) pen_.flags |= kInverse;
        else if (n == 22) pen_.flags &= ~(kBold | kDim);
        else if (n == 24) pen_.flags &= ~kUnderline;
        else if (n == 27) pen_.flags &= ~kInverse;
        else if (n >= 30 && n <= 37) pen_.fg = n - 30 + 1;
        else if (n >= 90 && n <= 97) pen_.fg = n - 90 + 9;
        else if (n >= 40 && n <= 47) pen_.bg = n - 40 + 1;
        else if (n >= 100 && n <= 107) pen_.bg = n - 100 + 9;
        else if (n == 39) pen_.fg = 0;
        else if (n == 49) pen_.bg = 0;
        else if (n == 38 || n == 48) {
            uint32_t& color = n == 38 ? pen_.fg : pen_.bg;
            const int kind = param(i + 1, 0);
            if (kind == 5) {
                color = static_cast<uint32_t>(std::clamp(param(i + 2, 0), 0, 255)) + 1;
                i += 2;
            } else if (kind == 2) {
                color = kRgb | (param(i + 2, 0) & 255) << 16 | (param(i + 3, 0) & 255) << 8 |
                        (param(i + 4, 0) & 255);
                i += 4;
            }
        }
    }
}

void Screen::useAlternate(bool on) {
    if (on == alternate_) return;
    if (on) {
        mainRow_ = row_, mainCol_ = col_;
        other_ = std::move(grid_);
        grid_.assign(rows_, Line(cols_));
        row_ = col_ = 0;
    } else {
        grid_ = std::move(other_);
        other_.clear();
        grid_.resize(rows_);
        for (Line& line : grid_) line.resize(cols_);
        row_ = std::min(mainRow_, rows_ - 1), col_ = std::min(mainCol_, cols_ - 1);
    }
    alternate_ = on;
    top_ = 0;
    bottom_ = rows_ - 1;
}

void Screen::control(char final) {
    const char marker = !params_.empty() && (params_[0] == '?' || params_[0] == '>' || params_[0] == '=') ? params_[0] : 0;
    const int n = std::max(1, param(0, 1));
    if (marker == '?' && (final == 'h' || final == 'l')) {
        const bool on = final == 'h';
        const size_t count = 1 + std::count(params_.begin(), params_.end(), ';');
        for (size_t i = 0; i < count; ++i) {
            const int mode = param(i, 0);
            if (mode == 25) cursorShown_ = on;
            else if (mode == 1) applicationKeys_ = on;
            else if (mode == 2004) bracketedPaste_ = on;
            else if (mode == 1049 || mode == 1047 || mode == 47) useAlternate(on);
        }
        return;
    }
    if (marker) return;
    Line& line = grid_[row_];
    switch (final) {
        case 'A': row_ = std::max(0, row_ - n); break;
        case 'B': case 'e': row_ = std::min(rows_ - 1, row_ + n); break;
        case 'C': case 'a': col_ = std::min(cols_ - 1, col_ + n); break;
        case 'D': col_ = std::max(0, std::min(col_, cols_ - 1) - n); break;
        case 'E': row_ = std::min(rows_ - 1, row_ + n), col_ = 0; break;
        case 'F': row_ = std::max(0, row_ - n), col_ = 0; break;
        case 'G': case '`': col_ = std::clamp(n - 1, 0, cols_ - 1); break;
        case 'd': row_ = std::clamp(n - 1, 0, rows_ - 1); break;
        case 'H': case 'f':
            row_ = std::clamp(n - 1, 0, rows_ - 1);
            col_ = std::clamp(param(1, 1) - 1, 0, cols_ - 1);
            break;
        case 'J': {
            const int mode = param(0, 0);
            if (mode == 0) {
                erase(line, col_, cols_);
                for (int i = row_ + 1; i < rows_; ++i) erase(grid_[i], 0, cols_);
            } else if (mode == 1) {
                for (int i = 0; i < row_; ++i) erase(grid_[i], 0, cols_);
                erase(line, 0, col_ + 1);
            } else {
                for (Line& each : grid_) erase(each, 0, cols_);
                if (mode == 3) history_.clear();
            }
            break;
        }
        case 'K': {
            const int mode = param(0, 0);
            erase(line, mode == 0 ? col_ : 0, mode == 1 ? col_ + 1 : cols_);
            break;
        }
        case '@': case 'P': {
            const int from = std::min(col_, cols_ - 1), count = std::min(n, cols_ - from);
            Cell cell;
            cell.bg = pen_.bg;
            if (final == '@') {
                line.insert(line.begin() + from, count, cell);
                line.resize(cols_);
            } else {
                line.erase(line.begin() + from, line.begin() + from + count);
                line.resize(cols_, cell);
            }
            break;
        }
        case 'X': erase(line, col_, col_ + n); break;
        case 'L': case 'M':
            if (row_ >= top_ && row_ <= bottom_) {
                const int keep = top_;
                top_ = row_;
                if (final == 'L') scrollDown(n);
                else {
                    for (int i = 0; i < std::min(n, rows_); ++i) {  // Never into the history.
                        grid_.erase(grid_.begin() + top_);
                        grid_.insert(grid_.begin() + bottom_, blank());
                    }
                }
                top_ = keep;
            }
            break;
        case 'S': scrollUp(n); break;
        case 'T': scrollDown(n); break;
        case 'm': style(); break;
        case 'r':
            top_ = std::clamp(param(0, 1) - 1, 0, rows_ - 1);
            bottom_ = std::clamp(param(1, rows_) - 1, top_, rows_ - 1);
            row_ = col_ = 0;
            break;
        case 's': savedRow_ = row_, savedCol_ = col_; break;
        case 'u': row_ = std::min(savedRow_, rows_ - 1), col_ = std::min(savedCol_, cols_ - 1); break;
        case 'n':
            if (param(0, 0) == 6)
                reply_ += "\x1b[" + std::to_string(row_ + 1) + ";" + std::to_string(cursorColumn() + 1) + "R";
            else if (param(0, 0) == 5) reply_ += "\x1b[0n";
            break;
        case 'c': reply_ += "\x1b[?1;2c"; break;
        default: break;
    }
}

void Screen::write(std::string_view bytes) {
    for (const char byte : bytes) {
        const auto c = static_cast<unsigned char>(byte);
        switch (state_) {
            case State::Text:
                if (need_ > 0 && (c & 0xC0) == 0x80) {
                    pending_ = pending_ << 6 | (c & 63);
                    if (--need_ == 0) put(pending_);
                    break;
                }
                need_ = 0;
                if (c == 27) state_ = State::Escape;
                else if (c == '\r') col_ = 0;
                else if (c == '\n' || c == 11 || c == 12) newline();
                else if (c == '\b') col_ = std::max(0, std::min(col_, cols_ - 1) - 1);
                else if (c == '\t') col_ = std::min(cols_ - 1, (col_ / 8 + 1) * 8);
                else if (c < 32 || c == 127) break;
                else if (c < 0x80) put(c);
                else if ((c & 0xE0) == 0xC0) pending_ = c & 31, need_ = 1;
                else if ((c & 0xF0) == 0xE0) pending_ = c & 15, need_ = 2;
                else if ((c & 0xF8) == 0xF0) pending_ = c & 7, need_ = 3;
                break;
            case State::Escape:
                state_ = State::Text;
                if (c == '[') params_.clear(), state_ = State::Control;
                else if (c == ']' || c == 'P' || c == '_' || c == '^') state_ = State::String;
                else if (c == '(' || c == ')' || c == '#' || c == ' ') state_ = State::Skip;
                else if (c == '7') savedRow_ = row_, savedCol_ = col_;
                else if (c == '8') row_ = std::min(savedRow_, rows_ - 1), col_ = std::min(savedCol_, cols_ - 1);
                else if (c == 'D') newline();
                else if (c == 'E') col_ = 0, newline();
                else if (c == 'M') {
                    if (row_ == top_) scrollDown(1);
                    else if (row_ > 0) --row_;
                } else if (c == 'c') {
                    useAlternate(false);
                    pen_ = Cell{};
                    for (Line& line : grid_) erase(line, 0, cols_);
                    row_ = col_ = top_ = 0;
                    bottom_ = rows_ - 1;
                    cursorShown_ = true;
                }
                break;
            case State::Skip: state_ = State::Text; break;
            case State::Control:
                if (c >= 0x40 && c <= 0x7E) {
                    state_ = State::Text;
                    control(byte);
                } else if (c == 27) {
                    state_ = State::Escape;
                } else if (params_.size() < 128) {
                    params_ += byte;
                }
                break;
            case State::String:  // Titles and the like: read past them.
                if (c == 7) state_ = State::Text;
                else if (c == 27) state_ = State::StringEnd;
                break;
            case State::StringEnd: state_ = c == '\\' ? State::Text : State::String; break;
        }
    }
}

std::string Screen::takeReply() {
    std::string out;
    out.swap(reply_);
    return out;
}

std::string Screen::text(int fromLine, int fromColumn, int toLine, int toColumn) const {
    std::string out;
    const int last = history() + rows_ - 1;
    for (int i = std::max(0, fromLine); i <= std::min(toLine, last); ++i) {
        const Line& cells = line(i);
        const int from = i == fromLine ? fromColumn : 0;
        const int to = std::min<int>(i == toLine ? toColumn : cols_, static_cast<int>(cells.size()));
        std::string row;
        for (int c = std::max(0, from); c < to; ++c)
            if (!(cells[c].flags & kTail)) append(row, cells[c].ch);
        while (!row.empty() && row.back() == ' ') row.pop_back();
        if (i > std::max(0, fromLine)) out += "\r\n";
        out += row;
    }
    return out;
}

}  // namespace term
