// The browser tab of the pane: its toolbar. The page itself is a window laid over the rest.

#include <algorithm>

#include "draw.h"

namespace ui {

void drawBrowser(View& view, const SkRect& area) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const float left = area.left(), right = area.right();
    const float y = area.top() + 48;
    const BrowserState& page = model.browser;

    const auto arrow = [&](float x, Icon which, Action action, bool enabled) {
        const SkRect r = SkRect::MakeXYWH(x, y + 2, 28, 28);
        const bool hot = view.hit(r, action, 0, enabled);
        if (hot) round(canvas, r, 7, view.hover(colors().raisedHover));
        icon(canvas, which, x + 6, y + 8, 16, enabled ? colors().muted : faded(colors().muted, 0.4f));
    };
    arrow(left + 10, kArrowLeft, Action::WebBack, page.back);
    arrow(left + 40, kArrowRight, Action::WebForward, page.forward);
    arrow(left + 70, kRefresh, Action::WebReload, !page.address.empty());
    arrow(right - 38, kExternal, Action::WebExternal, !page.address.empty());

    const Field which = Field::Address;
    const bool focused = model.field == which;
    const TextBox& typed = model.boxes[static_cast<int>(which)];
    const SkRect r = SkRect::MakeLTRB(left + 104, y, right - 46, y + 32);
    view.hit(r, Action::FocusField, static_cast<int>(which));
    box(canvas, r, 9, colors().card, focused ? colors().accent : colors().border);
    const SkFont f = font(13);
    const std::string& value = focused ? typed.text : page.address;
    // While typing the end stays in view; otherwise the start, where the site's name is.
    std::string show = value;
    if (focused)
        while (!show.empty() && textWidth(show, f) > r.width() - 24) show.erase(show.begin());
    else
        show = fit(show, f, r.width() - 24);
    if (focused && typed.all && !show.empty())
        canvas.drawRect(SkRect::MakeXYWH(r.left() + 10, r.centerY() - 9, textWidth(show, f) + 2, 18),
                        fill(faded(colors().accent, 0.35f)));
    if (value.empty())
        text(canvas, "Search or enter an address", r.left() + 11, r.centerY() + 4.5f, f, colors().dim);
    else
        text(canvas, show, r.left() + 11, r.centerY() + 4.5f, f, colors().text);
    if (focused)
        canvas.drawRect(SkRect::MakeXYWH(r.left() + 12 + textWidth(show, f), r.centerY() - 8, 1.4f, 16),
                        fill(colors().text));

    const SkRect body = SkRect::MakeLTRB(left + 1, y + 42, right, area.bottom());
    line(canvas, left, body.top() - 0.5f, right, body.top() - 0.5f);
    if (page.loading)
        canvas.drawRect(SkRect::MakeLTRB(left + 1, body.top() - 2, left + area.width() * 0.6f, body.top()),
                        fill(colors().accent));
    if (!page.error.empty()) {
        centered(canvas, page.error, area.centerX(), body.top() + 80, font(13), colors().error);
    } else if (page.address.empty()) {
        icon(canvas, kGlobe, area.centerX() - 14, body.top() + 60, 28, colors().muted);
        centered(canvas, "Browse beside the chat", area.centerX(), body.top() + 116, font(15, true),
                 colors().text);
        centered(canvas, "Type an address, or click a link in a chat.", area.centerX(), body.top() + 140,
                 font(13), colors().muted);
    } else {
        view.frame.web = body;  // The page's window covers this.
    }
}

}  // namespace ui
