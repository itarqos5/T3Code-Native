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
bool twinkle = false;  // The lights are up.
float clockPhase = 0;

// Where a bulb's halo reaches, in pixels.
RECT bulbArea(int i, float scale) {
    const float x = (kFirstBulb + i * kBulbGap) * scale, y = kBulbY * scale, r = 14 * scale;
    return {std::max(0L, static_cast<LONG>(x - r)), std::max(0L, static_cast<LONG>(y - r)),
            std::min<LONG>(baseWidth, static_cast<LONG>(x + r + 1)),
            std::min<LONG>(baseHeight, static_cast<LONG>(y + r + 1))};
}

int bulbCount(float scale) {
    return twinkle ? static_cast<int>(baseWidth / (kBulbGap * scale)) : 0;
}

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
    // Each bulb brightens and fades on its own beat.
    for (int i = 0; i < bulbCount(scale); ++i) {
        const float x = (kFirstBulb + i * kBulbGap) * scale, y = kBulbY * scale;
        const float lit = 0.5f + 0.5f * std::sin(clockPhase * (1.0f + (i % 3) * 0.35f) + i * 1.7f);
        paint.setColor(SkColorSetA(kBulbs[i % 4], static_cast<U8CPU>(8 + 62 * lit)));
        canvas.drawCircle(x, y, (8 + 5 * lit) * scale, paint);
        paint.setColor(SkColorSetA(SK_ColorWHITE, static_cast<U8CPU>(190 * lit)));
        canvas.drawCircle(x - 1.2f * scale, y - 1.5f * scale, 1.5f * scale, paint);
    }
    int index = 0;
    for (Flake& flake : flakes) {
        const float radius = flake.size * scale;
        // Far flakes are smaller and fainter. The blue edge keeps them visible on white.
        paint.setColor(SkColorSetARGB(static_cast<U8CPU>(70 + flake.size * 45), 0xC6, 0xDC, 0xF2));
        float reach = radius;
        if (index++ % 9 == 0) {  // Now and then a whole crystal, slowly turning.
            reach = radius * 2.4f;
            paint.setStrokeWidth(std::max(1.0f, 1.1f * scale));
            for (int arm = 0; arm < 3; ++arm) {
                const float angle = flake.phase * 0.5f + arm * 1.0472f;
                const float dx = std::cos(angle) * reach, dy = std::sin(angle) * reach;
                canvas.drawLine(flake.x - dx, flake.y - dy, flake.x + dx, flake.y + dy, paint);
            }
        } else {
            canvas.drawCircle(flake.x, flake.y, radius, paint);
        }
        flake.drawn = {std::max(0L, static_cast<LONG>(flake.x - reach - 2)),
                       std::max(0L, static_cast<LONG>(flake.y - reach - 2)),
                       std::min<LONG>(baseWidth, static_cast<LONG>(flake.x + reach + 3)),
                       std::min<LONG>(baseHeight, static_cast<LONG>(flake.y + reach + 3))};
    }
}

}  // namespace

void compose(uint32_t* pixels, int width, int height, float scale, bool lights) {
    twinkle = lights;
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
    const auto restore = [&](const RECT& r) {
        for (LONG y = r.top; y < r.bottom; ++y)
            if (r.right > r.left)
                std::memcpy(pixels + y * baseWidth + r.left, base.data() + y * baseWidth + r.left,
                            (r.right - r.left) * 4);
        dirty.push_back(r);
    };
    clockPhase += 0.09f;
    for (int i = 0; i < bulbCount(scale); ++i) restore(bulbArea(i, scale));
    for (Flake& f : flakes) {
        restore(f.drawn);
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
