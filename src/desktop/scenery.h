#pragma once

// The pictures drawn behind the sidebar, one for each theme.

#include "draw.h"

namespace ui {

void sidebarTop(SkCanvas& canvas, float width);                   // Behind the app's name.
void sidebarBottom(SkCanvas& canvas, float width, float bottom);  // Above the sidebar's footer.
void santaHat(SkCanvas& canvas, float x, float y);                // On the name, at Christmas.

}  // namespace ui
