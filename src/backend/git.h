#pragma once

// Git in a project's folder, through the git program: what changed, and the few things the app
// does about it. Only folders that are projects here are touched.

#include <string>

#include "json.h"

namespace git {

// {repo, branch, upstream, ahead, behind, branches[], files[{path, code, staged, unstaged, added,
// removed, diff}], truncated}
json::Value status(const std::string& path);

// op is stage, unstage, stageAll, commit, pull, push, checkout or branch. Returns {ok, output}.
json::Value apply(const json::Value& input);

}  // namespace git
