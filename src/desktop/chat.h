#pragma once

#include "draw.h"

namespace ui {

// Draws the open thread's messages between top and bottom, in a column at x, with the scroll bar
// at barRight. Returns how far it can be scrolled up from the end.
float drawChat(View& view, float x, float top, float bottom, float width, float barRight);

// The place in the text nearest to a point, from what was last drawn.
Caret textAt(const Frame& frame, float x, float y);
// What is selected, as plain text.
std::string selectedText(const Model& model);

// The text of a message's nth code block, for its copy button.
std::string codeBlock(const std::string& message, int n);

}  // namespace ui
