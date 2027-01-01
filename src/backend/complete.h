#pragma once

// What the message box offers while typing: the project's files for @, and the agent's own
// skills ($) and commands (/).

#include <string>

#include "json.h"

namespace complete {

// {files: [path], commands: [{name, about, hint, skill}]}
json::Value list(const std::string& project, const std::string& provider);

}  // namespace complete
