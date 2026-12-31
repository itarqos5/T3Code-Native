#include "snow.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

namespace snow {
namespace {

constexpr int kFlakes = 130;

struct Flake {
    float x, y, size, fall, phase;
    RECT drawn;  // The pixels it covers now.
};

std::vector<uint32_t> base;
int baseWidth = 0;
int baseHeight = 0;
std::vector<Flake> flakes;

float chance() {
    static uint32_t state = 0x9E3779B9;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return (state & 0xFFFFFF) / static_cast<float>(0x1000000);
}

void draw(uint32_t* pixels, float scale) {
    auto surface = SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(baseWidth, baseHeight), pixels,
                                          baseWidth * 4);
    SkCanvas& canvas = *surface->getCanvas();
    SkPaint paint;
    paint.setAntiAlias(true);
    for (Flake& flake : flakes) {
        const float radius = flake.size * scale;
        // Far flakes are smaller and fainter. The blue edge keeps them visible on white.
        paint.setColor(SkColorSetARGB(static_cast<U8CPU>(70 + flake.size * 45), 0xC6, 0xDC, 0xF2));
        canvas.drawCircle(flake.x, flake.y, radius, paint);
        flake.drawn = {std::max(0L, static_cast<LONG>(flake.x - radius - 1)),
                       std::max(0L, static_cast<LONG>(flake.y - radius - 1)),
                       std::min<LONG>(baseWidth, static_cast<LONG>(flake.x + radius + 2)),
                       std::min<LONG>(baseHeight, static_cast<LONG>(flake.y + radius + 2))};
    }
}

}  // namespace

void compose(uint32_t* pixels, int width, int height, float scale) {
    const bool resized = width != baseWidth || height != baseHeight;
    baseWidth = width;
    baseHeight = height;
    base.assign(pixels, pixels + static_cast<size_t>(width) * height);
    if (flakes.empty() || resized) {
        flakes.resize(kFlakes);
        for (Flake& f : flakes)
            f = {chance() * width, chance() * height, 0.8f + chance() * 2.2f, 0.5f + chance(),
                 chance() * 6.3f, {}};
    }
    draw(pixels, scale);
}

void step(HWND window, uint32_t* pixels, HDC memory, float scale) {
    if (base.empty()) return;
    std::vector<RECT> dirty;
    dirty.reserve(flakes.size() * 2);
    for (Flake& f : flakes) {
        const RECT& r = f.drawn;
        for (LONG y = r.top; y < r.bottom; ++y)
            if (r.right > r.left)
                std::memcpy(pixels + y * baseWidth + r.left, base.data() + y * baseWidth + r.left,
                            (r.right - r.left) * 4);
        dirty.push_back(r);
        f.phase += 0.03f;
        f.y += f.fall * f.size * 0.55f * scale + 0.3f;
        f.x += std::sin(f.phase) * 0.45f * scale;
        if (f.y > baseHeight + 4) f.y = -4, f.x = chance() * baseWidth;
        if (f.x < -4) f.x += baseWidth;
        if (f.x > baseWidth + 4) f.x -= baseWidth;
    }
    draw(pixels, scale);
    for (const Flake& f : flakes) dirty.push_back(f.drawn);

    HDC screen = GetDC(window);  // Child windows are clipped out, so the text box stays clean.
    for (const RECT& r : dirty)
        if (r.right > r.left && r.bottom > r.top)
            BitBlt(screen, r.left, r.top, r.right - r.left, r.bottom - r.top, memory, r.left, r.top,
                   SRCCOPY);
    ReleaseDC(window, screen);
}

const uint32_t* clean(int width, int height) {
    return width == baseWidth && height == baseHeight && !base.empty() ? base.data() : nullptr;
}

void forget() { std::vector<uint32_t>().swap(base); }

}  // namespace snow
