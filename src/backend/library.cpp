#include "library.h"
#include "live.h"
#include "process.h"

#include <sstream>
#include <windows.h>
#include <winsqlite/winsqlite3.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>

namespace library {
namespace {

namespace fs = std::filesystem;
using json::Value;

constexpr size_t kMaxThreadsPerSource = 600;
constexpr size_t kMaxMessages = 6000;
constexpr size_t kMaxMessageBytes = 60000;

// ---- Paths and files ----

fs::path environment(const wchar_t* name) {
    wchar_t buffer[32768];
    const DWORD length = GetEnvironmentVariableW(name, buffer, 32768);
    return length && length < 32768 ? fs::path(std::wstring(buffer, length)) : fs::path();
}

fs::path home() { return environment(L"USERPROFILE"); }

fs::path dataFolder() {
    const fs::path override_ = environment(L"T3N_DATA_DIR");
    return override_.empty() ? environment(L"APPDATA") / "T3Native" : override_;
}

std::string utf8(const fs::path& path) {
    const std::u8string s = path.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

fs::path fromUtf8(const std::string& s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

bool onDisk(const fs::path& path) {
    std::error_code error;
    return fs::exists(path, error);
}

long long modifiedMs(const fs::path& path) {
    std::error_code error;
    const auto time = fs::last_write_time(path, error);
    if (error) return 0;
    const auto system = std::chrono::clock_cast<std::chrono::system_clock>(time);
    return std::chrono::duration_cast<std::chrono::milliseconds>(system.time_since_epoch()).count();
}

// "2026-12-31T10:20:30Z" to milliseconds.
long long isoMs(const std::string& s) {
    std::tm tm{};
    if (sscanf_s(s.c_str(), "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour,
                 &tm.tm_min, &tm.tm_sec) != 6)
        return 0;
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    return static_cast<long long>(_mkgmtime64(&tm)) * 1000;
}

// Reads at most limit bytes from the start or the end of a file.
std::string slice(const fs::path& path, size_t limit, bool fromEnd) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    file.seekg(0, std::ios::end);
    const auto size = static_cast<size_t>(std::max<std::streamoff>(0, file.tellg()));
    const size_t count = std::min(limit, size);
    file.seekg(static_cast<std::streamoff>(fromEnd ? size - count : 0));
    std::string data(count, '\0');
    file.read(data.data(), static_cast<std::streamsize>(count));
    data.resize(static_cast<size_t>(file.gcount()));
    return data;
}

// Calls f with each whole JSON line until it returns false. Cut lines do not parse and are skipped.
template <class F>
void eachLine(const std::string& data, F f) {
    size_t start = 0;
    while (start < data.size()) {
        size_t end = data.find('\n', start);
        if (end == std::string::npos) end = data.size();
        if (end > start && data[start] == '{') {
            const Value line = json::parse(std::string_view(data).substr(start, end - start));
            if (line.type == Value::Type::Object && !f(line)) return;
        }
        start = end + 1;
    }
}

// One line, short enough for a list.
std::string title(std::string s) {
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 0x20) c = ' ';
    s.erase(0, s.find_first_not_of(' '));
    if (s.size() > 90) {
        size_t cut = 90;
        while (cut > 0 && (s[cut] & 0xC0) == 0x80) --cut;
        s.resize(cut);
    }
    return s;
}

// Text a tool inserted on the user's behalf, such as context blocks.
bool injected(const std::string& s) {
    return s.empty() || s[0] == '<' || s.starts_with("# AGENTS.md") || s.starts_with("Caveat:");
}

// ---- SQLite, read-only ----

class Database {
  public:
    explicit Database(const fs::path& path) {
        if (!onDisk(path)) return;
        if (sqlite3_open_v2(utf8(path).c_str(), &db_, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
            sqlite3_close(db_);
            db_ = nullptr;
        } else {
            sqlite3_busy_timeout(db_, 500);
        }
    }
    ~Database() { sqlite3_close(db_); }
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    // Runs a query with an optional text parameter. A missing table just yields no rows.
    template <class F>
    void query(const char* sql, F row, const std::string* parameter = nullptr) const {
        sqlite3_stmt* statement = nullptr;
        if (!db_ || sqlite3_prepare_v2(db_, sql, -1, &statement, nullptr) != SQLITE_OK) return;
        if (parameter)
            sqlite3_bind_text(statement, 1, parameter->c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(statement) == SQLITE_ROW) {
            row([statement](int column) {
                const auto* text = sqlite3_column_text(statement, column);
                return text ? std::string(reinterpret_cast<const char*>(text)) : std::string();
            });
        }
        sqlite3_finalize(statement);
    }

  private:
    sqlite3* db_ = nullptr;
};

long long number(const std::string& s) { return std::atoll(s.c_str()); }

// ---- Threads ----

struct Thread {
    std::string source, id, title, project, branch, file;
    long long updated = 0;
    bool own = false;  // Held in this app.
};

struct Found {
    std::vector<Thread> threads;
    std::vector<std::string> projects;  // Folders a tool lists even without threads.
};

// ---- Claude Code (and the Claude desktop app, which writes the same files) ----

Found claude(bool desktopApp) {
    Found found;
    std::error_code error;
    for (const auto& folder : fs::directory_iterator(home() / ".claude" / "projects", error)) {
        std::error_code inner;
        if (!folder.is_directory(inner)) continue;
        for (const auto& entry : fs::directory_iterator(folder.path(), inner)) {
            if (entry.path().extension() != ".jsonl") continue;
            const std::string head = slice(entry.path(), 256 * 1024, false);
            const bool fromApp = head.find("\"entrypoint\":\"claude-desktop") != std::string::npos;
            if (fromApp != desktopApp) continue;
            // Sessions started by scripts are not conversations the user had.
            if (head.find("\"entrypoint\":\"sdk-") != std::string::npos) continue;

            Thread thread;
            thread.source = desktopApp ? "claude-app" : "claude";
            thread.id = utf8(entry.path().stem());
            thread.file = utf8(entry.path());
            thread.updated = modifiedMs(entry.path());
            std::string firstAsk;
            const auto read = [&](const Value& line) {
                if (thread.project.empty()) thread.project = line["cwd"].str();
                const std::string& branch = line["gitBranch"].str();
                if (!branch.empty() && branch != "HEAD") thread.branch = branch;  // "HEAD": no git.
                if (line["type"].str() == "ai-title") thread.title = title(line["aiTitle"].str());
                if (line["type"].str() == "custom-title") thread.title = title(line["customTitle"].str());
                if (firstAsk.empty() && line["type"].str() == "user" && !line["isMeta"].truth()) {
                    const std::string& text = line["message"]["content"].str();
                    if (!injected(text)) firstAsk = title(text);
                }
                return true;
            };
            eachLine(head, read);
            eachLine(slice(entry.path(), 128 * 1024, true), read);
            if (thread.title.empty()) thread.title = firstAsk;
            if (!thread.title.empty() && !thread.project.empty()) found.threads.push_back(thread);
        }
    }
    return found;
}

// ---- Codex ----

Found codex() {
    Found found;
    const Database db(home() / ".codex" / "state_5.sqlite");
    db.query(
        "SELECT id, COALESCE(NULLIF(name,''), NULLIF(title,''), first_user_message), cwd, "
        "git_branch, rollout_path, COALESCE(updated_at_ms, updated_at * 1000) FROM threads "
        "WHERE archived = 0 AND source NOT LIKE '%subagent%' "
        "AND COALESCE(thread_source, 'user') IN ('user', 'voice_chat') "
        "ORDER BY updated_at DESC",
        [&](auto column) {
            found.threads.push_back({"codex", column(0), title(column(1)), column(2), column(3),
                                     column(4), number(column(5))});
        });
    db.query("SELECT path FROM project_roots",
             [&](auto column) { found.projects.push_back(column(0)); });
    return found;
}

// ---- OpenCode and Kilo Code, which share a database layout ----

// Where OpenCode keeps its sessions; it follows XDG_DATA_HOME when that is set.
fs::path openCodeFolder() {
    wchar_t value[MAX_PATH];
    const DWORD length = GetEnvironmentVariableW(L"XDG_DATA_HOME", value, MAX_PATH);
    return length > 0 && length < MAX_PATH ? fs::path(value) / "opencode"
                                           : home() / ".local" / "share" / "opencode";
}

Found openCode(const char* source, const fs::path& folder) {
    Found found;
    std::set<std::string> seen;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(folder, error)) {
        if (entry.path().extension() != ".db") continue;
        const Database db(entry.path());
        for (const char* table : {"session_v2", "session"}) {
            const std::string sql =
                std::string("SELECT id, title, directory, time_updated FROM ") + table +
                " WHERE parent_id IS NULL AND time_archived IS NULL";
            db.query(sql.c_str(), [&](auto column) {
                if (!seen.insert(column(0)).second) return;
                found.threads.push_back({source, column(0), title(column(1)), column(2), "",
                                         utf8(entry.path()), number(column(3))});
            });
        }
        db.query("SELECT worktree FROM project",
                 [&](auto column) { found.projects.push_back(column(0)); });
    }
    return found;
}

// ---- T3 Code ----

fs::path t3Database() { return home() / ".t3" / "userdata" / "state.sqlite"; }

Found t3code() {
    Found found;
    const Database db(t3Database());
    db.query(
        "SELECT t.thread_id, t.title, COALESCE(t.worktree_path, p.workspace_root), t.branch, "
        "t.updated_at FROM projection_threads t JOIN projection_projects p USING (project_id) "
        "WHERE t.deleted_at IS NULL AND t.archived_at IS NULL",
        [&](auto column) {
            found.threads.push_back({"t3code", column(0), title(column(1)), column(2), column(3),
                                     utf8(t3Database()), isoMs(column(4))});
        });
    db.query("SELECT workspace_root FROM projection_projects WHERE deleted_at IS NULL",
             [&](auto column) { found.projects.push_back(column(0)); });
    return found;
}

struct Source {
    const char* id;
    const char* name;
};

constexpr Source kSources[] = {
    {"claude", "Claude Code"}, {"claude-app", "Claude app"}, {"codex", "Codex"},
    {"opencode", "OpenCode"},  {"kilo", "Kilo Code"},        {"t3code", "T3 Code"},
};

// A project folder in one spelling. Empty for folders that are gone or only temporary.
std::string folder(std::string path) {
    if (path.starts_with("\\\\?\\")) path.erase(0, 4);
    std::replace(path.begin(), path.end(), '/', '\\');
    while (path.size() > 3 && path.back() == '\\') path.pop_back();
    if (path.size() < 3 || path[1] != ':') return {};
    path[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(path[0])));
    if (path.find("\\AppData\\Local\\Temp") != std::string::npos ||
        path.find("\\scratch-workspaces\\") != std::string::npos)
        return {};
    std::error_code error;
    return fs::is_directory(fromUtf8(path), error) ? path : std::string();
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

Found scan(const std::string& id) {
    Found found;
    if (id == "claude") found = claude(false);
    else if (id == "claude-app") found = claude(true);
    else if (id == "codex") found = codex();
    else if (id == "opencode") found = openCode("opencode", openCodeFolder());
    else if (id == "kilo") found = openCode("kilo", home() / ".local" / "share" / "kilo");
    else if (id == "t3code") found = t3code();

    // Keep what still has a folder, newest first.
    std::vector<Thread> threads;
    for (Thread& thread : found.threads) {
        thread.project = folder(thread.project);
        if (thread.project.empty()) continue;
        if (thread.title.empty()) thread.title = "Untitled";
        threads.push_back(std::move(thread));
    }
    std::sort(threads.begin(), threads.end(),
              [](const Thread& a, const Thread& b) { return a.updated > b.updated; });
    if (threads.size() > kMaxThreadsPerSource) threads.resize(kMaxThreadsPerSource);
    found.threads = std::move(threads);

    std::vector<std::string> projects;
    for (const std::string& project : found.projects)
        if (std::string path = folder(project); !path.empty()) projects.push_back(path);
    found.projects = std::move(projects);
    return found;
}

size_t projectCount(const Found& found) {
    std::set<std::string> paths;
    for (const Thread& thread : found.threads) paths.insert(lower(thread.project));
    for (const std::string& project : found.projects) paths.insert(lower(project));
    return paths.size();
}

// ---- The saved library ----

std::mutex lock;

fs::path libraryFile() { return dataFolder() / "library.json"; }

Value load() {
    Value saved = json::parse(slice(libraryFile(), 16 * 1024 * 1024, false));
    if (saved.type != Value::Type::Object) {
        saved = Value::object();
        saved.set("projects", Value::array()).set("threads", Value::array());
    }
    return saved;
}

void save(const Value& value) {
    std::error_code error;
    fs::create_directories(dataFolder(), error);
    const fs::path temporary = dataFolder() / "library.json.tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << json::dump(value);
        if (!file) return;
    }
    fs::rename(temporary, libraryFile(), error);  // Never leaves a half-written library.
}

std::string projectName(const std::string& path) {
    const std::string name = utf8(fromUtf8(path).filename());
    return name.empty() ? path : name;
}

// Builds the library from projects (with their latest activity) and threads.
Value build(const std::map<std::string, std::pair<std::string, long long>>& projects,
            std::vector<Thread> threads) {
    std::vector<std::pair<std::string, long long>> ordered;
    for (const auto& entry : projects) ordered.push_back(entry.second);
    std::sort(ordered.begin(), ordered.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });

    Value list = Value::array();
    for (const auto& [path, updated] : ordered) {
        Value project = Value::object();
        project.set("path", path).set("name", projectName(path)).set("updated", updated);
        list.add(std::move(project));
    }
    std::sort(threads.begin(), threads.end(),
              [](const Thread& a, const Thread& b) { return a.updated > b.updated; });
    Value rows = Value::array();
    for (const Thread& t : threads) {
        Value row = Value::object();
        row.set("source", t.source).set("id", t.id).set("title", t.title).set("project", t.project);
        row.set("branch", t.branch).set("file", t.file).set("updated", t.updated);
        if (t.own) row.set("own", true);
        rows.add(std::move(row));
    }
    Value result = Value::object();
    result.set("projects", std::move(list)).set("threads", std::move(rows));
    return result;
}

// What the app gets: the same, without the file locations.
Value shown(Value value) {
    for (auto& member : value.members)
        if (member.first == "threads")
            for (Value& thread : member.second.items)
                std::erase_if(thread.members, [](const auto& m) { return m.first == "file"; });
    return value;
}

// ---- Messages ----

void push(std::vector<Value>& out, const char* role, std::string text, long long time = 0) {
    if (role[0] == 'u' && injected(text)) return;
    if (text.find_first_not_of(" \r\n\t") == std::string::npos) return;
    if (text.size() > kMaxMessageBytes) {
        size_t cut = kMaxMessageBytes;
        while (cut > 0 && (text[cut] & 0xC0) == 0x80) --cut;
        text.resize(cut);
        text += "\n\xE2\x80\xA6";
    }
    Value message = Value::object();
    message.set("role", role).set("text", std::move(text)).set("time", time);
    out.push_back(std::move(message));
}

// Joins the text parts of a content list.
std::string textOf(const Value& content) {
    if (content.type == Value::Type::String) return content.str();
    std::string text;
    for (const Value& part : content.items) {
        const std::string& type = part["type"].str();
        if (type != "text" && type != "input_text" && type != "output_text") continue;
        if (!text.empty()) text += '\n';
        text += part["text"].str();
    }
    return text;
}

// A step in one short line, as it is shown while a reply streams.
void step(std::vector<Value>& out, std::string what, long long time) {
    what.resize(std::min(what.size(), what.find('\n')));
    if (what.size() > 200) {
        size_t cut = 200;
        while (cut > 0 && (what[cut] & 0xC0) == 0x80) --cut;
        what.resize(cut);
    }
    push(out, "tool", std::move(what), time);
}

// Calls f with each line of a conversation file from an offset that may hold a message, and returns
// where the last whole line ended. These files reach hundreds of megabytes, mostly tool output and
// pictures, so those lines are not even parsed.
template <class F>
uintmax_t eachRecord(const fs::path& path, uintmax_t from, std::string_view needed,
                     std::string_view skipped, F f) {
    std::ifstream file(path, std::ios::binary);
    file.seekg(static_cast<std::streamoff>(from));
    // Read in large blocks: these files run to hundreds of megabytes, mostly lines to skip.
    std::vector<char> block(1 << 20);
    std::string carry;  // The start of a line that runs past its block.
    const auto take = [&](std::string_view line) {
        from += line.size() + 1;
        if (line.empty() || line.front() != '{' || line.find(needed) == std::string_view::npos ||
            line.find(skipped) != std::string_view::npos)
            return;
        const Value value = json::parse(line);
        if (value.type == Value::Type::Object) f(value);
    };
    while (file.read(block.data(), block.size()) || file.gcount()) {
        const std::string_view read(block.data(), static_cast<size_t>(file.gcount()));
        size_t start = 0;
        for (size_t end; (end = read.find('\n', start)) != std::string_view::npos; start = end + 1) {
            if (carry.empty()) {
                take(read.substr(start, end - start));
            } else {
                carry.append(read.substr(start, end - start));
                take(carry);
                carry.clear();
            }
        }
        carry.append(read.substr(start));
    }
    return from;  // A half written last line is read next time.
}

// Keeps only the newest messages while a long file is read.
void trim(std::vector<Value>& out) {
    if (out.size() > kMaxMessages * 2) out.erase(out.begin(), out.end() - kMaxMessages);
}

// Reads a conversation. For Claude and Codex, from is where to start and is moved to the end, and
// out holds what was read before.
void readMessages(std::vector<Value>& out, uintmax_t& from, const std::string& source,
                  const std::string& id, const std::string& file) {
    const fs::path path = fromUtf8(file);
    if (source == "claude" || source == "claude-app") {
        from = eachRecord(path, from, "\"message\"", "\"type\":\"tool_result\"", [&](const Value& line) {
            trim(out);
            const std::string& type = line["type"].str();
            if (line["isSidechain"].truth() || line["isMeta"].truth()) return;
            const long long time = isoMs(line["timestamp"].str());
            const Value& content = line["message"]["content"];
            if (type == "user") push(out, "user", textOf(content), time);
            if (type != "assistant") return;
            push(out, "assistant", textOf(content), time);
            for (const Value& part : content.items) {
                if (part["type"].str() != "tool_use") continue;
                std::string what;
                for (const char* key :
                     {"file_path", "description", "command", "pattern", "path", "url"})
                    if (what.empty()) what = part["input"][key].str();
                const std::string& name = part["name"].str();
                if (name == "Agent" || name == "Task") {  // A subagent has a card of its own.
                    const std::string& about = part["input"]["description"].str();
                    const size_t before = out.size();
                    push(out, "agent", about.empty() ? "Subagent" : about, time);
                    if (out.size() > before) out.back().set("call", part["id"].str());
                    continue;
                }
                if (name == "ExitPlanMode") {  // The plan was part of the reply.
                    push(out, "assistant", part["input"]["plan"].str(), time);
                    continue;
                }
                step(out, what.empty() ? name : name + "  " + what, time);
            }
        });
    } else if (source == "antigravity") {
        from = eachRecord(path, from, "\"type\"", "\"SYSTEM_MESSAGE\"", [&](const Value& line) {
            trim(out);
            const std::string& type = line["type"].str();
            const long long time = isoMs(line["created_at"].str());
            std::string said = line["content"].str();
            if (type == "USER_INPUT") {  // What was typed, without what Antigravity adds around it.
                const size_t start = said.find("<USER_REQUEST>");
                const size_t stop = said.find("</USER_REQUEST>");
                if (start != std::string::npos && stop != std::string::npos && stop > start + 15)
                    said = said.substr(start + 15, stop - start - 16);
                push(out, "user", said, time);
            } else if (type == "PLANNER_RESPONSE") {
                push(out, "assistant", said, time);
                for (const Value& call : line["tool_calls"].items) {
                    std::string what = call["args"]["CommandLine"].str();
                    if (what.empty()) what = call["args"]["Path"].str();
                    if (what.empty()) what = call["args"]["Target"].str();
                    const std::string& name = call["name"].str();
                    step(out, what.empty() ? name : name + "  " + what, time);
                }
            }
        });
    } else if (source == "codex") {
        from = eachRecord(path, from, "\"response_item\"", "_call_output\"", [&](const Value& line) {
            trim(out);
            const Value& payload = line["payload"];
            if (line["type"].str() != "response_item") return;
            const long long time = isoMs(line["timestamp"].str());
            const std::string& kind = payload["type"].str();
            if (kind == "function_call" || kind == "custom_tool_call") {
                const Value arguments = json::parse(payload["arguments"].str());
                std::string what = arguments["cmd"].str();
                if (what.empty()) what = arguments["command"].str();
                for (const Value& part : arguments["command"].items)
                    what += (what.empty() ? "" : " ") + part.str();
                const std::string& name = payload["name"].str();
                step(out, what.empty() ? name : "Run  " + what, time);
            }
            if (kind != "message") return;
            const std::string& role = payload["role"].str();
            if (role == "user") push(out, "user", textOf(payload["content"]), time);
            if (role == "assistant") push(out, "assistant", textOf(payload["content"]), time);
        });
    } else if (source == "opencode" || source == "kilo") {
        const Database db(path);
        // Replies keep their text in session_part; the message row holds only the rest.
        db.query(
            "SELECT m.type, m.data, "
            "(SELECT group_concat(json_extract(p.data, '$.text'), char(10)) FROM session_part p "
            "WHERE p.session_id = m.session_id AND p.message_id = m.id AND p.type = 'text') "
            "FROM session_message m WHERE m.session_id = ?1 ORDER BY m.seq",
            [&](auto column) {
                const Value data = json::parse(column(1));
                if (column(0) == "user") push(out, "user", data["text"].str());
                if (column(0) != "assistant") return;
                const std::string parts = column(2);
                push(out, "assistant", parts.empty() ? textOf(data["content"]) : parts);
            },
            &id);
        if (out.empty()) {  // The older layout keeps text in parts.
            db.query(
                "SELECT m.data, p.data FROM message m JOIN part p ON p.message_id = m.id "
                "WHERE m.session_id = ?1 ORDER BY m.time_created, p.time_created",
                [&](auto column) {
                    const Value part = json::parse(column(1));
                    if (part["type"].str() != "text") return;
                    const bool user = json::parse(column(0))["role"].str() == "user";
                    push(out, user ? "user" : "assistant", part["text"].str());
                },
                &id);
        }
    } else if (source == "t3code") {
        const Database db(path);
        db.query(
            "SELECT role, text FROM (SELECT role, text, created_at FROM projection_thread_messages "
            "WHERE thread_id = ?1 ORDER BY created_at DESC LIMIT 1500) ORDER BY created_at",
            [&](auto column) {
                push(out, column(0) == "user" ? "user" : "assistant", column(1));
            },
            &id);
    }
}

// The session a T3 Code thread ran in, so it can be continued: {provider, id}, or empty.
std::pair<std::string, std::string> behind(const std::string& thread, const std::string& file) {
    std::pair<std::string, std::string> found;
    const Database db(fromUtf8(file));
    db.query(
        "SELECT provider_name, resume_cursor_json FROM provider_session_runtime "
        "WHERE thread_id = ?1",
        [&](auto column) {
            const Value cursor = json::parse(column(1));
            if (column(0) == "claudeAgent") found = {"claude", cursor["resume"].str()};
            if (column(0) == "codex") found = {"codex", cursor["threadId"].str()};
        },
        &thread);
    // The id names a file, so it must look like one.
    if (found.second.find_first_not_of("0123456789abcdefABCDEF-") != std::string::npos ||
        found.second.size() < 16)
        return {};
    return found;
}

}  // namespace

json::Value sources() {
    Value list = Value::array();
    for (const Source& source : kSources) {
        const Found found = scan(source.id);
        const size_t projects = projectCount(found);
        Value row = Value::object();
        row.set("id", source.id).set("name", source.name);
        row.set("projects", static_cast<long long>(projects));
        row.set("threads", static_cast<long long>(found.threads.size()));
        list.add(std::move(row));
    }
    Value result = Value::object();
    result.set("sources", std::move(list));
    return result;
}

json::Value current() {
    const std::lock_guard guard(lock);
    return shown(load());
}

json::Value importFrom(const std::vector<std::string>& ids) {
    std::map<std::string, std::pair<std::string, long long>> projects;  // By lowercase path.
    std::vector<Thread> threads;
    std::set<std::string> seen;
    const auto project = [&](const std::string& path, long long updated) -> const std::string& {
        auto& entry = projects[lower(path)];
        if (entry.first.empty()) entry.first = path;
        entry.second = std::max(entry.second, updated);
        return entry.first;
    };

    const std::lock_guard guard(lock);
    // Folders the user added by hand stay.
    const Value before = load();
    for (const Value& old : before["projects"].items)
        if (old["added"].truth()) project(old["path"].str(), old["updated"].integer());
    for (const Value& old : before["threads"].items) {
        if (!old["own"].truth()) continue;
        Thread thread{old["source"].str(), old["id"].str(), old["title"].str(),
                      project(old["project"].str(), old["updated"].integer()), old["branch"].str(),
                      old["file"].str(), old["updated"].integer(), true};
        seen.insert(thread.source + thread.id);
        threads.push_back(std::move(thread));
    }

    // T3 Code drives Codex and Claude, so one conversation can show up twice.
    std::map<std::string, std::string> titles;  // Project and title to the source that had it.
    for (const Source& source : kSources) {
        if (std::find(ids.begin(), ids.end(), source.id) == ids.end()) continue;
        Found found = scan(source.id);
        for (const std::string& path : found.projects) project(path, 0);
        for (Thread& thread : found.threads) {
            thread.project = project(thread.project, thread.updated);
            const std::string key = lower(thread.project) + '\n' + thread.title;
            const auto first = titles.emplace(key, thread.source).first;
            if (first->second != thread.source && thread.title != "Untitled") continue;
            if (seen.insert(thread.source + thread.id).second) threads.push_back(std::move(thread));
        }
    }
    Value value = build(projects, std::move(threads));
    for (auto& member : value.members)
        if (member.first == "projects")
            for (Value& entry : member.second.items)
                for (const Value& old : before["projects"].items)
                    if (old["added"].truth() && old["path"].str() == entry["path"].str())
                        entry.set("added", true);
    save(value);
    return shown(value);
}

json::Value addProject(const std::string& path) {
    const std::lock_guard guard(lock);
    Value value = load();
    const std::string clean = folder(path);
    bool present = clean.empty();
    for (const Value& entry : value["projects"].items)
        present |= lower(entry["path"].str()) == lower(clean);
    if (!present) {
        Value entry = Value::object();
        entry.set("path", clean).set("name", projectName(clean)).set("added", true);
        for (auto& member : value.members)
            if (member.first == "projects")
                member.second.items.insert(member.second.items.begin(), std::move(entry));
        save(value);
    }
    return shown(value);
}

// Takes it out of this app's list only. Nothing on disk is deleted.
json::Value removeProject(const std::string& path) {
    const std::lock_guard guard(lock);
    Value value = load();
    for (auto& member : value.members) {
        const char* key = member.first == "projects" ? "path" : "project";
        std::erase_if(member.second.items,
                      [&](const Value& item) { return item[key].str() == path; });
    }
    save(value);
    return shown(value);
}

// Where a tool wrote a conversation held in this app.
std::string locate(const std::string& source, const std::string& id) {
    std::error_code error;
    if (source == "claude") {
        for (const auto& folder : fs::directory_iterator(home() / ".claude" / "projects", error)) {
            const fs::path file = folder.path() / fromUtf8(id + ".jsonl");
            if (onDisk(file)) return utf8(file);
        }
    } else if (source == "codex") {
        fs::recursive_directory_iterator entry(home() / ".codex" / "sessions", error), end;
        for (; !error && entry != end; entry.increment(error))
            if (utf8(entry->path().filename()).find(id) != std::string::npos)
                return utf8(entry->path());
    } else if (source == "antigravity") {
        const fs::path file = home() / ".gemini" / "antigravity-cli" / "brain" / fromUtf8(id) /
                              ".system_generated" / "logs" / "transcript.jsonl";
        if (onDisk(file)) return utf8(file);
    } else if (source == "opencode") {
        for (const auto& entry : fs::directory_iterator(openCodeFolder(), error)) {
            if (entry.path().extension() != ".db") continue;
            const Database db(entry.path());
            bool found = false;
            for (const char* sql : {"SELECT id FROM session WHERE id = ?1",
                                    "SELECT id FROM session_v2 WHERE id = ?1"})
                db.query(sql, [&](auto) { found = true; }, &id);
            if (found) return utf8(entry.path());
        }
    }
    return {};
}

json::Value unfinished(const std::string& file, long long started) {
    struct Call {
        std::string id, what, task;  // task: what Claude Code calls it once in the background.
        long long since = 0;
        bool background = false;
    };
    struct Tracked {
        uintmax_t end = 0;
        std::vector<Call> calls;
    };
    static std::mutex reading;
    static std::map<std::string, Tracked> files;

    Value list = Value::array();
    if (file.empty()) return list;
    const std::lock_guard guard(reading);
    Tracked& tracked = files[file];
    std::error_code error;
    const fs::path path = fromUtf8(file);
    const uintmax_t size = fs::file_size(path, error);
    if (error) return list;
    if (size < tracked.end) tracked = {};
    if (!tracked.end && size > 8 << 20) tracked.end = size - (8 << 20);
    auto& calls = tracked.calls;
    const auto drop = [&](const std::string& id) {
        std::erase_if(calls, [&](const Call& c) { return c.id == id || (!c.task.empty() && c.task == id); });
    };
    // A background command ends with a note naming the call, not with its result.
    const auto noted = [&](const std::string& text) {
        if (!text.starts_with("<task-notification>") || text.find("<status>") == std::string::npos) return;
        const size_t from = text.find("<tool-use-id>");
        const size_t to = text.find("</tool-use-id>");
        if (from != std::string::npos && to != std::string::npos && to > from + 13)
            drop(text.substr(from + 13, to - from - 13));
    };
    if (size > tracked.end)
        tracked.end = eachRecord(path, tracked.end, "\"type\":", "\"type\":\"api-request", [&](const Value& line) {
            if (line["isSidechain"].truth()) return;
            const std::string& type = line["type"].str();
            if (type == "queue-operation") return noted(line["content"].str());
            const Value& content = line["message"]["content"];
            if (type == "user") noted(content.str());
            for (const Value& part : content.items) {
                const std::string& kind = part["type"].str();
                if (type == "assistant" && kind == "tool_use") {
                    const std::string& name = part["name"].str();
                    const Value& input = part["input"];
                    if (name == "TaskStop") drop(input["task_id"].str());
                    // Only what can take a while.
                    if (name != "Bash" && name != "PowerShell" && name != "Agent" && name != "Task") continue;
                    std::string what = input["command"].str();
                    if (what.empty()) what = input["description"].str();
                    what.resize(std::min(what.size(), what.find('\n')));
                    if (what.size() > 200) {
                        size_t cut = 200;
                        while (cut > 0 && (what[cut] & 0xC0) == 0x80) --cut;
                        what.resize(cut);
                    }
                    calls.push_back({part["id"].str(), what.empty() ? name : what, {},
                                     isoMs(line["timestamp"].str())});
                    if (calls.size() > 40) calls.erase(calls.begin());
                } else if (type == "user" && kind == "tool_result") {
                    const std::string& id = part["tool_use_id"].str();
                    const auto call = std::find_if(calls.begin(), calls.end(),
                                                   [&](const Call& c) { return c.id == id; });
                    if (call == calls.end()) continue;
                    const std::string said = textOf(part["content"]);
                    const bool command = said.starts_with("Command running in background with ID: ");
                    if (command || said.starts_with("Async agent launched")) {
                        call->background = true;
                        const size_t at = said.find(command ? "with ID: " : "agentId: ");
                        if (at != std::string::npos) {
                            const size_t from = at + 9;
                            call->task = said.substr(from, said.find_first_of(". \r\n", from) - from);
                        }
                    } else {
                        calls.erase(call);
                    }
                }
            }
        });
    for (const Call& call : calls) {
        if (call.since < started) continue;  // Left over from before the session was restarted.
        Value row = Value::object();
        row.set("what", call.what).set("since", call.since).set("background", call.background);
        list.add(std::move(row));
    }
    return list;
}

json::Value agents(const std::string& id) {
    Value list = Value::array();
    Value result = Value::object();
    const bool plain = !id.empty() && std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '-' || c == '_';
    });
    const std::string file = plain ? locate("claude", id) : std::string();
    if (file.empty()) {
        result.set("agents", std::move(list));
        return result;
    }

    // Each subagent writes a conversation of its own beside the session's; only what was added
    // since the last look is read.
    struct Seen {
        uintmax_t end = 0;
        long long since = 0, until = 0;
        int steps = 0;
        std::vector<std::string> recent;
        std::string report, stop;
    };
    static std::mutex reading;
    static std::map<std::string, Seen> seen;
    const std::lock_guard guard(reading);
    if (seen.size() > 400) seen.clear();

    const bool open = live::running(id);
    std::error_code error;
    const fs::path folder = fromUtf8(file).replace_extension() / "subagents";
    for (const auto& entry : fs::directory_iterator(folder, error)) {
        const std::string name = utf8(entry.path().filename());
        if (!name.ends_with(".meta.json")) continue;
        const Value meta = json::parse(slice(entry.path(), 1 << 16, false));
        const std::string& call = meta["toolUseId"].str();
        if (call.empty()) continue;
        const fs::path log = folder / fromUtf8(name.substr(0, name.size() - 10) + ".jsonl");
        Seen& agent = seen[utf8(log)];
        std::error_code missing;
        const uintmax_t size = fs::file_size(log, missing);
        if (missing) continue;
        if (size < agent.end) agent = {};
        if (size > agent.end)
            agent.end = eachRecord(log, agent.end, "\"assistant\"", "\"type\":\"api-request", [&](const Value& line) {
                if (line["type"].str() != "assistant") return;
                const long long time = isoMs(line["timestamp"].str());
                if (!agent.since) agent.since = time;
                agent.until = time;
                agent.stop = line["message"]["stop_reason"].str();
                for (const Value& part : line["message"]["content"].items) {
                    if (part["type"].str() == "text") agent.report = part["text"].str();
                    if (part["type"].str() != "tool_use") continue;
                    std::string what;
                    for (const char* key : {"file_path", "description", "command", "pattern", "path", "url"})
                        if (what.empty()) what = part["input"][key].str();
                    const std::string& tool = part["name"].str();
                    std::vector<Value> one;
                    step(one, what.empty() ? tool : tool + "  " + what, time);
                    if (one.empty()) continue;
                    ++agent.steps;
                    agent.recent.push_back(one.front()["text"].str());
                    if (agent.recent.size() > 12) agent.recent.erase(agent.recent.begin());
                }
            });
        const bool done = meta["finished"].truth() || agent.stop == "end_turn";
        // A session that isn't open may still be a reply this app is running.
        const auto written = fs::last_write_time(log, missing);
        const bool fresh = !missing && fs::file_time_type::clock::now() - written < std::chrono::seconds(90);

        Value recent = Value::array();
        for (const std::string& text : agent.recent) recent.add(Value(text));
        std::string report = done ? agent.report : std::string();
        if (report.size() > 4000) {
            size_t cut = 4000;
            while (cut > 0 && (report[cut] & 0xC0) == 0x80) --cut;
            report.resize(cut);
        }
        Value row = Value::object();
        row.set("call", call).set("type", meta["agentType"].str()).set("about", meta["description"].str());
        row.set("running", !done && (open || fresh));
        row.set("done", done).set("since", agent.since).set("until", agent.until).set("steps", agent.steps);
        row.set("recent", std::move(recent)).set("report", std::move(report));
        list.add(std::move(row));
    }
    result.set("agents", std::move(list));
    return result;
}

void openCodeMessages(const std::function<void(const std::string&, const std::string&)>& each) {
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(openCodeFolder(), error)) {
        if (entry.path().extension() != ".db") continue;
        const Database db(entry.path());
        // The newer layout and the older one; a database may hold either or both.
        for (const char* sql : {"SELECT id, data FROM session_message WHERE type = 'assistant'",
                                "SELECT id, data FROM message"})
            db.query(sql, [&](auto column) { each(column(0), column(1)); });
    }
}

json::Value codexModels() {
    const Value cache = json::parse(slice(home() / ".codex" / "models_cache.json", 4 << 20, false));
    Value list = Value::array();
    for (const Value& model : cache["models"].items) {
        if (model["visibility"].str() != "list") continue;
        Value row = Value::object();
        row.set("id", model["slug"].str()).set("name", model["display_name"].str());
        list.add(std::move(row));
    }
    Value result = Value::object();
    result.set("models", std::move(list));
    return result;
}

json::Value changes(const std::string& path) {
    Value result = Value::object();
    const std::wstring git = process::find(L"git");
    // A repository's own settings must not get to run programs just because we look at it.
    if (git.empty() || !knownProject(path) || path.find('"') != std::string::npos) return result;
    std::wstring folder = process::widen(path);
    while (folder.ends_with(L'\\')) folder.pop_back();
    const auto output = process::run(
        git, L"-c core.fsmonitor=false -C \"" + folder +
                 L"\" diff --numstat --no-ext-diff --no-textconv HEAD");
    if (!output || output->exitCode != 0) return result;
    long long added = 0, removed = 0;
    std::istringstream rows(output->output);
    for (std::string row; std::getline(rows, row);) {
        added += std::atoll(row.c_str());  // "-" for binary files counts as none.
        const size_t tab = row.find('\t');
        if (tab != std::string::npos) removed += std::atoll(row.c_str() + tab + 1);
    }
    result.set("added", added).set("removed", removed);
    return result;
}

bool knownProject(const std::string& path) {
    const std::lock_guard guard(lock);
    const Value saved = load();
    for (const Value& entry : saved["projects"].items)
        if (entry["path"].str() == path) return true;
    return false;
}

// Ends the context put in front of the first message of a carrying-on session.
constexpr std::string_view kNewMessage = "\n---- The new message ----\n";

std::string context(const std::string& source, const std::string& id) {
    constexpr size_t kMost = 40000;  // The newest part is what matters.
    const json::Value answer = messages(source, id);
    std::string history;
    const auto& items = answer["messages"].items;
    for (size_t i = items.size(); i-- > 0 && history.size() < kMost;) {
        const std::string& role = items[i]["role"].str();
        if (role == "tool") continue;
        history.insert(0, (role == "user" ? "User: " : "Assistant: ") + items[i]["text"].str() + "\n\n");
    }
    if (history.empty()) return {};
    return "This carries on an earlier conversation from another app. Here is its latest part, "
           "for context only:\n\n" +
           history + std::string(kNewMessage);
}

void remember(const std::string& source, const std::string& id, const std::string& name,
              const std::string& project, const std::string& provider,
              const std::string& session) {
    const std::lock_guard guard(lock);
    Value value = load();
    const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::system_clock::now().time_since_epoch())
                              .count();
    for (auto& member : value.members) {
        if (member.first != "threads") continue;
        auto& rows = member.second.items;
        Value row = Value::object();
        row.set("source", source).set("id", id).set("title", title(name)).set("project", project);
        for (auto old = rows.begin(); old != rows.end(); ++old) {
            const std::string& was = (*old)["source"].str();
            const bool same = was == source || (source == "claude" && was == "claude-app");
            if (!same || (*old)["id"].str() != id) continue;
            row = *old;
            rows.erase(old);
            break;
        }
        row.set("updated", now).set("own", true);
        // A thread from a tool that can't continue it records the session that carries it on.
        if (source != "claude-app" && source != provider &&
            !(source == "claude" && provider == "claude")) {
            Value carried = Value::object();
            carried.set("provider", provider).set("id", session);
            row.set("session", std::move(carried));
        }
        rows.insert(rows.begin(), std::move(row));
    }
    save(value);
}

json::Value messages(const std::string& source, const std::string& id, bool tail) {
    std::string file, carriedBy, carried;
    {
        // Only files the library already knows can be read.
        const std::lock_guard guard(lock);
        const Value saved = load();
        for (const Value& thread : saved["threads"].items)
            if (thread["source"].str() == source && thread["id"].str() == id) {
                file = thread["file"].str().empty() ? locate(source, id) : thread["file"].str();
                carriedBy = thread["session"]["provider"].str();
                carried = thread["session"]["id"].str();
            }
    }
    if (file.empty() && source == "claude" && live::running(id)) file = locate(source, id);

    Value result = Value::object();
    result.set("source", source).set("id", id);
    std::string kind = source, session = id;
    if (source == "t3code" && !file.empty()) {
        // The tool's own file has the whole conversation, including what was added since.
        const auto [provider, underlying] = behind(id, file);
        const std::string own = underlying.empty() ? "" : locate(provider, underlying);
        if (!own.empty()) {
            kind = provider, session = underlying, file = own;
            Value resume = Value::object();
            resume.set("provider", provider).set("id", underlying);
            result.set("resume", std::move(resume));
        }
    }

    // Long files are read once; a running session then only adds to them.
    struct Cached {
        std::string file;
        uintmax_t end = 0;
        std::vector<Value> messages;
    };
    static std::mutex reading;
    static std::vector<Cached> cache;
    Value list = Value::array();
    const bool grows =
        kind == "claude" || kind == "claude-app" || kind == "codex" || kind == "antigravity";
    std::error_code error;
    const uintmax_t size = file.empty() ? 0 : fs::file_size(fromUtf8(file), error);
    if (tail && grows && !error && size > 8 << 20) {  // Its end alone, without waiting for the rest.
        std::vector<Value> last;
        for (uintmax_t window = 3 << 20; last.size() < 40 && window / 4 < size; window *= 4) {
            last.clear();
            uintmax_t from = size > window ? size - window : 0;
            readMessages(last, from, kind, session, file);
        }
        for (Value& message : last) list.add(std::move(message));
        result.set("partial", true);
    } else if (!file.empty()) {
        const std::lock_guard guard(reading);
        auto entry = std::find_if(cache.begin(), cache.end(),
                                  [&](const Cached& c) { return c.file == file; });
        if (!grows || entry == cache.end() || size < entry->end) {
            if (entry != cache.end()) cache.erase(entry);
            if (cache.size() >= 3) cache.erase(cache.begin());
            cache.push_back({grows ? file : "", 0, {}});
            entry = cache.end() - 1;
        }
        readMessages(entry->messages, entry->end, kind, session, file);
        // The newest ones, dropped in steps of 500 so the app's layout is not shifted every time.
        const size_t count = entry->messages.size();
        const size_t start =
            count > kMaxMessages ? (count - kMaxMessages + 499) / 500 * 500 : 0;
        for (size_t i = start; i < count; ++i) list.add(Value(entry->messages[i]));
    }
    if (!carried.empty()) {  // What was said here since, in the session carrying it on.
        const std::string own = locate(carriedBy, carried);
        std::vector<Value> more;
        uintmax_t from = 0;
        if (!own.empty()) readMessages(more, from, carriedBy, carried, own);
        for (const Value& message : more) {
            std::string text = message["text"].str();
            const size_t at = text.find(kNewMessage);
            if (at != std::string::npos) text.erase(0, at + kNewMessage.size());
            Value shown = Value::object();
            shown.set("role", message["role"].str()).set("text", std::move(text));
            shown.set("time", message["time"].integer());
            if (!message["call"].str().empty()) shown.set("call", message["call"].str());
            list.add(std::move(shown));
        }
        Value resume = Value::object();
        resume.set("provider", carriedBy).set("id", carried);
        result.set("resume", std::move(resume));
    }
    result.set("messages", std::move(list));
    return result;
}

}  // namespace library
