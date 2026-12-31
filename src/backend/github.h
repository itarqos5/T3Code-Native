#pragma once

// Pull requests and issues of the projects here, through GitHub's own `gh` program and whoever
// is signed in to it. Nothing is stored.

#include "json.h"

namespace github {

// {kind: "pr"|"issue", state: "open"|"closed"|"all", paths[]} ->
// {error, items[{repo, path, number, title, author, updated, url, state, draft, branch}]}
json::Value list(const json::Value& input);

// {path, number} -> {ok, output}: switches the project to a pull request's branch.
json::Value checkout(const json::Value& input);

}  // namespace github
