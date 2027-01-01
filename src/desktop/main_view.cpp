// The main screen: sidebar, chat, message box and the project panel.

#include <algorithm>
#include <chrono>

#include "chat.h"
#include "draw.h"
#include "scenery.h"
#include "include/core/SkPath.h"
#include "include/effects/SkGradientShader.h"

namespace ui {
namespace {

float sidebarWidth = 256;  // Set from the model at the start of each frame.
constexpr float kHeaderHeight = 52;
constexpr float kColumnWidth = 736;
constexpr float kPanelWidth = 280;

std::string age(long long updated) {
    const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::system_clock::now().time_since_epoch())
                              .count();
    const long long minutes = std::max(0LL, (now - updated) / 60000);
    if (updated <= 0) return "";
    if (minutes < 1) return "now";
    if (minutes < 60) return std::to_string(minutes) + "m";
    if (minutes < 60 * 24) return std::to_string(minutes / 60) + "h";
    if (minutes < 60 * 24 * 7) return std::to_string(minutes / 1440) + "d";
    return std::to_string(minutes / (1440 * 7)) + "w";
}

std::string folderName(const std::string& path) {
    return path.substr(path.find_last_of('\\') + 1);
}

std::string sourceName(const std::string& source) {
    if (source == "claude") return "Claude Code";
    if (source == "claude-app") return "Claude app";
    if (source == "codex") return "Codex";
    if (source == "opencode") return "OpenCode";
    if (source == "antigravity") return "Antigravity";
    if (source == "kilo") return "Kilo Code";
    return "T3 Code";
}

// The agent's mark, or the tool's initials for tools without one.
void sourceMark(SkCanvas& canvas, const std::string& source, float right, float y) {
    if (source == "claude" || source == "claude-app")
        logo(canvas, kClaude, right - 14, y, 14, kClaudeOrange);
    else if (providerOf(source) >= 0)
        logo(canvas, static_cast<Provider>(providerOf(source)), right - 14, y, 14, colors().muted);
    else
        textRight(canvas, source == "kilo" ? "Kilo" : "T3", right, y + 11, font(11, true),
                  colors().dim);
}

// A sidebar row that highlights under the mouse or when selected.
void rowBackground(View& view, const SkRect& r, const SkRect& clip, Action action, int arg,
                   bool selected) {
    const bool hot = view.hit(r, action, arg, true, &clip);
    if (selected) box(view.canvas, r, 8, colors().raised, colors().border);
    else if (hot) round(view.canvas, r, 8, view.hover(colors().raised));
}

bool archivedThread(const Model& model, const Thread& thread) {
    return std::find(model.archived.begin(), model.archived.end(), thread.source + thread.id) !=
           model.archived.end();
}

void sidebarList(View& view, const SkRect& clip) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const float width = sidebarWidth;
    float y = clip.top() - model.motion.sidebarScroll;
    const std::string* filter =
        model.project >= 0 && model.project < static_cast<int>(model.projects.size())
            ? &model.projects[model.project].path
            : nullptr;
    bool any = false;
    for (size_t i = 0; i < model.threads.size(); ++i) {
        const Thread& thread = model.threads[i];
        if ((filter && thread.project != *filter) || archivedThread(model, thread)) continue;
        if (model.sidebarProvider && providerOf(thread.source) != model.sidebarProvider - 1) continue;
        any = true;
        if (y + 78 > clip.top() && y < clip.bottom()) {  // Rows out of view cost nothing.
            const bool selected = !model.pageShown() && static_cast<int>(i) == model.thread;
            rowBackground(view, SkRect::MakeXYWH(8, y, width - 17, 78), clip, Action::SelectThread,
                          static_cast<int>(i), selected);
            const std::string project = folderName(thread.project);
            const float right = width - 19;
            badge(canvas, project, 18, y + 9);
            text(canvas, fit(project, font(12), width - 110), 40, y + 21.5f, font(12),
                 colors().muted);
            bool asking = false;
            const std::string key = thread.source + thread.id;
            const auto among = [&](const std::vector<std::string>& keys) {
                return std::find(keys.begin(), keys.end(), key) != keys.end();
            };
            if (among(model.asking)) {
                asking = true;
                const float mark = right - textWidth("Approval", font(12, true));
                textRight(canvas, "Approval", right, y + 21.5f, font(12, true), colors().warning);
                icon(canvas, kShield, mark - 19, y + 10, 14, colors().warning);
            } else if (among(model.working)) {  // A reply from this app is streaming.
                textRight(canvas, "Working", right, y + 21.5f, font(12, true), colors().accent);
                canvas.drawCircle(right - textWidth("Working", font(12, true)) - 8, y + 17.5f, 3,
                                  fill(colors().accent));
            } else if (const Live* session = liveOf(model, thread)) {  // Running right now.
                asking = session->status == "waiting";
                const bool busy = session->status == "busy";
                const SkColor tone = asking ? colors().warning : busy ? colors().accent : colors().success;
                const std::string label =
                    !asking ? busy ? "Working" : session->status == "shell" ? "Waiting" : "Running"
                    : session->waitingFor.find("permission") != std::string::npos ? "Approval"
                                                                                 : "Input";
                textRight(canvas, label, right, y + 21.5f, font(12, true), tone);
                const float mark = right - textWidth(label, font(12, true));
                if (asking) icon(canvas, kShield, mark - 19, y + 10, 14, tone);
                else canvas.drawCircle(mark - 8, y + 17.5f, 3, fill(tone));
            } else {
                textRight(canvas, age(thread.updated), right, y + 21.5f, font(12), colors().muted);
            }
            const SkFont title = font(14, asking);  // Bold only when it wants you.
            text(canvas, fit(thread.title, title, width - 37), 18, y + 47, title, colors().text);
            icon(canvas, thread.branch.empty() ? kMonitor : kBranch, 18, y + 57, 14, colors().dim);
            text(canvas,
                 fit(thread.branch.empty() ? sourceName(thread.source) : thread.branch, font(12),
                     width - 100),
                 38, y + 68, font(12), colors().muted);
            sourceMark(canvas, thread.source, right, y + 57);
        }
        y += 80;
    }
    if (!any) {
        const std::string none =
            model.sidebarProvider
                ? "No " + std::string(kProviderNames[model.sidebarProvider - 1]) + " chats here."
                : "No threads here yet.";
        text(canvas, fit(none, font(13), width - 36), 18, y + 22, font(13), colors().muted);
        y += 34;
    }
    view.frame.sidebarMax = std::max(0.0f, y + model.motion.sidebarScroll - clip.bottom() + 8);
}

// One button per agent that has chats, to list only those. Returns the height it took.
float providerChips(View& view, float y) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    bool has[kProviderCount] = {};
    for (const Thread& thread : model.threads)
        if (const int p = providerOf(thread.source); p >= 0) has[p] = true;
    int agents = 0;
    for (const bool one : has) agents += one;
    if (agents < 2 && !model.sidebarProvider) return 0;  // Nothing to tell apart.

    float x = 8;
    const auto chip = [&](int value, float width) {
        const SkRect r = SkRect::MakeXYWH(x, y, width, 26);
        const bool hot = view.hit(r, Action::FilterProvider, value);
        if (model.sidebarProvider == value) box(canvas, r, 8, colors().raised, colors().border);
        else if (hot) round(canvas, r, 8, view.hover(colors().raised));
        x += width + 4;
        return r;
    };
    const SkRect all = chip(0, 38);
    text(canvas, "All", all.left() + 11, y + 17.5f, font(12, true),
         model.sidebarProvider ? colors().muted : colors().text);
    for (int p = 0; p < kProviderCount; ++p) {
        if (!has[p] && model.sidebarProvider != p + 1) continue;
        const SkRect r = chip(p + 1, 34);
        logo(canvas, static_cast<Provider>(p), r.left() + 10, y + 6, 14,
             p == kClaude                     ? kClaudeOrange
             : model.sidebarProvider == p + 1 ? colors().text
                                              : colors().muted);
    }
    return 32;
}

void sidebar(View& view, float height) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    canvas.drawRect(SkRect::MakeWH(sidebarWidth, height), fill(colors().sidebar));
    sidebarTop(canvas, sidebarWidth);
    sidebarBottom(canvas, sidebarWidth, height - 80);
    line(canvas, sidebarWidth - 0.5f, 0, sidebarWidth - 0.5f, height);
    view.frame.sidebar = SkRect::MakeWH(sidebarWidth, height);

    view.iconButton(10, 12, kSidebarToggle, Action::ToggleSidebar);
    text(canvas, "T3", 50, 31, font(14, true), colors().text);
    text(canvas, "Code Native (T3++)", 50 + textWidth("T3 ", font(14, true)), 31, font(14, true),
         colors().muted);
    santaHat(canvas, 53, 19);

    // Search opens the palette; beside it, the project filter and new thread.
    const SkRect search = SkRect::MakeXYWH(8, 62, sidebarWidth - 114, 30);
    if (view.hit(search, Action::Palette)) round(canvas, search, 8, view.hover(colors().raised));
    icon(canvas, kSearch, 17, 69, 15, colors().muted);
    text(canvas, "Search", 40, 82, font(14, true), colors().muted);
    view.iconButton(sidebarWidth - 94, 62, kFilter, Action::PaletteProjects, model.project >= 0);
    view.iconButton(sidebarWidth - 66, 62, kFolderPlus, Action::AddFolder);
    view.iconButton(sidebarWidth - 38, 62, kCompose, Action::NewThread);

    const SkRect connect = SkRect::MakeXYWH(8, 94, sidebarWidth - 17, 30);
    const bool hot = view.hit(connect, Action::OpenConnect);
    if (model.connect) box(canvas, connect, 8, colors().raised, colors().border);
    else if (hot) round(canvas, connect, 8, view.hover(colors().raised));
    icon(canvas, kMonitor, 17, 101, 15, model.connect ? colors().text : colors().muted);
    text(canvas, "T3 Connect", 40, 114, font(14, true), model.connect ? colors().text : colors().muted);

    float top = 130 + providerChips(view, 130);
    if (model.project >= 0 && model.project < static_cast<int>(model.projects.size())) {
        const Project& project = model.projects[model.project];
        const SkRect chip = SkRect::MakeXYWH(8, top, sidebarWidth - 17, 28);
        if (view.hit(chip, Action::AllProjects)) round(canvas, chip, 8, view.hover(colors().raised));
        badge(canvas, project.name, 18, top + 5);
        text(canvas, fit(project.name, font(13, true), sidebarWidth - 90), 40, top + 19, font(13, true),
             colors().text);
        icon(canvas, kCross, sidebarWidth - 32, top + 8, 12, colors().muted);
        top += 34;
    }

    const bool update = !model.updateVersion.empty();
    const SkRect list = SkRect::MakeLTRB(0, top, sidebarWidth - 1, height - (update ? 122.0f : 84.0f));
    canvas.save();
    canvas.clipRect(list);
    sidebarList(view, list);
    canvas.restore();

    if (update)
        view.button(SkRect::MakeXYWH(10, height - 118, sidebarWidth - 21, 30),
                    model.updating ? "Downloading\xE2\x80\xA6" : "Update to " + model.updateVersion,
                    Action::UpdateInstall, 0, true, !model.updating);

    size_t settled = 0;
    for (const Thread& thread : model.threads) settled += archivedThread(model, thread);
    const SkRect row = SkRect::MakeXYWH(8, height - 80, sidebarWidth - 17, 30);
    if (view.hit(row, Action::ShowArchived)) round(canvas, row, 8, view.hover(colors().raised));
    text(canvas, "Settled", 18, height - 60.5f, font(12, true), colors().muted);
    textRight(canvas, std::to_string(settled), sidebarWidth - 35, height - 60.5f, font(12),
              colors().muted);
    canvas.save();
    canvas.rotate(-90, sidebarWidth - 24, height - 65);
    icon(canvas, kChevronDown, sidebarWidth - 30, height - 71, 12, colors().muted);
    canvas.restore();
    view.iconButton(10, height - 38, kGear, Action::OpenSettings);
    view.iconButton(46, height - 38, colors().dark ? kSun : kMoon, Action::ToggleTheme);
    view.iconButton(sidebarWidth - 110, height - 38, kChart, Action::OpenUsage, model.hub == Hub::Usage);
    view.iconButton(sidebarWidth - 74, height - 38, kPullRequest, Action::OpenPulls, model.hub == Hub::Pulls);
    view.iconButton(sidebarWidth - 38, height - 38, kIssue, Action::OpenIssues, model.hub == Hub::Issues);
}

void header(View& view, float left, float width) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    float x = left + 20;
    if (!model.sidebarOpen) {
        view.iconButton(left + 10, 12, kSidebarToggle, Action::ToggleSidebar);
        x = left + 52;
    }
    if (model.hub == Hub::Usage) {
        usageHeader(view, x, width - 3 * kCaptionButtonWidth);
        return;
    }
    if (model.hub != Hub::None) {
        text(canvas, model.hub == Hub::Pulls ? "Pull requests" : "Issues", x, 31, font(14, true), colors().text);
        return;
    }
    if (model.connect) {
        text(canvas, "T3 Connect", x, 31, font(14, true), colors().text);
        return;
    }
    // The window's buttons sit at the right end of this row.
    const float end = width - 3 * kCaptionButtonWidth;
    view.iconButton(end - 40, 12, kRightPanel, Action::TogglePanel, model.panelOpen);
    view.iconButton(end - 74, 12, kGlobe, Action::ToggleBrowser, model.pane == Pane::Browser);
    view.iconButton(end - 108, 12, kDiff, Action::ToggleDiff, model.pane == Pane::Diff);
    view.iconButton(end - 142, 12, kTerminal, Action::ToggleTerminal, model.terminalOpen);
    const float extra = model.subagents.empty() ? 0.0f : 34.0f;
    if (extra) view.iconButton(end - 176, 12, kSliders, Action::ToggleAgents, model.pane == Pane::Agents);

    const int index = shownProject(model);
    if (index < 0) {
        text(canvas, "All projects", x, 31, font(14, true), colors().text);
        return;
    }
    const Project& project = model.projects[index];
    badge(canvas, project.name, x, 18);
    const std::string name = fit(project.name, font(14, true), 220);
    text(canvas, name, x + 26, 31, font(14, true), colors().muted);
    if (model.thread >= 0) view.iconButton(end - 176 - extra, 12, kArchive, Action::Archive);
    const float slash = x + 38 + textWidth(name, font(14, true));
    text(canvas, "/", slash, 31, font(14), colors().dim);
    const SkFont title = font(14, true);
    const std::string current = model.thread >= 0 ? model.threads[model.thread].title : "New thread";
    text(canvas, fit(current, title, end - slash - 212 - extra), slash + 18, 31, title, colors().text);
}

void panel(View& view, float x, float y) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const int index = shownProject(model);
    const bool git = !model.branch.empty();
    const float tall = git ? 192.0f : 112.0f;
    box(canvas, SkRect::MakeXYWH(x, y, kPanelWidth, tall), 16, colors().card, colors().border);
    if (!model.subagents.empty()) {  // A card of its own below: they are easy to miss in a long chat.
        int working = 0;
        for (const Subagent& s : model.subagents) working += s.running;
        const SkRect card = SkRect::MakeXYWH(x, y + tall + 10, kPanelWidth, 44);
        const bool hot = view.hit(card, Action::ToggleAgents);
        box(canvas, card, 14, hot ? colors().raisedHover : colors().card, colors().border);
        icon(canvas, kSliders, x + 19, card.top() + 14, 16, working ? colors().accent : colors().muted);
        text(canvas, "Subagents", x + 45, card.top() + 27, font(13, true), colors().text);
        const std::string count = working ? std::to_string(working) + " working"
                                          : std::to_string(model.subagents.size());
        textRight(canvas, count, x + kPanelWidth - 20, card.top() + 27, font(13),
                  working ? colors().accent : colors().muted);
    }

    float top = y + 8;
    const auto row = [&](Icon which, const std::string& label, Action action) {
        const SkRect r = SkRect::MakeXYWH(x + 8, top, kPanelWidth - 16, 32);
        if (action != Action::None && view.hit(r, action, index))
            round(canvas, r, 8, view.hover(colors().raisedHover));
        icon(canvas, which, x + 19, top + 8, 16, colors().muted);
        text(canvas, fit(label, font(13, true), kPanelWidth - 110), x + 45, top + 21,
             font(13, true), colors().text);
        top += 32;
    };
    row(kFolder, "Current checkout", Action::OpenFolder);
    row(kTerminal, "Open in terminal", Action::OpenTerminal);
    row(kCopy, "Copy path", Action::CopyPath);
    if (!git) return;
    line(canvas, x, top + 8.5f, x + kPanelWidth, top + 8.5f);
    top += 16;
    row(kBranch, model.branch, Action::None);
    const float changes = top;
    row(kDiff, "Changes", Action::None);
    if (model.added >= 0) {
        text(canvas, "Uncommitted", x + 51 + textWidth("Changes", font(13, true)), changes + 21,
             font(13), colors().muted);
        const SkFont mono = monoFont(12);
        const std::string minus = "-" + std::to_string(model.removed);
        textRight(canvas, minus, x + kPanelWidth - 20, changes + 21, mono, colors().error);
        textRight(canvas, "+" + std::to_string(model.added),
                  x + kPanelWidth - 30 - textWidth(minus, mono), changes + 21, mono,
                  colors().success);
    }
}

// T3's placeholder for a thread with nothing to show.
void emptyThread(View& view, float cx, float cy, const char* headline, const char* detail) {
    SkCanvas& canvas = view.canvas;
    for (const float tilt : {-12.0f, 12.0f}) {
        canvas.save();
        canvas.rotate(tilt, cx, cy - 34);
        box(canvas, SkRect::MakeXYWH(cx - 17 + tilt * 0.6f, cy - 50, 34, 34), 8,
            colors().background, colors().border);
        canvas.restore();
    }
    box(canvas, SkRect::MakeXYWH(cx - 18, cy - 53, 36, 36), 8, colors().card, colors().border);
    icon(canvas, kChat, cx - 9, cy - 44, 18, colors().text);
    centered(canvas, headline, cx, cy + 18, font(18, true), colors().text);
    centered(canvas, detail, cx, cy + 43, font(14), colors().muted);
}

void emptyState(View& view, float cx, float cy) {
    SkCanvas& canvas = view.canvas;
    centered(canvas, "No projects yet", cx, cy - 30, font(22, true), colors().text);
    centered(canvas, "Import them from your other tools, or add a folder.", cx, cy - 4, font(14),
             colors().muted);
    view.button(SkRect::MakeXYWH(cx - 156, cy + 20, 150, 38), "Import", Action::ImportAgain, 0,
                true);
    view.button(SkRect::MakeXYWH(cx + 6, cy + 20, 150, 38), "Add folder", Action::AddFolder);
}

std::string chosenLabel(const Model& model, Menu menu) {
    const MenuList list = menuList(model, menu);
    return list.current < static_cast<int>(list.labels.size()) ? list.labels[list.current]
                                                               : "Default";
}

float composerHeight(const Model& model) {
    return std::max(110.0f, 70 + std::clamp(model.draftLines, 1, 8) * 20.0f) +
           (model.attachments.empty() ? 0.0f : 68.0f);
}

// A borderless picker with an icon or a provider's logo. Returns its width.
float chipWidth(const std::string& label, const SkFont& f) { return textWidth(label, f) + 30; }

// T3's send button: a dark glow of the theme's color with a few stars.
void sendButton(View& view, float cx, float cy, bool stopping, bool enabled) {
    SkCanvas& canvas = view.canvas;
    const bool hot = view.hit(SkRect::MakeXYWH(cx - 16, cy - 16, 32, 32),
                              stopping ? (view.model.runningHere ? Action::Stop : Action::Interrupt) : Action::Send, 0, enabled);
    const SkColor accent = colors().accent;
    const auto shade = [accent](float amount) {
        return SkColorSetRGB(static_cast<U8CPU>(SkColorGetR(accent) * amount + 8),
                             static_cast<U8CPU>(SkColorGetG(accent) * amount + 8),
                             static_cast<U8CPU>(SkColorGetB(accent) * amount + 16));
    };
    const SkColor glow[] = {shade(hot ? 0.9f : 0.62f), shade(hot ? 0.45f : 0.22f), shade(0.14f)};
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setShader(SkGradientShader::MakeRadial({cx - 9, cy + 15}, 32, glow, nullptr, 3,
                                                 SkTileMode::kClamp));
    canvas.drawCircle(cx, cy, 16, paint);
    canvas.drawCircle(cx + 7, cy - 8, 0.8f, fill(0x90FFFFFF));
    canvas.drawCircle(cx - 9, cy - 4, 0.6f, fill(0x60FFFFFF));
    canvas.drawCircle(cx + 9, cy + 6, 0.6f, fill(0x60FFFFFF));
    icon(canvas, stopping ? kStop : kArrowUp, cx - 8, cy - 8, 16,
         faded(kWhite, enabled ? 1 : 0.6f));
}

// The messages waiting for this thread, stacked above the box. Returns the height used.
float queuedMessages(View& view, float x, float composerTop, float width) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    if (model.thread < 0 || model.newThread) return 0;
    const std::string key = model.threads[model.thread].source + model.threads[model.thread].id;
    std::vector<int> mine;
    for (size_t i = 0; i < model.queued.size() && mine.size() < 4; ++i)
        if (model.queued[i].key == key) mine.push_back(static_cast<int>(i));
    if (mine.empty()) return 0;
    const float height = mine.size() * 40.0f;
    float y = composerTop - height;
    const Live* session = liveShown(model);
    for (const int i : mine) {
        const Queued& queued = model.queued[i];
        const SkRect r = SkRect::MakeXYWH(x + 14, y, width - 28, 34);
        box(canvas, r, 10, colors().card, colors().border);
        const std::string state = queued.sending ? "Sending" : queued.paused ? "Paused" : "Queued";
        text(canvas, state, r.left() + 14, y + 22, font(12, true),
             queued.paused ? colors().warning : colors().muted);
        const float from = r.left() + 14 + textWidth("Sending", font(12, true)) + 14;
        std::string words = splitAttachments(queued.text).first;
        std::replace(words.begin(), words.end(), '\n', ' ');
        text(canvas, fit(words, font(13), r.right() - 78 - from), from, y + 22, font(13),
             colors().text);
        // Sending now works for a terminal session, and for a paused message once nothing runs.
        const auto button = [&](float left, Icon which, Action action) {
            const SkRect at = SkRect::MakeXYWH(left, y + 3, 28, 28);
            const bool hot = view.hit(at, action, queued.number);
            if (hot) round(canvas, at, 7, view.hover(colors().raisedHover));
            icon(canvas, which, left + 6, y + 9, 16, hot ? colors().text : colors().muted);
        };
        if (!queued.sending && ((session && session->canType) || (queued.paused && !model.runningHere)))
            button(r.right() - 64, kArrowUp, Action::QueueNow);
        if (!queued.sending) button(r.right() - 34, kCross, Action::QueueRemove);
        y += 40;
    }
    return height;
}

void composer(View& view, float x, float top, float width) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const SkRect r = SkRect::MakeXYWH(x, top, width, composerHeight(model));
    box(canvas, r, 18, colors().card, colors().border);
    if (colors().christmas) {  // Snow resting on the top edge.
        constexpr float kWide[] = {58, 31, 84, 22, 47, 69, 36};
        constexpr float kDeep[] = {7, 4, 9, 3, 6, 8, 4};
        SkPath snow;
        snow.moveTo(r.left() + 14, r.top() + 1);
        float at = r.left() + 14;
        for (int i = 0; at < r.right() - 14; ++i) {  // Uneven drifts, thinner between.
            const float next = std::min(at + kWide[i % 7], r.right() - 14);
            snow.cubicTo(at + (next - at) * 0.25f, r.top() - kDeep[i % 7],
                         at + (next - at) * 0.75f, r.top() - kDeep[(i + 3) % 7], next,
                         r.top() - 1.5f);
            at = next;
        }
        snow.lineTo(r.right() - 14, r.top() + 1.5f);
        snow.close();
        canvas.drawPath(snow, fill(colors().dark ? 0xFFE8F1FA : 0xFFC9DCEE));
    }

    // Attachments sit above the text, each with a button to take it off.
    float left = x + 14;
    for (size_t i = 0; i < model.attachments.size() && left + 60 < r.right(); ++i) {
        const std::string& path = model.attachments[i];
        const float w = isImage(path) ? 60.0f : 150.0f;
        attachment(canvas, path, SkRect::MakeXYWH(left, r.top() + 14, w, 60));
        const SkRect remove = SkRect::MakeXYWH(left + w - 12, r.top() + 8, 18, 18);
        view.hit(remove, Action::RemoveAttachment, static_cast<int>(i));
        canvas.drawCircle(remove.centerX(), remove.centerY(), 9, fill(colors().raisedHover));
        icon(canvas, kCross, remove.left() + 4, remove.top() + 4, 10, colors().text);
        left += w + 12;
    }
    const float below = model.attachments.empty() ? 0.0f : 68.0f;
    view.frame.editor =
        SkRect::MakeLTRB(x + 16, r.top() + 17 + below, r.right() - 16, r.bottom() - 46);
    if (!model.editorShown) {  // Stands in for the text box during transitions.
        if (model.draft.empty())
            text(canvas, kPlaceholder, x + 17, r.top() + 32 + below, font(14.5f), colors().dim);
        else
            text(canvas, fit(model.draft, font(14.5f), width - 36), x + 17, r.top() + 32 + below,
                 font(14.5f), colors().text);
    }

    const float middle = r.bottom() - 24;
    const int provider = composerProvider(model);

    // Left: attach. Right: model, microphone, send.
    const SkRect clip = SkRect::MakeXYWH(x + 9, middle - 14, 28, 28);
    if (view.hit(clip, Action::Attach)) round(canvas, clip, 8, view.hover(colors().raised));
    icon(canvas, kPaperclip, clip.left() + 6, clip.top() + 6, 16, colors().muted);

    const Live* session = liveShown(model);
    // With nothing typed, the button interrupts a working session.
    const bool interrupt = session && session->canType && session->status == "busy" &&
                           model.draft.empty() && model.attachments.empty();
    // With something typed it queues instead.
    const bool stopping =
        interrupt || (model.runningHere && model.draft.empty() && model.attachments.empty());
    sendButton(view, r.right() - 25, middle, stopping,
               stopping || ((!model.draft.empty() || !model.attachments.empty()) &&
                            (session || model.enabled[provider])));

    const SkRect mic = SkRect::MakeXYWH(r.right() - 79, middle - 14, 28, 28);
    const bool micHot = view.hit(mic, Action::Voice);
    if (model.voice == Voice::Off) {
        if (micHot) round(canvas, mic, 8, view.hover(colors().raised));
        icon(canvas, kMic, mic.left() + 6, mic.top() + 6, 16, colors().muted);
    } else {  // Red while the microphone is open; click again to stop.
        canvas.drawCircle(mic.centerX(), mic.centerY(), 14,
                          fill(faded(colors().error, model.voice == Voice::Listening ? 1 : 0.45f)));
        icon(canvas, kMic, mic.left() + 6, mic.top() + 6, 16, kWhite);
    }

    const SkFont bold = font(14, true);
    // A running session keeps its own model; the message goes to its terminal.
    const std::string name = session ? "Running session" : fit(chosenLabel(model, Menu::Model), bold, 170);
    const bool unavailable = !session && (model.accounts[provider].status == Status::SignedOut ||
                                          model.accounts[provider].status == Status::NotInstalled);
    const float badge = unavailable ? textWidth("Unavailable", font(11, true)) + 20 : 0;
    const float w = chipWidth(name, bold) + badge;
    const SkRect picker = SkRect::MakeXYWH(mic.left() - 12 - w, middle - 15, w, 30);
    const bool hot = view.hit(picker, Action::OpenMenu, static_cast<int>(Menu::Model), !session);
    const bool open = model.menu == Menu::Model || model.menu == Menu::Effort ||
                      model.menu == Menu::Access;
    if (hot || open) round(canvas, picker, 8, hot ? view.hover(colors().raised) : colors().raised);
    if (open) view.frame.anchor = picker;
    logo(canvas, static_cast<Provider>(provider), picker.left() + 6, middle - 7, 14,
         provider == kClaude ? kClaudeOrange : colors().muted);
    text(canvas, name, picker.left() + 26, middle + 5, bold, colors().muted);
    if (unavailable) {
        const SkRect tag = SkRect::MakeXYWH(picker.right() - badge, middle - 9, badge - 6, 18);
        box(canvas, tag, 5, colors().card, colors().raisedHover);
        centered(canvas, "Unavailable", tag.centerX(), tag.centerY() + 4, font(11, true),
                 colors().text);
    }

    const char* note = model.voice == Voice::Starting    ? "Opening Claude voice\xE2\x80\xA6"
                       : model.voice == Voice::Listening ? "Listening. Click the mic to stop"
                       : model.voice == Voice::Finishing ? "Transcribing\xE2\x80\xA6"
                       : !model.enabled[provider] ? "This provider is turned off in Settings"
                       : model.runningHere && !model.draft.empty() ? "Queues behind this reply"
                       : !model.newThread && !continuable(model) ? "Starts a new thread"
                                                                 : nullptr;
    if (note && picker.left() - clip.right() > textWidth(note, font(12)) + 16)
        text(canvas, note, clip.right() + 8, middle + 4, font(12), colors().muted);
}

// The line under a new thread's box: where it works, the branch and what it may do.
void composerFooter(View& view, float x, float top, float width) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const SkFont f = font(12.5f);
    const float middle = top + 14;
    const auto item = [&](float left, Icon mark, const std::string& label, Action action, int arg) {
        const SkRect r = SkRect::MakeXYWH(left, top, chipWidth(label, f), 28);
        if (action != Action::None && view.hit(r, action, arg))
            round(canvas, r, 7, view.hover(colors().raised));
        icon(canvas, mark, left + 7, middle - 7, 13, colors().muted);
        text(canvas, label, left + 24, middle + 4.5f, f, colors().muted);
        return r;
    };
    const SkRect folder =
        item(x + 9, kFolder, "Current checkout", Action::OpenFolder, shownProject(model));
    // A session in a terminal keeps its own mode.
    if (!liveShown(model))
        item(folder.right() + 6, model.plan ? kThreads : kBot, model.plan ? "Plan" : "Build",
             Action::TogglePlan, 0);

    constexpr const char* kAccess[] = {"Restricted", "Edit files", "Full access"};
    const std::string access = kAccess[model.access];
    float right = x + width - 9 - chipWidth(access, f);
    const SkRect r = item(right, kShield, access, Action::OpenMenu, static_cast<int>(Menu::Access));
    if (model.menu == Menu::Access) view.frame.anchor = r;
    if (!model.branch.empty()) {
        const std::string branch = fit(model.branch, f, 160);
        item(right - chipWidth(branch, f) - 6, kBranch, branch, Action::None, 0);
    }
}

}  // namespace

void drawMain(View& view, float width, float height) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const Motion& motion = model.motion;
    // The chat keeps room to be usable, however far the edge was dragged.
    sidebarWidth = std::clamp(static_cast<float>(model.sidebarWidth), 220.0f,
                              std::max(220.0f, std::min(480.0f, width - 560)));
    const float left = sidebarWidth * motion.sidebar;
    if (motion.sidebar > 0) {
        const float shift = left - sidebarWidth;
        const size_t first = view.frame.hits.size();
        canvas.save();
        canvas.translate(shift, 0);
        sidebar(view, height);
        canvas.restore();
        for (size_t i = first; i < view.frame.hits.size(); ++i)
            view.frame.hits[i].bounds.offset(shift, 0);
        view.frame.sidebar.offset(shift, 0);
        // Below the header, so the top row still moves the window.
        view.frame.sidebarEdge = SkRect::MakeLTRB(left - 4, kHeaderHeight, left + 4, height);
        if (model.resizing)
            canvas.drawRect(SkRect::MakeLTRB(left - 2, 0, left, height), fill(colors().accent));
    }
    // A pane beside the chat takes about half; in a narrow window it takes all of it.
    const bool paned = !model.pageShown() && model.pane != Pane::None &&
                       (model.pane != Pane::Diff || shownProject(model) >= 0);
    float paneWidth = paned ? std::clamp((width - left) * 0.48f, 380.0f, 780.0f) : 0;
    if (paned && width - left - paneWidth < 420) paneWidth = width - left;
    const bool covered = paned && paneWidth >= width - left;
    header(view, left, width);
    if (paned) {
        drawPane(view, SkRect::MakeLTRB(width - paneWidth, kHeaderHeight, width, height));
        if (covered) return;
        width -= paneWidth;
    }
    if (model.hub == Hub::Usage) {
        drawUsage(view, left, width, height);
        return;
    }
    if (model.hub != Hub::None) {
        drawHub(view, left, width, height);
        return;
    }
    if (model.connect) {
        drawConnect(view, left, width, height);
        return;
    }
    // The terminal takes the bottom of the chat's column.
    if (model.terminalOpen && shownProject(model) >= 0) {
        const float tall = std::clamp(static_cast<float>(model.terminalHeight), 120.0f,
                                      std::max(120.0f, height - 320));
        drawTerminal(view, SkRect::MakeLTRB(left, height - tall, width, height));
        height -= tall;
    }

    // The panel is shown only when the chat stays wide enough next to it.
    const bool hasProject = shownProject(model) >= 0;
    const float finalArea = width - (model.sidebarOpen ? sidebarWidth : 0);
    const bool fits = hasProject && !paned && finalArea >= 800;
    const bool showPanel = fits && motion.panel > 0;
    const float finalChatArea =
        model.panelOpen && fits ? finalArea - kPanelWidth - 24 : finalArea;
    const float column =
        std::min(model.wideChat ? kColumnWidth * 1.4f : kColumnWidth, finalChatArea - 96);
    const float chatArea = width - left - (showPanel ? (kPanelWidth + 24) * motion.panel : 0);
    const float x = left + (chatArea - column) / 2;
    view.frame.content = SkRect::MakeLTRB(left, kHeaderHeight, width, height);
    if (showPanel) panel(view, width - (kPanelWidth + 12) * motion.panel, kHeaderHeight + 12);
    const std::string& said = model.error.empty() ? model.notice : model.error;
    if (!said.empty())
        centered(canvas, said, left + chatArea / 2, kHeaderHeight + 4, font(13),
                 model.error.empty() ? colors().muted : colors().error);

    if (model.newThread && hasProject) {  // T3's "What should we build?" screen.
        const std::string& project = model.projects[shownProject(model)].name;
        const float cx = left + chatArea / 2;
        const float top = height * 0.44f;
        const std::string lead = "What should we build in ";
        const std::string name = fit(project, font(30, true), column - textWidth(lead, font(30)) - 20);
        const float wide = textWidth(lead, font(30)) + textWidth(name, font(30, true)) +
                           textWidth("?", font(30));
        float at = cx - wide / 2;
        const float baseline = top - 46;
        text(canvas, lead, at, baseline, font(30), colors().text);
        at += textWidth(lead, font(30));
        text(canvas, name, at, baseline, font(30, true), colors().text);
        text(canvas, "?", at + textWidth(name, font(30, true)), baseline, font(30), colors().text);
        composer(view, x, top, column);
        composerFooter(view, x, top + composerHeight(model) + 6, column);
        if (model.editorShown) suggestionMenu(view, x, top, column);
        return;
    }
    if (model.projects.empty()) {
        emptyState(view, left + chatArea / 2, height / 2);
        return;
    }
    const float composerTop = height - 21 - composerHeight(model);
    if (model.messages.empty() && !model.runningHere && !liveShown(model))
        emptyThread(view, x + column / 2, height / 2,
                    model.messagesLoading ? "Loading\xE2\x80\xA6" : "No messages yet",
                    model.messagesLoading ? "Reading the conversation."
                                          : "Send a message to start the conversation.");
    else {
        const float shown = easeOut(motion.chat);
        const float queue = queuedMessages(view, x, composerTop, column);
        const float ask = askCard(view, x, composerTop - queue, column);
        const float bottom = composerTop - 10 - queue - ask;
        view.frame.contentMax = drawChat(view, x, kHeaderHeight + 12 + (1 - shown) * 10,
                                         bottom, column, left + chatArea + (showPanel ? (kPanelWidth + 24) * motion.panel : 0));
        if (shown < 1)  // Fade in from the background.
            canvas.drawRect(SkRect::MakeLTRB(x - 10, kHeaderHeight, x + column + 10, composerTop - 10),
                            fill(faded(colors().background, 1 - shown)));
    }
    composer(view, x, composerTop, column);
    if (model.editorShown) suggestionMenu(view, x, composerTop, column);
}

}  // namespace ui
