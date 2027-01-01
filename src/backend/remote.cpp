#include "remote.h"

#include <windows.h>

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "agent.h"
#include "json.h"
#include "library.h"
#include "live.h"
#include "process.h"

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
std::map<std::string, std::shared_ptr<Reply>> replies;  // By run.
constexpr ULONGLONG kKept = 10 * 60 * 1000;

constexpr const char* kProviders[] = {"claude", "codex", "opencode", "antigravity"};
constexpr const wchar_t* kPrograms[] = {L"claude", L"codex", L"opencode", L"agy"};

bool isProvider(const std::string& name) {
    return std::any_of(std::begin(kProviders), std::end(kProviders),
                       [&](const char* one) { return name == one; });
}

Response ok(const Value& value) { return {"200 OK", json::dump(value)}; }
Response problem(const std::string& why) { return ok(Value::object().set("error", why)); }

// Projects, chats, what is running, and which agents this PC has.
Response library_() {
    Value out = library::current();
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
    return ok(out);
}

// request: {source, id, project, provider, prompt, access, plan}; source and id are empty for a
// new chat, and provider is only read then.
Response send(const Value& input) {
    const std::string& prompt = input["prompt"].str();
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
        for (const Value& open : live::sessions()["sessions"].items)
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
    request.set("model", input["model"].str()).set("effort", "").set("attachments", Value::array());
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
            return true;
        });
        const std::lock_guard guard(lock);  // It may have ended with an error alone.
        if (!reply->done) {
            reply->events.push_back(Value::object().set("type", "done"));
            reply->done = true;
            reply->ended = GetTickCount64();
        }
    }).detach();
    return ok(Value::object().set("run", run));
}

Response events(const Value& input) {
    const std::lock_guard guard(lock);
    const auto found = replies.find(input["run"].str());
    if (found == replies.end()) return problem("That reply is gone.");
    const Reply& reply = *found->second;
    const size_t from = static_cast<size_t>(std::max<long long>(0, input["from"].integer()));
    Value list = Value::array();
    for (size_t i = from; i < reply.events.size() && list.items.size() < 500; ++i)
        list.add(Value(reply.events[i]));
    const bool done = reply.done && from + list.items.size() >= reply.events.size();
    return ok(Value::object().set("events", std::move(list)).set("done", done));
}

// A chat's newest messages. "have" is what the caller got last time: when nothing has changed,
// only that is said, since a phone asks every few seconds.
Response messages(const Value& input) {
    constexpr size_t kNewest = 150, kBytes = 160 << 10;
    Value all = library::messages(input["source"].str(), input["id"].str());
    for (auto& member : all.members) {
        if (member.first != "messages") continue;
        auto& items = member.second.items;
        size_t keep = 0, bytes = 0;
        while (keep < items.size() && keep < kNewest) {
            bytes += items[items.size() - 1 - keep]["text"].str().size();
            if (keep > 0 && bytes > kBytes) break;
            ++keep;
        }
        items.erase(items.begin(), items.end() - static_cast<std::ptrdiff_t>(keep));
    }
    unsigned long long hash = 14695981039346656037ull;
    for (const char c : json::dump(all))
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    const std::string have = std::to_string(hash);
    if (input["have"].str() == have) return ok(Value::object().set("same", true));
    return ok(all.set("have", have));
}

}  // namespace

Response handle(const std::string& target, const std::string& body) {
    if (target == "GET /peer/library") return library_();
    const Value input = json::parse(body);
    if (target == "POST /peer/messages") return messages(input);
    if (target == "POST /peer/send") return send(input);
    if (target == "POST /peer/events") return events(input);
    if (target == "POST /peer/type")  // Into a session open in a terminal.
        return ok(live::type(input["id"].str(), input["text"].str()));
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
