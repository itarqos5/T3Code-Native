#pragma once

// State shared by the window (main.cpp) and the app's behaviour (app.cpp).

#include <windows.h>
#include <shellapi.h>

#include <memory>
#include <set>
#include <map>
#include <string>
#include <vector>

#include "json.h"
#include "ui.h"

namespace app {

// Posted by worker threads. lparam owns a Reply.
constexpr UINT kReplyMessage = WM_APP + 1;
constexpr UINT kTerminalMessage = WM_APP + 2;  // A shell wrote something.
constexpr UINT_PTR kLoginTimer = 1;
constexpr UINT_PTR kRunTimer = 2;
constexpr UINT_PTR kSnowTimer = 3;
constexpr UINT_PTR kScrollTimer = 4;  // Middle-click scrolling.
constexpr UINT_PTR kLiveTimer = 5;    // Looks for running Claude Code sessions.
constexpr UINT_PTR kScreenTimer = 6;  // Mirrors the viewed session's terminal.
constexpr UINT_PTR kTerminalTimer = 8;
constexpr UINT_PTR kUpdateTimer = 9;
constexpr UINT_PTR kConnectTimer = 7;  // Watches T3 Connect while it is on.
constexpr UINT_PTR kNoticeTimer = 10;  // Looks for what finished outside this window.

enum class Kind { Accounts, Sources, Library, Imported, Messages, Models, Diagnostics, Event, Ended,
                  Heard, Silent, Changes, Git, GitDone, Hub, HubDone, Usage, UsageLimits, Live, LiveMessages, Typed, Terminal, Earlier, Connect, Asked, Subagents,
                  Turns, TurnDiff, Rewound, Complete, Update, Notices, Ignore };

struct Reply {
    Kind kind;
    std::string tag;  // Which thread or run it belongs to.
    int status;
    std::string body;
};

// A reply being streamed. Each chat can have one, and they run side by side.
struct Run {
    bool breakNext = false;
    bool kept = false;  // Continues an existing thread, which keeps its id.
    bool stopped = false;
    bool plan = false;  // Asked to plan only.
    std::string id;
    std::string key;  // source + id of its thread.
    int provider = 0;
    std::vector<ui::Message> conversation;
    std::vector<ui::Pending> pending;
    std::vector<ui::Ask> asks;  // Tools it is waiting to be allowed.
    std::string project;        // The folder it works in.
    ui::Thread standIn;         // Its row in the list until the agent gives it a real id.
    ULONGLONG started = 0;
};

// Dictation into the message box.
struct Dictation {
    std::string id;      // Empty when off.
    std::string before;  // What was already typed.
    bool askedTrust = false;  // The next click answers Claude's trust question with yes.
};

struct State {
    bool askingLive = false;
    bool askingAgents = false;
    bool agentBrowsing = false;  // An agent has used the browser since it was opened.
    std::string rewinding;  // The message of the reply being taken back.
    bool agentsStale = false;  // Ask again now: the chat was just opened.
    bool askingConnect = false;
    bool sawConnect = false;    // Asked at least once, to learn whether it is on.
    std::string connectReply;   // The last answer, to redraw only on news.
    bool readingLive = false;
    bool readingScreen = false;
    std::map<std::string, ULONGLONG> typedAt;  // When a queued message last went to a session.
    long long liveRead = -1;  // How long the open session's conversation was when last read.
    std::string liveOpen;     // Which one that was.
    bool keepPlace = false;  // Don't let the chat jump when it grows above the end.
    ui::Model model;
    ui::Frame frame;
    std::vector<std::unique_ptr<Run>> runs;
    std::vector<std::unique_ptr<Run>> unstarted;  // Ended before the agent had a chat for them.
    Dictation dictation;
    bool onboarded = false;
    bool trayTold = false;  // It has been said once that closing leaves the app running.
    bool fetching = false;
    bool expired[ui::kProviderCount] = {};  // A reply failed because the login no longer works.
    ULONGLONG loginDeadline[ui::kProviderCount] = {};
    int hovered = -1;
    int focused = -1;
};

extern State state;

// The reply streaming in this thread, or null.
Run* runFor(const std::string& key);
Run* shownRun();  // ... in the thread on screen.

// main.cpp
void redraw(HWND window);
void applyTheme(HWND window);
void keepGhost();  // Before changing screens, so the old one can fade out.
void startTransition(ui::Screen before, bool darkBefore, SkColor accentBefore);
void updateSnow(HWND window);

std::wstring widen(const std::string& s);
std::string narrow(const wchar_t* s);
// Calls the backend off the UI thread; the answer comes back as a Reply.
void fetch(HWND window, Kind kind, const wchar_t* method, const wchar_t* path,
           std::string body = {}, std::string tag = {});

// git.cpp
void toggleDiff(HWND window);
void refreshGit(HWND window);  // Reads the shown project's status again.
bool gitAction(HWND window, ui::Action action, int arg);
void pickBranch(HWND window, int index);
void onGitReply(const Reply& reply);
void submitBranch(HWND window);

// browser_panel.cpp
void openInBrowser(HWND window, const std::string& address);
void browserAction(HWND window, ui::Action action);
void focusAddress();                    // The address bar was clicked.
void submitAddress(HWND window);        // ... or Enter pressed in it.
// For an agent's tool call: opens the pane. Says why not, or nothing.
std::string agentShowsBrowser(HWND window);
void showBrowser(HWND window, float scale, bool still);  // After drawing: places the page.
void browserMoved();

// term_panel.cpp
void toggleTerminal(HWND window);
void endTerminal();             // Ends the shown project's shell.
void showTerminal(HWND window);  // Before drawing: points the model at the shown project's.
bool fitTerminal();              // After drawing: matches the shell to the drawer. True if it changed.
void onTerminalTimer(HWND window);
void terminalChar(HWND window, wchar_t c);
void terminalKey(HWND window, WPARAM key);
void terminalWheel(int lines);  // Positive is up.
void terminalDrag(HWND window, float x, float y, bool start);
void terminalRightClick(HWND window);

// hub.cpp
// usage_panel.cpp
void usageAction(HWND window, ui::Action action, int arg);
void onUsageReply(HWND window, const Reply& reply);
void hubAction(HWND window, ui::Action action, int arg);
void onHubReply(HWND window, const Reply& reply);

// fields.cpp
void onFieldChar(HWND window, wchar_t c);
bool onFieldKey(HWND window, WPARAM key);  // Enter and Esc.
// Applies one typed character, including Ctrl+A, Ctrl+V and Ctrl+Backspace.
void typeInto(HWND window, std::string& text, bool& all, wchar_t c, size_t limit);

// app.cpp
void loadSettings();
void start(HWND window);
void run(HWND window, ui::Action action, int arg);
void onReply(HWND window, const Reply& reply);
void onLoginTimer(HWND window);
void onUpdateTimer(HWND window);
void checkForUpdate(HWND window);
void installUpdate(HWND window);
void onRunTimer(HWND window);
void keepSettings();  // Writes settings.json.
void warmVoice();

// turns_panel.cpp
void reopenThread(HWND window);  // Reads the open conversation again.
void onAsk(HWND window, Run& run, const json::Value& event);
void fetchTurns(HWND window);
void onTurns(const Reply& reply);
void onTurnDiff(const Reply& reply);
void onRewound(HWND window, const Reply& reply);
void onComplete(HWND window, const Reply& reply);
void updateSuggestions(HWND window);
bool suggestionKey(HWND window, WPARAM key);  // True when the menu took it.
std::string asSent(const std::string& prompt);
bool turnAction(HWND window, ui::Action action, int arg);  // Gets dictation ready before the mic is clicked.
void onLiveTimer(HWND window);
void onScreenTimer(HWND window);
void onConnectTimer(HWND window);
void onNoticeTimer(HWND window);
void selectAllChat(HWND window);
bool copySelection(HWND window);  // False when nothing is selected in the chat.
bool pasteFiles(HWND window);     // False when the clipboard holds no files or picture.
void dropFiles(HWND window, HDROP drop);
void onDraftChanged(HWND window);
void sendMessage(HWND window);
void openLink(HWND window, const std::string& address);  // In the user's own browser.
void copyText(HWND window, const std::string& text);
void flushQueue(HWND window);  // Sends waiting messages that can go now.
void typeToSession(HWND window, const std::string& session, const std::string& prompt,
                   const std::string& tag);
void onEscape(HWND window);
void openNotice(HWND window, const std::string& tag);  // A notification was clicked.
bool onShortcut(HWND window, WPARAM key);
void onSearchKey(HWND window, wchar_t c);
bool onPaletteKey(HWND window, WPARAM key);  // Arrows, Enter and Esc while it is open.

}  // namespace app
