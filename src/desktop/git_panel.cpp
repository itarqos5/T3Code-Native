// What the diff pane does: reading Git through the backend, and the actions on it.

#include <algorithm>
#include <sstream>

#include "app.h"

namespace app {
namespace {

std::string folder() {
    const int index = ui::shownProject(state.model);
    return index < 0 ? std::string() : state.model.projects[index].path;
}

void send(HWND window, json::Value body, const std::string& busy) {
    ui::Git& git = state.model.git;
    if (!git.busy.empty()) return;  // One thing at a time.
    git.busy = busy;
    git.message.clear();
    body.set("path", git.folder);
    fetch(window, Kind::GitDone, L"POST", L"/git/do", json::dump(body), git.folder);
}

json::Value op(const char* name) { return json::Value::object().set("op", name); }

}  // namespace

void refreshGit(HWND window) {
    ui::Git& git = state.model.git;
    const std::string path = folder();
    if (path != git.folder) {
        git = ui::Git{.folder = path, .version = git.version + 1};
        state.model.paneScroll = 0;
    }
    if (path.empty()) return;
    json::Value body = json::Value::object();
    body.set("path", path);
    fetch(window, Kind::Git, L"POST", L"/git/status", json::dump(body), path);
}

void toggleDiff(HWND window) {
    ui::Model& model = state.model;
    model.pane = model.pane == ui::Pane::Diff ? ui::Pane::None : ui::Pane::Diff;
    if (model.pane == ui::Pane::Diff) refreshGit(window);
}

void onGitReply(const Reply& reply) {
    ui::Git& git = state.model.git;
    if (reply.tag != git.folder) return;  // Another project is shown by now.
    const json::Value answer = json::parse(reply.body);
    if (reply.kind == Kind::GitDone) {
        const bool committed = git.busy == "Committing";
        git.busy.clear();
        git.failed = reply.status != 200 || !answer["ok"].truth();
        git.message = reply.status == 200 ? answer["output"].str() : "Couldn't reach the backend.";
        if (committed && !git.failed) state.model.boxes[static_cast<int>(ui::Field::Commit)] = {};
        return;
    }
    if (reply.status != 200) return;
    std::map<std::string, bool> open;
    for (const ui::GitFile& file : git.files) open[file.path] = file.open;
    git.loaded = true;
    git.repo = answer["repo"].truth();
    git.truncated = answer["truncated"].truth();
    git.branch = answer["branch"].str();
    git.upstream = answer["upstream"].str();
    git.ahead = static_cast<int>(answer["ahead"].integer());
    git.behind = static_cast<int>(answer["behind"].integer());
    git.branches.clear();
    for (const json::Value& name : answer["branches"].items) git.branches.push_back(name.str());
    git.files.clear();
    int added = 0, removed = 0;
    for (const json::Value& entry : answer["files"].items) {
        ui::GitFile file;
        file.path = entry["path"].str();
        file.code = entry["code"].str();
        file.staged = entry["staged"].truth();
        file.unstaged = entry["unstaged"].truth();
        file.added = static_cast<int>(entry["added"].integer());
        file.removed = static_cast<int>(entry["removed"].integer());
        std::istringstream rows(entry["diff"].str());
        for (std::string row; std::getline(rows, row) && file.diff.size() < 3000;) {
            if (!row.empty() && row.back() == '\r') row.pop_back();
            file.diff.push_back(std::move(row));
        }
        const auto known = open.find(file.path);
        // Small changes start unfolded.
        file.open = known != open.end() ? known->second : file.diff.size() <= 200;
        added += file.added;
        removed += file.removed;
        git.files.push_back(std::move(file));
    }
    ++git.version;
    if (git.repo) {  // The card and header counts follow.
        state.model.branch = git.branch;
        state.model.added = added;
        state.model.removed = removed;
    }
}

bool gitAction(HWND window, ui::Action action, int arg) {
    ui::Model& model = state.model;
    ui::Git& git = model.git;
    const bool known = arg >= 0 && arg < static_cast<int>(git.files.size());
    switch (action) {
        case ui::Action::ToggleDiff: toggleDiff(window); break;
        case ui::Action::ClosePane: model.pane = ui::Pane::None; break;
        case ui::Action::GitRefresh: refreshGit(window); break;
        case ui::Action::GitOpenFile:
            if (model.turnAt) {
                if (arg >= 0 && arg < static_cast<int>(model.turnFiles.size()))
                    model.turnFiles[arg].open = !model.turnFiles[arg].open;
            } else if (known) {
                git.files[arg].open = !git.files[arg].open;
            }
            break;
        case ui::Action::GitStage:
            if (known) {
                const ui::GitFile& file = git.files[arg];
                json::Value body = op(file.staged && !file.unstaged ? "unstage" : "stage");
                body.set("file", file.path);
                send(window, body, "Staging");
            }
            break;
        case ui::Action::GitCommit: {
            const std::string& message = model.boxes[static_cast<int>(ui::Field::Commit)].text;
            if (git.files.empty()) break;
            if (message.empty()) {
                git.failed = true;
                git.message = "Write what changed first.";
                model.field = ui::Field::Commit;
                break;
            }
            json::Value body = op("commit");
            body.set("message", message);
            send(window, body, "Committing");
            break;
        }
        case ui::Action::GitPull: send(window, op("pull"), "Pulling"); break;
        case ui::Action::GitPush: send(window, op("push"), "Pushing"); break;
        default: return false;
    }
    return true;
}

void pickBranch(HWND window, int index) {
    ui::Model& model = state.model;
    ui::Git& git = model.git;
    if (index == static_cast<int>(git.branches.size())) {  // "New branch".
        model.field = ui::Field::Branch;
        model.boxes[static_cast<int>(ui::Field::Branch)] = {};
        SetFocus(window);
    } else if (index >= 0 && index < static_cast<int>(git.branches.size()) &&
               git.branches[index] != git.branch) {
        json::Value body = op("checkout");
        body.set("name", git.branches[index]);
        send(window, body, "Switching");
    }
}

void submitBranch(HWND window) {
    ui::Model& model = state.model;
    const std::string name = model.boxes[static_cast<int>(ui::Field::Branch)].text;
    model.field = ui::Field::None;
    if (name.empty()) return;
    json::Value body = op("branch");
    body.set("name", name);
    send(window, body, "Creating the branch");
}

}  // namespace app
