#include "remote.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "agent.h"
#include "complete.h"
#include "json.h"
#include "library.h"
#include "live.h"
#include "notices.h"
#include "process.h"
#include "providers.h"

namespace remote {
namespace {

using json::Value;

// A reply started from far away. It runs here whether or not anyone is still listening, since
// a phone drops its connection whenever it likes; the events are kept to be asked for.
struct Reply {
    std::vector<Value> events;
    std::string thread;  // source + id, once it is known.
    std::string project;
    std::string prompt;
    std::set<std::string> asking;  // Tools waiting to be allowed, by request.
    bool done = false;
    ULONGLONG ended = 0;
};

std::mutex lock;  // Guards the replies.
std::condition_variable news;  // A reply said something.
std::map<std::string, std::shared_ptr<Reply>> replies;  // By run.
constexpr ULONGLONG kKept = 10 * 60 * 1000;

constexpr const char* kProviders[] = {"claude", "codex", "opencode", "antigravity"};
constexpr const wchar_t* kPrograms[] = {L"claude", L"codex", L"opencode", L"agy"};

bool isProvider(const std::string& name) {
    return std::any_of(std::begin(kProviders), std::end(kProviders),
                       [&](const char* one) { return name == one; });
}

Response ok(const Value& value) { return {"200 OK", json::dump(value)}; }

// An answer a phone keeps asking for: when it is what the phone already has, only that is said.
Value knownOr(Value value, const std::string& have) {
    unsigned long long hash = 14695981039346656037ull;
    for (const char c : json::dump(value))
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    const std::string now = std::to_string(hash);
    if (have == now) return Value::object().set("same", true);
    return value.set("have", now);
}
Response unlessKnown(Value value, const std::string& have) {
    return ok(knownOr(std::move(value), have));
}
Response problem(const std::string& why) { return ok(Value::object().set("error", why)); }

// Projects, chats, what is running, and which agents this PC has.
Response library_(const std::string& have) {
    Value out = library::current();
    // A phone lists the newest chats only, and has no use for where their files are.
    for (auto& member : out.members) {
        if (member.first != "threads") continue;
        auto& rows = member.second.items;
        if (rows.size() > 100) rows.resize(100);
        for (Value& row : rows)
            std::erase_if(row.members, [](const auto& one) { return one.first == "file"; });
    }
    out.set("sessions", live::sessions()["sessions"]);
    Value agents = Value::array();
    for (int i = 0; i < 4; ++i)
        if (!process::find(kPrograms[i]).empty()) agents.add(kProviders[i]);
    out.set("agents", std::move(agents));
    Value running = Value::array();
    const std::lock_guard guard(lock);
    for (const auto& [run, reply] : replies) {
        if (reply->done) continue;
        Value one = Value::object();
        one.set("run", run).set("thread", reply->thread).set("project", reply->project);
        one.set("asking", !reply->asking.empty()).set("prompt", reply->prompt);
        running.add(std::move(one));
    }
    out.set("running", std::move(running));
    return unlessKnown(std::move(out), have);
}

constexpr size_t kMostPicture = 6 << 20;

// {name, data}: a picture from the phone, as base64. Answers with where it was put.
Response upload(const Value& input) {
    namespace fs = std::filesystem;
    const std::string& text = input["data"].str();
    std::string bytes;
    bytes.reserve(text.size() / 4 * 3);
    unsigned held = 0, bits = 0;
    for (const char c : text) {
        int value = -1;
        if (c >= 'A' && c <= 'Z') value = c - 'A';
        else if (c >= 'a' && c <= 'z') value = c - 'a' + 26;
        else if (c >= '0' && c <= '9') value = c - '0' + 52;
        else if (c == '+') value = 62;
        else if (c == '/') value = 63;
        else continue;
        held = (held << 6 | static_cast<unsigned>(value)) & 0xffffff;
        if ((bits += 6) >= 8) bytes += static_cast<char>(held >> (bits -= 8) & 0xff);
    }
    // Only pictures, told by how they start, under a name made here.
    const char* ending = bytes.starts_with("\xFF\xD8\xFF") ? ".jpg"
                         : bytes.starts_with("\x89PNG\r\n")  ? ".png"
                                                             : nullptr;
    if (!ending || bytes.size() > kMostPicture) return problem("That picture can't be sent.");
    static unsigned long long number = 0;
    const fs::path folder = agent::attachmentsFolder() /
                            ("phone-" + std::to_string(GetTickCount64()) + "-" + std::to_string(++number));
    std::error_code error;
    fs::create_directories(folder, error);
    const fs::path file = folder / (std::string("photo") + ending);
    std::ofstream out(file, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) return problem("The PC couldn't save that picture.");
    const std::u8string path = file.u8string();
    return ok(Value::object().set("path", std::string(path.begin(), path.end())));
}

// The named files that really are the app's own copies.
std::vector<std::string> attached(const Value& input) {
    namespace fs = std::filesystem;
    std::vector<std::string> files;
    std::error_code error;
    const std::wstring root = fs::weakly_canonical(agent::attachmentsFolder(), error).wstring() + L"\\";
    for (const Value& entry : input["attachments"].items) {
        const std::string& path = entry.str();
        const fs::path file(std::u8string(path.begin(), path.end()));
        if (files.size() < 10 && fs::weakly_canonical(file, error).wstring().starts_with(root) &&
            fs::is_regular_file(file, error))
            files.push_back(path);
    }
    return files;
}

// The message with its files named at the end, as the PC app writes it.
std::string withFiles(std::string prompt, const std::vector<std::string>& files) {
    if (files.empty()) return prompt;
    if (prompt.empty()) prompt = "Look at the attached files.";
    prompt += "\n\nAttached files:";
    for (const std::string& file : files) prompt += "\n" + file;
    return prompt;
}

// What can be chosen for each agent. Asking the tools takes seconds, so the answer is kept.
Response options() {
    static std::mutex guard;
    static std::string kept;
    static ULONGLONG made = 0;
    const std::lock_guard hold(guard);
    if (kept.empty() || GetTickCount64() - made > 5 * 60 * 1000) {
        const Value all = providers::models(library::codexModels());
        Value models = Value::object();
        models.set("claude", Value(all["claude"])).set("codex", Value(all["models"]));
        models.set("opencode", Value(all["opencode"])).set("antigravity", Value(all["antigravity"]));
        kept = json::dump(Value::object().set("models", std::move(models)));
        made = GetTickCount64();
    }
    return {"200 OK", kept};
}

// request: {source, id, project, provider, prompt, attachments, model, effort, access, plan};
// source and id are empty for a new chat, and provider is only read then.
Response send(const Value& input) {
    const std::vector<std::string> files = attached(input);
    const std::string prompt = withFiles(input["prompt"].str(), files);
    if (prompt.empty() || prompt.size() > 100000) return problem("Write a message first.");
    const std::string& source = input["source"].str();
    const std::string& id = input["id"].str();

    std::string provider = input["provider"].str();
    std::string session, project = input["project"].str();
    if (!id.empty()) {
        // The folder and the session come from this PC's own list, never from the caller.
        bool found = false;
        const Value library = library::current();
        for (const Value& thread : library["threads"].items) {
            if (thread["source"].str() != source || thread["id"].str() != id) continue;
            project = thread["project"].str();
            found = true;
        }
        const Value terminals = live::sessions();
        for (const Value& open : terminals["sessions"].items)
            if (open["id"].str() == id)
                return problem("This chat is open in a terminal on your PC. Send it there.");
        if (!found) return problem("That chat isn't on this PC any more.");
        const std::string own = source == "claude-app" ? "claude" : source;
        if (isProvider(own)) {
            provider = own, session = id;
        } else {
            const Value resume = library::messages(source, id)["resume"];
            if (isProvider(resume["provider"].str()))
                provider = resume["provider"].str(), session = resume["id"].str();
            else
                provider = "claude";
        }
    }
    if (!isProvider(provider)) return problem("Pick an agent.");

    static unsigned long long number = 0;
    std::string run;
    auto reply = std::make_shared<Reply>();
    reply->thread = source + id;
    reply->project = project;
    reply->prompt = prompt;
    {
        const std::lock_guard guard(lock);
        const ULONGLONG now = GetTickCount64();
        std::erase_if(replies, [&](const auto& one) {
            return one.second->done && now - one.second->ended > kKept;
        });
        for (const auto& [other, going] : replies)
            if (!going->done && !id.empty() && going->thread == source + id)
                return problem("This chat is still replying.");
        run = "away-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++number);
        replies[run] = reply;
    }

    Value request = Value::object();
    request.set("run", run).set("provider", provider).set("session", session);
    request.set("project", project).set("prompt", prompt);
    Value paths = Value::array();
    for (const std::string& file : files) paths.add(file);
    request.set("model", input["model"].str()).set("effort", input["effort"].str());
    request.set("attachments", std::move(paths));
    request.set("access", std::clamp<long long>(input["access"].integer(), 0, 2));
    request.set("plan", input["plan"].truth());
    if (!id.empty())
        request.set("thread", Value::object().set("source", source).set("id", id));

    std::thread([request, reply, source, id] {
        agent::send(request, [&](const Value& event) {
            const std::lock_guard guard(lock);
            const std::string& type = event["type"].str();
            if (type == "session" && id.empty())
                reply->thread = request["provider"].str() + event["id"].str();
            reply->events.push_back(event);
            if (type == "ask") reply->asking.insert(event["id"].str());
            if (type == "done") reply->done = true, reply->ended = GetTickCount64();
            news.notify_all();
            return true;
        });
        const std::lock_guard guard(lock);  // It may have ended with an error alone.
        if (!reply->done) {
            reply->events.push_back(Value::object().set("type", "done"));
            reply->done = true;
            reply->ended = GetTickCount64();
            news.notify_all();
        }
    }).detach();
    return ok(Value::object().set("run", run));
}

// With "wait", the answer is held until there is something new to say, so words reach the
// phone as they are written.
Response events(const Value& input) {
    std::unique_lock guard(lock);
    const auto found = replies.find(input["run"].str());
    if (found == replies.end()) return problem("That reply is gone.");
    const std::shared_ptr<Reply> held = found->second;  // It may be forgotten while waiting.
    const Reply& reply = *held;
    const size_t from = static_cast<size_t>(std::max<long long>(0, input["from"].integer()));
    const auto wait = std::chrono::milliseconds(std::clamp<long long>(input["wait"].integer(), 0, 15000));
    news.wait_for(guard, wait, [&] { return reply.done || reply.events.size() > from; });
    Value list = Value::array();
    for (size_t i = from; i < reply.events.size() && list.items.size() < 500; ++i)
        list.add(Value(reply.events[i]));
    const bool done = reply.done && from + list.items.size() >= reply.events.size();
    return ok(Value::object().set("events", std::move(list)).set("done", done));
}

// A Claude Code session writes a message down only once it is whole. Until then its words are
// on the terminal's screen: this reads the newest reply there, and the line that says it is
// working. Claude marks its own words with a white dot, and indents what follows by two.
Value onScreen(const std::string& id) {
    const Value screen = live::screen(id);
    std::vector<std::string> rows;
    std::vector<bool> words;  // Starts a reply.
    const std::string dot = "\xE2\x97\x8F";
    for (const Value& row : screen["rows"].items) {
        std::string line;
        for (const Value& part : row.items)
            if (!part.items.empty()) line += part.items[0].str();
        words.push_back(line.starts_with(dot) && !row.items.empty() && row.items[0].items.size() > 1 &&
                        row.items[0].items[1].integer() == 15);
        rows.push_back(std::move(line));
    }
    // The spinner's line, such as "* Puttering... (10s - 1k tokens)", ends the conversation.
    size_t end = rows.size();
    std::string activity;
    for (size_t i = rows.size(); i-- > 0;) {
        const size_t dots = rows[i].find("\xE2\x80\xA6");
        const size_t word = rows[i].find(' ');
        if (dots == std::string::npos || dots > 60 || rows[i].find('(', dots) == std::string::npos ||
            word == std::string::npos || word == 0 || word > 6 || word >= dots)
            continue;
        activity = rows[i].substr(word + 1);
        end = i;
        break;
    }
    // Back from there over the indented lines to the dot they hang from.
    std::string text;
    if (end < rows.size()) {
        std::vector<std::string> lines;
        size_t i = end;
        bool found = false;
        while (i-- > 0) {
            const std::string& line = rows[i];
            if (words[i]) {
                size_t from = dot.size();
                while (from < line.size() && line[from] == ' ') ++from;
                lines.push_back(line.substr(from));
                found = true;
                break;
            }
            if (!line.empty() && !line.starts_with("  ")) break;  // Something else's dot or box.
            if (line.find("\xE2\x8E\xBF") != std::string::npos) break;  // A tool's output.
            lines.push_back(line.empty() ? line : line.substr(2));
        }
        // Without a dot it may be the rest of a reply whose start has scrolled away.
        if (found || i == static_cast<size_t>(-1)) {
            std::reverse(lines.begin(), lines.end());
            bool joins = false;  // The terminal wrapped these; put the sentences back together.
            for (const std::string& line : lines) {
                const bool own = line.empty() || line[0] == ' ' || line[0] == '-' || line[0] == '|' ||
                                 (line.size() > 1 && line[0] >= '0' && line[0] <= '9' && line[1] == '.');
                if (!text.empty()) text += joins && !own ? " " : "\n";
                text += line;
                joins = !line.empty() && line.size() > 50;
            }
            while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
        }
    }
    return Value::object().set("activity", activity).set("text", text);
}

// A chat's newest messages. A phone starts with a few and asks for more if they are wanted.
Response messages(const Value& input) {
    const long long asked = input["limit"].integer();
    const size_t most = static_cast<size_t>(std::clamp<long long>(asked > 0 ? asked : 150, 10, 600));
    const size_t budget = std::min<size_t>(most << 10, 400 << 10);
    Value all = library::messages(input["source"].str(), input["id"].str());
    bool more = false;
    for (auto& member : all.members) {
        if (member.first != "messages") continue;
        auto& items = member.second.items;
        size_t keep = 0, bytes = 0;
        while (keep < items.size() && keep < most) {
            bytes += items[items.size() - 1 - keep]["text"].str().size();
            if (keep > 0 && bytes > budget) break;
            ++keep;
        }
        more = keep < items.size();
        items.erase(items.begin(), items.end() - static_cast<std::ptrdiff_t>(keep));
    }
    all.set("more", more);
    Value out = knownOr(std::move(all), input["have"].str());
    if (input["screen"].truth()) {  // The phone is looking at a session open in a terminal.
        const Value open = live::sessions();
        for (const Value& session : open["sessions"].items) {
            if (session["id"].str() != input["id"].str()) continue;
            const std::string& status = session["status"].str();
            Value screen = status == "busy" ? onScreen(input["id"].str()) : Value::object();
            out.set("status", status).set("screen", std::move(screen));
        }
    }
    return ok(out);
}

}  // namespace

Response handle(const std::string& target, const std::string& body) {
    const Value input = json::parse(body);
    if (target == "GET /peer/library") return library_("");
    if (target == "POST /peer/library") return library_(input["have"].str());
    if (target == "POST /peer/messages") return messages(input);
    if (target == "POST /peer/send") return send(input);
    if (target == "POST /peer/events") return events(input);
    if (target == "POST /peer/type")  // Into a session open in a terminal.
        return ok(live::type(input["id"].str(), withFiles(input["text"].str(), attached(input))));
    if (target == "POST /peer/upload") return upload(input);
    if (target == "GET /peer/options") return options();
    if (target == "POST /peer/complete")  // What @, $ and / can offer.
        return ok(complete::list(input["project"].str(), input["provider"].str()));
    if (target == "POST /peer/watch")
        return ok(notices::watch(input["after"].integer(), static_cast<int>(input["wait"].integer())));
    // Only replies started from away can be answered or stopped from away.
    const std::string& run = input["run"].str();
    if (target == "POST /peer/answer" || target == "POST /peer/stop") {
        {
            const std::lock_guard guard(lock);
            const auto found = replies.find(run);
            if (found == replies.end()) return problem("That reply is gone.");
            // Noted in the events, so a phone that reads them again knows it was answered.
            if (target == "POST /peer/answer" && found->second->asking.erase(input["id"].str()))
                found->second->events.push_back(
                    Value::object().set("type", "answered").set("id", input["id"].str()));
        }
        if (target == "POST /peer/stop") agent::stop(run);
        else agent::answer(run, input["id"].str(), input["allow"].truth());
        return ok(Value::object());
    }
    return {};
}

}  // namespace remote
