#pragma once

// Falling snow. Only the flakes are repainted, so it costs very little: the picture underneath
// is kept, and each step restores the pixels a flake covered before drawing it again.

#include <windows.h>

#include <cstdint>

namespace snow {

// After the window has drawn a fresh picture into pixels: keeps it, then adds the flakes.
void compose(uint32_t* pixels, int width, int height, float scale);

// Moves the flakes and copies only the changed spots to the screen.
void step(HWND window, uint32_t* pixels, HDC memory, float scale);

// The picture without flakes, or null when there is none.
const uint32_t* clean(int width, int height);

void forget();  // Frees the kept picture when snow is turned off.

}  // namespace snow
