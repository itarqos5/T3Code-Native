// The pull request and issue pages: every project's, in one list.

#include <algorithm>
#include <cctype>

#include "draw.h"

namespace ui {
namespace {

bool matches(const HubItem& item, const std::string& wanted) {
    if (wanted.empty()) return true;
    std::string all = item.title + " " + item.repo + " " + item.author + " " + item.branch + " #" +
                      std::to_string(item.number);
    std::string part = wanted;
    for (std::string* s : {&all, &part})
        for (char& c : *s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return all.find(part) != std::string::npos;
}

SkColor stateColor(const HubItem& item) {
    if (item.draft) return colors().muted;
    if (item.state == "OPEN") return colors().success;
    return item.state == "MERGED" ? colors().keyword : colors().error;
}

void chip(View& view, float& x, float y, const std::string& label, int state) {
    const float width = textWidth(label, font(13, true)) + 24;
    const SkRect r = SkRect::MakeXYWH(x, y, width, 30);
    const bool on = view.model.hubData.state == state;
    const bool hot = view.hit(r, Action::HubState, state);
    if (on) box(view.canvas, r, 8, colors().raised, colors().border);
    else if (hot) round(view.canvas, r, 8, view.hover(colors().raised));
    centered(view.canvas, label, r.centerX(), y + 19.5f, font(13, true),
             on ? colors().text : colors().muted);
    x += width + 4;
}

}  // namespace

void drawHub(View& view, float left, float width, float height) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const HubData& data = model.hubData;
    const bool pulls = model.hub == Hub::Pulls;
    const float column = std::min(860.0f, width - left - 48);
    const float x = left + (width - left - column) / 2;
    line(canvas, left, kCaptionHeight + 0.5f, width, kCaptionHeight + 0.5f);

    // Search, which state, and reading again.
    float y = kCaptionHeight + 20;
    const Field which = Field::HubSearch;
    const TextBox& search = model.boxes[static_cast<int>(which)];
    const bool focused = model.field == which;
    const SkRect box_ = SkRect::MakeXYWH(x, y, column - 262, 34);
    view.hit(box_, Action::FocusField, static_cast<int>(which));
    box(canvas, box_, 9, colors().card, focused ? colors().accent : colors().border);
    icon(canvas, kSearch, x + 11, y + 10, 14, colors().muted);
    const std::string shown = fit(search.text, font(13), box_.width() - 48);
    text(canvas, search.text.empty() ? (pulls ? "Search pull requests" : "Search issues") : shown,
         x + 34, y + 22, font(13), search.text.empty() ? colors().dim : colors().text);
    if (focused)
        canvas.drawRect(SkRect::MakeXYWH(x + 35 + (search.text.empty() ? 0 : textWidth(shown, font(13))),
                                         y + 9, 1.4f, 16),
                        fill(colors().text));
    float at = box_.right() + 10;
    chip(view, at, y + 2, "Open", 0);
    chip(view, at, y + 2, "Closed", 1);
    chip(view, at, y + 2, "All", 2);
    view.iconButton(x + column - 28, y + 3, kRefresh, Action::HubRefresh);
    y += 50;

    const std::string note = !data.message.empty() ? data.message : data.error;
    if (!note.empty()) {
        text(canvas, fit(note.substr(0, note.find('\n')), font(12.5f), column), x, y + 10, font(12.5f),
             data.message.empty() ? colors().error : colors().muted);
        y += 26;
    }

    const float middle = y + (height - y) * 0.4f;
    const auto empty = [&](const std::string& headline, const std::string& detail) {
        icon(canvas, pulls ? kPullRequest : kIssue, x + column / 2 - 14, middle - 56, 28, colors().muted);
        centered(canvas, headline, x + column / 2, middle, font(16, true), colors().text);
        centered(canvas, detail, x + column / 2, middle + 24, font(13), colors().muted);
    };
    if (data.loading && data.items.empty()) return empty("Asking GitHub\xE2\x80\xA6", "Through the gh program on this computer.");
    std::vector<int> visible;
    for (size_t i = 0; i < data.items.size(); ++i)
        if (matches(data.items[i], search.text)) visible.push_back(static_cast<int>(i));
    if (visible.empty()) {
        const char* what = pulls ? "No pull requests" : "No issues";
        if (!search.text.empty()) return empty(what, "Nothing matches the search.");
        if (data.loaded && data.repos == 0 && data.error.empty())
            return empty(what, "None of your projects has a GitHub origin.");
        empty(what, std::string(pulls ? "Pull requests" : "Issues") +
                        " from every project in this workspace appear here.");
        view.button(SkRect::MakeXYWH(x + column / 2 - 60, middle + 44, 120, 34), "Check again",
                    Action::HubRefresh);
        return;
    }

    const SkRect clip = SkRect::MakeLTRB(left, y, width, height);
    canvas.save();
    canvas.clipRect(clip);
    const float top = y;
    y -= model.pageScroll;
    for (const int i : visible) {
        const HubItem& item = data.items[i];
        const SkRect row = SkRect::MakeXYWH(x, y, column, 60);
        y += 66;
        if (row.bottom() < clip.top() || row.top() > clip.bottom()) continue;
        const bool hot = view.hit(row, Action::HubOpen, i, true, &clip);
        box(canvas, row, 12, colors().card, colors().border);
        if (hot) round(canvas, row, 12, view.hover(faded(colors().raisedHover, 0.6f)));
        icon(canvas, pulls ? kPullRequest : kIssue, row.left() + 16, row.top() + 14, 16, stateColor(item));
        const bool checkout = pulls && item.state == "OPEN";
        const float room = column - 60 - (checkout ? 110 : 30);
        text(canvas, fit(item.title, font(14, true), room), row.left() + 44, row.top() + 26,
             font(14, true), colors().text);
        std::string detail = item.repo + " #" + std::to_string(item.number) + " by " + item.author +
                             " \xC2\xB7 updated " + item.updated.substr(0, 10);
        if (item.draft) detail += " \xC2\xB7 draft";
        text(canvas, fit(detail, font(12), room), row.left() + 44, row.top() + 46, font(12),
             colors().muted);
        if (checkout) {
            const SkRect button = SkRect::MakeXYWH(row.right() - 104, row.top() + 15, 90, 30);
            const bool over = view.hit(button, Action::HubCheckout, i, true, &clip);
            box(canvas, button, 8, colors().raised, colors().border);
            if (over) round(canvas, button, 8, view.hover(colors().raisedHover));
            centered(canvas, "Check out", button.centerX(), button.centerY() + 4.5f, font(12.5f, true),
                     colors().text);
        } else {
            icon(canvas, kExternal, row.right() - 34, row.centerY() - 7, 14, colors().dim);
        }
    }
    view.frame.contentMax = std::max(0.0f, y + model.pageScroll - top - clip.height() + 16);
    canvas.restore();
}

}  // namespace ui
