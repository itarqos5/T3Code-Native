// What the pull request and issue pages do.

#include "app.h"

namespace app {
namespace {

int asked = 0;  // Only the newest answer counts.

void load(HWND window) {
    ui::Model& model = state.model;
    ui::HubData& data = model.hubData;
    json::Value paths = json::Value::array();
    for (const ui::Project& project : model.projects) paths.add(project.path);
    json::Value body = json::Value::object();
    constexpr const char* kStates[] = {"open", "closed", "all"};
    body.set("kind", model.hub == ui::Hub::Issues ? "issue" : "pr");
    body.set("state", kStates[data.state]).set("paths", std::move(paths));
    data.loading = true;
    data.error.clear();
    fetch(window, Kind::Hub, L"POST", L"/github/list", json::dump(body), std::to_string(++asked));
}

void open(HWND window, ui::Hub which) {
    ui::Model& model = state.model;
    model.connect = false;
    model.hub = which;
    model.hubData = {};
    model.boxes[static_cast<int>(ui::Field::HubSearch)] = {};
    model.pageScroll = 0;
    load(window);
}

}  // namespace

void hubAction(HWND window, ui::Action action, int arg) {
    ui::Model& model = state.model;
    ui::HubData& data = model.hubData;
    const bool known = arg >= 0 && arg < static_cast<int>(data.items.size());
    switch (action) {
        case ui::Action::OpenPulls: open(window, ui::Hub::Pulls); break;
        case ui::Action::OpenIssues: open(window, ui::Hub::Issues); break;
        case ui::Action::HubState:
            data.state = arg;
            data.items.clear();
            data.loaded = false;
            model.pageScroll = 0;
            load(window);
            break;
        case ui::Action::HubRefresh: load(window); break;
        case ui::Action::HubOpen:
            if (known && data.items[arg].url.starts_with("https://github.com/"))
                ShellExecuteW(window, L"open", widen(data.items[arg].url).c_str(), nullptr, nullptr,
                              SW_SHOWNORMAL);
            break;
        case ui::Action::HubCheckout:
            if (known && data.message.empty()) {
                json::Value body = json::Value::object();
                body.set("path", data.items[arg].path).set("number", data.items[arg].number);
                data.message = "Checking out #" + std::to_string(data.items[arg].number) + "\xE2\x80\xA6";
                fetch(window, Kind::HubDone, L"POST", L"/github/checkout", json::dump(body));
            }
            break;
        default: break;
    }
}

void onHubReply(HWND, const Reply& reply) {
    ui::HubData& data = state.model.hubData;
    const json::Value answer = json::parse(reply.body);
    if (reply.kind == Kind::HubDone) {
        data.message = reply.status == 200 ? answer["output"].str() : "Couldn't reach the backend.";
        return;
    }
    if (reply.tag != std::to_string(asked)) return;
    data.loading = false;
    data.loaded = true;
    data.items.clear();
    data.error = reply.status == 200 ? answer["error"].str() : "Couldn't reach the backend.";
    data.repos = static_cast<int>(answer["repos"].integer());
    for (const json::Value& entry : answer["items"].items)
        data.items.push_back({entry["repo"].str(), entry["path"].str(), entry["title"].str(),
                              entry["author"].str(), entry["updated"].str(), entry["url"].str(),
                              entry["state"].str(), entry["branch"].str(),
                              static_cast<int>(entry["number"].integer()), entry["draft"].truth()});
}

}  // namespace app
