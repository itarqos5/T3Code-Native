#include "agent.h"

#include <cctype>
#include <filesystem>
#include <mutex>
#include <set>

#include "library.h"
#include "process.h"

namespace agent {
namespace {

using json::Value;

std::mutex lock;
std::set<std::string> stopped;  // Runs the user asked to stop.

bool stopRequested(const std::string& run) {
    const std::lock_guard guard(lock);
    return stopped.erase(run) > 0;
}

// Model names, effort levels and session ids go on a command line, so keep them plain.
bool plain(const std::string& s) {
    if (s.size() > 80) return false;
    for (const char c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' ||
              c == '[' || c == ']'))
            return false;
    return true;
}

Value event(const char* type, const std::string& text = {}) {
    Value value = Value::object();
    value.set("type", type);
    if (!text.empty()) value.set("text", text);
    return value;
}

std::string shorten(std::string s) {
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 0x20) c = ' ';
    if (s.size() > 120) {
        size_t cut = 120;
        while (cut > 0 && (s[cut] & 0xC0) == 0x80) --cut;
        s = s.substr(0, cut) + "\xE2\x80\xA6";
    }
    return s;
}

// The app's copies of attached files; nothing outside this folder is opened to the agent.
std::filesystem::path attachmentsFolder() {
    wchar_t value[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"T3N_DATA_DIR", value, MAX_PATH);
    if (length > 0 && length < MAX_PATH) return std::filesystem::path(value) / "attachments";
    length = GetEnvironmentVariableW(L"APPDATA", value, MAX_PATH);
    return length > 0 && length < MAX_PATH ? std::filesystem::path(value) / "T3Native" / "attachments"
                                           : std::filesystem::path();
}

// Codex takes pictures as arguments.
std::string pictures(const Value& request) {
    std::string line;
    std::error_code error;
    const auto root = std::filesystem::weakly_canonical(attachmentsFolder(), error).wstring() + L"\\";
    for (const Value& entry : request["attachments"].items) {
        const std::string& path = entry.str();
        const std::filesystem::path file(std::u8string(path.begin(), path.end()));
        const std::wstring full = std::filesystem::weakly_canonical(file, error).wstring();
        std::string ending = path.substr(path.find_last_of('.') + 1);
        for (char& c : ending) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool image = ending == "png" || ending == "jpg" || ending == "jpeg" ||
                           ending == "gif" || ending == "webp";
        if (image && full.starts_with(root) && path.find('"') == std::string::npos)
            line += " -i \"" + path + "\"";
    }
    return line;
}

std::wstring arguments(bool claude, const Value& request) {
    const std::string& session = request["session"].str();
    const std::string& model = request["model"].str();
    const std::string& effort = request["effort"].str();
    const int access = static_cast<int>(request["access"].integer());
    std::string line;
    if (claude) {
        const char* modes[] = {"default", "acceptEdits", "bypassPermissions"};
        line = "-p --output-format stream-json --verbose --include-partial-messages"
               " --permission-mode ";
        line += modes[access < 0 || access > 2 ? 0 : access];
        if (!model.empty()) line += " --model " + model;
        if (!effort.empty()) line += " --effort " + effort;
        if (!session.empty()) line += " --resume " + session;
    } else {
        const char* sandboxes[] = {"read-only", "workspace-write", "danger-full-access"};
        line = session.empty() ? "exec" : "exec resume";
        line += pictures(request);
        line += " --json --skip-git-repo-check -c sandbox_mode=";
        line += sandboxes[access < 0 || access > 2 ? 0 : access];
        if (!model.empty()) line += " -m " + model;
        if (!effort.empty()) line += " --effort " + effort;
        if (!session.empty()) line += " " + session;
        line += " -";  // The message arrives on stdin, never on the command line.
    }
    std::wstring wide = process::widen(line);
    std::error_code error;
    const std::filesystem::path folder = attachmentsFolder();
    if (claude && std::filesystem::is_directory(folder, error))  // Attached now or earlier.
        wide += L" --add-dir \"" + folder.wstring() + L"\"";
    return wide;
}

// Turns each tool's own output into the app's events.
struct Translator {
    bool claude;
    const std::function<bool(const Value&)>& emit;
    std::string session;
    bool said = false;    // Some reply text was shown.
    bool failed = false;  // An error was already reported.
    bool alive = true;

    void out(const Value& value) { alive = alive && emit(value); }

    void error(const std::string& text) {
        failed = true;
        out(event("error", text));
    }

    void tool(const std::string& name, const Value& input) {
        std::string what;
        for (const char* key : {"file_path", "description", "command", "pattern", "path", "url"})
            if (what.empty()) what = input[key].str();
        out(event("tool", shorten(what.empty() ? name : name + "  " + what)));
    }

    void claudeLine(const Value& line) {
        const std::string& type = line["type"].str();
        if (type == "system" && line["subtype"].str() == "init") {
            session = line["session_id"].str();
        } else if (type == "stream_event") {
            const Value& inner = line["event"];
            if (inner["type"].str() == "message_start" && said) out(event("break"));
            if (inner["delta"]["type"].str() == "text_delta") {
                said = true;
                out(event("text", inner["delta"]["text"].str()));
            }
        } else if (type == "assistant") {
            for (const Value& part : line["message"]["content"].items)
                if (part["type"].str() == "tool_use") tool(part["name"].str(), part["input"]);
        } else if (type == "result" && line["is_error"].truth()) {
            const std::string& why = line["result"].str();
            error(why.empty() ? "Claude Code reported an error." : why);
        }
    }

    void codexLine(const Value& line) {
        const std::string& type = line["type"].str();
        const Value& item = line["item"];
        const std::string& kind = item["type"].str();
        if (type == "thread.started") {
            session = line["thread_id"].str();
        } else if (type == "item.completed" && kind == "agent_message") {
            if (said) out(event("break"));
            said = true;
            out(event("text", item["text"].str()));
        } else if (type == "item.started" && kind == "command_execution") {
            out(event("tool", shorten("Run  " + item["command"].str())));
        } else if (type == "item.completed" && kind == "file_change") {
            for (const Value& change : item["changes"].items)
                out(event("tool", shorten("Edit  " + change["path"].str())));
        } else if (type == "turn.failed") {
            error(line["error"]["message"].str());
        }
    }
};

}  // namespace

void stop(const std::string& run) {
    const std::lock_guard guard(lock);
    stopped.insert(run);
}

void send(const Value& request, const std::function<bool(const Value&)>& emit) {
    const bool claude = request["provider"].str() == "claude";
    const std::string& run = request["run"].str();
    const std::string& project = request["project"].str();
    const std::string& prompt = request["prompt"].str();
    Translator translator{claude, emit, {}};

    if (!plain(request["session"].str()) || !plain(request["model"].str()) ||
        !plain(request["effort"].str()) || prompt.empty())
        return translator.error("That request isn't valid.");
    if (!library::knownProject(project))
        return translator.error("That folder isn't in your project list.");
    const std::wstring program = process::find(claude ? L"claude" : L"codex");
    if (program.empty())
        return translator.error(claude ? "Claude Code isn't installed." : "Codex isn't installed.");

    auto child = process::start(program, arguments(claude, request), true, process::widen(project));
    if (!child) return translator.error("Couldn't start the command line tool.");
    // A thread from a tool that can't be continued gets a new session that is told what was said.
    const std::string& from = request["thread"]["source"].str();
    std::string input = prompt;
    if (request["session"].str().empty() && !from.empty() && from != "claude" &&
        from != "claude-app" && from != "codex")
        input = library::context(from, request["thread"]["id"].str()) + prompt;
    DWORD written = 0;
    WriteFile(child->input, input.data(), static_cast<DWORD>(input.size()), &written, nullptr);
    CloseHandle(child->input);  // Tells the tool the message is complete.
    child->input = nullptr;

    std::string pending;
    std::string noise;  // Lines that aren't events; they explain a failure.
    // A reply continues the thread it was written in, whatever tool that thread came from.
    const std::string keptId = request["thread"]["id"].str();
    const std::string keptSource = !keptId.empty() ? request["thread"]["source"].str()
                                   : claude        ? "claude"
                                                   : "codex";
    bool announced = false;
    bool cancelled = false;
    while (translator.alive) {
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
            const std::string text = pending.substr(0, end);
            pending.erase(0, end + 1);
            const Value line = json::parse(text);
            if (line.type != Value::Type::Object) {
                if (noise.size() < 600) noise += text + "\n";
                continue;
            }
            claude ? translator.claudeLine(line) : translator.codexLine(line);
            if (!announced && !translator.session.empty()) {
                announced = true;
                library::remember(keptSource, keptId.empty() ? translator.session : keptId,
                                  prompt, project, claude ? "claude" : "codex", translator.session);
                Value started = event("session");
                started.set("id", translator.session);
                translator.out(started);
            }
        }
        if (exited) break;
        if (stopRequested(run)) {
            cancelled = true;
            break;
        }
    }

    DWORD code = 1;
    GetExitCodeProcess(child->process, &code);
    child->close();  // Kills the whole process tree if it is still running.
    if (!cancelled && code != 0 && !translator.failed)
        translator.error(noise.empty() ? "The tool stopped with an error." : noise);
    if (announced)
        library::remember(keptSource, keptId.empty() ? translator.session : keptId, prompt, project,
                          claude ? "claude" : "codex", translator.session);
    translator.out(event("done"));
}

}  // namespace agent
