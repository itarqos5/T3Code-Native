#include "checkpoint.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#include "library.h"
#include "live.h"
#include "process.h"

namespace checkpoint {
namespace {

using json::Value;
namespace fs = std::filesystem;

constexpr DWORD kSnapshotTimeout = 60000;  // A folder too big for this goes without.
constexpr size_t kTurns = 200;             // Kept per thread.
constexpr size_t kFiles = 300;
constexpr size_t kFileDiff = 120000, kAllDiffs = 900000;

std::mutex lock;  // One Git store is not written by two at once.

fs::path dataFolder() {
    const std::wstring override_ = process::environment(L"T3N_DATA_DIR");
    return override_.empty() ? fs::path(process::environment(L"APPDATA")) / L"T3Native"
                             : fs::path(override_);
}

long long now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// A name for the project's store that doesn't depend on how its path was written.
std::string key(std::string path) {
    unsigned long long hash = 14695981039346656037ull;
    while (!path.empty() && (path.back() == '\\' || path.back() == '/')) path.pop_back();
    for (char c : path) {
        if (c == '/') c = '\\';
        if (c >= 'A' && c <= 'Z') c += 32;
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    }
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", hash);
    return text;
}

struct Store {
    std::wstring git, lead;

    std::optional<process::Result> run(const std::wstring& arguments,
                                       DWORD timeout = 20000) const {
        return process::run(git, lead + arguments, timeout);
    }
    bool ok(const std::wstring& arguments, DWORD timeout = 20000) const {
        const auto result = run(arguments, timeout);
        return result && result->exitCode == 0;
    }
};

// Too much to copy: a drive, or the whole home folder.
bool tooBroad(const std::string& project) {
    std::error_code ignored;
    const fs::path path(process::widen(project));
    if (path.relative_path().empty()) return true;
    return fs::equivalent(path, fs::path(process::environment(L"USERPROFILE")), ignored);
}

std::optional<Store> open(const std::string& project) {
    const std::wstring git = process::find(L"git");
    if (git.empty() || !library::knownProject(project) || tooBroad(project)) return std::nullopt;
    const fs::path folder = dataFolder() / L"checkpoints" / process::widen(key(project) + ".git");
    std::string work = project;
    while (work.ends_with('\\')) work.pop_back();
    const std::wstring at = L"--git-dir=" + process::quote(folder.string()) + L" ";
    Store store{git, at + L"--work-tree=" + process::quote(work) +
                         L" -c core.bare=false -c core.autocrlf=false -c core.fsmonitor=false"
                         L" -c core.longpaths=true -c core.quotePath=false -c gc.auto=0"
                         L" -c user.name=T3 -c user.email=t3@localhost "};
    std::error_code error;
    if (!fs::exists(folder / L"HEAD", error)) {
        fs::create_directories(folder, error);
        const auto made = process::run(git, at + L"init -q", 20000);
        if (!made || made->exitCode != 0) return std::nullopt;
        // Bytes are kept as they are, whatever the project's own settings would convert.
        std::ofstream(folder / L"info" / L"attributes") << "* -text -filter -ident\n";
        std::ofstream(folder / L"info" / L"exclude")
            << "node_modules/\n.venv/\nvenv/\n__pycache__/\ntarget/\nbuild/\ndist/\nout/\n"
               ".next/\n.gradle/\nbin/\nobj/\nLibrary/\nTemp/\n";
    }
    return store;
}

std::string trimmed(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    return text;
}

// The folder as it is now, as a commit in the store; empty if that can't be done.
std::string snapshot(const Store& store) {
    const auto added = store.run(L"add -A --ignore-errors", kSnapshotTimeout);
    if (!added) return {};
    const auto tree = store.run(L"write-tree", kSnapshotTimeout);
    if (!tree || tree->exitCode != 0) return {};
    const auto commit =
        store.run(L"commit-tree " + process::widen(trimmed(tree->output)) + L" -m checkpoint");
    if (!commit || commit->exitCode != 0) return {};
    const std::string hash = trimmed(commit->output);
    store.ok(L"update-ref refs/keep/" + process::widen(hash) + L" " + process::widen(hash));
    return hash;
}

bool plainHash(const std::string& s) {
    return s.size() >= 40 && s.find_first_not_of("0123456789abcdef") == std::string::npos;
}

std::string sourceOf(const std::string& source) {
    return source == "claude-app" ? "claude" : source;
}

fs::path recordFile(const std::string& source, const std::string& id) {
    std::string name = sourceOf(source) + "-";
    for (const char c : id)
        name += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' ? c : '_';
    return dataFolder() / L"turns" / process::widen(name.substr(0, 120) + ".json");
}

Value load(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    Value value = json::parse(text.str());
    return value.type == Value::Type::Array ? value : Value::array();
}

void save(const fs::path& file, const Value& records) {
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    const fs::path temporary = fs::path(file).concat(L".tmp");
    std::ofstream(temporary, std::ios::binary) << json::dump(records);
    fs::rename(temporary, file, error);
}

struct Numbers {
    long long files = 0, added = 0, removed = 0;
};

Numbers count(const Store& store, const std::string& before, const std::string& after) {
    Numbers n;
    const auto result = store.run(L"diff --numstat --no-renames " + process::widen(before) + L" " +
                                  process::widen(after));
    if (!result || result->exitCode != 0) return n;
    std::istringstream rows(result->output);
    for (std::string row; std::getline(rows, row);) {
        const size_t tab = row.find('\t');
        if (tab == std::string::npos) continue;
        ++n.files;
        n.added += std::atoll(row.c_str());  // "-" for binary files counts as none.
        n.removed += std::atoll(row.c_str() + tab + 1);
    }
    return n;
}

// The record of the reply that started at `at`, or null.
const Value* find(const Value& records, long long at) {
    for (const Value& record : records.items)
        if (record["at"].integer() == at) return &record;
    return nullptr;
}

Value answer(bool ok, const std::string& output) {
    return Value::object().set("ok", ok).set("output", output);
}

// Subagents started since then belong to what is being taken back.
void setAside(const fs::path& session, long long since, const fs::path& into) {
    const fs::path folder = fs::path(session).replace_extension() / L"subagents";
    std::error_code error;
    std::vector<fs::path> gone;
    for (const auto& entry : fs::directory_iterator(folder, error)) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(entry.path().c_str(), GetFileExInfoStandard, &data)) continue;
        const ULARGE_INTEGER made{{data.ftCreationTime.dwLowDateTime, data.ftCreationTime.dwHighDateTime}};
        if (static_cast<long long>(made.QuadPart / 10000) - 11644473600000LL >= since)
            gone.push_back(entry.path());
    }
    for (const fs::path& file : gone) fs::rename(file, into / file.filename(), error);
}

}  // namespace

Turn begin(const std::string& project, const std::string& provider, const std::string& session) {
    Turn turn{project, provider, session, {}, now(), 0};
    if (!session.empty() && (provider == "claude" || provider == "codex")) {
        std::error_code error;
        const std::string file = library::locate(provider, session);
        const auto size = file.empty() ? 0 : fs::file_size(fs::path(process::widen(file)), error);
        turn.size = error ? 0 : static_cast<long long>(size);
    }
    const std::lock_guard guard(lock);
    if (const auto store = open(project)) turn.before = snapshot(*store);
    return turn;
}

void end(const Turn& turn, const std::string& source, const std::string& id,
         const std::string& session) {
    if (id.empty()) return;
    const std::lock_guard guard(lock);
    Value record = Value::object();
    record.set("at", turn.at).set("project", turn.project).set("provider", turn.provider);
    record.set("session", session).set("size", turn.size).set("before", turn.before);
    Numbers n;
    std::string after;
    if (const auto store = open(turn.project); store && !turn.before.empty()) {
        after = snapshot(*store);
        if (!after.empty()) n = count(*store, turn.before, after);
    }
    record.set("after", after).set("files", n.files).set("added", n.added).set("removed", n.removed);
    const fs::path file = recordFile(source, id);
    Value records = load(file);
    records.add(std::move(record));
    if (records.items.size() > kTurns) records.items.erase(records.items.begin());
    save(file, records);
}

Value list(const std::string& source, const std::string& id) {
    const std::lock_guard guard(lock);
    Value turns = Value::array();
    for (const Value& record : load(recordFile(source, id)).items) {
        Value row = Value::object();
        row.set("at", record["at"].integer()).set("files", record["files"].integer());
        row.set("added", record["added"].integer()).set("removed", record["removed"].integer());
        row.set("cut", record["size"].integer() > 0);
        turns.add(std::move(row));
    }
    return Value::object().set("turns", std::move(turns));
}

Value diff(const std::string& source, const std::string& id, long long at) {
    const std::lock_guard guard(lock);
    Value files = Value::array();
    Value result = Value::object();
    const Value records = load(recordFile(source, id));
    const Value* record = find(records, at);
    const auto store = record ? open((*record)["project"].str()) : std::nullopt;
    const std::string before = record ? (*record)["before"].str() : "";
    const std::string after = record ? (*record)["after"].str() : "";
    if (!store || !plainHash(before) || !plainHash(after)) return result.set("files", files);

    const std::wstring range = process::widen(before) + L" " + process::widen(after);
    const auto names = store->run(L"diff --name-status --no-renames " + range);
    size_t total = 0;
    std::istringstream rows(names ? names->output : std::string());
    for (std::string row; std::getline(rows, row) && files.items.size() < kFiles;) {
        row = trimmed(row);
        if (row.size() < 3 || row[1] != '\t') continue;
        const std::string name = row.substr(2);
        const auto piece = store->run(L"diff --no-color --no-ext-diff --no-textconv --no-renames " +
                                      range + L" -- " + process::quote(name));
        std::string text = piece ? piece->output : std::string();
        const size_t hunk = text.find("\n@@");
        text = hunk != std::string::npos ? text.substr(hunk + 1)
               : text.find("Binary files") != std::string::npos ? "Binary file" : "";
        long long added = 0, removed = 0;
        for (size_t p = 0; p < text.size();) {
            added += text[p] == '+';
            removed += text[p] == '-';
            const size_t end = text.find('\n', p);
            p = end == std::string::npos ? text.size() : end + 1;
        }
        if (text.size() > kFileDiff || total + text.size() > kAllDiffs) text = "Too large to show";
        total += text.size();
        files.add(Value::object().set("path", name).set("code", row.substr(0, 1))
                      .set("added", added).set("removed", removed).set("diff", text));
    }
    return result.set("files", std::move(files));
}

Value rewind(const std::string& source, const std::string& id, long long at) {
    const std::lock_guard guard(lock);
    const fs::path list_ = recordFile(source, id);
    Value records = load(list_);
    const Value* record = find(records, at);
    if (!record) return answer(false, "There is no checkpoint for that message.");
    const std::string provider = (*record)["provider"].str();
    const std::string session = (*record)["session"].str();
    if (provider == "claude" && !session.empty() && live::running(session))
        return answer(false, "This chat is open in a terminal. Close it there first.");

    std::string done;
    const std::string before = (*record)["before"].str();
    if (plainHash(before)) {
        const auto store = open((*record)["project"].str());
        if (!store) return answer(false, "Git is needed to put the files back.");
        // What is there now is kept too, so nothing is lost for good.
        if (snapshot(*store).empty()) return answer(false, "Couldn't save the files as they are now.");
        if (!store->ok(L"read-tree --reset -u " + process::widen(before), kSnapshotTimeout))
            return answer(false, "Couldn't put the files back. Is one of them open in a program?");
        done = "Files are back to before that message.";
    }

    const long long size = (*record)["size"].integer();
    const std::string file = size > 0 ? library::locate(provider, session) : std::string();
    if (!file.empty()) {
        const fs::path path(process::widen(file));
        const fs::path backup = dataFolder() / L"rewound" / std::to_wstring(now());
        std::error_code error;
        fs::create_directories(backup, error);
        fs::copy_file(path, backup / path.filename(), error);
        if (!error && static_cast<long long>(fs::file_size(path, error)) > size && !error) {
            fs::resize_file(path, static_cast<uintmax_t>(size), error);
            if (!error) {
                setAside(path, at, backup);
                done += " The conversation too.";
            }
        }
    } else {
        done += " The conversation stays as it is.";
    }

    // The replies that were taken back have no checkpoints any more.
    std::erase_if(records.items, [&](const Value& r) { return r["at"].integer() >= at; });
    save(list_, records);
    return answer(true, done);
}

}  // namespace checkpoint
