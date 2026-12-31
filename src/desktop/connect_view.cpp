// The T3 Connect page, and the question asked when another PC wants in.

#include <algorithm>

#include "draw.h"

namespace ui {
namespace {

constexpr float kRow = 60;

void group(SkCanvas& canvas, const SkRect& r) { box(canvas, r, 12, colors().card, colors().border); }

void heading(SkCanvas& canvas, const char* label, float x, float y) {
    text(canvas, label, x + 2, y, font(12.5f, true), colors().muted);
}

void row(SkCanvas& canvas, const std::string& title, const std::string& detail, float x, float y,
         float width, float reserved) {
    text(canvas, fit(title, font(14, true), width - reserved - 40), x, y + 26, font(14, true),
         colors().text);
    text(canvas, fit(detail, font(12.5f), width - reserved - 40), x, y + 46, font(12.5f),
         colors().muted);
}

}  // namespace

void drawConnect(View& view, float left, float width) {
    SkCanvas& canvas = view.canvas;
    const Link& link = view.model.link;
    const float column = std::min(640.0f, width - left - 48);
    const float x = left + (width - left - column) / 2;
    float y = 76;  // Under the header.

    const bool on = link.state != "off";
    const std::string detail =
        link.state == "off"           ? "Use this PC from your other devices, over Tailscale."
        : link.state == "starting"    ? "Starting\xE2\x80\xA6"
        : link.state == "needs-login" ? "Sign in with Tailscale to finish."
        : link.state == "running"     ? "Signed in as " + link.user + " \xC2\xB7 " + link.computer
                                      : link.error;
    group(canvas, SkRect::MakeXYWH(x, y, column, kRow + 4));
    row(canvas, "T3 Connect", detail, x + 16, y + 2, column, 180);
    const SkRect knob = SkRect::MakeXYWH(x + column - 46, y + 23, 30, 18);
    view.hit(knob.makeOutset(6, 6), Action::ConnectSwitch);
    round(canvas, knob, 9, on ? colors().accent : colors().raisedHover);
    canvas.drawCircle(knob.left() + (on ? 21.0f : 9.0f), knob.centerY(), 7,
                      fill(on ? kWhite : colors().muted));
    if (link.state == "needs-login" && !link.signInUrl.empty())
        view.button(SkRect::MakeXYWH(x + column - 150, y + 17, 88, 30), "Sign in",
                    Action::ConnectSignIn, 0, true);
    y += kRow + 4 + 36;
    if (link.state != "running") return;

    heading(canvas, "Your devices", x, y);
    y += 12;
    const float rows = static_cast<float>(std::max<size_t>(1, link.devices.size()));
    group(canvas, SkRect::MakeXYWH(x, y, column, rows * kRow));
    if (link.devices.empty())
        row(canvas, "No other devices yet",
            "Open T3 Code Native on another PC and sign in with the same account.", x + 16, y,
            column, 0);
    for (size_t i = 0; i < link.devices.size(); ++i) {
        const Device& device = link.devices[i];
        if (i) line(canvas, x + 1, y + 0.5f, x + column - 1, y + 0.5f);
        canvas.drawCircle(x + 20, y + 30, 4,
                          fill(device.online ? colors().success : colors().dim));
        // Tailscale's idea of who is online can lag, so Connect is offered either way.
        const std::string status =
            device.answer == "asking"        ? "Reaching it\xE2\x80\xA6"
            : device.answer == "pending"     ? "Waiting for Allow on that PC\xE2\x80\xA6"
            : device.answer == "allowed"     ? "Allowed. Viewing its chats isn't built yet."
            : device.answer == "denied"      ? "It said no."
            : device.answer == "unreachable" ? "Didn't answer. Is T3 Connect on there?"
            : device.online                  ? device.owner
                                             : "Looks offline";
        row(canvas, device.name, status, x + 36, y, column - 20, 110);
        const bool waiting = device.answer == "asking" || device.answer == "pending";
        if (device.answer != "allowed")
            view.button(SkRect::MakeXYWH(x + column - 108, y + 15, 92, 30), "Connect",
                        Action::ConnectAsk, static_cast<int>(i), false, !waiting);
        y += kRow;
    }
    if (link.devices.empty()) y += kRow;
    y += 36;

    if (link.allowed.empty()) return;
    heading(canvas, "Can access this PC", x, y);
    y += 12;
    group(canvas, SkRect::MakeXYWH(x, y, column, link.allowed.size() * kRow));
    for (size_t i = 0; i < link.allowed.size(); ++i) {
        const Person& person = link.allowed[i];
        if (i) line(canvas, x + 1, y + 0.5f, x + column - 1, y + 0.5f);
        row(canvas, person.computer, person.login, x + 16, y, column, 110);
        view.button(SkRect::MakeXYWH(x + column - 108, y + 15, 92, 30), "Remove",
                    Action::ConnectRemove, static_cast<int>(i));
        y += kRow;
    }
}

void drawRequest(View& view, float width, float height) {
    SkCanvas& canvas = view.canvas;
    const Person& person = view.model.link.requests.front();
    canvas.drawRect(SkRect::MakeWH(width, height), fill(0xA0000000));
    const SkRect card = SkRect::MakeXYWH((width - 420) / 2, (height - 190) / 2, 420, 190);
    box(canvas, card, 16, colors().card, colors().border);
    centered(canvas, fit(person.computer, font(17, true), 280) + " wants to connect", width / 2,
             card.top() + 44, font(17, true), colors().text);
    centered(canvas, fit("Signed in as " + person.login, font(13), 380), width / 2, card.top() + 72,
             font(13), colors().muted);
    centered(canvas, "Only allow a device you know.", width / 2, card.top() + 100, font(13),
             colors().muted);
    view.button(SkRect::MakeXYWH(card.left() + 24, card.bottom() - 62, 180, 38), "Deny",
                Action::ConnectDeny);
    view.button(SkRect::MakeXYWH(card.right() - 204, card.bottom() - 62, 180, 38), "Allow",
                Action::ConnectAllow, 0, true);
}

}  // namespace ui
