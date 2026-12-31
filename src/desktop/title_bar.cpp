// The minimize, maximize and close buttons, over the top right corner as in T3 Code.
// The window handles clicks and dragging; this file only draws.

#include "draw.h"

namespace ui {

void drawTitleBar(SkCanvas& canvas, float width, const TitleBar& bar) {
    const SkColor ink = bar.active ? colors().text : colors().dim;
    for (int i = kMinimize; i <= kClose; ++i) {
        const float left = width - kCaptionButtonWidth * static_cast<float>(kClose + 1 - i);
        SkColor color = ink;
        if (bar.hovered == i) {
            const bool down = bar.pressed == i;
            const SkColor hot = i == kClose ? (down ? 0xFF94201A : 0xFFC42B1C)
                                            : (down ? colors().raised : colors().raisedHover);
            canvas.drawRect(SkRect::MakeXYWH(left, 0, kCaptionButtonWidth, kCaptionHeight - 1),
                            fill(hot));
            color = i == kClose ? kWhite : colors().text;
        }
        const float x = left + kCaptionButtonWidth / 2;
        const float y = kCaptionHeight / 2;
        const SkPaint pen = stroke(color, 1);
        if (i == kMinimize) {
            canvas.drawLine(x - 5, y + 0.5f, x + 5, y + 0.5f, pen);
        } else if (i == kClose) {
            canvas.drawLine(x - 5, y - 5, x + 5, y + 5, pen);
            canvas.drawLine(x - 5, y + 5, x + 5, y - 5, pen);
        } else if (bar.maximized) {  // Restore: two overlapping squares.
            canvas.drawRect(SkRect::MakeXYWH(x - 4.5f, y - 2.5f, 7, 7), pen);
            canvas.drawLine(x - 2.5f, y - 4.5f, x + 4.5f, y - 4.5f, pen);
            canvas.drawLine(x + 4.5f, y - 4.5f, x + 4.5f, y + 2.5f, pen);
        } else {
            canvas.drawRect(SkRect::MakeXYWH(x - 4.5f, y - 4.5f, 9, 9), pen);
        }
    }
}

}  // namespace ui
