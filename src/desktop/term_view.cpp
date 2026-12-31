// The terminal drawer under the chat.

#include <algorithm>
#include <cmath>

#include "draw.h"
#include "term_screen.h"

namespace ui {
namespace {

constexpr float kBar = 34, kRow = 17, kText = 13;

// The sixteen named colors, then the 6x6x6 cube and the grays.
SkColor indexed(int index) {
    constexpr SkColor kDark[16] = {0xFF3B4048, 0xFFF47067, 0xFF57C78F, 0xFFE5C07B, 0xFF61AFEF, 0xFFC678DD,
                                   0xFF56B6C2, 0xFFD5D8DF, 0xFF7F848E, 0xFFFF8B86, 0xFF7EE2A8, 0xFFF4D58D,
                                   0xFF82C4FF, 0xFFDA9CF0, 0xFF7FD6E0, 0xFFFFFFFF};
    constexpr SkColor kLight[16] = {0xFF1F2328, 0xFFC62D35, 0xFF17803D, 0xFF8A6100, 0xFF1F5FD0, 0xFF8B2FC9,
                                    0xFF0B7285, 0xFF6E7781, 0xFF57606A, 0xFFDA3B43, 0xFF1A9449, 0xFF9E7000,
                                    0xFF2F72E8, 0xFFA04AD8, 0xFF0E8AA0, 0xFF24292F};
    if (index < 16) return colors().dark ? kDark[index] : kLight[index];
    if (index < 232) {
        const int n = index - 16;
        const auto part = [](int v) { return v ? 55 + v * 40 : 0; };
        return SkColorSetRGB(part(n / 36), part(n / 6 % 6), part(n % 6));
    }
    const int gray = 8 + (index - 232) * 10;
    return SkColorSetRGB(gray, gray, gray);
}

SkColor colorOf(uint32_t value, SkColor otherwise) {
    if (value == 0) return otherwise;
    if (value & term::kRgb) return 0xFF000000 | (value & 0xFFFFFF);
    return indexed(static_cast<int>(value) - 1);
}

void screen(View& view, const term::Screen& s, const SkRect& area, float cell) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const int history = s.alternate() ? 0 : s.history();
    const int scroll = std::clamp(model.terminalScroll, 0, history);
    const int first = s.history() - scroll;
    view.frame.terminalFirstLine = first;
    view.frame.terminalScrollMax = history;
    TermPoint from = model.terminalFrom, to = model.terminalTo;
    if (to.line < from.line || (to.line == from.line && to.column < from.column)) std::swap(from, to);

    const SkFont mono = monoFont(kText);
    for (int row = 0; row < s.rows() && first + row < s.history() + s.rows(); ++row) {
        const int index = first + row;
        const term::Line& line = s.line(index);
        const float y = area.top() + row * kRow;
        if (y > area.bottom()) break;
        const int count = std::min<int>(s.cols(), static_cast<int>(line.size()));
        std::string run;
        float runAt = 0;
        SkColor runColor = 0;
        const auto flush = [&] {
            if (!run.empty()) text(canvas, run, runAt, y + 13, mono, runColor);
            run.clear();
        };
        for (int c = 0; c < count; ++c) {
            const term::Cell& it = line[c];
            const bool inverse = it.flags & term::kInverse;
            SkColor ink = colorOf(it.fg, colors().text);
            SkColor back = colorOf(it.bg, colors().background);
            if (inverse) std::swap(ink, back);
            if (it.flags & term::kDim) ink = faded(ink, 0.6f);
            const float x = area.left() + c * cell;
            if (it.bg || inverse) canvas.drawRect(SkRect::MakeXYWH(x, y, cell + 0.5f, kRow), fill(back));
            const bool selected = (index > from.line || (index == from.line && c >= from.column)) &&
                                  (index < to.line || (index == to.line && c < to.column));
            if (selected)
                canvas.drawRect(SkRect::MakeXYWH(x, y, cell + 0.5f, kRow), fill(faded(colors().accent, 0.40f)));
            if (it.flags & term::kUnderline) canvas.drawRect(SkRect::MakeXYWH(x, y + 15, cell, 1), fill(ink));
            if (it.ch == U' ' || (it.flags & term::kTail)) {
                flush();
                continue;
            }
            if (it.ch < 128) {  // Plain characters of one color are drawn together.
                if (run.empty() || ink != runColor) flush(), runAt = x, runColor = ink;
                run += static_cast<char>(it.ch);
            } else {
                flush();
                glyph(canvas, it.ch, x, y + 13, kText, ink);
            }
        }
        flush();
    }
    if (s.cursorShown() && scroll == 0) {
        const SkRect r = SkRect::MakeXYWH(area.left() + s.cursorColumn() * cell,
                                          area.top() + s.cursorRow() * kRow, cell, kRow);
        if (model.field == Field::Terminal) canvas.drawRect(r, fill(faded(colors().text, 0.55f)));
        else canvas.drawRect(r.makeInset(0.5f, 0.5f), stroke(colors().muted, 1));
    }
}

}  // namespace

void drawTerminal(View& view, const SkRect& area) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const float left = area.left(), right = area.right();
    canvas.drawRect(area, fill(colors().background));
    line(canvas, left, area.top() + 0.5f, right, area.top() + 0.5f);
    view.frame.terminalEdge = SkRect::MakeLTRB(left, area.top() - 4, right, area.top() + 4);
    if (model.resizingTerminal)
        canvas.drawRect(SkRect::MakeLTRB(left, area.top() - 1, right, area.top() + 1), fill(colors().accent));

    icon(canvas, kTerminal, left + 16, area.top() + 11, 13, colors().muted);
    const int index = shownProject(model);
    text(canvas, index < 0 ? "Terminal" : fit(model.projects[index].name, font(13, true), 260),
         left + 36, area.top() + 22, font(13, true), colors().text);
    view.iconButton(right - 38, area.top() + 4, kCross, Action::ToggleTerminal);
    view.iconButton(right - 70, area.top() + 4, kTrash, Action::TerminalClose);
    view.iconButton(right - 102, area.top() + 4, kRefresh, Action::TerminalRestart);

    const SkRect grid = SkRect::MakeLTRB(left + 14, area.top() + kBar, right - 8, area.bottom() - 6);
    const float cell = textWidth("0", monoFont(kText));
    view.frame.terminal = grid;
    view.frame.terminalCols = std::max(8, static_cast<int>(grid.width() / cell));
    view.frame.terminalRows = std::max(2, static_cast<int>(grid.height() / kRow));
    view.frame.terminalCellWidth = cell;
    view.frame.terminalRowHeight = kRow;
    if (!model.terminal) {
        text(canvas, "Couldn't start a shell in this folder.", grid.left(), grid.top() + 14, font(13),
             colors().error);
        return;
    }
    canvas.save();
    canvas.clipRect(grid);
    screen(view, *model.terminal, grid, cell);
    canvas.restore();
    if (model.terminalEnded)
        textRight(canvas, "The shell has ended. Restart it to carry on.", right - 114, area.top() + 22,
                  font(12), colors().muted);
}

}  // namespace ui
