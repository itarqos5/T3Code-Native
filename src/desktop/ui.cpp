// The setup screens (accounts, then import), and which screen to draw.

#include "ui.h"

#include <algorithm>

#include "draw.h"
#include "snow.h"
#include "include/core/SkPath.h"

namespace ui {
namespace {

// T3 Code's "Set up your agents" screen.
void accounts(View& view, float width, float height) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const float column = std::min(720.0f, width - 48);
    const float left = (width - column) / 2;
    const float right = left + column;
    const float top = std::clamp(height * 0.1f, 24.0f, 96.0f);

    const SkFont title = font(24, true);
    const std::string lead = "Set up your agents. ";
    text(canvas, lead, left, top + 8, title, colors().text);
    text(canvas, "Sign in, or auto-detect.", left + textWidth(lead, title), top + 8, title,
         colors().muted);

    bool checking = false;
    bool anyConnected = false;
    for (const Account& account : model.accounts) {
        checking |= account.status == Status::Checking;
        anyConnected |= account.status == Status::Connected;
    }
    view.button(SkRect::MakeXYWH(right - 108, top - 12, 108, 30), "Auto-detect", Action::Detect, 0,
                false, !checking);
    line(canvas, left, top + 56.5f, right, top + 56.5f);
    text(canvas, "Agents", left, top + 98, font(14), colors().muted);

    float y = top + 72;
    for (int i = 0; i < kProviderCount; ++i, y += 52) {
        const Account& account = model.accounts[i];
        const bool claude = i == kClaude;
        const bool connected = account.status == Status::Connected;
        const bool waiting = account.status == Status::SigningIn;
        std::string status;
        switch (account.status) {
            case Status::Checking: status = "Detecting\xE2\x80\xA6"; break;
            case Status::NotInstalled: status = "Not installed"; break;
            case Status::SigningIn: status = "Finish signing in in your browser"; break;
            case Status::Connected: status = "Connected"; break;
            default: status = "Not signed in"; break;
        }
        if (!account.detail.empty()) status = account.detail;
        logo(canvas, static_cast<Provider>(i), left + 137, y + 10, 18,
             claude ? kClaudeOrange : colors().muted);
        text(canvas, kProviderNames[i], left + 168, y + 15, font(14, true), colors().text);
        text(canvas, status, left + 168, y + 34, font(12.5f),
             connected ? colors().success : colors().muted);
        if (connected || i == kClaude || i == kCodex)  // The others sign in from their terminal.
            view.button(SkRect::MakeXYWH(right - 92, y + 8, 92, 28),
                    connected ? "Connected" : waiting ? "Cancel" : "Sign in",
                    Action::SignIn, i, !connected && !waiting,
                    !connected && account.status != Status::NotInstalled &&
                        account.status != Status::Checking);
    }
    line(canvas, left, y + 12.5f, right, y + 12.5f);
    text(canvas, "Projects \xC2\xB7 imported in the next step", left, y + 58, font(14),
         colors().dim);
    view.button(SkRect::MakeXYWH(right - 76, y + 37, 76, 34), "Start", Action::Continue, 0, true,
                anyConnected);
    const SkRect skip = SkRect::MakeXYWH(right - 304, y + 37, 216, 34);
    if (view.hit(skip, Action::Continue)) round(canvas, skip, 8, view.hover(colors().raised));
    centered(canvas, "Start without an agent", skip.centerX(), y + 59, font(15, true),
             colors().muted);
    if (!model.error.empty())
        centered(canvas, model.error, width / 2, y + 108, font(13), colors().error);
}

const char* note(const std::string& id) {
    if (id == "claude") return "Sessions from the terminal and editors";
    if (id == "claude-app") return "Code sessions only; chats are stored online";
    return nullptr;
}

void importer(View& view, float width, float height) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const float cx = width / 2;
    const float column = 560;
    const float left = cx - column / 2;
    const float rows = static_cast<float>(std::max<size_t>(model.sources.size(), 1));
    const float top = std::max(24.0f, (height - (170 + rows * 62)) / 2);

    centered(canvas, "Import your projects", cx, top + 30, font(26, true), colors().text);
    centered(canvas, "Choose where to copy projects and threads from. The originals are not changed.",
             cx, top + 58, font(14), colors().muted);

    float y = top + 84;
    bool any = false;
    if (model.sourcesLoading) {
        centered(canvas, "Looking on this computer\xE2\x80\xA6", cx, y + 36, font(14),
                 colors().muted);
        y += 62;
    }
    for (size_t i = 0; i < model.sources.size() && !model.sourcesLoading; ++i, y += 62) {
        const Source& source = model.sources[i];
        const bool found = source.projects > 0 || source.threads > 0;
        const SkRect r = SkRect::MakeXYWH(left, y, column, 54);
        const bool hot = view.hit(r, Action::ToggleSource, static_cast<int>(i),
                                  found && !model.importing);
        box(canvas, r, 12, hot ? colors().raised : colors().card,
            source.selected ? colors().accent : colors().border);
        const SkRect check = SkRect::MakeXYWH(left + 16, y + 18, 18, 18);
        if (source.selected) {
            round(canvas, check, 5, colors().accent);
            icon(canvas, kCheck, check.left() + 2, check.top() + 2, 14, kWhite);
        } else {
            box(canvas, check, 5, colors().background, colors().border);
        }
        const SkColor ink = found ? colors().text : colors().dim;
        const char* detail = note(source.id);
        text(canvas, source.name, left + 48, detail ? y + 24 : y + 32, font(14.5f, true), ink);
        if (detail) text(canvas, detail, left + 48, y + 42, font(11.5f), colors().dim);
        const std::string count =
            found ? std::to_string(source.projects) + " projects, " +
                        std::to_string(source.threads) + " threads"
                  : "Nothing found";
        textRight(canvas, count, left + column - 18, y + 32, font(12.5f), colors().muted);
        any |= source.selected;
    }

    if (!model.error.empty()) centered(canvas, model.error, cx, y + 12, font(13), colors().error);
    view.button(SkRect::MakeXYWH(left, y + 26, 120, 40), "Back", Action::ImportBack, 0, false,
                !model.importing);
    if (!model.importFromSettings)
        view.button(SkRect::MakeXYWH(left + column - 282, y + 26, 120, 40), "Skip",
                    Action::SkipImport, 0, false, !model.importing);
    view.button(SkRect::MakeXYWH(left + column - 150, y + 26, 150, 40),
                model.importing ? "Importing\xE2\x80\xA6" : "Import", Action::Import, 0, true,
                any && !model.importing);
}

constexpr const char* kEfforts[] = {"", "low", "medium", "high", "xhigh", "max"};
constexpr const char* kEffortNames[] = {"Default effort", "Low", "Medium", "High", "Extra high", "Max"};

// The open dropdown, drawn over everything else.
void popup(View& view, float width, float height) {
    const Model& model = view.model;
    SkCanvas& canvas = view.canvas;
    const MenuList list = menuList(model, model.menu);
    const SkRect anchor = view.frame.anchor;
    if (anchor.isEmpty() || list.labels.empty()) return;

    const float extra = list.logos.empty() ? 0.0f : 24.0f;
    float w = std::max(anchor.width(), 160.0f);
    for (const std::string& label : list.labels)
        w = std::max(w, textWidth(label, font(13)) + 52 + extra);
    // Long lists get shorter rows so they stay inside the window.
    const float step = std::min(30.0f, (height - 24) / list.labels.size());
    const float h = list.labels.size() * step + 8;
    const float x = std::clamp(anchor.left(), 8.0f, std::max(8.0f, width - w - 8));
    float y = anchor.bottom() + 6;  // Below, or above when there is no room.
    if (y + h > height - 8) y = std::max(8.0f, anchor.top() - h - 6);

    view.hit(SkRect::MakeWH(width, height), Action::CloseMenu);
    const SkRect r = SkRect::MakeXYWH(x, y, w, h);
    view.hit(r, Action::None);
    round(canvas, r.makeOffset(0, 4).makeOutset(2, 2), 12, 0x40000000);
    box(canvas, r, 10, colors().card, colors().border);
    for (size_t i = 0; i < list.labels.size(); ++i) {
        const SkRect row = SkRect::MakeXYWH(x + 4, y + 4 + i * step, w - 8, step);
        if (view.hit(row, Action::PickMenu, static_cast<int>(i)))
            round(canvas, row, 7, view.hover(colors().raisedHover));
        if (static_cast<int>(i) == list.current)
            icon(canvas, kCheck, row.left() + 8, row.centerY() - 7, 14, colors().accent);
        if (static_cast<int>(i) == list.split)
            line(canvas, row.left() + 6, row.top() + 0.5f, row.right() - 6, row.top() + 0.5f);
        if (extra > 0 && list.logos[i] >= 0)
            logo(canvas, static_cast<Provider>(list.logos[i]), row.left() + 30, row.centerY() - 7,
                 14, list.logos[i] == kClaude ? kClaudeOrange : colors().text);
        text(canvas, list.labels[i], row.left() + 30 + extra, row.centerY() + 4.5f, font(13),
             colors().text);
    }
}

// A string of fairy lights along the top edge. When it snows, they twinkle too (see snow.cpp).
void lights(SkCanvas& canvas, float width) {
    int i = 0;
    for (float x = snow::kFirstBulb - snow::kBulbGap / 2; x < width; x += snow::kBulbGap, ++i) {
        const float middle = x + snow::kBulbGap / 2;
        const SkPath wire = SkPath().moveTo(x, 0).quadTo(middle, 8, x + snow::kBulbGap, 0);
        canvas.drawPath(wire, stroke(colors().dark ? 0xFF5C7A96 : 0xFF33503F, 1.2f));
        const SkColor bulb = snow::kBulbs[i % 4];
        canvas.drawCircle(middle, snow::kBulbY, 7.5f, fill(SkColorSetA(bulb, 0x26)));
        round(canvas, SkRect::MakeXYWH(middle - 2.2f, 3.2f, 4.4f, 3), 1, 0xFF3D4F45);
        canvas.drawOval(SkRect::MakeXYWH(middle - 3, 5.5f, 6, 8), fill(bulb));
        canvas.drawCircle(middle - 1, 8, 1, fill(0xB0FFFFFF));
    }
}

// T3's command palette: actions, projects and threads in one searchable list.
void palette(View& view, float width, float height) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const std::vector<PaletteItem> items = paletteItems(model);
    constexpr int kShown = 10;
    const float w = std::min(576.0f, width - 32);
    const float x = (width - w) / 2;

    // Rows around the chosen one, with a heading wherever the section changes.
    const int count = static_cast<int>(items.size());
    const int chosen = std::clamp(model.paletteIndex, 0, std::max(0, count - 1));
    const int first = std::clamp(chosen - kShown + 3, 0, std::max(0, count - kShown));
    const int last = std::min(count, first + kShown);
    float body = count ? 8.0f : 48.0f;
    for (int i = first; i < last; ++i)
        body += 32 + (i == first || items[i].section != items[i - 1].section ? 28 : 0);
    const float h = 48 + body + 42;
    const float y = std::max(24.0f, (height - h) * 0.4f);

    canvas.drawRect(SkRect::MakeWH(width, height), fill(colors().dark ? 0xB8000000 : 0x60000000));
    view.hit(SkRect::MakeWH(width, height), Action::ClosePalette);
    const SkRect r = SkRect::MakeXYWH(x, y, w, h);
    view.hit(r, Action::None);
    box(canvas, r, 16, colors().background, colors().border);

    icon(canvas, kSearch, x + 18, y + 17, 16, colors().muted);
    const SkFont input = font(14);
    std::string typed = fit(model.search, input, w - 70);
    if (model.addingFolder) {  // A long path shows its end, where the typing is.
        typed = model.search;
        while (!typed.empty() && textWidth(typed, input) > w - 70) {
            typed.erase(0, 1);
            while (!typed.empty() && (typed[0] & 0xC0) == 0x80) typed.erase(0, 1);
        }
    }
    if (model.searchAll)
        round(canvas, SkRect::MakeXYWH(x + 41, y + 15, textWidth(typed, input) + 2, 20), 3,
              faded(colors().accent, 0.45f));
    text(canvas,
         !typed.empty() ? typed
         : model.addingFolder ? "Enter a folder path\xE2\x80\xA6"
         : model.pickingProject ? "Search projects\xE2\x80\xA6"
                                : "Search commands, projects, and threads\xE2\x80\xA6",
         x + 42, y + 30, input, typed.empty() ? colors().muted : colors().text);
    const float caret = x + 42 + textWidth(typed, input);
    canvas.drawLine(caret, y + 16, caret, y + 34, stroke(colors().text));

    float top = y + 48;
    if (!count) centered(canvas, "Nothing matches.", x + w / 2, top + 28, font(13), colors().muted);
    for (int i = first; i < last; ++i) {
        const PaletteItem& item = items[i];
        if (i == first || item.section != items[i - 1].section) {
            text(canvas, item.section, x + 17, top + 20, font(12, true), colors().muted);
            top += 28;
        }
        const SkRect row = SkRect::MakeXYWH(x + 9, top, w - 18, 32);
        const bool hot = view.hit(row, item.action, item.arg);
        if (i == chosen) round(canvas, row, 8, colors().raised);
        else if (hot) round(canvas, row, 8, view.hover(colors().raised));
        if (item.mark < 0) badge(canvas, item.label, x + 17, top + 7);
        else icon(canvas, static_cast<Icon>(item.mark), x + 17, top + 8, 16, colors().muted);
        float right = row.right() - 8;
        if (!item.keys.empty()) {
            const float kw = textWidth(item.keys, font(12, true)) + 12;
            round(canvas, SkRect::MakeXYWH(right - kw, top + 6, kw, 20), 4, colors().raised);
            centered(canvas, item.keys, right - kw / 2, top + 20.5f, font(12, true), colors().muted);
            right -= kw + 8;
        }
        const SkFont label = font(14, true);
        const std::string shown = fit(item.label, label, right - x - 44);
        text(canvas, shown, x + 41, top + 21, label, colors().text);
        const float after = x + 49 + textWidth(shown, label);
        if (right - after > 40)
            text(canvas, fit(item.detail, font(12), right - after), after, top + 21, font(12),
                 colors().dim);
        top += 32;
    }

    line(canvas, x, r.bottom() - 42, x + w, r.bottom() - 42);
    float at = x + 17;
    const auto hint = [&](const char* key, const char* what) {
        const float kw = textWidth(key, font(12, true)) + 12;
        round(canvas, SkRect::MakeXYWH(at, r.bottom() - 31, kw, 20), 4, colors().raised);
        centered(canvas, key, at + kw / 2, r.bottom() - 16.5f, font(12, true), colors().text);
        text(canvas, what, at + kw + 6, r.bottom() - 16.5f, font(13), colors().muted);
        at += kw + textWidth(what, font(13)) + 20;
    };
    hint("\xE2\x86\x91 \xE2\x86\x93", "Navigate");
    hint("Enter", "Select");
    hint("Esc", "Close");
}

}  // namespace

std::vector<PaletteItem> paletteItems(const Model& model) {
    std::vector<PaletteItem> items;
    const auto matches = [&](const std::string& value) {
        const auto same = [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) ==
                   std::tolower(static_cast<unsigned char>(b));
        };
        return model.search.empty() ||
               std::search(value.begin(), value.end(), model.search.begin(), model.search.end(),
                           same) != value.end();
    };
    const auto add = [&](const char* section, const std::string& label, const std::string& detail,
                         Action action, int arg, int mark, const char* keys = "") {
        if (matches(label) || (mark < 0 && matches(detail)))
            items.push_back({section, label, detail, keys, action, arg, mark});
    };
    if (model.addingFolder) {
        const size_t cut = model.search.find_last_of("\\/") + 1;
        const std::string part = model.search.substr(cut);
        const auto put = [&](const char* section, const std::string& label, const std::string& detail,
                             Action action, int arg, int mark) {
            items.push_back({section, label, detail, "", action, arg, mark});
        };
        if (part.empty() && !model.browsing.empty())
            put("Add folder", "Add this folder", model.browsing, Action::AddHere, 0, kFolderPlus);
        for (size_t i = 0; i < model.folders.size() && items.size() < 300; ++i)
            if (_strnicmp(model.folders[i].c_str(), part.c_str(), part.size()) == 0)
                put("Folders", model.folders[i], "", Action::BrowseInto, static_cast<int>(i), kFolder);
        if (part.empty() && model.browsing.size() > 3)
            put("Folders", "..", "Up one folder", Action::BrowseUp, 0, kFolder);
        put("More", "Choose in Explorer\xE2\x80\xA6", "", Action::PickFolder, 0, kMonitor);
        return items;
    }
    if (!model.pickingProject) {
        const int current = shownProject(model);
        if (current >= 0)
            add("Actions", "New thread in " + model.projects[current].name, "", Action::NewThread, 0,
                kCompose, "Ctrl N");
        add("Actions", "New thread in\xE2\x80\xA6", "", Action::PaletteProjects, 0, kCompose);
        add("Actions", "Add folder", "", Action::AddFolder, 0, kFolderPlus);
        add("Actions", "Import projects", "from your other tools", Action::ImportAgain, 0, kFolder);
        add("Actions", "Toggle light and dark", "", Action::ToggleTheme, 0, kSun, "Ctrl Shift L");
        add("Actions", "Toggle sidebar", "", Action::ToggleSidebar, 0, kSidebarToggle, "Ctrl B");
        add("Actions", "Open settings", "", Action::OpenSettings, 0, kGear, "Ctrl ,");
    } else {
        add("Projects", "All projects", "", Action::AllProjects, 0, kFolder);
    }
    if (model.pickingProject || !model.search.empty())
        for (size_t i = 0; i < model.projects.size(); ++i)
            add("Projects", model.projects[i].name, model.projects[i].path, Action::SelectProject,
                static_cast<int>(i), -1);
    if (!model.pickingProject && !model.search.empty())
        for (size_t i = 0; i < model.threads.size() && items.size() < 200; ++i)
            add("Threads", model.threads[i].title, "", Action::SelectThread, static_cast<int>(i),
                kChat);
    return items;
}

bool continuable(const Model& model) {
    if (model.newThread || model.thread < 0) return false;
    return providerOf(model.threads[model.thread].source) >= 0;
}

int composerProvider(const Model& model) {
    if (!continuable(model)) return model.provider;
    return providerOf(model.threads[model.thread].source);
}

MenuList menuList(const Model& model, Menu menu) {
    MenuList list;
    const auto models = [&](int provider) {
        for (size_t i = 0; i < model.models[provider].size(); ++i) {
            list.labels.push_back(model.models[provider][i].name);
            if (model.models[provider][i].id == model.chosenModel[provider])
                list.current = static_cast<int>(i);
        }
    };
    const auto efforts = [&](int provider) {
        const int count = provider == kClaude ? 6 : 5;  // Codex has no "max" for every model.
        for (int i = 0; i < count; ++i) {
            list.labels.push_back(kEffortNames[i]);
            if (model.effort[provider] == kEfforts[i]) list.current = i;
        }
    };
    const int provider = composerProvider(model);
    switch (menu) {
        case Menu::Provider:
            list.labels.assign(kProviderNames, kProviderNames + kProviderCount);
            for (int p = 0; p < kProviderCount; ++p) list.logos.push_back(p);
            list.current = model.provider;
            break;
        case Menu::UsageProvider:
            list.labels.push_back("All providers");
            list.logos.push_back(-1);
            for (int p = 0; p < kProviderCount; ++p) {
                list.labels.push_back(kProviderNames[p]);
                list.logos.push_back(p);
            }
            list.current = model.usage.filter;
            break;
        case Menu::Model: {
            // The provider's own models, then, for a new thread, the other providers.
            int current = 0;
            for (const ModelChoice& choice : model.models[provider]) {
                if (choice.id == model.chosenModel[provider])
                    current = static_cast<int>(list.labels.size());
                list.labels.push_back(choice.name);
                list.logos.push_back(provider);
            }
            list.current = current;
            list.split = static_cast<int>(list.labels.size());
            for (int p = 0; !continuable(model) && p < kProviderCount; ++p) {
                if (p == provider || model.accounts[p].status == Status::NotInstalled) continue;
                list.labels.push_back("Use " + std::string(kProviderNames[p]));
                list.logos.push_back(p);
            }
            const int effort = composerProvider(model);
            std::string level = kEffortNames[0];
            for (int i = 0; i < 6; ++i)
                if (model.effort[effort] == kEfforts[i]) level = kEffortNames[i];
            constexpr const char* kAccess[] = {"Restricted", "Edit files", "Full access"};
            // OpenCode and Antigravity pick effort by model.
            if (effort == kClaude || effort == kCodex) {
                list.labels.push_back("Effort: " + std::string(model.effort[effort].empty() ? "Default" : level));
                list.logos.push_back(-1);
            }
            list.labels.push_back("Permissions: " + std::string(kAccess[model.access]));
            list.logos.push_back(-1);
            break;
        }
        case Menu::Effort: efforts(provider); break;
        case Menu::Access:
            list.labels = {"Restricted", "Edit files", "Full access"};
            list.current = model.access;
            break;
        case Menu::SendKey:
            list.labels = {"Enter", "Ctrl + Enter"};
            list.current = model.sendKey;
            break;
        case Menu::UiScale:
            list.labels = {"90%", "100%", "110%", "125%"};
            list.current = model.uiScale;
            break;
        case Menu::TextSize:
            list.labels = {"Small", "Default", "Large", "Extra large"};
            list.current = model.textSize;
            break;
        case Menu::OpenCodeModel: models(kOpenCode); break;
        case Menu::AntigravityModel: models(kAntigravity); break;
        case Menu::ClaudeModel: models(kClaude); break;
        case Menu::CodexModel: models(kCodex); break;
        case Menu::ClaudeEffort: efforts(kClaude); break;
        case Menu::CodexEffort: efforts(kCodex); break;
        case Menu::Branch:
            for (const std::string& name : model.git.branches) {
                if (name == model.git.branch) list.current = static_cast<int>(list.labels.size());
                list.labels.push_back(name);
            }
            list.split = static_cast<int>(list.labels.size());
            list.labels.push_back("New branch\xE2\x80\xA6");
            break;
        case Menu::None: break;
    }
    return list;
}

const Live* liveOf(const Model& model, const Thread& thread) {
    if (thread.source != "claude" && thread.source != "claude-app") return nullptr;
    for (const Live& live : model.live)
        if (live.id == thread.id) return &live;
    return nullptr;
}

const Live* liveShown(const Model& model) {
    if (model.newThread || model.thread < 0 || model.thread >= static_cast<int>(model.threads.size()))
        return nullptr;
    return liveOf(model, model.threads[model.thread]);
}

int shownProject(const Model& model) {
    if (model.thread >= 0 && model.thread < static_cast<int>(model.threads.size())) {
        const std::string& path = model.threads[model.thread].project;
        for (size_t i = 0; i < model.projects.size(); ++i)
            if (model.projects[i].path == path) return static_cast<int>(i);
    }
    if (model.project >= 0 && model.project < static_cast<int>(model.projects.size()))
        return model.project;
    // A new thread needs a folder: the most recently used one.
    return model.newThread && !model.projects.empty() ? 0 : -1;
}

Frame draw(SkCanvas& canvas, float width, float height, const Model& model, int hovered,
           int focused) {
    Frame frame;
    View view{canvas, frame, model, hovered, focused};
    canvas.drawRect(SkRect::MakeWH(width, height), fill(colors().background));
    // A new screen rises the last few pixels into place.
    const float rise = (1 - easeOut(model.motion.enter)) * 18;
    canvas.save();
    canvas.translate(0, rise);
    // While a PC is asking to come in, nothing behind the question reacts to the mouse.
    const bool asked = !model.link.requests.empty() &&
                       (model.screen == Screen::Main || model.screen == Screen::Settings);
    View behind{canvas, frame, model, asked ? -1 : hovered, asked ? -1 : focused};
    switch (model.screen) {
        case Screen::Accounts: accounts(behind, width, height); break;
        case Screen::Import: importer(behind, width, height); break;
        case Screen::Main: drawMain(behind, width, height); break;
        case Screen::Settings: drawSettings(behind, width, height); break;
    }
    view.focusRing();
    if (model.menu != Menu::None) popup(view, width, height - rise);
    if (model.searching) palette(view, width, height - rise);
    if (asked) {
        frame = Frame{};
        drawRequest(view, width, height - rise);
    }
    canvas.restore();
    if (colors().christmas) lights(canvas, width);
    return frame;
}

}  // namespace ui
