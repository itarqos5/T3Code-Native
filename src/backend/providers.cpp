#include "providers.h"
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

std::mutex loginLock;
Child logins[2];

bool signingIn(Id id) {
    const std::lock_guard lock(loginLock);
    const HANDLE process = logins[static_cast<int>(id)].process;
    return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
}

}  // namespace

std::string statusJson() {
    std::string claude;
    std::thread thread([&] { claude = claudeStatus(); });
    const std::string codex = codexStatus();
    thread.join();
    return "{\"claude\":" + with(claude, Id::Claude) + ",\"codex\":" + with(codex, Id::Codex) + "}";
}

bool startLogin(Id id) {
    const bool claude = id == Id::Claude;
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
    version(L"git", "Git", "git:");
    json::Value result = json::Value::object();
    result.set("facts", std::move(facts));
    return result;
}

}  // namespace providers
