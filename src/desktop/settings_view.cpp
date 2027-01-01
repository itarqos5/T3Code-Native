// The settings dialog, laid out like T3 Code's: pages on the left, grouped rows on the right.

#include <algorithm>

#include "draw.h"
#include "include/core/SkRRect.h"
#include "include/effects/SkGradientShader.h"

namespace ui {
namespace {

constexpr float kNavWidth = 240;
constexpr float kHeaderHeight = 48;
constexpr float kColumn = 848;
constexpr float kRow = 67;

struct NavItem {
    const char* group;  // Heading above this item, or null.
    const char* name;
    Icon mark;
};

constexpr NavItem kPages[kSettingsPages] = {
    {nullptr, "General", kSliders},     {nullptr, "Appearance", kPalette},
    {nullptr, "Chat", kChat},           {nullptr, "Keybindings", kKeyboard},
    {"Agents", "Providers", kBot},      {nullptr, "Threads", kThreads},
    {"Code", "Projects", kLayout},      {nullptr, "Source control", kBranches},
    {"App", "Archived", kArchive},      {nullptr, "Diagnostics", kPulse},
    {nullptr, "About", kInfo},
};

struct Page {
    View& view;
    SkRect area;  // The scrolling part; clicks outside it are ignored.
    float x, width, y;
    int left = 0;  // Rows still to come in the current card.

    SkCanvas& canvas() { return view.canvas; }
    const Model& model() const { return view.model; }
    bool seen(float height) const { return y + height > area.top() && y < area.bottom(); }

    bool hit(const SkRect& r, Action action, int arg = 0) {
        return view.hit(r, action, arg, true, &area);
    }
    void heading(const char* title) {
        text(canvas(), title, x + 16, y + 30, font(16, true), colors().text);
        y += 50;
    }
    // A group of rows shares one card; call group() first with the number of rows.
    void group(int rows, float rowHeight = kRow) {
        // Cards sit halfway between the background and a raised surface, as in T3.
        const SkColor shade = 0xFF000000 | (((colors().background & 0xFEFEFE) +
                                             (colors().card & 0xFEFEFE)) >> 1);
        box(canvas(), SkRect::MakeXYWH(x, y, width, rows * rowHeight), 12, shade, colors().border);
        left = rows;
    }
    // Draws a row's labels. The caller adds its control and then calls next().
    void row(const std::string& title, const std::string& detail, float reserved) {
        if (!seen(kRow)) return;
        if (view.frame.hits.size() && y > area.top()) line(canvas(), x + 1, y + 0.5f, x + width - 1, y + 0.5f);
        text(canvas(), fit(title, font(14, true), width - reserved - 40), x + 16, y + 28,
             font(14, true), colors().text);
        text(canvas(), fit(detail, font(12.5f), width - reserved - 40), x + 16, y + 49,
             font(12.5f), colors().muted);
    }
    void next() { y += kRow; }

    void button(float w, const std::string& label, Action action, int arg = 0, bool primary = false,
                bool enabled = true, float offset = 0) {
        const SkRect r = SkRect::MakeXYWH(x + width - w - 16 - offset, y + 19, w, 30);
        if (r.bottom() > area.top() && r.top() < area.bottom())
            view.button(r, label, action, arg, primary, enabled);
    }
    void value(const std::string& s) {
        textRight(canvas(), fit(s, font(13), width * 0.55f), x + width - 16, y + 38, font(13),
                  colors().muted);
    }
    void toggle(const std::string& title, const std::string& detail, Setting setting) {
        row(title, detail, 60);
        const SkRect r = SkRect::MakeXYWH(x + width - 46, y + 24, 30, 18);
        hit(r.makeOutset(6, 6), Action::ToggleSetting, static_cast<int>(setting));
        const float on = model().motion.toggles[static_cast<int>(setting)];
        round(canvas(), r, 9, colors().raisedHover);
        round(canvas(), r, 9, faded(colors().accent, on));
        canvas().drawCircle(r.left() + 9 + 12 * on, r.centerY(), 7,
                            fill(on > 0.5f ? kWhite : colors().muted));
        next();
    }
    void dropdown(const std::string& title, const std::string& detail, Menu menu) {
        row(title, detail, 200);
        const MenuList list = menuList(model(), menu);
        const std::string label =
            list.current < static_cast<int>(list.labels.size()) ? list.labels[list.current] : "Default";
        const SkRect r = SkRect::MakeXYWH(x + width - 196, y + 18, 180, 32);
        if (r.bottom() > area.top() && r.top() < area.bottom())
            view.dropdown(r, label, menu, &area);
        next();
    }
    void action(const std::string& title, const std::string& detail, const char* label, Action what,
                int arg = 0) {
        row(title, detail, 130);
        button(110, label, what, arg);
        next();
    }
    void info(const std::string& title, const std::string& detail, const std::string& shown) {
        row(title, detail, width * 0.5f);
        value(shown);
        next();
    }
    void empty(const char* message) {
        text(canvas(), message, x + 16, y + 14, font(13), colors().muted);
        y += 30;
    }
};

void general(Page& page) {
    page.heading("Notifications");
    page.group(4);
    page.toggle("Windows notifications", "When a reply finishes or needs you while you're elsewhere.",
                Setting::Notify);
    page.toggle("Keep running in the tray", "Closing the window leaves replies running. Quit from the icon.",
                Setting::Tray);
    page.toggle("Flash the taskbar", "When a reply finishes and the window is in the background.",
                Setting::Flash);
    page.toggle("Play a sound", "When a reply finishes.", Setting::Sound);
    page.heading("Sidebar");
    page.group(1);
    page.toggle("Project panel", "Folder actions beside the conversation.", Setting::Panel);
    page.heading("Confirmations");
    page.group(1);
    page.toggle("Removing a project", "Ask again before a project leaves the list.",
                Setting::ConfirmRemove);
    page.heading("Setup");
    page.group(2);
    page.action("Welcome screens", "Show the setup steps again.", "Run setup", Action::RunSetup);
    page.action("App data", "Where this app keeps its settings and project list.", "Open",
                Action::OpenDataFolder);
}

// A small picture of the app in one color scheme of the chosen theme.
void preview(SkCanvas& canvas, const SkRect& r, bool dark, int theme) {
    const Palette now = colors();
    setLook(dark, theme);
    const Palette shown = colors();
    setLook(now.dark, theme);
    round(canvas, r, 8, shown.background);
    const float side = r.width() * 0.22f;
    canvas.save();
    canvas.clipRRect(SkRRect::MakeRectXY(r, 8, 8), true);
    canvas.drawRect(SkRect::MakeXYWH(r.left(), r.top(), side, r.height()), fill(shown.sidebar));
    canvas.restore();
    canvas.drawLine(r.left() + side, r.top(), r.left() + side, r.bottom(), stroke(shown.border));
    for (int i = 0; i < 4; ++i)
        round(canvas, SkRect::MakeXYWH(r.left() + 8, r.top() + 12 + i * 15.0f, side - 16, 8), 4,
              shown.raisedHover);
    const float left = r.left() + side + 12;
    round(canvas, SkRect::MakeXYWH(r.right() - 70, r.top() + 16, 58, 12), 6, shown.raisedHover);
    round(canvas, SkRect::MakeXYWH(left, r.top() + 40, r.width() * 0.4f, 6), 3, shown.border);
    round(canvas, SkRect::MakeXYWH(left, r.top() + 52, r.width() * 0.3f, 6), 3, shown.border);
    box(canvas, SkRect::MakeLTRB(left, r.bottom() - 28, r.right() - 12, r.bottom() - 8), 6,
        shown.card, shown.border);
    canvas.drawCircle(r.right() - 24, r.bottom() - 18, 6, fill(shown.accent));
    const SkRect side2 = SkRect::MakeXYWH(r.right() - 66, r.top() + 34, 54, 58);
    box(canvas, side2, 6, shown.card, shown.border);
    constexpr SkColor kDots[] = {0xFF34D399, 0xFF818CF8, 0xFFFBBF24};
    for (int i = 0; i < 3; ++i) {
        canvas.drawCircle(side2.left() + 9, side2.top() + 13 + i * 16.0f, 2, fill(kDots[i]));
        round(canvas, SkRect::MakeXYWH(side2.left() + 16, side2.top() + 10.5f + i * 16.0f, 28, 5),
              2.5f, shown.raisedHover);
    }
}

void orb(SkCanvas& canvas, float x, float y, int theme, bool dark, bool selected) {
    SkColor base, above, below;
    themeSwatch(theme, dark, base, above, below);
    canvas.drawCircle(x, y, 26, fill(base));
    const auto glow = [&](float cx, float cy, SkColor color) {
        const SkColor stops[] = {color, color, color & 0x00FFFFFF};
        constexpr float kAt[] = {0, 0.2f, 1};
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setShader(SkGradientShader::MakeRadial({cx, cy}, 38, stops, kAt, 3,
                                                     SkTileMode::kClamp));
        canvas.drawCircle(x, y, 26, paint);
    };
    glow(x + 11, y - 15, above);
    glow(x - 11, y + 15, below);
    if (selected) canvas.drawCircle(x, y, 31, stroke(colors().accent, 2));
    icon(canvas, dark ? kMoon : kSun, x + 13, y + 13, 13, colors().muted);
}

void appearance(Page& page) {
    const Model& model = page.model();
    SkCanvas& canvas = page.canvas();
    const float w = (page.width - 24) / 3;

    page.heading("Color scheme");
    struct Scheme {
        const char* name;
        Theme theme;
    };
    constexpr Scheme kSchemes[] = {
        {"System", Theme::System}, {"Light", Theme::Light}, {"Dark", Theme::Dark}};
    for (int i = 0; i < 3 && page.seen(168); ++i) {
        const SkRect r = SkRect::MakeXYWH(page.x + i * (w + 12), page.y, w, 168);
        const bool selected = model.theme == kSchemes[i].theme;
        const bool hot = page.hit(r, Action::SetTheme, static_cast<int>(kSchemes[i].theme));
        round(canvas, r, 12, colors().card);
        if (hot) round(canvas, r, 12, page.view.hover(colors().raised));
        canvas.drawRRect(SkRRect::MakeRectXY(r, 12, 12),
                         stroke(selected ? colors().accent : colors().border, selected ? 2.0f : 1));
        const SkRect picture = SkRect::MakeXYWH(r.left() + 9, r.top() + 9, w - 18, 130);
        preview(canvas, picture, kSchemes[i].theme == Theme::Dark, model.accent);
        if (kSchemes[i].theme == Theme::System) {  // Half light, half dark.
            canvas.save();
            canvas.clipRect(SkRect::MakeLTRB(picture.centerX(), picture.top(), picture.right(),
                                             picture.bottom()));
            preview(canvas, picture, true, model.accent);
            canvas.restore();
        }
        centered(canvas, kSchemes[i].name, r.centerX(), r.bottom() - 11, font(13, selected),
                 selected ? colors().text : colors().muted);
    }
    page.y += 180;

    page.heading("Themes");
    constexpr float kCard = 126;
    for (int i = 0; i < kThemes; ++i) {
        const float top = page.y + (i / 3) * (kCard + 10);
        if (top + kCard < page.area.top() || top > page.area.bottom()) continue;
        const SkRect r = SkRect::MakeXYWH(page.x + (i % 3) * (w + 12), top, w, kCard);
        const bool selected = model.accent == i;
        const bool hot = page.hit(r, Action::SetAccent, i);
        round(canvas, r, 12, colors().card);
        if (hot) round(canvas, r, 12, page.view.hover(colors().raised));
        canvas.drawRRect(SkRRect::MakeRectXY(r, 12, 12),
                         stroke(selected ? colors().accent : colors().border, selected ? 2.0f : 1));
        orb(canvas, r.centerX() - 40, r.top() + 48, i, false, selected && !colors().dark);
        orb(canvas, r.centerX() + 40, r.top() + 48, i, true, selected && colors().dark);
        text(canvas, themeName(i), r.left() + 14, r.bottom() - 13, font(13.5f, true), colors().text);
    }
    page.y += (kThemes + 2) / 3 * (kCard + 10);

    page.heading("Interface");
    page.group(4);
    page.dropdown("Interface size", "Scales the whole window.", Menu::UiScale);
    page.dropdown("Chat text size", "Size of the conversation.", Menu::TextSize);
    page.toggle("Falling snow", "Snowflakes over the window. Pauses when you switch away.",
                Setting::Snow);
    page.toggle("Animations", "Smooth scrolling and transitions.", Setting::Animations);
}

void chatPage(Page& page) {
    page.heading("Composer");
    page.group(1);
    page.dropdown("Send shortcut", "Shift + Enter always inserts a new line.", Menu::SendKey);
    page.heading("Conversation");
    page.group(2);
    page.toggle("Wide conversation", "Use more of the window for messages.", Setting::WideChat);
    page.toggle("Show tool activity", "List the files and commands a reply uses.",
                Setting::ShowTools);
    page.heading("Agents");
    page.group(1);
    page.toggle("Agent browser access", "Claude Code and Codex may use the built-in browser.",
                Setting::AgentBrowser);
}

void keybindings(Page& page) {
    struct Binding {
        const char* what;
        const char* keys;
    };
    const bool control = page.model().sendKey == 1;
    const Binding kBindings[] = {
        {"Send message", control ? "Ctrl + Enter" : "Enter"},
        {"New line", "Shift + Enter"},
        {"New thread", "Ctrl + N"},
        {"Command palette: actions, projects and threads", "Ctrl + K"},
        {"Show or hide the sidebar", "Ctrl + B"},
        {"Show or hide the project panel", "Ctrl + Shift + B"},
        {"Switch light and dark", "Ctrl + Shift + L"},
        {"Open settings", "Ctrl + ,"},
        {"Close a menu or settings, stop a reply", "Esc"},
        {"Move between controls", "Tab, Shift + Tab"},
    };
    page.heading("Keybindings");
    constexpr float kLine = 46;
    page.group(static_cast<int>(std::size(kBindings)), kLine);
    for (const Binding& binding : kBindings) {
        if (page.seen(kLine)) {
            SkCanvas& canvas = page.canvas();
            text(canvas, binding.what, page.x + 16, page.y + 28, font(13.5f, true), colors().text);
            const float w = textWidth(binding.keys, font(12, true)) + 20;
            round(canvas, SkRect::MakeXYWH(page.x + page.width - 16 - w, page.y + 11, w, 24), 6,
                  colors().raisedHover);
            centered(canvas, binding.keys, page.x + page.width - 16 - w / 2, page.y + 27,
                     font(12, true), colors().text);
        }
        page.y += kLine;
    }
}

std::string statusOf(const Account& account) {
    if (!account.detail.empty()) return account.detail;
    switch (account.status) {
        case Status::Connected: return "Connected";
        case Status::Checking: return "Detecting\xE2\x80\xA6";
        case Status::NotInstalled: return "Not installed";
        case Status::SigningIn: return "Waiting for your browser";
        default: return "Not signed in";
    }
}

void providers(Page& page) {
    const Model& model = page.model();
    SkCanvas& canvas = page.canvas();
    page.heading("Providers");
    page.view.button(SkRect::MakeXYWH(page.x + page.width - 126, page.y - 40, 110, 28),
                     "Check again", Action::Detect);

    const SkRect tabs = SkRect::MakeXYWH(page.x, page.y, page.width, 66);
    box(canvas, tabs, 12, colors().card, colors().border);
    constexpr float tabs_n = kProviderCount;
    const float w = (page.width - 8 * (tabs_n + 1)) / tabs_n;
    for (int i = 0; i < kProviderCount; ++i) {
        const bool connected = model.accounts[i].status == Status::Connected;
        const SkRect r = SkRect::MakeXYWH(page.x + 8 + i * (w + 8), page.y + 8, w, 50);
        const bool hot = page.hit(r, Action::ProviderTab, i);
        if (model.providerTab == i) round(canvas, r, 8, colors().raisedHover);
        else if (hot) round(canvas, r, 8, page.view.hover(colors().raised));
        logo(canvas, static_cast<Provider>(i), r.left() + 14, r.top() + 17, 16,
             i == kClaude ? kClaudeOrange : colors().text);
        text(canvas, kProviderNames[i], r.left() + 42, r.top() + 22,
             font(13.5f, true), colors().text);
        canvas.drawCircle(r.left() + 45, r.top() + 35, 3,
                          fill(connected ? colors().success : colors().warning));
        text(canvas, fit(statusOf(model.accounts[i]), font(11.5f), w - 66), r.left() + 54,
             r.top() + 39, font(11.5f), colors().muted);
    }
    page.y += 78;

    const int tab = model.providerTab;
    const bool signs = tab == kClaude || tab == kCodex;  // The others sign in from their terminal.
    const Account& account = model.accounts[tab];
    const bool connected = account.status == Status::Connected;
    page.group(3);
    page.row("Account", statusOf(account), 140);
    if (!connected && signs)
        page.button(110, account.status == Status::SigningIn ? "Cancel" : "Sign in", Action::SignIn, tab,
                    account.status != Status::SigningIn,
                    account.status != Status::NotInstalled && account.status != Status::Checking);
    page.next();
    page.toggle("Enabled", "Allow sending messages with this provider.",
                static_cast<Setting>(static_cast<int>(Setting::ClaudeEnabled) + tab));
    const std::string& command = model.command[tab];
    page.row("Command", command.empty() ? "Found automatically on this computer." : command, 220);
    page.button(96, "Choose\xE2\x80\xA6", Action::ChooseCommand, tab);
    if (!command.empty()) page.button(80, "Reset", Action::ResetCommand, tab, false, true, 104);
    page.next();

    if (!signs) return;
    page.heading("Sign in again");
    page.group(1);
    page.row("Start a new sign-in",
             "Use this if replies fail with an expired or revoked login.", 140);
    page.button(110, account.status == Status::SigningIn ? "Cancel" : "Sign in", Action::SignIn, tab, false,
                account.status != Status::NotInstalled);
    page.next();
}

void threadsPage(Page& page) {
    page.heading("New threads");
    page.group(2);
    page.dropdown("Provider", "Who answers a new thread.", Menu::Provider);
    page.dropdown("Permissions", "What a reply may do without asking. Restricted only reads.",
                  Menu::Access);
    page.heading("Claude");
    page.group(2);
    page.dropdown("Model", "Default follows your Claude Code setting.", Menu::ClaudeModel);
    page.dropdown("Effort", "How long it thinks.", Menu::ClaudeEffort);
    page.heading("Codex");
    page.group(2);
    page.dropdown("Model", "Default follows your Codex setting.", Menu::CodexModel);
    page.dropdown("Effort", "How long it thinks.", Menu::CodexEffort);
    page.heading("OpenCode");
    page.group(1);
    page.dropdown("Model", "Default follows your OpenCode setting.", Menu::OpenCodeModel);
    page.heading("Antigravity");
    page.group(1);
    page.dropdown("Model", "Effort is part of the model's name.", Menu::AntigravityModel);
}

void projects(Page& page) {
    const Model& model = page.model();
    SkCanvas& canvas = page.canvas();
    page.y += 16;
    page.group(2);
    page.action("Import projects and their threads",
                std::to_string(model.projects.size()) + " projects and " +
                    std::to_string(model.threads.size()) + " threads in the list",
                "Open", Action::ImportAgain);
    page.action("Add a project", "Pick a folder on this computer.", "Add project",
                Action::AddFolder);

    page.heading("Your projects");
    if (model.projects.empty()) return page.empty("No projects yet.");
    constexpr float kLine = 46;
    page.group(static_cast<int>(model.projects.size()), kLine);
    for (size_t i = 0; i < model.projects.size(); ++i, page.y += kLine) {
        if (!page.seen(kLine)) continue;
        const Project& project = model.projects[i];
        if (i) line(canvas, page.x + 1, page.y + 0.5f, page.x + page.width - 1, page.y + 0.5f);
        badge(canvas, project.name, page.x + 16, page.y + 14);
        const std::string name = fit(project.name, font(13.5f, true), 200);
        text(canvas, name, page.x + 44, page.y + 28, font(13.5f, true), colors().text);
        const float after = page.x + 56 + textWidth(name, font(13.5f, true));
        text(canvas, fit(project.path, font(12), page.x + page.width - 110 - after), after,
             page.y + 28, font(12), colors().muted);
        const bool asking = model.pendingRemove == static_cast<int>(i);
        const SkRect r = SkRect::MakeXYWH(page.x + page.width - 96, page.y + 9, 82, 28);
        if (r.bottom() <= page.area.bottom() && r.top() >= page.area.top())
            page.view.button(r, asking ? "Confirm" : "Remove", Action::RemoveProject,
                             static_cast<int>(i), asking);
    }
}

// Rows of name and value collected by the app.
void facts(Page& page, const char* title, const char* prefix) {
    const Model& model = page.model();
    const std::string start = prefix;
    int count = 0;
    for (const auto& fact : model.diagnostics) count += fact.first.starts_with(start);
    if (!count) return;
    page.heading(title);
    constexpr float kLine = 46;
    page.group(count, kLine);
    for (const auto& fact : model.diagnostics) {
        if (!fact.first.starts_with(start)) continue;
        if (page.seen(kLine)) {
            text(page.canvas(), fact.first.substr(start.size()), page.x + 16, page.y + 28,
                 font(13.5f, true), colors().text);
            textRight(page.canvas(), fit(fact.second, font(13), page.width * 0.65f),
                      page.x + page.width - 16, page.y + 28, font(13), colors().muted);
        }
        page.y += kLine;
    }
}

void sourceControl(Page& page) {
    page.y += 16;
    page.group(1);
    page.action("Git", "Branches are read from each project folder.", "Refresh", Action::Refresh);
    facts(page, "Tools", "git:");
    facts(page, "Recent repositories", "repo:");
}

void archived(Page& page) {
    const Model& model = page.model();
    page.heading("Archived threads");
    int count = 0;
    for (const Thread& thread : model.threads)
        count += std::find(model.archived.begin(), model.archived.end(), thread.source + thread.id) !=
                 model.archived.end();
    if (!count) return page.empty("Nothing archived. Use the box icon above a thread to archive it.");
    page.group(count);
    for (size_t i = 0; i < model.threads.size(); ++i) {
        const Thread& thread = model.threads[i];
        if (std::find(model.archived.begin(), model.archived.end(), thread.source + thread.id) ==
            model.archived.end())
            continue;
        page.action(thread.title, thread.project, "Restore", Action::Restore, static_cast<int>(i));
    }
}

void diagnostics(Page& page) {
    page.y += 16;
    page.group(1);
    page.action("Diagnostics", "Memory in use and the tools this app runs.", "Refresh",
                Action::Refresh);
    facts(page, "Memory", "mem:");
    facts(page, "Tools", "tool:");
}

void about(Page& page) {
    const Model& model = page.model();
    page.heading("T3 Code Native (T3++)");
    page.group(3);
    page.info("Version", "This build.", model.version);
    const bool found = !model.updateVersion.empty();
    page.row("Updates",
             !model.updateNote.empty() ? model.updateNote
             : found                   ? "Version " + model.updateVersion + " is available."
                                       : "New versions come from the project's GitHub releases.",
             150);
    page.button(130, found ? "Install update" : "Check now",
                found ? Action::UpdateInstall : Action::UpdateCheck, 0, found, !model.updating);
    page.next();
    page.toggle("Check for updates", "When the app starts, and every few hours.", Setting::CheckUpdates);
    page.y += 16;
    page.group(3);
    page.info("Interface", "Native Win32 window, drawn with Skia.", "No web view");
    page.info("Backend", "Runs only while the app is open.", "127.0.0.1:3091");
    page.info("Based on", "The design of T3 Code by T3 Tools.", "MIT license");
}

}  // namespace

void drawSettings(View& view, float width, float height) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;

    // The app stays visible, dimmed, behind the dialog. Clicking it closes the dialog.
    // Nothing there may react to the mouse, whose position counts among the dialog's buttons.
    View behind{view.canvas, view.frame, view.model, -1, -1};
    drawMain(behind, width, height);
    view.frame = Frame{};
    const float open = easeOut(model.motion.dialog);
    canvas.drawRect(SkRect::MakeWH(width, height),
                    fill(faded(colors().dark ? 0xB0000000 : 0x60000000, open)));
    view.hit(SkRect::MakeWH(width, height), Action::CloseSettings);

    const float marginX = width > 1100 ? 80.0f : 16.0f;
    const float marginY = height > 700 ? 56.0f : kCaptionHeight;  // Clear of the window buttons.
    const SkRect dialog = SkRect::MakeLTRB(marginX, marginY, width - marginX, height - marginY);
    view.hit(dialog, Action::None);  // Clicks inside stay inside.
    const bool opening = open < 1;
    if (opening) {  // Grow and fade into place.
        canvas.saveLayerAlphaf(nullptr, open);
        canvas.translate(dialog.centerX(), dialog.centerY());
        canvas.scale(0.96f + 0.04f * open, 0.96f + 0.04f * open);
        canvas.translate(-dialog.centerX(), -dialog.centerY());
    }
    box(canvas, dialog, 16, colors().background, colors().border);
    canvas.save();
    canvas.clipRRect(SkRRect::MakeRectXY(dialog.makeInset(1, 1), 15, 15), true);

    const float divider = dialog.left() + kNavWidth;
    canvas.drawRect(SkRect::MakeLTRB(dialog.left(), dialog.top(), divider, dialog.bottom()),
                    fill(colors().christmas ? colors().sidebar
                         : colors().dark    ? 0xFF111111
                                            : colors().sidebar));
    line(canvas, divider, dialog.top(), divider, dialog.bottom());

    // Rows shrink a little when the window is short. Find where each page sits first,
    // because the highlight glides between them.
    const float space = dialog.height() - 62 - 3 * 28;
    const float step = std::min(36.0f, space / kSettingsPages);
    float places[kSettingsPages];
    // Search opens the command palette.
    const SkRect find = SkRect::MakeXYWH(dialog.left() + 8, dialog.top() + 9, kNavWidth - 16, 32);
    if (view.hit(find, Action::Palette)) round(canvas, find, 8, view.hover(colors().raised));
    icon(canvas, kSearch, find.left() + 9, find.top() + 9, 14, colors().muted);
    text(canvas, "Search", find.left() + 33, find.centerY() + 5, font(14, true), colors().muted);
    float at = dialog.top() + 48;
    for (int i = 0; i < kSettingsPages; ++i, at += step) {
        if (kPages[i].group) at += 28;
        places[i] = at;
    }
    const float height_ = step - 4;
    const int below = std::clamp(static_cast<int>(model.motion.nav), 0, kSettingsPages - 1);
    const int above = std::min(below + 1, kSettingsPages - 1);
    const float mark = places[below] + (places[above] - places[below]) *
                                           (model.motion.nav - static_cast<float>(below));
    round(canvas, SkRect::MakeXYWH(dialog.left() + 8, mark, kNavWidth - 16, height_), 8,
          colors().raisedHover);
    for (int i = 0; i < kSettingsPages; ++i) {
        const NavItem& item = kPages[i];
        const float y = places[i];
        if (item.group)
            text(canvas, item.group, dialog.left() + 16, y - 9, font(12, true), colors().dim);
        const SkRect r = SkRect::MakeXYWH(dialog.left() + 8, y, kNavWidth - 16, height_);
        const bool current = model.settingsPage == i;
        const bool hot = view.hit(r, Action::SettingsPage, i);
        if (hot && !current) round(canvas, r, 8, view.hover(colors().raised));
        const SkColor ink = current ? colors().text : colors().muted;
        icon(canvas, item.mark, r.left() + 10, r.centerY() - 7, 14, ink);
        text(canvas, item.name, r.left() + 34, r.centerY() + 5, font(13.5f, true), ink);
    }

    const float top = dialog.top() + kHeaderHeight;
    line(canvas, divider, top, dialog.right(), top);
    text(canvas, "Settings", divider + 20, dialog.top() + 29, font(13.5f, true), colors().muted);
    const float slash = divider + 32 + textWidth("Settings", font(13.5f, true));
    text(canvas, "/", slash, dialog.top() + 29, font(13.5f), colors().dim);
    text(canvas, kPages[model.settingsPage].name, slash + 16, dialog.top() + 29, font(13.5f, true),
         colors().text);
    view.iconButton(dialog.right() - 40, dialog.top() + 10, kCross, Action::CloseSettings);
    const float restoreWidth = 188;
    const SkRect restore = SkRect::MakeXYWH(dialog.right() - 52 - restoreWidth, dialog.top() + 10,
                                            restoreWidth, 28);
    if (view.hit(restore, Action::ResetDefaults)) round(canvas, restore, 7, colors().raised);
    icon(canvas, kRestore, restore.left() + 9, restore.top() + 7, 14, colors().muted);
    text(canvas, "Restore device defaults", restore.left() + 28, restore.top() + 19,
         font(12, true), colors().muted);

    const SkRect area = SkRect::MakeLTRB(divider + 1, top + 1, dialog.right(), dialog.bottom());
    const float column = std::min(kColumn, area.width() - 40);
    view.frame.content = dialog;
    canvas.save();
    canvas.clipRect(area);
    const float shown = easeOut(model.motion.page);
    Page page{view, area, area.centerX() - column / 2, column,
              top + 8 - model.motion.pageScroll + (1 - shown) * 12};
    void (*const kDraw[kSettingsPages])(Page&) = {
        general, appearance, chatPage, keybindings, providers, threadsPage,
        projects, sourceControl, archived, diagnostics, about};
    kDraw[std::clamp(model.settingsPage, 0, kSettingsPages - 1)](page);
    if (shown < 1) canvas.drawRect(area, fill(faded(colors().background, 1 - shown)));
    canvas.restore();
    canvas.restore();
    if (opening) canvas.restore();
    view.frame.contentMax = std::max(0.0f, page.y + model.motion.pageScroll + 20 - area.bottom());
}

}  // namespace ui
