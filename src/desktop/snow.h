#pragma once

// Falling snow. Only the flakes are repainted, so it costs very little: the picture underneath
// is kept, and each step restores the pixels a flake covered before drawing it again.

#include <windows.h>

#include <cstdint>

namespace snow {

// The fairy lights along the top: one bulb every kBulbGap units, the first at kFirstBulb.
constexpr float kBulbGap = 36, kFirstBulb = 24, kBulbY = 9.0f;
constexpr uint32_t kBulbs[] = {0xFFEF4444, 0xFFF5C451, 0xFF22C55E, 0xFF38BDF8};

// After the window has drawn a fresh picture into pixels: keeps it, then adds the flakes.
void compose(uint32_t* pixels, int width, int height, float scale, bool lights);

// Moves the flakes, twinkles the lights and copies only the changed spots to the screen.
void step(HWND window, uint32_t* pixels, HDC memory, float scale);

// The picture without flakes, or null when there is none.
const uint32_t* clean(int width, int height);

void forget();  // Frees the kept picture when snow is turned off.

}  // namespace snow
