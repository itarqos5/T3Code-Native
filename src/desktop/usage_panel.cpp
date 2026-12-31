// What the usage page does.

#include "app.h"

namespace app {
namespace {

using ui::kProviderIds;
using ui::providerOf;

// The agents the user allowed, as the backend takes them.
std::string request() {
    json::Value list = json::Value::array();
    for (int p = 0; p < ui::kProviderCount; ++p)
        if (state.model.usageAllowed & (1 << p)) list.add(kProviderIds[p]);
    json::Value body = json::Value::object();
    body.set("providers", std::move(list));
    return json::dump(body);
}

std::string allowed() { return std::to_string(state.model.usageAllowed); }

// Reads what the shown tab needs. Limits are asked of each tool's program, so only when looked at.
void load(HWND window, bool again) {
    ui::Model& model = state.model;
    ui::UsageData& data = model.usage;
    if (model.usageAllowed <= 0) return;
    if (data.tab == 2) {
        if (data.limitsLoading || (data.limitsLoaded && !again)) return;
        data.limitsLoading = true;
        fetch(window, Kind::UsageLimits, L"POST", L"/usage/limits", request(), allowed());
    } else {
        if (data.loading || (data.loaded && !again)) return;
        data.loading = true;
        fetch(window, Kind::Usage, L"POST", L"/usage", request(), allowed());
    }
}

}  // namespace

void usageAction(HWND window, ui::Action action, int arg) {
    ui::Model& model = state.model;
    ui::UsageData& data = model.usage;
    switch (action) {
        case ui::Action::OpenUsage:
            model.connect = false;
            model.hub = ui::Hub::Usage;
            model.pageScroll = model.motion.pageScroll = 0;
            load(window, true);
            break;
        case ui::Action::UsageTab:
            data.tab = arg;
            model.pageScroll = 0;
            load(window, false);
            break;
        case ui::Action::UsageRange:
            data.range = arg;
            model.pageScroll = 0;
            break;
        case ui::Action::UsageRefresh: load(window, true); break;
        case ui::Action::UsageClose: model.hub = ui::Hub::None; break;
        case ui::Action::UsageSwitch: data.choosing ^= 1 << arg; break;
        case ui::Action::UsageAllow: {
            // 1 allows what is switched on, 0 allows nothing, 2 asks again.
            const int tab = data.tab;
            if (arg == 2) data.choosing = model.usageAllowed > 0 ? model.usageAllowed : 15;
            model.usageAllowed = arg == 1 ? data.choosing : arg == 0 ? 0 : -1;
            const int choosing = data.choosing;
            data = {};
            data.tab = tab;
            data.choosing = choosing;
            load(window, true);
            break;
        }
        default: break;
    }
}

void onUsageReply(HWND, const Reply& reply) {
    ui::UsageData& data = state.model.usage;
    if (reply.tag != allowed()) return;  // The choice of agents changed while this was read.
    const json::Value answer = json::parse(reply.body);
    data.error = reply.status == 200 ? "" : "Couldn't reach the backend.";
    if (reply.kind == Kind::UsageLimits) {
        data.limitsLoading = false;
        data.limitsLoaded = true;
        if (reply.status != 200) return;
        data.limits.clear();
        for (const json::Value& entry : answer["providers"].items) {
            ui::UsageLimit limit;
            limit.provider = providerOf(entry["provider"].str());
            limit.note = entry["note"].str();
            for (const json::Value& w : entry["windows"].items)
                limit.windows.push_back({w["name"].str(), w["used"].number, w["resets"].str(),
                                         w["resetsAt"].integer()});
            data.limits.push_back(std::move(limit));
        }
        return;
    }
    data.loading = false;
    data.loaded = true;
    if (reply.status != 200) return;
    data.rows.clear();
    data.asOf = answer["asOf"].str();
    data.today = static_cast<int>(answer["today"].integer());
    for (const json::Value& row : answer["rows"].items)
        data.rows.push_back({static_cast<int>(row["day"].integer()), providerOf(row["provider"].str()),
                             row["model"].str(), row["requests"].integer(), row["input"].integer(),
                             row["cacheRead"].integer(), row["cacheWrite"].integer(),
                             row["output"].integer(), row["cost"].number, row["priced"].truth()});
}

}  // namespace app
