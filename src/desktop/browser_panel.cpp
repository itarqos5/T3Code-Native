// The browser's place in the app: opening it, its buttons and address bar, and laying its page
// over the pane.

#include <objbase.h>

#include "app.h"
#include "web.h"

namespace app {
namespace {

std::wstring profile() {
    wchar_t folder[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"T3N_DATA_DIR", folder, MAX_PATH)) return std::wstring(folder) + L"\\browser";
    GetEnvironmentVariableW(L"APPDATA", folder, MAX_PATH);
    return std::wstring(folder) + L"\\T3Native\\browser";
}

std::string last;  // The page to come back to after the pane was closed.

void ensure(HWND window) {
    if (web::isOpen()) return;
    web::open(
        window, profile(),
        [window] {
            const web::Page& page = web::page();
            state.model.browser = {page.address, page.title, page.error, page.back, page.forward, page.loading};
            if (!page.address.empty()) last = page.address;
            redraw(window);
        },
        [window] {  // The page took the keyboard, so no text box of ours has it.
            if (state.model.field == ui::Field::None) return;
            state.model.field = ui::Field::None;
            redraw(window);
        });
    if (!last.empty()) web::go(last);
}

}  // namespace

void openInBrowser(HWND window, const std::string& address) {
    ui::Model& model = state.model;
    model.connect = false;
    model.hub = ui::Hub::None;
    model.pane = ui::Pane::Browser;
    ensure(window);
    web::go(address);
}

std::string agentShowsBrowser(HWND window) {
    ui::Model& model = state.model;
    if (!model.agentBrowser) return "The user has turned agent browser access off in Settings.";
    if (!web::page().error.empty()) return web::page().error;
    state.agentBrowsing = true;
    if (model.pane != ui::Pane::Browser || model.connect || model.hub != ui::Hub::None) {
        model.connect = false;
        model.hub = ui::Hub::None;
        model.pane = ui::Pane::Browser;
        redraw(window);
    }
    ensure(window);
    return {};
}

void focusAddress() {
    ui::TextBox& box = state.model.boxes[static_cast<int>(ui::Field::Address)];
    box.text = state.model.browser.address;
    box.all = !box.text.empty();  // Typing replaces it.
}

void submitAddress(HWND window) {
    const std::string address = web::addressFor(state.model.boxes[static_cast<int>(ui::Field::Address)].text);
    state.model.field = ui::Field::None;
    if (address.empty()) return;
    ensure(window);
    web::go(address);
}

void browserAction(HWND window, ui::Action action) {
    ui::Model& model = state.model;
    switch (action) {
        case ui::Action::ToggleBrowser:
            model.pane = model.pane == ui::Pane::Browser ? ui::Pane::None : ui::Pane::Browser;
            if (model.pane == ui::Pane::Browser) {
                model.connect = false;
                model.hub = ui::Hub::None;
                ensure(window);
                if (model.browser.address.empty() && last.empty()) {
                    model.field = ui::Field::Address;
                    focusAddress();
                    SetFocus(window);
                }
            }
            break;
        case ui::Action::WebBack: web::back(); break;
        case ui::Action::WebForward: web::forward(); break;
        case ui::Action::WebReload: web::reload(); break;
        case ui::Action::WebExternal: openLink(window, model.browser.address); break;
        default: break;
    }
}

void showBrowser(HWND, float scale, bool still) {
    const ui::Model& model = state.model;
    // Closing the pane ends the browser, and its memory with it.
    // An agent still working in it keeps it, out of sight.
    const bool wanted = state.agentBrowsing && !state.runs.empty();
    if (model.pane != ui::Pane::Browser && model.pane != ui::Pane::Diff && !wanted) {
        if (web::isOpen()) {
            web::close();
            state.model.browser = {};
            state.agentBrowsing = false;
        }
        return;
    }
    const SkRect& r = state.frame.web;
    // A menu, the search or a sliding screen would be covered by it, so it steps aside.
    const bool visible = still && !r.isEmpty() && model.pane == ui::Pane::Browser && !model.searching &&
                         model.menu == ui::Menu::None && model.link.requests.empty();
    RECT pixels{};
    if (visible)
        pixels = {static_cast<LONG>(r.left() * scale), static_cast<LONG>(r.top() * scale),
                  static_cast<LONG>(r.right() * scale), static_cast<LONG>(r.bottom() * scale)};
    web::place(pixels);
}

void browserMoved() { web::moved(); }

}  // namespace app
