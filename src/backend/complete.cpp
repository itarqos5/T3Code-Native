#include "complete.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

#include "library.h"
#include "process.h"

namespace complete {
namespace {

using json::Value;
namespace fs = std::filesystem;

constexpr size_t kFiles = 5000;

std::string narrow(const fs::path& path) {
    const std::u8string text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

// What Git tracks or would; without Git, a walk that skips what is never meant.
Value files(const std::string& project) {
    Value out = Value::array();
    std::string folder = project;
    while (folder.ends_with('\\')) folder.pop_back();
    const std::wstring git = process::find(L"git");
    if (!git.empty()) {
        const auto result = process::run(
            git, L"-c core.fsmonitor=false -c core.quotePath=false -C " + process::quote(folder) +
                     L" ls-files --cached --others --exclude-standard");
        if (result && result->exitCode == 0) {
            std::istringstream rows(result->output);
            for (std::string row; std::getline(rows, row) && out.items.size() < kFiles;) {
                if (!row.empty() && row.back() == '\r') row.pop_back();
                if (!row.empty()) out.add(Value(row));
            }
            return out;
        }
    }
    static const std::set<std::string> skipped = {"node_modules", "build", "dist", "target", "venv",
                                                  "__pycache__", "bin", "obj"};
    const fs::path root(process::widen(folder));
    std::error_code error;
    fs::recursive_directory_iterator at(root, fs::directory_options::skip_permission_denied, error);
    const ULONGLONG deadline = GetTickCount64() + 2000;
    for (; !error && at != fs::recursive_directory_iterator() && out.items.size() < kFiles &&
           GetTickCount64() < deadline;
         at.increment(error)) {
        const std::string name = narrow(at->path().filename());
        std::error_code ignored;
        if (at->is_directory(ignored)) {
            if (name.starts_with(".") || skipped.contains(name) || at.depth() > 6)
                at.disable_recursion_pending();
        } else {
            out.add(Value(narrow(at->path().lexically_relative(root))));
        }
    }
    return out;
}

Value command(const std::string& name, const std::string& about, const std::string& hint,
              bool skill) {
    std::string line = about.substr(0, about.find('\n'));
    if (line.size() > 200) line.resize(200);
    Value value = Value::object();
    value.set("name", name).set("about", line).set("hint", hint).set("skill", skill);
    return value;
}

// Asks Claude Code itself, which knows its plugins' commands too. No model is called.
Value claudeCommands(const std::string& project) {
    Value out = Value::array();
    const std::wstring program = process::find(L"claude");
    if (program.empty()) return out;
    auto child = process::start(program,
                                L"-p --input-format stream-json --output-format stream-json"
                                L" --verbose --strict-mcp-config",
                                true, process::widen(project));
    if (!child) return out;
    const std::string ask =
        "{\"type\":\"control_request\",\"request_id\":\"commands\","
        "\"request\":{\"subtype\":\"initialize\"}}\n";
    DWORD written = 0;
    WriteFile(child->input, ask.data(), static_cast<DWORD>(ask.size()), &written, nullptr);
    std::string pending;
    const ULONGLONG deadline = GetTickCount64() + 20000;
    while (GetTickCount64() < deadline) {
        const bool exited = WaitForSingleObject(child->process, 15) == WAIT_OBJECT_0;
        DWORD available = 0;
        while (PeekNamedPipe(child->output, nullptr, 0, nullptr, &available, nullptr) && available) {
            char buffer[8192];
            DWORD read = 0;
            if (!ReadFile(child->output, buffer, sizeof(buffer), &read, nullptr) || !read) break;
            pending.append(buffer, read);
        }
        size_t end;
        while ((end = pending.find('\n')) != std::string::npos) {
            const Value line = json::parse(pending.substr(0, end));
            pending.erase(0, end + 1);
            if (line["type"].str() != "control_response") continue;
            for (const Value& c : line["response"]["response"]["commands"].items)
                out.add(command(c["name"].str(), c["description"].str(), c["argumentHint"].str(),
                                !c["builtin"].truth()));
            child->close();
            return out;
        }
        if (exited) break;
    }
    child->close();  // Kills the process tree.
    return out;
}

// Codex skills: a folder each, described at the top of its SKILL.md.
void codexSkills(const fs::path& folder, std::set<std::string>& seen, Value& out) {
    std::error_code error;
    for (fs::directory_iterator at(folder, error); !error && at != fs::directory_iterator();
         at.increment(error)) {
        std::ifstream file(at->path() / "SKILL.md");
        if (!file) continue;
        std::string name = narrow(at->path().filename()), about;
        std::string row;
        for (int i = 0; i < 20 && std::getline(file, row); ++i) {
            if (row.starts_with("name: ")) name = row.substr(6);
            if (row.starts_with("description: ")) about = row.substr(13);
        }
        if (seen.insert(name).second) out.add(command(name, about, "", true));
    }
}

}  // namespace

Value list(const std::string& project, const std::string& provider) {
    Value result = Value::object();
    if (!library::knownProject(project)) return result;
    result.set("files", files(project));

    if (provider == "claude") {
        static std::mutex lock;
        static std::map<std::string, std::pair<ULONGLONG, Value>> kept;  // By project.
        const std::lock_guard guard(lock);
        auto& [when, commands] = kept[project];
        if (commands.items.empty() || GetTickCount64() - when > 10 * 60 * 1000)
            commands = claudeCommands(project), when = GetTickCount64();
        result.set("commands", commands);
    } else if (provider == "codex") {
        const fs::path home(process::environment(L"USERPROFILE"));
        const fs::path here(process::widen(project));
        std::set<std::string> seen;
        Value commands = Value::array();
        for (const fs::path& base : {here, home}) {
            codexSkills(base / ".codex" / "skills", seen, commands);
            codexSkills(base / ".agents" / "skills", seen, commands);
        }
        result.set("commands", commands);
    }
    return result;
}

}  // namespace complete
