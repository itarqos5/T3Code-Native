#include "voice.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "process.h"
#include "terminal.h"

namespace voice {
namespace {

using json::Value;
namespace fs = std::filesystem;

constexpr ULONGLONG kStartLimitMs = 30000;
constexpr ULONGLONG kRecordLimitMs = 120000;
constexpr ULONGLONG kSettledMs = 500;   // This long without changes: the transcript is final.
constexpr ULONGLONG kReadyMs = 150;     // The prompt box has stayed up this long.
constexpr ULONGLONG kKeptMs = 5 * 60 * 1000;  // How long an unused session stays for the next click.
constexpr ULONGLONG kFinishLimitMs = 12000;

std::mutex lock;
std::set<std::string> released;
std::mutex busy;  // One microphone.

// The hidden session, kept between dictations: starting Claude Code takes seconds.
std::mutex session;
std::unique_ptr<terminal::Terminal> kept;
ULONGLONG usedAt = 0;

bool wasReleased(const std::string& run) {
    const std::lock_guard guard(lock);
    return released.erase(run) > 0;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool shows(const std::vector<std::string>& lines, const char* words) {
    for (const std::string& line : lines)
        if (lower(line).find(words) != std::string::npos) return true;
    return false;
}

// What is in Claude Code's prompt box. false when the box isn't on screen.
bool promptText(const std::vector<std::string>& lines, std::string& out) {
    // ❯, or a plain > where Claude Code thinks the terminal can't draw it: as when the app is
    // started from Explorer, which sets no TERM.
    const std::string_view markers[] = {"\xE2\x9D\xAF", ">"};
    const std::string rule = "\xE2\x94\x80";    // ─
    for (size_t i = lines.size(); i-- > 1;) {
        size_t marker = 0;
        for (const std::string_view mark : markers)
            if (lines[i].starts_with(mark)) marker = mark.size();
        if (!marker || !lines[i - 1].starts_with(rule)) continue;
        out = lines[i].substr(marker);
        for (size_t j = i + 1; j < lines.size() && !lines[j].starts_with(rule); ++j)
            out += " " + lines[j].substr(std::min(lines[j].find_first_not_of(' '), lines[j].size()));
        // While recording, the cursor is a bar that follows the microphone's level.
        for (char level = '\x81'; level <= '\x88'; ++level) {
            const std::string bar = std::string("\xE2\x96") + level;
            for (size_t at; (at = out.find(bar)) != std::string::npos;) out.erase(at, bar.size());
        }
        // Trim, including the no-break space after the marker.
        while (out.starts_with(" ") || out.starts_with("\xC2\xA0"))
            out.erase(0, out[0] == ' ' ? 1 : 2);
        while (!out.empty() && out.back() == ' ') out.pop_back();
        for (size_t at; (at = out.find("   ")) != std::string::npos;) out.erase(at, 1);
        return true;
    }
    return false;
}

// For debugging a new Claude Code version whose screen looks different. Keeps each new screen.
void dumpScreen(const terminal::Terminal& claude) {
    const std::wstring dump = process::environment(L"T3N_VOICE_DUMP");
    if (dump.empty()) return;
    static std::vector<std::string> last;
    const std::vector<std::string> now = claude.lines();
    if (now == last) return;
    last = now;
    std::ofstream file(fs::path(dump), std::ios::binary | std::ios::app);
    file << "---- " << GetTickCount64() << '\n';
    for (const std::string& line : now)
        if (!line.empty()) file << line << '\n';
}

Value event(const char* type, const std::string& text = {}) {
    Value value = Value::object();
    value.set("type", type);
    if (!text.empty()) value.set("text", text);
    return value;
}

}  // namespace

std::wstring folder() {
    // Tests can point this at a folder that is already trusted.
    const std::wstring other = process::environment(L"T3N_VOICE_FOLDER");
    if (!other.empty()) return other;
    std::wstring data = process::environment(L"T3N_DATA_DIR");
    if (data.empty()) data = process::environment(L"APPDATA") + L"\\T3Native";
    return (fs::path(data) / "voice").wstring();
}

void release(const std::string& run) {
    const std::lock_guard guard(lock);
    released.insert(run);
}

// The words under the prompt box, where Claude Code says what it is doing.
bool footerShows(const std::vector<std::string>& lines, const char* words) {
    for (size_t i = lines.size(); i-- > 0;) {
        if (lines[i].starts_with("\xE2\x94\x80")) return false;
        if (lower(lines[i]).find(words) != std::string::npos) return true;
    }
    return false;
}

bool placeholder(const std::string& text) { return text.empty() || text.starts_with("Try \""); }

// Makes kept an empty prompt box, starting Claude Code if need be. Returns why it couldn't: "trust"
// when the user has to agree to the folder first. cancelled is asked while waiting.
std::string open(bool trust, const std::function<bool()>& cancelled) {
    std::string shown;
    if (kept && kept->pump() && promptText(kept->lines(), shown)) {
        if (placeholder(shown)) return {};
        kept->type("\x1b");  // Escape twice clears what the last dictation left.
        Sleep(60);
        kept->type("\x1b");
        for (const ULONGLONG from = GetTickCount64(); GetTickCount64() - from < 1500;) {
            Sleep(30);
            if (!kept->pump()) break;
            if (promptText(kept->lines(), shown) && placeholder(shown)) return {};
        }
    }
    kept.reset();

    const std::wstring program = process::find(L"claude");
    if (program.empty()) return "Claude Code isn't installed.";
    // An empty folder of our own, and settings that apply to this hidden session only: hold to
    // talk, and never send by itself.
    // Never the fullscreen renderer: ending the session would count as it failing to start, and
    // Claude Code would then turn it off for the user's own sessions too.
    const fs::path folder = voice::folder();
    std::error_code error;
    fs::create_directories(folder, error);
    std::ofstream(folder / "settings.json", std::ios::binary | std::ios::trunc)
        << R"({"tui":"default","voice":{"enabled":true,"mode":"hold","autoSubmit":false}})";

    auto claude = std::make_unique<terminal::Terminal>();
    const std::wstring arguments =
        L"--no-chrome --strict-mcp-config --settings \"" + (folder / "settings.json").wstring() + L'"';
    if (!claude->start(program, arguments, folder.wstring())) return "Couldn't start Claude Code.";

    // Wait for the prompt box, answering the trust question for our empty folder.
    const ULONGLONG started = GetTickCount64();
    ULONGLONG readySince = 0;
    bool trusted = false;
    for (;;) {
        Sleep(30);
        if (!claude->pump()) return dumpScreen(*claude), "Claude Code closed while starting.";
        if (cancelled()) return "cancelled";
        const auto lines = claude->lines();
        if (!trusted && shows(lines, "trust this folder")) {
            if (!trust) return "trust";  // Only the user may answer this.
            Sleep(300);
            claude->type("\x1b[B");  // The default is "No, exit".
            Sleep(150);
            claude->type("\r");
            trusted = true;
            continue;
        }
        if (promptText(lines, shown)) {
            if (!readySince) readySince = GetTickCount64();
            if (GetTickCount64() - readySince > kReadyMs) break;  // Let startup messages settle.
        } else {
            readySince = 0;
        }
        if (GetTickCount64() - started > kStartLimitMs)
            return dumpScreen(*claude), "Claude Code took too long to start. Run it once in a terminal first.";
    }
    kept = std::move(claude);
    return {};
}

// Ends the kept session once it has gone unused, and until then keeps reading its output.
void watch() {
    static const bool once = [] {
        std::thread([] {
            for (;;) {
                Sleep(1000);
                const std::unique_lock held(session, std::try_to_lock);
                if (held && kept && (!kept->pump() || GetTickCount64() - usedAt > kKeptMs)) kept.reset();
            }
        }).detach();
        return true;
    }();
    (void)once;
}

void warm() {
    std::thread([] {
        const std::unique_lock held(session, std::try_to_lock);
        if (!held) return;  // Already starting, or in use.
        watch();
        open(false, [] { return false; });
        usedAt = GetTickCount64();
    }).detach();
}

void dictate(const Value& request, const std::function<bool(const Value&)>& emit) {
    const std::string& run = request["run"].str();
    const bool probe = request["probe"].truth();
    const auto fail = [&](const std::string& why) {
        emit(event("error", why));
        emit(event("done"));
    };
    const std::unique_lock only(busy, std::try_to_lock);
    if (!only) return fail("Already listening.");
    const std::lock_guard held(session);  // A session being warmed up is finished first.
    watch();
    bool cancelled = false;
    const std::string why = open(request["trust"].truth(), [&] { return cancelled = cancelled || wasReleased(run); });
    usedAt = GetTickCount64();
    if (cancelled || wasReleased(run)) return (void)emit(event("done"));
    if (why == "trust") {
        const std::u8string where = fs::path(voice::folder()).u8string();
        emit(event("trust", std::string(where.begin(), where.end())));
        return (void)emit(event("done"));
    }
    if (!why.empty()) return fail(why);
    terminal::Terminal& claude = *kept;
    // Whatever happens from here, the unused time counts from when this ends.
    const std::shared_ptr<void> stamp(nullptr, [](void*) { usedAt = GetTickCount64(); });
    const auto drop = [&](const std::string& reason) {
        kept.reset();
        fail(reason);
    };

    std::string heard;
    const auto read = [&] {
        std::string now;
        if (!promptText(claude.lines(), now)) return false;
        if (placeholder(now)) now.clear();
        if (now == heard) return false;
        heard = now;
        return true;
    };

    if (probe) {
        claude.type("probe words");
    }
    bool listening = false;
    const ULONGLONG recording = GetTickCount64();
    while (GetTickCount64() - recording < (probe ? 1000 : kRecordLimitMs)) {
        if (!probe) claude.type(" ");  // A held key arrives in a terminal as a stream of repeats.
        Sleep(35);
        if (!claude.pump()) return drop("Claude Code closed while listening.");
        if (wasReleased(run)) break;
        const auto lines = claude.lines();
        dumpScreen(claude);
        if (shows(lines, "voice mode requires") || shows(lines, "voice is not available") ||
            shows(lines, "microphone access"))
            return drop("Claude Code can't use voice. Run /voice in a terminal to see why.");
        const bool changed = read();
        if (!listening && (probe || changed || footerShows(lines, "listening") ||
                           GetTickCount64() - recording > 2000)) {
            listening = true;
            if (!emit(event("listening"))) return;
        }
        if (changed && !emit(event("text", heard))) return;
    }

    // Space is up. Wait for the transcript to stop changing.
    const ULONGLONG ended = GetTickCount64();
    ULONGLONG changed = ended;
    while (GetTickCount64() - ended < kFinishLimitMs) {
        Sleep(50);
        if (!claude.pump()) break;
        if (read()) {
            changed = GetTickCount64();
            if (!emit(event("text", heard))) return;
        }
        const auto lines = claude.lines();
        if (GetTickCount64() - changed > kSettledMs && !footerShows(lines, "listening") &&
            !footerShows(lines, "processing"))
            break;
    }

    dumpScreen(claude);
    emit(event("done"));
}

}  // namespace voice
