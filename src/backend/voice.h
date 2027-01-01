#pragma once

// Claude Code's own /voice dictation. It exists only in the interactive terminal, so this runs
// claude in a hidden terminal, holds Space there, and reads the transcript off its screen.

#include <functional>
#include <string>

#include "json.h"

namespace voice {

// The empty folder the hidden session runs in, so that it can be told apart from the user's own.
std::wstring folder();

// Calls emit until dictation is over; emit returns false when nobody is listening.
// request: {run, probe, trust}. probe types text instead of holding Space, so no microphone is
// used. trust: the user agreed to Claude Code's "Trust this folder?" for the app's voice folder.
// events:  {type: trust|listening|text|error|done, text}
void dictate(const json::Value& request, const std::function<bool(const json::Value&)>& emit);

// Gets the hidden session ready for a click that is about to come. Never answers the trust question.
void warm();

void release(const std::string& run);  // Lets go of Space; the transcript follows.

}  // namespace voice
