#include "voice.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <vector>

#include "process.h"
#include "terminal.h"

namespace voice {
namespace {

using json::Value;
namespace fs = std::filesystem;

constexpr ULONGLONG kStartLimitMs = 30000;
constexpr ULONGLONG kRecordLimitMs = 120000;
constexpr ULONGLONG kSettledMs = 1500;  // This long without changes: the transcript is final.
constexpr ULONGLONG kFinishLimitMs = 12000;

std::mutex lock;
std::set<std::string> released;
std::mutex busy;  // One microphone.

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

void dictate(const Value& request, const std::function<bool(const Value&)>& emit) {
    const std::string& run = request["run"].str();
    const bool probe = request["probe"].truth();
    const auto fail = [&](const std::string& why) {
        emit(event("error", why));
        emit(event("done"));
    };
    const std::unique_lock only(busy, std::try_to_lock);
    if (!only) return fail("Already listening.");
    const std::wstring program = process::find(L"claude");
    if (program.empty()) return fail("Claude Code isn't installed.");

    // An empty folder of our own, and settings that apply to this hidden session only: hold to
    // talk, and never send by itself.
    // Never the fullscreen renderer: ending the session would count as it failing to start, and
    // Claude Code would then turn it off for the user's own sessions too.
    const fs::path folder = voice::folder();
    std::error_code error;
    fs::create_directories(folder, error);
    std::ofstream(folder / "settings.json", std::ios::binary | std::ios::trunc)
        << R"({"tui":"default","voice":{"enabled":true,"mode":"hold","autoSubmit":false}})";

    terminal::Terminal claude;
    const std::wstring arguments =
        L"--no-chrome --strict-mcp-config --settings \"" + (folder / "settings.json").wstring() + L'"';
    if (!claude.start(program, arguments, folder.wstring()))
        return fail("Couldn't start Claude Code.");

    // Wait for the prompt box, answering the trust question for our empty folder.
    std::string empty;  // What the box shows before anything is said (a placeholder).
    const ULONGLONG started = GetTickCount64();
    ULONGLONG readySince = 0;
    bool trusted = false;
    for (;;) {
        Sleep(30);
        if (!claude.pump()) return dumpScreen(claude), fail("Claude Code closed while starting.");
        if (wasReleased(run)) return (void)emit(event("done"));
        const auto lines = claude.lines();
        if (!trusted && shows(lines, "trust this folder")) {
            if (!request["trust"].truth()) {  // Only the user may answer this.
                const std::u8string where = folder.u8string();
                emit(event("trust", std::string(where.begin(), where.end())));
                return (void)emit(event("done"));
            }
            Sleep(300);
            claude.type("\x1b[B");  // The default is "No, exit".
            Sleep(150);
            claude.type("\r");
            trusted = true;
            continue;
        }
        if (promptText(lines, empty)) {
            if (!readySince) readySince = GetTickCount64();
            if (GetTickCount64() - readySince > 500) break;  // Let startup messages settle.
        } else {
            readySince = 0;
        }
        if (GetTickCount64() - started > kStartLimitMs)
            return dumpScreen(claude), fail("Claude Code took too long to start. Run it once in a terminal first.");
    }

    std::string heard;
    const auto read = [&] {
        std::string now;
        if (!promptText(claude.lines(), now)) return false;
        if (now == empty || now.starts_with("Try \"")) now.clear();
        if (now == heard) return false;
        heard = now;
        return true;
    };

    if (probe) {
        claude.type("probe words");
    }
    if (!emit(event("listening"))) return;
    const ULONGLONG recording = GetTickCount64();
    while (GetTickCount64() - recording < (probe ? 1000 : kRecordLimitMs)) {
        if (!probe) claude.type(" ");  // A held key arrives in a terminal as a stream of repeats.
        Sleep(35);
        if (!claude.pump()) return fail("Claude Code closed while listening.");
        if (wasReleased(run)) break;
        const auto lines = claude.lines();
        dumpScreen(claude);
        if (shows(lines, "voice mode requires") || shows(lines, "voice is not available") ||
            shows(lines, "microphone access"))
            return fail("Claude Code can't use voice. Run /voice in a terminal to see why.");
        if (read() && !emit(event("text", heard))) return;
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
        if (GetTickCount64() - changed > kSettledMs && !shows(claude.lines(), "processing")) break;
    }

    dumpScreen(claude);
    emit(event("done"));
}

}  // namespace voice
