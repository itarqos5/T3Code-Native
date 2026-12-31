#include "git.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "library.h"
#include "process.h"

namespace git {
namespace {

using json::Value;

constexpr size_t kFiles = 300;          // More changed files than this are left out.
constexpr size_t kFileDiff = 120000;    // Bytes of one file's diff that are sent.
constexpr size_t kAllDiffs = 900000;    // ... and of all of them together.
constexpr DWORD kNetworkTimeout = 120000;

// Quotes one argument the way Windows programs take them apart again.
std::wstring quote(const std::string& argument) {
    const std::wstring in = process::widen(argument);
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : in) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

struct Repo {
    std::wstring program, lead;  // git, and what goes before every command.

    std::optional<process::Result> run(const std::wstring& arguments, DWORD timeout = 20000) const {
        return process::run(program, lead + arguments, timeout);
    }
    std::string out(const std::wstring& arguments) const {
        const auto result = run(arguments);
        return result && result->exitCode == 0 ? result->output : std::string();
    }
};

std::optional<Repo> open(const std::string& path) {
    static const bool quiet = [] {
        // A password prompt on a hidden console would wait forever; a credential window still shows.
        SetEnvironmentVariableW(L"GIT_TERMINAL_PROMPT", L"0");
        SetEnvironmentVariableW(L"GIT_EDITOR", L"true");
        return true;
    }();
    (void)quiet;
    const std::wstring program = process::find(L"git");
    if (program.empty() || !library::knownProject(path)) return std::nullopt;
    std::string folder = path;
    while (folder.ends_with('\\')) folder.pop_back();
    // A repository's own settings must not get to run programs just because we look at it.
    return Repo{program, L"-c core.fsmonitor=false -c core.quotePath=false -C " + quote(folder) + L" "};
}

std::vector<std::string> split(const std::string& text, char at) {
    std::vector<std::string> parts;
    std::string part;
    for (const char c : text) {
        if (c != at) part += c;
        else if (!part.empty()) parts.push_back(std::move(part)), part.clear();
    }
    if (!part.empty()) parts.push_back(std::move(part));
    return parts;
}

// The diff of everything since the last commit, cut into one piece per file.
std::map<std::string, std::string> diffs(const Repo& repo, bool born) {
    // Before the first commit there is nothing to compare with, so compare with an empty tree.
    const std::wstring base = born ? L"HEAD" : L"4b825dc642cb6eb9a060e54bf8d69288fbee4904";
    const std::string all = repo.out(
        L"diff --no-color --no-ext-diff --no-textconv --no-renames --src-prefix=a/ --dst-prefix=b/ " +
        base);
    std::map<std::string, std::string> out;
    const std::string mark = "diff --git ";
    for (size_t at = all.starts_with(mark) ? 0 : std::string::npos; at != std::string::npos;) {
        size_t next = all.find("\n" + mark, at);
        const std::string piece = all.substr(at, next == std::string::npos ? next : next - at);
        at = next == std::string::npos ? next : next + 1;
        // "diff --git a/name b/name": the same name twice.
        std::string head = piece.substr(mark.size(), piece.find('\n') - mark.size());
        if (head.size() < 5) continue;
        const std::string name = head.substr(2, (head.size() - 5) / 2);
        const size_t hunk = piece.find("\n@@");
        out[name] = hunk != std::string::npos ? piece.substr(hunk + 1)
                    : piece.find("Binary files") != std::string::npos ? "Binary file" : "";
    }
    return out;
}

// A file git doesn't know yet, shown as all new lines.
std::string newFile(const std::string& folder, const std::string& name) {
    const std::filesystem::path path =
        std::filesystem::path(process::widen(folder)) / process::widen(name);
    std::error_code ignored;
    if (!std::filesystem::is_regular_file(path, ignored)) return {};
    std::ifstream file(path, std::ios::binary);
    std::string bytes(kFileDiff, '\0');
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<size_t>(file.gcount()));
    if (bytes.find('\0') != std::string::npos) return "Binary file";
    std::string out = "@@ -0,0 +1 @@\n";
    std::istringstream rows(bytes);
    for (std::string row; std::getline(rows, row);) out += "+" + row + "\n";
    return out;
}

Value answer(bool ok, std::string output) {
    while (!output.empty() && (output.back() == '\n' || output.back() == '\r')) output.pop_back();
    if (output.size() > 2000) output = output.substr(output.size() - 2000);
    return Value::object().set("ok", ok).set("output", output);
}

bool safeName(const std::string& name) {
    return !name.empty() && name.size() < 200 && name.front() != '-';
}

}  // namespace

Value status(const std::string& path) {
    Value result = Value::object().set("repo", false);
    const auto repo = open(path);
    if (!repo) return result;
    const auto listed =
        repo->run(L"--no-optional-locks status --porcelain=v1 -z --branch --no-renames -uall");
    if (!listed || listed->exitCode != 0) return result;
    result.set("repo", true);

    const bool born = repo->run(L"rev-parse --verify -q HEAD").value_or(process::Result{1, {}}).exitCode == 0;
    const std::map<std::string, std::string> changes = diffs(*repo, born);

    Value files = Value::array();
    size_t total = 0;
    bool truncated = listed->output.size() >= (1 << 20);
    for (const std::string& entry : split(listed->output, '\0')) {
        if (entry.starts_with("## ")) {
            // "## main...origin/main [ahead 1, behind 2]", or "## No commits yet on main".
            std::string head = entry.substr(3);
            if (head.starts_with("No commits yet on ")) head = head.substr(18);
            const size_t bracket = head.find(" [");
            const std::string counts = bracket == std::string::npos ? "" : head.substr(bracket);
            head = head.substr(0, bracket);
            const size_t dots = head.find("...");
            result.set("branch", head.substr(0, dots));
            result.set("upstream", dots == std::string::npos ? "" : head.substr(dots + 3));
            const auto count = [&](const char* word) {
                const size_t at = counts.find(word);
                return at == std::string::npos ? 0 : std::atoi(counts.c_str() + at + strlen(word));
            };
            result.set("ahead", count("ahead ")).set("behind", count("behind "));
            continue;
        }
        if (entry.size() < 4) continue;
        if (files.items.size() == kFiles) {
            truncated = true;
            break;
        }
        const char index = entry[0], tree = entry[1];
        const std::string name = entry.substr(3);
        const bool untracked = index == '?';
        const auto known = changes.find(name);
        std::string diff = untracked ? newFile(path, name)
                           : known != changes.end() ? known->second : std::string();
        long long added = 0, removed = 0;
        for (size_t at = 0; at < diff.size();) {
            added += diff[at] == '+';
            removed += diff[at] == '-';
            const size_t end = diff.find('\n', at);
            at = end == std::string::npos ? diff.size() : end + 1;
        }
        if (diff.size() > kFileDiff || total + diff.size() > kAllDiffs) {
            diff = "Too large to show";
        }
        total += diff.size();
        files.add(Value::object()
                      .set("path", name)
                      .set("code", std::string(1, untracked ? 'A' : index != ' ' ? index : tree))
                      .set("staged", !untracked && index != ' ')
                      .set("unstaged", untracked || tree != ' ')
                      .set("added", added)
                      .set("removed", removed)
                      .set("diff", diff));
    }
    result.set("files", files).set("truncated", truncated);

    Value branches = Value::array();
    for (const std::string& name :
         split(repo->out(L"for-each-ref --format=%(refname:short) --sort=-committerdate refs/heads"), '\n'))
        if (branches.items.size() < 30) branches.add(name);
    result.set("branches", branches);
    return result;
}

Value apply(const Value& input) {
    const auto repo = open(input["path"].str());
    if (!repo) return answer(false, "Git is not available for this folder.");
    const std::string op = input["op"].str();
    const std::string file = input["file"].str();
    const auto go = [&](const std::wstring& arguments, DWORD timeout = 30000) {
        const auto result = repo->run(arguments, timeout);
        if (!result) return answer(false, "Git did not answer in time.");
        return answer(result->exitCode == 0, result->output);
    };
    if (op == "stage") return go(L"add -A -- " + quote(file));
    if (op == "unstage") return go(L"reset -q -- " + quote(file));
    if (op == "stageAll") return go(L"add -A");
    if (op == "commit") {
        const std::string message = input["message"].str();
        if (message.empty()) return answer(false, "Write what changed first.");
        // With nothing picked, everything is committed.
        const auto picked = repo->run(L"diff --cached --quiet");
        if (picked && picked->exitCode == 0) {
            const Value added = go(L"add -A");
            if (!added["ok"].truth()) return added;
        }
        return go(L"commit -m " + quote(message), kNetworkTimeout);  // Hooks may take a while.
    }
    if (op == "pull") return go(L"pull --ff-only", kNetworkTimeout);
    if (op == "push") {
        const auto upstream = repo->run(L"rev-parse --abbrev-ref @{upstream}");
        const bool tracked = upstream && upstream->exitCode == 0;
        return go(tracked ? L"push" : L"push -u origin HEAD", kNetworkTimeout);
    }
    const std::string name = input["name"].str();
    if (!safeName(name)) return answer(false, "That is not a branch name.");
    if (op == "checkout") return go(L"checkout " + quote(name) + L" --");
    if (op == "branch") return go(L"checkout -b " + quote(name));
    return answer(false, "Unknown action.");
}

}  // namespace git
