// The window: drawing, animation, the custom title bar and input.

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "../backend/backend.h"
#include "agent_browser.h"
#include "app.h"
#include "notify.h"
#include "update.h"
#include "chat.h"
#include "draw.h"
#include "editor.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"
#include "snow.h"

namespace app {
namespace {

struct Window {
    // Animation
    ULONGLONG lastFrame = 0;  // Zero when nothing was moving.
    bool moving = false;
    int seenHover = -1, seenPage = 0, seenMessages = 0;
    std::vector<uint32_t> ghost;  // The screen being left, fading out on top.
    int ghostWidth = 0, ghostHeight = 0;
    float ghostLeft = 0;  // 1 to 0.

    ui::TitleBar bar;
    float grab = 0;  // Where the scroll bar handle is held.

    // Middle-click scrolling, as in a browser: the further the mouse from the mark, the faster.
    bool selecting = false;  // Dragging over the chat's text.
    bool inTerminal = false; // ... or over the terminal's.
    bool scrolling = false;
    bool scrolled = false;   // The mouse left the mark, so letting go ends it.
    bool swallowUp = false;  // The click that ended it does nothing else.
    float markX = 0, markY = 0, mouseY = 0;
    float* offset = nullptr;  // What is being scrolled, and its limit and direction.
    float limit = 0, direction = 1;
    bool offScreen = false;  // Tests park the window where it can't be seen.

    // Back buffer: a GDI bitmap that Skia draws into directly.
    HDC memory = nullptr;
    HBITMAP bitmap = nullptr;
    void* pixels = nullptr;
    int width = 0;
    int height = 0;
};

Window win;

// Pixels per layout unit: the display's scaling times the chosen interface size.
float scaleOf(HWND window) {
    constexpr float kSizes[] = {0.9f, 1.0f, 1.1f, 1.25f};
    return GetDpiForWindow(window) / 96.0f * kSizes[state.model.uiScale & 3];
}

void resizeBuffer(HDC screen, int width, int height) {
    if (width == win.width && height == win.height) return;
    if (!win.memory) win.memory = CreateCompatibleDC(screen);

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;  // Top-down.
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    HBITMAP next = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &win.pixels, nullptr, 0);
    SelectObject(win.memory, next);
    if (win.bitmap) DeleteObject(win.bitmap);
    win.bitmap = next;
    win.width = width;
    win.height = height;
}

// ---- Animation ----

LARGE_INTEGER ticksPerSecond() {
    LARGE_INTEGER value;
    QueryPerformanceFrequency(&value);
    return value;
}

// Moves a value part of the way to its target: fast at first, gently at the end.
bool glide(float& value, float target, float dt, float speed, float close) {
    if (state.model.animations) value += (target - value) * (1 - std::exp(-dt * speed));
    if (!state.model.animations || std::fabs(target - value) < close) value = target;
    return value != target;
}

// Advances a 0 to 1 progress value over the given time.
bool advance(float& value, float dt, float seconds) {
    value = state.model.animations ? std::min(1.0f, value + dt / seconds) : 1.0f;
    return value < 1;
}

// Moves everything one frame on. True while something is still moving.
bool step() {
    ui::Model& m = state.model;
    ui::Motion& s = m.motion;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    static const LARGE_INTEGER rate = ticksPerSecond();
    const float dt = win.lastFrame ? std::min(0.05f, static_cast<float>(now.QuadPart - win.lastFrame) /
                                                         rate.QuadPart)
                                   : 1.0f / 60;

    // Things that restart when what they show changes.
    if (state.hovered != win.seenHover) win.seenHover = state.hovered, s.hover = 0;
    if (m.settingsPage != win.seenPage) win.seenPage = m.settingsPage, s.page = 0, s.pageScroll = 0;
    if (m.messagesVersion != win.seenMessages) {
        win.seenMessages = m.messagesVersion;
        s.chat = 0;
        s.chatScroll = m.chatScroll;
    }

    bool moving = false;
    moving |= glide(s.sidebar, m.sidebarOpen ? 1.0f : 0.0f, dt, 18, 0.002f);
    moving |= glide(s.panel, m.panelOpen ? 1.0f : 0.0f, dt, 18, 0.002f);
    moving |= glide(s.sidebarScroll, m.sidebarScroll, dt, 20, 0.5f);
    moving |= glide(s.chatScroll, m.chatScroll, dt, 20, 0.5f);
    moving |= glide(s.pageScroll, m.pageScroll, dt, 20, 0.5f);
    moving |= glide(s.nav, static_cast<float>(m.settingsPage), dt, 22, 0.01f);
    const bool on[ui::kToggles] = {m.allProjects, m.panelOpen,  m.wideChat,   m.confirmRemove,
                                   m.animations,  m.snow,       m.agentBrowser, m.showTools,
                                   m.flash,       m.sound,       m.notify,     m.tray,     m.checkUpdates, m.enabled[0], m.enabled[1], m.enabled[2],
                                   m.enabled[3]};
    for (int i = 0; i < ui::kToggles; ++i)
        moving |= glide(s.toggles[i], on[i] ? 1.0f : 0.0f, dt, 20, 0.01f);
    moving |= advance(s.enter, dt, 0.24f);
    moving |= advance(s.dialog, dt, 0.18f);
    moving |= advance(s.page, dt, 0.18f);
    moving |= advance(s.chat, dt, 0.2f);
    moving |= advance(s.hover, dt, 0.12f);
    if (win.ghostLeft > 0) {
        win.ghostLeft = m.animations ? std::max(0.0f, win.ghostLeft - dt / 0.18f) : 0;
        if (win.ghostLeft == 0) std::vector<uint32_t>().swap(win.ghost);  // Give the memory back.
        moving |= win.ghostLeft > 0;
    }

    win.lastFrame = moving ? now.QuadPart : 0;
    return moving;
}

// Puts the native message box where the drawing left room for it.
void placeEditor(float scale) {
    const SkRect& area = state.frame.editor;
    if (!state.model.editorShown || area.isEmpty()) return editor::hide();
    const RECT r{static_cast<LONG>(area.left() * scale), static_cast<LONG>(area.top() * scale),
                 static_cast<LONG>(area.right() * scale),
                 static_cast<LONG>(area.bottom() * scale)};
    const ui::Palette& p = ui::colors();
    editor::place(r, 14.5f * scale, p.text & 0xFFFFFF, p.card & 0xFFFFFF, ((p.dim & 0xFEFEFE) + (p.muted & 0xFEFEFE)) >> 1 & 0xFFFFFF);
}

// Draws the window into the back buffer. False when there is nothing to show.
bool render(HWND window, HDC screen, bool printing) {
    RECT client;
    GetClientRect(window, &client);
    if (client.right <= 0 || client.bottom <= 0) return false;
    resizeBuffer(screen, client.right, client.bottom);
    win.moving = step();

    ui::Model& model = state.model;
    const Run* here = shownRun();
    model.runningHere = here != nullptr;
    model.commands = here ? here->pending : std::vector<ui::Pending>{};
    model.asks = here ? here->asks : std::vector<ui::Ask>{};
    if (here) model.runSeconds = static_cast<int>((GetTickCount64() - here->started) / 1000);
    model.working.clear();
    model.asking.clear();
    for (const auto& run : state.runs) (run->asks.empty() ? model.working : model.asking).push_back(run->key);
    // The message box only shows when the screen is at rest; until then its text is drawn.
    model.editorShown = !printing && model.screen == ui::Screen::Main && !model.pageShown() && !model.searching &&
                        model.link.requests.empty() &&
                        model.menu == ui::Menu::None && win.ghostLeft == 0 && model.motion.enter >= 1;

    showTerminal(window);
    auto surface = SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(win.width, win.height),
                                          win.pixels, win.width * 4);
    const float scale = scaleOf(window);
    SkCanvas& canvas = *surface->getCanvas();
    canvas.scale(scale, scale);
    state.frame = ui::draw(canvas, win.width / scale, win.height / scale, model, state.hovered,
                           state.focused);
    // The chat is scrolled from its end: when it grows while you read further up, or when you
    // unfold some steps, move the offset so the text stays where it is.
    static float height = 0;
    static int version = -1;
    const float grown = state.frame.chatHeight - height;
    height = state.frame.chatHeight;
    const bool same = version == model.messagesVersion;
    version = model.messagesVersion;
    if (same && grown != 0 && height > 0 && (state.keepPlace || model.chatScroll > 1)) {
        model.chatScroll = std::max(0.0f, model.chatScroll + grown);
        model.motion.chatScroll = std::max(0.0f, model.motion.chatScroll + grown);
        state.frame = ui::draw(canvas, win.width / scale, win.height / scale, model, state.hovered,
                               state.focused);
    }
    state.keepPlace = false;
    if (!printing && fitTerminal()) InvalidateRect(window, nullptr, FALSE);
    if (!printing)
        showBrowser(window, scale, model.screen == ui::Screen::Main && win.ghostLeft == 0 && model.motion.enter >= 1);
    if (win.scrolling) {  // The mark the mouse is measured from.
        const float x = win.markX, y = win.markY;
        canvas.drawCircle(x, y, 15, ui::fill(ui::colors().raised));
        canvas.drawCircle(x, y, 15, ui::stroke(ui::colors().muted, 1));
        ui::icon(canvas, ui::kArrowUp, x - 6, y - 13, 12, ui::colors().text);
        canvas.save();
        canvas.rotate(180, x, y + 7);
        ui::icon(canvas, ui::kArrowUp, x - 6, y + 1, 12, ui::colors().text);
        canvas.restore();
    }
    win.bar.maximized = IsZoomed(window);
    ui::drawTitleBar(canvas, win.width / scale, win.bar);
    if (win.ghostLeft > 0 && win.ghostWidth == win.width && win.ghostHeight == win.height) {
        const SkPixmap old(SkImageInfo::MakeN32Premul(win.width, win.height), win.ghost.data(),
                           win.width * 4);
        SkPaint paint;
        paint.setAlphaf(win.ghostLeft * win.ghostLeft);
        canvas.save();
        canvas.resetMatrix();
        canvas.drawImage(SkImages::RasterFromPixmap(old, nullptr, nullptr), 0, 0,
                         SkSamplingOptions(), &paint);
        canvas.restore();
    }
    if (model.snow)
        snow::compose(static_cast<uint32_t*>(win.pixels), win.width, win.height, scale,
                      ui::colors().christmas);
    else snow::forget();
    if (!printing) placeEditor(scale);
    return true;
}

// Draws on the CPU only when Windows asks, so an idle window costs nothing.
void paint(HWND window) {
    PAINTSTRUCT ps;
    HDC screen = BeginPaint(window, &ps);
    if (render(window, screen, false))
        BitBlt(screen, 0, 0, win.width, win.height, win.memory, 0, 0, SRCCOPY);
    EndPaint(window, &ps);
    if (win.moving) {  // Wait for the screen to refresh, then draw the next frame.
        DwmFlush();
        InvalidateRect(window, nullptr, FALSE);
    }
}

int hitAt(HWND window, LPARAM position) {
    const float scale = scaleOf(window);
    const float x = GET_X_LPARAM(position) / scale;
    const float y = GET_Y_LPARAM(position) / scale;
    for (int i = static_cast<int>(state.frame.hits.size()) - 1; i >= 0; --i)  // Topmost first.
        if (state.frame.hits[i].enabled && state.frame.hits[i].bounds.contains(x, y)) return i;
    return -1;
}

bool windowsUsesDark() {
    DWORD light = 1;
    DWORD size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}

// Height of the invisible resize border Windows puts around a window.
int frameThickness(HWND window) {
    const UINT dpi = GetDpiForWindow(window);
    return GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) +
           GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

// Removes the standard caption but keeps the side and bottom frame, and with it the shadow.
LRESULT calculateFrame(HWND window, WPARAM wparam, LPARAM lparam) {
    RECT* r = wparam ? &reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam)->rgrc[0]
                     : reinterpret_cast<RECT*>(lparam);
    const LONG top = r->top;
    const LRESULT result = DefWindowProcW(window, WM_NCCALCSIZE, wparam, lparam);
    // A maximized window hangs over the screen edge by the frame, so step back inside.
    r->top = IsZoomed(window) ? top + frameThickness(window) : top;
    return result;
}

// Tells Windows what is under the mouse, so dragging, snapping and resizing work as usual.
LRESULT hitTest(HWND window, LPARAM lparam) {
    const LRESULT standard = DefWindowProcW(window, WM_NCHITTEST, 0, lparam);
    if (standard != HTCLIENT) return standard;

    POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    ScreenToClient(window, &point);
    RECT client;
    GetClientRect(window, &client);
    const float scale = scaleOf(window);
    const float x = point.x / scale;
    const float width = client.right / scale;

    if (!IsZoomed(window) && point.y < frameThickness(window)) {
        if (x < 12) return HTTOPLEFT;
        if (x > width - 12) return HTTOPRIGHT;
        return HTTOP;
    }
    const float y = point.y / scale;
    if (y >= ui::kCaptionHeight) return HTCLIENT;
    if (x >= width - ui::kCaptionButtonWidth) return HTCLOSE;
    if (x >= width - ui::kCaptionButtonWidth * 2) return HTMAXBUTTON;  // Windows 11 snap menu.
    if (x >= width - ui::kCaptionButtonWidth * 3) return HTMINBUTTON;
    // The rest of the top row drags the window, except over its own controls.
    for (const ui::Hit& hit : state.frame.hits)
        if (hit.enabled && hit.bounds.width() < width && hit.bounds.contains(x, y)) return HTCLIENT;
    return HTCAPTION;
}

int captionOf(WPARAM hit) {
    if (hit == HTMINBUTTON) return ui::kMinimize;
    if (hit == HTMAXBUTTON) return ui::kMaximize;
    if (hit == HTCLOSE) return ui::kClose;
    return ui::kNoCaption;
}

void setCaption(HWND window, int hovered, int pressed) {
    if (hovered == win.bar.hovered && pressed == win.bar.pressed) return;
    win.bar.hovered = hovered;
    win.bar.pressed = pressed;
    redraw(window);
}

void clickCaption(HWND window, int caption) {
    const WPARAM command = caption == ui::kMinimize ? SC_MINIMIZE
                           : caption == ui::kClose  ? SC_CLOSE
                           : IsZoomed(window)       ? SC_RESTORE
                                                    : SC_MAXIMIZE;
    PostMessageW(window, WM_SYSCOMMAND, command, 0);
}

// Puts the chat where the held scroll bar handle now is.
void dragTo(HWND window, float y) {
    const SkRect& track = state.frame.track;
    const float room = track.height() - state.frame.thumb.height();
    if (room <= 0) return;
    const float part = std::clamp((y - win.grab - track.top()) / room, 0.0f, 1.0f);
    state.model.chatScroll = state.model.motion.chatScroll = state.frame.contentMax * (1 - part);
    redraw(window);
}

// Window pixels. Only while nothing covers the sidebar.
bool onSidebarEdge(HWND window, int x, int y) {
    const float scale = scaleOf(window);
    return !state.model.searching && state.model.menu == ui::Menu::None &&
           state.frame.sidebarEdge.contains(x / scale, y / scale);
}

bool overText(HWND window) {
    POINT point;
    GetCursorPos(&point);
    ScreenToClient(window, &point);
    const float scale = scaleOf(window);
    for (const ui::Frame::Word& w : state.frame.words)
        if (w.bounds.contains(point.x / scale, point.y / scale)) return true;
    return false;
}

// Pressing on the conversation (not on a control in it) starts selecting its text.
void startSelecting(HWND window, LPARAM position) {
    const float scale = scaleOf(window);
    const float x = GET_X_LPARAM(position) / scale, y = GET_Y_LPARAM(position) / scale;
    ui::Model& model = state.model;
    if (model.screen != ui::Screen::Main || model.searching || model.menu != ui::Menu::None) return;
    if (!state.frame.chat.contains(x, y) || hitAt(window, position) >= 0) return;
    model.selectFrom = model.selectTo = ui::textAt(state.frame, x, y);
    redraw(window);
    if (model.selectFrom.message < 0) return;
    win.selecting = true;
    SetFocus(window);  // So Ctrl+C copies this and not the message box.
    SetCapture(window);
}

void select(HWND window, LPARAM position) {
    const float scale = scaleOf(window);
    const float x = GET_X_LPARAM(position) / scale, y = GET_Y_LPARAM(position) / scale;
    ui::Model& model = state.model;
    const SkRect& chat = state.frame.chat;
    // Dragging past an edge scrolls along.
    if (y < chat.top() + 8 || y > chat.bottom() - 8)
        model.chatScroll = std::clamp(model.chatScroll + (y < chat.top() + 8 ? 24.0f : -24.0f), 0.0f,
                                      state.frame.contentMax);
    const ui::Caret to = ui::textAt(state.frame, x, y);
    if (to.message >= 0) model.selectTo = to;
    redraw(window);
}

constexpr float kStill = 12;  // No movement this close to the mark.

void stopScrolling(HWND window) {
    if (!win.scrolling) return;
    win.scrolling = false;
    KillTimer(window, kScrollTimer);
    ReleaseCapture();
    redraw(window);
}

void startScrolling(HWND window, LPARAM position) {
    const float scale = scaleOf(window);
    const float x = GET_X_LPARAM(position) / scale, y = GET_Y_LPARAM(position) / scale;
    ui::Model& model = state.model;
    const ui::Frame& frame = state.frame;
    if (model.menu != ui::Menu::None || model.searching) return;
    if (frame.sidebar.contains(x, y)) {
        win.offset = &model.sidebarScroll, win.limit = frame.sidebarMax, win.direction = 1;
    } else if (model.screen == ui::Screen::Main && !model.pageShown()) {  // The chat counts from its end.
        win.offset = &model.chatScroll, win.limit = frame.contentMax, win.direction = -1;
    } else {
        win.offset = &model.pageScroll, win.limit = frame.contentMax, win.direction = 1;
    }
    if (win.limit <= 0) return;
    win.scrolling = true;
    win.scrolled = false;
    win.markX = x;
    win.markY = win.mouseY = y;
    SetFocus(window);  // So Esc comes here and not to the message box.
    SetCapture(window);
    SetTimer(window, kScrollTimer, 15, nullptr);
    SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
    redraw(window);
}

void onScrollTimer(HWND window) {
    const float away = win.mouseY - win.markY;
    const float past = std::fabs(away) - kStill;
    if (past <= 0) return;
    const float step = (past * 0.12f + past * past * 0.0015f) * (away < 0 ? -1 : 1);
    ui::Model& model = state.model;
    *win.offset = std::clamp(*win.offset + step * win.direction, 0.0f, win.limit);
    // No gliding: this already moves smoothly.
    model.motion.chatScroll = model.chatScroll;
    model.motion.sidebarScroll = model.sidebarScroll;
    model.motion.pageScroll = model.pageScroll;
    redraw(window);
}

void focusNext(int step) {
    const int count = static_cast<int>(state.frame.hits.size());
    for (int i = 0; i < count; ++i) {
        state.focused = state.focused < 0 ? (step > 0 ? 0 : count - 1)
                                      : (state.focused + step + count) % count;
        const ui::Hit& hit = state.frame.hits[state.focused];
        if (hit.enabled && !hit.bounds.isEmpty()) return;
    }
    state.focused = -1;
}

void activate(HWND window, int index) {
    const ui::Hit hit = state.frame.hits[index];
    run(window, hit.action, hit.arg);
}

void scroll(HWND window, WPARAM wparam, LPARAM lparam) {
    POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    ScreenToClient(window, &point);
    const float scale = scaleOf(window);
    const float x = point.x / scale;
    const float y = point.y / scale;
    const float delta = GET_WHEEL_DELTA_WPARAM(wparam) / static_cast<float>(WHEEL_DELTA) * 90;
    ui::Model& model = state.model;
    if (model.menu != ui::Menu::None) return;
    const ui::Frame& frame = state.frame;
    if (model.searching) {  // The wheel moves through the palette.
        model.paletteIndex = std::max(0, model.paletteIndex + (delta < 0 ? 1 : -1));
        model.paletteIndex = std::min(model.paletteIndex,
                                      static_cast<int>(ui::paletteItems(model).size()) - 1);
    } else if (frame.pane.contains(x, y))
        model.paneScroll = std::clamp(model.paneScroll - delta, 0.0f, frame.paneMax);
    else if (frame.terminal.contains(x, y))
        terminalWheel(static_cast<int>(delta / 30));
    else if (frame.sidebar.contains(x, y))
        model.sidebarScroll = std::clamp(model.sidebarScroll - delta, 0.0f, frame.sidebarMax);
    else if (model.screen == ui::Screen::Main && !model.pageShown())  // The chat counts from its end.
        model.chatScroll = std::clamp(model.chatScroll + delta, 0.0f, frame.contentMax);
    else
        model.pageScroll = std::clamp(model.pageScroll - delta, 0.0f, frame.contentMax);
    state.hovered = -1;
    redraw(window);
}

LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_NCCALCSIZE:
            return calculateFrame(window, wparam, lparam);
        case WM_NCHITTEST:
            return hitTest(window, lparam);
        case WM_NCMOUSEMOVE: {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE | TME_NONCLIENT, window, 0};
            TrackMouseEvent(&track);
            setCaption(window, captionOf(wparam), win.bar.pressed);
            break;
        }
        case WM_NCMOUSELEAVE:
            setCaption(window, ui::kNoCaption, ui::kNoCaption);
            break;
        // Our three buttons are handled here, or Windows would draw its old ones over them.
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (captionOf(wparam) == ui::kNoCaption) break;
            setCaption(window, captionOf(wparam), captionOf(wparam));
            return 0;
        case WM_NCLBUTTONUP: {
            const int caption = captionOf(wparam);
            if (caption == ui::kNoCaption) break;
            const bool clicked = caption == win.bar.pressed;
            setCaption(window, caption, ui::kNoCaption);
            if (clicked) clickCaption(window, caption);
            return 0;
        }
        case WM_ACTIVATE:
            win.bar.active = LOWORD(wparam) != WA_INACTIVE;
            if (!win.bar.active) stopScrolling(window);
            // A phone may have added chats while nobody was looking.
            if (win.bar.active && !state.model.link.allowed.empty())
                fetch(window, Kind::Library, L"GET", L"/library");
            updateSnow(window);
            redraw(window);
            break;
        case WM_PRINTCLIENT:  // Screenshots of a window that is not on screen.
            if (render(window, reinterpret_cast<HDC>(wparam), true))
                BitBlt(reinterpret_cast<HDC>(wparam), 0, 0, win.width, win.height, win.memory, 0, 0,
                       SRCCOPY);
            return 0;
        case WM_PAINT:
            paint(window);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            updateSnow(window);
            redraw(window);
            return 0;
        case WM_MOUSEMOVE: {
            if (win.scrolling) {
                win.mouseY = GET_Y_LPARAM(lparam) / scaleOf(window);
                win.scrolled |= std::fabs(win.mouseY - win.markY) > kStill;
                SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
                return 0;
            }
            if (state.model.resizing) {
                const float x = GET_X_LPARAM(lparam) / scaleOf(window);
                state.model.sidebarWidth = std::clamp(static_cast<int>(x), 220, 480);
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                redraw(window);
                return 0;
            }
            if (win.inTerminal) {
                terminalDrag(window, GET_X_LPARAM(lparam) / scaleOf(window),
                             GET_Y_LPARAM(lparam) / scaleOf(window), false);
                return 0;
            }
            if (state.model.resizingTerminal) {
                RECT client;
                GetClientRect(window, &client);
                const float scale = scaleOf(window);
                state.model.terminalHeight =
                    std::clamp(static_cast<int>((client.bottom - GET_Y_LPARAM(lparam)) / scale), 120, 900);
                SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
                redraw(window);
                return 0;
            }
            if (state.model.dragging) {
                dragTo(window, GET_Y_LPARAM(lparam) / scaleOf(window));
                return 0;
            }
            if (win.selecting) {
                select(window, lparam);
                return 0;
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
            const int hovered = hitAt(window, lparam);
            if (hovered != state.hovered) {
                state.hovered = hovered;
                // The pointer is on the mic: a click is likely, and starting takes a while.
                if (hovered >= 0 && state.frame.hits[hovered].action == ui::Action::Voice) warmVoice();
                redraw(window);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            state.hovered = -1;
            redraw(window);
            return 0;
        case WM_SETCURSOR:
            if (reinterpret_cast<HWND>(wparam) == window && LOWORD(lparam) == HTCLIENT) {
                POINT mouse{};
                GetCursorPos(&mouse);
                ScreenToClient(window, &mouse);
                const float scale = scaleOf(window);
                if (state.frame.terminalEdge.contains(mouse.x / scale, mouse.y / scale)) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
                    return TRUE;
                }
                if (state.hovered < 0 && state.frame.terminal.contains(mouse.x / scale, mouse.y / scale)) {
                    SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
                    return TRUE;
                }
                if (onSidebarEdge(window, mouse.x, mouse.y)) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
                SetCursor(LoadCursorW(nullptr, state.hovered >= 0 ? IDC_HAND
                                               : overText(window) ? IDC_IBEAM
                                                                  : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN: {
            if (win.scrolling) {
                stopScrolling(window);
                win.swallowUp = true;
                return 0;
            }
            const float scale = scaleOf(window);
            const float x = GET_X_LPARAM(lparam) / scale, y = GET_Y_LPARAM(lparam) / scale;
            if (state.frame.terminalEdge.contains(x, y)) {
                state.model.resizingTerminal = true;
                SetCapture(window);
                redraw(window);
                return 0;
            }
            if (state.model.menu == ui::Menu::None && !state.model.searching && state.model.terminalOpen &&
                state.frame.terminal.contains(x, y)) {
                state.model.field = ui::Field::Terminal;
                SetFocus(window);
                SetCapture(window);
                win.inTerminal = true;
                terminalDrag(window, x, y, true);
                return 0;
            }
            if (state.model.field != ui::Field::None) {  // A click elsewhere leaves the text box.
                state.model.field = ui::Field::None;
                redraw(window);
            }
            if (onSidebarEdge(window, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam))) {
                state.model.resizing = true;
                SetCapture(window);
                redraw(window);
                return 0;
            }
            if (!state.frame.track.contains(x, y)) {
                startSelecting(window, lparam);
                break;
            }
            // Grab the handle where it was clicked; a click beside it jumps there.
            const SkRect& thumb = state.frame.thumb;
            win.grab = y >= thumb.top() && y <= thumb.bottom() ? y - thumb.top() : thumb.height() / 2;
            state.model.dragging = true;
            SetCapture(window);
            dragTo(window, y);
            return 0;
        }
        case WM_MBUTTONDOWN:
            if (win.scrolling) stopScrolling(window);
            else startScrolling(window, lparam);
            return 0;
        case WM_MBUTTONUP:
            if (win.scrolled) stopScrolling(window);  // It was held and dragged.
            return 0;
        case WM_RBUTTONDOWN:
            stopScrolling(window);
            if (state.model.terminalOpen &&
                state.frame.terminal.contains(GET_X_LPARAM(lparam) / scaleOf(window),
                                              GET_Y_LPARAM(lparam) / scaleOf(window))) {
                state.model.field = ui::Field::Terminal;
                SetFocus(window);
                terminalRightClick(window);
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
            stopScrolling(window);
            win.selecting = false;
            state.model.dragging = false;
            win.inTerminal = false;
            state.model.resizingTerminal = false;
            if (state.model.resizing) {
                state.model.resizing = false;
                keepSettings();
            }
            redraw(window);
            return 0;
        case WM_LBUTTONUP: {
            if (win.swallowUp) {
                win.swallowUp = false;
                return 0;
            }
            if (state.model.dragging || state.model.resizing || state.model.resizingTerminal || win.inTerminal) {
                ReleaseCapture();
                return 0;
            }
            if (win.selecting) {
                ReleaseCapture();
                const ui::Caret &a = state.model.selectFrom, &b = state.model.selectTo;
                if (a.message == b.message && a.word == b.word && a.offset == b.offset)
                    state.model.selectFrom = state.model.selectTo = {};  // Just a click.
                redraw(window);
                return 0;
            }
            const int index = hitAt(window, lparam);
            state.focused = -1;
            if (index >= 0) {
                activate(window, index);
                return 0;
            }
            // A click beside the text box, inside the composer, still starts typing.
            const float scale = scaleOf(window);
            if (state.frame.editor.makeOutset(16, 12).contains(
                    GET_X_LPARAM(lparam) / scale,
                    GET_Y_LPARAM(lparam) / scale))
                editor::focus();

            return 0;
        }
        case WM_DROPFILES:
            dropFiles(window, reinterpret_cast<HDROP>(wparam));
            return 0;
        case WM_MOUSEWHEEL:
            stopScrolling(window);
            scroll(window, wparam, lparam);
            return 0;
        case WM_CHAR:
            if (state.model.field == ui::Field::Terminal && !state.model.searching)
                terminalChar(window, static_cast<wchar_t>(wparam));
            else if (state.model.field != ui::Field::None && !state.model.searching)
                onFieldChar(window, static_cast<wchar_t>(wparam));
            else
                onSearchKey(window, static_cast<wchar_t>(wparam));
            return 0;
        case WM_KEYDOWN:
            if (win.scrolling) {
                stopScrolling(window);
                if (wparam == VK_ESCAPE) return 0;
            }
            if (state.model.searching && onPaletteKey(window, wparam)) return 0;
            if (state.model.field == ui::Field::Terminal && !state.model.searching) {
                // The shell gets the keys; only Ctrl+J stays with the app.
                if (GetKeyState(VK_CONTROL) < 0 && wparam == 'J') onShortcut(window, wparam);
                else terminalKey(window, wparam);
                return 0;
            }
            if (state.model.field != ui::Field::None && !state.model.searching) {
                if (onFieldKey(window, wparam)) return 0;
                if (GetKeyState(VK_CONTROL) < 0 && (wparam == 'A' || wparam == 'V' || wparam == 'C'))
                    return 0;  // These arrive as characters for the box.
                if (wparam == VK_SPACE) return 0;
            }
            if (wparam == 'C' && GetKeyState(VK_CONTROL) < 0 && copySelection(window)) return 0;
            if (wparam == 'V' && GetKeyState(VK_CONTROL) < 0 && pasteFiles(window)) return 0;
            if (wparam == 'A' && GetKeyState(VK_CONTROL) < 0 && !state.model.searching &&
                state.model.screen == ui::Screen::Main) {
                selectAllChat(window);
                return 0;
            }
            if (wparam == VK_PRIOR || wparam == VK_NEXT) {  // Page up and down the chat.
                state.model.chatScroll = std::clamp(
                    state.model.chatScroll + (wparam == VK_PRIOR ? 400.0f : -400.0f), 0.0f,
                    state.frame.contentMax);
                redraw(window);
                return 0;
            }
            if (GetKeyState(VK_CONTROL) < 0 && onShortcut(window, wparam)) return 0;
            if (wparam == VK_ESCAPE && !state.model.searching) {
                onEscape(window);
            } else if (wparam == VK_TAB) {
                focusNext(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
                redraw(window);
            } else if ((wparam == VK_RETURN || wparam == VK_SPACE) && !state.model.searching &&
                       state.focused >= 0 &&
                       state.focused < static_cast<int>(state.frame.hits.size()) &&
                       state.frame.hits[state.focused].enabled) {
                activate(window, state.focused);
            }
            return 0;
        case WM_COMMAND:
            if (reinterpret_cast<HWND>(lparam) == editor::handle() && HIWORD(wparam) == EN_CHANGE)
                onDraftChanged(window);
            return 0;
        case WM_CTLCOLOREDIT:
            return reinterpret_cast<LRESULT>(editor::paint(reinterpret_cast<HDC>(wparam)));
        case WM_SETTINGCHANGE:  // Windows switched between light and dark.
            applyTheme(window);
            break;
        case WM_GETMINMAXINFO: {
            const float scale = GetDpiForWindow(window) / 96.0f;
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            info->ptMinTrackSize = {static_cast<LONG>(860 * scale), static_cast<LONG>(600 * scale)};
            return 0;
        }
        case WM_DPICHANGED: {
            const RECT* r = reinterpret_cast<RECT*>(lparam);
            SetWindowPos(window, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case kTerminalMessage:  // Gathered for a moment, so floods don't redraw for every piece.
            SetTimer(window, kTerminalTimer, 15, nullptr);
            return 0;
        case agent_browser::kMessage:
            agent_browser::onMessage(lparam);
            return 0;
        case kReplyMessage: {
            const std::unique_ptr<Reply> reply(reinterpret_cast<Reply*>(lparam));
            onReply(window, *reply);
            return 0;
        }
        case WM_TIMER:
            if (wparam == kLoginTimer) onLoginTimer(window);
            if (wparam == kUpdateTimer) onUpdateTimer(window);
            if (wparam == kRunTimer) onRunTimer(window);
            if (wparam == kScrollTimer) onScrollTimer(window);
            if (wparam == kLiveTimer) onLiveTimer(window);
            if (wparam == kScreenTimer) onScreenTimer(window);
            if (wparam == kConnectTimer) onConnectTimer(window);
            if (wparam == kNoticeTimer) onNoticeTimer(window);
            if (wparam == kTerminalTimer) onTerminalTimer(window);
            if (wparam == kSnowTimer && win.memory)
                snow::step(window, static_cast<uint32_t*>(win.pixels), win.memory, scaleOf(window));
            return 0;
        case WM_MOVE:
            browserMoved();
            break;
        case WM_CLOSE:
            if (!state.model.tray || !notify::present()) break;
            ShowWindow(window, SW_HIDE);
            updateSnow(window);
            if (!state.trayTold) {
                state.trayTold = true;
                keepSettings();
                notify::show(window, "Still running in the tray",
                             "Replies carry on. Right-click the icon to quit.");
            }
            return 0;
        case notify::kMessage:
            switch (notify::onMessage(window, wparam, lparam)) {
                case notify::Asked::Open: notify::raise(window); break;
                case notify::Asked::OpenNotice: openNotice(window, notify::clicked()); break;
                case notify::Asked::Quit: DestroyWindow(window); break;
                default: break;
            }
            return 0;
        case WM_DESTROY:
            notify::remove(window);
            PostQuitMessage(0);
            return 0;
    }
    // Messages Windows numbers when the app starts.
    static const UINT taskbar = RegisterWindowMessageW(L"TaskbarCreated");  // Explorer restarted.
    if (message == notify::quitMessage()) DestroyWindow(window);
    else if (message == notify::showMessage()) notify::raise(window);
    else if (message == taskbar) notify::create(window);
    else return DefWindowProcW(window, message, wparam, lparam);
    return 0;
}

// Brings a copy of this program that already uses the same data to the front. One per tray.
bool alreadyOpen(const wchar_t* className, HANDLE data) {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    for (HWND other = nullptr; (other = FindWindowExW(nullptr, other, className, nullptr));) {
        if (GetPropW(other, L"T3NativeData") != data) continue;
        DWORD process = 0, length = MAX_PATH;
        GetWindowThreadProcessId(other, &process);
        const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!handle) continue;
        wchar_t path[MAX_PATH];
        const bool same = QueryFullProcessImageNameW(handle, 0, path, &length) && _wcsicmp(path, self) == 0;
        CloseHandle(handle);
        if (!same) continue;
        AllowSetForegroundWindow(process);
        PostMessageW(other, notify::showMessage(), 0, 0);
        return true;
    }
    return false;
}

// Stands for the data folder, which tests move.
HANDLE dataMark() {
    wchar_t folder[MAX_PATH];
    const DWORD length = GetEnvironmentVariableW(L"T3N_DATA_DIR", folder, MAX_PATH);
    const std::wstring_view text(folder, length < MAX_PATH ? length : 0);
    return reinterpret_cast<HANDLE>(std::hash<std::wstring_view>{}(text) | 1);
}

}  // namespace

void redraw(HWND window) { InvalidateRect(window, nullptr, FALSE); }

void applyTheme(HWND window) {
    const bool dark = state.model.theme == ui::Theme::Dark ||
                      (state.model.theme == ui::Theme::System && windowsUsesDark());
    ui::setLook(dark, state.model.accent);
    const BOOL value = dark;  // The frame and system menu.
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &value, sizeof(value));
    redraw(window);
}

// Remembers what is on screen, to fade out over whatever comes next.
void keepGhost() {
    if (!win.pixels || !state.model.animations) return;
    const uint32_t* pixels = snow::clean(win.width, win.height);  // Without the flakes.
    if (!pixels) pixels = static_cast<const uint32_t*>(win.pixels);
    win.ghost.assign(pixels, pixels + static_cast<size_t>(win.width) * win.height);
    win.ghostWidth = win.width;
    win.ghostHeight = win.height;
}

// Call after a change that may have replaced the screen; keepGhost() came before it.
void startTransition(ui::Screen before, bool darkBefore, SkColor accentBefore) {
    const ui::Screen after = state.model.screen;
    const bool recolored =
        darkBefore != ui::colors().dark || accentBefore != ui::colors().accent;
    if (after == ui::Screen::Settings && before == ui::Screen::Main) {
        state.model.motion.dialog = 0;  // The dialog animates itself over the app.
        win.ghostLeft = 0;
    } else if (before != after || recolored) {
        if (!win.ghost.empty()) win.ghostLeft = 1;
        if (before != after && before != ui::Screen::Settings) state.model.motion.enter = 0;
    }
    if (win.ghostLeft == 0) std::vector<uint32_t>().swap(win.ghost);
}

// Snow falls only while the window is in front, so it costs nothing in the background.
void updateSnow(HWND window) {
    const bool falling = state.model.snow && IsWindowVisible(window) && !IsIconic(window) && (win.bar.active || win.offScreen);
    if (falling) SetTimer(window, kSnowTimer, 33, nullptr);
    else KillTimer(window, kSnowTimer);
}

}  // namespace app

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    if (__argc > 1 && std::wstring_view(__wargv[1]) == L"--backend") {
        std::vector<std::string> words{"T3Native"};  // All plain ASCII.
        for (int i = 2; i < __argc; ++i) {
            std::string& word = words.emplace_back();
            for (const wchar_t* c = __wargv[i]; *c; ++c) word += static_cast<char>(*c);
        }
        std::vector<char*> argv;
        for (std::string& word : words) argv.push_back(word.data());
        return backend::run(static_cast<int>(argv.size()), argv.data());
    }
    if (__argc > 2 && std::wstring_view(__wargv[1]) == L"--browser-mcp")
        return agent_browser::mcp(__wargv[2]);
    using namespace app;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // For the folder picker.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = procedure;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXICON),
                                             GetSystemMetrics(SM_CYICON), 0));
    wc.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON),
                                               GetSystemMetrics(SM_CYSMICON), 0));
    wc.lpszClassName = L"T3Native";
    RegisterClassExW(&wc);
    if (alreadyOpen(wc.lpszClassName, dataMark())) return 0;

    // Start large enough for the main screen, but never larger than the desktop.
    const float scale = GetDpiForSystem() / 96.0f;
    RECT desktop{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &desktop, 0);
    const int width = std::min(static_cast<int>(1440 * scale), static_cast<int>(desktop.right - desktop.left));
    const int height = std::min(static_cast<int>(900 * scale), static_cast<int>(desktop.bottom - desktop.top));
    win.offScreen = GetEnvironmentVariableW(L"T3N_OFFSCREEN", nullptr, 0) != 0;  // Tests.
    HWND window = CreateWindowExW(win.offScreen ? WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE : 0,
                                  wc.lpszClassName, L"T3 Code Native (T3++)",
                                  WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                  win.offScreen ? -20000 : CW_USEDEFAULT,
                                  win.offScreen ? 0 : CW_USEDEFAULT, width, height, nullptr,
                                  nullptr, instance, nullptr);
    if (!window) return 1;
    SetPropW(window, L"T3NativeData", dataMark());

    // Apply the custom frame before the window is first shown.
    SetWindowPos(window, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    editor::create(window, {[window] { onDraftChanged(window); }, [window] { sendMessage(window); },
                            [window] { return pasteFiles(window); },
                            [window] { onEscape(window); },
                            [window](WPARAM key) { return onShortcut(window, key); },
                            [window](WPARAM key) { return suggestionKey(window, key); },
                            [window] {
                                updateSuggestions(window);
                                redraw(window);
                            }});
    loadSettings();
    state.model.version = update::current();
    editor::setSendWithControl(state.model.sendKey == 1);
    applyTheme(window);
    state.model.motion.sidebar = state.model.sidebarOpen ? 1.0f : 0.0f;
    state.model.motion.panel = state.model.panelOpen ? 1.0f : 0.0f;
    state.model.motion.enter = 0;
    notify::create(window);
    start(window);
    agent_browser::serve(window);
    DragAcceptFiles(window, TRUE);
    SetTimer(window, kLiveTimer, 1000, nullptr);
    SetTimer(window, kScreenTimer, 350, nullptr);
    SetTimer(window, kConnectTimer, 2000, nullptr);
    SetTimer(window, kNoticeTimer, 2000, nullptr);
    // A first look for a new version once the app has settled. Tests stay off the network.
    if (!win.offScreen || GetEnvironmentVariableW(L"T3N_UPDATE_AS", nullptr, 0))
        SetTimer(window, kUpdateTimer, 5000, nullptr);
    ShowWindow(window, win.offScreen ? SW_SHOWNOACTIVATE : show);
    updateSnow(window);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
