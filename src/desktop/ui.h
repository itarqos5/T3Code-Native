#pragma once

#include <set>
#include <string>
#include <utility>
#include <vector>

#include "include/core/SkCanvas.h"
#include "include/core/SkRect.h"

namespace term {
class Screen;
}

namespace ui {

enum Provider { kClaude, kCodex, kOpenCode, kAntigravity, kProviderCount };
inline constexpr const char* kProviderIds[] = {"claude", "codex", "opencode", "antigravity"};
inline constexpr const char* kProviderNames[] = {"Claude", "Codex", "OpenCode", "Antigravity"};

// The provider a thread's source names, or -1 for a tool this app can't run.
inline int providerOf(const std::string& source) {
    if (source == "claude-app") return kClaude;
    for (int i = 0; i < kProviderCount; ++i)
        if (source == kProviderIds[i]) return i;
    return -1;
}

enum class Status { Unknown, Checking, NotInstalled, SignedOut, SigningIn, Connected };

struct Account {
    Status status = Status::Unknown;
    std::string detail;
};

struct Source {
    std::string id, name;
    int projects = 0;
    int threads = 0;
    bool selected = false;
};

struct Project {
    std::string path, name;
};

struct Thread {
    std::string source, id, title, project, branch;
    long long updated = 0;  // Unix milliseconds.
};

enum class Role { User, Assistant, Tool, Error, Agent };

// Dictation: opening the microphone, recording, then waiting for the last words.
enum class Voice { Off, Starting, Listening, Finishing };

// A command or helper that hasn't finished.
struct Pending {
    std::string what;
    long long since = 0;  // Milliseconds since 1970.
    bool background = false;
    std::string id;  // Of the step that started it, for replies run by this app.
};

// A Claude Code session running on this PC right now.
struct Live {
    std::string id, name, cwd, status, waitingFor;  // status: busy, idle or waiting.
    bool canType = false;                           // It runs in a terminal.
    long long written = 0;                          // Grows as the conversation does.
    std::vector<Pending> pending;
};

// A place in the conversation's text.
struct Caret {
    int message = -1, word = 0, offset = 0;
};

struct Message {
    Role role = Role::Assistant;
    std::string text;
    long long at = 0;  // Milliseconds since 1970, 0 when unknown.
    std::string call;  // For a subagent, the id of the step that started it.
};

// What one of the open conversation's subagents is doing, or did.
struct Subagent {
    std::string call, type, about, report;
    bool running = false, done = false;
    long long since = 0, until = 0;
    int steps = 0;
    std::vector<std::string> recent;  // Its latest steps.
};

// The snapshot taken around one reply of the open thread.
struct Checkpoint {
    long long at = 0;  // When the reply started.
    int files = 0, added = 0, removed = 0;
    bool cut = false;  // Rewinding takes the conversation back too.
};

// A tool Claude waits to be allowed to use.
struct Ask {
    std::string id, tool, detail;
};

// A skill or command of an agent.
struct Command {
    std::string name, about;
    bool skill = false;
};

// A row of the @, $ or / menu.
struct Suggestion {
    std::string label, about, insert;
    int app = -1;  // One of the app's own commands.
};

// A message waiting for the agent to finish.
struct Queued {
    int number = 0;
    std::string key;  // source + id of its thread.
    std::string text;
    std::vector<std::string> files;
    bool paused = false;   // Waits to be sent by hand.
    bool sending = false;  // On its way to a terminal.
    std::vector<Message> before;  // The conversation it follows.
};


struct ModelChoice {
    std::string id, name;  // An empty id is the tool's own default.
};

// The dropdown lists.
enum class Menu {
    None = -1,
    Provider, Model, Effort, Access,  // Also used by Settings for new threads.
    SendKey, UiScale, TextSize, ClaudeModel, ClaudeEffort, CodexModel, CodexEffort, Branch,
    OpenCodeModel, AntigravityModel, UsageProvider,
};

// The text boxes drawn by the app itself. The message box is a real Windows one instead.
enum class Field { None = -1, Commit, Branch, HubSearch, Terminal, Address, kCount };

struct TextBox {
    std::string text;
    bool all = false;  // Ctrl+A: typing replaces.
};

// What is open beside the chat.
enum class Pane { None, Diff, Browser, Agents };

struct BrowserState {
    std::string address, title, error;
    bool back = false, forward = false, loading = false;
};

struct GitFile {
    std::string path, code;  // M, A, D ...
    bool staged = false, unstaged = false, open = false;
    int added = 0, removed = 0;
    std::vector<std::string> diff;  // Lines, starting with +, -, space or @@.
};

struct Git {
    std::string folder;  // Whose status this is.
    bool loaded = false, repo = false, truncated = false;
    std::string branch, upstream;
    int ahead = 0, behind = 0;
    std::vector<std::string> branches;
    std::vector<GitFile> files;
    std::string busy;     // What is being done, while it is.
    std::string message;  // What git said last.
    bool failed = false;
    int version = 0;  // Bumped when the files change.
};

// A place in the terminal: a line, counted from the oldest kept, and a column.
struct TermPoint {
    int line = 0, column = 0;
};

// The pull request and issue pages, shown in place of the chat.
enum class Hub { None, Pulls, Issues, Usage };

struct HubItem {
    std::string repo, path, title, author, updated, url, state, branch;
    int number = 0;
    bool draft = false;
};

struct HubData {
    std::vector<HubItem> items;
    int state = 0;  // Open, closed, all.
    bool loading = false, loaded = false;
    int repos = 0;
    std::string error, message;
};

// The usage page. A day is written 20261231.
struct UsageRow {
    int day = 0, provider = 0;
    std::string model;
    long long requests = 0, input = 0, cacheRead = 0, cacheWrite = 0, output = 0;
    double cost = 0;  // In dollars, at API list prices.
    bool priced = true;
};
struct UsageWindow {
    std::string name;
    double used = 0;  // Out of 100.
    std::string resets;  // As the tool words it, or empty when resetsAt is known.
    long long resetsAt = 0;  // Milliseconds since 1970.
};
struct UsageLimit {
    int provider = 0;
    std::string note;
    std::vector<UsageWindow> windows;
};
struct UsageData {
    std::vector<UsageRow> rows;
    std::vector<UsageLimit> limits;
    int tab = 0;     // Cost, tokens, limits.
    int range = 2;   // Today, 7 days, 30 days, all time.
    int filter = 0;  // 0 for every provider, else the provider plus one.
    bool loading = false, loaded = false, limitsLoading = false, limitsLoaded = false;
    std::string error, asOf;
    int today = 0;
    int choosing = 15;  // The switches on the question, before it is answered.
};

enum class Screen { Accounts, Import, Main, Settings };
enum class Theme { System, Dark, Light };

enum class Setting {
    AllProjects, Panel, WideChat, ConfirmRemove, Animations, Snow, AgentBrowser, ShowTools, Flash, Sound, Notify, Tray, CheckUpdates,
    ClaudeEnabled, CodexEnabled, OpenCodeEnabled, AntigravityEnabled,
};
constexpr int kToggles = 17;

// Where things are on screen right now, on the way to where the model says they belong.
// Progress values run from 0 to 1.
struct Motion {
    float sidebar = 1, panel = 1;  // How far each has slid in.
    float sidebarScroll = 0, chatScroll = 0, pageScroll = 0;
    float nav = 0;  // Highlighted settings page, between two while it glides.
    float toggles[kToggles] = {};
    float enter = 1;   // A new screen rising into place.
    float dialog = 1;  // Settings opening.
    float page = 1;    // A settings page appearing.
    float chat = 1;    // A thread's messages appearing.
    float hover = 1;   // Highlight under the mouse.
};

constexpr int kSettingsPages = 11;

constexpr int kThemes = 7;
constexpr int kChristmas = 6;
const char* themeName(int theme);
// The circle shown for a theme: a base color with one glow top right and one bottom left.
void themeSwatch(int theme, bool dark, SkColor& base, SkColor& above, SkColor& below);

// The T3 Connect page: this PC on the Tailscale network, and the PCs it knows there.
struct Device {
    std::string name, address, owner;
    bool online = false;
    std::string answer;  // To our asking: "", "asking", "pending", "allowed", "denied" or "unreachable".
};
struct Person {
    std::string address, computer, login;
};
struct Link {
    std::string state = "off";  // Or starting, needs-login, running, error.
    std::string signInUrl, user, computer, error;
    std::vector<Device> devices;
    std::vector<Person> requests, allowed;
};

struct Model {
    Screen screen = Screen::Accounts;
    Hub hub = Hub::None;
    HubData hubData;
    UsageData usage;
    int usageAllowed = -1;  // Which agents the usage page may read, a bit each; -1 until asked.
    bool pageShown() const { return connect || hub != Hub::None; }  // In place of the chat.
    Pane pane = Pane::None;
    BrowserState browser;
    Git git;
    float paneScroll = 0;  // From the top.
    Field field = Field::None;  // The drawn text box that has the keyboard.
    bool terminalOpen = false;
    const term::Screen* terminal = nullptr;  // The shown project's, while the drawer is open.
    bool terminalEnded = false;
    int terminalHeight = 280;
    int terminalScroll = 0;  // Lines up from the newest.
    bool resizingTerminal = false;
    TermPoint terminalFrom, terminalTo;  // Selected text.
    TextBox boxes[static_cast<int>(Field::kCount)];
    bool connect = false;  // The T3 Connect page is shown in place of the chat.
    Link link;
    bool confirmSignOut = false;  // "Sign out" was pressed once.
    bool linkCopied = false;      // The sign-in link is on the clipboard.
    Account accounts[kProviderCount];
    std::string error;  // Shown where the failed action was.

    // Import
    std::vector<Source> sources;
    bool sourcesLoading = false;
    bool importing = false;
    bool importFromSettings = false;

    // Library
    std::vector<Project> projects;
    std::vector<Thread> threads;
    int project = -1;  // Sidebar filter, or -1 for all projects.
    int thread = -1;   // Open thread, or -1.
    std::vector<Message> messages;
    bool messagesLoading = false;
    int messagesVersion = 0;  // Bumped when messages change, to redo the layout.
    std::vector<int> openWork;  // Turns whose steps are unfolded, by first message.
    bool dragging = false;      // The chat's scroll bar is held.
    bool resizing = false;      // The sidebar's edge is held.
    std::vector<Live> live;
    std::vector<Checkpoint> turns;
    long long confirmRewind = 0;  // "Rewind" was pressed once on this reply.
    long long turnAt = 0;         // The Diff pane shows only this reply's changes.
    std::vector<GitFile> turnFiles;
    bool turnLoading = false;
    std::vector<Ask> asks;
    std::vector<std::string> working, asking;  // Threads with a reply here, and those waiting on you.
    std::set<std::string> planReady;  // Threads with a plan to build, for agents that can't ask for a yes.
    std::vector<Suggestion> suggestions;
    int suggestion = 0;
    char suggesting = 0;  // '@', '$' or '/' while that menu is open.
    bool suggestionsLoading = false;
    std::string notice;  // Said where errors are, without the alarm.
    std::vector<Subagent> subagents;
    std::string openAgent;  // The one opened in the Agents pane, by its call.
    Caret selectFrom, selectTo;  // Text selected in the chat.
    // What the viewed session is doing, read from it: its status line, and any question it asks.
    std::string activityOf, activity;
    std::vector<std::string> question;
    std::vector<std::pair<std::string, std::string>> answers;  // Number and text.
    bool searchAll = false;  // Ctrl+A in the palette: typing replaces.
    std::string branch;       // Git branch of the project in the panel.
    std::string search;
    bool searching = false;    // The command palette is open and has the keyboard.
    bool pickingProject = false;  // ... listing only projects.
    bool addingFolder = false;    // ... browsing for a folder; search holds the path typed.
    std::string browsing;         // The folder whose subfolders are listed.
    std::vector<std::string> folders;
    std::vector<Queued> queued;
    int paletteIndex = 0;
    int added = -1, removed = -1;  // Uncommitted lines in the shown project; -1 when unknown.

    // View
    Theme theme = Theme::System;
    bool sidebarOpen = true;
    bool panelOpen = true;
    bool allProjects = false;  // Sidebar lists every project.
    float sidebarScroll = 0;   // From the top.
    float chatScroll = 0;      // From the bottom.
    float pageScroll = 0;      // Settings and import, from the top.
    int accent = 0;  // Which theme.
    bool wideChat = false;
    int sidebarWidth = 256;  // As dragged; drawn narrower when the window is small.
    int sidebarProvider = 0;  // Whose chats the sidebar lists: 0 for all, else the provider plus one.
    bool confirmRemove = true;
    int pendingRemove = -1;  // Project waiting for "Confirm".
    int settingsPage = 0;
    int providerTab = 0;
    bool animations = true;
    Motion motion;

    // Preferences
    bool snow = false;
    bool agentBrowser = true;  // Agents may use the built-in browser.
    bool plan = false;         // The agent proposes before it changes anything.
    bool showTools = true;
    bool flash = true;   // Flash the taskbar when a reply finishes elsewhere.
    bool sound = false;
    bool notify = true;  // Windows notifications while the window is elsewhere.
    bool tray = true;    // Closing the window leaves the app in the tray.
    bool checkUpdates = true;
    std::string version;        // This build's.
    std::string updateVersion;  // A newer release, once one is found.
    std::string updateNote;     // How the last check or download went.
    bool updating = false;      // Checking or downloading.
    bool enabled[kProviderCount] = {true, true, true, true};
    int uiScale = 1;     // Index into the interface sizes.
    int textSize = 1;    // Index into the chat text sizes.
    int sendKey = 0;     // 0: Enter, 1: Ctrl+Enter.
    int provider = 0;    // For new threads.
    std::string chosenModel[kProviderCount];
    std::string effort[kProviderCount];
    int access = 1;      // 0 restricted, 1 edit files, 2 full.
    std::string command[kProviderCount];  // A program picked by the user.
    std::vector<ModelChoice> models[kProviderCount];
    std::vector<std::string> archived;  // source + id of archived threads.

    // Composer and replies
    Menu menu = Menu::None;
    bool newThread = false;   // Writing the first message of a thread.
    bool editorShown = false;  // The native text box is on screen; otherwise the draft is drawn.
    std::string draft;
    std::vector<std::string> attachments;  // Files to go with the draft.
    int draftLines = 1;
    bool runningHere = false;  // ... in the thread on screen.
    Voice voice = Voice::Off;
    int runSeconds = 0;
    std::vector<Pending> commands;  // Still running in the reply this app is running, when on screen.

    // Diagnostics
    std::vector<std::pair<std::string, std::string>> diagnostics;
};

enum class Action {
    None, SignIn, Detect, Continue,
    ToggleSource, Import, SkipImport, ImportBack,
    FilterProvider, SelectProject, AllProjects, ShowProjects, SelectThread, Search, ClearSearch, AddFolder,
    ToggleSidebar, TogglePanel, ToggleTheme, OpenSettings, CloseSettings, SetTheme,
    SetAccent, SettingsPage, ProviderTab, ToggleSetting, ResetDefaults,
    OpenMenu, PickMenu, CloseMenu, Palette, PaletteProjects, ClosePalette, ShowArchived, Send, Stop, NewThread, Archive, Restore,
    ChooseCommand, ResetCommand, Refresh, Attach, Voice,
    ImportAgain, RemoveProject, RunSetup, OpenFolder, OpenTerminal, CopyPath, OpenDataFolder,
    OpenConnect, ConnectSwitch, ConnectSignIn, ConnectAsk, ConnectAllow, ConnectDeny, ConnectRemove, ConnectShare,
    ConnectSignOut, ConnectCopy, OpenLink,
    ToggleWork, CopyMessage, CopyCode, ChatBottom, RemoveAttachment, OpenImage, Answer, Interrupt, QueueNow, QueueRemove,
    AddHere, BrowseInto, BrowseUp, PickFolder,
    ToggleBrowser, WebBack, WebForward, WebReload, WebExternal,
    ToggleTerminal, TerminalRestart, TerminalClose,
    OpenPulls, OpenIssues, HubState, HubRefresh, HubOpen, HubCheckout,
    OpenUsage, UsageTab, UsageRange, UsageRefresh, UsageClose, UsageSwitch, UsageAllow,
    ViewTurn, Rewind, AllChanges, AskAllow, AskAlways, AskDeny, PickSuggestion, TogglePlan, PlanBuild, PlanKeep, UpdateCheck, UpdateInstall,
    ToggleAgents, PickAgent, FocusField, ToggleDiff, ClosePane, GitRefresh, GitOpenFile, GitStage, GitCommit, GitPull, GitPush,
};

struct Hit {
    SkRect bounds;
    Action action;
    int arg;
    bool enabled;
};

// What the last draw left for input handling. Later hits lie on top of earlier ones.
struct Frame {
    std::vector<Hit> hits;
    SkRect sidebar = SkRect::MakeEmpty();
    SkRect sidebarEdge = SkRect::MakeEmpty();  // Drag it to resize the sidebar.
    SkRect content = SkRect::MakeEmpty();  // The part the wheel scrolls otherwise.
    SkRect pane = SkRect::MakeEmpty();     // ... and the pane beside it.
    float paneMax = 0;
    SkRect web = SkRect::MakeEmpty();      // Where the browser's page goes.
    SkRect terminal = SkRect::MakeEmpty();  // Its grid of characters.
    SkRect terminalEdge = SkRect::MakeEmpty();
    int terminalCols = 0, terminalRows = 0, terminalFirstLine = 0, terminalScrollMax = 0;
    float terminalCellWidth = 7, terminalRowHeight = 17;
    SkRect editor = SkRect::MakeEmpty();   // Where the message is typed.
    SkRect anchor = SkRect::MakeEmpty();   // The dropdown the open menu belongs to.
    float sidebarMax = 0;
    float contentMax = 0;
    float chatHeight = 0;
    SkRect chat = SkRect::MakeEmpty();
    std::vector<std::string> files;  // Pictures that can be clicked open.
    std::vector<std::string> links;  // Web addresses that can be.
    struct Word {
        SkRect bounds;
        int message, word;
    };
    std::vector<Word> words;  // The chat's words on screen, for selecting them.
    SkRect track = SkRect::MakeEmpty();  // The chat's scroll bar, and its handle.
    SkRect thumb = SkRect::MakeEmpty();
};

// ---- Window buttons ----

constexpr float kCaptionHeight = 52;  // The headers' height; there is no separate title bar.
constexpr float kCaptionButtonWidth = 46;

enum Caption { kNoCaption = -1, kMinimize, kMaximize, kClose };

struct TitleBar {
    bool maximized = false;
    bool active = true;
    int hovered = kNoCaption;
    int pressed = kNoCaption;
};

void drawTitleBar(SkCanvas& canvas, float width, const TitleBar& bar);

void setLook(bool dark, int theme);

// The running session behind a thread, or null.
const Live* liveOf(const Model& model, const Thread& thread);
// The one behind the thread on screen.
const Live* liveShown(const Model& model);

// Which project the panel and header are about, or -1.
int shownProject(const Model& model);

// Draws the whole window except its buttons, in logical (96 DPI) units.
// hovered and focused are indexes into the frame's hits, or -1.
Frame draw(SkCanvas& canvas, float width, float height, const Model& model, int hovered,
           int focused);

}  // namespace ui
