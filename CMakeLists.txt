cmake_minimum_required(VERSION 3.24)
# The one place the version is set. Every exe and the installer's name follow it.
file(STRINGS VERSION T3N_VERSION LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
# x.y.z, or x.y.z-nightly-a.b as build.ps1 counts them.
if(NOT T3N_VERSION MATCHES "^([0-9]+\\.[0-9]+\\.[0-9]+)(-nightly-([0-9]+)\\.([0-9]))?$")
  message(FATAL_ERROR "VERSION must read like 1.0.0 or 1.0.0-nightly-0.1, not '${T3N_VERSION}'")
endif()
set(T3N_VERSION_BASE ${CMAKE_MATCH_1})
set(T3N_VERSION_BUILD 0)  # The nightly number in tenths, for the fourth field of the file version.
if(CMAKE_MATCH_2)
  math(EXPR T3N_VERSION_BUILD "${CMAKE_MATCH_3} * 10 + ${CMAKE_MATCH_4}")
endif()
project(t3native VERSION ${T3N_VERSION_BASE} LANGUAGES CXX RC)
set(T3N_VERSION_MAJOR ${PROJECT_VERSION_MAJOR})
set(T3N_VERSION_MINOR ${PROJECT_VERSION_MINOR})
set(T3N_VERSION_PATCH ${PROJECT_VERSION_PATCH})

# Gives a target its version resource.
function(t3n_version target description)
  set(T3N_DESCRIPTION "${description}")
  configure_file("${PROJECT_SOURCE_DIR}/src/common/version.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/version.rc" @ONLY)
  target_sources(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/version.rc")
endfunction()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Static C runtime: the exe runs on a clean Windows 10/11 machine.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Link-time optimization in release builds.
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_subdirectory(src/t3net)
add_subdirectory(src/backend)
add_subdirectory(src/desktop)
add_subdirectory(src/installer)
