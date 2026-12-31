#pragma once

#include "json.h"

// What the agents on this PC have used, read from their own files, and what is left of each plan.
// Only the tools named in allowed, a list such as ["claude","codex"], are read or asked.
namespace usage {

// {asOf, rows: [{day: 20261231, provider, model, requests, input, cacheRead, cacheWrite, output,
// cost, priced}]}. input is what was not read from or written to a cache; cost is in dollars at API
// list prices. Only what was added to the files since the last call is read.
json::Value report(const json::Value& allowed);

// {providers: [{provider, note, windows: [{name, used, resets, resetsAt}]}]}. Asks each tool's
// own program, so the app never touches a sign-in.
json::Value limits(const json::Value& allowed);

}  // namespace usage
