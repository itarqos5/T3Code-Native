#include "github.h"

#include <windows.h>

#include <algorithm>
#include <set>
#include <thread>
#include <vector>

#include "library.h"
#include "process.h"

namespace github {
namespace {

using json::Value;

constexpr size_t kRepos = 24;

void quietly() {
    static const bool done = [] {
        SetEnvironmentVariableW(L"GH_PROMPT_DISABLED", L"1");
        SetEnvironmentVariableW(L"GH_NO_UPDATE_NOTIFIER", L"1");
        SetEnvironmentVariableW(L"GIT_TERMINAL_PROMPT", L"0");
        return true;
    }();
    (void)done;
}

// "owner/name" when the folder's origin is on GitHub.
std::string repoOf(const std::wstring& git, const std::string& path) {
    if (path.find('"') != std::string::npos || !library::knownProject(path)) return {};
    std::wstring folder = process::widen(path);
    while (folder.ends_with(L'\\')) folder.pop_back();
    const auto url = process::run(git, L"-C \"" + folder + L"\" remote get-url origin");
    if (!url || url->exitCode != 0) return {};
    std::string out = url->output.substr(0, url->output.find_first_of("\r\n"));
    const size_t host = out.find("github.com");
    if (host == std::string::npos || host + 11 >= out.size()) return {};
    out = out.substr(host + 11);  // After "github.com/" or "github.com:".
    while (out.ends_with('/')) out.pop_back();
    if (out.ends_with(".git")) out.resize(out.size() - 4);
    // It goes on a command line, so only the characters GitHub allows.
    const bool plain = std::all_of(out.begin(), out.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '/';
    });
    return plain && std::count(out.begin(), out.end(), '/') == 1 && out.front() != '-' ? out : "";
}

}  // namespace

Value list(const Value& input) {
    quietly();
    const std::wstring gh = process::find(L"gh");
    const std::wstring git = process::find(L"git");
    Value result = Value::object();
    if (gh.empty() || git.empty())
        return result.set("error", gh.empty() ? "Install the GitHub CLI (gh) and run gh auth login."
                                              : "Git is not installed.");
    const bool issues = input["kind"].str() == "issue";
    const std::string state = input["state"].str();
    const std::wstring wanted = state == "closed" ? L"closed" : state == "all" ? L"all" : L"open";

    struct Repo {
        std::string name, path;
        std::string output;
        bool ok = false;
    };
    std::vector<Repo> repos;
    std::set<std::string> seen;
    for (const Value& entry : input["paths"].items) {
        const std::string name = repoOf(git, entry.str());
        if (!name.empty() && repos.size() < kRepos && seen.insert(name).second)
            repos.push_back({name, entry.str(), {}, false});
    }
    // Each repository is its own request to GitHub, so they are asked together.
    std::vector<std::thread> workers;
    for (Repo& repo : repos)
        workers.emplace_back([&repo, &gh, issues, &wanted] {
            const std::wstring fields = issues ? L"number,title,author,updatedAt,url,state"
                                               : L"number,title,author,updatedAt,url,state,isDraft,headRefName";
            const auto answer = process::run(
                gh, std::wstring(issues ? L"issue" : L"pr") + L" list --repo " +
                        process::widen(repo.name) + L" --state " + wanted + L" --limit 30 --json " + fields,
                30000);
            if (!answer) return;
            repo.ok = answer->exitCode == 0;
            repo.output = answer->output;
        });
    for (std::thread& worker : workers) worker.join();

    std::vector<Value> found;
    std::string error;
    for (const Repo& repo : repos) {
        if (!repo.ok) {
            // A repository with issues switched off is not worth reporting.
            if (repo.output.find("disabled issues") == std::string::npos && error.empty())
                error = repo.name + ": " + repo.output.substr(0, repo.output.find('\n'));
            continue;
        }
        const Value parsed = json::parse(repo.output);
        for (const Value& item : parsed.items)
            found.push_back(Value::object()
                                .set("repo", repo.name)
                                .set("path", repo.path)
                                .set("number", item["number"].integer())
                                .set("title", item["title"].str())
                                .set("author", item["author"]["login"].str())
                                .set("updated", item["updatedAt"].str())
                                .set("url", item["url"].str())
                                .set("state", item["state"].str())
                                .set("draft", item["isDraft"].truth())
                                .set("branch", item["headRefName"].str()));
    }
    // ISO dates sort as text: newest first.
    std::sort(found.begin(), found.end(),
              [](const Value& a, const Value& b) { return a["updated"].str() > b["updated"].str(); });
    Value items = Value::array();
    for (Value& item : found) items.add(std::move(item));
    return result.set("items", items).set("repos", static_cast<long long>(repos.size())).set("error", error);
}

Value checkout(const Value& input) {
    quietly();
    const std::wstring gh = process::find(L"gh");
    const std::string path = input["path"].str();
    const long long number = input["number"].integer();
    if (gh.empty() || number <= 0 || !library::knownProject(path))
        return Value::object().set("ok", false).set("output", "Can't check that out.");
    const auto answer = process::run(gh, L"pr checkout " + std::to_wstring(number), 120000,
                                     process::widen(path));
    if (!answer) return Value::object().set("ok", false).set("output", "GitHub did not answer in time.");
    return Value::object().set("ok", answer->exitCode == 0).set("output", answer->output.substr(0, 600));
}

}  // namespace github
