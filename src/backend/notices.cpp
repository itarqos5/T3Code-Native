#include "notices.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>

#include "library.h"
#include "live.h"

namespace notices {
namespace {

using json::Value;

std::mutex lock;  // Guards all of the below.
std::condition_variable news;
std::deque<Value> feed;
long long newest = 0;
std::map<std::string, std::string> states;  // Each terminal session's status when last looked.
ULONGLONG looked = 0;

// A session in a terminal says nothing by itself, so its status is compared with the last look.
void look() {
    {
        const std::lock_guard guard(lock);
        const ULONGLONG now = GetTickCount64();
        if (now - looked < 1500) return;
        if (now - looked > 60000) states.clear();  // Too long ago to call anything news.
        looked = now;
    }
    const Value sessions = live::sessions();
    for (const Value& session : sessions["sessions"].items) {
        if (!session["canType"].truth()) continue;
        const std::string& id = session["id"].str();
        const std::string& status = session["status"].str();
        std::string before;
        {
            const std::lock_guard guard(lock);
            before = states[id];
            states[id] = status;
        }
        if (before.empty() || before == status) continue;
        std::string name = session["name"].str();
        if (name.empty()) name = "Terminal session";
        if (status == "waiting") {
            add("terminal", "Needs you: " + name, session["waitingFor"].str(), "claude", id);
        } else if (status == "idle" && before == "busy") {
            std::string last;
            const Value chat = library::messages("claude", id);
            const auto& messages = chat["messages"].items;
            for (auto it = messages.rbegin(); it != messages.rend(); ++it) {
                if ((*it)["role"].str() == "user") break;
                if ((*it)["role"].str() != "assistant") continue;
                last = (*it)["text"].str();
                break;
            }
            add("terminal", "Finished: " + name, brief(last, 200), "claude", id);
        }
    }
}

}  // namespace

std::string brief(const std::string& text, size_t most) {
    std::string out;
    for (const char c : text) {
        if (c == '#' || c == '*' || c == '`' || c == '\r') continue;
        const bool space = c == '\n' || c == '\t' || c == ' ';
        if (space && (out.empty() || out.back() == ' ')) continue;
        out += space ? ' ' : c;
        if (out.size() > most + 4) break;
    }
    if (out.size() > most) {
        size_t cut = most;
        while (cut > 0 && (out[cut] & 0xC0) == 0x80) --cut;
        out = out.substr(0, cut) + "\xE2\x80\xA6";
    }
    return out;
}

void add(const char* from, const std::string& title, const std::string& text,
         const std::string& source, const std::string& id) {
    const std::lock_guard guard(lock);
    Value one = Value::object();
    one.set("n", ++newest).set("from", from).set("title", title).set("text", text);
    one.set("source", source).set("id", id);
    feed.push_back(std::move(one));
    if (feed.size() > 50) feed.pop_front();
    news.notify_all();
}

json::Value watch(long long after, int wait) {
    const ULONGLONG until = GetTickCount64() + static_cast<ULONGLONG>(std::clamp(wait, 0, 15000));
    for (;;) {
        look();
        std::unique_lock guard(lock);
        if (after < 0 || after > newest)  // A new listener, or this program was restarted.
            return Value::object().set("last", newest).set("notices", Value::array());
        if (newest > after || GetTickCount64() >= until) {
            Value list = Value::array();
            for (const Value& one : feed)
                if (one["n"].integer() > after) list.add(Value(one));
            return Value::object().set("last", newest).set("notices", std::move(list));
        }
        news.wait_for(guard, std::chrono::milliseconds(1500), [&] { return newest > after; });
    }
}

}  // namespace notices
