#pragma once

// Sends a message to Claude Code or Codex and streams the reply.

#include <filesystem>
#include <functional>
#include <string>

#include "json.h"

namespace agent {

// Calls emit with one event at a time until the reply is complete. emit returns false when
// nobody is listening any more, which stops the tool.
// request: {run, provider, session, project, prompt, model, effort, access}
// events:  {type: session|text|break|tool|error|done, text, id}
void send(const json::Value& request, const std::function<bool(const json::Value&)>& emit);

// Where the app's copies of attached files live.
std::filesystem::path attachmentsFolder();

void stop(const std::string& run);
// The user's answer to an "ask" event of that run.
void answer(const std::string& run, const std::string& request, bool allow);

}  // namespace agent
