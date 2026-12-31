# The installer. It shares the app's drawing code, so the two look alike.
set(SKIA_DIR "${PROJECT_SOURCE_DIR}/third_party/skia")
set(SKIA_LIB_DIR "${SKIA_DIR}/out/Release-x64")

# The prebuilt Skia is release-only and cannot link into a debug build.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  return()
endif()

set(APP_DIR "${PROJECT_SOURCE_DIR}/src/desktop")
# The built programs travel inside setup, which is rebuilt whenever they change.
configure_file(payload.rc.in "${CMAKE_CURRENT_BINARY_DIR}/payload.rc" @ONLY)
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/payload.rc" PROPERTIES OBJECT_DEPENDS
  "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/T3Native.exe;${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/backend.exe")

add_executable(installer WIN32 main.cpp install.cpp "${APP_DIR}/draw.cpp" "${APP_DIR}/app.rc"
  "${CMAKE_CURRENT_BINARY_DIR}/payload.rc")
add_dependencies(installer desktop backend)
set_target_properties(installer PROPERTIES OUTPUT_NAME "T3Setup-${PROJECT_VERSION}")
t3n_version(installer "T3 Code Native Setup")
target_compile_definitions(installer PRIVATE "T3N_VERSION=\"${PROJECT_VERSION}\"")
target_compile_definitions(installer PRIVATE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_compile_options(installer PRIVATE /W4 /permissive- /utf-8 /external:W0)
target_include_directories(installer PRIVATE "${APP_DIR}")
target_include_directories(installer SYSTEM PRIVATE "${SKIA_DIR}")
target_link_libraries(installer PRIVATE "${SKIA_LIB_DIR}/skia.lib" dwmapi dwrite user32 gdi32 ole32 shell32 advapi32)

# FreeType inside skia.lib asks for zlib by its usual names, but Skia's zlib prefixes them with Cr_z_.
foreach(name inflate inflateInit2_ inflateEnd inflateReset)
  target_link_options(installer PRIVATE "/ALTERNATENAME:${name}=Cr_z_${name}")
endforeach()
