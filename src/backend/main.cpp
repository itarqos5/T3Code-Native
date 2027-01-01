#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "agent.h"
#include "backend.h"
#include "checkpoint.h"
#include "complete.h"
#include "json.h"
#include "git.h"
#include "github.h"
#include "library.h"
#include "live.h"
#include "voice.h"
#include "notices.h"
#include "providers.h"
#include "usage.h"
#include "tailnet.h"

namespace {

unsigned short port = 3091;  // T3N_PORT changes it, for tests beside a running app.
constexpr DWORD kClientTimeoutMs = 2000;
constexpr size_t kMaxRequest = 1 << 20;  // Long pasted messages.

int fail(const char* what) {
    std::fprintf(stderr, "%s failed: error %d\n", what, WSAGetLastError());
    return 1;
}

void respond(SOCKET client, const char* status, const std::string& body = {}) {
    const std::string response = std::string("HTTP/1.1 ") + status +
                                 "\r\nContent-Type: application/json\r\nContent-Length: " +
                                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" +
                                 body;
    send(client, response.data(), static_cast<int>(response.size()), 0);
}

// Any web page can send requests to 127.0.0.1, so only accept our own app:
// a custom header (a browser must ask permission first, which we never give),
// the exact Host (blocks DNS rebinding) and no Origin.
bool trusted(const std::string& request) {
    const std::string host = "\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\n";
    return request.find("\r\nX-T3N: 1\r\n") != std::string::npos &&
           request.find(host) != std::string::npos &&
           request.find("\r\nOrigin:") == std::string::npos;
}

bool routeLibrary(SOCKET client, const std::string& line, const std::string& body) {
    const auto reply = [client](const json::Value& value) {
        respond(client, "200 OK", json::dump(value));
        return true;
    };
    if (line == "GET /sources HTTP/1.1") return reply(library::sources());
    if (line == "GET /library HTTP/1.1") return reply(library::current());
    if (line == "GET /live HTTP/1.1") return reply(live::sessions());
    if (line == "GET /models HTTP/1.1") return reply(providers::models(library::codexModels()));
    if (line == "GET /diagnostics HTTP/1.1") return reply(providers::diagnostics());

    const json::Value input = json::parse(body);
    if (line == "POST /watch HTTP/1.1") return reply(notices::watch(input["after"].integer(), 0));
    if (line == "POST /import HTTP/1.1") {
        std::vector<std::string> ids;
        for (const json::Value& id : input["sources"].items) ids.push_back(id.str());
        return reply(library::importFrom(ids));
    }
    if (line == "POST /projects/add HTTP/1.1") return reply(library::addProject(input["path"].str()));
    if (line == "POST /projects/remove HTTP/1.1")
        return reply(library::removeProject(input["path"].str()));
    if (line == "POST /changes HTTP/1.1") return reply(library::changes(input["path"].str()));
    if (line == "POST /git/status HTTP/1.1") return reply(git::status(input["path"].str()));
    if (line == "POST /git/do HTTP/1.1") return reply(git::apply(input));
    if (line == "POST /turns HTTP/1.1")
        return reply(checkpoint::list(input["source"].str(), input["id"].str()));
    if (line == "POST /turns/diff HTTP/1.1")
        return reply(checkpoint::diff(input["source"].str(), input["id"].str(), input["at"].integer()));
    if (line == "POST /turns/rewind HTTP/1.1")
        return reply(checkpoint::rewind(input["source"].str(), input["id"].str(), input["at"].integer()));
    if (line == "POST /github/list HTTP/1.1") return reply(github::list(input));
    if (line == "POST /usage HTTP/1.1") return reply(usage::report(input["providers"]));
    if (line == "POST /usage/limits HTTP/1.1") return reply(usage::limits(input["providers"]));
    if (line == "POST /github/checkout HTTP/1.1") return reply(github::checkout(input));
    if (line == "POST /complete HTTP/1.1")
        return reply(complete::list(input["path"].str(), input["provider"].str()));
    if (line == "POST /answer HTTP/1.1") {
        agent::answer(input["run"].str(), input["id"].str(), input["allow"].truth());
        return reply(json::Value::object());
    }
    if (line == "POST /stop HTTP/1.1") {
        agent::stop(input["run"].str());
        return reply(json::Value::object());
    }
    if (line == "POST /voice/warm HTTP/1.1") {
        voice::warm();
        return reply(json::Value::object());
    }
    if (line == "POST /voice/stop HTTP/1.1") {
        voice::release(input["run"].str());
        return reply(json::Value::object());
    }
    // These two answer line by line until the work is done.
    if (line == "POST /send HTTP/1.1" || line == "POST /voice HTTP/1.1") {
        const std::string head =
            "HTTP/1.1 200 OK\r\nContent-Type: application/x-ndjson\r\nConnection: close\r\n\r\n";
        send(client, head.data(), static_cast<int>(head.size()), 0);
        const auto emit = [client](const json::Value& event) {
            const std::string data = json::dump(event) + "\n";
            return send(client, data.data(), static_cast<int>(data.size()), 0) != SOCKET_ERROR;
        };
        if (line.starts_with("POST /send")) agent::send(input, emit);
        else voice::dictate(input, emit);
        return true;
    }
    if (line == "POST /live/send HTTP/1.1")
        return reply(live::type(input["id"].str(), input["text"].str()));
    if (line == "POST /live/screen HTTP/1.1") return reply(live::screen(input["id"].str()));
    if (line == "POST /live/key HTTP/1.1")
        return reply(live::key(input["id"].str(), input["key"].str(), input["label"].str()));
    if (line == "POST /agents HTTP/1.1") return reply(library::agents(input["id"].str()));
    if (line == "POST /messages HTTP/1.1")
        return reply(library::messages(input["source"].str(), input["id"].str(), input["tail"].truth()));
    return false;
}

void route(SOCKET client, const std::string& request) {
    if (!trusted(request)) return respond(client, "403 Forbidden");

    const std::string line = request.substr(0, request.find("\r\n"));
    if (line == "GET /providers HTTP/1.1")
        return respond(client, "200 OK", providers::statusJson());

    // Being on the Tailscale network.
    if (line == "GET /connect HTTP/1.1") return respond(client, "200 OK", tailnet::statusJson());
    if (line == "POST /connect/on HTTP/1.1" || line == "POST /connect/off HTTP/1.1") {
        tailnet::turn(line.ends_with("on HTTP/1.1"));
        return respond(client, "200 OK", tailnet::statusJson());
    }
    if (line == "POST /connect/logout HTTP/1.1") {
        tailnet::signOut();
        return respond(client, "200 OK", tailnet::statusJson());
    }
    if (line.starts_with("POST /connect/")) {
        const std::string address =
            json::parse(request.substr(request.find("\r\n\r\n") + 4))["address"].str();
        if (line == "POST /connect/request HTTP/1.1") {
            json::Value out = json::Value::object();
            out.set("status", tailnet::ask(address));
            return respond(client, "200 OK", json::dump(out));
        }
        if (line == "POST /connect/allow HTTP/1.1") tailnet::allow(address);
        else if (line == "POST /connect/deny HTTP/1.1") tailnet::deny(address);
        else if (line == "POST /connect/remove HTTP/1.1") tailnet::remove(address);
        if (line != "POST /connect/hello HTTP/1.1")
            return respond(client, "200 OK", tailnet::statusJson());
    }
    if (line == "POST /connect/hello HTTP/1.1") {  // Is T3 Code Native at that address?
        const std::string answer = tailnet::hello(
            json::parse(request.substr(request.find("\r\n\r\n") + 4))["address"].str());
        return respond(client, answer.empty() ? "502 Bad Gateway" : "200 OK", answer);
    }
    if (routeLibrary(client, line, request.substr(request.find("\r\n\r\n") + 4))) return;

    using providers::Id;
    const std::pair<Id, const char*> ids[] = {{Id::Claude, "claude"}, {Id::Codex, "codex"},
                                              {Id::OpenCode, "opencode"},
                                              {Id::Antigravity, "antigravity"}};
    for (const auto& [id, name] : ids) {
        const std::string base = std::string("POST /providers/") + name;
        if (line == base + "/login HTTP/1.1")
            return respond(client, providers::startLogin(id) ? "202 Accepted"
                                                             : "500 Internal Server Error");
        if (line == base + "/cancel HTTP/1.1") {
            providers::cancelLogin(id);
            return respond(client, "200 OK");
        }
    }
    respond(client, "404 Not Found");
}

void handle(SOCKET client) {
    const auto* timeout = reinterpret_cast<const char*>(&kClientTimeoutMs);
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, timeout, sizeof(kClientTimeoutMs));
    setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, timeout, sizeof(kClientTimeoutMs));

    // Headers, then as many body bytes as Content-Length says (small requests only).
    std::string request;
    char buffer[2048];
    size_t wanted = std::string::npos;
    while (request.size() < wanted && request.size() < kMaxRequest) {
        const int received = recv(client, buffer, sizeof(buffer), 0);
        if (received <= 0) break;
        request.append(buffer, received);
        const size_t end = request.find("\r\n\r\n");
        if (wanted != std::string::npos || end == std::string::npos) continue;
        const size_t header = request.find("\r\nContent-Length: ");
        const size_t length =
            header < end ? std::strtoul(request.c_str() + header + 18, nullptr, 10) : 0;
        wanted = end + 4 + std::min<size_t>(length, kMaxRequest);
    }
    if (request.size() >= wanted) route(client, request);
    shutdown(client, SD_SEND);
    closesocket(client);
}

}  // namespace

int backend::run(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]).starts_with("--"))  // Typing into a terminal.
        return live::helper(argv[1], std::strtoul(argv[2], nullptr, 10));
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return fail("WSAStartup");

    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET) return fail("socket");

    // Stops another process from binding the same port and taking our connections.
    const BOOL exclusive = TRUE;
    setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
               reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));

    // Loopback only: nothing outside this PC can connect.
    sockaddr_in address{};
    address.sin_family = AF_INET;
    char chosen[8];
    const DWORD length = GetEnvironmentVariableA("T3N_PORT", chosen, sizeof(chosen));
    if (length > 0 && length < sizeof(chosen))
        port = static_cast<unsigned short>(std::strtoul(chosen, nullptr, 10));
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
        return fail("bind");
    if (listen(listener, SOMAXCONN) != 0) return fail("listen");

    tailnet::resume();
    std::printf("backend listening on http://127.0.0.1:%u\n", port);
    std::fflush(stdout);

    // accept() blocks in the kernel, so an idle server uses no CPU.
    for (;;) {
        const SOCKET client = accept(listener, nullptr, nullptr);
        if (client != INVALID_SOCKET) {
            std::thread(handle, client).detach();
        } else {
            Sleep(100);  // Avoid spinning if accept keeps failing.
        }
    }
}
