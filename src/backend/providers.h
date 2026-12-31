#pragma once

#include <string>

#include "json.h"

// The agent CLIs. Sign-in is done by the CLIs themselves, so this app never
// sees or stores a password or token.
namespace providers {

enum class Id { Claude, Codex, OpenCode, Antigravity };

// JSON describing every account. Runs the status commands in parallel.
std::string statusJson();

// Starts the CLI's own browser sign-in. Returns false if the CLI could not be started.
bool startLogin(Id id);

// Stops a sign-in that is still waiting on the browser.
void cancelLogin(Id id);

// Adds OpenCode's and Antigravity's models to the answer given.
json::Value models(json::Value answer);

// Memory use and tool versions, for Settings.
json::Value diagnostics();

}  // namespace providers
