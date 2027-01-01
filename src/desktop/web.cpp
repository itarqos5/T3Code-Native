#include "web.h"

#include <objbase.h>
#include <shlwapi.h>
#include <wrl.h>

#include <algorithm>

#include "WebView2.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace web {
namespace {

ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> view;
Page shown;
std::function<void()> onChange, onFocus;
std::string waiting;  // Asked for before the browser was ready.
RECT area{};
bool starting = false;
int generation = 0;  // Bumped on close, so late answers are dropped.

std::wstring widened(const std::string& s) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(length, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), length);
    return out;
}

// Takes a string the browser allocated.
std::string taken(LPWSTR text) {
    if (!text) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string out(length > 0 ? length - 1 : 0, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), length, nullptr, nullptr);
    CoTaskMemFree(text);
    return out;
}

void changed() {
    if (view) {
        LPWSTR text = nullptr;
        if (SUCCEEDED(view->get_Source(&text))) shown.address = taken(text);
        if (shown.address == "about:blank") shown.address.clear();
        text = nullptr;
        if (SUCCEEDED(view->get_DocumentTitle(&text))) shown.title = taken(text);
        BOOL can = FALSE;
        view->get_CanGoBack(&can);
        shown.back = can;
        view->get_CanGoForward(&can);
        shown.forward = can;
    }
    if (onChange) onChange();
}

void fit() {
    if (!controller) return;
    const bool visible = area.right > area.left && area.bottom > area.top;
    if (visible) controller->put_Bounds(area);
    controller->put_IsVisible(visible);
}

void failed(const char* why) {
    shown.error = why;
    starting = false;
    if (onChange) onChange();
}

void ready(ICoreWebView2Controller* made) {
    controller = made;
    controller->get_CoreWebView2(&view);
    if (!view) return failed("The browser could not be started.");
    EventRegistrationToken token;
    view->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2SourceChangedEventArgs*) {
                                    changed();
                                    return S_OK;
                                }).Get(), &token);
    view->add_HistoryChanged(Callback<ICoreWebView2HistoryChangedEventHandler>([](ICoreWebView2*, IUnknown*) {
                                 changed();
                                 return S_OK;
                             }).Get(), &token);
    view->add_DocumentTitleChanged(
        Callback<ICoreWebView2DocumentTitleChangedEventHandler>([](ICoreWebView2*, IUnknown*) {
            changed();
            return S_OK;
        }).Get(), &token);
    view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                                     [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*) {
                                         shown.loading = true;
                                         changed();
                                         return S_OK;
                                     }).Get(), &token);
    view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                      [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) {
                                          shown.loading = false;
                                          changed();
                                          return S_OK;
                                      }).Get(), &token);
    // Links that want a new window open here instead.
    view->add_NewWindowRequested(
        Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [](ICoreWebView2* from, ICoreWebView2NewWindowRequestedEventArgs* args) {
                args->put_Handled(TRUE);
                LPWSTR uri = nullptr;
                if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
                    from->Navigate(uri);
                    CoTaskMemFree(uri);
                }
                return S_OK;
            }).Get(), &token);
    controller->add_GotFocus(Callback<ICoreWebView2FocusChangedEventHandler>(
                                 [](ICoreWebView2Controller*, IUnknown*) {
                                     if (onFocus) onFocus();
                                     return S_OK;
                                 }).Get(), &token);
    // Console errors are kept for an agent that reads the page.
    view->AddScriptToExecuteOnDocumentCreated(
        L"(() => { const kept = window.__t3errors = []; const keep = t => kept.length < 30 && "
        L"kept.push(String(t).slice(0, 300)); addEventListener('error', e => keep(e.message)); "
        L"addEventListener('unhandledrejection', e => keep(e.reason)); const old = console.error; "
        L"console.error = (...a) => { keep(a.join(' ')); old.apply(console, a); }; })()",
        nullptr);
    starting = false;
    // A size to lay pages out in, until the pane gives it one.
    if (area.right <= area.left) controller->put_Bounds({0, 0, 1280, 800});
    fit();
    if (!waiting.empty()) go(waiting);
    waiting.clear();
    changed();
}

}  // namespace

void open(HWND parent, const std::wstring& profile, std::function<void()> whenChanged,
          std::function<void()> whenFocused) {
    onChange = std::move(whenChanged);
    onFocus = std::move(whenFocused);
    if (controller || starting) return;
    starting = true;
    shown = {};
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    (void)com;
    const int mine = ++generation;
    const HRESULT asked = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, profile.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [parent, mine](HRESULT result, ICoreWebView2Environment* environment) {
                if (mine != generation) return S_OK;
                if (FAILED(result) || !environment) {
                    failed("The browser could not be started.");
                    return S_OK;
                }
                environment->CreateCoreWebView2Controller(
                    parent, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                                [mine](HRESULT made, ICoreWebView2Controller* result_) {
                                    if (mine != generation) {
                                        if (result_) result_->Close();
                                    } else if (FAILED(made) || !result_) {
                                        failed("The browser could not be started.");
                                    } else {
                                        ready(result_);
                                    }
                                    return S_OK;
                                }).Get());
                return S_OK;
            }).Get());
    if (FAILED(asked)) failed("This needs the Microsoft Edge WebView2 Runtime.");
}

void close() {
    ++generation;
    starting = false;
    if (controller) controller->Close();
    view.Reset();
    controller.Reset();
    area = {};
}

bool isOpen() { return controller || starting; }

const Page& page() { return shown; }

void go(const std::string& address) {
    if (!view) {
        waiting = address;
        return;
    }
    // Only web pages: nothing typed or clicked here opens files or runs programs.
    if (address.starts_with("http://") || address.starts_with("https://") || address == "about:blank")
        view->Navigate(widened(address).c_str());
}

void back() {
    if (view) view->GoBack();
}

void forward() {
    if (view) view->GoForward();
}

void reload() {
    if (view) view->Reload();
}

bool ready() { return view && !starting; }

void devtools(const std::string& method, const std::string& params,
              std::function<void(bool, std::string)> done) {
    if (!view) return done(false, "The browser is not open.");
    const HRESULT asked = view->CallDevToolsProtocolMethod(
        widened(method).c_str(), widened(params).c_str(),
        Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
            [done](HRESULT result, LPCWSTR answer) {
                std::string text;
                if (answer) {
                    const int length = WideCharToMultiByte(CP_UTF8, 0, answer, -1, nullptr, 0, nullptr, nullptr);
                    text.assign(length > 0 ? length - 1 : 0, '\0');
                    WideCharToMultiByte(CP_UTF8, 0, answer, -1, text.data(), length, nullptr, nullptr);
                }
                done(SUCCEEDED(result), std::move(text));
                return S_OK;
            }).Get());
    if (FAILED(asked)) done(false, "The browser refused that.");
}

void place(const RECT& where) {
    if (EqualRect(&where, &area)) return;
    area = where;
    fit();
}

void moved() {
    if (controller) controller->NotifyParentWindowPositionChanged();
}

std::string addressFor(const std::string& typed) {
    std::string s = typed;
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.empty() || s.starts_with("http://") || s.starts_with("https://")) return s;
    const std::string host = s.substr(0, s.find_first_of("/?#"));
    const bool spaced = s.find(' ') != std::string::npos;
    // A dev server on this machine speaks plain http.
    if (!spaced && (host.starts_with("localhost") || host.starts_with("127.") || host.starts_with("[::1]")))
        return "http://" + s;
    if (!spaced && host.find('.') != std::string::npos) return "https://" + s;
    std::string query;
    for (const unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.') query += static_cast<char>(c);
        else if (c == ' ') query += '+';
        else {
            char hex[4];
            snprintf(hex, sizeof(hex), "%%%02X", c);
            query += hex;
        }
    }
    return "https://duckduckgo.com/?q=" + query;
}

}  // namespace web
