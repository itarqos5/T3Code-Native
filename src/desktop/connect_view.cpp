// The T3 Connect page, and the question asked when another PC wants in.

#include <algorithm>
#include <cmath>

#include "draw.h"
#include "include/effects/SkGradientShader.h"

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

// T3 Connect itself: what state it is in, and its switch.
void top(View& view, float x, float y, float width) {
    SkCanvas& canvas = view.canvas;
    const Link& link = view.model.link;
    const bool on = link.state != "off";
    const bool running = link.state == "running";
    const bool wrong = link.state == "error";
    group(canvas, SkRect::MakeXYWH(x, y, width, 92));
    tile(canvas, kMonitor, x + 20, y + 22, 48, colors().accent);
    text(canvas, "T3 Connect", x + 84, y + 40, font(18, true), colors().text);

    const char* word = running ? "Online" : wrong ? "Problem" : on ? "Setting up" : "Off";
    const SkColor tone = running ? colors().success
                         : wrong ? colors().error
                         : on    ? colors().warning
                                 : colors().muted;
    const float at = x + 84 + textWidth("T3 Connect", font(18, true)) + 12;
    const SkRect pill = SkRect::MakeXYWH(at, y + 24, textWidth(word, font(11.5f, true)) + 28, 21);
    round(canvas, pill, 10.5f, faded(tone, 0.16f));
    canvas.drawCircle(pill.left() + 11, pill.centerY(), 3, fill(tone));
    text(canvas, word, pill.left() + 19, pill.centerY() + 4, font(11.5f, true), tone);

    const std::string detail = running ? link.user + " \xC2\xB7 this PC is " + link.computer
                               : wrong ? link.error
                                       : "Use this PC from your other devices.";
    text(canvas, fit(detail, font(13), width - 170), x + 84, y + 64, font(13), colors().muted);

    const SkRect knob = SkRect::MakeXYWH(x + width - 62, y + 36, 40, 22);
    view.hit(knob.makeOutset(8, 8), Action::ConnectSwitch);
    round(canvas, knob, 11, on ? colors().accent : colors().raisedHover);
    canvas.drawCircle(knob.left() + (on ? 29.0f : 11.0f), knob.centerY(), 8,
                      fill(on ? kWhite : colors().muted));
}

// The same night sky as behind the sidebar's title, across the top of the page.
void sky(SkCanvas& canvas, float left, float width) {
    if (!colors().dark || colors().christmas) return;
    const SkRect r = SkRect::MakeLTRB(left, 0, width, 520);
    const auto glow = [&](float x, float y, float radius, SkColor color) {
        const SkColor stops[] = {color, color & 0x00FFFFFF};
        SkPaint paint;
        paint.setShader(SkGradientShader::MakeRadial({x, y}, radius, stops, nullptr, 2,
                                                     SkTileMode::kClamp));
        paint.setDither(true);
        canvas.drawRect(r, paint);
    };
    const float span = width - left;
    glow(left + span * 0.18f, -40, 420, 0x802447B8);
    glow(left + span * 0.66f, -80, 480, 0x885A3CC8);
    glow(left + span * 0.95f, 60, 340, 0x50702A8C);
    for (int i = 0; i < 46; ++i)
        canvas.drawCircle(left + std::fmod(i * 197.0f, span), std::fmod(i * 83.0f, 360.0f) + 8,
                          i % 7 == 0 ? 1.1f : 0.7f, fill(i % 3 ? 0x50FFFFFF : 0x90FFFFFF));
}

// How it works, while it is off.
void steps(SkCanvas& canvas, float x, float y, float width) {
    constexpr const char* kSteps[3][3] = {
        {"Turn it on", "On this PC and", "on the other one."},
        {"Sign in", "With Tailscale. No", "router settings."},
        {"Connect", "Press it on one PC,", "Allow on the other."},
    };
    const float each = (width - 24) / 3;
    for (int i = 0; i < 3; ++i) {
        const float left = x + i * (each + 12);
        group(canvas, SkRect::MakeXYWH(left, y, each, 132));
        text(canvas, std::to_string(i + 1), left + 18, y + 40, font(24, true), colors().accent);
        text(canvas, kSteps[i][0], left + 18, y + 72, font(14, true), colors().text);
        for (int line = 1; line < 3; ++line)
            text(canvas, fit(kSteps[i][line], font(12.5f), each - 28), left + 18, y + 76 + line * 19.0f,
                 font(12.5f), colors().muted);
    }
}

}  // namespace

void drawConnect(View& view, float left, float width) {
    SkCanvas& canvas = view.canvas;
    const Link& link = view.model.link;
    const float column = std::min(640.0f, width - left - 48);
    const float x = left + (width - left - column) / 2;
    const float middle = x + column / 2;
    float y = 76;  // Under the header.

    sky(canvas, left, width);

    top(view, x, y, column);
    y += 92 + 28;
    if (link.state == "off") return steps(canvas, x, y, column);
    if (link.state == "starting") {
        centered(canvas, "Reaching Tailscale\xE2\x80\xA6", middle, y + 40, font(14), colors().muted);
        return;
    }
    if (link.state == "needs-login") {
        group(canvas, SkRect::MakeXYWH(x, y, column, 190));
        centered(canvas, "One step left", middle, y + 46, font(19, true), colors().text);
        centered(canvas, "Sign in so your devices can find each other.", middle, y + 74, font(13.5f),
                 colors().muted);
        view.button(SkRect::MakeXYWH(middle - 110, y + 96, 220, 40), "Sign in", Action::ConnectSignIn,
                    0, true, !link.signInUrl.empty());
        centered(canvas, "Opens t3native.vercel.app, which takes you to Tailscale.", middle, y + 164,
                 font(12), colors().dim);
        return;
    }
    if (link.state != "running") return;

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
            : device.answer == "allowed"     ? "Allowed. Viewing its chats isn't built yet."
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
