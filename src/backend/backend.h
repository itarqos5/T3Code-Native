// The backend is part of T3Native.exe and runs as a second process of it:
//   T3Native.exe --backend                  the server
//   T3Native.exe --backend --type <pid>     the helper that reaches into a terminal (live.cpp)

#pragma once

namespace backend {

// Takes the words after --backend, with argv[0] ignored as in main().
int run(int argc, char** argv);

}  // namespace backend
