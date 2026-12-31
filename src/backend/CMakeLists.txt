add_executable(backend main.cpp providers.cpp library.cpp process.cpp agent.cpp terminal.cpp voice.cpp live.cpp)

# Windows 10 is the oldest supported version.
target_compile_definitions(backend PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(backend PRIVATE /W4 /WX /permissive- /utf-8)
target_link_libraries(backend PRIVATE ws2_32)

target_include_directories(backend PRIVATE "${PROJECT_SOURCE_DIR}/src/common")
target_link_libraries(backend PRIVATE winsqlite3)
t3n_version(backend "T3 Code Native backend")
