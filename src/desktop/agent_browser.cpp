// The app's side of the agents' browser tools. Each call is worked through on the pipe's thread,
// and steps onto the window's thread for the moments that touch the browser.

#include "agent_browser.h"

#include <objbase.h>

#include <functional>
#include <future>
#include <thread>

#include "app.h"
#include "web.h"

namespace agent_browser {
namespace {

using json::Value;
using Done = std::function<void(bool, std::string)>;
using Job = std::function<void(HWND, Done)>;
struct Outcome {
    bool ok = false;
    std::string text;
};

HWND owner = nullptr;
std::string name;

// Runs job on the window's thread and waits for it to call done.
Outcome onWindow(Job job, DWORD waitMs = 20000) {
    auto promise = std::make_shared<std::promise<Outcome>>();
    auto answer = promise->get_future();
    auto* posted = new std::function<void()>([job = std::move(job), promise] {
        job(owner, [promise, once = std::make_shared<bool>(false)](bool ok, std::string text) {
            if (*once) return;
            *once = true;
            promise->set_value({ok, std::move(text)});
        });
    });
    if (!PostMessageW(owner, kMessage, 0, reinterpret_cast<LPARAM>(posted))) {
        delete posted;
        return {false, "The app is closing."};
    }
    if (answer.wait_for(std::chrono::milliseconds(waitMs)) != std::future_status::ready)
        return {false, "The browser did not answer in time. It may be covered: the app has to show it."};
    return answer.get();
}

Outcome devtools(const char* method, const Value& params, DWORD waitMs = 20000) {
    return onWindow(
        [method = std::string(method), body = json::dump(params)](HWND, Done done) {
            web::devtools(method, body, std::move(done));
        },
        waitMs);
}

// The value a piece of JavaScript comes to.
Outcome evaluate(const std::string& script) {
    Value params = Value::object();
    params.set("expression", script).set("returnByValue", true).set("awaitPromise", true);
    params.set("userGesture", true);
    Outcome out = devtools("Runtime.evaluate", params);
    if (!out.ok) return out;
    const Value answer = json::parse(out.text);
    const Value& failed = answer["exceptionDetails"];
    if (failed.type == Value::Type::Object) {
        const std::string& why = failed["exception"]["description"].str();
        return {false, why.empty() ? failed["text"].str() : why};
    }
    const Value& value = answer["result"]["value"];
    if (value.type == Value::Type::String) return {true, value.str()};
    return {true, value.type == Value::Type::Null ? answer["result"]["type"].str() : json::dump(value)};
}

// Opens the pane, so the user sees what is happening, and waits for the browser to be there.
Outcome show() {
    for (int tries = 0; tries < 100; ++tries) {
        const Outcome out = onWindow([](HWND window, Done done) {
            const std::string why = app::agentShowsBrowser(window);
            if (!why.empty()) done(false, why);
            else done(true, web::ready() ? "ready" : "");
        });
        if (!out.ok || out.text == "ready") return out;
        Sleep(100);
    }
    return {false, "The browser could not be started."};
}

// Gives a page that started loading the chance to finish.
void settle() {
    Sleep(300);
    for (int tries = 0; tries < 75; ++tries) {
        const Outcome loading = onWindow([](HWND, Done done) { done(true, web::page().loading ? "1" : ""); });
        if (!loading.ok || loading.text.empty()) return;
        Sleep(200);
    }
}

// Numbers what can be clicked or typed in, and keeps them in the page for the next call.
constexpr const char* kRead = R"JS((() => {
  const shown = e => { const r = e.getBoundingClientRect(), s = getComputedStyle(e);
    return r.width > 0 && r.height > 0 && s.visibility !== 'hidden' && s.display !== 'none'; };
  const found = [...document.querySelectorAll('a[href],button,input:not([type=hidden]),textarea,select,summary,' +
    '[role=button],[role=link],[role=tab],[role=checkbox],[role=menuitem],[contenteditable=true],[onclick]')]
    .filter(shown).slice(0, 200);
  window.__t3refs = found;
  const clip = s => (s || '').replace(/\s+/g, ' ').trim().slice(0, 80);
  const lines = found.map((e, i) => {
    const kind = e.tagName.toLowerCase() + (e.type && e.tagName === 'INPUT' ? ':' + e.type : '');
    const label = clip(e.getAttribute('aria-label') || e.innerText || e.placeholder || e.name || e.title || e.alt);
    const value = e.type !== 'password' && typeof e.value === 'string' && e.tagName !== 'BUTTON' && e.value
      ? ' value="' + clip(e.value) + '"' : '';
    return '[' + i + '] ' + kind + ' "' + label + '"' + value;
  });
  const text = (document.body ? document.body.innerText : '').replace(/\n{3,}/g, '\n\n');
  const errors = window.__t3errors || [];
  return 'Title: ' + document.title + '\nAddress: ' + location.href +
    (errors.length ? '\n\nConsole errors:\n' + errors.join('\n') : '') +
    '\n\nElements:\n' + lines.join('\n') +
    '\n\nText:\n' + text.slice(0, 15000) + (text.length > 15000 ? '\n(cut)' : '');
})())JS";

// The element with this number, scrolled into view and then used.
std::string onElement(long long ref, const char* then) {
    return "(() => { const e = (window.__t3refs || [])[" + std::to_string(ref) +
           "]; if (!e || !e.isConnected) throw new Error('No element has that number now. Read the page again.');"
           " e.scrollIntoView({block: 'center'}); " + then + " return 'ok'; })()";
}

Outcome pressEnter() {
    Value key = Value::object();
    key.set("type", "keyDown").set("key", "Enter").set("code", "Enter").set("text", "\r");
    key.set("windowsVirtualKeyCode", 13);
    const Outcome down = devtools("Input.dispatchKeyEvent", key);
    key.set("type", "keyUp").set("text", "");
    devtools("Input.dispatchKeyEvent", key);
    return down;
}

// Does one tool call. A picture goes in image, as base64.
Outcome run(const std::string& tool, const Value& args, std::string& image) {
    Outcome out = show();
    if (!out.ok) return out;

    if (tool == "open") {
        const std::string& asked = args["url"].str();
        const std::string url = web::addressFor(asked);
        const bool other = asked.find("://") != std::string::npos && !asked.starts_with("http");
        if (other || (!url.starts_with("http://") && !url.starts_with("https://")))
            return {false, "Only http and https addresses can be opened."};
        out = devtools("Page.navigate", Value::object().set("url", url), 45000);
        if (!out.ok) return out;
        const std::string why = json::parse(out.text)["errorText"].str();
        if (!why.empty()) return {false, "Could not open " + url + ": " + why};
        settle();
    } else if ((tool == "click" || tool == "type") && args["ref"].type != Value::Type::Number) {
        return {false, "Give ref, the element's number from the last read."};
    } else if (tool == "type" && args["text"].type != Value::Type::String) {
        return {false, "Give text, what to put in the field."};
    } else if (tool == "click") {
        out = evaluate(onElement(args["ref"].integer(), "e.click();"));
        if (!out.ok) return out;
        settle();
    } else if (tool == "type") {
        out = evaluate(onElement(args["ref"].integer(),
                                 "e.focus(); if (e.select) e.select(); else getSelection().selectAllChildren(e);"));
        if (!out.ok) return out;
        const std::string& text = args["text"].str();
        if (text.empty()) {
            out = evaluate("(document.execCommand('delete'), 'ok')");
        } else {
            out = devtools("Input.insertText", Value::object().set("text", text));
        }
        if (!out.ok) return out;
        if (args["submit"].truth()) pressEnter();
        settle();
    } else if (tool == "back") {
        onWindow([](HWND, Done done) { web::back(), done(true, {}); });
        settle();
    } else if (tool == "screenshot") {
        out = devtools("Page.captureScreenshot", Value::object().set("format", "png"));
        if (!out.ok) return out;
        image = json::parse(out.text)["data"].str();
        return {!image.empty(), "No picture was taken."};
    } else if (tool == "run_script") {
        out = evaluate(args["script"].str());
        if (out.text.size() > 20000) out.text.resize(20000);
        return out;
    } else if (tool != "read") {
        return {false, "There is no such tool."};
    }
    return evaluate(kRead);
}

void answer(HANDLE handle) {
    std::string line;
    char buffer[4096];
    DWORD moved = 0;
    while (line.find('\n') == std::string::npos && line.size() < (1 << 20) &&
           ReadFile(handle, buffer, sizeof(buffer), &moved, nullptr) && moved)
        line.append(buffer, moved);
    const Value request = json::parse(std::string_view(line).substr(0, line.find('\n')));
    std::string image;
    const Outcome out = run(request["tool"].str(), request["args"], image);
    Value reply = Value::object();
    reply.set("ok", out.ok).set("text", out.text);
    if (!image.empty()) reply.set("image", image);
    const std::string data = json::dump(reply);
    WriteFile(handle, data.data(), static_cast<DWORD>(data.size()), &moved, nullptr);
    FlushFileBuffers(handle);
}

}  // namespace

void serve(HWND window) {
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) return;
    char text[64];
    snprintf(text, sizeof(text), "\\\\.\\pipe\\T3Native-browser-%08lx%04x%04x%02x%02x%02x%02x", id.Data1,
             id.Data2, id.Data3, id.Data4[0], id.Data4[1], id.Data4[2], id.Data4[3]);
    const std::wstring wide(text, text + strlen(text));
    // The default security lets only this user (and administrators) write to it.
    const HANDLE handle = CreateNamedPipeW(
        wide.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 1 << 16, 1 << 16, 0,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) return;
    owner = window;
    name = text;
    std::thread([handle] {
        for (;;) {  // Blocks until asked, so it costs nothing while idle.
            if (ConnectNamedPipe(handle, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) answer(handle);
            DisconnectNamedPipe(handle);
        }
    }).detach();
}

const std::string& pipe() { return name; }

void onMessage(LPARAM lparam) {
    const std::unique_ptr<std::function<void()>> job(reinterpret_cast<std::function<void()>*>(lparam));
    (*job)();
}

}  // namespace agent_browser
