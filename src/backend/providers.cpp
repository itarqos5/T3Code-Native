#include "providers.h"

#include "claude_models.h"

#include <sstream>
#include "process.h"

#include <windows.h>
#include <psapi.h>

#include <mutex>
#include <optional>
#include <thread>

namespace providers {
namespace {

using process::Child;
using process::find;
using process::run;
using process::start;

std::string account(bool installed, bool connected, const char* detail) {
    return std::string("{\"installed\":") + (installed ? "true" : "false") +
           ",\"connected\":" + (connected ? "true" : "false") + ",\"detail\":\"" + detail + "\"}";
}

bool signingIn(Id id);

std::string with(std::string json, Id id) {
    json.insert(json.size() - 1, signingIn(id) ? ",\"signingIn\":true" : ",\"signingIn\":false");
    return json;
}

std::string claudeStatus() {
    const std::wstring program = find(L"claude");
    if (program.empty()) return account(false, false, "");
    const auto result = run(program, L"auth status --json");
    if (!result) return account(true, false, "Couldn't check the sign-in");

    std::string compact = result->output;
    std::erase(compact, ' ');
    if (compact.find("\"loggedIn\":true") == std::string::npos) return account(true, false, "");

    const auto plan = [&](const char* type) {
        return compact.find(std::string("\"subscriptionType\":\"") + type + '"') !=
               std::string::npos;
    };
    const char* detail = plan("max")    ? "Connected \\u00b7 Max plan"
                         : plan("pro")  ? "Connected \\u00b7 Pro plan"
                         : plan("team") ? "Connected \\u00b7 Team plan"
                                        : "Connected";
    return account(true, true, detail);
}

std::string codexStatus() {
    const std::wstring program = find(L"codex");
    if (program.empty()) return account(false, false, "");
    const auto result = run(program, L"login status");
    if (!result) return account(true, false, "Couldn't check the sign-in");
    if (result->exitCode != 0 || result->output.find("Logged in") == std::string::npos)
        return account(true, false, "");
    const bool apiKey = result->output.find("API key") != std::string::npos;
    return account(true, true, apiKey ? "Connected \\u00b7 API key" : "Connected \\u00b7 ChatGPT");
}

// The models a tool offers, one per line of its "models" command.
json::Value listed(const wchar_t* tool, size_t most) {
    json::Value list = json::Value::array();
    const std::wstring program = find(tool);
    if (program.empty()) return list;
    const auto result = run(program, L"models");
    if (!result || result->exitCode != 0) return list;
    std::istringstream rows(result->output);
    for (std::string row; list.items.size() < most && std::getline(rows, row);) {
        if (!row.empty() && row.back() == '\r') row.pop_back();
        // "provider/model" from OpenCode; "id<tab>Name" from Antigravity.
        const size_t tab = row.find('\t');
        const std::string id = row.substr(0, tab);
        const bool plain = !id.empty() && id.find(' ') == std::string::npos &&
                           (tab != std::string::npos || id.find('/') != std::string::npos);
        if (!plain) continue;
        json::Value model = json::Value::object();
        model.set("id", id).set("name", tab == std::string::npos ? id : row.substr(tab + 1));
        list.add(std::move(model));
    }
    return list;
}

// OpenCode works without signing in, with its free models, so installed is enough.
std::string openCodeStatus() {
    return find(L"opencode").empty() ? account(false, false, "") : account(true, true, "Installed");
}

// Listing its models works only for a signed-in Antigravity.
std::string antigravityStatus() {
    if (find(L"agy").empty()) return account(false, false, "");
    if (listed(L"agy", 1).items.empty()) return account(true, false, "Run agy once to sign in");
    return account(true, true, "Connected");
}

std::mutex loginLock;
Child logins[4];

bool signingIn(Id id) {
    const std::lock_guard lock(loginLock);
    const HANDLE process = logins[static_cast<int>(id)].process;
    return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
}

}  // namespace

std::string statusJson() {
    std::string claude, open, gravity;
    std::thread first([&] { claude = claudeStatus(); });
    std::thread second([&] { open = openCodeStatus(); });
    std::thread third([&] { gravity = antigravityStatus(); });
    const std::string codex = codexStatus();
    first.join(), second.join(), third.join();
    return "{\"claude\":" + with(claude, Id::Claude) + ",\"codex\":" + with(codex, Id::Codex) +
           ",\"opencode\":" + with(open, Id::OpenCode) +
           ",\"antigravity\":" + with(gravity, Id::Antigravity) + "}";
}

json::Value models(json::Value answer) {
    json::Value open, gravity;
    std::thread first([&] { open = listed(L"opencode", 24); });
    gravity = listed(L"agy", 16);
    first.join();
    json::Value known = json::Value::array();
    for (const claude::Model& model : claude::kModels)
        known.add(json::Value::object().set("id", model.id).set("name", model.name));
    answer.set("claude", std::move(known));
    answer.set("opencode", std::move(open)).set("antigravity", std::move(gravity));
    return answer;
}

bool startLogin(Id id) {
    const bool claude = id == Id::Claude;
    // The others sign in from their own terminal screens.
    if (!claude && id != Id::Codex) return false;
    const std::wstring program = find(claude ? L"claude" : L"codex");
    if (program.empty()) return false;

    const std::lock_guard lock(loginLock);
    Child& slot = logins[static_cast<int>(id)];
    slot.close();  // Replaces an abandoned attempt, which would still hold its callback port.
    auto child = start(program, claude ? L"auth login" : L"login", false, {});
    if (!child) return false;
    slot = *child;
    return true;
}

void cancelLogin(Id id) {
    const std::lock_guard lock(loginLock);
    logins[static_cast<int>(id)].close();
}

json::Value diagnostics() {
    json::Value facts = json::Value::array();
    const auto add = [&](const std::string& name, const std::string& value) {
        json::Value fact = json::Value::object();
        fact.set("name", name).set("value", value);
        facts.add(std::move(fact));
    };
    PROCESS_MEMORY_COUNTERS memory{sizeof(memory)};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) {
        char text[32];
        snprintf(text, sizeof(text), "%.1f MB", memory.WorkingSetSize / 1048576.0);
        add("mem:Backend", text);
    }
    const auto version = [&](const wchar_t* name, const std::string& label, const char* prefix) {
        const std::wstring program = find(name);
        std::string line = "Not found";
        if (!program.empty()) {
            const auto result = run(program, L"--version");
            line = result ? result->output.substr(0, result->output.find_first_of("\r\n")) : "No answer";
        }
        add(prefix + label, line);
    };
    version(L"claude", "Claude Code", "tool:");
    version(L"codex", "Codex", "tool:");
    version(L"opencode", "OpenCode", "tool:");
    version(L"agy", "Antigravity", "tool:");
    version(L"git", "Git", "git:");
    json::Value result = json::Value::object();
    result.set("facts", std::move(facts));
    return result;
}

}  // namespace providers
