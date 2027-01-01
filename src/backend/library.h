#pragma once

// The imported projects and threads. Other tools' files are only ever read.

#include <functional>
#include <string>
#include <vector>

#include "json.h"

namespace library {

json::Value sources();                                       // What can be imported.
json::Value current();                                       // The saved library.
json::Value importFrom(const std::vector<std::string>& ids);     // Replaces what came from tools.
json::Value addProject(const std::string& path);
json::Value removeProject(const std::string& path);
// With tail, a long file gives only its end, at once, and "partial": true.
json::Value messages(const std::string& source, const std::string& id, bool tail = false);
std::string locate(const std::string& source, const std::string& id);  // A session's file.
// The commands and helpers a Claude session started that haven't finished, oldest first:
// [{what, since, background}]. Reads only what was added to the file since the last call.
json::Value unfinished(const std::string& file, long long started);
// What a Claude session's subagents are doing or did: {agents: [{call, type, running, done, since,
// until, steps, recent, report}]}. call is the id of the step that started one.
json::Value agents(const std::string& session);
// Calls with every message OpenCode keeps: its id and its JSON.
void openCodeMessages(const std::function<void(const std::string&, const std::string&)>& each);
json::Value codexModels();  // The models Codex offers this account.
bool knownProject(const std::string& path);
json::Value changes(const std::string& path);  // Uncommitted lines added and removed.
// Records a conversation held in this app. title is used only for a new one.
// A thread from a tool that can't be continued keeps the session that carries it on.
void remember(const std::string& source, const std::string& id, const std::string& title,
              const std::string& project, const std::string& provider,
              const std::string& session);
// The conversation so far, to give a new session that carries the thread on.
std::string context(const std::string& source, const std::string& id);

}  // namespace library
