add_library(backend STATIC main.cpp providers.cpp library.cpp process.cpp agent.cpp terminal.cpp voice.cpp live.cpp tailnet.cpp git.cpp checkpoint.cpp complete.cpp github.cpp usage.cpp remote.cpp notices.cpp)

# Windows 10 is the oldest supported version.
target_compile_definitions(backend PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(backend PRIVATE /W4 /WX /permissive- /utf-8)
target_link_libraries(backend PRIVATE ws2_32 bcrypt)

target_include_directories(backend PRIVATE "${PROJECT_SOURCE_DIR}/src/common")
target_link_libraries(backend PRIVATE winsqlite3)
