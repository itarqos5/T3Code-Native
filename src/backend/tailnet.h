// Reaching other PCs, and being reached, over Tailscale. The networking is t3net (src/t3net),
// carried inside T3Native.exe and unpacked the first time it is turned on.
//
// Other PCs are answered by a listener of their own, never by the app's port: whoever can
// call that one can run the agents.

#pragma once

#include <winsock2.h>

#include <string>

namespace tailnet {

// The T3 Connect switch, remembered. resume() turns on again what was on last time.
void turn(bool on);
void resume();
// Takes this PC off the Tailscale account, forgets who was let in and asks to sign in again.
void signOut();
// What t3net last reported ("state": off, starting, needs-login, running or error), with the
// PCs asking to come in ("requests") and the ones let in ("allowed").
std::string statusJson();
// A connection to another PC, by its tailnet address, or INVALID_SOCKET. The caller closes it.
SOCKET reach(const std::string& address);
// Asks another PC who it is. Empty when it doesn't answer.
std::string hello(const std::string& address);
// Asks to be let in there: "allowed", "pending", "denied" or "unreachable".
std::string ask(const std::string& address);
// The answer to a PC asking to come in, by its address. remove() takes the answer back.
void allow(const std::string& address);
void deny(const std::string& address);
void remove(const std::string& address);

}  // namespace tailnet
