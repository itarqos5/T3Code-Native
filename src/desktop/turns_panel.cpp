// What the app does about single replies: their checkpoints, allowing Claude's tools, and the
// @, $ and / menus of the message box.

#include <algorithm>
#include <sstream>

#include "app.h"
#include "draw.h"
#include "editor.h"
#include "notify.h"

namespace app {
namespace {

using ui::kProviderIds;

struct Completions {
    std::vector<std::string> files;
    std::vector<ui::Command> commands;
    ULONGLONG asked = 0;
    bool loaded = false;
};
std::map<std::string, Completions> completions;  // By project and agent.
std::set<std::string> alwaysAllowed;            // A thread and a tool.
std::string dismissed;                          // The word whose menu Escape closed.

struct AppCommand {
    const char* name;
    const char* about;
    ui::Action action;
    int arg;
};
const AppCommand kAppCommands[] = {
    {"model", "Choose the model", ui::Action::OpenMenu, static_cast<int>(ui::Menu::Model)},
    {"new", "Start a new thread", ui::Action::NewThread, 0},
    {"diff", "Show the changes", ui::Action::ToggleDiff, 0},
    {"terminal", "Open or close the terminal", ui::Action::ToggleTerminal, 0},
    {"browser", "Open or close the browser", ui::Action::ToggleBrowser, 0},
    {"usage", "See what you have used", ui::Action::OpenUsage, 0},
    {"settings", "Open settings", ui::Action::OpenSettings, 0},
};

std::string threadKey(const ui::Thread& thread) { return thread.source + thread.id; }

const ui::Thread* openedThread() {
    const ui::Model& model = state.model;
    if (model.thread < 0 || model.newThread) return nullptr;
    const ui::Thread& thread = model.threads[model.thread];
    return thread.id.starts_with("new-") ? nullptr : &thread;
}

json::Value threadBody(const ui::Thread& thread) {
    json::Value body = json::Value::object();
    body.set("source", thread.source).set("id", thread.id);
    return body;
}

std::string folder() {
    const ui::Model& model = state.model;
    if (const ui::Thread* thread = openedThread(); thread && !thread->project.empty())
        return thread->project;
    const int index = ui::shownProject(model);
    return index < 0 ? std::string() : model.projects[index].path;
}

std::string lower(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c += 32;
    return text;
}

// 0 for the best: the name starts with what was typed. -1 when it isn't in there at all.
int rank(const std::string& path, const std::string& typed) {
    const std::string all = lower(path);
    const std::string name = all.substr(all.find_last_of('/') + 1);
    if (name.starts_with(typed)) return 0;
    if (name.find(typed) != std::string::npos) return 1;
    return all.find(typed) != std::string::npos ? 2 : -1;
}

void answer(HWND window, const Run& run, const std::string& id, bool allow) {
    json::Value body = json::Value::object();
    body.set("run", run.id).set("id", id).set("allow", allow);
    fetch(window, Kind::Ignore, L"POST", L"/answer", json::dump(body));
}

void closeSuggestions() {
    state.model.suggestions.clear();
    state.model.suggesting = 0;
    state.model.suggestionsLoading = false;
}

}  // namespace

// ---- Approvals ----

void onAsk(HWND window, Run& run, const json::Value& event) {
    const std::string& tool = event["tool"].str();
    if (alwaysAllowed.contains(run.key + "\n" + tool))
        return answer(window, run, event["id"].str(), true);
    run.asks.push_back({event["id"].str(), tool, event["detail"].str()});
    if (GetForegroundWindow() != window && state.model.notify) {
        const bool plan = tool == "ExitPlanMode";
        notify::show(window, plan ? "Claude has a plan" : "Claude needs your approval",
                     plan ? "Start building it, or say what to change." : tool + ": " + event["detail"].str(),
                     run.key);
    }
    if (GetForegroundWindow() != window && state.model.flash) {
        FLASHWINFO flash{sizeof(flash), window, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0};
        FlashWindowEx(&flash);
    }
}

// ---- Checkpoints ----

void fetchTurns(HWND window) {
    if (const ui::Thread* thread = openedThread())
        fetch(window, Kind::Turns, L"POST", L"/turns", json::dump(threadBody(*thread)), threadKey(*thread));
}

void onTurns(const Reply& reply) {
    ui::Model& model = state.model;
    const ui::Thread* thread = openedThread();
    if (!thread || reply.tag != threadKey(*thread) || reply.status != 200) return;
    const json::Value answer = json::parse(reply.body);
    model.turns.clear();
    for (const json::Value& t : answer["turns"].items)
        model.turns.push_back({t["at"].integer(), static_cast<int>(t["files"].integer()),
                               static_cast<int>(t["added"].integer()),
                               static_cast<int>(t["removed"].integer()), t["cut"].truth()});
    ++model.messagesVersion;
}

void onTurnDiff(const Reply& reply) {
    ui::Model& model = state.model;
    if (reply.tag != std::to_string(model.turnAt)) return;  // Another one is shown by now.
    model.turnLoading = false;
    const json::Value answer = json::parse(reply.body);
    model.turnFiles.clear();
    for (const json::Value& entry : answer["files"].items) {
        ui::GitFile file;
        file.path = entry["path"].str();
        file.code = entry["code"].str();
        file.added = static_cast<int>(entry["added"].integer());
        file.removed = static_cast<int>(entry["removed"].integer());
        std::istringstream rows(entry["diff"].str());
        for (std::string row; std::getline(rows, row) && file.diff.size() < 3000;) {
            if (!row.empty() && row.back() == '\r') row.pop_back();
            file.diff.push_back(std::move(row));
        }
        file.open = file.diff.size() <= 200;
        model.turnFiles.push_back(std::move(file));
    }
}

void onRewound(HWND window, const Reply& reply) {
    ui::Model& model = state.model;
    const ui::Thread* thread = openedThread();
    const json::Value answer = json::parse(reply.body);
    if (!thread || reply.tag != threadKey(*thread)) return;
    if (reply.status != 200 || !answer["ok"].truth()) {
        model.error = reply.status == 200 ? answer["output"].str() : "Couldn't reach the backend.";
        return;
    }
    const std::string prompt = std::move(state.rewinding);
    reopenThread(window);  // It is shorter now.
    editor::set(prompt);               // Ready to be changed and sent again.
    editor::focus();
    model.notice = answer["output"].str();
    if (model.pane == ui::Pane::Diff) refreshGit(window);
}

// ---- The @, $ and / menus ----

void updateSuggestions(HWND window) {
    ui::Model& model = state.model;
    std::string word;
    const char kind = model.editorShown ? editor::token(word) : 0;
    if (!kind || word == dismissed) return closeSuggestions();
    dismissed.clear();
    const std::string project = folder();
    if (project.empty()) return closeSuggestions();
    const std::string provider = kProviderIds[ui::composerProvider(model)];
    const std::string key = project + "\n" + provider;
    Completions& known = completions[key];
    // Read again after half a minute, for new files.
    if (!known.asked || GetTickCount64() - known.asked > 30000) {
        known.asked = GetTickCount64();
        json::Value body = json::Value::object();
        body.set("path", project).set("provider", provider);
        fetch(window, Kind::Complete, L"POST", L"/complete", json::dump(body), key);
    }

    const std::string typed = lower(word.substr(1));
    std::vector<std::pair<int, ui::Suggestion>> found;
    if (kind == '@') {
        for (const std::string& path : known.files) {
            const int at = rank(path, typed);
            if (at < 0) continue;
            const size_t slash = path.find_last_of('/');
            found.push_back({at * 1000 + static_cast<int>(std::min<size_t>(path.size(), 999)),
                             {path.substr(slash + 1), slash == std::string::npos ? "" : path.substr(0, slash),
                              "@" + path + " "}});
        }
    } else {
        if (kind == '/') {
            for (int i = 0; i < static_cast<int>(std::size(kAppCommands)); ++i) {
                const AppCommand& c = kAppCommands[i];
                if (std::string(c.name).starts_with(typed))
                    found.push_back({0, {std::string("/") + c.name, c.about, "", i}});
            }
        }
        for (const ui::Command& c : known.commands) {
            if (kind == '$' && !c.skill) continue;
            const std::string name = lower(c.name);
            const size_t at = name.find(typed);
            if (at == std::string::npos) continue;
            const std::string shown = kind + c.name;
            found.push_back({at == 0 ? (c.skill ? 2 : 1) : 3, {shown, c.about, shown + " "}});
        }
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });

    const std::string before = model.suggestions.empty() ? "" : model.suggestions[model.suggestion].label;
    model.suggestions.clear();
    for (auto& one : found) {
        model.suggestions.push_back(std::move(one.second));
        if (model.suggestions.size() == 50) break;
    }
    model.suggesting = kind;
    model.suggestionsLoading = !known.loaded;
    model.suggestion = 0;
    for (size_t i = 0; i < model.suggestions.size(); ++i)
        if (model.suggestions[i].label == before) model.suggestion = static_cast<int>(i);
}

void onComplete(HWND window, const Reply& reply) {
    Completions& known = completions[reply.tag];
    known.loaded = true;
    if (reply.status != 200) return;
    const json::Value answer = json::parse(reply.body);
    known.files.clear();
    for (const json::Value& file : answer["files"].items) known.files.push_back(file.str());
    known.commands.clear();
    for (const json::Value& c : answer["commands"].items)
        known.commands.push_back({c["name"].str(), c["about"].str(), c["skill"].truth()});
    if (state.model.suggesting) updateSuggestions(window);
}

void pickSuggestion(HWND window, int index) {
    ui::Model& model = state.model;
    if (index < 0 || index >= static_cast<int>(model.suggestions.size())) return;
    const ui::Suggestion picked = model.suggestions[index];
    closeSuggestions();
    editor::replaceToken(picked.insert);
    editor::focus();
    if (picked.app >= 0) run(window, kAppCommands[picked.app].action, kAppCommands[picked.app].arg);
}

bool suggestionKey(HWND window, WPARAM key) {
    ui::Model& model = state.model;
    if (!model.suggesting) return false;
    const int count = static_cast<int>(model.suggestions.size());
    if (key == VK_ESCAPE) {
        editor::token(dismissed);
        closeSuggestions();
    } else if (!count) {
        return false;
    } else if (key == VK_UP || key == VK_DOWN) {
        model.suggestion = (model.suggestion + (key == VK_UP ? count - 1 : 1)) % count;
    } else if (key == VK_RETURN || key == VK_TAB) {
        pickSuggestion(window, model.suggestion);
    } else {
        return false;
    }
    redraw(window);
    return true;
}

// Claude runs a skill as /name, so a message that begins with $name is sent that way.
std::string asSent(const std::string& prompt) {
    const ui::Model& model = state.model;
    if (!prompt.starts_with("$") || ui::composerProvider(model) != ui::kClaude) return prompt;
    const std::string name = prompt.substr(1, prompt.find_first_of(" \n") - 1);
    for (const auto& [key, known] : completions)
        for (const ui::Command& c : known.commands)
            if (c.skill && c.name == name) return "/" + prompt.substr(1);
    return prompt;
}

bool turnAction(HWND window, ui::Action action, int arg) {
    ui::Model& model = state.model;
    const bool turn = arg >= 0 && arg < static_cast<int>(model.turns.size());
    if (action != ui::Action::Rewind) model.confirmRewind = 0;
    switch (action) {
        case ui::Action::ViewTurn: {
            const ui::Thread* thread = openedThread();
            if (!thread || !turn) break;
            model.turnAt = model.turns[arg].at;
            model.turnFiles.clear();
            model.turnLoading = true;
            model.pane = ui::Pane::Diff;
            model.paneScroll = 0;
            json::Value body = threadBody(*thread);
            body.set("at", model.turnAt);
            fetch(window, Kind::TurnDiff, L"POST", L"/turns/diff", json::dump(body),
                  std::to_string(model.turnAt));
            break;
        }
        case ui::Action::AllChanges:
            model.turnAt = 0;
            model.paneScroll = 0;
            refreshGit(window);
            break;
        case ui::Action::Rewind: {
            const ui::Thread* thread = openedThread();
            if (!thread || !turn) break;
            // Rewinding puts the whole folder back, so nothing may be working in it.
            if (std::any_of(state.runs.begin(), state.runs.end(), [&](const auto& run) {
                    return run->project == thread->project;
                })) {
                model.error = "Wait for the replies in this project to finish first.";
                break;
            }
            const long long at = model.turns[arg].at;
            if (model.confirmRewind != at) {  // Asked twice.
                model.confirmRewind = at;
                break;
            }
            model.confirmRewind = 0;
            state.rewinding.clear();
            for (const ui::Message& message : model.messages)
                if (message.role == ui::Role::User && message.at >= at - 10000) {
                    state.rewinding = ui::splitAttachments(message.text).first;
                    break;
                }
            json::Value body = threadBody(*thread);
            body.set("at", at);
            fetch(window, Kind::Rewound, L"POST", L"/turns/rewind", json::dump(body), threadKey(*thread));
            break;
        }
        case ui::Action::AskAllow:
        case ui::Action::AskAlways:
        case ui::Action::AskDeny: {
            Run* run = shownRun();
            if (!run || run->asks.empty()) break;
            const ui::Ask asked = run->asks.front();
            run->asks.erase(run->asks.begin());
            const bool allow = action != ui::Action::AskDeny;
            answer(window, *run, asked.id, allow);
            if (allow && asked.tool == "ExitPlanMode") {
                model.plan = false;
                keepSettings();
            }
            if (action != ui::Action::AskAlways) break;
            alwaysAllowed.insert(run->key + "\n" + asked.tool);
            std::erase_if(run->asks, [&](const ui::Ask& other) {
                if (other.tool != asked.tool) return false;
                answer(window, *run, other.id, true);
                return true;
            });
            break;
        }
        case ui::Action::TogglePlan:
            model.plan = !model.plan;
            if (!model.plan) model.planReady.clear();
            keepSettings();
            break;
        case ui::Action::PlanKeep:
            if (const ui::Thread* thread = openedThread()) model.planReady.erase(threadKey(*thread));
            editor::focus();
            break;
        case ui::Action::PlanBuild:
            model.plan = false;
            if (const ui::Thread* thread = openedThread()) model.planReady.erase(threadKey(*thread));
            keepSettings();
            {  // Anything already typed goes along with it.
                const std::string typed = editor::text();
                editor::set(typed.empty() ? "Implement the plan." : "Implement the plan.\n\n" + typed);
            }
            sendMessage(window);
            break;
        case ui::Action::PickSuggestion: pickSuggestion(window, arg); break;
        default: return false;
    }
    return true;
}

}  // namespace app
