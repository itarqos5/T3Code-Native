// The card asking to allow a tool, and the menu over the message box.

#include <algorithm>

#include "draw.h"

namespace ui {

// Above the message box, while a reply waits to be allowed. Returns the height used.
// A plan is read in the chat above; the card only asks whether to start on it.
float planCard(View& view, float x, float composerTop, float width, const char* who, Action yes,
               Action no) {
    SkCanvas& canvas = view.canvas;
    const float height = 104;
    const SkRect r = SkRect::MakeXYWH(x + 14, composerTop - height - 8, width - 28, height);
    box(canvas, r, 14, colors().card, colors().accent);
    icon(canvas, kThreads, r.left() + 16, r.top() + 14, 16, colors().accent);
    text(canvas, who + std::string(" has a plan"), r.left() + 42, r.top() + 27, font(13.5f, true),
         colors().text);
    text(canvas, fit("Start building it, or say what to change.", font(12.5f), r.width() - 32),
         r.left() + 16, r.top() + 50, font(12.5f), colors().muted);
    const float top = r.bottom() - 42;
    view.button(SkRect::MakeXYWH(r.right() - 104, top, 92, 30), "Build it", yes, 0, true, true);
    view.button(SkRect::MakeXYWH(r.right() - 234, top, 122, 30), "Keep planning", no, 0, false, true);
    return height + 8;
}

float askCard(View& view, float x, float composerTop, float width) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    if (!model.runningHere && model.thread >= 0 && !model.newThread && !model.planReady.empty() &&
        model.planReady == model.threads[model.thread].source + model.threads[model.thread].id)
        return planCard(view, x, composerTop, width,
                        model.threads[model.thread].source == "codex" ? "Codex" : "The agent",
                        Action::PlanBuild, Action::PlanKeep);
    if (!model.runningHere || model.asks.empty()) return 0;
    if (model.asks.front().tool == "ExitPlanMode")
        return planCard(view, x, composerTop, width, "Claude", Action::AskAllow, Action::AskDeny);
    const Ask& ask = model.asks.front();
    const SkFont mono = monoFont(12);
    const float room = width - 28 - 32;

    std::vector<std::string> rows;
    const size_t columns = static_cast<size_t>(std::max(20.0f, room / textWidth("0", mono)));
    for (size_t at = 0; at < ask.detail.size() && rows.size() < 6;) {
        size_t end = std::min(ask.detail.find('\n', at), ask.detail.size());
        if (end - at > columns) {
            end = at + columns;
            while (end > at && (static_cast<unsigned char>(ask.detail[end]) & 0xC0) == 0x80) --end;
        }
        std::string row = ask.detail.substr(at, end - at);
        std::erase(row, '\r');
        std::replace(row.begin(), row.end(), '\t', ' ');
        rows.push_back(std::move(row));
        at = end + (end < ask.detail.size() && ask.detail[end] == '\n');
        if (rows.size() == 6 && at < ask.detail.size()) rows.back() = "\xE2\x80\xA6";
    }
    const float height = 96 + rows.size() * 18.0f;
    const SkRect r = SkRect::MakeXYWH(x + 14, composerTop - height - 8, width - 28, height);
    box(canvas, r, 14, colors().card, colors().warning);
    icon(canvas, kShield, r.left() + 16, r.top() + 14, 16, colors().warning);
    const bool command = ask.tool == "Bash" || ask.tool == "PowerShell";
    text(canvas, command ? "Claude wants to run a command" : "Claude wants to use " + ask.tool,
         r.left() + 42, r.top() + 27, font(13.5f, true), colors().text);
    if (model.asks.size() > 1)
        textRight(canvas, std::to_string(model.asks.size() - 1) + " more waiting", r.right() - 16,
                  r.top() + 27, font(12), colors().muted);
    float y = r.top() + 50;
    for (const std::string& row : rows) {
        text(canvas, fit(row, mono, room), r.left() + 16, y, mono, colors().muted);
        y += 18;
    }

    const float top = r.bottom() - 42;
    const std::string always = fit("Always allow " + ask.tool + " here", font(13.5f, true), 210);
    const float wide = textWidth(always, font(13.5f, true)) + 24;
    view.button(SkRect::MakeXYWH(r.right() - 92, top, 80, 30), "Allow", Action::AskAllow, 0, true, true);
    view.button(SkRect::MakeXYWH(r.right() - 100 - wide, top, wide, 30), always, Action::AskAlways, 0,
                false, true);
    view.button(SkRect::MakeXYWH(r.right() - 180 - wide, top, 72, 30), "Deny", Action::AskDeny, 0, false,
                true);
    return height + 8;
}

// The @, $ and / menu, over whatever is above the box.
void suggestionMenu(View& view, float x, float composerTop, float width) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    if (!model.suggesting) return;
    const int count = static_cast<int>(model.suggestions.size());
    const int shown = std::min(count, 8);
    const float height = std::max(1, shown) * 32.0f + 12;
    const SkRect r = SkRect::MakeXYWH(x, composerTop - height - 6, width, height);
    view.hit(r, Action::None);  // Clicks don't go through.
    box(canvas, r, 14, colors().card, colors().raisedHover);
    if (!count) {
        const char* none = model.suggestionsLoading       ? "Reading\xE2\x80\xA6"
                           : model.suggesting == '@'      ? "No file by that name"
                           : model.suggesting == '$'      ? "No skill by that name"
                                                          : "No command by that name";
        text(canvas, none, r.left() + 16, r.top() + 27, font(13), colors().muted);
        return;
    }
    const int first = std::clamp(model.suggestion - 7, 0, count - shown);
    float y = r.top() + 6;
    for (int i = first; i < first + shown; ++i, y += 32) {
        const Suggestion& one = model.suggestions[i];
        const SkRect row = SkRect::MakeLTRB(r.left() + 6, y, r.right() - 6, y + 32);
        const bool hot = view.hit(row, Action::PickSuggestion, i);
        if (i == model.suggestion) round(canvas, row, 8, colors().raisedHover);
        else if (hot) round(canvas, row, 8, view.hover(colors().raised));
        const std::string label = fit(one.label, font(13.5f, true), width * 0.45f);
        text(canvas, label, row.left() + 10, y + 21, font(13.5f, true), colors().text);
        const float from = row.left() + 24 + textWidth(label, font(13.5f, true));
        text(canvas, fit(one.about, font(12.5f), row.right() - from - 10), from, y + 21, font(12.5f),
             colors().muted);
    }
}

}  // namespace ui
