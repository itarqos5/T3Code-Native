// The usage page: what the agents have used, what that would cost at API prices, and what is left
// of each plan.

#include <algorithm>
#include <cmath>
#include <ctime>
#include <map>

#include "draw.h"

namespace ui {
namespace {

constexpr SkColor kSeries[kProviderCount] = {kClaudeOrange, 0xFF10A37F, 0xFF8B5CF6, 0xFF3B82F6};

// 1234567 -> "1,234,567"
std::string grouped(long long n) {
    std::string digits = std::to_string(n);
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(at, ",");
    return digits;
}

std::string money(double dollars) {
    const long long cents = std::llround(dollars * 100);
    const std::string rest = std::to_string(cents % 100);
    return "$" + grouped(cents / 100) + (rest.size() < 2 ? ".0" : ".") + rest;
}

std::string tokens(long long n) {
    if (n < 1000) return std::to_string(n);
    const char* units[] = {"K", "M", "B", "T"};
    double value = n / 1000.0;
    int unit = 0;
    while (value >= 999.5 && unit < 3) value /= 1000, ++unit;
    char text[16];
    std::snprintf(text, sizeof(text), value < 9.95 ? "%.2f%s" : value < 99.5 ? "%.1f%s" : "%.0f%s",
                  value, units[unit]);
    return text;
}

// Days counted from 1970, so that days can be stepped through.
int serial(int day) {
    std::tm parts{};
    parts.tm_year = day / 10000 - 1900, parts.tm_mon = day / 100 % 100 - 1, parts.tm_mday = day % 100;
    parts.tm_hour = 12;
    return static_cast<int>(_mkgmtime(&parts) / 86400);
}

std::string dateName(int since1970) {
    const std::time_t seconds = static_cast<std::time_t>(since1970) * 86400 + 43200;
    std::tm parts{};
    gmtime_s(&parts, &seconds);
    char text[16];
    std::strftime(text, sizeof(text), "%b ", &parts);
    return text + std::to_string(parts.tm_mday);
}

struct Total {
    int provider = 0;
    std::string model;
    long long requests = 0, input = 0, cacheRead = 0, cacheWrite = 0, output = 0;
    double cost = 0;
    bool priced = true;
    long long all() const { return input + cacheRead + cacheWrite + output; }
    void add(const UsageRow& row) {
        requests += row.requests, input += row.input, cacheRead += row.cacheRead;
        cacheWrite += row.cacheWrite, output += row.output, cost += row.cost;
        priced = priced && row.priced;
    }
};

bool wanted(const Model& model, int provider) {
    return model.usage.filter == 0 || model.usage.filter - 1 == provider;
}

void heading(View& view, float x, float y, const std::string& label) {
    text(view.canvas, label, x, y + 12, font(12, true), colors().muted);
}

void pill(View& view, float& x, float y, const std::string& label, Action action, int arg, bool on,
          const SkRect* clip) {
    const float width = textWidth(label, font(12.5f, true)) + 22;
    const SkRect r = SkRect::MakeXYWH(x, y, width, 28);
    const bool hot = view.hit(r, action, arg, true, clip);
    if (on) box(view.canvas, r, 7, colors().raised, colors().border);
    else if (hot) round(view.canvas, r, 7, view.hover(colors().raised));
    centered(view.canvas, label, r.centerX(), y + 18.5f, font(12.5f, true),
             on ? colors().text : colors().muted);
    x += width + 2;
}

// The question asked before anything is read.
void ask(View& view, float left, float width, float height) {
    SkCanvas& canvas = view.canvas;
    const float column = std::min(384.0f, width - left - 48);
    const float x = left + (width - left - column) / 2;
    float y = std::max(kCaptionHeight + 24, (height - 440) / 2);
    text(canvas, "Show agent usage?", x, y + 22, font(20, true), colors().text);
    text(canvas, "T3 Code Native reads these from each agent on this PC.", x, y + 48, font(13),
         colors().muted);
    text(canvas, "Pick which agents to allow.", x, y + 68, font(13), colors().muted);
    y += 90;
    const SkRect card = SkRect::MakeXYWH(x, y, column, 62.0f * static_cast<int>(kProviderCount));
    box(canvas, card, 12, colors().card, colors().border);
    for (int p = 0; p < kProviderCount; ++p, y += 62) {
        if (p) line(canvas, x + 1, y + 0.5f, x + column - 1, y + 0.5f);
        const bool on = view.model.usage.choosing & (1 << p);
        view.hit(SkRect::MakeXYWH(x, y, column, 62), Action::UsageSwitch, p);
        logo(canvas, static_cast<Provider>(p), x + 14, y + 22, 20,
             p == kClaude ? kClaudeOrange : colors().text);
        text(canvas, kProviderNames[p], x + 46, y + 27, font(14, true), colors().text);
        text(canvas, p == kOpenCode ? "Session history" : "Session history and plan limits", x + 46,
             y + 46, font(12), colors().muted);
        const SkRect r = SkRect::MakeXYWH(x + column - 44, y + 22, 30, 18);
        round(canvas, r, 9, on ? colors().accent : colors().raisedHover);
        canvas.drawCircle(r.left() + (on ? 21 : 9), r.centerY(), 7,
                          fill(on ? kWhite : colors().muted));
    }
    y += 20;
    view.button(SkRect::MakeXYWH(x + column - 68, y, 68, 34), "Allow", Action::UsageAllow, 1, true,
                view.model.usage.choosing != 0);
    view.button(SkRect::MakeXYWH(x + column - 176, y, 100, 34), "Don't allow", Action::UsageAllow, 0);
}

// Bars by day, each split by agent.
float chart(View& view, float x, float y, float column, const std::vector<const UsageRow*>& rows,
            int first, int last, bool cost) {
    SkCanvas& canvas = view.canvas;
    const int days = last - first + 1;
    const int step = (days + 59) / 60;  // Several days to a bar once there are many.
    const int bars = (days + step - 1) / step;
    std::vector<std::array<double, kProviderCount>> value(bars);
    bool shown[kProviderCount] = {};
    for (const UsageRow* row : rows) {
        const int day = serial(row->day);
        if (day < first || day > last) continue;
        value[(day - first) / step][row->provider] +=
            cost ? row->cost
                 : static_cast<double>(row->input + row->cacheRead + row->cacheWrite + row->output);
        shown[row->provider] = true;
    }
    double most = 0;
    for (const auto& bar : value) {
        double sum = 0;
        for (const double part : bar) sum += part;
        most = std::max(most, sum);
    }

    box(canvas, SkRect::MakeXYWH(x, y, column, 216), 12, colors().card, colors().border);
    const auto amount = [&](double v) { return cost ? money(v) : tokens(static_cast<long long>(v)); };
    textRight(canvas, amount(most), x + column - 16, y + 24, font(11), colors().dim);
    const float base = y + 164, tall = 128, room = column - 32;
    line(canvas, x + 16, base - tall - 0.5f, x + column - 16, base - tall - 0.5f);
    line(canvas, x + 16, base + 0.5f, x + column - 16, base + 0.5f);
    const float slot = room / bars, thick = std::min(28.0f, std::max(2.0f, slot - 3));
    for (int i = 0; i < bars && most > 0; ++i) {
        float top = base;
        const float left = x + 16 + slot * i + (slot - thick) / 2;
        for (int p = 0; p < kProviderCount; ++p) {
            if (value[i][p] <= 0) continue;
            const float part = static_cast<float>(value[i][p] / most) * tall;
            canvas.drawRect(SkRect::MakeLTRB(left, top - part, left + thick, top), fill(kSeries[p]));
            top -= part;
        }
    }
    text(canvas, dateName(first), x + 16, base + 18, font(11), colors().dim);
    textRight(canvas, dateName(last), x + column - 16, base + 18, font(11), colors().dim);

    float at = x + 16;
    for (int p = 0; p < kProviderCount; ++p) {
        if (!shown[p]) continue;
        round(canvas, SkRect::MakeXYWH(at, y + 194, 8, 8), 2, kSeries[p]);
        text(canvas, kProviderNames[p], at + 14, y + 202, font(12), colors().muted);
        at += 14 + textWidth(kProviderNames[p], font(12)) + 18;
    }
    return y + 216;
}

struct Column {
    const char* title;
    float width;
};

float table(View& view, float x, float y, float column, const std::vector<Total>& totals,
            const std::vector<Column>& columns, bool cost) {
    SkCanvas& canvas = view.canvas;
    box(canvas, SkRect::MakeXYWH(x, y, column, 36 + 40.0f * totals.size()), 12, colors().card,
        colors().border);
    float numbers = 0;
    for (const Column& each : columns) numbers += each.width;
    text(canvas, "Model", x + 16, y + 23, font(12, true), colors().muted);
    float right = x + column - 16 - numbers;
    for (const Column& each : columns)
        textRight(canvas, each.title, right += each.width, y + 23, font(12, true), colors().muted);
    y += 36;
    for (const Total& total : totals) {
        line(canvas, x + 1, y + 0.5f, x + column - 1, y + 0.5f);
        logo(canvas, static_cast<Provider>(total.provider), x + 16, y + 13, 14,
             total.provider == kClaude ? kClaudeOrange : colors().text);
        text(canvas, fit(total.model, font(13), column - numbers - 62), x + 40, y + 25, font(13),
             colors().text);
        std::vector<std::string> cells;
        if (cost)
            cells = {grouped(total.requests), tokens(total.all()),
                     total.cost > 0 || total.priced ? money(total.cost) : "No price"};
        else
            cells = {tokens(total.input), tokens(total.cacheRead), tokens(total.cacheWrite),
                     tokens(total.output)};
        right = x + column - 16 - numbers;
        for (size_t i = 0; i < columns.size(); ++i)
            textRight(canvas, cells[i], right += columns[i].width, y + 25, font(13),
                      cells[i] == "No price" ? colors().dim : colors().text);
        y += 40;
    }
    return y;
}

// The cost and token tabs. Returns where they end.
float history(View& view, float x, float y, float column, const SkRect& clip) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const UsageData& data = model.usage;
    const bool cost = data.tab == 0;

    float at = x;
    const char* ranges[] = {"Today", "7 days", "30 days", "All time"};
    for (int i = 0; i < 4; ++i) pill(view, at, y, ranges[i], Action::UsageRange, i, data.range == i, &clip);
    y += 48;

    const int last = data.today ? serial(data.today) : 0;
    int first = last - (data.range == 0 ? 0 : data.range == 1 ? 6 : 29);
    std::vector<const UsageRow*> rows;
    for (const UsageRow& row : data.rows)
        if (wanted(model, row.provider)) {
            if (data.range == 3) first = std::min(first, serial(row.day));
            rows.push_back(&row);
        }

    Total sum;
    std::map<std::pair<int, std::string>, Total> byModel;
    long long unpriced = 0;
    for (const UsageRow* row : rows) {
        const int day = serial(row->day);
        if (data.range != 3 && (day < first || day > last)) continue;
        sum.add(*row);
        Total& one = byModel[{row->provider, row->model}];
        one.provider = row->provider, one.model = row->model;
        one.add(*row);
        if (!row->priced) unpriced += row->input + row->cacheRead + row->cacheWrite + row->output;
    }
    if (byModel.empty()) {
        centered(canvas, "Nothing used in this time", x + column / 2, y + 80, font(16, true), colors().text);
        centered(canvas, "Try a longer range or another provider.", x + column / 2, y + 104, font(13),
                 colors().muted);
        return y + 130;
    }

    heading(view, x, y, cost ? "At API list prices" : "Tokens");
    const std::string big = cost ? money(sum.cost) : tokens(sum.all());
    text(canvas, big, x, y + 54, font(36, true), colors().text);
    text(canvas, grouped(sum.requests) + " requests \xC2\xB7 " +
                     (cost ? tokens(sum.all()) + " tokens" : grouped(sum.all()) + " tokens in all"),
         x, y + 78, font(13), colors().muted);
    y += 96;

    if (!cost) {
        const std::pair<const char*, long long> parts[] = {{"Input", sum.input},
                                                           {"Cache read", sum.cacheRead},
                                                           {"Cache write", sum.cacheWrite},
                                                           {"Output", sum.output}};
        const float each = (column - 36) / 4;
        for (int i = 0; i < 4; ++i) {
            const SkRect r = SkRect::MakeXYWH(x + i * (each + 12), y, each, 68);
            box(canvas, r, 12, colors().card, colors().border);
            heading(view, r.left() + 14, y + 10, parts[i].first);
            text(canvas, tokens(parts[i].second), r.left() + 14, y + 52, font(20, true), colors().text);
        }
        y += 84;
    }

    if (data.range != 0) y = chart(view, x, y, column, rows, first, last, cost) + 16;

    std::vector<Total> totals;
    for (auto& [key, total] : byModel)
        if (total.all() > 0) totals.push_back(total);
    std::sort(totals.begin(), totals.end(), [cost](const Total& a, const Total& b) {
        return cost && a.cost != b.cost ? a.cost > b.cost : a.all() > b.all();
    });
    const float wide = std::clamp((column - 200) / 4, 64.0f, 96.0f);
    y = table(view, x, y, column, totals,
              cost ? std::vector<Column>{{"Requests", 84}, {"Tokens", 84}, {"Cost", 108}}
                   : std::vector<Column>{{"Input", wide}, {"Cache read", wide}, {"Cache write", wide}, {"Output", wide}},
              cost);

    if (cost) {
        text(canvas, fit("What this would have cost without a plan, at list prices on " + data.asOf + ".",
                         font(12), column),
             x, y + 24, font(12), colors().dim);
        y += 30;
        if (unpriced > 0) {
            text(canvas, fit(tokens(unpriced) + " tokens are on models with no public price and are not in the total.",
                             font(12), column),
                 x, y + 14, font(12), colors().dim);
            y += 20;
        }
    }
    return y;
}

std::string resetText(const UsageWindow& w) {
    if (!w.resetsAt) {
        std::string s = w.resets;
        if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
        return s;
    }
    const long long minutes = (w.resetsAt / 1000 - static_cast<long long>(std::time(nullptr))) / 60;
    if (minutes <= 0) return "Has reset since this was saved";
    if (minutes >= 1440) return "Resets in " + std::to_string(minutes / 1440) + "d " + std::to_string(minutes % 1440 / 60) + "h";
    if (minutes >= 60) return "Resets in " + std::to_string(minutes / 60) + "h " + std::to_string(minutes % 60) + "m";
    return "Resets in " + std::to_string(minutes) + "m";
}

float limits(View& view, float x, float y, float column) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    for (const UsageLimit& limit : model.usage.limits) {
        if (!wanted(model, limit.provider)) continue;
        const float tall = 52 + 54.0f * limit.windows.size() + (limit.note.empty() ? 0 : 28);
        box(canvas, SkRect::MakeXYWH(x, y, column, tall), 12, colors().card, colors().border);
        logo(canvas, static_cast<Provider>(limit.provider), x + 16, y + 18, 18,
             limit.provider == kClaude ? kClaudeOrange : colors().text);
        text(canvas, kProviderNames[limit.provider], x + 44, y + 32, font(14, true), colors().text);
        float row = y + 52;
        if (!limit.note.empty()) {
            text(canvas, fit(limit.note, font(12.5f), column - 32), x + 16, row + 8, font(12.5f),
                 colors().warning);
            row += 28;
        }
        for (const UsageWindow& w : limit.windows) {
            const bool stale = w.resetsAt && w.resetsAt / 1000 <= static_cast<long long>(std::time(nullptr)) && w.used > 0;
            const float used = static_cast<float>(std::clamp(w.used, 0.0, 100.0));
            text(canvas, w.name, x + 16, row + 12, font(13), colors().text);
            textRight(canvas, std::to_string(static_cast<int>(std::lround(used))) + "% used",
                      x + column - 16, row + 12, font(13, true), stale ? colors().dim : colors().text);
            const SkRect bar = SkRect::MakeXYWH(x + 16, row + 22, column - 32, 6);
            round(canvas, bar, 3, colors().raisedHover);
            if (used > 0)
                round(canvas, SkRect::MakeXYWH(bar.left(), bar.top(), std::max(6.0f, bar.width() * used / 100), 6), 3,
                      stale ? colors().dim
                      : used >= 90 ? colors().error
                      : used >= 70 ? colors().warning
                                   : colors().accent);
            text(canvas, resetText(w), x + 16, row + 44, font(11.5f), colors().muted);
            row += 54;
        }
        y += tall + 12;
    }
    if (wanted(model, kOpenCode) && (model.usageAllowed & (1 << kOpenCode))) {
        text(canvas, "OpenCode doesn't report a plan limit, so only its history is counted.", x, y + 14,
             font(12), colors().dim);
        y += 24;
    }
    return y;
}

}  // namespace

void usageHeader(View& view, float x, float end) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    view.iconButton(end - 40, 12, kCross, Action::UsageClose);
    if (model.usageAllowed <= 0) {
        text(canvas, "Usage", x, 31, font(14, true), colors().text);
        return;
    }
    view.iconButton(end - 74, 12, kRefresh, Action::UsageRefresh);
    const char* tabs[] = {"Cost", "Tokens", "Limits"};
    float at = end - 84;
    for (const char* tab : tabs) at -= textWidth(tab, font(12.5f, true)) + 24;
    float tab = at;
    for (int i = 0; i < 3; ++i) pill(view, tab, 12, tabs[i], Action::UsageTab, i, model.usage.tab == i, nullptr);

    const float slash = x + textWidth("Usage", font(14, true)) + 12;
    float left = slash + 18;
    if (left + 156 + 8 > at) {
        left = x;  // A small window: the dropdown says enough by itself.
    } else {
        text(canvas, "Usage", x, 31, font(14, true), colors().text);
        text(canvas, "/", slash, 31, font(14), colors().dim);
    }
    const std::string chosen = model.usage.filter ? kProviderNames[model.usage.filter - 1] : "All providers";
    view.dropdown(SkRect::MakeXYWH(left, 11, std::min(156.0f, at - 8 - left), 30), chosen, Menu::UsageProvider);
}

void drawUsage(View& view, float left, float width, float height) {
    SkCanvas& canvas = view.canvas;
    const Model& model = view.model;
    const UsageData& data = model.usage;
    line(canvas, left, kCaptionHeight + 0.5f, width, kCaptionHeight + 0.5f);
    if (model.usageAllowed < 0) return ask(view, left, width, height);

    const float column = std::min(760.0f, width - left - 48);
    const float x = left + (width - left - column) / 2;
    const float middle = height * 0.42f;
    const auto empty = [&](const char* headline, const char* detail) {
        icon(canvas, kChart, x + column / 2 - 14, middle - 56, 28, colors().muted);
        centered(canvas, headline, x + column / 2, middle, font(16, true), colors().text);
        centered(canvas, detail, x + column / 2, middle + 24, font(13), colors().muted);
    };
    if (model.usageAllowed == 0) {
        empty("Usage is off", "No agent's history or limits are read.");
        view.button(SkRect::MakeXYWH(x + column / 2 - 70, middle + 44, 140, 34), "Choose agents",
                    Action::UsageAllow, 2);
        return;
    }
    const bool onLimits = data.tab == 2;
    if (!data.error.empty() && (onLimits ? data.limits.empty() : data.rows.empty()))
        return empty("Couldn't read your usage", data.error.c_str());
    if (onLimits && !data.limitsLoaded)
        return empty("Asking your agents\xE2\x80\xA6", "Each one's own program reports what is left.");
    if (!onLimits && !data.loaded)
        return empty("Reading your history\xE2\x80\xA6", "The first time can take half a minute.");

    const SkRect clip = SkRect::MakeLTRB(left, kCaptionHeight + 1, width, height);
    canvas.save();
    canvas.clipRect(clip);
    const float top = kCaptionHeight + 20;
    const float start = top - model.pageScroll;
    float y = onLimits ? limits(view, x, start, column) : history(view, x, start, column, clip);
    text(canvas, "Change which agents are read", x, y + 34, font(12), colors().link);
    view.hit(SkRect::MakeXYWH(x, y + 20, textWidth("Change which agents are read", font(12)), 22),
             Action::UsageAllow, 2, true, &clip);
    y += 46;
    view.frame.contentMax = std::max(0.0f, y - start - (height - top) + 16);
    canvas.restore();
}

}  // namespace ui
