// What the app does: settings, talking to the backend, and every button.

#include "agent_browser.h"
#include "app.h"

#include "claude_models.h"
#include "attach.h"

#include <map>

#include <chrono>

#include "chat.h"

#include <objbase.h>
#include <psapi.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

#include "client.h"
#include "draw.h"
#include "editor.h"
#include "notify.h"
#include "update.h"

namespace app {

std::wstring widen(const std::string& s) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(length, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), length);
    return out;
}

std::string narrow(const wchar_t* s) {
    const int length = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    std::string out(length > 0 ? length - 1 : 0, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), length, nullptr, nullptr);
    return out;
}

void copyText(HWND window, const std::string& s) {
    const std::wstring wide = widen(s);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (wide.size() + 1) * sizeof(wchar_t));
    if (!memory) return;
    void* target = GlobalLock(memory);
    memcpy(target, wide.c_str(), (wide.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(memory);
    if (OpenClipboard(window)) {
        EmptyClipboard();
        if (SetClipboardData(CF_UNICODETEXT, memory)) memory = nullptr;
        CloseClipboard();
    }
    if (memory) GlobalFree(memory);
}

void openLink(HWND window, const std::string& address) {
    if (address.starts_with("https://") || address.starts_with("http://"))
        ShellExecuteW(window, L"open", widen(address).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void fetch(HWND window, Kind kind, const wchar_t* method, const wchar_t* path,
           std::string body, std::string tag) {
    std::thread([=] {
        client::ensureBackend();
        auto reply = std::make_unique<Reply>(Reply{kind, tag, 0, {}});
        for (int attempt = 0; attempt < 20; ++attempt) {
            reply->status = client::request(method, path, &reply->body, body);
            if (reply->status != 0) break;
            Sleep(50);  // The backend is still starting.
        }
        if (PostMessageW(window, kReplyMessage, 0, reinterpret_cast<LPARAM>(reply.get())))
            reply.release();
    }).detach();
}


State state;

namespace {

namespace fs = std::filesystem;
using ui::Action;
using ui::Screen;

constexpr UINT kPollMs = 2000;
constexpr ULONGLONG kLoginTimeoutMs = 5 * 60 * 1000;
using ui::kProviderIds;

// ---- Text ----

// ---- Settings on disk ----

fs::path dataFolder() {
    wchar_t buffer[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"T3N_DATA_DIR", buffer, MAX_PATH);
    if (length && length < MAX_PATH) return buffer;
    length = GetEnvironmentVariableW(L"APPDATA", buffer, MAX_PATH);
    return fs::path(buffer, buffer + (length < MAX_PATH ? length : 0)) / "T3Native";
}

// Every saved on/off and number preference, listed once for loading and saving.
struct Flag {
    const char* key;
    bool* value;
};
struct Number {
    const char* key;
    int* value;
    int most;
};

std::vector<Flag> flags() {
    ui::Model& m = state.model;
    return {{"sidebar", &m.sidebarOpen}, {"panel", &m.panelOpen}, {"confirmRemove", &m.confirmRemove},
            {"wideChat", &m.wideChat}, {"allProjects", &m.allProjects}, {"animations", &m.animations},
            {"snow", &m.snow}, {"plan", &m.plan}, {"agentBrowser", &m.agentBrowser}, {"showTools", &m.showTools}, {"flash", &m.flash}, {"sound", &m.sound},
            {"notify", &m.notify}, {"checkUpdates", &m.checkUpdates}, {"tray", &m.tray}, {"trayTold", &state.trayTold},
            {"claudeEnabled", &m.enabled[0]}, {"codexEnabled", &m.enabled[1]},
            {"opencodeEnabled", &m.enabled[2]}, {"antigravityEnabled", &m.enabled[3]}};
}

std::vector<Number> numbers() {
    ui::Model& m = state.model;
    return {{"accent", &m.accent, ui::kThemes - 1}, {"uiScale", &m.uiScale, 3},
            {"textSize", &m.textSize, 3}, {"sendKey", &m.sendKey, 1},
            {"provider", &m.provider, ui::kProviderCount - 1}, {"access", &m.access, 2},
            {"sidebarWidth", &m.sidebarWidth, 480}, {"usageAllowed", &m.usageAllowed, 15},
            {"sidebarProvider", &m.sidebarProvider, ui::kProviderCount}};
}

void saveSettings() {
    std::error_code error;
    fs::create_directories(dataFolder(), error);
    ui::Model& m = state.model;
    const char* themes[] = {"system", "dark", "light"};
    json::Value value = json::Value::object();
    value.set("onboarded", state.onboarded).set("theme", themes[static_cast<int>(m.theme)]);
    for (const Flag& flag : flags()) value.set(flag.key, *flag.value);
    for (const Number& number : numbers()) value.set(number.key, *number.value);
    for (int i = 0; i < ui::kProviderCount; ++i) {
        const std::string id = kProviderIds[i];
        value.set(id + "Model", m.chosenModel[i]).set(id + "Effort", m.effort[i]);
        value.set(id + "Command", m.command[i]);  // The backend reads this one.
    }
    json::Value archived = json::Value::array();
    for (const std::string& key : m.archived) archived.add(key);
    value.set("archived", std::move(archived));
    std::ofstream(dataFolder() / "settings.json", std::ios::binary | std::ios::trunc)
        << json::dump(value);
}

// ---- Backend ----

// Asks on a worker thread, so the window never freezes.
void post(const wchar_t* path, std::string body = {}) {
    std::thread([path = std::wstring(path), body] {
        client::ensureBackend();
        client::request(L"POST", path.c_str(), nullptr, body);
    }).detach();
}

std::string addressBody(const std::string& address) {
    json::Value body = json::Value::object();
    body.set("address", address);
    return json::dump(body);
}

void fetchAccounts(HWND window) {
    if (state.fetching) return;
    state.fetching = true;
    fetch(window, Kind::Accounts, L"GET", L"/providers");
}

void detect(HWND window) {
    state.model.error.clear();
    for (ui::Account& account : state.model.accounts)
        if (account.status != ui::Status::SigningIn) account = {ui::Status::Checking, {}};
    fetchAccounts(window);
}

void stopWaiting(HWND window) {
    for (const ui::Account& account : state.model.accounts)
        if (account.status == ui::Status::SigningIn) return;
    KillTimer(window, kLoginTimer);
}

void onAccounts(HWND window, const Reply& reply) {
    state.fetching = false;
    const json::Value answer = json::parse(reply.body);
    for (int i = 0; i < ui::kProviderCount; ++i) {
        ui::Account& account = state.model.accounts[i];
        const bool waiting = account.status == ui::Status::SigningIn;
        if (reply.status != 200) {
            if (!waiting) account = {};
            continue;
        }
        const json::Value& value = answer[kProviderIds[i]];
        const ui::Status status = !value["installed"].truth()  ? ui::Status::NotInstalled
                                  : value["connected"].truth() ? ui::Status::Connected
                                                               : ui::Status::SignedOut;
        if (waiting) {
            // The browser step is over when the sign-in program has exited.
            if (value["signingIn"].truth()) continue;
            state.expired[i] = false;
        }
        account = {status, value["detail"].str()};
        if (state.expired[i] && status == ui::Status::Connected)
            account = {ui::Status::SignedOut, "Your sign-in expired"};
    }
    stopWaiting(window);
}

void signIn(HWND window, int provider) {
    ui::Account& account = state.model.accounts[provider];
    const std::wstring base = L"/providers/" + widen(kProviderIds[provider]) + L"/";
    if (account.status == ui::Status::SigningIn) {  // The button reads "Cancel".
        account = {ui::Status::SignedOut, {}};
        post((base + L"cancel").c_str());
        stopWaiting(window);
        return;
    }
    account = {ui::Status::SigningIn, {}};
    state.loginDeadline[provider] = GetTickCount64() + kLoginTimeoutMs;
    post((base + L"login").c_str());
    SetTimer(window, kLoginTimer, kPollMs, nullptr);
}

// ---- Library ----

std::string keyOf(const ui::Thread& thread) { return thread.source + thread.id; }

// A thread the tool never created, for example because sending failed.
bool standIn(const ui::Thread& thread) { return thread.id.starts_with("new-"); }

// The branch a folder has checked out, read straight from git's files.
std::string gitBranch(const std::string& folder) {
    fs::path git = fs::path(widen(folder)) / ".git";
    std::error_code error;
    const auto firstLine = [](const fs::path& path) {
        std::ifstream file(path);
        std::string line;
        std::getline(file, line);
        return line;
    };
    if (fs::is_regular_file(git, error)) {  // A worktree points to the real folder.
        const std::string link = firstLine(git);
        if (!link.starts_with("gitdir: ")) return {};
        git = git.parent_path() / fs::path(widen(link.substr(8)));
    }
    const std::string head = firstLine(git / "HEAD");
    if (head.starts_with("ref: refs/heads/")) return head.substr(16);
    return head.substr(0, 8);
}

void updateBranch() {
    const int index = ui::shownProject(state.model);
    state.model.branch = index < 0 ? std::string() : gitBranch(state.model.projects[index].path);
    state.model.added = state.model.removed = -1;
}

void releaseVoice() {
    json::Value body = json::Value::object();
    body.set("run", state.dictation.id);
    post(L"/voice/stop", json::dump(body));
}

void cancelVoice() {
    if (state.dictation.id.empty()) return;
    releaseVoice();
    state.dictation = {};
    state.model.voice = ui::Voice::Off;
}

// Streams one of the backend's line-by-line answers to the window.
void listen(HWND window, const wchar_t* path, std::string request, std::string id, Kind each,
            Kind last) {
    std::thread([=] {
        client::ensureBackend();
        const auto deliver = [window, &id](Kind kind, const std::string& data) {
            auto reply = std::make_unique<Reply>(Reply{kind, id, 200, data});
            if (PostMessageW(window, kReplyMessage, 0, reinterpret_cast<LPARAM>(reply.get())))
                reply.release();
        };
        client::stream(path, request, [&](const std::string& line) { deliver(each, line); });
        deliver(last, {});
    }).detach();
}

void toggleVoice(HWND window) {
    ui::Model& model = state.model;
    if (!state.dictation.id.empty()) {  // Second click: let go, then take the last words.
        releaseVoice();
        model.voice = ui::Voice::Finishing;
        return;
    }
    if (ui::composerProvider(model) != ui::kClaude) {
        model.error = "Voice works with Claude only. Win+H dictates with Windows.";
        return;
    }
    const bool trust = state.dictation.askedTrust;
    state.dictation = {};
    state.dictation.id = "v" + std::to_string(GetTickCount64());
    state.dictation.before = editor::text();
    model.voice = ui::Voice::Starting;
    json::Value body = json::Value::object();
    body.set("run", state.dictation.id).set("trust", trust);
    listen(window, L"/voice", json::dump(body), state.dictation.id, Kind::Heard, Kind::Silent);
}

void onVoice(const Reply& reply) {
    if (reply.tag != state.dictation.id) return;
    ui::Model& model = state.model;
    const json::Value event = json::parse(reply.body);
    const std::string& type = event["type"].str();
    if (reply.kind == Kind::Silent || type == "done") {
        const bool asked = state.dictation.askedTrust;
        state.dictation = {};
        state.dictation.askedTrust = asked;
        model.voice = ui::Voice::Off;
    } else if (type == "trust") {
        state.dictation.askedTrust = true;
        model.error = "Claude asks to trust its empty voice folder. Click the mic again to allow.";
    } else if (type == "listening") {
        if (model.voice == ui::Voice::Starting) model.voice = ui::Voice::Listening;
    } else if (type == "error") {
        model.error = event["text"].str();
    } else if (type == "text" && !event["text"].str().empty()) {
        std::string before = state.dictation.before;
        if (!before.empty() && before.back() != ' ' && before.back() != '\n') before += ' ';
        editor::set(before + event["text"].str());
    }
}

std::string changesFor;  // The folder the line counts on screen belong to.
std::string updateUrl, updateHash;  // Of the newer release's setup.

void requestChanges(HWND window) {
    ui::Model& model = state.model;
    const int index = ui::shownProject(model);
    // The diff pane follows the project, whether or not it is a repository.
    if (model.pane == ui::Pane::Diff && index >= 0 && model.git.folder != model.projects[index].path)
        refreshGit(window);
    if (index < 0 || model.branch.empty()) return;
    const std::string& path = model.projects[index].path;
    if (path == changesFor && model.added >= 0) return;
    changesFor = path;
    if (model.pane == ui::Pane::Diff) refreshGit(window);
    json::Value body = json::Value::object();
    body.set("path", path);
    fetch(window, Kind::Changes, L"POST", L"/changes", json::dump(body), path);
}

void clearDraft() {
    state.model.attachments.clear();
    cancelVoice();
    editor::clear();
    state.model.draft.clear();
    state.model.draftLines = 1;
}

// T3 Code threads that can be continued in the tool they ran in.
std::map<std::string, std::pair<int, std::string>> resumable;
std::set<std::string> addedThreads, addedProjects;  // Rows shown only while their session runs.

std::string lowered(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Makes every running session a thread at the top of the sidebar.
void mergeLive() {
    ui::Model& model = state.model;
    const std::string open = model.thread >= 0 ? keyOf(model.threads[model.thread]) : "";
    const auto pathOf = [&](int index) {
        return index >= 0 && index < static_cast<int>(model.projects.size()) ? model.projects[index].path
                                                                              : std::string();
    };
    const std::string filter = pathOf(model.project);

    // Forget rows added for sessions that have since ended, unless one is being read.
    std::erase_if(model.threads, [&](const ui::Thread& t) {
        return addedThreads.count(t.id) && keyOf(t) != open && !ui::liveOf(model, t);
    });
    std::vector<ui::Thread> first;
    for (const ui::Live& live : model.live) {
        auto row = std::find_if(model.threads.begin(), model.threads.end(), [&](const ui::Thread& t) {
            return t.id == live.id && (t.source == "claude" || t.source == "claude-app");
        });
        if (row != model.threads.end()) {
            first.push_back(std::move(*row));
            model.threads.erase(row);
            continue;
        }
        auto project = std::find_if(model.projects.begin(), model.projects.end(),
                                    [&](const ui::Project& p) { return lowered(p.path) == lowered(live.cwd); });
        if (project == model.projects.end()) {
            model.projects.push_back({live.cwd, live.cwd.substr(live.cwd.find_last_of('\\') + 1)});
            addedProjects.insert(live.cwd);
            project = model.projects.end() - 1;
        }
        addedThreads.insert(live.id);
        first.push_back({"claude", live.id, live.name.empty() ? "Claude Code session" : live.name,
                         project->path, "", 0});
    }
    model.threads.insert(model.threads.begin(), first.begin(), first.end());

    model.thread = model.project = -1;
    for (size_t i = 0; i < model.threads.size(); ++i)
        if (keyOf(model.threads[i]) == open) model.thread = static_cast<int>(i);
    for (size_t i = 0; i < model.projects.size(); ++i)
        if (model.projects[i].path == filter) model.project = static_cast<int>(i);
}

void fetchMessages(HWND window, const ui::Thread& thread, Kind kind) {
    json::Value body = json::Value::object();
    body.set("source", thread.source).set("id", thread.id);
    // Opening shows the end of a long conversation at once; the rest follows.
    if (kind == Kind::Messages) body.set("tail", true);
    fetch(window, kind, L"POST", L"/messages", json::dump(body), keyOf(thread));
}

// Reads the open session again when its conversation has grown.
void followLive(HWND window) {
    const ui::Live* live = ui::liveShown(state.model);
    if (!live || state.readingLive || state.model.messagesLoading) return;
    if (state.liveOpen == live->id && state.liveRead == live->written) return;
    state.liveOpen = live->id;
    state.liveRead = live->written;
    state.readingLive = true;
    fetchMessages(window, state.model.threads[state.model.thread], Kind::LiveMessages);
}

// Picks out of a session's screen what the chat shows: its status line, or the question it asks
// and the numbered answers. True when that changed.
bool readActivity(const json::Value& screen, bool asking, const std::string& id) {
    std::vector<std::string> rows;
    for (const json::Value& row : screen["rows"].items) {
        std::string line;
        for (const json::Value& part : row.items)
            if (!part.items.empty()) line += part.items[0].str();
        rows.push_back(std::move(line));
    }
    // Without the frame some questions are drawn in.
    const auto bare = [](std::string line) {
        for (const char* mark : {"\xE2\x94\x82", "\xE2\x9D\xAF"})
            for (size_t at; (at = line.find(mark)) != std::string::npos;) line.replace(at, 3, " ");
        line.erase(0, line.find_first_not_of(' '));
        line.erase(line.find_last_not_of(' ') + 1);
        return line;
    };
    const auto rule = [](const std::string& line) { return line.find("\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80") != std::string::npos; };

    std::string activity;
    std::vector<std::string> question;
    std::vector<std::pair<std::string, std::string>> answers;
    if (asking) {
        size_t first = rows.size();
        for (size_t i = rows.size(); i-- > 0;) {  // The last list numbered from 1.
            const std::string line = bare(rows[i]);
            if (line.size() > 3 && line[0] >= '1' && line[0] <= '9' && line[1] == '.' && line[2] == ' ') {
                answers.insert(answers.begin(), {line.substr(0, 1), line.substr(3)});
                first = i;
                if (line[0] == '1') break;
            }
        }
        if (!answers.empty() && answers.front().first != "1") answers.clear();
        for (size_t i = first; !answers.empty() && i-- > 0 && question.size() < 8;) {
            if (rule(rows[i])) break;
            const std::string line = bare(rows[i]);
            bool drawing = true;  // Only spaces and box lines (U+2500 to U+257F).
            for (size_t at = 0; at < line.size() && drawing; ++at) {
                if (line[at] == ' ') continue;
                drawing = at + 2 < line.size() && line[at] == '\xE2' &&
                          (line[at + 1] == '\x94' || line[at + 1] == '\x95');
                at += 2;
            }
            if (!drawing) question.insert(question.begin(), line);
        }
    } else {  // Such as "* Puttering... (10m 30s - 11.3k tokens)".
        for (size_t i = rows.size(); i-- > 0;) {
            const size_t dots = rows[i].find("\xE2\x80\xA6");
            const size_t open = rows[i].find('(', dots == std::string::npos ? 0 : dots);
            if (dots == std::string::npos || open == std::string::npos || dots > 60) continue;
            const size_t word = rows[i].find(' ');
            if (word == std::string::npos || word > 6 || word >= dots) continue;  // A spinner, then a word.
            activity = bare(rows[i].substr(word + 1));
            break;
        }
    }
    ui::Model& model = state.model;
    if (model.activityOf == id && model.activity == activity && model.question == question &&
        model.answers == answers)
        return false;
    model.activityOf = id;
    model.activity = std::move(activity);
    model.question = std::move(question);
    model.answers = std::move(answers);
    return true;
}

// Sends a key the user chose to the viewed session.
void pressKey(HWND window, const std::string& key, const std::string& label) {
    const ui::Live* session = ui::liveShown(state.model);
    if (!session) return;
    json::Value body = json::Value::object();
    body.set("id", session->id).set("key", key).set("label", label);
    state.model.error.clear();
    fetch(window, Kind::Typed, L"POST", L"/live/key", json::dump(body), "\x01");  // Keeps the draft.
}

void setMessages(const json::Value& answer) {
    ui::Model& model = state.model;
    model.messages.clear();
    for (const json::Value& m : answer["messages"].items) {
        const std::string& role = m["role"].str();
        model.messages.push_back({role == "user"   ? ui::Role::User
                                  : role == "tool"  ? ui::Role::Tool
                                  : role == "agent" ? ui::Role::Agent
                                                    : ui::Role::Assistant,
                                  m["text"].str(), m["time"].integer(), m["call"].str()});
    }
}

void openThread(HWND window, int index) {
    ui::Model& model = state.model;
    model.connect = false;
    model.hub = ui::Hub::None;
    model.thread = index;
    model.newThread = index < 0;  // With nothing open, the screen offers a new thread.
    model.messages.clear();
    model.subagents.clear();
    state.agentsStale = true;
    model.turns.clear();
    model.turnAt = model.confirmRewind = 0;
    model.notice.clear();
    ++model.messagesVersion;
    model.openWork.clear();
    model.selectFrom = model.selectTo = {};
    state.liveOpen.clear();
    model.chatScroll = 0;
    model.messagesLoading = false;
    clearDraft();
    updateBranch();
    if (index < 0) return;
    const ui::Thread& thread = model.threads[index];
    if (const Run* run = runFor(keyOf(thread))) {  // Still streaming.
        model.messages = run->conversation;
        return;
    }
    for (const auto& run : state.unstarted)  // Never got going: what was said is only here.
        if (run->key == keyOf(thread)) model.messages = run->conversation;
    if (standIn(thread)) return;
    fetchTurns(window);
    model.messagesLoading = true;
    if (const ui::Live* live = ui::liveOf(model, thread))
        state.liveOpen = live->id, state.liveRead = live->written;
    fetchMessages(window, thread, Kind::Messages);
}

void setLibrary(HWND window, const json::Value& library) {
    ui::Model& model = state.model;
    const std::string filter = model.project >= 0 && model.project < static_cast<int>(model.projects.size())
                                   ? model.projects[model.project].path
                                   : "";
    const std::string open = model.thread >= 0 ? keyOf(model.threads[model.thread]) : "";

    model.projects.clear();
    for (const json::Value& p : library["projects"].items)
        model.projects.push_back({p["path"].str(), p["name"].str()});
    model.threads.clear();
    for (const json::Value& t : library["threads"].items)
        model.threads.push_back({t["source"].str(), t["id"].str(), t["title"].str(),
                                 t["project"].str(), t["branch"].str(), t["updated"].integer()});

    // Keep what was selected, if it is still there.
    model.project = model.thread = -1;
    model.pendingRemove = -1;
    for (size_t i = 0; i < model.projects.size(); ++i)
        if (model.projects[i].path == filter) model.project = static_cast<int>(i);
    for (size_t i = 0; i < model.threads.size(); ++i)
        if (keyOf(model.threads[i]) == open) model.thread = static_cast<int>(i);
    addedThreads.clear();
    addedProjects.clear();
    mergeLive();
    // A chat that has just started isn't in the list yet: keep its row.
    for (const auto& run : state.runs)
        if (run->key.find("new-") != std::string::npos)
            model.threads.insert(model.threads.begin(), run->standIn);
    for (const auto& run : state.unstarted) model.threads.insert(model.threads.begin(), run->standIn);
    model.thread = -1;
    for (size_t i = 0; i < model.threads.size(); ++i)
        if (keyOf(model.threads[i]) == open) model.thread = static_cast<int>(i);
    model.newThread = model.thread < 0;
    if (model.thread < 0 && !open.empty()) openThread(window, -1);
    updateBranch();
}

// ---- Sending ----

bool viewing(const Run& run) { return shownRun() == &run; }

Run* runWithId(const std::string& id) {
    for (const auto& run : state.runs)
        if (run->id == id) return run.get();
    return nullptr;
}

// Adds one streamed event to a conversation.
long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

void apply(std::vector<ui::Message>& list, const std::string& type, const std::string& text,
           bool& breakNext) {
    if (type == "text") {
        if (breakNext || list.empty() || list.back().role != ui::Role::Assistant)
            list.push_back({ui::Role::Assistant, {}});
        list.back().text += text;
        list.back().at = nowMs();
        breakNext = false;
    } else if (type == "break") {
        breakNext = true;
    } else if (type == "tool") {
        list.push_back({ui::Role::Tool, text, nowMs()});
    } else if (type == "agent") {  // "call id", a newline, then what it is for.
        const size_t gap = text.find('\n');
        list.push_back({ui::Role::Agent, text.substr(gap + 1), nowMs(), text.substr(0, gap)});
    } else if (type == "error") {
        list.push_back({ui::Role::Error, text});
    }
}

void addToRun(Run& run, const std::string& type, const std::string& text) {
    bool breakNext = run.breakNext;
    if (viewing(run)) {
        bool copy = breakNext;
        apply(state.model.messages, type, text, copy);
    }
    apply(run.conversation, type, text, breakNext);
    run.breakNext = breakNext;
}

// A Windows notification, unless the window is what is being looked at.
void tell(HWND window, const std::string& title, const std::string& body, const std::string& tag) {
    if (state.model.notify && GetForegroundWindow() != window) notify::show(window, title, body, tag);
}

// The reply's last words, without Markdown's marks.
std::string summary(const std::vector<ui::Message>& conversation) {
    for (auto it = conversation.rbegin(); it != conversation.rend(); ++it) {
        if (it->role == ui::Role::User) break;
        if (it->role != ui::Role::Assistant && it->role != ui::Role::Error) continue;
        std::string text = it->text.substr(0, 600);
        while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back();
        if (!text.empty() && static_cast<unsigned char>(text.back()) >= 0xC0) text.pop_back();
        std::erase_if(text, [](char c) { return c == '#' || c == '*' || c == '`'; });
        text.erase(0, text.find_first_not_of(" \r\n"));
        return text;
    }
    return {};
}

std::string titleOf(const std::string& key) {
    for (const ui::Thread& thread : state.model.threads)
        if (keyOf(thread) == key) return thread.title;
    return "T3 Code Native";
}

void finishRun(HWND window, Run& ending) {
    std::unique_ptr<Run> held;  // Out of the list first, so the queue sees the chat as free.
    for (auto it = state.runs.begin(); it != state.runs.end(); ++it) {
        if (it->get() != &ending) continue;
        held = std::move(*it);
        state.runs.erase(it);
        break;
    }
    if (!held) return;
    Run& run = *held;
    // After a failure or a stop, what was waiting is left for the person to send.
    const bool failed = run.stopped || (!run.conversation.empty() &&
                                              run.conversation.back().role == ui::Role::Error);
    for (ui::Queued& item : state.model.queued) {
        if (item.key != run.key) continue;
        item.before = run.conversation;
        item.paused |= failed;
    }
    if (!run.stopped)
        tell(window, (failed ? "Failed: " : "") + titleOf(run.key), summary(run.conversation),
             run.key);
    // Claude asks for the yes during the reply; the others are asked for it afterwards.
    if (run.plan && !failed && run.provider != ui::kClaude)
        state.model.planReady.insert(run.key);
    changesFor.clear();  // The reply may have edited files.
    // Without a real thread there is nothing new to list, and listing would hide the error.
    const bool created = run.key.find("new-") == std::string::npos;
    if (state.runs.empty()) KillTimer(window, kRunTimer);
    if (GetForegroundWindow() != window) {
        if (state.model.flash) {
            FLASHWINFO flash{sizeof(flash), window, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0};
            FlashWindowEx(&flash);
        }
    }
    if (state.model.sound) MessageBeep(MB_OK);
    if (created) fetch(window, Kind::Library, L"GET", L"/library");  // New order and title.
    fetchTurns(window);
    if (!created) state.unstarted.push_back(std::move(held));
    flushQueue(window);
}

void onEvent(HWND window, const Reply& reply) {
    Run* found = runWithId(reply.tag);
    if (!found) return;
    Run& run = *found;
    const json::Value event = json::parse(reply.body);
    const std::string& type = event["type"].str();
    const std::string& text = event["text"].str();
    ui::Model& model = state.model;

    if (type == "session") {  // Now the thread has its real id.
        const std::string source = kProviderIds[run.provider];
        const bool shown = viewing(run);
        if (run.kept) {  // A reply stays in the thread it was written in.
            bool own = false;  // Its own id resumes it; no need to note a separate session.
            for (const char* id : kProviderIds) own |= run.key.starts_with(id);
            if (!own)
                resumable[run.key] = {run.provider, event["id"].str()};
            return;
        }
        for (ui::Thread& thread : model.threads) {
            if (keyOf(thread) != run.key) continue;
            thread.source = source;
            thread.id = event["id"].str();
            break;
        }
        for (ui::Queued& item : model.queued)
            if (item.key == run.key) item.key = source + event["id"].str();
        run.key = source + event["id"].str();
        if (shown) updateBranch();
    } else if (type == "done") {
        finishRun(window, run);
    } else if (type == "ask") {
        onAsk(window, run, event);
    } else if (type == "tool_done") {
        std::erase_if(run.pending, [&](const ui::Pending& p) { return p.id == text; });
    } else {
        if (type == "tool" && !event["id"].str().empty())
            {  // The command without the tool's name in front of it.
            const size_t gap = text.find("  ");
            run.pending.push_back({gap == std::string::npos ? text : text.substr(gap + 2),
                                         nowMs(), false, event["id"].str()});
        }
        if (type == "error" && (text.find("sign in again") != std::string::npos ||
                                text.find("revoked") != std::string::npos ||
                                text.find("401") != std::string::npos)) {
            state.expired[run.provider] = true;
            model.accounts[run.provider] = {ui::Status::SignedOut, "Your sign-in expired"};
            addToRun(run, "error", text + "\nUse Settings, then Providers, then Sign in.");
            return;
        }
        if (type == "tool" && event["agent"].truth()) {
            const size_t gap = text.find("  ");
            addToRun(run, "agent", event["id"].str() + "\n" + (gap == std::string::npos ? "Subagent" : text.substr(gap + 2)));
            return;
        }
        addToRun(run, type, text);
    }
}

// ---- Actions ----

// Lists the folders under the path typed, up to its last slash.
void listFolders() {
    ui::Model& model = state.model;
    const std::string folder = model.search.substr(0, model.search.find_last_of("\\/") + 1);
    if (folder == model.browsing && !model.folders.empty()) return;
    model.browsing = folder;
    model.folders.clear();
    if (folder.empty()) return;
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileExW((widen(folder) + L"*").c_str(), FindExInfoBasic, &found,
                                           FindExSearchLimitToDirectories, nullptr, 0);
    if (search == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = found.cFileName;
        if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || name == L"." || name == L".." ||
            (found.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
            continue;
        model.folders.push_back(narrow(name.c_str()));
    } while (model.folders.size() < 1000 && FindNextFileW(search, &found));
    FindClose(search);
    std::sort(model.folders.begin(), model.folders.end(), [](const std::string& a, const std::string& b) {
        return _stricmp(a.c_str(), b.c_str()) < 0;
    });
}

void sendPath(HWND window, const wchar_t* route, const std::string& path) {
    json::Value body = json::Value::object();
    body.set("path", path);
    fetch(window, Kind::Library, L"POST", route, json::dump(body));
}

enum class Pick { Folder, Program, File };

// The Windows picker.
std::string pick(HWND owner, Pick kind) {
    const bool folder = kind == Pick::Folder;
    std::string result;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
        return result;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : 0));
    if (kind == Pick::Program) {
        const COMDLG_FILTERSPEC programs{L"Programs", L"*.exe;*.cmd"};
        dialog->SetFileTypes(1, &programs);
    }
    IShellItem* item = nullptr;
    if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            result = narrow(path);
            CoTaskMemFree(path);
        }
        item->Release();
    }
    dialog->Release();
    return result;
}

// Adds files to the message, saying so when one can't be taken.
void addFiles(const std::vector<fs::path>& files) {
    for (const fs::path& file : files) {
        const std::string copy = attach::add(dataFolder(), file);
        if (copy.empty()) state.model.error = "Folders and files over 20 MB can't be attached.";
        else if (state.model.attachments.size() < 20) state.model.attachments.push_back(copy);
    }
}

std::vector<fs::path> pickFiles(HWND owner) {
    std::vector<fs::path> files;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
        return files;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_ALLOWMULTISELECT);
    IShellItemArray* items = nullptr;
    if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResults(&items))) {
        DWORD count = 0;
        items->GetCount(&count);
        for (DWORD i = 0; i < count; ++i) {
            IShellItem* item = nullptr;
            PWSTR path = nullptr;
            if (FAILED(items->GetItemAt(i, &item))) continue;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                files.emplace_back(path);
                CoTaskMemFree(path);
            }
            item->Release();
        }
        items->Release();
    }
    dialog->Release();
    return files;
}

void openTerminal(HWND window, const std::string& folder) {
    wchar_t shell[MAX_PATH];
    if (!GetSystemDirectoryW(shell, MAX_PATH)) return;
    const std::wstring program = std::wstring(shell) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    // The folder is passed as the working directory, never as part of a command.
    ShellExecuteW(window, L"open", program.c_str(), L"-NoLogo", widen(folder).c_str(), SW_SHOWNORMAL);
}

void showImport(HWND window, bool fromSettings) {
    ui::Model& model = state.model;
    model.screen = Screen::Import;
    model.importFromSettings = fromSettings;
    model.sourcesLoading = true;
    model.sources.clear();
    fetch(window, Kind::Sources, L"GET", L"/sources");
}

void finishSetup() {
    state.onboarded = true;
    state.model.screen = state.model.importFromSettings ? Screen::Settings : Screen::Main;
    state.model.pageScroll = 0;
    saveSettings();
}

std::string megabytes(SIZE_T bytes) {
    char text[32];
    snprintf(text, sizeof(text), "%.1f MB", bytes / 1048576.0);
    return text;
}

// The facts the app knows itself; the backend adds its own.
void refreshDiagnostics(HWND window) {
    auto& facts = state.model.diagnostics;
    facts.clear();
    PROCESS_MEMORY_COUNTERS_EX memory{sizeof(memory)};
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        facts.push_back({"mem:App", megabytes(memory.WorkingSetSize)});
        facts.push_back({"mem:App, private", megabytes(memory.PrivateUsage)});
    }
    int repositories = 0;
    for (const ui::Project& project : state.model.projects) {
        if (const std::string branch = gitBranch(project.path); !branch.empty()) {
            facts.push_back({"repo:" + project.name, branch});
            if (++repositories == 12) break;
        }
    }
    fetch(window, Kind::Diagnostics, L"GET", L"/diagnostics");
}

void startNewThread(HWND window) {
    ui::Model& model = state.model;
    int project = ui::shownProject(model);
    if (project < 0 && !model.projects.empty()) project = 0;
    if (project < 0) return;
    openThread(window, -1);
    model.project = project;
    model.newThread = true;
    model.screen = Screen::Main;
    updateBranch();
}

void pickMenu(HWND window, ui::Menu menu, int index) {
    ui::Model& model = state.model;
    const ui::MenuList list = ui::menuList(model, menu);
    if (index < 0 || index >= static_cast<int>(list.labels.size())) return;
    constexpr const char* kEfforts[] = {"", "low", "medium", "high", "xhigh", "max"};
    const int provider = ui::composerProvider(model);
    const auto setModel = [&](int which) { model.chosenModel[which] = model.models[which][index].id; };
    switch (menu) {
        case ui::Menu::Provider: model.provider = index; break;
        case ui::Menu::UsageProvider:
            model.usage.filter = index;
            model.pageScroll = 0;
            break;
        case ui::Menu::Model:
            if (index < list.split) {
                setModel(provider);
            } else if (list.logos[index] >= 0) {  // Another provider: show its models.
                model.provider = list.logos[index];
                model.menu = ui::Menu::Model;
            } else {  // The rows that lead on to another list.
                model.menu = list.labels[index].starts_with("Effort") ? ui::Menu::Effort
                                                                     : ui::Menu::Access;
            }
            break;
        case ui::Menu::Effort: model.effort[provider] = kEfforts[index]; break;
        case ui::Menu::Access: model.access = index; break;
        case ui::Menu::SendKey:
            model.sendKey = index;
            editor::setSendWithControl(index == 1);
            break;
        case ui::Menu::UiScale: model.uiScale = index; break;
        case ui::Menu::TextSize: model.textSize = index; break;
        case ui::Menu::ClaudeModel: setModel(ui::kClaude); break;
        case ui::Menu::CodexModel: setModel(ui::kCodex); break;
        case ui::Menu::ClaudeEffort: model.effort[ui::kClaude] = kEfforts[index]; break;
        case ui::Menu::CodexEffort: model.effort[ui::kCodex] = kEfforts[index]; break;
        case ui::Menu::OpenCodeModel: setModel(ui::kOpenCode); break;
        case ui::Menu::AntigravityModel: setModel(ui::kAntigravity); break;
        case ui::Menu::Branch: pickBranch(window, index); break;
        case ui::Menu::None: break;
    }
    saveSettings();
    redraw(window);
}

void act(HWND window, Action action, int arg) {
    ui::Model& model = state.model;
    model.error.clear();
    if (action != Action::RemoveProject) model.pendingRemove = -1;
    const bool knownProject = arg >= 0 && arg < static_cast<int>(model.projects.size());

    if (turnAction(window, action, arg)) return;
    if (action == Action::ToggleDiff || action == Action::ClosePane) model.turnAt = 0;
    switch (action) {
        case Action::None: break;
        case Action::SignIn: signIn(window, arg); break;
        case Action::Detect: detect(window); break;
        case Action::Continue: showImport(window, false); break;
        case Action::ToggleSource: model.sources[arg].selected = !model.sources[arg].selected; break;
        case Action::Import: {
            json::Value ids = json::Value::array();
            for (const ui::Source& source : model.sources)
                if (source.selected) ids.add(source.id);
            json::Value body = json::Value::object();
            body.set("sources", std::move(ids));
            model.importing = true;
            fetch(window, Kind::Imported, L"POST", L"/import", json::dump(body));
            break;
        }
        case Action::SkipImport: finishSetup(); break;
        case Action::ImportBack:
            model.screen = model.importFromSettings ? Screen::Settings : Screen::Accounts;
            break;
        case Action::SelectProject:
        case Action::AllProjects:
            openThread(window, -1);
            model.project = action == Action::AllProjects || !knownProject ? -1 : arg;
            model.newThread = true;
            model.screen = Screen::Main;
            model.sidebarScroll = model.motion.sidebarScroll = 0;
            updateBranch();
            break;
        case Action::FilterProvider:
            model.sidebarProvider = arg;
            model.sidebarScroll = model.motion.sidebarScroll = 0;
            saveSettings();
            break;
        case Action::ShowProjects:
            model.allProjects = !model.allProjects;
            saveSettings();
            break;
        case Action::SelectThread: openThread(window, arg); break;
        case Action::OpenConnect:
            model.hub = ui::Hub::None;
            model.connect = true;
            model.pageScroll = model.motion.pageScroll = 0;
            model.confirmSignOut = model.linkCopied = false;
            onConnectTimer(window);
            break;
        case Action::ConnectSwitch: {
            const bool on = model.link.state == "off";
            model.link = {};
            model.link.state = on ? "starting" : "off";
            state.connectReply.clear();
            fetch(window, Kind::Connect, L"POST", on ? L"/connect/on" : L"/connect/off");
            break;
        }
        case Action::ConnectSignIn:
            // Through our page, which hands over to Tailscale's. What follows # never reaches it.
            if (model.link.signInUrl.starts_with("https://login.tailscale.com/")) {
                const std::string page = "https://t3native.vercel.app/connect#" + model.link.signInUrl;
                ShellExecuteA(window, "open", page.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            break;
        case Action::ConnectCopy:
            if (model.link.signInUrl.starts_with("https://login.tailscale.com/")) {
                copyText(window, "https://t3native.vercel.app/connect#" + model.link.signInUrl);
                model.linkCopied = true;
            }
            break;
        case Action::ConnectSignOut:
            if (!model.confirmSignOut) {  // It drops everyone let in, so ask twice.
                model.confirmSignOut = true;
                break;
            }
            model.confirmSignOut = model.linkCopied = false;
            model.link = {};
            model.link.state = "starting";
            state.connectReply.clear();
            fetch(window, Kind::Connect, L"POST", L"/connect/logout");
            break;
        case Action::ConnectShare:
            ShellExecuteW(window, L"open", L"https://login.tailscale.com/admin/machines", nullptr,
                          nullptr, SW_SHOWNORMAL);
            break;
        case Action::ConnectAsk:
            if (arg >= 0 && arg < static_cast<int>(model.link.devices.size())) {
                ui::Device& device = model.link.devices[arg];
                device.answer = "asking";
                fetch(window, Kind::Asked, L"POST", L"/connect/request",
                      addressBody(device.address), device.address);
            }
            break;
        case Action::ConnectAllow:
        case Action::ConnectDeny:
            if (!model.link.requests.empty()) {
                state.connectReply.clear();
                fetch(window, Kind::Connect, L"POST",
                      action == Action::ConnectAllow ? L"/connect/allow" : L"/connect/deny",
                      addressBody(model.link.requests.front().address));
                model.link.requests.erase(model.link.requests.begin());
            }
            break;
        case Action::ConnectRemove:
            if (arg >= 0 && arg < static_cast<int>(model.link.allowed.size())) {
                state.connectReply.clear();
                fetch(window, Kind::Connect, L"POST", L"/connect/remove",
                      addressBody(model.link.allowed[arg].address));
            }
            break;
        case Action::NewThread: startNewThread(window); break;
        case Action::Search: break;
        case Action::ClearSearch: break;
        case Action::Palette:
        case Action::PaletteProjects:
            model.searching = true;
            model.addingFolder = false;
            model.pickingProject = action == Action::PaletteProjects;
            model.search.clear();
            model.searchAll = false;
            model.paletteIndex = 0;
            break;
        case Action::ClosePalette: break;
        case Action::ShowArchived:
            model.screen = Screen::Settings;
            model.settingsPage = 8;
            model.pageScroll = 0;
            break;
        case Action::AddFolder: {  // Browsed in the palette, as T3 does.
            wchar_t home[MAX_PATH] = L"C:";
            GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
            model.searching = model.addingFolder = true;
            model.pickingProject = model.searchAll = false;
            model.search = narrow(home) + "\\";
            model.paletteIndex = 0;
            listFolders();
            break;
        }
        case Action::BrowseInto:
            if (arg < static_cast<int>(model.folders.size())) {
                model.searching = true;
                model.search = model.browsing + model.folders[arg] + "\\";
                model.paletteIndex = 0;
                listFolders();
            }
            break;
        case Action::BrowseUp: {
            model.searching = true;
            std::string up = model.browsing.substr(0, model.browsing.size() - 1);
            up.erase(up.find_last_of("\\/") + 1);
            if (!up.empty()) model.search = up;
            model.paletteIndex = 0;
            listFolders();
            break;
        }
        case Action::AddHere:
            sendPath(window, L"/projects/add", model.browsing);
            break;
        case Action::PickFolder:
            if (const std::string path = pick(window, Pick::Folder); !path.empty())
                sendPath(window, L"/projects/add", path);
            break;
        case Action::QueueRemove:
            std::erase_if(model.queued, [&](const ui::Queued& q) { return q.number == arg; });
            break;
        case Action::QueueNow:
            for (ui::Queued& item : model.queued) {
                if (item.number != arg) continue;
                item.paused = false;
                const ui::Live* live = ui::liveShown(model);
                if (live && live->canType) {  // Straight into the terminal, busy or not.
                    item.sending = true;
                    state.typedAt[live->id] = GetTickCount64();
                    typeToSession(window, live->id, item.text, "q:" + std::to_string(arg));
                }
                break;
            }
            flushQueue(window);
            break;
        case Action::ToggleSidebar:
            model.sidebarOpen = !model.sidebarOpen;
            saveSettings();
            break;
        case Action::TogglePanel:
            model.panelOpen = !model.panelOpen;
            saveSettings();
            break;
        case Action::ToggleTheme:
            model.theme = ui::colors().dark ? ui::Theme::Light : ui::Theme::Dark;
            saveSettings();
            applyTheme(window);
            break;
        case Action::SetTheme:
            model.theme = static_cast<ui::Theme>(arg);
            saveSettings();
            applyTheme(window);
            break;
        case Action::SetAccent:
            // Choosing Christmas brings the snow with it; leaving it takes the snow away.
            if (arg == ui::kChristmas) model.snow = true;
            else if (model.accent == ui::kChristmas) model.snow = false;
            model.accent = arg;
            saveSettings();
            applyTheme(window);
            updateSnow(window);
            break;
        case Action::OpenSettings:
            model.screen = Screen::Settings;
            model.pageScroll = 0;
            refreshDiagnostics(window);
            break;
        case Action::CloseSettings: model.screen = Screen::Main; break;
        case Action::UpdateCheck: checkForUpdate(window); break;
        case Action::UpdateInstall: installUpdate(window); break;
        case Action::SettingsPage:
            model.settingsPage = arg;
            model.pageScroll = 0;
            refreshDiagnostics(window);
            break;
        case Action::Refresh: refreshDiagnostics(window); break;
        case Action::ProviderTab: model.providerTab = arg; break;
        case Action::ToggleSetting: {
            bool* values[ui::kToggles] = {
                &model.allProjects, &model.panelOpen, &model.wideChat, &model.confirmRemove,
                &model.animations,  &model.snow,      &model.agentBrowser, &model.showTools,
                &model.flash,       &model.sound,       &model.notify,     &model.tray,     &model.checkUpdates, &model.enabled[0], &model.enabled[1], &model.enabled[2],
                &model.enabled[3]};
            *values[arg] = !*values[arg];
            saveSettings();
            updateSnow(window);
            break;
        }
        case Action::ResetDefaults:  // Preferences only; projects, threads and accounts stay.
            model.theme = ui::Theme::System;
            model.accent = 0;
            model.uiScale = model.textSize = 1;
            model.sendKey = 0;
            model.access = 1;
            editor::setSendWithControl(false);
            model.sidebarOpen = model.panelOpen = model.confirmRemove = model.animations = true;
            model.showTools = model.flash = model.agentBrowser = model.notify = model.tray = model.checkUpdates = true;
            for (bool& enabled : model.enabled) enabled = true;
            model.wideChat = model.allProjects = model.snow = model.sound = false;
            saveSettings();
            applyTheme(window);
            updateSnow(window);
            break;
        case Action::OpenMenu: {
            const auto menu = static_cast<ui::Menu>(arg);
            model.menu = model.menu == menu ? ui::Menu::None : menu;
            break;
        }
        case Action::PickMenu: {
            const ui::Menu menu = model.menu;
            model.menu = ui::Menu::None;
            pickMenu(window, menu, arg);
            break;
        }
        case Action::FocusField:
            model.field = static_cast<ui::Field>(arg);
            model.boxes[arg].all = false;
            if (model.field == ui::Field::Address) focusAddress();
            SetFocus(window);
            break;
        case Action::CloseMenu: break;
        case Action::ToggleBrowser:
        case Action::WebBack:
        case Action::WebForward:
        case Action::WebReload:
        case Action::WebExternal: browserAction(window, action); break;
        case Action::ToggleTerminal: toggleTerminal(window); break;
        case Action::TerminalClose:
            endTerminal();
            model.terminalOpen = false;
            break;
        case Action::TerminalRestart:
            endTerminal();
            model.field = ui::Field::Terminal;
            SetFocus(window);
            break;
        case Action::OpenPulls:
        case Action::OpenIssues:
        case Action::HubState:
        case Action::HubRefresh:
        case Action::HubOpen:
        case Action::HubCheckout: hubAction(window, action, arg); break;
        case Action::OpenUsage:
        case Action::UsageTab:
        case Action::UsageRange:
        case Action::UsageRefresh:
        case Action::UsageClose:
        case Action::UsageSwitch:
        case Action::UsageAllow:
            usageAction(window, action, arg);
            if (action == Action::UsageAllow) saveSettings();
            break;
        case Action::ToggleAgents:
            model.pane = model.pane == ui::Pane::Agents ? ui::Pane::None : ui::Pane::Agents;
            model.paneScroll = 0;
            break;
        case Action::PickAgent:
            if (arg < static_cast<int>(model.subagents.size())) {
                const std::string& call = model.subagents[arg].call;
                model.openAgent = model.openAgent == call ? std::string() : call;
            }
            break;
        case Action::ToggleDiff:
        case Action::ClosePane:
        case Action::GitRefresh:
        case Action::GitOpenFile:
        case Action::GitStage:
        case Action::GitCommit:
        case Action::GitPull:
        case Action::GitPush: gitAction(window, action, arg); break;  // Handled below, like every other click outside.
        case Action::Send: sendMessage(window); break;
        case Action::Voice: toggleVoice(window); break;
        case Action::Attach:
            addFiles(pickFiles(window));
            break;
        case Action::Answer:
            if (arg < static_cast<int>(model.answers.size())) {
                pressKey(window, model.answers[arg].first, model.answers[arg].second);
                model.answers.clear();  // Not twice.
            }
            break;
        case Action::Interrupt:
            pressKey(window, "esc", "");
            break;
        case Action::RemoveAttachment:
            if (arg < static_cast<int>(model.attachments.size()))
                model.attachments.erase(model.attachments.begin() + arg);
            break;
        case Action::OpenImage:  // Only pictures: opening anything else could run it.
            if (arg < static_cast<int>(state.frame.files.size()) &&
                ui::isImage(state.frame.files[arg]))
                ShellExecuteW(window, L"open", widen(state.frame.files[arg]).c_str(), nullptr,
                              nullptr, SW_SHOWNORMAL);
            break;
        case Action::OpenLink:  // Web pages only: anything else could start a program.
            if (arg >= 0 && arg < static_cast<int>(state.frame.links.size())) {
                // Ctrl+click goes to the user's own browser instead.
                const std::string address = state.frame.links[arg];
                if (GetKeyState(VK_CONTROL) < 0) openLink(window, address);
                else openInBrowser(window, address);
            }
            break;
        case Action::Stop:
            if (Run* run = shownRun()) {
                run->stopped = true;
                json::Value body = json::Value::object();
                body.set("run", run->id);
                post(L"/stop", json::dump(body));
            }
            break;
        case Action::Archive:
            if (model.thread >= 0) {
                model.archived.push_back(keyOf(model.threads[model.thread]));
                saveSettings();
                openThread(window, -1);
            }
            break;
        case Action::Restore:
            if (arg >= 0 && arg < static_cast<int>(model.threads.size())) {
                std::erase(model.archived, keyOf(model.threads[arg]));
                saveSettings();
            }
            break;
        case Action::ChooseCommand:
            if (const std::string path = pick(window, Pick::Program); !path.empty()) {
                model.command[arg] = path;
                saveSettings();
                detect(window);
            }
            break;
        case Action::ResetCommand:
            model.command[arg].clear();
            saveSettings();
            detect(window);
            break;
        case Action::ImportAgain: showImport(window, model.screen == Screen::Settings); break;
        case Action::RunSetup:
            model.screen = Screen::Accounts;
            detect(window);
            break;
        case Action::RemoveProject:
            if (!knownProject) break;
            if (model.confirmRemove && model.pendingRemove != arg) {
                model.pendingRemove = arg;
                break;
            }
            model.pendingRemove = -1;
            sendPath(window, L"/projects/remove", model.projects[arg].path);
            break;
        case Action::OpenFolder:
            if (knownProject)
                ShellExecuteW(window, L"explore", widen(model.projects[arg].path).c_str(), nullptr,
                              nullptr, SW_SHOWNORMAL);
            break;
        case Action::OpenTerminal:
            if (knownProject) openTerminal(window, model.projects[arg].path);
            break;
        case Action::CopyPath:
            if (knownProject) copyText(window, model.projects[arg].path);
            break;
        case Action::ToggleWork:
            if (!std::erase(model.openWork, arg)) model.openWork.push_back(arg);
            state.keepPlace = true;
            break;
        case Action::CopyMessage:
            if (arg < static_cast<int>(model.messages.size()))
                copyText(window, model.messages[arg].text);
            break;
        case Action::CopyCode:
            if (arg / 64 < static_cast<int>(model.messages.size()))
                copyText(window, ui::codeBlock(model.messages[arg / 64].text, arg % 64));
            break;
        case Action::ChatBottom: model.chatScroll = 0; break;
        case Action::OpenDataFolder:
            saveSettings();
            ShellExecuteW(window, L"explore", dataFolder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
    }
}

}  // namespace

Run* runFor(const std::string& key) {
    for (const auto& run : state.runs)
        if (run->key == key) return run.get();
    return nullptr;
}

Run* shownRun() {
    const ui::Model& model = state.model;
    if (model.thread < 0 || model.newThread) return nullptr;
    return runFor(keyOf(model.threads[model.thread]));
}

void loadSettings() {
    std::ifstream file(dataFolder() / "settings.json", std::ios::binary);
    std::stringstream content;
    content << file.rdbuf();
    const json::Value saved = json::parse(content.str());
    ui::Model& m = state.model;
    state.onboarded = saved["onboarded"].truth();
    const std::string& theme = saved["theme"].str();
    m.theme = theme == "dark" ? ui::Theme::Dark
              : theme == "light" ? ui::Theme::Light
                                 : ui::Theme::System;
    for (const Flag& flag : flags())
        if (saved[flag.key].type == json::Value::Type::Bool) *flag.value = saved[flag.key].truth();
    for (const Number& number : numbers())
        if (saved[number.key].type == json::Value::Type::Number)
            *number.value = std::clamp(static_cast<int>(saved[number.key].integer()), 0, number.most);
    for (int i = 0; i < ui::kProviderCount; ++i) {
        const std::string id = kProviderIds[i];
        m.chosenModel[i] = saved[id + "Model"].str();
        m.effort[i] = saved[id + "Effort"].str();
        m.command[i] = saved[id + "Command"].str();
    }
    for (const json::Value& key : saved["archived"].items) m.archived.push_back(key.str());
}

void start(HWND window) {
    ui::Model& model = state.model;
    model.models[ui::kClaude] = {{"", "Default model"}};
    for (const claude::Model& one : claude::kModels) model.models[ui::kClaude].push_back({one.id, one.name});
    for (int p = ui::kCodex; p < ui::kProviderCount; ++p) model.models[p] = {{"", "Default model"}};
    model.newThread = true;
    if (state.onboarded) model.screen = Screen::Main;
    detect(window);  // Auto-detect on launch.
    fetch(window, Kind::Library, L"GET", L"/library");
    fetch(window, Kind::Models, L"GET", L"/models");
}

// Types a message into a running session's terminal.
void typeToSession(HWND window, const std::string& session, const std::string& prompt,
                   const std::string& tag) {
    json::Value body = json::Value::object();
    body.set("id", session).set("text", prompt);
    state.model.error.clear();
    fetch(window, Kind::Typed, L"POST", L"/live/send", json::dump(body), tag);
}

// Sends prompt to an agent run of its own, in the thread at index, or in a new one when -1.
// before is what that thread already holds, for one that is not on screen. False if it can't.
bool deliver(HWND window, int index, const std::string& prompt,
             const std::vector<std::string>& files, const std::vector<ui::Message>& before) {
    ui::Model& model = state.model;
    const bool viewing = index < 0 || index == model.thread;
    json::Value paths = json::Value::array();
    for (const std::string& path : files) paths.add(json::Value(path));

    // Continue the thread when its tool allows; otherwise start one in the same folder.
    int provider = model.provider;
    bool resume = false;
    std::string session;
    if (index >= 0) {
        const std::string& source = model.threads[index].source;
        const bool real = !standIn(model.threads[index]);
        if (ui::providerOf(source) >= 0) provider = ui::providerOf(source), resume = real;
        if (resume) session = model.threads[index].id;
        else if (source == "t3code" || source == "kilo")
            resume = real;  // Stays in this thread; a new session is told what was said.
        const auto found = resumable.find(keyOf(model.threads[index]));
        if (found != resumable.end()) provider = found->second.first, session = found->second.second, resume = true;
    }
    std::string project;
    if (index >= 0 && resume) project = model.threads[index].project;
    else if (viewing && ui::shownProject(model) >= 0) project = model.projects[ui::shownProject(model)].path;
    if (project.empty() || !model.enabled[provider] || (!viewing && !resume)) return false;

    if (index >= 0 && runFor(keyOf(model.threads[index]))) return false;  // One reply a chat.

    auto made = std::make_unique<Run>();
    Run& run = *made;
    run.provider = provider;
    run.project = project;
    run.plan = model.plan;
    if (index >= 0) model.planReady.erase(keyOf(model.threads[index]));
    run.started = GetTickCount64();
    run.id = std::to_string(GetCurrentProcessId()) + "-" + std::to_string(run.started);

    json::Value body = json::Value::object();
    body.set("run", run.id).set("provider", kProviderIds[provider]);
    body.set("project", project).set("prompt", prompt);
    body.set("model", model.chosenModel[provider]).set("effort", model.effort[provider]);
    body.set("access", model.access).set("plan", model.plan);
    if (model.agentBrowser) body.set("browser", agent_browser::pipe());
    body.set("session", session);
    body.set("attachments", std::move(paths));
    if (resume) {
        json::Value thread = json::Value::object();
        thread.set("source", model.threads[index].source).set("id", model.threads[index].id);
        body.set("thread", std::move(thread));
    }
    run.kept = resume;

    if (!resume) {  // Show the new thread at once, under a stand-in id.
        model.threads.insert(model.threads.begin(),
                             {kProviderIds[provider], "new-" + run.id, ui::splitAttachments(prompt).first.substr(0, 90),
                              project, "", 0});
        model.thread = index = 0;
        model.newThread = false;
        model.messages.clear();
        model.sidebarScroll = 0;
        run.standIn = model.threads[index];
    }
    run.key = keyOf(model.threads[index]);
    run.conversation = viewing ? model.messages : before;
    run.conversation.push_back({ui::Role::User, prompt, nowMs()});
    if (viewing) {
        model.messages = run.conversation;
        model.chatScroll = 0;
        model.messagesLoading = false;
        updateBranch();
    }
    SetTimer(window, kRunTimer, 500, nullptr);

    state.runs.push_back(std::move(made));
    listen(window, L"/send", json::dump(body), run.id, Kind::Event, Kind::Ended);
    return true;
}

int threadOf(const std::string& key) {
    const std::vector<ui::Thread>& threads = state.model.threads;
    for (size_t i = 0; i < threads.size(); ++i)
        if (keyOf(threads[i]) == key) return static_cast<int>(i);
    return -1;
}

// Sends whatever is waiting and can go now.
void flushQueue(HWND window) {
    ui::Model& model = state.model;
    for (size_t i = 0; i < model.queued.size(); ++i) {
        ui::Queued& item = model.queued[i];
        const int index = threadOf(item.key);
        if (item.paused || item.sending || index < 0) continue;
        if (const ui::Live* live = ui::liveOf(model, model.threads[index]); live && live->canType) {
            // Just after sending, the session has not yet said it is busy.
            if (live->status != "idle" || GetTickCount64() - state.typedAt[live->id] < 4000) continue;
            state.typedAt[live->id] = GetTickCount64();
            item.sending = true;
            typeToSession(window, live->id, item.text, "q:" + std::to_string(item.number));
        } else if (!live && !runFor(item.key)) {
            const ui::Queued taken = item;
            model.queued.erase(model.queued.begin() + i);
            if (!deliver(window, index, taken.text, taken.files, taken.before)) {
                model.queued.insert(model.queued.begin() + i, taken);
                model.queued[i].paused = true;
                continue;
            }
            --i;  // Others may be free to go too.
        }
    }
}

void sendMessage(HWND window) {
    ui::Model& model = state.model;
    std::string prompt = asSent(editor::text());
    const size_t first = prompt.find_first_not_of(" \n\t");
    const bool files = !model.attachments.empty();
    if (first == std::string::npos && !files) return;
    prompt = first == std::string::npos
                 ? "Look at the attached files."
                 : prompt.substr(first, prompt.find_last_not_of(" \n\t") - first + 1);
    if (files) {
        prompt += ui::kAttached;
        for (const std::string& path : model.attachments) prompt += path + "\n";
        prompt.pop_back();
    }
    const int open = !model.newThread ? model.thread : -1;
    const ui::Live* live = ui::liveShown(model);

    // While the agent in this chat is busy the message waits its turn.
    if (live ? live->status != "idle" : open >= 0 && runFor(keyOf(model.threads[open]))) {
        static int numbers = 0;
        model.queued.push_back({++numbers, keyOf(model.threads[open]), prompt, model.attachments,
                                false, false, model.messages});
        clearDraft();
        model.chatScroll = 0;
        return;
    }

    // A session that is running takes the message in its own terminal.
    if (live) {
        typeToSession(window, live->id, prompt, editor::text());
        model.chatScroll = 0;
        return;
    }
    if (deliver(window, open, prompt, model.attachments, {})) clearDraft();
}

void reopenThread(HWND window) {
    changesFor.clear();  // The files changed under us.
    openThread(window, state.model.thread);
    requestChanges(window);
}

void checkForUpdate(HWND window) {
    if (state.model.updating) return;
    state.model.updating = true;
    state.model.updateNote = "Checking\xE2\x80\xA6";
    update::check(window);
}

void installUpdate(HWND window) {
    ui::Model& model = state.model;
    if (model.updating || model.updateVersion.empty()) return;
    if (!state.runs.empty()) {
        model.error = model.updateNote = "Wait for the replies to finish first.";
        return;
    }
    // A copy run from elsewhere can't be swapped by setup; its release page is the way.
    if (!update::installed())
        return openLink(window, "https://github.com/itarqos5/T3Code-Native/releases");
    model.updating = true;
    model.updateNote = "Downloading\xE2\x80\xA6";
    update::install(window, model.updateVersion, updateUrl, updateHash);
}

void onUpdate(HWND window, const Reply& reply) {
    ui::Model& model = state.model;
    const json::Value answer = json::parse(reply.body);
    const std::string& error = answer["error"].str();
    if (reply.tag == "install") {
        if (error.empty()) return;  // Setup is about to close this app.
        model.updating = false;
        model.error = model.updateNote = error;
    } else {
        model.updating = false;
        const std::string before = model.updateVersion;
        if (!error.empty()) {
            model.updateNote = error;
        } else if (answer["version"].str().empty()) {
            model.updateNote = "You have the latest version.";
        } else {
            model.updateNote.clear();
            model.updateVersion = answer["version"].str();
            updateUrl = answer["url"].str();
            updateHash = answer["sha256"].str();
            if (before != model.updateVersion)
                tell(window, "Update available", "Version " + model.updateVersion + " is ready to install.",
                     "update");
        }
    }
    redraw(window);
}

void onUpdateTimer(HWND window) {
    SetTimer(window, kUpdateTimer, 6 * 60 * 60 * 1000, nullptr);
    if (state.model.checkUpdates) checkForUpdate(window);
}

void openNotice(HWND window, const std::string& tag) {
    notify::raise(window);
    if (tag == "update") {
        run(window, Action::OpenSettings, 0);
        return run(window, Action::SettingsPage, ui::kSettingsPages - 1);  // About.
    }
    if (tag == "connect") return run(window, Action::OpenConnect, 0);
    const int index = threadOf(tag);
    if (index < 0) return;
    ui::Model& model = state.model;
    model.connect = false;
    model.hub = ui::Hub::None;
    model.screen = Screen::Main;
    run(window, Action::SelectThread, index);
}

void run(HWND window, ui::Action action, int arg) {
    ui::Model& model = state.model;
    const Screen screenBefore = model.screen;
    const bool darkBefore = ui::colors().dark;
    const SkColor accentBefore = ui::colors().accent;
    keepGhost();
    model.searching = false;  // Any choice closes the palette.
    if (action != Action::OpenMenu && action != Action::PickMenu) model.menu = ui::Menu::None;

    // Keys go to the window unless an action hands them back to the message box.
    SetFocus(window);
    act(window, action, arg);

    requestChanges(window);
    startTransition(screenBefore, darkBefore, accentBefore);
    // A new screen has different controls, so old hover and focus no longer apply.
    state.hovered = state.focused = -1;
    redraw(window);
    const bool typing = action == Action::SelectThread || action == Action::SelectProject ||
                        action == Action::NewThread || action == Action::Send ||
                        action == Action::Attach || action == Action::Voice ||
                        action == Action::PickMenu || action == Action::CloseMenu;
    if (typing && model.screen == Screen::Main) {
        UpdateWindow(window);  // Puts the message box back on screen first.
        editor::focus();
    }
}

void onConnect(HWND window, const Reply& reply) {
    state.askingConnect = false;
    if (reply.status != 200 || reply.body == state.connectReply) return;
    state.connectReply = reply.body;
    const json::Value answer = json::parse(reply.body);
    ui::Model& model = state.model;
    ui::Link& link = model.link;
    const std::vector<ui::Device> before = std::move(link.devices);
    const std::string asking = link.requests.empty() ? "" : link.requests.front().address;
    link = {};
    link.state = answer["state"].str();
    link.signInUrl = answer["authUrl"].str();
    if (link.state != "needs-login") model.linkCopied = false;
    if (link.state != "running" && link.state != "error") model.confirmSignOut = false;
    link.user = answer["user"].str();
    link.computer = answer["name"].str().substr(0, answer["name"].str().find('.'));
    if (link.computer.starts_with("t3native-")) link.computer.erase(0, 9);
    link.error = answer["error"].str();
    for (const json::Value& peer : answer["peers"].items) {
        // Only devices running T3 Code Native; t3net names them all this way.
        if (!peer["name"].str().starts_with("t3native-")) continue;
        ui::Device device{peer["name"].str().substr(9), peer["ip"].str(), peer["user"].str(),
                          peer["online"].boolean, {}};
        for (const ui::Device& old : before)
            if (old.address == device.address) device.answer = old.answer;
        link.devices.push_back(std::move(device));
    }
    const auto people = [&](const char* key, std::vector<ui::Person>& into) {
        for (const json::Value& p : answer[key].items)
            into.push_back({p["ip"].str(), p["computer"].str(), p["login"].str()});
    };
    people("requests", link.requests);
    people("allowed", link.allowed);
    if (!link.requests.empty() && link.requests.front().address != asking) {
        // A new question: close what is open, and let no half-typed Enter answer it.
        model.searching = false;
        model.menu = ui::Menu::None;
        SetFocus(window);
        FlashWindow(window, TRUE);
        tell(window, "T3 Connect", link.requests.front().computer + " wants to access this PC.", "connect");
    }
    state.hovered = state.focused = -1;
    redraw(window);
}

void onAsked(HWND window, const Reply& reply) {
    const std::string answer = json::parse(reply.body)["status"].str();
    for (ui::Device& device : state.model.link.devices)
        if (device.address == reply.tag) device.answer = answer.empty() ? "unreachable" : answer;
    redraw(window);
}

// Replies started here tell of themselves; this is for phones and terminals.
long long noticeAt = -1;
bool askingNotices = false;

void onNotices(HWND window, const Reply& reply) {
    askingNotices = false;
    if (reply.status != 200) return;
    const json::Value answer = json::parse(reply.body);
    noticeAt = answer["last"].integer();
    for (const json::Value& notice : answer["notices"].items) {
        if (notice["from"].str() == "app" || !state.model.notify ||
            GetForegroundWindow() == window)
            continue;
        tell(window, notice["title"].str(), notice["text"].str(),
             notice["source"].str() + notice["id"].str());
        if (state.model.flash) {
            FLASHWINFO flash{sizeof(flash), window, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0};
            FlashWindowEx(&flash);
        }
        if (state.model.sound) MessageBeep(MB_OK);
    }
}

void onReply(HWND window, const Reply& reply) {
    // T3 Connect's polling runs quietly beside everything else.
    if (reply.kind == Kind::Connect) return onConnect(window, reply);
    if (reply.kind == Kind::Asked) return onAsked(window, reply);
    if (reply.kind == Kind::Notices) return onNotices(window, reply);
    if (reply.kind == Kind::Update) return onUpdate(window, reply);
    ui::Model& model = state.model;
    const bool ok = reply.status == 200;
    const Screen before = model.screen;
    if (reply.kind == Kind::Imported) keepGhost();
    if (!ok) model.error = "Can't reach the backend on port 3091.";
    const bool streamed = reply.kind == Kind::Event || reply.kind == Kind::Heard;
    const json::Value answer = streamed ? json::Value() : json::parse(reply.body);
    switch (reply.kind) {
        case Kind::Accounts:
            onAccounts(window, reply);
            break;
        case Kind::Sources:
            model.sourcesLoading = false;
            model.sources.clear();
            for (const json::Value& s : answer["sources"].items) {
                const int projects = static_cast<int>(s["projects"].integer());
                const int threads = static_cast<int>(s["threads"].integer());
                model.sources.push_back({s["id"].str(), s["name"].str(), projects, threads,
                                         projects > 0 || threads > 0});
            }
            break;
        case Kind::Library:
            // Until a new thread has its real id, the list on screen holds its stand-in.
            if (ok) {
                setLibrary(window, answer);
                requestChanges(window);
            }
            break;
        case Kind::Imported:
            model.importing = false;
            if (ok) {
                setLibrary(window, answer);
                finishSetup();
                startTransition(before, ui::colors().dark, ui::colors().accent);
            }
            break;
        case Kind::Messages:
            if (model.thread < 0 || reply.tag != keyOf(model.threads[model.thread])) break;
            model.messagesLoading = false;
            setMessages(answer);
            if (answer["resume"].type == json::Value::Type::Object)
                resumable[reply.tag] = {std::max(0, ui::providerOf(answer["resume"]["provider"].str())),
                                        answer["resume"]["id"].str()};
            ++model.messagesVersion;
            model.openWork.clear();
            if (answer["partial"].truth())
                fetchMessages(window, model.threads[model.thread], Kind::Earlier);
            break;
        case Kind::Earlier: {  // The whole conversation, to put behind its end already shown.
            if (!ok || shownRun() || model.thread < 0 ||
                reply.tag != keyOf(model.threads[model.thread]))
                break;
            const int shown = static_cast<int>(model.messages.size());
            setMessages(answer);
            const int more = static_cast<int>(model.messages.size()) - shown;
            for (int& open : model.openWork) open += more;
            if (model.selectFrom.message >= 0) model.selectFrom.message += more;
            if (model.selectTo.message >= 0) model.selectTo.message += more;
            ++model.messagesVersion;
            break;
        }
        case Kind::LiveMessages:  // The same conversation, grown: keep the place and selection.
            state.readingLive = false;
            if (ok && model.thread >= 0 && reply.tag == keyOf(model.threads[model.thread]))
                setMessages(answer);
            break;
        case Kind::Ignore: break;
        case Kind::Turns: onTurns(reply); break;
        case Kind::TurnDiff: onTurnDiff(reply); break;
        case Kind::Rewound: onRewound(window, reply); break;
        case Kind::Complete: onComplete(window, reply); break;
        case Kind::Subagents: {
            state.askingAgents = false;
            if (!ok || model.thread < 0 || reply.tag != keyOf(model.threads[model.thread])) break;
            model.subagents.clear();
            for (const json::Value& a : answer["agents"].items) {
                model.subagents.push_back({a["call"].str(), a["type"].str(), a["about"].str(), a["report"].str(),
                                           a["running"].truth(), a["done"].truth(), a["since"].integer(),
                                           a["until"].integer(), static_cast<int>(a["steps"].integer())});
                for (const json::Value& step : a["recent"].items)
                    model.subagents.back().recent.push_back(step.str());
            }
            // The ones at work first, then the newest.
            std::stable_sort(model.subagents.begin(), model.subagents.end(),
                             [](const ui::Subagent& left, const ui::Subagent& right) {
                                 return left.running != right.running ? left.running : left.since > right.since;
                             });
            break;
        }
        case Kind::Live: {
            state.askingLive = false;
            if (!ok) break;
            std::vector<ui::Live> live;
            bool waits = false;  // Something is running, so its time has to move on screen.
            for (const json::Value& s : answer["sessions"].items) {
                live.push_back({s["id"].str(), s["name"].str(), s["cwd"].str(), s["status"].str(),
                                s["waitingFor"].str(), s["canType"].truth(), s["written"].integer()});
                for (const json::Value& p : s["pending"].items)
                    live.back().pending.push_back(
                        {p["what"].str(), p["since"].integer(), p["background"].truth()});
                waits |= !live.back().pending.empty();
            }
            bool same = live.size() == model.live.size();
            bool listed = same;
            for (size_t i = 0; same && i < live.size(); ++i) {
                listed &= live[i].id == model.live[i].id;
                same = live[i].id == model.live[i].id && live[i].status == model.live[i].status &&
                       live[i].written == model.live[i].written &&
                       live[i].pending.size() == model.live[i].pending.size();
            }
            if (!same) {
                model.live = std::move(live);
                if (!listed) mergeLive();
                redraw(window);
            } else if (waits && ui::liveShown(model)) {
                redraw(window);
            }
            followLive(window);
            flushQueue(window);
            break;
        }
        case Kind::Terminal: {
            state.readingScreen = false;
            const ui::Live* session = ui::liveShown(model);
            if (!ok || !session || session->id != reply.tag) break;
            if (readActivity(answer, session->status == "waiting", reply.tag)) redraw(window);
            break;
        }
        case Kind::Typed: {
            const std::string& why = answer["error"].str();
            if (reply.tag.starts_with("q:")) {
                const int number = std::atoi(reply.tag.c_str() + 2);
                const bool sent = ok && why.empty();
                if (sent)
                    std::erase_if(model.queued, [&](const ui::Queued& q) { return q.number == number; });
                for (ui::Queued& item : model.queued)
                    if (item.number == number) item.sending = false, item.paused = true;
                if (!sent) model.error = why.empty() ? "Couldn't send that." : why;
                redraw(window);
                break;
            }
            if (!ok || !why.empty()) model.error = why.empty() ? "Couldn't send that." : why;
            else if (editor::text() == reply.tag) clearDraft();
            redraw(window);
            break;
        }
        case Kind::Models:
            for (int p = ui::kCodex; p < ui::kProviderCount; ++p)
                for (const json::Value& m : answer[p == ui::kCodex ? "models" : kProviderIds[p]].items)
                    model.models[p].push_back({m["id"].str(), m["name"].str()});
            break;
        case Kind::Diagnostics:
            for (const json::Value& fact : answer["facts"].items)
                model.diagnostics.push_back({fact["name"].str(), fact["value"].str()});
            break;
        case Kind::Event:
            onEvent(window, reply);
            break;
        case Kind::Hub:
        case Kind::HubDone: onHubReply(window, reply); break;
        case Kind::Usage:
        case Kind::UsageLimits: onUsageReply(window, reply); break;
        case Kind::Git:
        case Kind::GitDone:
            onGitReply(reply);
            if (reply.kind == Kind::GitDone) refreshGit(window);
            break;
        case Kind::Changes:
            if (ok && reply.tag == changesFor && !model.branch.empty()) {
                model.added = static_cast<int>(answer["added"].integer());
                model.removed = static_cast<int>(answer["removed"].integer());
            }
            break;
        case Kind::Heard:
        case Kind::Silent:
            onVoice(reply);
            break;
        case Kind::Ended:
            if (Run* run = runWithId(reply.tag)) {  // Closed without "done".
                addToRun(*run, "error", "The reply was cut off.");
                finishRun(window, *run);
            }
            break;
    }
    redraw(window);
}

// Runs only while a sign-in is waiting on the browser.
void onLoginTimer(HWND window) {
    for (int i = 0; i < ui::kProviderCount; ++i) {
        ui::Account& account = state.model.accounts[i];
        if (account.status == ui::Status::SigningIn && GetTickCount64() > state.loginDeadline[i]) {
            account = {ui::Status::SignedOut, {}};
            state.model.error = "Sign-in timed out. Try again.";
            post((L"/providers/" + widen(kProviderIds[i]) + L"/cancel").c_str());
            redraw(window);
        }
    }
    stopWaiting(window);
    for (const ui::Account& account : state.model.accounts)
        if (account.status == ui::Status::SigningIn) return fetchAccounts(window);
}

void onConnectTimer(HWND window) {
    const ui::Link& link = state.model.link;
    // Off and out of sight, there is nothing to watch for.
    if (state.sawConnect && link.state == "off" && !state.model.connect) return;
    for (const ui::Device& device : link.devices)
        if (device.answer == "pending")
            fetch(window, Kind::Asked, L"POST", L"/connect/request", addressBody(device.address),
                  device.address);
    if (state.askingConnect) return;
    state.askingConnect = state.sawConnect = true;
    fetch(window, Kind::Connect, L"GET", L"/connect");
}

void onNoticeTimer(HWND window) {
    if (askingNotices) return;
    askingNotices = true;
    json::Value body = json::Value::object();
    body.set("after", noticeAt);
    fetch(window, Kind::Notices, L"POST", L"/watch", json::dump(body));
}

void onRunTimer(HWND window) {
    if (shownRun()) redraw(window);
}

void onDraftChanged(HWND window) {
    state.model.draft = editor::text();
    state.model.draftLines = editor::lines();
    updateSuggestions(window);
    redraw(window);
}

void onEscape(HWND window) {
    if (!state.model.link.requests.empty()) run(window, Action::ConnectDeny, 0);
    else if (!state.dictation.id.empty()) run(window, Action::Voice, 0);
    else if (state.model.menu != ui::Menu::None) run(window, Action::CloseMenu, 0);
    else if (state.model.screen == Screen::Settings) run(window, Action::CloseSettings, 0);
    else if (state.model.hub == ui::Hub::Usage) run(window, Action::UsageClose, 0);
    else if (shownRun() && !state.model.pageShown()) run(window, Action::Stop, 0);
    else SetFocus(window);
}

bool onShortcut(HWND window, WPARAM key) {
    const Screen screen = state.model.screen;
    if (screen != Screen::Main && screen != Screen::Settings) return false;
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    if (key == 'J') run(window, Action::ToggleTerminal, 0);
    else if (key == 'N') run(window, Action::NewThread, 0);
    else if (key == 'K') {
        run(window, Action::Palette, 0);
    } else if (key == 'B') run(window, shift ? Action::TogglePanel : Action::ToggleSidebar, 0);
    else if (key == 'L' && shift) run(window, Action::ToggleTheme, 0);
    else if (key == VK_OEM_COMMA) run(window, Action::OpenSettings, 0);
    else return false;
    return true;
}

// Typing into the search box.
void onSearchKey(HWND window, wchar_t c) {
    ui::Model& model = state.model;
    if (!model.searching) return;
    const auto lastWord = [&] {  // Ctrl+Backspace.
        while (!model.search.empty() && model.search.back() == ' ') model.search.pop_back();
        while (!model.search.empty() && model.search.back() != ' ') model.search.pop_back();
    };
    if (c == 1) {  // Ctrl+A
        model.searchAll = !model.search.empty();
        return redraw(window);
    }
    if (model.searchAll && (c >= 32 || c == L'\b' || c == 22)) {
        model.search.clear();
        model.searchAll = false;
        if (c == L'\b' || c == 127) c = 0;
    }
    if (c == 127) {
        lastWord();
    } else if (c == 22 && OpenClipboard(window)) {  // Ctrl+V
        if (const HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
            std::wstring pasted = static_cast<const wchar_t*>(GlobalLock(data));
            GlobalUnlock(data);
            pasted = pasted.substr(0, pasted.find_first_of(L"\r\n"));
            model.search = (model.search + narrow(pasted.c_str())).substr(0, 260);
        }
        CloseClipboard();
    }
    if (c == 127 || c == 22) {
        model.paletteIndex = 0;
        if (model.addingFolder) listFolders();
        return redraw(window);
    }
    static wchar_t high = 0;
    if (c < 32 && c != L'\b') {
        return;
    } else if (c == L'\b') {
        while (!model.search.empty() && (model.search.back() & 0xC0) == 0x80) model.search.pop_back();
        if (!model.search.empty()) model.search.pop_back();
    } else if (IS_HIGH_SURROGATE(c)) {
        high = c;
        return;
    } else if (c >= 32 && model.search.size() < 260) {
        const wchar_t units[] = {IS_LOW_SURROGATE(c) ? high : c, IS_LOW_SURROGATE(c) ? c : L'\0', L'\0'};
        model.search += narrow(units);
    }
    model.paletteIndex = 0;
    if (model.addingFolder) listFolders();
    redraw(window);
}

bool onPaletteKey(HWND window, WPARAM key) {
    ui::Model& model = state.model;
    const std::vector<ui::PaletteItem> items = ui::paletteItems(model);
    const int count = static_cast<int>(items.size());
    if (key == VK_ESCAPE) {
        run(window, Action::ClosePalette, 0);
    } else if (key == VK_DOWN || key == VK_UP) {
        if (count) model.paletteIndex = (model.paletteIndex + (key == VK_DOWN ? 1 : count - 1)) % count;
        redraw(window);
    } else if (key == VK_RETURN) {
        if (model.paletteIndex < count)
            run(window, items[model.paletteIndex].action, items[model.paletteIndex].arg);
    } else {
        return false;
    }
    return true;
}

// Reads what the open conversation's subagents are doing, while any might still change.
void followSubagents(HWND window) {
    ui::Model& model = state.model;
    if (state.askingAgents || model.thread < 0) return;
    const ui::Thread& thread = model.threads[model.thread];
    if (ui::providerOf(thread.source) != ui::kClaude || thread.id.starts_with("new-")) return;
    static std::string askedFor;
    static ULONGLONG asked = 0;
    const bool busy = model.runningHere || ui::liveShown(model) ||
                      std::any_of(model.subagents.begin(), model.subagents.end(),
                                  [](const ui::Subagent& one) { return one.running; });
    if (!state.agentsStale && askedFor == keyOf(thread) && !busy && GetTickCount64() - asked < 15000) return;
    askedFor = keyOf(thread);
    asked = GetTickCount64();
    state.agentsStale = false;
    state.askingAgents = true;
    json::Value body = json::Value::object();
    body.set("id", thread.id);
    fetch(window, Kind::Subagents, L"POST", L"/agents", json::dump(body), keyOf(thread));
}

void onLiveTimer(HWND window) {
    if (!IsIconic(window) && state.model.screen == Screen::Main) followSubagents(window);
    if (state.askingLive || IsIconic(window) || state.model.screen != Screen::Main) return;
    state.askingLive = true;
    fetch(window, Kind::Live, L"GET", L"/live");
}

bool copySelection(HWND window) {
    const std::string text = ui::selectedText(state.model);
    if (text.empty()) return false;
    copyText(window, text);
    return true;
}

bool pasteFiles(HWND window) {
    ui::Model& model = state.model;
    if (model.screen != Screen::Main || model.pageShown() || !attach::clipboardHasFiles()) return false;
    for (std::string& path : attach::fromClipboard(window, dataFolder()))
        if (model.attachments.size() < 20) model.attachments.push_back(std::move(path));
    redraw(window);
    return true;
}

void dropFiles(HWND window, HDROP drop) {
    std::vector<fs::path> files;
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count && i < 20; ++i) {
        wchar_t path[MAX_PATH];
        if (DragQueryFileW(drop, i, path, MAX_PATH)) files.emplace_back(path);
    }
    DragFinish(drop);
    if (state.model.screen != Screen::Main || state.model.pageShown()) return;
    addFiles(files);
    redraw(window);
}

void onScreenTimer(HWND window) {
    const ui::Live* session = ui::liveShown(state.model);
    if (!session || !session->canType || session->status == "idle" || state.readingScreen ||
        IsIconic(window) || state.model.screen != Screen::Main)
        return;
    state.readingScreen = true;
    json::Value body = json::Value::object();
    body.set("id", session->id);
    fetch(window, Kind::Terminal, L"POST", L"/live/screen", json::dump(body), session->id);
}

void selectAllChat(HWND window) {
    if (state.model.messages.empty()) return;
    state.model.selectFrom = {0, 0, 0};
    state.model.selectTo = {static_cast<int>(state.model.messages.size()) - 1, INT_MAX, INT_MAX};
    redraw(window);
}

void keepSettings() { saveSettings(); }

void warmVoice() {
    static ULONGLONG asked = 0;
    const ULONGLONG now = GetTickCount64();
    if (!state.dictation.id.empty() || ui::composerProvider(state.model) != ui::kClaude ||
        (asked && now - asked < 20000))
        return;
    asked = now;
    post(L"/voice/warm");
}

}  // namespace app
