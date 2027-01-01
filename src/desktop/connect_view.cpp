// The T3 Connect page, and the question asked when another PC wants in.

#include <algorithm>

#include "draw.h"

namespace ui {
namespace {

constexpr float kRow = 64;

void group(SkCanvas& canvas, const SkRect& r) { box(canvas, r, 14, colors().card, colors().border); }

void heading(SkCanvas& canvas, const char* label, float x, float y) {
    text(canvas, label, x + 2, y, font(12.5f, true), colors().muted);
}

// A rounded tile with an icon, at the start of a row.
void tile(SkCanvas& canvas, Icon which, float x, float y, float size, SkColor tone) {
    round(canvas, SkRect::MakeXYWH(x, y, size, size), size * 0.28f, faded(tone, 0.16f));
    icon(canvas, which, x + size * 0.27f, y + size * 0.27f, size * 0.46f, tone);
}

void row(SkCanvas& canvas, Icon which, SkColor tone, const std::string& title,
         const std::string& detail, float x, float y, float width, float reserved) {
    tile(canvas, which, x + 14, y + 14, 36, tone);
    text(canvas, fit(title, font(14, true), width - reserved - 80), x + 62, y + 28, font(14, true),
         colors().text);
    text(canvas, fit(detail, font(12.5f), width - reserved - 80), x + 62, y + 48, font(12.5f),
         colors().muted);
}

// A monitor in the picture of your PCs, with its name under it. Faint ones aren't there yet.
void monitor(SkCanvas& canvas, float cx, float top, float width, const std::string& name,
             SkColor edge, bool faint) {
    const float height = width * 0.64f;
    const SkRect screen = SkRect::MakeXYWH(cx - width / 2, top, width, height);
    const SkColor tone = faint ? colors().border : edge;
    round(canvas, screen, 9, faint ? faded(colors().raised, 0.5f) : colors().raised);
    canvas.drawRoundRect(screen, 9, 9, stroke(tone, 2));
    line(canvas, screen.left() + 10, screen.top() + 14, screen.left() + width * 0.55f,
         screen.top() + 14);
    line(canvas, screen.left() + 10, screen.top() + 24, screen.left() + width * 0.38f,
         screen.top() + 24);
    canvas.drawLine(cx, screen.bottom(), cx, screen.bottom() + 9, stroke(tone, 3));
    canvas.drawLine(cx - 16, screen.bottom() + 10, cx + 16, screen.bottom() + 10, stroke(tone, 3));
    centered(canvas, fit(name, font(12.5f, true), 150), cx, screen.bottom() + 32, font(12.5f, true),
             faint ? colors().dim : colors().text);
}

// The link between two PCs: solid once one was let in, dashed until then.
void wire(SkCanvas& canvas, float from, float to, float y, SkColor color, bool solid) {
    const SkPaint paint = stroke(color, 2);
    if (solid) {
        canvas.drawLine(from, y, to, y, paint);
        canvas.drawCircle((from + to) / 2, y, 4, fill(color));
        return;
    }
    for (float at = from; at < to; at += 12)
        canvas.drawLine(at, y, std::min(at + 6, to), y, paint);
}

// This PC in the middle, the others it knows on either side.
void picture(SkCanvas& canvas, const Link& link, float x, float y, float width) {
    const float middle = x + width / 2;
    const bool running = link.state == "running";
    const std::string here = link.computer.empty() ? "This PC" : link.computer;
    monitor(canvas, middle, y, 104, here, colors().accent, link.state == "off");

    const float wireY = y + 34;
    const size_t shown = running ? std::min<size_t>(2, link.devices.size()) : 0;
    for (size_t side = 0; side < 2; ++side) {
        const float sign = side == 0 ? 1.0f : -1.0f;  // The first one goes to the right.
        const float cx = middle + sign * width * 0.34f;
        const float from = std::min(middle + sign * 62, cx - sign * 48);
        const float to = std::max(middle + sign * 62, cx - sign * 48);
        if (side < shown) {
            const Device& device = link.devices[side];
            bool let = device.answer == "allowed";
            for (const Person& person : link.allowed) let |= person.address == device.address;
            const SkColor tone = let ? colors().success
                                 : device.online ? colors().accent
                                                 : colors().dim;
            monitor(canvas, cx, y + 6, 84, device.name, tone, false);
            wire(canvas, from, to, wireY, tone, let);
        } else if (side == 0 || running) {
            monitor(canvas, cx, y + 6, 84, side == 0 ? "Another PC" : "A friend\xE2\x80\x99s PC",
                    colors().dim, true);
            wire(canvas, from, to, wireY, colors().border, false);
        }
    }
    if (running && link.devices.size() > 2)
        centered(canvas, "+" + std::to_string(link.devices.size() - 2) + " more below", middle,
                 y + 118, font(12), colors().muted);
}

// The card at the top: the switch, the picture, and the account in use. Returns its height.
float top(View& view, float x, float y, float width) {
    SkCanvas& canvas = view.canvas;
    const Link& link = view.model.link;
    const bool on = link.state != "off";
    const bool running = link.state == "running";
    const bool wrong = link.state == "error";
    const bool account = running || wrong;
    const float height = account ? 308.0f : 236.0f;
    group(canvas, SkRect::MakeXYWH(x, y, width, height));
    text(canvas, "T3 Connect", x + 24, y + 40, font(20, true), colors().text);

    const char* word = running ? "Online" : wrong ? "Problem" : on ? "Setting up" : "Off";
    const SkColor tone = running ? colors().success
                         : wrong ? colors().error
                         : on    ? colors().warning
                                 : colors().muted;
    const float at = x + 24 + textWidth("T3 Connect", font(20, true)) + 12;
    const SkRect pill = SkRect::MakeXYWH(at, y + 23, textWidth(word, font(11.5f, true)) + 28, 21);
    round(canvas, pill, 10.5f, faded(tone, 0.16f));
    canvas.drawCircle(pill.left() + 11, pill.centerY(), 3, fill(tone));
    text(canvas, word, pill.left() + 19, pill.centerY() + 4, font(11.5f, true), tone);
    const std::string detail = wrong ? link.error : "Use your PCs from each other, wherever they are.";
    text(canvas, fit(detail, font(13), width - 120), x + 24, y + 64, font(13),
         wrong ? colors().error : colors().muted);

    const SkRect knob = SkRect::MakeXYWH(x + width - 68, y + 28, 44, 24);
    view.hit(knob.makeOutset(8, 8), Action::ConnectSwitch);
    round(canvas, knob, 12, on ? colors().accent : colors().raisedHover);
    canvas.drawCircle(knob.left() + (on ? 32.0f : 12.0f), knob.centerY(), 9,
                      fill(on ? kWhite : colors().muted));

    picture(canvas, link, x, y + 96, width);
    if (!account) return height;

    line(canvas, x + 1, y + 236.5f, x + width - 1, y + 236.5f);
    const std::string who = link.user.empty() ? "Tailscale account" : link.user;
    const bool sure = view.model.confirmSignOut;
    canvas.drawCircle(x + 42, y + 272, 18, fill(faded(colors().accent, 0.18f)));
    const std::string initial(1, static_cast<char>(toupper(static_cast<unsigned char>(who[0]))));
    centered(canvas, initial, x + 42, y + 277, font(15, true), colors().accent);
    text(canvas, fit(who, font(14, true), width - 260), x + 72, y + 268, font(14, true),
         colors().text);
    const char* under = sure ? "Press again. PCs you let in will have to ask again."
                        : wrong ? "Signing in again often fixes it."
                                : "Signed in with Tailscale";
    text(canvas, fit(under, font(12.5f), width - 250), x + 72, y + 288, font(12.5f),
         sure ? colors().warning : colors().muted);
    view.button(SkRect::MakeXYWH(x + width - 164, y + 256, 140, 32),
                sure ? "Confirm sign out" : "Sign out", Action::ConnectSignOut);
    return height;
}

// How it works, while it is off.
void steps(SkCanvas& canvas, float x, float y, float width) {
    constexpr const char* kSteps[3][3] = {
        {"Turn it on", "On this PC and", "on the other one."},
        {"Sign in", "With Tailscale. No", "router settings."},
        {"Connect", "Press it on one PC,", "Allow on the other."},
    };
    constexpr Icon kIcons[3] = {kMonitor, kShield, kCheck};
    const float each = (width - 24) / 3;
    for (int i = 0; i < 3; ++i) {
        const float left = x + i * (each + 12);
        group(canvas, SkRect::MakeXYWH(left, y, each, 140));
        tile(canvas, kIcons[i], left + 16, y + 16, 36, colors().accent);
        text(canvas, std::to_string(i + 1), left + each - 28, y + 40, font(18, true), colors().dim);
        text(canvas, kSteps[i][0], left + 16, y + 82, font(14, true), colors().text);
        for (int row = 1; row < 3; ++row)
            text(canvas, fit(kSteps[i][row], font(12.5f), each - 28), left + 16, y + 84 + row * 19.0f,
                 font(12.5f), colors().muted);
    }
}

// Everything below the header, scrolled. Returns where it ends.
float body(View& view, float x, float y, float column) {
    SkCanvas& canvas = view.canvas;
    const Link& link = view.model.link;
    const float middle = x + column / 2;

    y += top(view, x, y, column) + 24;
    if (link.state == "off") {
        steps(canvas, x, y, column);
        return y + 140;
    }
    if (link.state == "starting") {
        centered(canvas, "Reaching Tailscale\xE2\x80\xA6", middle, y + 40, font(14), colors().muted);
        return y + 60;
    }
    if (link.state == "needs-login") {
        group(canvas, SkRect::MakeXYWH(x, y, column, 212));
        centered(canvas, "Sign in to Tailscale", middle, y + 44, font(19, true), colors().text);
        centered(canvas, "Use the same account on every PC of yours.", middle, y + 72, font(13.5f),
                 colors().muted);
        const bool ready = !link.signInUrl.empty();
        view.button(SkRect::MakeXYWH(middle - 166, y + 96, 200, 40), "Sign in",
                    Action::ConnectSignIn, 0, true, ready);
        view.button(SkRect::MakeXYWH(middle + 46, y + 96, 120, 40),
                    view.model.linkCopied ? "Copied" : "Copy link", Action::ConnectCopy, 0, false,
                    ready);
        centered(canvas, "Changing accounts? Your browser may still be signed in to the old one.",
                 middle, y + 168, font(12.5f), colors().muted);
        centered(canvas, "Copy the link and open it in a private window.", middle, y + 188,
                 font(12.5f), colors().muted);
        return y + 212;
    }
    if (link.state != "running") return y;

    heading(canvas, "Your devices", x, y);
    y += 12;
    if (link.devices.empty()) {
        group(canvas, SkRect::MakeXYWH(x, y, column, kRow));
        row(canvas, kMonitor, colors().muted, "No other devices yet",
            "Turn T3 Connect on in T3 Code Native on another PC.", x, y, column, 0);
        y += kRow;
    } else {
        group(canvas, SkRect::MakeXYWH(x, y, column, link.devices.size() * kRow));
    }
    for (size_t i = 0; i < link.devices.size(); ++i) {
        const Device& device = link.devices[i];
        if (i) line(canvas, x + 1, y + 0.5f, x + column - 1, y + 0.5f);
        // Tailscale's idea of who is online can lag, so Connect is offered either way.
        const std::string status =
            device.answer == "asking"        ? "Reaching it\xE2\x80\xA6"
            : device.answer == "pending"     ? "Waiting for Allow on that PC\xE2\x80\xA6"
            : device.answer == "allowed"     ? "Allowed. Viewing its chats from a PC isn't built yet."
            : device.answer == "denied"      ? "It said no."
            : device.answer == "unreachable" ? "Didn't answer. Is T3 Connect on there?"
            : device.online                  ? "Online \xC2\xB7 " + device.owner
                                             : "Looks offline \xC2\xB7 " + device.owner;
        row(canvas, kMonitor, device.online ? colors().success : colors().muted, device.name, status,
            x, y, column, 110);
        const bool waiting = device.answer == "asking" || device.answer == "pending";
        if (device.answer != "allowed")
            view.button(SkRect::MakeXYWH(x + column - 108, y + 17, 92, 30), "Connect",
                        Action::ConnectAsk, static_cast<int>(i), true, !waiting);
        y += kRow;
    }
    y += 32;

    if (!link.allowed.empty()) {
        heading(canvas, "Can access this PC", x, y);
        y += 12;
        group(canvas, SkRect::MakeXYWH(x, y, column, link.allowed.size() * kRow));
        for (size_t i = 0; i < link.allowed.size(); ++i) {
            const Person& person = link.allowed[i];
            if (i) line(canvas, x + 1, y + 0.5f, x + column - 1, y + 0.5f);
            row(canvas, kShield, colors().accent, person.computer, person.login, x, y, column, 110);
            view.button(SkRect::MakeXYWH(x + column - 108, y + 17, 92, 30), "Remove",
                        Action::ConnectRemove, static_cast<int>(i));
            y += kRow;
        }
        y += 32;
    }

    group(canvas, SkRect::MakeXYWH(x, y, column, kRow));
    row(canvas, kPlus, colors().muted, "Connecting with a friend?",
        "Share this PC with their account on Tailscale's website.", x, y, column, 140);
    view.button(SkRect::MakeXYWH(x + column - 138, y + 17, 122, 30), "Open Tailscale",
                Action::ConnectShare);
    return y + kRow;
}

}  // namespace

void drawConnect(View& view, float left, float width, float height) {
    SkCanvas& canvas = view.canvas;
    constexpr float kTop = 56;  // Under the header.
    const float column = std::min(720.0f, width - left - 48);
    const float x = left + (width - left - column) / 2;
    const size_t first = view.frame.hits.size();

    canvas.save();
    canvas.clipRect(SkRect::MakeLTRB(left, kTop, width, height));
    const float scrolled = view.model.motion.pageScroll;
    const float end = body(view, x, kTop + 16 - scrolled, column);
    canvas.restore();
    view.frame.contentMax = std::max(0.0f, end + scrolled + 24 - height);
    // What has scrolled up under the header can't be clicked.
    for (size_t i = view.frame.hits.size(); i-- > first;)
        if (view.frame.hits[i].bounds.centerY() < kTop)
            view.frame.hits.erase(view.frame.hits.begin() + static_cast<std::ptrdiff_t>(i));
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
    centered(canvas, "It can read your chats and run agents on this PC.", width / 2, card.top() + 100, font(13),
             colors().muted);
    view.button(SkRect::MakeXYWH(card.left() + 24, card.bottom() - 62, 180, 38), "Deny",
                Action::ConnectDeny);
    view.button(SkRect::MakeXYWH(card.right() - 204, card.bottom() - 62, 180, 38), "Allow",
                Action::ConnectAllow, 0, true);
}

}  // namespace ui
