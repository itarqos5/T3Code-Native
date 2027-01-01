// The conversation, laid out like T3 Code's: Markdown replies, the user's bubbles and the agent's
// steps folded under "Worked for ...". Each message is laid out once and only visible lines are
// drawn, so long threads and streaming replies stay cheap.

#include "chat.h"

#include "highlight.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>

namespace ui {
namespace {

enum class Style { Body, Strong, Code, Link, Heading, Block, Label, Tool, Detail, Error };
enum class Shape { Bubble, CodeBlock, Chip, Rule, Quote };

struct Word {
    float x, y;  // y is the top of its line.
    std::string words;
    Style style;
    bool wrapped = false;  // Carries on the line above it.
    Token token = Token::Plain;  // In code.
    int link = -1;               // Into the layout's links.
};

struct Box {
    float x, y, width, height;
    Shape shape;
};

// One message, measured from its own top.
struct Layout {
    std::string source;  // What it was built from.
    Role role = Role::Assistant;
    bool copy = false;  // Has a copy button under it.
    std::vector<Box> boxes;
    std::vector<Word> words;
    std::vector<std::string> links;
    std::vector<float> codes;  // Where each code block's box starts.
    std::vector<std::pair<SkRect, std::string>> files;  // Attachments under a message.
    float height = 0;
    Icon step = kTerminal;  // A step's icon.
};

float textSize = 14;

float lineHeight() { return textSize * 1.75f; }

SkFont fontFor(Style style) {
    switch (style) {
        case Style::Code: return monoFont(textSize - 1);
        case Style::Block: return monoFont(textSize - 1.5f);
        case Style::Tool:
        case Style::Detail: return font(textSize - 1);
        case Style::Label: return font(textSize - 2.5f);
        case Style::Heading: return font(textSize + 2, true);
        case Style::Strong: return font(textSize, true);
        default: return font(textSize);
    }
}

size_t characterEnd(const std::string& s, size_t from) {
    size_t next = from + 1;
    while (next < s.size() && (s[next] & 0xC0) == 0x80) ++next;
    return next;
}

struct Span {
    std::string words;
    Style style;
    std::string link = {};
    Token token = Token::Plain;
};

bool webAddress(const std::string& s, size_t at) {
    return s.compare(at, 7, "http://") == 0 || s.compare(at, 8, "https://") == 0;
}

// Where an address starting at `from` ends: at a space or bracket, less any closing punctuation.
size_t addressEnd(const std::string& s, size_t from) {
    size_t end = s.find_first_of(" \t<>\"`|)]}", from);
    if (end == std::string::npos) end = s.size();
    while (end > from && std::string_view(".,;:!?'*").find(s[end - 1]) != std::string_view::npos) --end;
    return end;
}

// Adds text, turning any web address in it into a link.
void linked(std::vector<Span>& out, std::string text, Style style) {
    size_t from = 0;
    for (size_t at = text.find("http"); at != std::string::npos; at = text.find("http", at + 4)) {
        if (at < from || !webAddress(text, at)) continue;
        const size_t end = addressEnd(text, at);
        if (at > from) out.push_back({text.substr(from, at - from), style});
        const std::string address = text.substr(at, end - at);
        out.push_back({address, style == Style::Code ? Style::Code : Style::Link, address});
        from = end;
    }
    if (from < text.size()) out.push_back({text.substr(from), style});
}

// Splits a row by its inline Markdown: **bold**, `code` and [links](address).
std::vector<Span> spans(const std::string& s, Style base) {
    std::vector<Span> out;
    std::string current;
    bool strong = false;
    const auto flush = [&](Style style) {
        if (!current.empty()) linked(out, std::move(current), style);
        current.clear();
    };
    const auto normal = [&] { return strong ? Style::Strong : base; };
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '`') {
            const size_t end = s.find('`', i + 1);
            if (end != std::string::npos) {
                flush(normal());
                current = s.substr(i + 1, end - i - 1);
                flush(Style::Code);
                i = end + 1;
                continue;
            }
        }
        if (s.compare(i, 2, "**") == 0 && (strong || s.find("**", i + 2) != std::string::npos)) {
            flush(normal());
            strong = !strong;
            i += 2;
            continue;
        }
        if (s[i] == '[') {
            const size_t close = s.find("](", i + 1);
            const size_t end = close == std::string::npos ? close : s.find(')', close + 2);
            if (end != std::string::npos) {
                flush(normal());
                std::string label = s.substr(i + 1, close - i - 1);
                std::erase(label, '`');
                const std::string address = s.substr(close + 2, end - close - 2);
                if (!label.empty())
                    out.push_back({label, Style::Link, webAddress(address, 0) ? address : ""});
                i = end + 1;
                continue;
            }
        }
        current += s[i++];
    }
    flush(normal());
    return out;
}

// Places spans between left and right from line top y, wrapping at spaces (inside a word only
// when it is longer than a line). Returns how many lines were used.
int flow(Layout& layout, const std::vector<Span>& parts, float left, float right, float y,
         float step) {
    float x = left;
    int lines = 1;
    bool wrapped = false;
    for (const Span& span : parts) {
        const SkFont f = fontFor(span.style);
        const float pad = span.style == Style::Code ? 4.0f : 0.0f;
        std::string run;
        float from = x;
        int link = -1;
        if (!span.link.empty()) {
            link = static_cast<int>(layout.links.size());
            layout.links.push_back(span.link);
        }
        const auto flush = [&] {
            if (run.empty()) return;
            if (pad > 0) {
                const float w = textWidth(run, f);
                layout.boxes.push_back({from, y + (step - textSize - 6) / 2, w + pad * 2,
                                        textSize + 6, Shape::Chip});
            }
            layout.words.push_back({from + pad, y, run, span.style, wrapped, span.token, link});
            wrapped = false;
            run.clear();
        };
        const auto newLine = [&] {
            flush();
            y += step;
            x = from = left;
            ++lines;
            wrapped = true;
        };
        x += pad;
        size_t start = 0;
        while (start < span.words.size()) {
            size_t end = span.words.find(' ', start);
            end = end == std::string::npos ? span.words.size() : end + 1;
            std::string word = span.words.substr(start, end - start);
            start = end;
            float w = textWidth(word, f);
            if (x > left + pad && x + w > right) {
                newLine();
                x += pad;
            }
            while (w > right - left && word.size() > 1) {  // A path or URL longer than a line.
                size_t cut = 0;
                float taken = 0;
                while (cut < word.size()) {
                    const size_t next = characterEnd(word, cut);
                    const float wide = textWidth(word.substr(cut, next - cut), f);
                    if (cut > 0 && x + taken + wide > right) break;
                    taken += wide;
                    cut = next;
                }
                run += word.substr(0, cut);
                word.erase(0, cut);
                newLine();
                w = textWidth(word, f);
            }
            run += word;
            x += w;
        }
        flush();
        x += pad;
    }
    return lines;
}

bool tableRow(const std::string& row) {
    const size_t at = row.find_first_not_of(' ');
    return at != std::string::npos && row[at] == '|';
}

std::vector<std::string> cells(const std::string& row) {
    std::vector<std::string> out;
    size_t start = row.find('|') + 1;
    while (start < row.size()) {
        size_t end = row.find('|', start);
        if (end == std::string::npos) end = row.size();
        std::string cell = row.substr(start, end - start);
        cell.erase(0, cell.find_first_not_of(' '));
        cell.erase(cell.find_last_not_of(' ') + 1);
        out.push_back(std::move(cell));
        start = end + 1;
    }
    return out;
}

// A table with a bold heading row and a rule under every row. Returns its height.
float table(Layout& layout, const std::vector<std::string>& rows, float left, float width,
            float y) {
    std::vector<std::vector<std::string>> grid;
    size_t columns = 0;
    for (const std::string& row : rows) {
        if (row.find_first_not_of("|-: ") == std::string::npos) continue;  // The |---| line.
        grid.push_back(cells(row));
        columns = std::max(columns, grid.back().size());
    }
    if (!columns) return 0;
    std::vector<float> wide(columns, 40);
    for (const auto& row : grid)
        for (size_t c = 0; c < row.size(); ++c)
            wide[c] = std::max(wide[c], textWidth(row[c], font(textSize, true)) + 24);
    float total = 0;
    for (const float w : wide) total += w;
    for (float& w : wide) w *= width / total;

    const float top = y;
    for (size_t r = 0; r < grid.size(); ++r) {
        int lines = 1;
        float x = left;
        for (size_t c = 0; c < columns; ++c) {
            if (c < grid[r].size())
                lines = std::max(lines, flow(layout, spans(grid[r][c], r ? Style::Body : Style::Strong),
                                             x, x + wide[c] - 16, y + 11, lineHeight()));
            x += wide[c];
        }
        y += lines * lineHeight() + 22;
        layout.boxes.push_back({left, y - 0.5f, width, 1, Shape::Rule});
    }
    return y - top;
}

std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> rows;
    size_t start = 0;
    while (start <= s.size()) {
        size_t end = s.find('\n', start);
        if (end == std::string::npos) end = s.size();
        std::string row = s.substr(start, end - start);
        std::erase(row, '\r');
        for (size_t tab; (tab = row.find('\t')) != std::string::npos;) row.replace(tab, 1, "    ");
        rows.push_back(std::move(row));
        start = end + 1;
    }
    return rows;
}

bool fence(const std::string& row) {
    const size_t at = row.find_first_not_of(' ');
    return at != std::string::npos && row.compare(at, 3, "```") == 0;
}

// A step as the chat words it: what was done, to what, and its icon.
struct Step {
    std::string verb, detail;
    Icon icon = kTerminal;
    int kind = 4;  // Command, read, edit, search, other.
};

Step stepOf(const std::string& message) {
    const std::string row = message.substr(0, message.find('\n'));
    const size_t cut = row.find("  ");
    const std::string name = row.substr(0, cut);
    std::string what = cut == std::string::npos ? "" : row.substr(cut + 2);
    const auto file = [&] {
        const size_t slash = what.find_last_of("\\/");
        return slash == std::string::npos ? what : what.substr(slash + 1);
    };
    if (name == "Bash" || name == "PowerShell" || name == "Run") {
        // The folder it changed to first says nothing.
        if (what.rfind("cd ", 0) == 0) {
            const size_t and_ = what.find("&& "), then = what.find("; ");
            const size_t end = std::min(and_, then);
            if (end != std::string::npos) what.erase(0, end + (end == and_ ? 3 : 2));
        }
        // A command's description ("Run the unit tests") is already a sentence.
        const std::string first = what.substr(0, what.find(' '));
        if (first.size() < what.size() && isupper(static_cast<unsigned char>(first[0])) &&
            first.find_first_of("-./\\$=") == std::string::npos)
            return {what, "", kTerminal, 0};
        return {what.empty() ? "Ran a command" : "Ran", what, kTerminal, 0};
    }
    if (name == "Read") return {"Read", file(), kFolder, 1};
    if (name == "Edit" || name == "MultiEdit" || name == "NotebookEdit")
        return {"Edited", file(), kCompose, 2};
    if (name == "Write") return {"Wrote", file(), kCompose, 2};
    if (name == "Grep" || name == "Glob" || name == "WebSearch")
        return {"Searched", what, kSearch, 3};
    return {name, what, kBot, 4};
}

// "Ran 3 commands, read 2 files".
std::string summary(const Model& model, int from, int count) {
    int of[5] = {};
    for (int i = from; i < from + count; ++i) ++of[stepOf(model.messages[i].text).kind];
    static constexpr const char* kWords[5][3] = {{"ran ", " command", " commands"},
                                                 {"read ", " file", " files"},
                                                 {"edited ", " file", " files"},
                                                 {"made ", " search", " searches"},
                                                 {"used ", " tool", " tools"}};
    std::string out;
    for (int k = 0; k < 5; ++k) {
        if (!of[k]) continue;
        out += (out.empty() ? "" : ", ") + std::string(kWords[k][0]) + std::to_string(of[k]) +
               kWords[k][of[k] == 1 ? 1 : 2];
    }
    if (!out.empty()) out[0] = static_cast<char>(toupper(out[0]));
    return out;
}

Layout build(const Message& message, float width, bool copy) {
    Layout layout;
    layout.source = message.text;
    layout.role = message.role;
    layout.copy = copy;
    const float step = lineHeight();

    if (message.role == Role::Tool) {
        const Step done = stepOf(message.text);
        layout.step = done.icon;
        layout.words.push_back({26, 0, fit(done.verb, fontFor(Style::Tool), width - 26), Style::Tool});
        const float from = 26 + textWidth(layout.words.back().words, fontFor(Style::Tool)) + 8;
        if (!done.detail.empty() && width - from > 40)
            layout.words.push_back(
                {from, 0, fit(done.detail, fontFor(Style::Detail), width - from), Style::Detail});
        layout.height = step + 6;
        return layout;
    }
    const bool user = message.role == Role::User;
    const float right = user ? width * 0.8f - 32 : width;
    const Style base = message.role == Role::Error ? Style::Error : Style::Body;
    const auto [body, files] =
        user ? splitAttachments(message.text)
             : std::pair<std::string, std::vector<std::string>>{message.text, {}};
    const std::vector<std::string> rows = split(body);
    float y = 0;
    bool gap = false;  // A blank line separates paragraphs by less than a whole line.
    for (size_t i = 0; i < rows.size(); ++i) {
        std::string row = rows[i];
        const size_t indent = row.find_first_not_of(' ');
        if (indent == std::string::npos) {
            gap = y > 0;
            continue;
        }
        if (gap) y += 18;
        gap = false;

        if (fence(row)) {
            const std::string language = row.substr(indent + 3);
            const float top = y + 8;
            layout.codes.push_back(top);
            const size_t box = layout.boxes.size();
            layout.boxes.push_back({0, top, right, 0, Shape::CodeBlock});
            layout.words.push_back(
                {14, top + 4, language.empty() ? "code" : language, Style::Label});
            y = top + 36;
            ScanState scan;
            for (++i; i < rows.size() && !fence(rows[i]); ++i) {
                std::vector<Span> parts;
                for (Piece& piece : highlight(rows[i], language, scan))
                    parts.push_back({std::move(piece.text), Style::Block, {}, piece.token});
                if (parts.empty()) y += textSize + 6;
                else y += flow(layout, parts, 14, right - 14, y, textSize + 6) * (textSize + 6);
            }
            y += 14;
            layout.boxes[box].height = y - top;
            y += 14;
            continue;
        }
        if (tableRow(row) && i + 1 < rows.size() && tableRow(rows[i + 1])) {
            std::vector<std::string> block;
            for (; i < rows.size() && tableRow(rows[i]); ++i) block.push_back(rows[i]);
            --i;
            y += table(layout, block, 0, right, y) + 4;
            continue;
        }
        if (row.find_first_not_of("-* ") == std::string::npos && row.size() - indent >= 3) {
            layout.boxes.push_back({0, y + 6, right, 1, Shape::Rule});
            y += 14;
            continue;
        }

        Style style = base;
        float left = 0;
        std::string marker;
        const size_t digits = row.find_first_not_of("0123456789", indent);
        if (row[indent] == '#') {
            row.erase(0, row.find_first_not_of("# ", indent));
            std::erase(row, '*');
            style = Style::Heading;
            if (y > 0) y += 14;
        } else if (row.compare(indent, 2, "- ") == 0 || row.compare(indent, 2, "* ") == 0) {
            left = 24 + indent * 8.0f;
            marker = "\xE2\x80\xA2";
            row.erase(0, indent + 2);
            if (y > 0) y += 8;
        } else if (digits != indent && digits != std::string::npos &&
                   row.compare(digits, 2, ". ") == 0) {
            left = 24 + indent * 8.0f;
            marker = row.substr(indent, digits - indent + 1);
            row.erase(0, digits + 2);
            if (y > 0) y += 8;
        } else if (row.compare(indent, 2, "> ") == 0) {
            left = 16;
            row.erase(0, indent + 2);
            layout.boxes.push_back({0, y, 3, step, Shape::Quote});
        }
        if (!marker.empty())
            layout.words.push_back(
                {left - textWidth(marker, font(textSize)) - 8, y, marker, Style::Body});
        const size_t quote = !layout.boxes.empty() && layout.boxes.back().shape == Shape::Quote &&
                                     layout.boxes.back().y == y
                                 ? layout.boxes.size() - 1
                                 : std::string::npos;
        const int lines = flow(layout, spans(row, style), left, right, y, step);
        if (quote != std::string::npos) layout.boxes[quote].height = lines * step;
        y += lines * step;
    }

    if (user) {  // The bubble is only as wide as its text, against the right edge.
        float used = 0;
        for (const Word& w : layout.words)
            used = std::max(used, w.x + textWidth(w.words, fontFor(w.style)));
        for (const Box& b : layout.boxes)
            if (b.shape != Shape::Chip) used = std::max(used, b.x + b.width);
        const float x = width - used - 36;
        for (Word& w : layout.words) w.x += x + 18, w.y += 14;
        for (Box& b : layout.boxes) b.x += x + 18, b.y += 14;
        for (float& c : layout.codes) c += 14;
        layout.boxes.insert(layout.boxes.begin(), {x, 0, used + 36, y + 28, Shape::Bubble});
        float top = y + 28 + 8, edge = width;
        float tall = 0;
        for (const std::string& path : files) {  // Right-aligned, wrapping upwards from the right.
            const bool image = isImage(path);
            const float w = image ? 150.0f : 200.0f, h = image ? 110.0f : 44.0f;
            if (edge - w < width * 0.2f) edge = width, top += tall + 8, tall = 0;
            layout.files.push_back({SkRect::MakeXYWH(edge - w, top, w, h), path});
            edge -= w + 8;
            tall = std::max(tall, h);
        }
        layout.height = (files.empty() ? y + 28 : top + tall) + 36;
        return layout;
    }
    layout.height = y + (copy ? 56 : 18);
    return layout;
}

// A row of the conversation: a message, or the line that folds a turn's steps away.
struct Item {
    int message;  // Or the turn's first message.
    bool work = false;
    bool copy = false;
    std::string label;
    float space = 0;  // Above it.
    int group = -1;   // A row summing up a run of steps: its key in openWork.
    bool agent = false;  // A subagent's card.
};

constexpr float kWaitHeight = 36;
constexpr int kGroupKeys = 1 << 24;  // Keeps step groups apart from turns in openWork.
constexpr int kAgentKeys = 2 << 24;  // ... and opened subagents apart from both.

std::string duration(long long ms) {
    const long long seconds = ms / 1000;
    if (seconds < 60) return std::to_string(seconds) + "s";
    if (seconds < 3600)
        return std::to_string(seconds / 60) + "m " + std::to_string(seconds % 60) + "s";
    return std::to_string(seconds / 3600) + "h " + std::to_string(seconds / 60 % 60) + "m";
}

// The commands the open conversation is still waiting on.
const std::vector<Pending>* commandsOf(const Model& model) {
    if (model.runningHere) return &model.commands;
    const Live* session = liveShown(model);
    return session ? &session->pending : nullptr;
}

// Whether a step is one of them, which has its own card and has not "run" yet.
bool unfinished(const Model& model, const Message& step) {
    if (const auto* waits = commandsOf(model))
        for (const Pending& p : *waits)
            if (step.at == p.since || step.text.find(p.what) != std::string::npos) return true;
    return false;
}

std::vector<Item> itemsOf(const Model& model) {
    std::vector<Item> items;
    const int count = static_cast<int>(model.messages.size());
    for (int start = 0; start < count;) {
        if (model.messages[start].role == Role::User) {
            items.push_back({start++});
            continue;
        }
        int end = start, lastTool = -1, steps = 0;
        for (; end < count && model.messages[end].role != Role::User; ++end)
            if (model.messages[end].role == Role::Tool) lastTool = end, ++steps;
        const Live* session = liveShown(model);
        const bool live = end == count && (model.runningHere || (session && session->status != "idle"));
        const bool fold = model.showTools && !live && lastTool >= 0;
        if (fold) {
            const long long from = start > 0 ? model.messages[start - 1].at : 0;
            const long long to = model.messages[end - 1].at;
            items.push_back({start, true, false,
                             from > 0 && to - from >= 1000
                                 ? "Worked for " + duration(to - from)
                                 : "Worked through " + std::to_string(steps) +
                                       (steps == 1 ? " step" : " steps")});
        }
        const bool open = std::find(model.openWork.begin(), model.openWork.end(), start) !=
                          model.openWork.end();
        for (int i = start, shownUpTo = start; i < end; ++i) {
            const Role role = model.messages[i].role;
            if (role == Role::Tool && !model.showTools) continue;
            if (fold && !open && i <= lastTool && role != Role::Error && role != Role::Agent) continue;
            if (role == Role::Agent) {  // Never folded away.
                Item card{i};
                card.agent = true;
                card.space = !items.empty() && !items.back().agent ? 10.0f : 0.0f;
                items.push_back(std::move(card));
                continue;
            }
            // Steps in a row become one line that opens; a running turn keeps the latest in view.
            if (role == Role::Tool && i >= shownUpTo) {
                int next = i;
                while (next < end && model.messages[next].role == Role::Tool) ++next;
                shownUpTo = next;
                if (next - i > 1) {
                    Item row{i, false, false, summary(model, i, next - i)};
                    row.group = kGroupKeys + i;
                    items.push_back(std::move(row));
                    const bool expanded = std::find(model.openWork.begin(), model.openWork.end(),
                                                    kGroupKeys + i) != model.openWork.end();
                    if (!expanded) {
                        i = live && next == end ? next - 2 : next - 1;
                        continue;
                    }
                }
            }
            if (role == Role::Tool && live && unfinished(model, model.messages[i])) continue;
            const bool afterStep = !items.empty() && !items.back().work && role != Role::Tool &&
                                   (items.back().group >= 0 ||
                                    model.messages[items.back().message].role == Role::Tool);
            items.push_back({i, false, !live && i == end - 1 && role == Role::Assistant, {},
                             afterStep ? 18.0f : 0.0f});
        }
        start = end;
    }
    return items;
}

std::vector<Layout> layouts;  // By message.

bool before(const Caret& a, const Caret& b) {
    if (a.message != b.message) return a.message < b.message;
    if (a.word != b.word) return a.word < b.word;
    return a.offset < b.offset;
}

// How far into a word the selection starts and ends, or false if it misses the word.
bool selected(const Model& model, int message, int word, size_t length, size_t& from, size_t& to) {
    Caret lo = model.selectFrom, hi = model.selectTo;
    if (lo.message < 0 || hi.message < 0) return false;
    if (before(hi, lo)) std::swap(lo, hi);
    const Caret start{message, word, 0};
    const Caret end{message, word, static_cast<int>(length)};
    if (!before(lo, end) || !before(start, hi)) return false;
    from = before(start, lo) ? std::min(length, static_cast<size_t>(lo.offset)) : 0;
    to = before(hi, end) ? std::min(length, static_cast<size_t>(hi.offset)) : length;
    return to > from;
}

void drawLayout(View& view, const Layout& layout, int index, float x, float at,
                const SkRect& clip) {
    SkCanvas& canvas = view.canvas;
    for (const Box& b : layout.boxes) {
        const SkRect r = SkRect::MakeXYWH(x + b.x, at + b.y, b.width, b.height);
        if (r.bottom() < clip.top() || r.top() > clip.bottom()) continue;
        switch (b.shape) {
            case Shape::Bubble: round(canvas, r, 18, colors().raised); break;
            case Shape::CodeBlock: box(canvas, r, 12, colors().card, colors().border); break;
            case Shape::Chip: round(canvas, r, 5, colors().raised); break;
            case Shape::Rule: canvas.drawRect(r, fill(colors().border)); break;
            case Shape::Quote: round(canvas, r, 1.5f, colors().border); break;
        }
    }
    for (int k = 0; k < static_cast<int>(layout.words.size()); ++k) {
        const Word& w = layout.words[k];
        const float y = at + w.y;
        if (y + lineHeight() < clip.top() || y > clip.bottom()) continue;
        if (w.style != Style::Label) {
            const SkFont f = fontFor(w.style);
            const float tall = w.style == Style::Block ? textSize + 6 : lineHeight();
            const SkRect r = SkRect::MakeXYWH(x + w.x, y, textWidth(w.words, f), tall);
            view.frame.words.push_back({r, index, k});
            size_t from = 0, to = 0;
            if (selected(view.model, index, k, w.words.size(), from, to))
                canvas.drawRect(SkRect::MakeLTRB(r.left() + textWidth(w.words.substr(0, from), f), r.top(),
                                                 r.left() + textWidth(w.words.substr(0, to), f), r.bottom()),
                                fill(faded(colors().accent, 0.45f)));
        }
        const bool small = w.style == Style::Label;
        const float baseline = y + (small ? 16.0f
                                    : w.style == Style::Block ? textSize
                                                              : (lineHeight() + textSize * 0.72f) / 2);
        if (w.style == Style::Tool) icon(canvas, layout.step, x + 1, baseline - 12, 14, colors().dim);
        const SkColor ink = w.style == Style::Tool || small ? colors().muted
                            : w.style == Style::Detail      ? colors().dim
                            : w.style == Style::Error       ? colors().error
                            : w.style == Style::Link        ? colors().link
                            : w.style == Style::Block       ? tokenColor(w.token)
                            : w.link >= 0                   ? colors().link
                                                            : colors().text;
        text(canvas, w.words, x + w.x, baseline, fontFor(w.style), ink);
        if (w.link >= 0) {
            const SkRect r = SkRect::MakeXYWH(x + w.x, y, textWidth(w.words, fontFor(w.style)),
                                              w.style == Style::Block ? textSize + 6 : lineHeight());
            const bool hot = view.hit(r, Action::OpenLink, static_cast<int>(view.frame.links.size()),
                                      true, &clip);
            view.frame.links.push_back(layout.links[w.link]);
            canvas.drawRect(SkRect::MakeXYWH(r.left(), baseline + 2, r.width(), 1),
                            fill(faded(ink, hot ? 1.0f : 0.4f)));
        }
    }
    for (const auto& [where, path] : layout.files) {
        const SkRect r = where.makeOffset(x, at);
        if (r.bottom() < clip.top() || r.top() > clip.bottom()) continue;
        attachment(canvas, path, r);
        if (isImage(path)) {
            view.hit(r, Action::OpenImage, static_cast<int>(view.frame.files.size()), true, &clip);
            view.frame.files.push_back(path);
        }
    }
    const auto copyButton = [&](float left, float top, Action action, int arg) {
        const SkRect r = SkRect::MakeXYWH(left, top, 24, 24);
        if (r.bottom() < clip.top() || r.top() > clip.bottom()) return;
        if (view.hit(r, action, arg, true, &clip)) round(canvas, r, 6, view.hover(colors().raised));
        icon(canvas, kCopy, r.left() + 5, r.top() + 5, 14, colors().muted);
    };
    const float right = layout.role == Role::User ? layout.boxes.front().width : 0;
    for (size_t n = 0; n < layout.codes.size(); ++n) {
        const float edge = layout.role == Role::User
                               ? layout.boxes.front().x + right - 16
                               : layout.boxes.empty() ? 0 : -1;
        float wide = 0;
        for (const Box& b : layout.boxes)
            if (b.shape == Shape::CodeBlock && b.y == layout.codes[n]) wide = b.x + b.width;
        copyButton(x + (edge > 0 ? edge : wide) - 30, at + layout.codes[n] + 4, Action::CopyCode,
                   index * 64 + static_cast<int>(n));
    }
    if (layout.copy) copyButton(x - 4, at + layout.height - 40, Action::CopyMessage, index);
}

// The height of the card for a session's question.
float questionHeight(const Model& model) {
    return 24 + model.question.size() * 20.0f + model.answers.size() * 38.0f;
}

// What Claude is asking, with its answers as buttons.
void questionCard(View& view, float x, float y, float width, const SkRect& clip) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    box(canvas, SkRect::MakeXYWH(x, y, width, questionHeight(model)), 12, colors().card,
        colors().warning);
    float at = y + 14;
    for (size_t i = 0; i < model.question.size(); ++i, at += 20) {
        const SkFont f = font(13, i == 0);
        text(canvas, fit(model.question[i], f, width - 32), x + 16, at + 14, f,
             i == 0 ? colors().text : colors().muted);
    }
    for (size_t i = 0; i < model.answers.size(); ++i, at += 38) {
        const SkRect r = SkRect::MakeXYWH(x + 12, at + 4, width - 24, 32);
        const bool hot = view.hit(r, Action::Answer, static_cast<int>(i), true, &clip);
        box(canvas, r, 8, hot ? colors().raisedHover : colors().raised, colors().border);
        text(canvas, fit(model.answers[i].second, font(13), width - 56), x + 26, at + 25, font(13),
             colors().text);
    }
}

const Subagent* subagentOf(const Model& model, const Message& message) {
    for (const Subagent& s : model.subagents)
        if (s.call == message.call) return &s;
    return nullptr;
}

// A subagent's report as plain lines that fit, the first few of them.
std::vector<std::string> wrapped(const std::string& text, const SkFont& f, float width, size_t most) {
    std::vector<std::string> out;
    std::string line, word;
    const auto put = [&] {
        if (word.empty()) return;
        const std::string longer = line.empty() ? word : line + " " + word;
        if (!line.empty() && textWidth(longer, f) > width) out.push_back(line), line = word;
        else line = longer;
        word.clear();
    };
    for (const char c : text) {
        if (out.size() >= most) break;
        if (c == ' ' || c == '\r' || c == '\n') put();
        else word += c;
        if (c == '\n' && !line.empty()) out.push_back(line), line.clear();
    }
    put();
    if (!line.empty()) out.push_back(line);
    if (out.size() > most) out.resize(most);
    if (out.size() == most) out.back() += " \xE2\x80\xA6";
    for (std::string& one : out) one = fit(one, f, width);
    return out;
}

constexpr float kAgentHeight = 52, kAgentRow = 20;

bool agentOpen(const Model& model, int index) {
    return std::find(model.openWork.begin(), model.openWork.end(), kAgentKeys + index) !=
           model.openWork.end();
}

// agent is null until its record has been read.
float agentHeight(const Subagent* agent, bool open, float width) {
    float height = kAgentHeight;
    if (agent && open) {
        height += 8 + agent->recent.size() * kAgentRow;
        if (agent->steps > static_cast<int>(agent->recent.size())) height += kAgentRow;
        if (!agent->report.empty())
            height += 10 + wrapped(agent->report, font(13), width - 32, 14).size() * kAgentRow;
    }
    return height + 8;
}

// What it was asked to do, how it is going, and when opened, its steps and what it reported.
// A click on its head gives back action and arg; at is when it was started, if its record can't say.
void agentCard(View& view, const Subagent* agent, const std::string& title, long long started, bool opened,
               Action action, int arg, float x, float y, float width, const SkRect& clip) {
    SkCanvas& canvas = view.canvas;
    const bool open = agent && opened;
    const float height = agentHeight(agent, open, width) - 8;
    const SkRect head = SkRect::MakeXYWH(x, y, width, kAgentHeight);
    const bool hot = agent && view.hit(head, action, arg, true, &clip);
    box(canvas, SkRect::MakeXYWH(x, y, width, height), 10, colors().card, colors().border);
    if (hot) round(canvas, head.makeInset(1, 1), 9, view.hover(colors().raised));

    const bool running = agent && agent->running;
    icon(canvas, kSliders, x + 14, y + 18, 16, running ? colors().accent : colors().muted);
    std::string status;
    if (running) {
        const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::system_clock::now().time_since_epoch())
                                  .count();
        status = "Working  " + duration(std::max(0LL, now - (agent->since ? agent->since : started)));
    } else if (agent) {
        status = agent->done ? "Done" : "Stopped";
        if (agent->until - agent->since >= 1000) status += " in " + duration(agent->until - agent->since);
    }
    const float right = x + width - (agent ? 34.0f : 14.0f);
    textRight(canvas, status, right, y + 23, font(12.5f, running), running ? colors().accent : colors().muted);
    const float room = right - x - 44 - textWidth(status, font(12.5f, running)) - 12;
    text(canvas, fit(title, font(13.5f, true), room), x + 40, y + 23, font(13.5f, true), colors().text);
    std::string under = "Subagent";
    if (agent && !agent->type.empty()) under += "  \xC2\xB7  " + agent->type;
    if (agent && agent->steps)
        under += "  \xC2\xB7  " + std::to_string(agent->steps) + (agent->steps == 1 ? " step" : " steps");
    if (running && !agent->recent.empty()) under += "  \xC2\xB7  " + agent->recent.back();
    text(canvas, fit(under, font(12), width - 54), x + 40, y + 41, font(12), colors().muted);
    if (agent) {
        canvas.save();
        canvas.rotate(open ? 0.0f : -90.0f, x + width - 18, y + 19);
        icon(canvas, kChevronDown, x + width - 25, y + 12, 14, colors().muted);
        canvas.restore();
    }
    if (!open) return;
    line(canvas, x + 12, y + kAgentHeight + 0.5f, x + width - 12, y + kAgentHeight + 0.5f);
    float at = y + kAgentHeight + 4;
    const auto row = [&](const std::string& words, SkColor ink) {
        text(canvas, fit(words, font(13), width - 32), x + 16, at + 14, font(13), ink);
        at += kAgentRow;
    };
    if (agent->steps > static_cast<int>(agent->recent.size()))
        row(std::to_string(agent->steps - static_cast<int>(agent->recent.size())) + " earlier steps", colors().dim);
    for (const std::string& step : agent->recent) row(step, colors().muted);
    if (!agent->report.empty()) {
        at += 10;
        for (const std::string& words : wrapped(agent->report, font(13), width - 32, 14))
            row(words, colors().text);
    }
}

}  // namespace

void drawAgents(View& view, const SkRect& area) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const SkRect clip = SkRect::MakeLTRB(area.left() + 1, area.top() + 44, area.right(), area.bottom());
    const float x = area.left() + 14, width = area.width() - 28;
    view.frame.paneMax = 0;
    if (model.subagents.empty()) {
        text(canvas, "No subagents in this chat.", x, clip.top() + 24, font(13), colors().muted);
        return;
    }
    canvas.save();
    canvas.clipRect(clip);
    float y = clip.top() + 6 - model.paneScroll;
    for (size_t i = 0; i < model.subagents.size(); ++i) {
        const Subagent& agent = model.subagents[i];
        const bool open = agent.call == model.openAgent;
        const float tall = agentHeight(&agent, open, width);
        if (y + tall >= clip.top() && y <= clip.bottom())
            agentCard(view, &agent, agent.about.empty() ? "Subagent" : agent.about, agent.since, open,
                      Action::PickAgent, static_cast<int>(i), x, y, width, clip);
        y += tall;
    }
    canvas.restore();
    view.frame.paneMax = std::max(0.0f, y + model.paneScroll - clip.bottom() + 8);
}

std::string codeBlock(const std::string& message, int n) {
    const std::vector<std::string> rows = split(message);
    std::string out;
    bool inside = false;
    int block = -1;
    for (const std::string& row : rows) {
        if (fence(row)) {
            if (inside && block == n) break;
            inside = !inside;
            block += inside;
        } else if (inside && block == n) {
            out += row + '\n';
        }
    }
    return out;
}

Caret textAt(const Frame& frame, float x, float y) {
    const Frame::Word* best = nullptr;
    float bestDown = 0, bestAcross = 0;
    for (const Frame::Word& w : frame.words) {
        const float down = std::max({w.bounds.top() - y, y - w.bounds.bottom(), 0.0f});
        const float across = std::max({w.bounds.left() - x, x - w.bounds.right(), 0.0f});
        if (!best || down < bestDown || (down == bestDown && across < bestAcross))
            best = &w, bestDown = down, bestAcross = across;
    }
    if (!best || best->message >= static_cast<int>(layouts.size())) return {};
    const Word& word = layouts[best->message].words[best->word];
    Caret caret{best->message, best->word, 0};
    if (y < best->bounds.top()) return caret;
    if (y > best->bounds.bottom()) {
        caret.offset = static_cast<int>(word.words.size());
        return caret;
    }
    const SkFont f = fontFor(word.style);
    float previous = 0;
    for (size_t i = 0; i < word.words.size();) {
        const size_t next = characterEnd(word.words, i);
        const float wide = textWidth(word.words.substr(0, next), f);
        if (x - best->bounds.left() < (previous + wide) / 2) break;
        previous = wide;
        caret.offset = static_cast<int>(i = next);
    }
    return caret;
}

std::string selectedText(const Model& model) {
    std::string out;
    int lastMessage = -1;
    float lastY = 0;
    for (const Item& item : itemsOf(model)) {
        if (item.work || item.group >= 0 || item.message >= static_cast<int>(layouts.size())) continue;
        const Layout& layout = layouts[item.message];
        for (int k = 0; k < static_cast<int>(layout.words.size()); ++k) {
            const Word& w = layout.words[k];
            size_t from = 0, to = 0;
            if (w.style == Style::Label ||
                !selected(model, item.message, k, w.words.size(), from, to))
                continue;
            if (!out.empty()) {
                if (item.message != lastMessage) out += "\n\n";
                else if (std::fabs(w.y - lastY) < 1) out += out.back() == ' ' || layout.words[k - 1].x + textWidth(layout.words[k - 1].words, fontFor(layout.words[k - 1].style)) + 12 > w.x ? "" : "\t";
                else if (!w.wrapped) out += '\n';
            }
            out += w.words.substr(from, to - from);
            lastMessage = item.message;
            lastY = w.y;
        }
    }
    return out;
}

// Which of the reply checkpoints belongs under which message: the first one you sent once it
// was taken. Both lists are in time order.
std::vector<std::pair<int, int>> checkpointRows(const Model& model) {
    std::vector<std::pair<int, int>> rows;  // Message and checkpoint.
    size_t turn = 0;
    for (int i = 0; i < static_cast<int>(model.messages.size()) && turn < model.turns.size(); ++i) {
        const Message& message = model.messages[i];
        if (message.role != Role::User || !message.at) continue;
        while (turn < model.turns.size() && model.turns[turn].at + 120000 < message.at) ++turn;
        if (turn < model.turns.size() && message.at >= model.turns[turn].at - 10000)
            rows.emplace_back(i, static_cast<int>(turn++));
    }
    return rows;
}

// Under a message: what its reply changed, and the way back to before it.
void checkpointRow(View& view, int turn, float right, float y, const SkRect& clip) {
    SkCanvas& canvas = view.canvas;
    const Checkpoint& point = view.model.turns[turn];
    const bool sure = view.model.confirmRewind == point.at;
    const SkFont f = font(12.5f);
    const std::string back = sure ? point.cut ? "Rewind files and chat? Click again"
                                              : "Restore files? Click again"
                                  : point.cut ? "Rewind to here" : "Restore files";
    const SkRect rewind = SkRect::MakeXYWH(right - textWidth(back, f) - 16, y, textWidth(back, f) + 16, 24);
    if (view.hit(rewind, Action::Rewind, turn, true, &clip))
        round(canvas, rewind, 7, view.hover(colors().raised));
    text(canvas, back, rewind.left() + 8, y + 16.5f, f, sure ? colors().warning : colors().muted);
    if (!point.files) return;
    const std::string what = std::to_string(point.files) + (point.files == 1 ? " file" : " files") + " changed";
    const std::string added = "+" + std::to_string(point.added), removed = "-" + std::to_string(point.removed);
    const float wide = textWidth(what, f) + textWidth(added, f) + textWidth(removed, f) + 34;
    const SkRect files = SkRect::MakeXYWH(rewind.left() - wide - 8, y, wide, 24);
    if (view.hit(files, Action::ViewTurn, turn, true, &clip))
        round(canvas, files, 7, view.hover(colors().raised));
    float at = files.left() + 8;
    text(canvas, what, at, y + 16.5f, f, colors().muted);
    at += textWidth(what, f) + 10;
    text(canvas, added, at, y + 16.5f, f, colors().success);
    text(canvas, removed, at + textWidth(added, f) + 8, y + 16.5f, f, colors().error);
}

float drawChat(View& view, float x, float top, float bottom, float width, float barRight) {
    static float laidOutAt = 0;
    static float laidOutSize = 0;
    const Model& model = view.model;
    constexpr float kSizes[] = {13, 14, 15.5f, 17};
    textSize = kSizes[model.textSize & 3];
    if (laidOutAt != width || laidOutSize != textSize) {
        layouts.clear();
        laidOutAt = width;
        laidOutSize = textSize;
    }
    layouts.resize(model.messages.size());

    constexpr float kWorkHeight = 54;
    const float groupHeight = lineHeight() + 8;
    const std::vector<Item> items = itemsOf(model);
    float height = 32;  // Room above the first row and below the last.
    const std::vector<std::pair<int, int>> points = checkpointRows(view.model);
    for (const Item& item : items) {
        if (item.work) {
            height += kWorkHeight;
            continue;
        }
        if (item.group >= 0) {
            height += groupHeight;
            continue;
        }
        if (item.agent) {
            layouts[item.message] = {};
            height += item.space + agentHeight(subagentOf(model, model.messages[item.message]),
                                               agentOpen(model, item.message), width);
            continue;
        }
        // Rebuild only the messages that changed; a streaming reply changes just the last one.
        const Message& message = model.messages[item.message];
        Layout& layout = layouts[item.message];
        if (layout.height == 0 || layout.role != message.role || layout.copy != item.copy ||
            layout.source != message.text)
            layout = build(message, width, item.copy);
        height += item.space + layout.height;
    }
    const Live* session = liveShown(model);
    const bool elsewhere = !model.runningHere && session && session->status != "idle";
    if (model.runningHere || elsewhere) height += lineHeight() + 8;  // The "Working" line.
    // Commands still running, a session's background ones included when it is otherwise idle.
    const std::vector<Pending>* waits = commandsOf(model);
    const int shownWaits = waits ? std::min<int>(4, static_cast<int>(waits->size())) : 0;
    const int moreWaits = waits ? static_cast<int>(waits->size()) - shownWaits : 0;
    height += shownWaits * kWaitHeight + (moreWaits ? lineHeight() : 0) + (shownWaits ? 8 : 0);
    const bool read = elsewhere && model.activityOf == session->id;
    const bool question = read && session->status == "waiting" && !model.answers.empty();
    if (question) height += questionHeight(model) + 12;
    SkCanvas& canvas = view.canvas;
    const float space = bottom - top;
    const float most = std::max(0.0f, height - space);
    const float scroll = std::clamp(model.motion.chatScroll, 0.0f, most);
    // Short threads start at the top; long ones show their end.
    float at = top - (most - scroll) + 12;

    const SkRect clip = SkRect::MakeLTRB(x - 10, top, x + width + 10, bottom);
    view.frame.chat = clip;
    canvas.save();
    canvas.clipRect(clip);
    for (const Item& item : items) {
        if (item.work) {
            if (at + kWorkHeight >= top && at <= bottom) {
                const SkRect r = SkRect::MakeXYWH(x, at, width, 30);
                const bool hot = view.hit(r, Action::ToggleWork, item.message, true, &clip);
                const bool open = std::find(model.openWork.begin(), model.openWork.end(),
                                            item.message) != model.openWork.end();
                const SkFont f = font(textSize);
                const SkColor ink = hot ? colors().text : colors().muted;
                text(canvas, item.label, x, at + 20, f, ink);
                const float chevron = x + textWidth(item.label, f) + 6;
                canvas.save();
                canvas.rotate(open ? 0.0f : -90.0f, chevron + 7, at + 15);
                icon(canvas, kChevronDown, chevron, at + 8, 14, ink);
                canvas.restore();
                line(canvas, x, at + 34.5f, x + width, at + 34.5f);
            }
            at += kWorkHeight;
            continue;
        }
        if (item.group >= 0) {
            if (at + groupHeight >= top && at <= bottom) {
                const SkFont f = font(textSize - 1);
                const float chevron = x + 26 + textWidth(item.label, f) + 6;
                const SkRect r = SkRect::MakeLTRB(x, at, chevron + 20, at + lineHeight());
                const bool hot = view.hit(r, Action::ToggleWork, item.group, true, &clip);
                const bool open = std::find(model.openWork.begin(), model.openWork.end(),
                                            item.group) != model.openWork.end();
                const SkColor ink = hot ? colors().text : colors().muted;
                const float middle = at + lineHeight() / 2;
                icon(canvas, kSliders, x + 1, middle - 7, 14, colors().dim);
                text(canvas, item.label, x + 26, middle + textSize * 0.34f, f, ink);
                canvas.save();
                canvas.rotate(open ? 0.0f : -90.0f, chevron + 7, middle);
                icon(canvas, kChevronDown, chevron, middle - 7, 14, ink);
                canvas.restore();
            }
            at += groupHeight;
            continue;
        }
        if (item.agent) {
            at += item.space;
            const Message& message = model.messages[item.message];
            const Subagent* agent = subagentOf(model, message);
            const bool opened = agentOpen(model, item.message);
            const float tall = agentHeight(agent, opened, width);
            if (at + tall >= top && at <= bottom)
                agentCard(view, agent, message.text, message.at, opened, Action::ToggleWork,
                          kAgentKeys + item.message, x, at, width, clip);
            at += tall;
            continue;
        }
        const Layout& layout = layouts[item.message];
        at += item.space;
        if (at + layout.height >= top && at <= bottom) {
            drawLayout(view, layout, item.message, x, at, clip);
            const auto point = std::lower_bound(points.begin(), points.end(),
                                                std::pair<int, int>{item.message, 0});
            if (point != points.end() && point->first == item.message)
                checkpointRow(view, point->second, x + width, at + layout.height - 32, clip);
        }
        at += layout.height;
    }
    if (shownWaits) {
        const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::system_clock::now().time_since_epoch())
                                  .count();
        at += 8;
        for (int i = 0; i < shownWaits; ++i, at += kWaitHeight) {
            const Pending& p = (*waits)[i];
            const SkRect r = SkRect::MakeXYWH(x, at, width, kWaitHeight - 6);
            box(canvas, r, 8, colors().card, colors().border);
            icon(canvas, kTerminal, x + 10, r.centerY() - 7, 14, colors().accent);
            const std::string time = (p.background ? "in background  " : "") +
                                     duration(std::max(0LL, now - p.since));
            const SkFont small = font(textSize - 2);
            textRight(canvas, time, r.right() - 12, r.centerY() + 4, small, colors().muted);
            const SkFont mono = font(textSize - 2);
            text(canvas, fit(p.what, mono, width - 60 - textWidth(time, small)), x + 32,
                 r.centerY() + 4, mono, colors().text);
        }
        if (moreWaits) {
            text(canvas, "and " + std::to_string(moreWaits) + " more", x, at + textSize,
                 font(textSize - 2), colors().muted);
            at += lineHeight();
        }
    }
    if (model.runningHere) {
        const char* dots[] = {".", "..", "..."};
        text(canvas,
             "Working" + std::string(dots[model.runSeconds % 3]) + "  " +
                 std::to_string(model.runSeconds) + "s",
             x, at + textSize + 4, font(textSize - 1), colors().muted);
    } else if (elsewhere) {
        const bool asking = session->status == "waiting";
        const std::string line = asking   ? "Claude needs your answer"
                                 : read && !model.activity.empty() ? model.activity
                                 : session->status == "shell"      ? "Waiting for a command to finish"
                                                                   : "Working...";
        text(canvas, fit(line, font(textSize - 1), width), x, at + textSize + 4, font(textSize - 1),
             asking ? colors().warning : colors().muted);
        if (question) questionCard(view, x, at + lineHeight() + 8, width, clip);
    }
    canvas.restore();

    view.frame.chatHeight = height;
    if (most > 0) {
        const float thumb = std::max(40.0f, space * space / height);
        view.frame.track = SkRect::MakeXYWH(barRight - 16, top, 16, space);
        view.frame.thumb =
            SkRect::MakeXYWH(barRight - 12, top + (space - thumb) * (most - scroll) / most, 8, thumb);
        round(canvas, SkRect::MakeXYWH(barRight - 12, top, 8, space), 4, faded(colors().muted, 0.12f));
        round(canvas, view.frame.thumb, 4, faded(colors().muted, model.dragging ? 1.0f : 0.75f));
    }
    if (scroll > 120) {
        const SkRect pill = SkRect::MakeXYWH(x + width / 2 - 72, bottom - 38, 144, 30);
        const bool hot = view.hit(pill, Action::ChatBottom);
        box(canvas, pill, 15, hot ? colors().raised : colors().card, colors().border);
        icon(canvas, kChevronDown, pill.left() + 14, pill.top() + 8, 14, colors().muted);
        text(canvas, "Scroll to bottom", pill.left() + 34, pill.top() + 19.5f, font(12.5f),
             colors().text);
    }
    return most;
}

}  // namespace ui
