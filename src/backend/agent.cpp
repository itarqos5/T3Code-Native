#include "agent.h"

#include <cctype>
#include <cstring>
#include <vector>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>

#include "checkpoint.h"
#include "library.h"
#include "notices.h"
#include "process.h"

namespace agent {
namespace {

using json::Value;

std::mutex lock;
std::set<std::string> stopped;  // Runs the user asked to stop.
std::set<std::string> replying;  // Sessions a reply is being written to.

// Keeps two replies out of one session, such as one from this PC and one from a phone.
struct Claim {
    std::string session;
    bool mine = false;
    explicit Claim(const std::string& id) : session(id) {
        const std::lock_guard guard(lock);
        mine = session.empty() || replying.insert(session).second;
    }
    ~Claim() {
        const std::lock_guard guard(lock);
        if (mine && !session.empty()) replying.erase(session);
    }
};
std::map<std::string, std::vector<std::pair<std::string, bool>>> answers;  // By run: request, allowed.

std::vector<std::pair<std::string, bool>> answersFor(const std::string& run) {
    const std::lock_guard guard(lock);
    const auto found = answers.find(run);
    if (found == answers.end()) return {};
    auto out = std::move(found->second);
    answers.erase(found);
    return out;
}

bool write(HANDLE pipe, const std::string& text) {
    DWORD written = 0;
    return pipe && WriteFile(pipe, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

// Tells Claude Code whether it may use a tool it asked about.
std::string permission(const std::string& request, bool allow, const Value& input,
                       const std::string& why, const char* mode = nullptr) {
    Value answer = Value::object();
    answer.set("behavior", allow ? "allow" : "deny");
    if (allow) answer.set("updatedInput", input);
    else answer.set("message", why);
    if (allow && mode) {  // An approved plan: carry on under the chosen access.
        Value change = Value::object();
        change.set("type", "setMode").set("mode", mode).set("destination", "session");
        answer.set("updatedPermissions", Value::array().add(std::move(change)));
    }
    Value response = Value::object();
    response.set("subtype", "success").set("request_id", request).set("response", std::move(answer));
    Value line = Value::object();
    line.set("type", "control_response").set("response", std::move(response));
    return json::dump(line) + "\n";
}

bool stopRequested(const std::string& run) {
    const std::lock_guard guard(lock);
    return stopped.erase(run) > 0;
}

enum Tool { kClaude, kCodex, kOpenCode, kAntigravity };
constexpr const char* kToolIds[] = {"claude", "codex", "opencode", "antigravity"};
constexpr const wchar_t* kPrograms[] = {L"claude", L"codex", L"opencode", L"agy"};
constexpr const char* kToolNames[] = {"Claude Code", "Codex", "OpenCode", "Antigravity"};
constexpr const char* kClaudeModes[] = {"default", "acceptEdits", "bypassPermissions"};  // By access.

int toolOf(const std::string& id) {
    for (int i = 0; i < 4; ++i)
        if (id == kToolIds[i]) return i;
    return -1;
}

// Model names, effort levels and session ids go on a command line, so keep them plain. OpenCode's
// models are "provider/model", which needs a slash and a colon too.
bool plain(const std::string& s, const char* extra = "") {
    if (s.size() > 80) return false;
    for (const char c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' ||
              c == '[' || c == ']' || (c && strchr(extra, c))))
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

std::set<std::string> halted;  // Runs that were stopped, which need no notice.

}  // namespace

std::filesystem::path attachmentsFolder() {
    wchar_t value[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"T3N_DATA_DIR", value, MAX_PATH);
    if (length > 0 && length < MAX_PATH) return std::filesystem::path(value) / "attachments";
    length = GetEnvironmentVariableW(L"APPDATA", value, MAX_PATH);
    return length > 0 && length < MAX_PATH ? std::filesystem::path(value) / "T3Native" / "attachments"
                                           : std::filesystem::path();
}

namespace {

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

// The attached files that are the app's own copies, so nothing else is opened to the agent.
std::vector<std::string> attached(const Value& request) {
    std::vector<std::string> files;
    std::error_code error;
    const auto root = std::filesystem::weakly_canonical(attachmentsFolder(), error).wstring() + L"\\";
    for (const Value& entry : request["attachments"].items) {
        const std::string& path = entry.str();
        const std::filesystem::path file(std::u8string(path.begin(), path.end()));
        const std::wstring full = std::filesystem::weakly_canonical(file, error).wstring();
        // % would be read as a variable by a .cmd script.
        if (full.starts_with(root) && path.find_first_of("\"%") == std::string::npos) files.push_back(path);
    }
    return files;
}

// The app's pipe for its browser, or nothing. It goes on a command line, so it is checked.
std::string browserPipe(const Value& request) {
    const std::string& pipe = request["browser"].str();
    const std::string prefix = "\\\\.\\pipe\\T3Native-browser-";
    if (!pipe.starts_with(prefix) || !plain(pipe.substr(prefix.size()))) return {};
    return pipe;
}

std::wstring thisProgram() {
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return length > 0 && length < MAX_PATH ? std::wstring(path, length) : std::wstring();
}

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// The arguments that hand the agent the app's browser as an MCP server. Claude reads them from a
// file, which is written to config and removed after the reply.
std::wstring browserTools(int tool, const Value& request, std::filesystem::path& config) {
    const std::string pipe = browserPipe(request);
    const std::wstring program = thisProgram();
    if (pipe.empty() || program.empty() || (tool != kClaude && tool != kCodex)) return {};
    if (tool == kCodex) {
        // TOML's literal strings, so that the backslashes of paths stay as they are.
        if (program.find_first_of(L"'%\"") != std::wstring::npos) return {};
        const std::wstring key = L" -c \"mcp_servers.t3_browser.";
        std::wstring options = key + L"command='" + program + L"'\"" + key + L"args=['--browser-mcp','" +
                               process::widen(pipe) + L"']\"";
        // Codex can't stop to ask here, so restricted access leaves only what it allows by itself.
        if (request["access"].integer() > 0 && !request["plan"].truth())
            options += key + L"default_tools_approval_mode='approve'\"";
        return options;
    }
    const std::filesystem::path folder = attachmentsFolder().parent_path();
    const std::string& run = request["run"].str();
    if (folder.empty() || run.empty() || !plain(run)) return {};
    Value server = Value::object();
    server.set("type", "stdio").set("command", utf8(std::filesystem::path(program)));
    server.set("args", Value::array().add("--browser-mcp").add(pipe));
    Value all = Value::object();
    all.set("mcpServers", Value::object().set("t3_browser", std::move(server)));
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    config = folder / ("browser-mcp-" + run + ".json");
    std::ofstream(config, std::ios::binary | std::ios::trunc) << json::dump(all);
    // Looking at the page needs no approval; doing anything in it follows the access setting.
    return L" --mcp-config \"" + config.wstring() +
           L"\" --allowedTools mcp__t3_browser__read,mcp__t3_browser__screenshot";
}

// "mcp__t3_browser__click" reads as "Browser click".
std::string friendly(const std::string& name) {
    const std::string prefix = "mcp__t3_browser__";
    return name.starts_with(prefix) ? "Browser " + name.substr(prefix.size()) : name;
}

std::wstring arguments(int tool, const Value& request, const std::string& prompt) {
    const std::string& session = request["session"].str();
    const std::string& model = request["model"].str();
    const std::string& effort = request["effort"].str();
    int access = static_cast<int>(request["access"].integer());
    if (access < 0 || access > 2) access = 0;
    const bool plan = request["plan"].truth();  // Propose first, change nothing.
    std::string line;
    if (tool == kClaude) {
        // Messages go in as JSON too, so that it can ask before using a tool and be answered.
        line = "-p --input-format stream-json --output-format stream-json --verbose"
               " --include-partial-messages --permission-prompt-tool stdio --permission-mode ";
        line += plan ? "plan" : kClaudeModes[access];
        // Lets an approved plan carry on with full access.
        if (plan && access == 2) line += " --allow-dangerously-skip-permissions";
        if (!model.empty()) line += " --model " + model;
        if (!effort.empty()) line += " --effort " + effort;
        if (!session.empty()) line += " --resume " + session;
    } else if (tool == kCodex) {
        const char* sandboxes[] = {"read-only", "workspace-write", "danger-full-access"};
        line = session.empty() ? "exec" : "exec resume";
        line += pictures(request);
        line += " --json --skip-git-repo-check -c sandbox_mode=";
        line += sandboxes[plan ? 0 : access];
        if (!model.empty()) line += " -m " + model;
        if (!effort.empty()) line += " --effort " + effort;
        if (!session.empty()) line += " " + session;
        line += " -";  // The message arrives on stdin, never on the command line.
    } else if (tool == kOpenCode) {
        line = "run";
        for (const std::string& file : attached(request)) line += " -f \"" + file + "\"";
        line += " --format json";
        if (plan || access == 0) line += " --agent plan";
        else if (access == 2) line += " --auto";
        if (!model.empty()) line += " -m " + model;
        if (!effort.empty()) line += " --variant " + effort;
        if (!session.empty()) line += " -s " + session;  // The message arrives on stdin.
    } else {
        line = "--output-format stream-json --print-timeout 60m";
        line += plan || access == 0 ? " --mode plan" : " --mode accept-edits";
        if (!plan && access == 2) line += " --dangerously-skip-permissions";
        if (!model.empty()) line += " --model " + model;
        if (!effort.empty()) line += " --effort " + effort;
        if (!session.empty()) line += " --conversation " + session;
    }
    std::wstring wide = process::widen(line);
    // Antigravity takes the message as an argument, quoted; it is a program, not a script.
    if (tool == kAntigravity) wide += L" --print " + process::quote(prompt);
    std::error_code error;
    const std::filesystem::path folder = attachmentsFolder();
    if ((tool == kClaude || tool == kAntigravity) &&
        std::filesystem::is_directory(folder, error))  // Attached now or earlier.
        wide += L" --add-dir \"" + folder.wstring() + L"\"";
    return wide;
}

// Turns each tool's own output into the app's events.
struct Translator {
    int which;
    const std::function<bool(const Value&)>& emit;
    std::string session;
    bool said = false;    // Some reply text was shown.
    bool failed = false;  // An error was already reported.
    bool alive = true;
    bool planned = false;  // Claude's plan is already in the reply.

    void out(const Value& value) { alive = alive && emit(value); }

    void error(const std::string& text) {
        failed = true;
        out(event("error", text));
    }

    // Claude hands its plan to a tool; it reads as part of the reply.
    void plan(const Value& input) {
        const std::string& text = input["plan"].str();
        if (planned || text.empty()) return;
        planned = true;
        if (said) out(event("break"));
        said = true;
        out(event("text", text));
    }

    // A step, by its id when its end will be reported too.
    void tool(const std::string& name, const Value& input, const std::string& id = {}) {
        std::string what;
        for (const char* key : {"file_path", "filePath", "description", "command", "pattern", "path", "url"})
            if (what.empty()) what = input[key].str();
        const std::string shown = friendly(name);
        Value value = event("tool", shorten(what.empty() ? shown : shown + "  " + what));
        if (!id.empty() && (name == "Bash" || name == "PowerShell" || name == "Agent" || name == "Task"))
            value.set("id", id);
        if (name == "Agent" || name == "Task") value.set("agent", true);
        out(value);
    }

    void claudeLine(const Value& line) {
        const std::string& type = line["type"].str();
        // What a subagent says and does belongs on its card, not in the reply.
        if (!line["parent_tool_use_id"].str().empty()) return;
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
                if (part["type"].str() != "tool_use") continue;
                else if (part["name"].str() == "ExitPlanMode")
                    plan(part["input"]);
                else
                    tool(part["name"].str(), part["input"], part["id"].str());
        } else if (type == "user") {
            for (const Value& part : line["message"]["content"].items)
                if (part["type"].str() == "tool_result")
                    out(event("tool_done", part["tool_use_id"].str()));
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
            Value value = event("tool", shorten("Run  " + item["command"].str()));
            value.set("id", item["id"].str());
            out(value);
        } else if (type == "item.completed" && kind == "command_execution") {
            out(event("tool_done", item["id"].str()));
        } else if (type == "item.completed" && kind == "file_change") {
            for (const Value& change : item["changes"].items)
                out(event("tool", shorten("Edit  " + change["path"].str())));
        } else if (type == "item.started" && kind == "mcp_tool_call") {
            const std::string& server = item["server"].str();
            const std::string name = server == "t3_browser" ? "Browser " : server + " ";
            out(event("tool", shorten(name + item["tool"].str())));
        } else if (type == "turn.failed") {
            error(line["error"]["message"].str());
        }
    }

    void openCodeLine(const Value& line) {
        const std::string& type = line["type"].str();
        const Value& part = line["part"];
        if (!line["sessionID"].str().empty()) session = line["sessionID"].str();
        if (type == "text") {
            if (said) out(event("break"));
            said = true;
            out(event("text", part["text"].str()));
        } else if (type == "tool_use") {
            tool(part["tool"].str(), part["state"]["input"]);
        } else if (type == "error") {
            const std::string& why = line["error"]["data"]["message"].str();
            error(why.empty() ? "OpenCode reported an error." : why);
        }
    }

    // The first value of this name anywhere inside: Antigravity nests its step details.
    static const Value* find(const Value& in, const char* key) {
        for (const auto& [name, value] : in.members) {
            if (name == key) return &value;
            if (const Value* deeper = find(value, key)) return deeper;
        }
        return nullptr;
    }

    std::string lastStep;

    void antigravityLine(const Value& line) {
        const std::string& kind = line["event"].str();
        if (!line["conversation_id"].str().empty()) session = line["conversation_id"].str();
        if (kind == "step_update") {
            const Value& step = line["step_update"];
            if (const Value* delta = find(step, "text_delta"); delta && !delta->str().empty()) {
                said = true;
                out(event("text", delta->str()));
            }
            const Value* name = find(step, "tool_name");
            if (name && !name->str().empty()) {
                const Value* index = find(step, "step_index");
                const std::string key = name->str() + std::to_string(index ? index->integer() : -1);
                if (key != lastStep) {
                    lastStep = key;
                    if (said) out(event("break"));
                    out(event("tool", shorten(name->str())));
                }
            }
        } else if (kind == "result") {
            const Value& result = line["result"];
            if (!result["conversation_id"].str().empty()) session = result["conversation_id"].str();
            if (!said && !result["response"].str().empty()) {
                said = true;
                out(event("text", result["response"].str()));
            }
            if (result["status"].str() == "ERROR") {
                const std::string& why = result["error"].str();
                error(why.empty() ? "Antigravity reported an error." : why);
            }
        }
    }

    void line(const Value& value) {
        if (which == kClaude) claudeLine(value);
        else if (which == kCodex) codexLine(value);
        else if (which == kOpenCode) openCodeLine(value);
        else antigravityLine(value);
    }
};

}  // namespace

void stop(const std::string& run) {
    const std::lock_guard guard(lock);
    stopped.insert(run);
    halted.insert(run);
}

void answer(const std::string& run, const std::string& request, bool allow) {
    const std::lock_guard guard(lock);
    answers[run].emplace_back(request, allow);
}

namespace {

void reply(const Value& request, const std::function<bool(const Value&)>& emit) {
    const int tool = toolOf(request["provider"].str());
    const std::string& run = request["run"].str();
    const std::string& project = request["project"].str();
    const std::string& prompt = request["prompt"].str();
    Translator translator{tool, emit, {}};

    if (tool < 0 || !plain(request["session"].str()) ||
        !plain(request["model"].str(), tool == kOpenCode ? "/:" : "") ||
        !plain(request["effort"].str()) || prompt.empty())
        return translator.error("That request isn't valid.");
    if (!library::knownProject(project))
        return translator.error("That folder isn't in your project list.");
    const std::wstring program = process::find(kPrograms[tool]);
    if (program.empty()) return translator.error(std::string(kToolNames[tool]) + " isn't installed.");
    const Claim claim(request["session"].str());
    if (!claim.mine) return translator.error("This chat is already replying, maybe to your phone.");
    if (tool == kAntigravity && (program.ends_with(L".cmd") || prompt.size() > 24000))
        return translator.error(prompt.size() > 24000 ? "That message is too long for Antigravity."
                                                      : "Pick agy.exe in Settings, not a script.");
    // A thread from a tool that can't be continued gets a new session that is told what was said.
    const std::string& from = request["thread"]["source"].str();
    std::string input = prompt;
    if (request["session"].str().empty() && !from.empty() && toolOf(from) < 0 && from != "claude-app")
        input = library::context(from, request["thread"]["id"].str()) + prompt;
    if (tool == kAntigravity && input.size() > 24000) input = prompt;  // Too long for its argument.
    if (tool == kCodex && request["plan"].truth())
        input += "\n\n(Plan only: reply with your plan and don't change anything yet.)";

    // What the folder holds now, to show what this reply changes and to go back to.
    const checkpoint::Turn turn = checkpoint::begin(project, kToolIds[tool], request["session"].str());
    std::filesystem::path config;
    std::wstring command = arguments(tool, request, input);
    const std::wstring browser = browserTools(tool, request, config);
    // Codex reads a trailing "-" as "the message is on stdin", so its options go before it.
    if (tool == kCodex && command.ends_with(L" -")) command.insert(command.size() - 2, browser);
    else command += browser;
    auto child = process::start(program, command, true, process::widen(project));
    if (!child) return translator.error("Couldn't start the command line tool.");
    if (tool == kAntigravity) input.clear();
    const bool talks = tool == kClaude;  // Stays open for questions until the reply is done.
    if (talks) {
        Value message = Value::object();
        message.set("role", "user").set("content", input);
        Value first = Value::object();
        first.set("type", "user").set("message", std::move(message));
        input = json::dump(first) + "\n";
    }
    write(child->input, input);
    const auto finishInput = [&] {  // Tells the tool nothing more is coming.
        if (child->input) CloseHandle(child->input);
        child->input = nullptr;
    };
    if (!talks) finishInput();
    std::map<std::string, Value> asked;  // Waiting for the user: request id and the tool's input.
    std::set<std::string> plans;         // Of those, the ones asking to start on a plan.
    int access = static_cast<int>(request["access"].integer());
    if (access < 0 || access > 2) access = 0;

    std::string pending;
    std::string noise;  // Lines that aren't events; they explain a failure.
    // A reply continues the thread it was written in, whatever tool that thread came from.
    const std::string keptId = request["thread"]["id"].str();
    const std::string keptSource = !keptId.empty() ? request["thread"]["source"].str()
                                   : kToolIds[tool];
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
            const std::string& type = line["type"].str();
            if (talks && type == "control_request") {
                const Value& ask = line["request"];
                const std::string& id = line["request_id"].str();
                const std::string& name = ask["tool_name"].str();
                if (ask["subtype"].str() != "can_use_tool" || name == "AskUserQuestion") {
                    write(child->input, permission(id, false, {},
                                                   "Put the question in your reply and wait for the answer."));
                    continue;
                }
                asked[id] = ask["input"];
                if (name == "ExitPlanMode") {
                    translator.plan(ask["input"]);
                    plans.insert(id);
                }
                std::string detail;
                for (const char* key : {"command", "file_path", "url", "pattern", "path", "description"})
                    if (detail.empty()) detail = ask["input"][key].str();
                if (detail.empty()) detail = json::dump(ask["input"]);
                if (detail.size() > 4000) detail.resize(4000);
                Value out = event("ask");
                out.set("id", id).set("tool", friendly(name)).set("detail", detail);
                out.set("about", ask["input"]["description"].str());
                translator.out(out);
                continue;
            }
            if (talks && type == "result") finishInput();
            translator.line(line);
            if (!announced && !translator.session.empty()) {
                announced = true;
                library::remember(keptSource, keptId.empty() ? translator.session : keptId,
                                  prompt, project, kToolIds[tool], translator.session);
                Value started = event("session");
                started.set("id", translator.session);
                translator.out(started);
            }
        }
        if (exited) break;
        for (const auto& [id, allow] : answersFor(run)) {
            const auto found = asked.find(id);
            if (found == asked.end()) continue;
            const bool plan = plans.erase(id) > 0;
            write(child->input,
                  permission(id, allow, found->second,
                             plan ? "The user wants to keep planning. Stop and wait for what they say."
                                  : "The user declined this.",
                             plan ? kClaudeModes[access] : nullptr));
            asked.erase(found);
        }
        if (stopRequested(run)) {
            cancelled = true;
            break;
        }
    }

    DWORD code = 1;
    GetExitCodeProcess(child->process, &code);
    child->close();  // Kills the whole process tree if it is still running.
    std::error_code ignored;
    if (!config.empty()) std::filesystem::remove(config, ignored);
    if (!cancelled && code != 0 && !translator.failed)
        translator.error(noise.empty() ? "The tool stopped with an error." : noise);
    if (announced) {
        library::remember(keptSource, keptId.empty() ? translator.session : keptId, prompt, project,
                          kToolIds[tool], translator.session);
        checkpoint::end(turn, keptSource, keptId.empty() ? translator.session : keptId,
                        translator.session);
    }
    translator.out(event("done"));
}

}  // namespace

// A reply, and the notices for when it wants something or is over.
void send(const Value& request, const std::function<bool(const Value&)>& emit) {
    const std::string& run = request["run"].str();
    const char* from = run.starts_with("away-") ? "phone" : "app";
    std::string source = request["thread"]["source"].str(), id = request["thread"]["id"].str();
    const std::string& asked = request["prompt"].str();  // Without the paths of attached files.
    const std::string about = notices::brief(asked.substr(0, asked.find("\n\nAttached files:\n")), 60);
    std::string said;
    bool failed = false;
    reply(request, [&](const Value& event) {
        const std::string& type = event["type"].str();
        if (type == "session" && id.empty()) {
            source = request["provider"].str(), id = event["id"].str();
        } else if (type == "text") {
            if (said.size() < 600) said += event["text"].str();
        } else if (type == "tool" || type == "break") {
            said.clear();  // The last words are the ones worth showing.
        } else if (type == "error") {
            failed = true;
            said = event["text"].str();
        } else if (type == "ask") {
            notices::add(from, "Needs your approval: " + about,
                         event["tool"].str() + ": " + notices::brief(event["detail"].str(), 160),
                         source, id);
        }
        return emit(event);
    });
    {
        const std::lock_guard guard(lock);
        if (halted.erase(run)) return;
    }
    notices::add(from, (failed ? "Failed: " : "Finished: ") + about, notices::brief(said, 200), source, id);
}

}  // namespace agent
