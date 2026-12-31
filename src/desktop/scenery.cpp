#include "scenery.h"

#include <cmath>

#include "include/effects/SkGradientShader.h"

namespace ui {
namespace {

void glow(SkCanvas& canvas, const SkRect& r, float x, float y, float radius, SkColor color) {
    const SkColor stops[] = {color, color & 0x00FFFFFF};
    SkPaint paint;
    paint.setShader(SkGradientShader::MakeRadial({x, y}, radius, stops, nullptr, 2,
                                                 SkTileMode::kClamp));
    canvas.drawRect(r, paint);
}

// A row of hills (or waves) along y, filled down to the floor.
void ridge(SkCanvas& canvas, float width, float y, float floor, float swell, float length,
           float shift, SkColor color) {
    SkPath path;
    path.moveTo(0, floor);
    path.lineTo(0, y);
    for (float x = -shift; x < width; x += length) {
        path.cubicTo(x + length * 0.25f, y - swell, x + length * 0.75f, y + swell, x + length, y);
    }
    path.lineTo(width, floor);
    path.close();
    canvas.save();
    canvas.clipRect(SkRect::MakeLTRB(0, y - swell - 2, width, floor));
    canvas.drawPath(path, fill(color));
    canvas.restore();
}

void pine(SkCanvas& canvas, float x, float ground, float height, SkColor color, SkColor snow) {
    const float wide = height * 0.34f;
    canvas.drawRect(SkRect::MakeXYWH(x - 1.5f, ground - height * 0.14f, 3, height * 0.14f),
                    fill(color));
    for (int tier = 0; tier < 3; ++tier) {
        const float top = ground - height + tier * height * 0.22f;
        const float low = top + height * 0.42f;
        const float half = wide * (0.62f + tier * 0.22f);
        canvas.drawPath(SkPath().moveTo(x, top).lineTo(x + half, low).lineTo(x - half, low).close(),
                        fill(color));
        if (snow)
            canvas.drawPath(SkPath()
                                .moveTo(x, top)
                                .lineTo(x + half * 0.42f, top + height * 0.18f)
                                .lineTo(x, top + height * 0.13f)
                                .lineTo(x - half * 0.42f, top + height * 0.18f)
                                .close(),
                            fill(snow));
    }
}

constexpr float kStars[][2] = {{14, 8},   {66, 36}, {98, 12},  {132, 30}, {151, 6},  {188, 17},
                               {207, 40}, {229, 9}, {121, 44}, {243, 27}, {276, 14}, {305, 34},
                               {340, 8},  {372, 29}};

void stars(SkCanvas& canvas, float width, SkColor color) {
    for (const auto& star : kStars)
        if (star[0] < width) canvas.drawCircle(star[0], star[1], 0.7f, fill(color));
}

}  // namespace

void sidebarTop(SkCanvas& canvas, float width) {
    const Palette& p = colors();
    const float right = width - 1;
    const SkRect r = SkRect::MakeWH(right, 74);
    const float strength = p.dark ? 1.0f : 0.55f;
    const auto tint = [&](SkColor c, float alpha) { return faded(c, alpha * strength); };
    canvas.save();
    canvas.clipRect(r);
    switch (p.theme) {
        case 0:  // T3's night sky.
            if (!p.dark) break;
            glow(canvas, r, 40, -6, 120, 0x80142A60);
            glow(canvas, r, 176, 4, 74, 0xA0343488);
            glow(canvas, r, 240, -4, 90, 0x80421A62);
            stars(canvas, right, 0x90FFFFFF);
            break;
        case 1:  // Soft bubbles.
            glow(canvas, r, right * 0.8f, -10, 110, tint(p.accent, 0.45f));
            for (int i = 0; i < 11; ++i)
                canvas.drawCircle(std::fmod(37.0f + i * 61, right), std::fmod(11.0f + i * 23, 50.0f),
                                  2.0f + i % 3 * 2.5f, stroke(tint(p.second, 0.5f), 1));
            break;
        case 2:  // A line of trees.
            glow(canvas, r, right * 0.75f, 6, 60, tint(p.second, 0.4f));
            ridge(canvas, right, 66, 74, 6, 120, 30, tint(p.accent, 0.22f));
            for (int i = 0; i * 23 < right; ++i)
                pine(canvas, 12.0f + i * 23, 76, 18.0f + (i * 7) % 16, tint(p.accent, 0.28f), 0);
            break;
        case 3:  // Waves.
            ridge(canvas, right, 52, 74, 9, 96, 10, tint(p.accent, 0.16f));
            ridge(canvas, right, 61, 74, 8, 82, 48, tint(p.second, 0.18f));
            ridge(canvas, right, 69, 74, 6, 70, 22, tint(p.accent, 0.28f));
            break;
        case 4:  // A low fire and its sparks.
            glow(canvas, r, right * 0.6f, 96, 110, tint(p.accent, 0.6f));
            for (int i = 0; i < 22; ++i)
                canvas.drawCircle(std::fmod(19.0f + i * 47, right), 72 - std::fmod(i * 29.0f, 66.0f),
                                  0.8f + (i % 3) * 0.5f, fill(tint(i % 2 ? p.second : p.accent, 0.9f)));
            break;
        case 5:  // Dusk behind hills.
            glow(canvas, r, right * 0.7f, 70, 100, tint(p.second, 0.45f));
            stars(canvas, right, tint(p.text, 0.45f));
            ridge(canvas, right, 62, 74, 14, 150, 20, tint(p.accent, 0.3f));
            ridge(canvas, right, 70, 74, 9, 110, 70, tint(p.accent, 0.42f));
            break;
        default:  // A winter night with a moon.
            glow(canvas, r, right - 46, 16, 60, tint(0xFFBFD9FF, 0.3f));
            canvas.drawCircle(right - 40, 18, 9, fill(p.dark ? 0xFFF5EBC8 : 0xFFF2D27A));
            canvas.drawCircle(right - 36, 15, 8, fill(p.sidebar));
            stars(canvas, right - 60, p.dark ? 0xB0FFFFFF : 0x705B8BC0);
            ridge(canvas, right, 68, 74, 7, 130, 40, p.dark ? 0x30DCEBFF : 0xFFFFFFFF);
            break;
    }
    canvas.restore();
}

void sidebarBottom(SkCanvas& canvas, float width, float bottom) {
    const Palette& p = colors();
    if (!p.christmas) return;
    const float right = width - 1;
    canvas.save();
    canvas.clipRect(SkRect::MakeLTRB(0, bottom - 110, right, bottom));
    const SkColor far = p.dark ? 0xFF15382B : 0xFFBFDCCB, near = p.dark ? 0xFF1D4A37 : 0xFF8FC0A2;
    const SkColor cap = p.dark ? 0xFFE8F1FB : 0xFFFFFFFF;
    ridge(canvas, right, bottom - 24, bottom, 12, 150, 60, p.dark ? 0xFF1C3450 : 0xFFDCEAF7);
    pine(canvas, right * 0.62f, bottom - 14, 46, far, cap);
    pine(canvas, right * 0.91f, bottom - 10, 58, far, cap);
    pine(canvas, right * 0.78f, bottom - 6, 78, near, cap);
    constexpr SkColor kBaubles[] = {0xFFEF4444, 0xFFF5C451, 0xFF38BDF8, 0xFFF5C451, 0xFFEF4444};
    constexpr float kAt[][2] = {{-6, -54}, {9, -42}, {-13, -31}, {3, -24}, {16, -22}};
    for (int i = 0; i < 5; ++i)
        canvas.drawCircle(right * 0.78f + kAt[i][0], bottom - 6 + kAt[i][1], 2.6f, fill(kBaubles[i]));
    canvas.drawCircle(right * 0.78f, bottom - 85, 3.5f, fill(0xFFF5C451));
    ridge(canvas, right, bottom - 9, bottom, 7, 110, 10, p.dark ? 0xFF2A4666 : 0xFFF3F9FF);
    // A snowman.
    const float x = right * 0.2f;
    canvas.drawCircle(x, bottom - 14, 13, fill(cap));
    canvas.drawCircle(x, bottom - 32, 9, fill(cap));
    canvas.drawRect(SkRect::MakeXYWH(x - 6, bottom - 49, 12, 9), fill(0xFF0B0F17));
    canvas.drawRect(SkRect::MakeXYWH(x - 10, bottom - 41, 20, 2.5f), fill(0xFF0B0F17));
    canvas.drawRect(SkRect::MakeXYWH(x - 8, bottom - 26, 16, 4), fill(0xFFC9303C));
    canvas.drawCircle(x - 3, bottom - 34, 1.3f, fill(0xFF0B0F17));
    canvas.drawCircle(x + 3, bottom - 34, 1.3f, fill(0xFF0B0F17));
    canvas.drawPath(SkPath().moveTo(x, bottom - 32).lineTo(x + 9, bottom - 30).lineTo(x, bottom - 29).close(),
                    fill(0xFFF08A24));
    canvas.restore();
}

void santaHat(SkCanvas& canvas, float x, float y) {
    if (!colors().christmas) return;
    canvas.save();
    canvas.translate(x, y);
    canvas.scale(0.75f, 0.75f);
    canvas.translate(-x, -y);
    canvas.drawPath(SkPath()
                        .moveTo(x - 7, y)
                        .quadTo(x - 3, y - 13, x + 7, y - 9)
                        .quadTo(x + 11, y - 7, x + 12, y - 1)
                        .quadTo(x + 7, y - 6, x + 7, y)
                        .close(),
                    fill(0xFFD1343F));
    round(canvas, SkRect::MakeXYWH(x - 9, y - 2, 18, 4.5f), 2.25f, 0xFFF4F8FC);
    canvas.drawCircle(x + 12, y - 0.5f, 2.8f, fill(0xFFF4F8FC));
    canvas.restore();
}

}  // namespace ui
