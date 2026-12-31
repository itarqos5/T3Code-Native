// Reaching other PCs, and being reached, over Tailscale. The networking is t3net (src/t3net),
// carried inside T3Native.exe and unpacked the first time it is turned on.
//
// Other PCs are answered by a listener of their own, never by the app's port: whoever can
// call that one can run the agents.

#pragma once

#include <winsock2.h>

#include <string>

namespace tailnet {

void start();  // Does nothing when already on.
void stop();
// What t3net last reported: {"state":"off"|"starting"|"needs-login"|"running"|...}.
std::string statusJson();
// A connection to another PC, by its tailnet address, or INVALID_SOCKET. The caller closes it.
SOCKET reach(const std::string& address);
// Asks another PC who it is. Empty when it doesn't answer.
std::string hello(const std::string& address);

}  // namespace tailnet
