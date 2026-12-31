#include "usage.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <vector>

#include "library.h"
#include "process.h"

namespace usage {
namespace {

namespace fs = std::filesystem;
using json::Value;

// ---- Prices ----

constexpr const char* kPricesAsOf = "31 Dec 2026";

// Dollars per million tokens, from the Anthropic, OpenAI and Google price lists. Prompts longer
// than longOver tokens cost longIn times more to read and longOut times more to write.
struct Price {
    const char* model;
    double in, cacheRead, write5m, write1h, out;
    double fastIn = 0, fastOut = 0;
    long long longOver = 0;
    double longIn = 1, longOut = 1;
};

constexpr Price kPrices[] = {
    {"claude-fable-5-2", 8, 0.20, 10, 16, 40, 16, 80},
    {"claude-mythos-5-2", 8, 0.20, 10, 16, 40, 16, 80},
    {"claude-fable-5-1", 10, 0.25, 12.5, 20, 50},
    {"claude-mythos-5-1", 10, 0.25, 12.5, 20, 50},
    {"claude-fable-5", 10, 1, 12.5, 20, 50},
    {"claude-mythos-5", 10, 1, 12.5, 20, 50},
    {"claude-opus-5-6", 4, 0.20, 5, 8, 20, 8, 40},
    {"claude-opus-5-5", 4, 0.20, 5, 8, 20, 8, 40},
    {"claude-opus-5", 5, 0.50, 6.25, 10, 25, 10, 50},
    {"claude-opus-4-8", 5, 0.50, 6.25, 10, 25},
    {"claude-opus-4-7", 5, 0.50, 6.25, 10, 25},
    {"claude-opus-4-6", 5, 0.50, 6.25, 10, 25},
    {"claude-opus-4-5", 5, 0.50, 6.25, 10, 25},
    {"claude-opus-4-1", 15, 1.50, 18.75, 30, 75},
    {"claude-opus-4", 15, 1.50, 18.75, 30, 75},
    {"claude-sonnet-5-6", 2, 0.10, 2.5, 4, 10},
    {"claude-sonnet-5-5", 2, 0.10, 2.5, 4, 10},
    {"claude-sonnet-5", 2, 0.20, 2.5, 4, 10},
    {"claude-sonnet-4-6", 3, 0.30, 3.75, 6, 15},
    {"claude-sonnet-4-5", 3, 0.30, 3.75, 6, 15},
    {"claude-sonnet-4", 3, 0.30, 3.75, 6, 15},
    {"claude-haiku-5-5", 0.10, 0.01, 0.125, 0.20, 0.50, 0, 0, 100000, 5, 5},
    {"claude-haiku-4-5", 1, 0.10, 1.25, 2, 5},

    {"gpt-6.3-astra", 8, 0.40, 10, 20, 40, 0, 0, 272000, 2, 1.5},
    {"gpt-6.2-astra", 8, 0.40, 10, 20, 40, 0, 0, 272000, 2, 1.5},
    {"gpt-6-astra", 10, 1, 12.5, 25, 50, 0, 0, 272000, 2, 1.5},
    {"gpt-6.2-sol", 2, 0.10, 2.5, 5, 10, 0, 0, 272000, 2, 1.5},
    {"gpt-6.1-sol", 2, 0.10, 2.5, 5, 10, 0, 0, 272000, 2, 1.5},
    {"gpt-6-sol", 2, 0.20, 2.5, 5, 10, 0, 0, 272000, 2, 1.5},
    {"gpt-6.1-terra", 1, 0.05, 1.25, 2.5, 5, 0, 0, 272000, 2, 1.5},
    {"gpt-6-luna", 0.10, 0.01, 0.125, 0.25, 0.50, 0, 0, 272000, 2, 1.5},
    {"gpt-5.6-sol", 5, 0.50, 6.25, 12.5, 30, 0, 0, 272000, 2, 1.5},
    {"gpt-5.6-terra", 2, 0.20, 2.5, 5, 12, 0, 0, 272000, 2, 1.5},
    {"gpt-5.6-luna", 0.20, 0.02, 0.25, 0.50, 1.20, 0, 0, 272000, 2, 1.5},
    {"gpt-5.5", 5, 0.50, 5, 5, 30, 0, 0, 272000, 2, 1.5},
    {"gpt-5.4", 2.5, 0.25, 2.5, 2.5, 15, 0, 0, 272000, 2, 1.5},
    {"gpt-5.4-mini", 0.75, 0.075, 0.75, 0.75, 4.5},
    {"gpt-5.4-nano", 0.20, 0.02, 0.20, 0.20, 1.25},
    {"gpt-5.2", 1.75, 0.175, 1.75, 1.75, 14},
    {"gpt-5.1", 1.25, 0.125, 1.25, 1.25, 10},

    {"gemini-4-neon", 3, 0.15, 3, 3, 15},
    {"gemini-helium", 1.5, 0.075, 1.5, 1.5, 7.5},
    {"gemini-4-hydrogen", 1.5, 0.075, 1.5, 1.5, 7.5},
    {"gemini-3.8-flash", 0.75, 0.075, 0.75, 0.75, 3.75},
    {"gemini-3.6-flash", 0.75, 0.075, 0.75, 0.75, 3.75},
    {"gemini-3.5-flash-lite", 0.30, 0.03, 0.30, 0.30, 2.50},
    {"gemini-3.1-pro-preview", 2, 0.20, 2, 2, 12, 0, 0, 200000, 2, 1.5},
    {"gemini-3.1-flash-lite", 0.25, 0.025, 0.25, 0.25, 1.50},
};

const Price* priceOf(std::string model) {
    // Some proxies write Claude's versions with a dot.
    if (model.rfind("claude-", 0) == 0) std::replace(model.begin(), model.end(), '.', '-');
    for (const Price& p : kPrices) {
        const std::string name = p.model;
        if (model.rfind(name, 0) != 0) continue;
        const std::string rest = model.substr(name.size());
        // The same model with a date or a note after it, never a different version.
        if (rest.empty() || rest[0] == '[' || (rest.size() == 9 && rest.rfind("-2", 0) == 0)) return &p;
    }
    return nullptr;
}

// ---- One request ----

struct Use {
    int day = 0;  // 20261231, in local time.
    std::string provider, model;
    long long input = 0, cacheRead = 0, write5m = 0, write1h = 0, output = 0;
    bool fast = false;
    double recorded = -1;  // What the tool itself says it cost, when the model has no list price.
};

std::optional<double> costOf(const Use& u) {
    const Price* p = priceOf(u.model);
    if (!p) return u.recorded > 0 ? std::optional(u.recorded) : std::nullopt;
    double in = p->in, read = p->cacheRead, w5 = p->write5m, w1 = p->write1h, out = p->out;
    if (u.fast && p->fastIn > 0) {
        const double times = p->fastIn / p->in;
        in *= times, read *= times, w5 *= times, w1 *= times, out = p->fastOut;
    }
    if (p->longOver && u.input + u.cacheRead + u.write5m + u.write1h > p->longOver)
        in *= p->longIn, read *= p->longIn, w5 *= p->longIn, w1 *= p->longIn, out *= p->longOut;
    // Google raises this one on the first of January 2027.
    if (u.day >= 20270101 && (u.model.rfind("gemini-3.8-flash", 0) == 0 || u.model.rfind("gemini-3.6-flash", 0) == 0))
        in *= 2, read *= 2, out *= 2;
    return (u.input * in + u.cacheRead * read + u.write5m * w5 + u.write1h * w1 + u.output * out) / 1e6;
}

int localDay(std::time_t seconds) {
    std::tm parts{};
    if (seconds <= 0 || localtime_s(&parts, &seconds)) return 0;
    return (parts.tm_year + 1900) * 10000 + (parts.tm_mon + 1) * 100 + parts.tm_mday;
}

// "2026-12-31T21:40:15.000Z"
int dayOf(const std::string& iso) {
    std::tm parts{};
    if (sscanf_s(iso.c_str(), "%d-%d-%dT%d:%d:%d", &parts.tm_year, &parts.tm_mon, &parts.tm_mday,
                 &parts.tm_hour, &parts.tm_min, &parts.tm_sec) != 6)
        return 0;
    parts.tm_year -= 1900;
    parts.tm_mon -= 1;
    return localDay(_mkgmtime(&parts));
}

// ---- Files and the cache ----

std::wstring env(const wchar_t* name) {
    wchar_t value[MAX_PATH];
    const DWORD length = GetEnvironmentVariableW(name, value, MAX_PATH);
    return length > 0 && length < MAX_PATH ? std::wstring(value, length) : std::wstring();
}

fs::path home() { return env(L"USERPROFILE"); }

fs::path cacheFile() {
    const std::wstring moved = env(L"T3N_DATA_DIR");
    return (moved.empty() ? fs::path(env(L"APPDATA")) / "T3Native" : fs::path(moved)) / "usage.cache";
}

std::string utf8(const fs::path& path) {
    const std::u8string s = path.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

// How far a file has been read, and what carries over to its next lines.
struct Read {
    uintmax_t end = 0;
    std::string model;                             // Codex names it once per turn.
    long long totalIn = 0, totalCached = 0, totalWritten = 0, totalOut = 0;  // Codex counts up.
};

struct Store {
    std::unordered_map<std::string, Read> files;
    std::unordered_map<std::string, Use> uses;  // By request, so a copied history counts once.
};

constexpr const char* kVersion = "t3n-usage 1";

Store load() {
    Store store;
    std::ifstream file(cacheFile(), std::ios::binary);
    std::string line;
    if (!std::getline(file, line) || line != kVersion) return store;
    while (std::getline(file, line)) {
        std::vector<std::string> f;
        size_t from = 0;
        for (size_t tab; (tab = line.find('\t', from)) != std::string::npos; from = tab + 1)
            f.push_back(line.substr(from, tab - from));
        f.push_back(line.substr(from));
        if (f[0] == "F" && f.size() == 8) {
            store.files[f[7]] = {std::strtoull(f[1].c_str(), nullptr, 10), f[2], std::atoll(f[3].c_str()),
                                 std::atoll(f[4].c_str()), std::atoll(f[5].c_str()), std::atoll(f[6].c_str())};
        } else if (f[0] == "U" && f.size() == 12) {
            store.uses[f[1]] = {std::atoi(f[2].c_str()), f[3], f[4], std::atoll(f[5].c_str()),
                                std::atoll(f[6].c_str()), std::atoll(f[7].c_str()),
                                std::atoll(f[8].c_str()), std::atoll(f[9].c_str()), f[10] == "1",
                                std::atof(f[11].c_str())};
        }
    }
    return store;
}

void save(const Store& store) {
    std::error_code error;
    fs::create_directories(cacheFile().parent_path(), error);
    const fs::path temporary = fs::path(cacheFile()) += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << kVersion << '\n';
        for (const auto& [path, r] : store.files)
            file << "F\t" << r.end << '\t' << r.model << '\t' << r.totalIn << '\t' << r.totalCached << '\t'
                 << r.totalWritten << '\t' << r.totalOut << '\t' << path << '\n';
        for (const auto& [key, u] : store.uses)
            file << "U\t" << key << '\t' << u.day << '\t' << u.provider << '\t' << u.model << '\t' << u.input
                 << '\t' << u.cacheRead << '\t' << u.write5m << '\t' << u.write1h << '\t' << u.output << '\t'
                 << (u.fast ? 1 : 0) << '\t' << u.recorded << '\n';
    }
    fs::rename(temporary, cacheFile(), error);  // Never leaves a half-written cache.
}

// Calls f with each new whole line that holds needle, and moves end past what was read.
template <class F>
void newLines(const fs::path& path, uintmax_t& end, std::string_view needle, F f) {
    std::error_code error;
    const uintmax_t size = fs::file_size(path, error);
    if (error) return;
    if (size < end) end = 0;
    if (size == end) return;
    std::ifstream file(path, std::ios::binary);
    file.seekg(static_cast<std::streamoff>(end));
    std::vector<char> block(1 << 20);
    std::string carry;
    const auto take = [&](std::string_view line) {
        end += line.size() + 1;
        if (line.empty() || line.front() != '{' || line.find(needle) == std::string_view::npos) return;
        const Value value = json::parse(line);
        if (value.type == Value::Type::Object) f(value);
    };
    while (file.read(block.data(), block.size()) || file.gcount()) {
        const std::string_view read(block.data(), static_cast<size_t>(file.gcount()));
        size_t start = 0;
        for (size_t stop; (stop = read.find('\n', start)) != std::string_view::npos; start = stop + 1) {
            if (carry.empty()) {
                take(read.substr(start, stop - start));
            } else {
                carry.append(read.substr(start, stop - start));
                take(carry);
                carry.clear();
            }
        }
        carry.append(read.substr(start));
    }
}

// What one file added, to be put together with the others afterwards.
using Found = std::vector<std::pair<std::string, Use>>;

// The same request can be written more than once, with its count growing.
void keep(Store& store, const std::string& key, const Use& u) {
    Use& kept = store.uses[key];
    if (!kept.day || u.output >= kept.output) kept = u;
}

// Reads many files at once, the largest first so that none is left to the end on its own.
template <class F>
void together(Store& store, const std::vector<fs::path>& files, F parse) {
    struct Job {
        Read* read;
        uintmax_t size;
        Found found;
    };
    std::vector<Job> jobs;
    for (const fs::path& path : files) {
        std::error_code error;
        const uintmax_t size = fs::file_size(path, error);
        jobs.push_back({&store.files[utf8(path)], error ? 0 : size, {}});
    }
    std::vector<size_t> order(jobs.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return jobs[a].size > jobs[b].size; });

    std::atomic<size_t> next{0};
    const auto work = [&] {
        for (size_t at; (at = next++) < order.size();) {
            const size_t i = order[at];
            parse(files[i], *jobs[i].read, jobs[i].found);
        }
    };
    std::vector<std::thread> others;
    for (unsigned i = 1; i < std::min(std::thread::hardware_concurrency(), 8u); ++i) others.emplace_back(work);
    work();
    for (std::thread& each : others) each.join();
    for (const Job& job : jobs)
        for (const auto& [key, u] : job.found) keep(store, key, u);
}

// Every .jsonl below a folder.
std::vector<fs::path> logs(const fs::path& folder) {
    std::vector<fs::path> found;
    std::error_code error;
    fs::recursive_directory_iterator entry(folder, error), end;
    for (; !error && entry != end; entry.increment(error))
        if (entry->path().extension() == ".jsonl") found.push_back(entry->path());
    return found;
}

// ---- Each tool ----

void claude(Store& store) {
    together(store, logs(home() / ".claude" / "projects"), [](const fs::path& path, Read& read, Found& found) {
        newLines(path, read.end, "usage\"", [&](const Value& line) {
            const Value& message = line["message"];
            const Value& used = message["usage"];
            const std::string& model = message["model"].str();
            if (line["type"].str() != "assistant" || used.type != Value::Type::Object || model == "<synthetic>")
                return;
            const Value& writes = used["cache_creation"];
            Use u{dayOf(line["timestamp"].str()), "claude", model, used["input_tokens"].integer(),
                  used["cache_read_input_tokens"].integer(), writes["ephemeral_5m_input_tokens"].integer(),
                  writes["ephemeral_1h_input_tokens"].integer(), used["output_tokens"].integer(),
                  used["speed"].str() == "fast"};
            if (writes.type != Value::Type::Object) u.write5m = used["cache_creation_input_tokens"].integer();
            // One reply is written once per part of it, each with the same count so far.
            const std::string& id = message["id"].str();
            found.emplace_back("c" + (id.empty() ? line["uuid"].str() : id), u);
        });
    });
}

void codex(Store& store) {
    std::vector<fs::path> files = logs(home() / ".codex" / "sessions");
    for (const fs::path& path : logs(home() / ".codex" / "archived_sessions")) files.push_back(path);
    together(store, files, [](const fs::path& path, Read& read, Found& found) {
        newLines(path, read.end, "payload\"", [&](const Value& line) {
            const Value& payload = line["payload"];
            if (line["type"].str() == "turn_context") {
                read.model = payload["model"].str();
                return;
            }
            if (payload["type"].str() != "token_count") return;
            const Value& total = payload["info"]["total_token_usage"];
            if (total.type != Value::Type::Object) return;
            const long long in = total["input_tokens"].integer(), cached = total["cached_input_tokens"].integer(),
                            written = total["cache_write_input_tokens"].integer(),
                            out = total["output_tokens"].integer();
            // Each line repeats the running total; only its growth is new.
            const long long newIn = in - read.totalIn, newCached = cached - read.totalCached,
                            newWritten = written - read.totalWritten, newOut = out - read.totalOut;
            read.totalIn = in, read.totalCached = cached, read.totalWritten = written, read.totalOut = out;
            if (newIn < 0 || newOut < 0 || newIn + newOut == 0) return;
            const std::string& at = line["timestamp"].str();
            found.emplace_back("x" + at + utf8(path.filename()) + std::to_string(in),
                               Use{dayOf(at), "codex", read.model.empty() ? "codex" : read.model,
                                   std::max(0LL, newIn - newCached - newWritten), newCached, newWritten,
                                   0, newOut});
        });
    });
}

void openCode(Store& store) {
    library::openCodeMessages([&](const std::string& id, const std::string& data) {
        const Value message = json::parse(data);
        const Value& tokens = message["tokens"];
        if (tokens.type != Value::Type::Object) return;
        std::string model = message["model"]["id"].str();
        if (model.empty()) model = message["modelID"].str();
        const long long output = tokens["output"].integer() + tokens["reasoning"].integer();
        if (model.empty() || tokens["input"].integer() + output == 0) return;
        store.uses["o" + id] = {localDay(static_cast<std::time_t>(message["time"]["created"].integer() / 1000)),
                                "opencode", model, tokens["input"].integer(), tokens["cache"]["read"].integer(),
                                tokens["cache"]["write"].integer(), 0, output, false, message["cost"].number};
    });
}

void antigravity(Store& store) {
    const fs::path brain = home() / ".gemini" / "antigravity-cli" / "brain";
    std::error_code error;
    for (const auto& folder : fs::directory_iterator(brain, error)) {
        const fs::path path = folder.path() / ".system_generated" / "logs" / "transcript.jsonl";
        Read& read = store.files[utf8(path)];
        newLines(path, read.end, "output_tokens\"", [&](const Value& line) {
            if (line["type"].str() != "PLANNER_RESPONSE") return;
            std::string model = line["model"].str();
            // The effort is part of the name; the price is the same.
            for (const char* effort : {"-low", "-medium", "-high", "-xhigh"})
                if (model.ends_with(effort)) model.resize(model.size() - std::strlen(effort));
            const std::string key = "a" + utf8(folder.path().filename()) + ":" +
                                    std::to_string(line["step_index"].integer());
            store.uses[key] = {dayOf(line["created_at"].str()), "antigravity",
                               model.empty() ? "antigravity" : model, line["input_tokens"].integer(),
                               line["cache_read_tokens"].integer(), 0, 0, line["output_tokens"].integer()};
        });
    }
}

// ---- Limits ----

Value window(const std::string& name, double used, const std::string& resets, long long resetsAt) {
    Value row = Value::object();
    row.set("name", name).set("used", used).set("resets", resets).set("resetsAt", resetsAt);
    return row;
}

Value entry(const char* provider, Value windows, const std::string& note = {}) {
    Value row = Value::object();
    row.set("provider", provider).set("windows", std::move(windows)).set("note", note);
    return row;
}

// Claude Code prints its own limits for /usage, without asking the model anything.
Value claudeLimits() {
    const std::wstring program = process::find(L"claude");
    if (program.empty()) return entry("claude", Value::array(), "Claude Code isn't installed.");
    const auto result = process::run(program, L"-p /usage --output-format json --no-session-persistence",
                                     30000, env(L"TEMP"));
    Value windows = Value::array();
    if (result) {
        const Value answer = json::parse(result->output.substr(std::min(result->output.find('{'), result->output.size())));
        std::istringstream rows(answer["result"].str());
        // Such as "Current week (all models): 40% used · day 7 of 7 · resets Jan 1, 12pm (UTC)".
        for (std::string row; std::getline(rows, row);) {
            const size_t colon = row.find(": "), percent = row.find("% used");
            if (colon == std::string::npos || percent == std::string::npos || percent < colon) continue;
            const size_t resets = row.find("resets ");
            windows.add(window(row.substr(0, colon), std::atof(row.c_str() + colon + 2),
                               resets == std::string::npos ? "" : row.substr(resets), 0));
        }
    }
    const bool none = windows.items.empty();
    return entry("claude", std::move(windows), none ? "Claude Code didn't report any limits. Are you signed in with a plan?" : "");
}

std::string span(long long minutes) {
    if (minutes == 10080) return "Current week";
    if (minutes == 300) return "Current 5 hours";
    return minutes >= 1440 ? std::to_string(minutes / 1440) + " day window" : std::to_string(minutes / 60) + " hour window";
}

// What Codex last wrote down, for when it can't be asked now.
Value codexSaved(std::string& asOf) {
    Value windows = Value::array();
    std::vector<fs::path> files = logs(home() / ".codex" / "sessions");
    std::error_code error;
    std::sort(files.begin(), files.end(), [&](const fs::path& a, const fs::path& b) {
        return fs::last_write_time(a, error) > fs::last_write_time(b, error);
    });
    for (size_t i = 0; i < files.size() && i < 8 && windows.items.empty(); ++i) {
        uintmax_t end = 0;
        Value last;
        std::string at;
        newLines(files[i], end, "rate_limits\"", [&](const Value& line) {
            if (line["payload"]["rate_limits"].type != Value::Type::Object) return;
            last = line["payload"]["rate_limits"];
            at = line["timestamp"].str();
        });
        for (const char* which : {"primary", "secondary"}) {
            const Value& w = last[which];
            if (w.type != Value::Type::Object) continue;
            windows.add(window(span(w["window_minutes"].integer()), w["used_percent"].number, "",
                               w["resets_at"].integer() * 1000));
            asOf = at.substr(0, 10);
        }
    }
    return windows;
}

// Codex answers over its app server, one JSON message per line.
Value codexLimits() {
    const std::wstring program = process::find(L"codex");
    if (program.empty()) return entry("codex", Value::array(), "Codex isn't installed.");
    Value answer;
    if (auto child = process::start(program, L"app-server", true, env(L"TEMP"))) {
        std::string pending;
        const auto send = [&](const std::string& text) {
            const std::string line = text + "\n";
            DWORD written = 0;
            WriteFile(child->input, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
        };
        // The next message with this id, or nothing once the time is up.
        const auto reply = [&](int id) -> Value {
            const ULONGLONG until = GetTickCount64() + 12000;
            while (GetTickCount64() < until) {
                size_t stop;
                while ((stop = pending.find('\n')) != std::string::npos) {
                    const Value message = json::parse(pending.substr(0, stop));
                    pending.erase(0, stop + 1);
                    if (message["id"].integer() == id) return message;
                }
                DWORD available = 0;
                char buffer[4096];
                DWORD read = 0;
                if (PeekNamedPipe(child->output, nullptr, 0, nullptr, &available, nullptr) && available &&
                    ReadFile(child->output, buffer, sizeof(buffer), &read, nullptr))
                    pending.append(buffer, read);
                else if (WaitForSingleObject(child->process, 20) == WAIT_OBJECT_0)
                    break;
            }
            return {};
        };
        send(R"({"id":1,"method":"initialize","params":{"clientInfo":{"name":"t3native","version":"1.0.0"}}})");
        if (reply(1).type == Value::Type::Object) {
            send(R"({"method":"initialized"})");
            send(R"({"id":2,"method":"account/rateLimits/read","params":null})");
            answer = reply(2);
        }
        child->close();
    }
    Value windows = Value::array();
    for (const char* which : {"primary", "secondary"}) {
        const Value& w = answer["result"]["rateLimits"][which];
        if (w.type != Value::Type::Object) continue;
        windows.add(window(span(w["windowDurationMins"].integer()), w["usedPercent"].number, "",
                           w["resetsAt"].integer() * 1000));
    }
    if (!windows.items.empty()) return entry("codex", std::move(windows));
    const std::string& why = answer["error"]["message"].str();
    const bool signedOut = why.find("401") != std::string::npos || why.find("revoked") != std::string::npos;
    std::string asOf;
    windows = codexSaved(asOf);
    std::string note = signedOut ? "Codex's sign-in has expired. Sign in again in Settings." : "Codex didn't answer.";
    if (!windows.items.empty()) note += " These are the last limits it saved, on " + asOf + ".";
    return entry("codex", std::move(windows), note);
}

// "Gemini Models<tab>Weekly Limit Remaining<tab>100%<tab>2027-01-07T22:10:09Z"
Value antigravityLimits() {
    const std::wstring program = process::find(L"agy");
    if (program.empty()) return entry("antigravity", Value::array(), "Antigravity isn't installed.");
    const auto result = process::run(program, L"-p /usage --print-timeout 20s", 30000, env(L"TEMP"));
    Value windows = Value::array();
    if (result) {
        std::istringstream rows(result->output);
        for (std::string row; std::getline(rows, row);) {
            std::istringstream cells(row);
            std::string group, label, percent, resets;
            if (!std::getline(cells, group, '\t') || !std::getline(cells, label, '\t') ||
                !std::getline(cells, percent, '\t') || percent.find('%') == std::string::npos)
                continue;
            std::getline(cells, resets, '\t');
            const size_t remaining = label.find(" Remaining");
            if (remaining != std::string::npos) label.resize(remaining);
            std::tm parts{};
            long long at = 0;
            if (sscanf_s(resets.c_str(), "%d-%d-%dT%d:%d:%d", &parts.tm_year, &parts.tm_mon, &parts.tm_mday,
                         &parts.tm_hour, &parts.tm_min, &parts.tm_sec) == 6) {
                parts.tm_year -= 1900, parts.tm_mon -= 1;
                at = static_cast<long long>(_mkgmtime(&parts)) * 1000;
            }
            windows.add(window(group + " \xC2\xB7 " + label, 100 - std::atof(percent.c_str()), "", at));
        }
    }
    const bool none = windows.items.empty();
    return entry("antigravity", std::move(windows), none ? "Antigravity didn't report any limits. Run agy once to sign in." : "");
}

bool has(const Value& allowed, const std::string& provider) {
    for (const Value& each : allowed.items)
        if (each.str() == provider) return true;
    return false;
}

}  // namespace

Value report(const Value& allowed) {
    static std::mutex one;  // Two readings at once would both write the cache.
    const std::lock_guard guard(one);
    Store store = load();
    if (has(allowed, "claude")) claude(store);
    if (has(allowed, "codex")) codex(store);
    if (has(allowed, "opencode")) openCode(store);
    if (has(allowed, "antigravity")) antigravity(store);
    save(store);

    struct Sum {
        long long requests = 0, input = 0, cacheRead = 0, cacheWrite = 0, output = 0;
        double cost = 0;
        bool priced = true;
    };
    std::map<std::tuple<int, std::string, std::string>, Sum> sums;
    for (const auto& [key, u] : store.uses) {
        if (!u.day || !has(allowed, u.provider)) continue;
        Sum& sum = sums[{u.day, u.provider, u.model}];
        ++sum.requests;
        sum.input += u.input;
        sum.cacheRead += u.cacheRead;
        sum.cacheWrite += u.write5m + u.write1h;
        sum.output += u.output;
        const auto cost = costOf(u);
        if (cost) sum.cost += *cost;
        else sum.priced = false;
    }
    Value rows = Value::array();
    for (const auto& [which, sum] : sums) {
        const auto& [day, provider, model] = which;
        Value row = Value::object();
        row.set("day", day).set("provider", provider).set("model", model).set("requests", sum.requests);
        row.set("input", sum.input).set("cacheRead", sum.cacheRead).set("cacheWrite", sum.cacheWrite);
        row.set("output", sum.output).set("cost", sum.cost).set("priced", sum.priced);
        rows.add(std::move(row));
    }
    Value result = Value::object();
    result.set("rows", std::move(rows)).set("asOf", kPricesAsOf).set("today", localDay(std::time(nullptr)));
    return result;
}

Value limits(const Value& allowed) {
    Value claude, codex, gravity;
    std::vector<std::thread> asking;
    if (has(allowed, "claude")) asking.emplace_back([&] { claude = claudeLimits(); });
    if (has(allowed, "codex")) asking.emplace_back([&] { codex = codexLimits(); });
    if (has(allowed, "antigravity")) asking.emplace_back([&] { gravity = antigravityLimits(); });
    for (std::thread& one : asking) one.join();
    Value list = Value::array();
    for (Value* each : {&claude, &codex, &gravity})
        if (each->type == Value::Type::Object) list.add(std::move(*each));
    Value result = Value::object();
    result.set("providers", std::move(list));
    return result;
}

}  // namespace usage
