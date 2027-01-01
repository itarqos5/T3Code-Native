#pragma once

// The models Claude Code can be asked for, for the menus on the PC and the phone.

namespace claude {

struct Model {
    const char* id;
    const char* name;
};

inline constexpr Model kModels[] = {{"claude-fable-5-2", "Fable 5.2"},
                                    {"claude-opus-5-6", "Opus 5.6"},
                                    {"claude-sonnet-5-6", "Sonnet 5.6"},
                                    {"claude-haiku-5-5", "Haiku 5.5"}};

}  // namespace claude
