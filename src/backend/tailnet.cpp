#include "tailnet.h"

#include <windows.h>
#include <bcrypt.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

#include "json.h"
#include "process.h"
#include "remote.h"

namespace tailnet {
namespace {

namespace fs = std::filesystem;

constexpr int kResource = 3;  // t3net.exe, in desktop/net.rc.

std::mutex lock;  // Guards everything below.
process::Child child;
std::thread reader;
std::string latest;  // t3net's last line, or empty when off.
std::string problem;
bool leaving = false;  // Signing out.
std::mutex changing;   // One switch or sign-out at a time. Taken before lock.
int proxy = 0;  // t3net's port for reaching out.

// Who may come in. Tailscale vouches for the address and the login; the name is only shown.
struct Person {
    std::string login, computer;
    ULONGLONG seen = 0;  // For a request or a refusal, when.
};
std::map<std::string, Person> requests, denied, allowed;  // By address.
constexpr ULONGLONG kRequestLasts = 15 * 1000;  // Unless asked again.
constexpr ULONGLONG kDenialLasts = 60 * 1000;

std::string token() {  // Made once; t3net and this program know it, nothing else does.
    static const std::string value = [] {
        unsigned char bytes[16] = {};
        if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
            return std::string();
        std::string out;
        for (const unsigned char b : bytes) {
            out += "0123456789abcdef"[b >> 4];
            out += "0123456789abcdef"[b & 15];
        }
        return out;
    }();
    return value;
}

fs::path dataFolder() {
    const std::wstring chosen = process::environment(L"T3N_DATA_DIR");
    return chosen.empty() ? fs::path(process::environment(L"APPDATA")) / "T3Native" : fs::path(chosen);
}

std::string computerName() {
    char name[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD size = sizeof(name);
    return GetComputerNameA(name, &size) ? std::string(name, size) : "pc";
}

// A name as another PC gave it, made safe to show.
std::string shown(const std::string& s) {
    std::string out;
    for (const char c : s)
        if (static_cast<unsigned char>(c) >= 32 && c != 127 && out.size() < 60) out += c;
    return out;
}

// The switch and the people let in. Call with the lock held.
void save(bool on) {
    json::Value people = json::Value::array();
    for (const auto& [address, person] : allowed) {
        json::Value one = json::Value::object();
        one.set("ip", address).set("login", person.login).set("computer", person.computer);
        people.items.push_back(std::move(one));
    }
    json::Value out = json::Value::object();
    out.set("on", on).set("allowed", std::move(people));
    std::error_code error;
    fs::create_directories(dataFolder(), error);
    std::ofstream(dataFolder() / "connect.json", std::ios::binary | std::ios::trunc) << json::dump(out);
}

bool load() {  // Returns whether it was on.
    std::ifstream file(dataFolder() / "connect.json", std::ios::binary);
    const json::Value saved =
        json::parse(std::string((std::istreambuf_iterator<char>(file)), {}));
    const std::lock_guard guard(lock);
    for (const json::Value& one : saved["allowed"].items)
        allowed[one["ip"].str()] = {one["login"].str(), one["computer"].str()};
    return saved["on"].boolean;
}

// Forgets requests nobody is waiting on any more. Call with the lock held.
void expire() {
    const ULONGLONG now = GetTickCount64();
    std::erase_if(requests, [&](const auto& r) { return now - r.second.seen > kRequestLasts; });
    std::erase_if(denied, [&](const auto& r) { return now - r.second.seen > kDenialLasts; });
}

// What a PC asking to come in is told.
const char* admit(const std::string& address, const std::string& login, const std::string& computer) {
    const std::lock_guard guard(lock);
    expire();
    if (const auto it = allowed.find(address); it != allowed.end() && it->second.login == login)
        return "allowed";
    if (denied.contains(address)) return "denied";
    if (requests.size() >= 8 && !requests.contains(address)) return "denied";
    requests[address] = {login, computer, GetTickCount64()};
    return "pending";
}

// Writes the carried t3net.exe out, unless that exact one is there already.
fs::path unpack() {
    // Tests stand in for Tailscale with a helper of their own.
    if (const std::wstring other = process::environment(L"T3N_NET_HELPER"); !other.empty())
        return other;
    const HRSRC found = FindResourceW(nullptr, MAKEINTRESOURCEW(kResource), MAKEINTRESOURCEW(10));
    const HGLOBAL loaded = found ? LoadResource(nullptr, found) : nullptr;
    if (!loaded) return {};
    const char* data = static_cast<const char*>(LockResource(loaded));
    const size_t size = SizeofResource(nullptr, found);

    std::error_code error;
    const fs::path path = dataFolder() / "net" / "t3net.exe";
    fs::create_directories(path.parent_path(), error);
    if (fs::file_size(path, error) == size && !error) {
        std::ifstream file(path, std::ios::binary);
        const std::string there((std::istreambuf_iterator<char>(file)), {});
        if (there.size() == size && std::memcmp(there.data(), data, size) == 0) return path;
    }
    const fs::path fresh = path.wstring() + L".new";
    {
        std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
        file.write(data, static_cast<std::streamsize>(size));
        if (!file) return {};
    }
    return MoveFileExW(fresh.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) ? path : fs::path();
}

bool sendAll(SOCKET socket, const std::string& data) {
    for (size_t sent = 0; sent < data.size();) {
        const int n = send(socket, data.data() + sent, static_cast<int>(data.size() - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

void limit(SOCKET socket, DWORD ms) {
    const auto* value = reinterpret_cast<const char*>(&ms);
    setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, value, sizeof(ms));
    setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, value, sizeof(ms));
}

// Reads until `end` has arrived, the other side stops, or too much has come.
std::string readUntil(SOCKET socket, const char* end) {
    std::string out;
    char c;  // One at a time, so nothing past the end is taken.
    while (out.size() < 8192 && !out.ends_with(end) && recv(socket, &c, 1, 0) == 1) out += c;
    return out;
}

// ---- Answering other PCs ----

bool isAllowed(const std::string& address, const std::string& login) {
    const std::lock_guard guard(lock);
    const auto it = allowed.find(address);
    return it != allowed.end() && it->second.login == login;
}

// The bytes after the headers, as many as Content-Length says.
std::string readBody(SOCKET socket, const std::string& request) {
    // Only a picture from a phone is big.
    const size_t most = request.starts_with("POST /peer/upload ") ? 9u << 20 : 256u << 10;
    const size_t header = request.find("\r\nContent-Length: ");
    if (header == std::string::npos) return {};
    const size_t length = std::min<size_t>(std::strtoul(request.c_str() + header + 18, nullptr, 10),
                                           most);
    std::string body(length, '\0');
    size_t got = 0;
    while (got < length) {
        const int n = recv(socket, body.data() + got, static_cast<int>(length - got), 0);
        if (n <= 0) break;
        got += static_cast<size_t>(n);
    }
    body.resize(got);
    return body;
}

void answer(SOCKET client) {
    limit(client, 5000);
    const std::string from = readUntil(client, "\n");  // "<token> <address> <login>"
    const size_t middle = from.find(' ', token().size() + 1);
    if (from.starts_with(token() + " ") && middle != std::string::npos) {
        const std::string address = from.substr(token().size() + 1, middle - token().size() - 1);
        const std::string login = from.substr(middle + 1, from.size() - middle - 2);
        const std::string request = readUntil(client, "\r\n\r\n");
        std::string status = "404 Not Found", body;
        if (request.starts_with("GET /peer/hello HTTP/1.1\r\n")) {
            json::Value out = json::Value::object();
            out.set("app", "T3 Code Native").set("computer", computerName());
            status = "200 OK";
            body = json::dump(out);
        } else if (request.starts_with("POST /peer/request HTTP/1.1\r\n")) {
            const size_t at = request.find("\r\nX-Computer: ");
            const std::string computer =
                at == std::string::npos
                    ? address
                    : shown(request.substr(at + 14, request.find("\r\n", at + 2) - at - 14));
            json::Value out = json::Value::object();
            out.set("status", admit(address, login, computer));
            status = "200 OK";
            body = json::dump(out);
        } else if (request.find(" /peer/") != std::string::npos) {
            // The chats themselves: only for those let in.
            if (!isAllowed(address, login)) {
                status = "403 Forbidden";
            } else {
                const std::string line = request.substr(0, request.find("\r\n"));
                auto answer = remote::handle(line.substr(0, line.rfind(' ')), readBody(client, request));
                status = answer.status;
                body = std::move(answer.body);
            }
        }
        sendAll(client, "HTTP/1.1 " + status + "\r\nContent-Length: " + std::to_string(body.size()) +
                            "\r\nConnection: close\r\n\r\n" + body);
    }
    shutdown(client, SD_SEND);
    closesocket(client);
}

// Starts the listener for other PCs and returns its port, or 0.
int peerPort() {
    static const int port = []() -> int {
        const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int length = sizeof(address);
        if (listener == INVALID_SOCKET ||
            bind(listener, reinterpret_cast<sockaddr*>(&address), length) != 0 ||
            listen(listener, 16) != 0 ||
            getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) != 0)
            return 0;
        std::thread([listener] {
            for (;;) {
                const SOCKET client = accept(listener, nullptr, nullptr);
                if (client != INVALID_SOCKET) std::thread(answer, client).detach();
                else Sleep(100);
            }
        }).detach();
        return ntohs(address.sin_port);
    }();
    return port;
}

// ---- Running t3net ----

void follow(HANDLE output) {
    std::string pending;
    char buffer[4096];
    for (DWORD got = 0; ReadFile(output, buffer, sizeof(buffer), &got, nullptr) && got;) {
        pending.append(buffer, got);
        for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1)) {
            const std::string line = pending.substr(0, end);
            if (!line.starts_with("{\"state\"")) continue;  // Not one of its reports.
            const std::lock_guard guard(lock);
            latest = line;
            proxy = static_cast<int>(json::parse(line)["proxy"].integer());
        }
    }
    const std::lock_guard guard(lock);
    proxy = 0;
}

}  // namespace

void stop();

void start() {  // Does nothing when already on.
    {
        const std::lock_guard guard(lock);
        if (child.process && WaitForSingleObject(child.process, 0) == WAIT_TIMEOUT) return;
    }
    stop();  // Clears away one that ended by itself.

    const std::lock_guard guard(lock);
    if (child.process) return;
    problem.clear();
    const fs::path program = unpack();
    const int port = peerPort();
    if (program.empty() || !port || token().empty()) {
        problem = "Couldn't set up the Tailscale helper.";
        return;
    }
    std::string name = "t3native-";
    for (const char c : computerName())
        name += isalnum(static_cast<unsigned char>(c))
                    ? static_cast<char>(tolower(static_cast<unsigned char>(c)))
                    : '-';
    const std::wstring arguments = L"-state \"" + (dataFolder() / "tailscale").wstring() +
                                   L"\" -hostname " + process::widen(name) + L" -peer 127.0.0.1:" +
                                   std::to_wstring(port);
    auto started = process::start(program.wstring(), arguments, true, {});
    const std::string first = token() + "\n";
    DWORD written = 0;
    if (!started || !WriteFile(started->input, first.data(), static_cast<DWORD>(first.size()),
                               &written, nullptr)) {
        if (started) started->close();
        problem = "Couldn't start the Tailscale helper.";
        return;
    }
    child = *started;
    latest = "{\"state\":\"starting\",\"peers\":[]}";
    reader = std::thread(follow, child.output);
}

void stop() {
    process::Child old;
    std::thread thread;
    {
        const std::lock_guard guard(lock);
        old = child;
        child = {};
        thread = std::move(reader);
        latest.clear();
        problem.clear();
        proxy = 0;
    }
    if (old.input) {  // The end of its input tells it to leave the network and exit.
        CloseHandle(old.input);
        old.input = nullptr;
        WaitForSingleObject(old.process, 5000);
    }
    if (old.job) TerminateJobObject(old.job, 1);
    if (thread.joinable()) thread.join();
    old.close();
}

namespace {

// What t3net last said, or why there is nothing to say. Call with the lock held.
std::string report() {
    if (leaving) return "{\"state\":\"starting\",\"peers\":[]}";
    if (!problem.empty()) {
        json::Value out = json::Value::object();
        out.set("state", "error").set("error", problem);
        return json::dump(out);
    }
    if (latest.empty()) return "{\"state\":\"off\"}";
    // It ended without saying why.
    if (child.process && WaitForSingleObject(child.process, 0) == WAIT_OBJECT_0 &&
        !latest.starts_with("{\"state\":\"error\""))
        return "{\"state\":\"error\",\"error\":\"The Tailscale helper stopped.\"}";
    return latest;
}

json::Value people(const std::map<std::string, Person>& from) {
    json::Value out = json::Value::array();
    for (const auto& [address, person] : from) {
        json::Value one = json::Value::object();
        one.set("ip", address).set("login", person.login).set("computer", person.computer);
        out.items.push_back(std::move(one));
    }
    return out;
}

}  // namespace

std::string statusJson() {
    const std::lock_guard guard(lock);
    expire();
    json::Value out = json::parse(report());
    out.set("requests", people(requests)).set("allowed", people(allowed));
    return json::dump(out);
}

void signOut() {
    const std::lock_guard one(changing);
    HANDLE helper = nullptr;
    {
        const std::lock_guard guard(lock);
        leaving = true;
        constexpr char kWord[] = "logout\n";
        DWORD written = 0;
        if (child.input && WriteFile(child.input, kWord, sizeof(kWord) - 1, &written, nullptr))
            helper = child.process;
    }
    if (helper) WaitForSingleObject(helper, 10000);  // It exits once Tailscale knows.
    stop();
    std::error_code error;
    fs::remove_all(dataFolder() / "tailscale", error);
    {
        const std::lock_guard guard(lock);
        requests.clear();
        denied.clear();
        allowed.clear();
        save(true);
    }
    start();
    const std::lock_guard guard(lock);
    leaving = false;
}

void turn(bool on) {
    const std::lock_guard one(changing);
    if (on) start();
    else stop();
    const std::lock_guard guard(lock);
    if (!on) requests.clear();
    save(on);
}

void resume() {
    if (load()) start();
}

void allow(const std::string& address) {
    const std::lock_guard guard(lock);
    const auto it = requests.find(address);
    if (it == requests.end()) return;
    allowed[address] = it->second;
    requests.erase(it);
    save(true);
}

void deny(const std::string& address) {
    const std::lock_guard guard(lock);
    const auto it = requests.find(address);
    if (it == requests.end()) return;
    denied[address] = {it->second.login, it->second.computer, GetTickCount64()};
    requests.erase(it);
}

void remove(const std::string& address) {
    const std::lock_guard guard(lock);
    if (allowed.erase(address)) save(!latest.empty());
}

SOCKET reach(const std::string& address) {
    // An address or a name, nothing that could add words to the line t3net reads.
    const bool plain = !address.empty() && address.size() < 255 &&
                       std::all_of(address.begin(), address.end(), [](unsigned char c) {
                           return isalnum(c) || c == '.' || c == '-' || c == ':';
                       });
    int port = 0;
    {
        const std::lock_guard guard(lock);
        port = proxy;
    }
    if (!plain || !port) return INVALID_SOCKET;
    const SOCKET link = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (link == INVALID_SOCKET) return INVALID_SOCKET;
    limit(link, 20000);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(static_cast<u_short>(port));
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool v6 = address.find(':') != std::string::npos;
    const std::string line = token() + " " + (v6 ? "[" + address + "]" : address) + ":3091\n";
    if (connect(link, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0 ||
        !sendAll(link, line) || readUntil(link, "\n") != "OK\n") {
        closesocket(link);
        return INVALID_SOCKET;
    }
    return link;
}

namespace {

// Sends one request to another PC and returns the body of its answer, or nothing.
std::string talk(const std::string& address, const std::string& request) {
    const SOCKET link = reach(address);
    if (link == INVALID_SOCKET) return {};
    std::string response;
    if (sendAll(link, request)) {
        char buffer[1024];
        for (int got; response.size() < 8192 && (got = recv(link, buffer, sizeof(buffer), 0)) > 0;)
            response.append(buffer, got);
    }
    closesocket(link);
    const size_t body = response.find("\r\n\r\n");
    if (!response.starts_with("HTTP/1.1 200") || body == std::string::npos) return {};
    return response.substr(body + 4);
}

}  // namespace

std::string hello(const std::string& address) {
    return talk(address, "GET /peer/hello HTTP/1.1\r\nHost: peer\r\n\r\n");
}

std::string ask(const std::string& address) {
    const std::string answer =
        talk(address, "POST /peer/request HTTP/1.1\r\nHost: peer\r\nX-Computer: " +
                              shown(computerName()) + "\r\n\r\n");
    const std::string status = json::parse(answer)["status"].str();
    return status == "allowed" || status == "pending" || status == "denied" ? status : "unreachable";
}

}  // namespace tailnet
