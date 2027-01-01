// Setup's window: installs, updates and removes T3 Code Native (install.cpp does the work).
//   T3Setup-<version>.exe                the screens
//   T3Setup-<version>.exe --silent        install or update with the choices made last time
//   ... --silent --relaunch               and open the app afterwards, as its own updater asks
//   Uninstall.exe --uninstall [--silent]

#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <thread>

#include "draw.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradientShader.h"
#include "install.h"

namespace {

using ui::colors;

constexpr int kWidth = 720, kHeight = 480;  // Before display scaling.

enum class Screen { Welcome, Options, Working, Done, Failed, Remove };
enum Press {
    kCloseWindow, kMinimizeWindow, kInstall, kCustomize, kBack, kBrowse, kFinish, kRemove, kLaunch,
    kDesktop, kStartMenu, kAtSignIn,
};
constexpr UINT kProgressMessage = WM_APP + 1;  // wParam: thousandths; lParam: what is happening.
constexpr UINT kDoneMessage = WM_APP + 2;      // lParam: why it failed, owned by the receiver.
constexpr UINT_PTR kFrameTimer = 1;

struct Setup {
    Screen screen = Screen::Welcome;
    ui::Model model;  // Only its hover fade is used.
    ui::Frame frame;
    int hovered = -1;
    float scale = 1;
    HICON icon = nullptr;
    install::Existing installed;  // What was there when setup opened.
    install::Choices choices;
    bool running = false;  // The installed app is open.
    bool removing = false;
    bool launch = true;
    float target = 0, shown = 0;  // The progress bar.
    const wchar_t* step = L"";
    bool finished = false;  // The work is over; the bar is catching up.
    std::wstring error;
} setup;

std::string narrow(const std::wstring& s) {
    std::string out(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0,
                                        nullptr, nullptr),
                    '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(),
                        static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}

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
    const std::string mine = narrow(install::version()), theirs = narrow(setup.installed.version);
    const int order = setup.installed.found ? install::compare(setup.installed.version, install::version()) : 0;
    // Setup never goes backwards: with this version or a newer one installed, there is nothing to do.
    const bool latest = setup.installed.found && order >= 0;
    const std::string note = !setup.installed.found ? "A small, fast home for Claude Code and Codex."
                             : latest ? "Version " + theirs + " is installed."
                                      : "Version " + theirs + " is installed. Your settings and chats stay.";
    ui::centered(canvas, latest ? "You have the latest version" : "T3 Code Native", middle, 232,
                 ui::font(latest ? 26.0f : 30.0f, true), colors().text);
    ui::centered(canvas, note, middle, 262, ui::font(14.5f), colors().muted);
    if (latest) {
        button(view, SkRect::MakeXYWH(middle - 120, 302, 240, 42), "Close", kCloseWindow, true);
        if (order == 0)  // The same version can be put back, should a file have gone missing.
            button(view, SkRect::MakeXYWH(middle - 120, 354, 240, 36), "Reinstall", kInstall);
    } else {
        button(view, SkRect::MakeXYWH(middle - 120, 302, 240, 42),
               setup.installed.found ? "Update to " + mine : "Install", kInstall, true);
        button(view, SkRect::MakeXYWH(middle - 120, 354, 240, 36), "Customize", kCustomize);
    }
    if (setup.running && (!latest || order == 0))
        ui::centered(canvas, "T3 Code Native is open. It will close while this runs.", middle, 418,
                     ui::font(12.5f), colors().warning);
}

void checkbox(ui::View& view, float x, float y, const std::string& label, Press press) {
    const bool on = press == kLaunch      ? setup.launch
                    : press == kDesktop   ? setup.choices.desktop
                    : press == kStartMenu ? setup.choices.startMenu
                                          : setup.choices.signIn;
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
    ui::text(canvas, ui::fit(narrow(setup.choices.folder), ui::font(13.5f), 460), 86, 186,
             ui::font(13.5f), colors().text);
    button(view, SkRect::MakeXYWH(570, 162, 102, 38), "Browse", kBrowse);

    checkbox(view, 48, 232, "Desktop shortcut", kDesktop);
    checkbox(view, 48, 270, "Start menu shortcut", kStartMenu);
    checkbox(view, 48, 308, "Open when I sign in", kAtSignIn);

    button(view, SkRect::MakeXYWH(48, 390, 100, 38), "Back", kBack);
    button(view, SkRect::MakeXYWH(532, 390, 140, 38), setup.installed.found ? "Update" : "Install",
           kInstall, true);
}

void working(ui::View& view) {
    SkCanvas& canvas = view.canvas;
    const float middle = kWidth / 2.0f;
    const char* title = setup.removing          ? "Removing T3 Code Native"
                        : setup.installed.found ? "Updating T3 Code Native"
                                                : "Installing T3 Code Native";
    ui::centered(canvas, title, middle, 200, ui::font(22, true), colors().text);
    ui::centered(canvas, narrow(setup.step) + "\xE2\x80\xA6", middle, 230, ui::font(14), colors().muted);

    const SkRect track = SkRect::MakeXYWH(middle - 200, 260, 400, 8);
    ui::round(canvas, track, 4, colors().raised);
    ui::round(canvas, SkRect::MakeXYWH(track.left(), track.top(), std::max(8.0f, 400 * setup.shown), 8),
              4, colors().accent);
    ui::centered(canvas, std::to_string(static_cast<int>(setup.shown * 100 + 0.5f)) + "%", middle, 296,
                 ui::font(13), colors().muted);
}

void failed(ui::View& view) {
    SkCanvas& canvas = view.canvas;
    const float middle = kWidth / 2.0f;
    canvas.drawCircle(middle, 140, 38, ui::fill(ui::faded(colors().error, 0.18f)));
    ui::icon(canvas, ui::kCross, middle - 18, 122, 36, colors().error);
    ui::centered(canvas, setup.removing ? "Couldn't remove it" : "Couldn't install", middle, 224,
                 ui::font(24, true), colors().text);
    ui::centered(canvas, narrow(setup.error), middle, 254, ui::font(14), colors().muted);
    button(view, SkRect::MakeXYWH(middle - 120, 316, 240, 42), "Try again",
           setup.removing ? kRemove : kInstall, true);
    button(view, SkRect::MakeXYWH(middle - 120, 368, 240, 36), "Close", kCloseWindow);
}

void confirmRemove(ui::View& view) {
    SkCanvas& canvas = view.canvas;
    const float middle = kWidth / 2.0f;
    ui::centered(canvas, "Uninstall T3 Code Native?", middle, 232, ui::font(26, true), colors().text);
    ui::centered(canvas, "Your settings and chats are kept.", middle, 262, ui::font(14.5f),
                 colors().muted);
    button(view, SkRect::MakeXYWH(middle - 120, 306, 240, 42), "Uninstall", kRemove, true);
    button(view, SkRect::MakeXYWH(middle - 120, 358, 240, 36), "Cancel", kCloseWindow);
}

void done(ui::View& view) {
    SkCanvas& canvas = view.canvas;
    const float middle = kWidth / 2.0f;
    canvas.drawCircle(middle, 140, 38, ui::fill(ui::faded(colors().success, 0.16f)));
    ui::icon(canvas, ui::kCheck, middle - 22, 118, 44, colors().success);
    ui::centered(canvas, setup.removing ? "Uninstalled" : "You're all set", middle, 224,
                 ui::font(26, true), colors().text);
    ui::centered(canvas,
                 setup.removing ? "T3 Code Native has been removed."
                                : "T3 Code Native " + narrow(install::version()) + " is ready to use.",
                 middle, 252, ui::font(14.5f), colors().muted);
    if (!setup.removing) checkbox(view, middle - 82, 290, "Open it when I finish", kLaunch);
    button(view, SkRect::MakeXYWH(middle - 120, 346, 240, 42), setup.removing ? "Close" : "Finish",
           kFinish, true);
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
    else if (setup.screen == Screen::Working) working(view);
    else if (setup.screen == Screen::Failed) failed(view);
    else if (setup.screen == Screen::Remove) confirmRemove(view);
    else done(view);
    ui::centered(canvas, "Version " + narrow(install::version()), kWidth / 2.0f, kHeight - 20,
                 ui::font(12), colors().muted);
    windowButton(view, kWidth - 82, ui::kStop, kMinimizeWindow);  // Drawn as a dash.
    if (setup.screen != Screen::Working)  // Stopping halfway would help nobody.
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
        if (setup.screen == Screen::Welcome || setup.screen == Screen::Remove) {  // The app's icon, above its name.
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

// Installs or removes on a worker thread, reporting to the window.
void start(HWND window) {
    setup.screen = Screen::Working;
    setup.target = setup.shown = 0;
    setup.finished = false;
    setup.step = L"Starting";
    std::thread([window, choices = setup.choices, removing = setup.removing] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // For shortcuts.
        const install::Progress progress = [window](float done, const wchar_t* step) {
            PostMessageW(window, kProgressMessage, static_cast<WPARAM>(done * 1000),
                         reinterpret_cast<LPARAM>(step));
        };
        auto* error = new std::wstring(removing ? install::remove(progress)
                                                : install::run(choices, progress));
        CoUninitialize();
        if (!PostMessageW(window, kDoneMessage, 0, reinterpret_cast<LPARAM>(error))) delete error;
    }).detach();
}

// Picks where to install; its own folder is added unless that is what was picked.
void browse(HWND window) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
        return;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    IShellItem* item = nullptr;
    PWSTR path = nullptr;
    if (SUCCEEDED(dialog->Show(window)) && SUCCEEDED(dialog->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        std::wstring folder = path;
        while (!folder.empty() && folder.back() == L'\\') folder.pop_back();
        const std::wstring leaf = folder.substr(folder.find_last_of(L'\\') + 1);
        if (_wcsicmp(leaf.c_str(), L"T3 Code Native") != 0) folder += L"\\T3 Code Native";
        setup.choices.folder = folder;
    }
    CoTaskMemFree(path);
    if (item) item->Release();
    dialog->Release();
}

void press(HWND window, int which) {
    if (which == kCloseWindow) DestroyWindow(window);
    else if (which == kMinimizeWindow) ShowWindow(window, SW_MINIMIZE);
    else if (which == kFinish) {
        if (!setup.removing && setup.launch)
            ShellExecuteW(nullptr, L"open", install::launchPath(setup.choices.folder).c_str(), nullptr,
                          setup.choices.folder.c_str(), SW_SHOWNORMAL);
        DestroyWindow(window);
    } else if (which == kCustomize) setup.screen = Screen::Options;
    else if (which == kBack) setup.screen = Screen::Welcome;
    else if (which == kBrowse) browse(window);
    else if (which == kInstall || which == kRemove) start(window);
    else if (which == kLaunch) setup.launch ^= true;
    else if (which == kDesktop) setup.choices.desktop ^= true;
    else if (which == kStartMenu) setup.choices.startMenu ^= true;
    else if (which == kAtSignIn) setup.choices.signIn ^= true;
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
            if (wparam == VK_ESCAPE && setup.screen != Screen::Working) DestroyWindow(window);
            return 0;
        case WM_TIMER:
            if (setup.screen == Screen::Working) {
                setup.shown += (setup.target - setup.shown) * 0.2f;
                if (setup.finished && setup.shown > 0.995f) {
                    setup.screen = setup.error.empty() ? Screen::Done : Screen::Failed;
                    setup.hovered = -1;
                }
            }
            // The backdrop drifts, unless nobody can see it.
            if (!IsIconic(window)) InvalidateRect(window, nullptr, FALSE);
            return 0;
        case kProgressMessage:
            setup.target = wparam / 1000.0f;
            setup.step = reinterpret_cast<const wchar_t*>(lparam);
            return 0;
        case kDoneMessage: {
            std::unique_ptr<std::wstring> error(reinterpret_cast<std::wstring*>(lparam));
            setup.error = *error;
            setup.finished = true;
            if (!setup.error.empty()) setup.shown = setup.target = 1;
            return 0;
        }
        case WM_CLOSE:
            if (setup.screen != Screen::Working) DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

}  // namespace

namespace {

// Uninstall.exe cannot delete itself, so it carries on from a copy in the temp folder.
bool moveToTemp(bool silent) {
    wchar_t self[MAX_PATH], temp[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, self, MAX_PATH) || !GetTempPathW(MAX_PATH, temp)) return false;
    const std::wstring copy = std::wstring(temp) + L"T3Uninstall-" + std::to_wstring(GetCurrentProcessId()) + L".exe";
    if (!CopyFileW(self, copy.c_str(), FALSE)) return false;
    std::wstring command = L"\"" + copy + L"\" --uninstall --after " + std::to_wstring(GetCurrentProcessId()) +
                           (silent ? L" --silent" : L"");
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(copy.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, temp,
                        &startup, &info))
        return false;
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return true;
}

void waitFor(DWORD process) {
    if (const HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, process)) {
        WaitForSingleObject(handle, 10000);
        CloseHandle(handle);
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    bool silent = false, uninstall = false, relaunch = false;
    DWORD after = 0;
    int count = 0;
    if (wchar_t** words = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; ++i) {
            const std::wstring word = words[i];
            silent |= word == L"--silent";
            uninstall |= word == L"--uninstall";
            relaunch |= word == L"--relaunch";
            if (word == L"--after" && i + 1 < count) after = std::wcstoul(words[++i], nullptr, 10);
        }
        LocalFree(words);
    }
    if (uninstall && !after) return moveToTemp(silent) ? 0 : 1;
    if (after) waitFor(after);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    setup.installed = install::existing();
    setup.choices = setup.installed.choices;
    setup.removing = uninstall;
    if (silent) {
        const install::Progress quiet = [](float, const wchar_t*) {};
        const bool newer = setup.installed.found &&
                           install::compare(setup.installed.version, install::version()) > 0;
        std::wstring failed;  // A newer version is kept as it is.
        if (uninstall || !newer)
            failed = uninstall ? install::remove(quiet) : install::run(setup.choices, quiet);
        // After a failure the old version is still there, and was closed for this.
        if (relaunch && !uninstall)
            ShellExecuteW(nullptr, L"open", install::launchPath(setup.choices.folder).c_str(), nullptr,
                          setup.choices.folder.c_str(), SW_SHOWNORMAL);
        return failed.empty() ? 0 : 1;
    }
    setup.running = setup.installed.found && install::appRunning(setup.choices.folder);
    if (uninstall) setup.screen = Screen::Remove;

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
    SetTimer(window, kFrameTimer, 30, nullptr);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
