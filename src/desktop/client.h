#pragma once

#include <functional>
#include <string>

// Talks to the local backend. request() blocks, so call it off the UI thread.
namespace client {

// Starts the backend, as a second process of this program, if nothing is listening yet.
// It is closed again when the app exits.
void ensureBackend();

// Returns the HTTP status, or 0 if the backend could not be reached.
int request(const wchar_t* method, const wchar_t* path, std::string* body = nullptr,
            const std::string& send = {});

// POSTs and calls onLine for each line of the answer as it arrives. Returns when it ends.
void stream(const wchar_t* path, const std::string& send,
            const std::function<void(const std::string&)>& onLine);

}  // namespace client
