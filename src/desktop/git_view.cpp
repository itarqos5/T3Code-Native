// The diff pane: the branch, each changed file with its lines, and the box to commit them.

#include <algorithm>
#include <cmath>

#include "draw.h"

namespace ui {
namespace {

constexpr float kLine = 18;

int digitsOf(int number) { return static_cast<int>(std::to_string(number).size()); }

// The next `columns` characters of s from `at`, whole UTF-8 characters.
size_t advance(const std::string& s, size_t at, int columns) {
    while (at < s.size() && columns > 0) {
        ++at;
        while (at < s.size() && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) ++at;
        --columns;
    }
    return at;
}

int countColumns(const std::string& s) {
    return static_cast<int>(std::count_if(s.begin(), s.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; }));
}

std::string spaced(const std::string& line) {
    std::string out;
    for (const char c : line) {
        if (c == '\t') out += "    ";
        else out += c;
    }
    return out;
}

// The end of a path matters most, so long ones are cut from the front.
std::string tail(const std::string& path, const SkFont& f, float width) {
    if (textWidth(path, f) <= width) return path;
    size_t at = 0;
    while (at < path.size() && textWidth("\xE2\x80\xA6" + path.substr(at), f) > width)
        at = advance(path, at, 1);
    return "\xE2\x80\xA6" + path.substr(at);
}

// The lines of one file, numbered, colored and wrapped. Returns the height used.
float lines(View& view, const GitFile& file, float left, float right, float y, const SkRect& clip) {
    SkCanvas& canvas = view.canvas;
    const SkFont mono = monoFont(12);
    const float advanceWidth = textWidth("0", mono);
    const float gutter = 34;
    const float from = left + gutter + 12;
    const int columns = std::max(20, static_cast<int>((right - 8 - from) / advanceWidth));
    const float start = y;
    int oldNumber = 0, newNumber = 0;
    ScanState added, removed;
    for (const std::string& raw : file.diff) {
        if (raw.starts_with("\\")) continue;  // "No newline at end of file".
        if (raw.starts_with("@@")) {
            // "@@ -12,6 +12,9 @@ int main()"
            const size_t minus = raw.find('-'), plus = raw.find('+');
            if (minus != std::string::npos) oldNumber = std::atoi(raw.c_str() + minus + 1);
            if (plus != std::string::npos) newNumber = std::atoi(raw.c_str() + plus + 1);
            added = removed = {};
            if (y + 24 > clip.top() && y < clip.bottom()) {
                canvas.drawRect(SkRect::MakeLTRB(left, y, right, y + 22), fill(faded(colors().accent, 0.10f)));
                const size_t after = raw.find("@@", 2);
                const std::string about = after == std::string::npos ? raw : raw.substr(0, after + 2) + raw.substr(after + 2);
                text(canvas, fit(about, mono, right - left - 24), left + 12, y + 15, mono, colors().muted);
            }
            y += 22;
            continue;
        }
        const char sign = raw.empty() ? ' ' : raw[0];
        const bool marked = sign == '+' || sign == '-' || sign == ' ';
        const std::string body = spaced(marked && !raw.empty() ? raw.substr(1) : raw);
        const int rows = std::max(1, (countColumns(body) + columns - 1) / columns);
        const float height = rows * kLine;
        // Highlighting runs over every line, so comments that span lines stay right.
        const std::vector<Piece> pieces = highlight(body, file.path, sign == '-' ? removed : added);
        const int number = sign == '-' ? oldNumber : newNumber;
        if (sign != '+') ++oldNumber;
        if (sign != '-') ++newNumber;
        if (y + height > clip.top() && y < clip.bottom()) {
            const SkColor tone = sign == '+' ? colors().success : colors().error;
            if (sign == '+' || sign == '-') {
                canvas.drawRect(SkRect::MakeLTRB(left, y, right, y + height), fill(faded(tone, 0.13f)));
                canvas.drawRect(SkRect::MakeXYWH(left, y, 3, height), fill(tone));
            }
            if (marked && number > 0 && digitsOf(number) < 6)
                textRight(canvas, std::to_string(number), left + gutter, y + 13, mono, colors().dim);
            size_t piece = 0, offset = 0;
            float rowY = y + 13;
            int column = 0;
            while (piece < pieces.size()) {
                const std::string& words = pieces[piece].text;
                const size_t end = advance(words, offset, columns - column);
                const std::string part = words.substr(offset, end - offset);
                text(canvas, part, from + column * advanceWidth, rowY, mono, tokenColor(pieces[piece].token));
                column += countColumns(part);
                offset = end;
                if (offset >= words.size()) ++piece, offset = 0;
                if (column >= columns) column = 0, rowY += kLine;
            }
        }
        y += height;
    }
    return y - start;
}

// A drawn text box that takes the keyboard when clicked.
void field(View& view, const SkRect& r, Field which, const char* placeholder) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const TextBox& content = model.boxes[static_cast<int>(which)];
    const bool focused = model.field == which;
    view.hit(r, Action::FocusField, static_cast<int>(which));
    box(canvas, r, 9, colors().card, focused ? colors().accent : colors().border);
    const SkFont f = font(13);
    const float left = r.left() + 11, baseline = r.centerY() + 4.5f, room = r.width() - 24;
    const std::string shown = tail(content.text, f, room);
    if (content.text.empty())
        text(canvas, placeholder, left, baseline, f, colors().dim);
    else {
        if (content.all && focused)
            canvas.drawRect(SkRect::MakeXYWH(left - 1, r.centerY() - 9, textWidth(shown, f) + 2, 18),
                            fill(faded(colors().accent, 0.35f)));
        text(canvas, shown, left, baseline, f, colors().text);
    }
    if (focused)
        canvas.drawRect(SkRect::MakeXYWH(left + (content.text.empty() ? 0 : textWidth(shown, f)) + 1,
                                         r.centerY() - 8, 1.4f, 16),
                        fill(colors().text));
}

void counts(SkCanvas& canvas, int added, int removed, float right, float baseline) {
    const SkFont mono = monoFont(12);
    const std::string minus = "-" + std::to_string(removed);
    textRight(canvas, minus, right, baseline, mono, colors().error);
    textRight(canvas, "+" + std::to_string(added), right - textWidth(minus, mono) - 8, baseline, mono,
              colors().success);
}

}  // namespace

// What one reply changed: the same rows, with nothing to stage or commit.
void drawTurnDiff(View& view, const SkRect& area) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const float left = area.left(), right = area.right();
    float y = area.top() + 48;
    text(canvas, "Changes from one reply", left + 14, y + 20, font(13.5f, true), colors().text);
    view.button(SkRect::MakeXYWH(right - 124, y, 112, 30), "All changes", Action::AllChanges, 0, false, true);
    y += 44;
    const SkRect clip = SkRect::MakeLTRB(left + 1, y, right, area.bottom() - 4);
    if (model.turnFiles.empty()) {
        centered(canvas, model.turnLoading ? "Reading changes\xE2\x80\xA6" : "Nothing to show",
                 area.centerX(), y + 60, font(13), colors().muted);
        return;
    }
    canvas.save();
    canvas.clipRect(clip);
    const float top = y;
    y -= model.paneScroll;
    for (size_t i = 0; i < model.turnFiles.size(); ++i) {
        const GitFile& file = model.turnFiles[i];
        const SkRect row = SkRect::MakeLTRB(left + 8, y, right - 8, y + 32);
        if (row.bottom() > clip.top() && row.top() < clip.bottom()) {
            const bool hot = view.hit(row, Action::GitOpenFile, static_cast<int>(i), true, &clip);
            round(canvas, row, 8, hot ? view.hover(colors().raisedHover) : colors().card);
            canvas.save();
            if (!file.open) canvas.rotate(-90, row.left() + 14, row.centerY());
            icon(canvas, kChevronDown, row.left() + 8, row.centerY() - 6, 12, colors().muted);
            canvas.restore();
            const SkColor mark = file.code == "A" ? colors().success
                                 : file.code == "D" ? colors().error : colors().warning;
            text(canvas, file.code, row.left() + 28, row.centerY() + 4.5f, font(12, true), mark);
            const float countsWidth = textWidth("+" + std::to_string(file.added) + "-" + std::to_string(file.removed), monoFont(12)) + 24;
            text(canvas, tail(file.path, font(13), row.width() - 46 - countsWidth), row.left() + 44,
                 row.centerY() + 4.5f, font(13), colors().text);
            counts(canvas, file.added, file.removed, row.right() - 10, row.centerY() + 4.5f);
        }
        y += 36;
        if (file.open && !file.diff.empty()) y += lines(view, file, left + 8, right - 8, y, clip) + 8;
    }
    view.frame.paneMax = std::max(0.0f, y + model.paneScroll - top - clip.height());
    canvas.restore();
}

void drawDiff(View& view, const SkRect& area) {
    if (view.model.turnAt) return drawTurnDiff(view, area);
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const Git& git = model.git;
    const float left = area.left(), right = area.right();
    view.iconButton(right - 68, area.top() + 8, kRefresh, Action::GitRefresh);
    float y = area.top() + 48;

    if (!git.loaded) {
        centered(canvas, "Reading changes\xE2\x80\xA6", area.centerX(), area.top() + 120, font(13),
                 colors().muted);
        return;
    }
    if (!git.repo) {
        centered(canvas, "Not a Git repository", area.centerX(), area.top() + 120, font(15, true),
                 colors().text);
        centered(canvas, "Run git init in this folder to track its changes.", area.centerX(),
                 area.top() + 144, font(13), colors().muted);
        return;
    }

    // The branch, then pull and push.
    const std::string push = git.upstream.empty() ? "Publish"
                             : git.ahead ? "Push " + std::to_string(git.ahead) : "Push";
    const std::string pull = git.behind ? "Pull " + std::to_string(git.behind) : "Pull";
    const bool idle = git.busy.empty();
    const float pushWidth = textWidth(push, font(13.5f, true)) + 24;
    const float pullWidth = textWidth(pull, font(13.5f, true)) + 24;
    view.button(SkRect::MakeXYWH(right - 12 - pushWidth, y, pushWidth, 30), push, Action::GitPush, 0,
                git.ahead > 0, idle);
    view.button(SkRect::MakeXYWH(right - 20 - pushWidth - pullWidth, y, pullWidth, 30), pull,
                Action::GitPull, 0, git.behind > 0, idle && !git.upstream.empty());
    const float room = std::min(220.0f, area.width() - pushWidth - pullWidth - 60);
    view.dropdown(SkRect::MakeXYWH(left + 12, y, room, 30), git.branch, Menu::Branch);
    y += 40;
    if (model.field == Field::Branch) {
        field(view, SkRect::MakeXYWH(left + 12, y, area.width() - 24, 32), Field::Branch,
              "Name the new branch, then press Enter");
        y += 40;
    }

    // The bottom: what git said, then the commit box.
    float bottom = area.bottom() - 12;
    const bool changes = !git.files.empty();
    if (changes) {
        const SkRect commit = SkRect::MakeXYWH(right - 108, bottom - 34, 96, 34);
        field(view, SkRect::MakeLTRB(left + 12, bottom - 34, commit.left() - 8, bottom), Field::Commit,
              "Commit message");
        view.button(commit, "Commit", Action::GitCommit, 0, true, idle);
        bottom -= 44;
    }
    const std::string note = !idle ? git.busy + "\xE2\x80\xA6" : git.message;
    if (!note.empty()) {
        // Git's answer can run to several lines; the last few matter.
        std::vector<std::string> rows;
        size_t at = 0;
        while (at <= note.size()) {
            size_t end = note.find('\n', at);
            if (end == std::string::npos) end = note.size();
            if (end > at) rows.push_back(note.substr(at, end - at));
            at = end + 1;
        }
        const size_t shown = std::min<size_t>(rows.size(), 4);
        for (size_t i = 0; i < shown; ++i)
            text(canvas, fit(rows[rows.size() - shown + i], font(12), area.width() - 28), left + 14,
                 bottom - (shown - i - 1) * 16.0f - 5, font(12),
                 git.failed && idle ? colors().error : colors().muted);
        bottom -= shown * 16.0f + 8;
    }

    if (!changes) {
        centered(canvas, "No changes", area.centerX(), y + 80, font(15, true), colors().text);
        centered(canvas, "Edits you or an agent make will show here.", area.centerX(), y + 104,
                 font(13), colors().muted);
        return;
    }
    int added = 0, removed = 0;
    for (const GitFile& file : git.files) added += file.added, removed += file.removed;
    text(canvas, std::to_string(git.files.size()) + (git.files.size() == 1 ? " file changed" : " files changed"),
         left + 14, y + 12, font(12.5f), colors().muted);
    counts(canvas, added, removed, right - 16, y + 12);
    y += 24;

    const SkRect clip = SkRect::MakeLTRB(left + 1, y, right, bottom - 4);
    canvas.save();
    canvas.clipRect(clip);
    const float top = y;
    y -= model.paneScroll;
    for (size_t i = 0; i < git.files.size(); ++i) {
        const GitFile& file = git.files[i];
        const SkRect row = SkRect::MakeLTRB(left + 8, y, right - 8, y + 32);
        if (row.bottom() > clip.top() && row.top() < clip.bottom()) {
            const bool hot = view.hit(row, Action::GitOpenFile, static_cast<int>(i), true, &clip);
            round(canvas, row, 8, hot ? view.hover(colors().raisedHover) : colors().card);
            if (hot) round(canvas, row, 8, faded(colors().raised, 0.6f));
            canvas.save();
            if (!file.open) canvas.rotate(-90, row.left() + 14, row.centerY());
            icon(canvas, kChevronDown, row.left() + 8, row.centerY() - 6, 12, colors().muted);
            canvas.restore();
            // Ticked when it will be in the next commit.
            const SkRect tick = SkRect::MakeXYWH(row.left() + 28, row.centerY() - 8, 16, 16);
            view.hit(tick.makeOutset(4, 4), Action::GitStage, static_cast<int>(i), idle, &clip);
            if (file.staged) {
                round(canvas, tick, 4, colors().accent);
                if (file.unstaged)  // Only part of it.
                    canvas.drawRect(SkRect::MakeXYWH(tick.left() + 4, tick.centerY() - 1, 8, 2),
                                    fill(SK_ColorWHITE));
                else icon(canvas, kCheck, tick.left() + 2, tick.top() + 2, 12, SK_ColorWHITE);
            } else {
                box(canvas, tick, 4, colors().background, colors().dim);
            }
            const SkColor mark = file.code == "A" ? colors().success
                                 : file.code == "D" ? colors().error : colors().warning;
            text(canvas, file.code, row.left() + 54, row.centerY() + 4.5f, font(12, true), mark);
            const float countsWidth = textWidth("+" + std::to_string(file.added) + "-" + std::to_string(file.removed), monoFont(12)) + 24;
            text(canvas, tail(file.path, font(13), row.width() - 72 - countsWidth), row.left() + 70,
                 row.centerY() + 4.5f, font(13), colors().text);
            counts(canvas, file.added, file.removed, row.right() - 10, row.centerY() + 4.5f);
        }
        y += 36;
        if (file.open && !file.diff.empty()) y += lines(view, file, left + 8, right - 8, y, clip) + 8;
    }
    if (git.truncated) {
        text(canvas, "More files changed than are shown here.", left + 14, y + 18, font(12), colors().muted);
        y += 28;
    }
    view.frame.paneMax = std::max(0.0f, y + model.paneScroll - top - clip.height());
    canvas.restore();
}

void drawPane(View& view, const SkRect& area) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const float left = area.left(), right = area.right();
    view.frame.pane = area;
    canvas.drawRect(area, fill(colors().background));
    line(canvas, left + 0.5f, 0, left + 0.5f, area.bottom());
    line(canvas, left, area.top() + 0.5f, right, area.top() + 0.5f);

    const float y = area.top() + 8;
    float x = left + 10;
    const auto tab = [&](Pane which, Icon mark, const char* name, Action action) {
        const float width = textWidth(name, font(13, true)) + 46;
        const SkRect r = SkRect::MakeXYWH(x, y, width, 28);
        const bool on = model.pane == which;
        const bool hot = view.hit(r, on ? Action::None : action);
        if (on) round(canvas, r, 8, colors().raised);
        else if (hot) round(canvas, r, 8, view.hover(colors().raised));
        icon(canvas, mark, x + 10, y + 7, 14, on ? colors().text : colors().muted);
        text(canvas, name, x + 32, y + 19, font(13, true), on ? colors().text : colors().muted);
        x += width + 4;
    };
    if (shownProject(model) >= 0) tab(Pane::Diff, kDiff, "Diff", Action::ToggleDiff);
    tab(Pane::Browser, kGlobe, "Browser", Action::ToggleBrowser);
    if (!model.subagents.empty() || model.pane == Pane::Agents)
        tab(Pane::Agents, kSliders, "Agents", Action::ToggleAgents);
    view.iconButton(right - 38, y, kCross, Action::ClosePane);
    if (model.pane == Pane::Diff) drawDiff(view, area);
    else if (model.pane == Pane::Agents) drawAgents(view, area);
    else drawBrowser(view, area);
}

}  // namespace ui
