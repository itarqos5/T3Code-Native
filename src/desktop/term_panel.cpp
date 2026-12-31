// The terminals: one shell for each project, kept running while the app is open.

#include <algorithm>
#include <map>

#include "app.h"
#include "pty.h"
#include "term_screen.h"

namespace app {
namespace {

struct Terminal {
    term::Screen screen;
    std::unique_ptr<pty::Session> session;
};

std::map<std::string, std::unique_ptr<Terminal>> terminals;  // By project folder.

std::string folder() {
    const int index = ui::shownProject(state.model);
    return index < 0 ? std::string() : state.model.projects[index].path;
}

Terminal* current() {
    const auto found = terminals.find(folder());
    return found == terminals.end() ? nullptr : found->second.get();
}

void send(const std::string& bytes) {
    Terminal* it = current();
    if (!it) return;
    state.model.terminalScroll = 0;  // Typing comes back to the newest line.
    state.model.terminalFrom = state.model.terminalTo = {};
    it->session->write(bytes);
}

bool selecting() {
    const ui::Model& m = state.model;
    return m.terminalFrom.line != m.terminalTo.line || m.terminalFrom.column != m.terminalTo.column;
}

void copy(HWND window) {
    Terminal* it = current();
    if (!it) return;
    ui::TermPoint from = state.model.terminalFrom, to = state.model.terminalTo;
    if (to.line < from.line || (to.line == from.line && to.column < from.column)) std::swap(from, to);
    copyText(window, it->screen.text(from.line, from.column, to.line, to.column));
    state.model.terminalFrom = state.model.terminalTo = {};
}

void paste(HWND window) {
    Terminal* it = current();
    if (!it || !OpenClipboard(window)) return;
    std::string pasted;
    if (const HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* locked = static_cast<const wchar_t*>(GlobalLock(data))) {
            pasted = narrow(locked);
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    std::string out;
    for (const char c : pasted)
        if (c == '\n') out += '\r';
        else if (c != '\r' && c != 27) out += c;  // An escape could end the paste early.
    if (out.empty()) return;
    send(it->screen.bracketedPaste() ? "\x1b[200~" + out + "\x1b[201~" : out);
}

ui::TermPoint pointAt(float x, float y) {
    const ui::Frame& frame = state.frame;
    const float column = (x - frame.terminal.left()) / frame.terminalCellWidth;
    const int row = static_cast<int>((y - frame.terminal.top()) / frame.terminalRowHeight);
    return {frame.terminalFirstLine + std::clamp(row, 0, frame.terminalRows - 1),
            std::clamp(static_cast<int>(column + 0.5f), 0, frame.terminalCols)};
}

}  // namespace

void toggleTerminal(HWND window) {
    ui::Model& model = state.model;
    if (folder().empty()) return;
    model.terminalOpen = !model.terminalOpen;
    model.field = model.terminalOpen ? ui::Field::Terminal : ui::Field::None;
    if (model.terminalOpen) SetFocus(window);
}

void endTerminal() {
    terminals.erase(folder());
    state.model.terminal = nullptr;
}

void showTerminal(HWND window) {
    ui::Model& model = state.model;
    model.terminal = nullptr;
    model.terminalEnded = false;
    if (!model.terminalOpen || model.pageShown() || model.screen != ui::Screen::Main) return;
    const std::string path = folder();
    if (path.empty()) return;
    auto& slot = terminals[path];
    if (!slot) {
        auto made = std::make_unique<Terminal>();
        const int cols = state.frame.terminalCols ? state.frame.terminalCols : 100;
        const int rows = state.frame.terminalRows ? state.frame.terminalRows : 14;
        made->screen.resize(cols, rows);
        made->session = pty::Session::start(widen(path), cols, rows, window, kTerminalMessage);
        if (!made->session) return;
        slot = std::move(made);
        model.terminalScroll = 0;
        model.terminalFrom = model.terminalTo = {};
    }
    model.terminal = &slot->screen;
    model.terminalEnded = slot->session->ended();
}

bool fitTerminal() {
    Terminal* it = state.model.terminal ? current() : nullptr;
    const int cols = state.frame.terminalCols, rows = state.frame.terminalRows;
    if (!it || state.frame.terminal.isEmpty() || (cols == it->screen.cols() && rows == it->screen.rows()))
        return false;
    it->screen.resize(cols, rows);
    it->session->resize(it->screen.cols(), it->screen.rows());
    return true;
}

void onTerminalTimer(HWND window) {
    KillTimer(window, kTerminalTimer);
    bool changed = false;
    for (auto& [path, it] : terminals) {
        const std::string bytes = it->session->take();
        const int before = it->screen.history();
        it->screen.write(bytes);
        it->session->write(it->screen.takeReply());
        if (path != folder()) continue;
        changed = true;
        // Someone reading further up stays where they were.
        if (state.model.terminalScroll > 0) state.model.terminalScroll += it->screen.history() - before;
    }
    if (changed && state.model.terminalOpen) redraw(window);
}

void terminalChar(HWND window, wchar_t c) {
    static wchar_t high = 0;
    Terminal* it = current();
    if (!it) return;
    if (c == 22) paste(window);                  // Ctrl+V
    else if (c == 3 && selecting()) copy(window);  // Ctrl+C with something selected copies it.
    else if (c == 10) return;                    // Ctrl+J opens and closes the drawer.
    else if (c == L'\b') send("\x7f");
    else if (c == 127) send("\b");               // Ctrl+Backspace.
    else if (c == L'\t' && GetKeyState(VK_SHIFT) < 0) send("\x1b[Z");
    else if (IS_HIGH_SURROGATE(c)) high = c;
    else {
        const wchar_t pair[3] = {IS_LOW_SURROGATE(c) && high ? high : c,
                                 IS_LOW_SURROGATE(c) && high ? c : L'\0', L'\0'};
        high = 0;
        send(c == 0 ? std::string(1, '\0') : narrow(pair));
    }
    redraw(window);
}

void terminalKey(HWND window, WPARAM key) {
    Terminal* it = current();
    if (!it) return;
    const bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    if (shift && (key == VK_PRIOR || key == VK_NEXT)) {
        terminalWheel(key == VK_PRIOR ? 10 : -10);
        return redraw(window);
    }
    const int modifier = 1 + (shift ? 1 : 0) + (ctrl ? 4 : 0);
    const auto letter = [&](char final) {  // Arrows, Home and End.
        if (modifier > 1) return "\x1b[1;" + std::to_string(modifier) + final;
        return std::string(it->screen.applicationKeys() ? "\x1bO" : "\x1b[") + final;
    };
    const auto numbered = [&](int number) {
        return "\x1b[" + std::to_string(number) + (modifier > 1 ? ";" + std::to_string(modifier) : "") + "~";
    };
    constexpr int kFunction[] = {15, 17, 18, 19, 20, 21, 23, 24};  // F5 to F12.
    switch (key) {
        case VK_UP: send(letter('A')); break;
        case VK_DOWN: send(letter('B')); break;
        case VK_RIGHT: send(letter('C')); break;
        case VK_LEFT: send(letter('D')); break;
        case VK_HOME: send(letter('H')); break;
        case VK_END: send(letter('F')); break;
        case VK_INSERT: send(numbered(2)); break;
        case VK_DELETE: send(numbered(3)); break;
        case VK_PRIOR: send(numbered(5)); break;
        case VK_NEXT: send(numbered(6)); break;
        default:
            if (key >= VK_F1 && key <= VK_F4) send(std::string("\x1bO") + static_cast<char>('P' + key - VK_F1));
            else if (key >= VK_F5 && key <= VK_F12) send(numbered(kFunction[key - VK_F5]));
            else return;  // Characters arrive on their own.
    }
    redraw(window);
}

void terminalWheel(int lines) {
    Terminal* it = current();
    if (!it) return;
    if (it->screen.alternate()) {  // A full-screen program scrolls with the arrows.
        for (int i = 0; i < std::min(std::abs(lines), 10); ++i)
            it->session->write(lines > 0 ? "\x1b[A" : "\x1b[B");
        return;
    }
    state.model.terminalScroll = std::clamp(state.model.terminalScroll + lines, 0, it->screen.history());
}

void terminalDrag(HWND window, float x, float y, bool start) {
    const ui::TermPoint at = pointAt(x, y);
    if (start) state.model.terminalFrom = at;
    state.model.terminalTo = at;
    redraw(window);
}

void terminalRightClick(HWND window) {
    if (selecting()) copy(window);
    else paste(window);
    redraw(window);
}

}  // namespace app
