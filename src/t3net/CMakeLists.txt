# The Tailscale helper, written in Go. It travels inside T3Native.exe (desktop/net.rc.in).
find_program(GO_EXECUTABLE go REQUIRED)
set(T3NET_EXE "${CMAKE_BINARY_DIR}/t3net/t3net.exe" CACHE INTERNAL "")
add_custom_command(
  OUTPUT "${T3NET_EXE}"
  COMMAND ${CMAKE_COMMAND} -E env CGO_ENABLED=0
          "${GO_EXECUTABLE}" build -trimpath "-ldflags=-s -w" -o "${T3NET_EXE}" .
  DEPENDS main.go go.mod go.sum
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  COMMENT "Building t3net (the first time downloads its dependencies)"
  VERBATIM)
add_custom_target(t3net DEPENDS "${T3NET_EXE}")
