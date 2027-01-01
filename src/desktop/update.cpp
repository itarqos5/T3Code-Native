#include "update.h"

#include <bcrypt.h>
#include <winhttp.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <thread>

#include "app.h"
#include "json.h"
#include "version.h"

namespace update {
namespace {

namespace fs = std::filesystem;

constexpr const wchar_t* kReleases = L"https://api.github.com/repos/itarqos5/T3Code-Native/releases?per_page=15";
constexpr const char* kDownloads = "https://github.com/itarqos5/T3Code-Native/releases/download/";
constexpr size_t kLargest = 200 * 1024 * 1024;

// An HTTPS GET, handing over what arrives. False unless all of it came.
bool get(const std::wstring& url, const std::function<bool(const char*, DWORD)>& take) {
    URL_COMPONENTS parts{sizeof(parts)};
    wchar_t host[256], path[2048];
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) return false;
    const HINTERNET session = WinHttpOpen(L"T3Native", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!session) return false;
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 60000);
    const HINTERNET connection = WinHttpConnect(session, host, parts.nPort, 0);
    const HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path, nullptr, nullptr,
                                                             nullptr, WINHTTP_FLAG_SECURE)
                                         : nullptr;
    bool ok = request && WinHttpSendRequest(request, nullptr, 0, nullptr, 0, 0, 0) &&
              WinHttpReceiveResponse(request, nullptr);
    DWORD status = 0, size = sizeof(status);
    ok = ok && WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                                   &status, &size, nullptr) &&
         status == 200;
    size_t total = 0;
    char buffer[65536];
    while (ok) {
        DWORD read = 0;
        ok = WinHttpReadData(request, buffer, sizeof(buffer), &read) != FALSE;
        if (!ok || !read) break;
        total += read;
        ok = total <= kLargest && take(buffer, read);
    }
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return ok;
}

// Digits, dots and "-nightly-": the version goes into a file name.
bool sound(const std::string& version) {
    return !version.empty() && version.size() < 40 &&
           version.find_first_not_of("0123456789.-nightly") == std::string::npos;
}

void answer(HWND window, const char* tag, const json::Value& body) {
    auto reply = std::make_unique<app::Reply>(app::Reply{app::Kind::Update, tag, 200, json::dump(body)});
    if (PostMessageW(window, app::kReplyMessage, 0, reinterpret_cast<LPARAM>(reply.get()))) reply.release();
}

json::Value failure(const char* why) { return json::Value::object().set("error", why); }

// The newest release that is newer than this build and has a setup with a hash to check it by.
json::Value newest() {
    std::string text;
    if (!get(kReleases, [&](const char* data, DWORD size) {
            text.append(data, size);
            return text.size() < 4 * 1024 * 1024;
        }))
        return failure("Couldn't reach GitHub.");
    const json::Value releases = json::parse(text);
    if (releases.type != json::Value::Type::Array) return failure("GitHub's answer made no sense.");

    json::Value found = json::Value::object();
    std::wstring best = app::widen(current());
    for (const json::Value& release : releases.items) {
        const std::string& tag = release["tag_name"].str();
        if (release["draft"].truth() || !tag.starts_with("v")) continue;
        const std::string version = tag.substr(1);
        if (!sound(version) || compareVersions(app::widen(version), best) <= 0) continue;
        for (const json::Value& asset : release["assets"].items) {
            const std::string& url = asset["browser_download_url"].str();
            const std::string& digest = asset["digest"].str();
            if (asset["name"].str() != "T3Setup-" + version + ".exe" || !url.starts_with(kDownloads) ||
                !digest.starts_with("sha256:"))
                continue;
            best = app::widen(version);
            found = json::Value::object();
            found.set("version", version).set("url", url).set("sha256", digest.substr(7));
        }
    }
    return found;
}

// Saves url to file and returns its SHA-256 in hex, or nothing when that fails.
std::string fetchTo(const std::wstring& url, const fs::path& file) {
    const HANDLE out = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return {};
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) == 0;
    ok = ok && get(url, [&](const char* data, DWORD size) {
        DWORD written = 0;
        return WriteFile(out, data, size, &written, nullptr) && written == size &&
               BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(data)), size, 0) == 0;
    });
    unsigned char digest[32] = {};
    ok = ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0;
    if (hash) BCryptDestroyHash(hash);
    CloseHandle(out);
    std::string hex;
    for (const unsigned char byte : digest) {
        hex += "0123456789abcdef"[byte >> 4];
        hex += "0123456789abcdef"[byte & 15];
    }
    return ok ? hex : std::string();
}

json::Value run(const std::string& version, const std::string& url, const std::string& sha256) {
    if (!sound(version) || !url.starts_with(kDownloads)) return failure("That release isn't one of ours.");
    std::error_code error;
    const fs::path folder = fs::temp_directory_path(error) / "T3Native-update";
    fs::remove_all(folder, error);  // Earlier downloads.
    fs::create_directories(folder, error);
    const fs::path setup = folder / ("T3Setup-" + version + ".exe");
    const std::string got = fetchTo(app::widen(url), setup);
    if (got != sha256 || got.empty()) {
        fs::remove(setup, error);
        return failure(got.empty() ? "The download failed." : "The download was damaged. Try again.");
    }
    std::wstring command = L"\"" + setup.wstring() + L"\" --silent --relaunch";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(setup.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(),
                        &startup, &info))
        return failure("Windows wouldn't start the setup.");
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return json::Value::object();
}

}  // namespace

const char* current() {
    // Tests pose as an older build.
    static const std::string version = [] {
        char value[40];
        const DWORD length = GetEnvironmentVariableA("T3N_UPDATE_AS", value, sizeof(value));
        return std::string(length > 0 && length < sizeof(value) ? value : T3N_VERSION);
    }();
    return version.c_str();
}

bool installed() {
    // Where setup says it put the app; a test install has its own branch.
    const wchar_t* key = GetEnvironmentVariableW(L"T3N_SETUP_TEST", nullptr, 0)
                             ? L"Software\\T3NativeTest\\App"
                             : L"Software\\T3 Code Native";
    wchar_t folder[MAX_PATH], self[MAX_PATH];
    DWORD size = sizeof(folder);
    if (RegGetValueW(HKEY_CURRENT_USER, key, L"InstallDir", RRF_RT_REG_SZ, nullptr, folder, &size) !=
        ERROR_SUCCESS)
        return false;
    const DWORD length = GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (!length || length >= MAX_PATH) return false;
    std::error_code error;
    return fs::equivalent(fs::path(self).parent_path(), folder, error);
}

void check(HWND window) {
    std::thread([window] { answer(window, "check", newest()); }).detach();
}

void install(HWND window, std::string version, std::string url, std::string sha256) {
    std::thread([=] { answer(window, "install", run(version, url, sha256)); }).detach();
}

}  // namespace update
