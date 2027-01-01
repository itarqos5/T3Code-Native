#pragma once

// What finished, or stopped to ask: the feed behind the notifications on the PC and the phone.

#include <string>

#include "json.h"

namespace notices {

// from is "app", "phone" or "terminal"; chat is the source and id, for opening it.
void add(const char* from, const std::string& title, const std::string& text,
         const std::string& source, const std::string& id);

// {last, notices: [{n, from, title, text, source, id}]} for what came after "after". A negative
// "after" asks only where the feed stands. Holds for up to wait milliseconds while it is empty,
// and looks at the sessions open in terminals meanwhile.
json::Value watch(long long after, int wait);

// The first of a text as one plain line.
std::string brief(const std::string& text, size_t most);

}  // namespace notices
