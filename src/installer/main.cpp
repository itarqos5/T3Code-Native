// The installer's window. For now it only shows what installing will look like: nothing is
// copied, written or registered.

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "draw.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradientShader.h"

namespace {

using ui::colors;

constexpr int kWidth = 720, kHeight = 480;  // Before display scaling.

enum class Screen { Welcome, Options, Installing, Done };
enum Press {
    kCloseWindow, kMinimizeWindow, kInstall, kCustomize, kBack, kBrowse, kCancel, kFinish, kLaunch,
    kDesktop, kStartMenu, kAtSignIn,  // The checkboxes, in the order of Setup::chosen.
};

struct Setup {
    Screen screen = Screen::Welcome;
    ui::Model model;  // Only its hover fade is used.
    ui::Frame frame;
    int hovered = -1;
    float scale = 1;
    HICON icon = nullptr;
    bool chosen[3] = {true, true, false};
    bool launch = true;
    ULONGLONG started = 0;  // When the pretend install began.
} setup;

// A button whose press is told apart by its number.
void button(ui::View& view, const SkRect& r, const std::string& label, Press press,
            bool primary = false) {
    view.button(r, label, ui::Action::Continue, press, primary);
}

void windowButton(ui::View& view, float left, ui::Icon which, Press press) {
    const SkRect r = SkRect::MakeXYWH(left, 8, 34, 30);
    const bool hot = view.hit(r, ui::Action::Continue, press);
    if (hot) ui::round(view.canvas, r, 7, press == kCloseWindow ? 0xFFC42B1C : colors().raisedHover);
    if (which == ui::kStop)
        view.canvas.drawLine(r.centerX() - 5, r.centerY(), r.centerX() + 5, r.centerY(),
                             ui::stroke(colors().muted));
    else
        ui::icon(view.canvas, which, r.centerX() - 7, r.centerY() - 7, 14,
                 hot ? ui::kWhite : colors().muted);
}

void welcome(ui::View& view) {
    SkCanvas& canvas = view.canvas;
    const float middle = kWidth / 2.0f;
    ui::centered(canvas, "T3 Code Native", middle, 232, ui::font(30, true), colors().text);
    ui::centered(canvas, "A small, fast home for Claude Code and Codex.", middle, 262, ui::font(14.5f),
                 colors().muted);
    button(view, SkRect::MakeXYWH(middle - 120, 306, 240, 42), "Install", kInstall, true);
    button(view, SkRect::MakeXYWH(middle - 120, 358, 240, 36), "Customize", kCustomize);
}

void checkbox(ui::View& view, float x, float y, const std::string& label, Press press) {
    const bool on = press == kLaunch ? setup.launch : setup.chosen[press - kDesktop];
    const SkRect row = SkRect::MakeXYWH(x - 8, y - 6, press == kLaunch ? 200.0f : 320.0f, 32);
    if (view.hit(row, ui::Action::Continue, press))
        ui::round(view.canvas, row, 8, view.hover(colors().raised));
    const SkRect mark = SkRect::MakeXYWH(x, y, 20, 20);
    ui::box(view.canvas, mark, 6, on ? colors().accent : colors().card,
            on ? colors().accent : colors().raisedHover);
    if (on) ui::icon(view.canvas, ui::kCheck, x + 3, y + 3, 14, ui::kWhite);
    ui::text(view.canvas, label, x + 34, y + 15, ui::font(14), colors().text);
}

void options(ui::View& view) {
    SkCanvas& canvas = view.canvas;
    ui::text(canvas, "Customize", 48, 76, ui::font(24, true), colors().text);
    ui::text(canvas, "Where it goes, and how you open it.", 48, 102, ui::font(14), colors().muted);

    ui::text(canvas, "Install location", 48, 150, ui::font(13, true), colors().text);
    const SkRect field = SkRect::MakeXYWH(48, 162, 512, 38);
    ui::box(canvas, field, 9, colors().card, colors().border);
    ui::icon(canvas, ui::kFolder, 60, 173, 16, colors().muted);
    ui::text(canvas, "%LOCALAPPDATA%\\Programs\\T3 Code Native", 86, 186, ui::font(13.5f),
             colors().text);
    button(view, SkRect::MakeXYWH(570, 162, 102, 38), "Browse", kBrowse);

    checkbox(view, 48, 232, "Desktop shortcut", kDesktop);
    checkbox(view, 48, 270, "Start menu shortcut", kStartMenu);
    checkbox(view, 48, 308, "Open when I sign in", kAtSignIn);

    button(view, SkRect::MakeXYWH(48, 390, 100, 38), "Back", kBack);
    button(view, SkRect::MakeXYWH(532, 390, 140, 38), "Install", kInstall, true);
}

constexpr UINT_PTR kProgressTimer = 1;
constexpr float kDuration = 4000;  // Milliseconds the preview takes to fill the bar.

float progress() {
    return std::min(1.0f, static_cast<float>(GetTickCount64() - setup.started) / kDuration);
}

void installing(ui::View& view) {
    SkCanvas& canvas = view.canvas;
    const float middle = kWidth / 2.0f, done = progress();
    ui::centered(canvas, "Installing T3 Code Native", middle, 190, ui::font(22, true), colors().text);
    const char* step = done < 0.35f   ? "Copying the app\xE2\x80\xA6"
                       : done < 0.7f  ? "Copying the backend\xE2\x80\xA6"
                       : done < 0.9f  ? "Creating shortcuts\xE2\x80\xA6"
                                      : "Finishing up\xE2\x80\xA6";
    ui::centered(canvas, step, middle, 220, ui::font(14), colors().muted);

    const SkRect track = SkRect::MakeXYWH(middle - 200, 250, 400, 8);
    ui::round(canvas, track, 4, colors().raised);
    ui::round(canvas, SkRect::MakeXYWH(track.left(), track.top(), std::max(8.0f, 400 * done), 8), 4,
              colors().accent);
    ui::centered(canvas, std::to_string(static_cast<int>(done * 100)) + "%", middle, 286,
                 ui::font(13), colors().dim);
    button(view, SkRect::MakeXYWH(middle - 60, 370, 120, 36), "Cancel", kCancel);
}

void done(ui::View& view) {
    SkCanvas& canvas = view.canvas;
    const float middle = kWidth / 2.0f;
    canvas.drawCircle(middle, 140, 38, ui::fill(ui::faded(colors().success, 0.16f)));
    ui::icon(canvas, ui::kCheck, middle - 22, 118, 44, colors().success);
    ui::centered(canvas, "You're all set", middle, 224, ui::font(26, true), colors().text);
    ui::centered(canvas, "T3 Code Native is ready to use.", middle, 252, ui::font(14.5f),
                 colors().muted);
    checkbox(view, middle - 82, 290, "Open it when I finish", kLaunch);
    button(view, SkRect::MakeXYWH(middle - 120, 346, 240, 42), "Finish", kFinish, true);
}

// The app icon's twilight, full size: an aurora over layers of soft cloud, slowly drifting.
void backdrop(SkCanvas& canvas) {
    const float t = static_cast<float>(GetTickCount64() % 3600000) / 1000;
    const SkRect all = SkRect::MakeWH(kWidth, kHeight);

    // Night at the top, warming to indigo low down.
    const SkPoint ends[] = {{0, 0}, {0, kHeight}};
    const SkColor night[] = {0xFF05060F, 0xFF0A0C22, 0xFF17123A};
    SkPaint sky;
    sky.setShader(SkGradientShader::MakeLinear(ends, night, nullptr, 3, SkTileMode::kClamp));
    sky.setDither(true);
    canvas.drawRect(all, sky);

    // Aurora ribbons: wide strokes, blurred until they are only light.
    const auto ribbon = [&](float y, float swing, float phase, float wide, SkColor from, SkColor to) {
        SkPath path;
        const float a = std::sin(t * 0.21f + phase) * swing, c = std::cos(t * 0.17f + phase) * swing;
        path.moveTo(-60, y + c);
        path.cubicTo(180, y - 110 + a, 420, y + 90 - c, kWidth + 60, y - 70 + a);
        const SkPoint across[] = {{0, 0}, {kWidth, 0}};
        const SkColor colorsOf[] = {from, to};
        SkPaint paint = ui::stroke(ui::kWhite, wide);
        paint.setShader(SkGradientShader::MakeLinear(across, colorsOf, nullptr, 2, SkTileMode::kClamp));
        paint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, wide * 0.45f));
        paint.setDither(true);
        canvas.drawPath(path, paint);
    };
    ribbon(150, 26, 0.0f, 70, 0x902563EB, 0x706D28D9);
    ribbon(115, 34, 2.2f, 30, 0x5538BDF8, 0x80A855F7);

    // Light behind the icon.
    const SkColor halo[] = {0x556D7BFF, 0x006D7BFF};
    SkPaint light;
    light.setShader(SkGradientShader::MakeRadial({kWidth / 2.0f, 132}, 190, halo, nullptr, 2,
                                                 SkTileMode::kClamp));
    light.setDither(true);
    canvas.drawRect(all, light);

    // Cloud banks, nearer ones darker and faster.
    const auto clouds = [&](float y, float height, float length, float speed, SkColor top,
                            SkColor bottom) {
        SkPath path;
        path.moveTo(0, kHeight);
        for (float x = 0; x <= kWidth + 8; x += 8) {
            const float u = (x + t * speed) / length;
            path.lineTo(x, y - height * (0.65f * std::sin(u) + 0.35f * std::sin(u * 2.3f + 1.7f)));
        }
        path.lineTo(kWidth + 8, kHeight);
        path.close();
        const SkPoint down[] = {{0, y - height}, {0, kHeight}};
        const SkColor colorsOf[] = {top, bottom};
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setShader(SkGradientShader::MakeLinear(down, colorsOf, nullptr, 2, SkTileMode::kClamp));
        paint.setDither(true);
        canvas.drawPath(path, paint);
    };
    clouds(408, 22, 95, 5, 0x806D5BD0, 0x30332266);
    clouds(432, 18, 70, -8, 0x90364FB5, 0x50181C4A);
    clouds(458, 14, 55, 12, 0xF0161A44, 0xFF080A1C);
}

void draw(SkCanvas& canvas) {
    setup.frame = {};
    ui::View view{canvas, setup.frame, setup.model, setup.hovered, -1};
    canvas.clear(colors().background);
    ui::box(canvas, SkRect::MakeWH(kWidth, kHeight).makeInset(0.5f, 0.5f), 0, colors().background,
            colors().border);
    backdrop(canvas);
    if (setup.screen == Screen::Welcome) welcome(view);
    else if (setup.screen == Screen::Options) options(view);
    else if (setup.screen == Screen::Installing) installing(view);
    else done(view);
    ui::centered(canvas, "Preview \xC2\xB7 nothing is installed yet", kWidth / 2.0f, kHeight - 20,
                 ui::font(12), colors().muted);
    windowButton(view, kWidth - 82, ui::kStop, kMinimizeWindow);  // Drawn as a dash.
    windowButton(view, kWidth - 44, ui::kCross, kCloseWindow);
}

void render(HWND window, HDC screen) {
    RECT client{};
    GetClientRect(window, &client);
    const int width = client.right, height = client.bottom;

    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* pixels = nullptr;
    const HDC memory = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (bitmap) {
        const HGDIOBJ previous = SelectObject(memory, bitmap);
        if (auto surface = SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(width, height), pixels,
                                                  static_cast<size_t>(width) * 4)) {
            surface->getCanvas()->scale(setup.scale, setup.scale);
            draw(*surface->getCanvas());
        }
        if (setup.screen == Screen::Welcome) {  // The app's icon, above its name.
            const int size = static_cast<int>(96 * setup.scale);
            DrawIconEx(memory, (width - size) / 2, static_cast<int>(84 * setup.scale), setup.icon,
                       size, size, 0, nullptr, DI_NORMAL);
        }
        BitBlt(screen, 0, 0, width, height, memory, 0, 0, SRCCOPY);
        SelectObject(memory, previous);
        DeleteObject(bitmap);
    }
    DeleteDC(memory);
}

void paint(HWND window) {
    PAINTSTRUCT ps;
    render(window, BeginPaint(window, &ps));
    EndPaint(window, &ps);
}

// The button at a point in window pixels, or -1.
int hitAt(LPARAM position) {
    const float x = GET_X_LPARAM(position) / setup.scale, y = GET_Y_LPARAM(position) / setup.scale;
    for (int i = static_cast<int>(setup.frame.hits.size()) - 1; i >= 0; --i)
        if (setup.frame.hits[i].enabled && setup.frame.hits[i].bounds.contains(x, y)) return i;
    return -1;
}

void press(HWND window, int which) {
    if (which == kCloseWindow || which == kFinish) DestroyWindow(window);
    else if (which == kMinimizeWindow) ShowWindow(window, SW_MINIMIZE);
    else if (which == kCustomize) setup.screen = Screen::Options;
    else if (which == kBack) setup.screen = Screen::Welcome;
    else if (which == kInstall) {
        setup.screen = Screen::Installing;
        setup.started = GetTickCount64();
        SetTimer(window, kProgressTimer, 30, nullptr);
    } else if (which == kCancel) {
        setup.screen = Screen::Welcome;
        KillTimer(window, kProgressTimer);
    }
    else if (which == kLaunch) setup.launch ^= true;
    else if (which >= kDesktop && which <= kAtSignIn) setup.chosen[which - kDesktop] ^= true;
    setup.hovered = -1;
    InvalidateRect(window, nullptr, FALSE);
}

LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_PAINT:
            paint(window);
            return 0;
        case WM_PRINTCLIENT:  // Screenshots.
            render(window, reinterpret_cast<HDC>(wparam));
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_NCHITTEST: {  // Anywhere that isn't a button drags the window.
            POINT at{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            ScreenToClient(window, &at);
            return hitAt(MAKELPARAM(at.x, at.y)) >= 0 ? HTCLIENT : HTCAPTION;
        }
        case WM_MOUSEMOVE: {
            const int hovered = hitAt(lparam);
            if (hovered != setup.hovered) {
                setup.hovered = hovered;
                InvalidateRect(window, nullptr, FALSE);
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            setup.hovered = -1;
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lparam) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_LBUTTONUP: {
            const int index = hitAt(lparam);
            if (index >= 0) press(window, setup.frame.hits[index].arg);
            return 0;
        }
        case WM_KEYDOWN:
            if (wparam == VK_ESCAPE) DestroyWindow(window);
            return 0;
        case WM_TIMER:
            if (wparam == 2) {  // The backdrop drifts, unless nobody can see it.
                if (!IsIconic(window)) InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            if (progress() >= 1) {
                KillTimer(window, kProgressTimer);
                setup.screen = Screen::Done;
                setup.hovered = -1;
            }
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    setup.scale = GetDpiForSystem() / 96.0f;
    setup.model.motion.hover = 1;
    setup.icon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               static_cast<int>(96 * setup.scale),
                                               static_cast<int>(96 * setup.scale), 0));

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = procedure;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"T3Setup";
    RegisterClassExW(&wc);

    const int width = static_cast<int>(kWidth * setup.scale);
    const int height = static_cast<int>(kHeight * setup.scale);
    RECT desktop{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &desktop, 0);
    const bool offScreen = GetEnvironmentVariableW(L"T3N_OFFSCREEN", nullptr, 0) != 0;  // Tests.
    const HWND window = CreateWindowExW(
        offScreen ? WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE : 0, wc.lpszClassName,
        L"T3 Code Native Setup", WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
        offScreen ? -20000 : (desktop.left + desktop.right - width) / 2,
        offScreen ? 0 : (desktop.top + desktop.bottom - height) / 2, width, height, nullptr, nullptr,
        instance, nullptr);
    if (!window) return 1;
    const DWM_WINDOW_CORNER_PREFERENCE round = DWMWCP_ROUND;  // Windows 11; 10 ignores it.
    DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof(round));
    ShowWindow(window, offScreen ? SW_SHOWNOACTIVATE : show);
    SetTimer(window, 2, 40, nullptr);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
