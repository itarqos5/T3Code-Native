set(SKIA_DIR "${PROJECT_SOURCE_DIR}/third_party/skia")
set(SKIA_LIB_DIR "${SKIA_DIR}/out/Release-x64")

# The prebuilt Skia is release-only and cannot link into a debug build.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  message(STATUS "Debug build: skipping the desktop app")
  return()
endif()
if(NOT EXISTS "${SKIA_LIB_DIR}/skia.lib")
  message(FATAL_ERROR "Skia is missing. Run .\\fetch-skia.ps1 first.")
endif()

# The Tailscale helper travels inside the app.
configure_file(net.rc.in "${CMAKE_CURRENT_BINARY_DIR}/net.rc" @ONLY)
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/net.rc" PROPERTIES OBJECT_DEPENDS "${T3NET_EXE}")

add_executable(desktop WIN32 "${CMAKE_CURRENT_BINARY_DIR}/net.rc" main.cpp app.cpp ui.cpp main_view.cpp chat.cpp settings_view.cpp draw.cpp title_bar.cpp client.cpp connect_view.cpp snow.cpp themes.cpp highlight.cpp scenery.cpp fields.cpp git_panel.cpp git_view.cpp turns_panel.cpp turns_view.cpp hub.cpp hub_view.cpp usage_panel.cpp usage_view.cpp term_screen.cpp term_view.cpp term_panel.cpp pty.cpp web.cpp browser_view.cpp browser_panel.cpp agent_browser.cpp agent_mcp.cpp notify.cpp update.cpp editor.cpp attach.cpp app.rc heap.manifest)
add_dependencies(desktop t3net)
t3n_version(desktop "T3 Code Native")
target_compile_definitions(desktop PRIVATE "T3N_VERSION=\"${T3N_VERSION}\"")
set_target_properties(desktop PROPERTIES OUTPUT_NAME T3Native)
target_compile_definitions(desktop PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_compile_options(desktop PRIVATE /W4 /permissive- /utf-8 /external:W0)
target_include_directories(desktop PRIVATE "${PROJECT_SOURCE_DIR}/src/common")
target_include_directories(desktop SYSTEM PRIVATE "${SKIA_DIR}")
target_link_libraries(desktop PRIVATE backend "${SKIA_LIB_DIR}/skia.lib" dwmapi dwrite winhttp user32 gdi32 ole32 shell32 advapi32 comctl32 psapi bcrypt)

# FreeType inside skia.lib asks for zlib by its usual names, but Skia's zlib prefixes them with Cr_z_.
foreach(name inflate inflateInit2_ inflateEnd inflateReset)
  target_link_options(desktop PRIVATE "/ALTERNATENAME:${name}=Cr_z_${name}")
endforeach()

# The built-in browser (see fetch-webview2.ps1). Edge's runtime does the work; this is its loader.
set(WEBVIEW2 "${PROJECT_SOURCE_DIR}/third_party/webview2/build/native")
target_include_directories(desktop SYSTEM PRIVATE "${WEBVIEW2}/include")
target_link_libraries(desktop PRIVATE "${WEBVIEW2}/x64/WebView2LoaderStatic.lib" version)
