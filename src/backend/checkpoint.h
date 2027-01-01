#pragma once

// A snapshot of the project before and after each reply this app runs, to show what the reply
// changed and to go back to before it. The snapshots live in a Git store of their own in the
// app's data folder: the project's repository is never touched, and folders without one work.

#include <string>

#include "json.h"

namespace checkpoint {

struct Turn {
    std::string project, provider, session, before;
    long long at = 0;    // When it started, in milliseconds since 1970.
    long long size = 0;  // The session's file before the reply, to cut it back to.
};

// Call before the agent starts: session is the one it resumes, or empty.
Turn begin(const std::string& project, const std::string& provider, const std::string& session);

// Call when it has finished, naming the thread and the session it ran in.
void end(const Turn& turn, const std::string& source, const std::string& id,
         const std::string& session);

// {turns: [{at, files, added, removed, cut}]}
json::Value list(const std::string& source, const std::string& id);

// {files: [{path, code, added, removed, diff}]} for the reply that started at `at`.
json::Value diff(const std::string& source, const std::string& id, long long at);

// Puts the files back to before that reply, and cuts the conversation off there when the agent's
// history allows. Returns {ok, output}.
json::Value rewind(const std::string& source, const std::string& id, long long at);

}  // namespace checkpoint
