// What a PC or phone that was let in may do over T3 Connect: read the chats, send messages,
// allow tools and stop replies. Nothing here is reachable until the person pressed Allow.

#pragma once

#include <string>

namespace remote {

struct Response {
    const char* status = "404 Not Found";
    std::string body;
};

// target is the request line without the version, such as "POST /peer/send".
Response handle(const std::string& target, const std::string& body);

}  // namespace remote
