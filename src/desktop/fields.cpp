// Typing into the text boxes the app draws itself.

#include <algorithm>

#include "app.h"

namespace app {
namespace {

// Keeps whole characters when cutting text.
void dropLast(std::string& text) {
    while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back();
    if (!text.empty()) text.pop_back();
}

}  // namespace

void typeInto(HWND window, std::string& text, bool& all, wchar_t c, size_t limit) {
    static wchar_t high = 0;  // The first half of an emoji.
    if (c == 1) {  // Ctrl+A
        all = !text.empty();
        return;
    }
    if (all && (c >= 32 || c == L'\b' || c == 22)) {
        text.clear();
        all = false;
        if (c == L'\b' || c == 127) return;
    }
    if (c == 127) {  // Ctrl+Backspace.
        while (!text.empty() && text.back() == ' ') text.pop_back();
        while (!text.empty() && text.back() != ' ') text.pop_back();
    } else if (c == 22 && OpenClipboard(window)) {  // Ctrl+V
        if (const HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
            if (const auto* locked = static_cast<const wchar_t*>(GlobalLock(data))) {
                std::wstring pasted = locked;
                GlobalUnlock(data);
                pasted = pasted.substr(0, pasted.find_first_of(L"\r\n"));
                text += narrow(pasted.c_str());
            }
        }
        CloseClipboard();
    } else if (c == L'\b') {
        dropLast(text);
    } else if (IS_HIGH_SURROGATE(c)) {
        high = c;
    } else if (c >= 32) {
        const wchar_t pair[3] = {high && IS_LOW_SURROGATE(c) ? high : c,
                                 high && IS_LOW_SURROGATE(c) ? c : L'\0', L'\0'};
        high = 0;
        text += narrow(pair);
    }
    while (text.size() > limit) dropLast(text);
}

void onFieldChar(HWND window, wchar_t c) {
    ui::Model& model = state.model;
    if (model.field == ui::Field::None) return;
    ui::TextBox& box = model.boxes[static_cast<int>(model.field)];
    typeInto(window, box.text, box.all, c, 2000);
    redraw(window);
}

bool onFieldKey(HWND window, WPARAM key) {
    ui::Model& model = state.model;
    if (key == VK_ESCAPE) {
        model.field = ui::Field::None;
    } else if (key == VK_RETURN) {
        if (model.field == ui::Field::Commit) run(window, ui::Action::GitCommit, 0);
        else if (model.field == ui::Field::Branch) submitBranch(window);
        else if (model.field == ui::Field::Address) submitAddress(window);
    } else {
        return false;
    }
    redraw(window);
    return true;
}

}  // namespace app
