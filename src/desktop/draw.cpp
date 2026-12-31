#include "draw.h"
#include "include/core/SkSurface.h"
#include "include/core/SkImage.h"
#include <algorithm>
#include <map>
#include <fstream>
#include <filesystem>

#include <windows.h>

#include "include/core/SkData.h"
#include "include/core/SkFontArguments.h"

#include <cctype>
#include <vector>

#include "include/core/SkFontMgr.h"
#include "include/core/SkRRect.h"
#include "include/core/SkTypeface.h"
#include "include/ports/SkTypeface_win.h"
#include "include/utils/SkParsePath.h"
#include "logos.h"

namespace ui {
namespace {

// The plain dark scheme is sampled from T3 Code; the themes tint it.
constexpr Palette kDark = {true,       false,      0xFF000000, 0xFF030303, 0xFF0E0E0E,
                           0xFF1F1F1F, 0xFF181818, 0xFF222222, 0xFFF5F5F5, 0xFF9A9A9A,
                           0xFF6E6E6E, 0xFF346BF1, 0xFF4A7DF7, 0xFF34D399, 0xFFF59E0B,
                           0xFFF87171, 0xFF38BDF8};
constexpr Palette kLight = {false,      false,      0xFFFFFFFF, 0xFFF7F7F8, 0xFFF9F9FA,
                            0xFFE4E4E7, 0xFFEEEEF0, 0xFFE4E4E8, 0xFF18181B, 0xFF5F5F68,
                            0xFF8A8A93, 0xFF2F5FE0, 0xFF2450C8, 0xFF059669, 0xFFB45309,
                            0xFFDC2626, 0xFF0369A1};
// Midnight sky, pine and holly red; or fresh snow.
constexpr Palette kWinterNight = {true,       true,       0xFF0A1422, 0xFF0C1F1A, 0xFF112036,
                                  0xFF27405C, 0xFF182C47, 0xFF21395A, 0xFFF3F7FB, 0xFFA7B9CE,
                                  0xFF758AA3, 0xFFC9303C, 0xFFE04450, 0xFF4ADE80, 0xFFF5C451,
                                  0xFFFF8A8A, 0xFF7DD3FC};
constexpr Palette kSnowDay = {false,      true,       0xFFF6FAFE, 0xFFE9F3EE, 0xFFFFFFFF,
                              0xFFCFDDEA, 0xFFE6EEF7, 0xFFD8E5F2, 0xFF13233A, 0xFF4B5F7A,
                              0xFF7C8DA5, 0xFFB92531, 0xFF9C1C27, 0xFF15803D, 0xFFA16207,
                              0xFFC81E1E, 0xFF0369A1};

struct Look {
    const char* name;
    SkColor tint;          // Washes over the neutral surfaces.
    SkColor accent, hover;
};
constexpr Look kLooks[kThemes] = {
    {"T3 Code", 0, 0xFF346BF1, 0xFF4A7DF7},
    {"T3 Chat", 0xFFDB2777, 0xFFDB2777, 0xFFEC4899},
    {"Grove", 0xFF22C55E, 0xFF15803D, 0xFF16A34A},
    {"Ocean", 0xFF06B6D4, 0xFF0E7490, 0xFF0891B2},
    {"Ember", 0xFFF97316, 0xFFC2410C, 0xFFEA580C},
    {"Iris", 0xFF8B5CF6, 0xFF7C3AED, 0xFF8B5CF6},
    {"Christmas", 0, 0xFFC9303C, 0xFFE04450},
};
Palette palette = kDark;

SkColor mix(SkColor a, SkColor b, float amount) {
    const auto part = [amount](U8CPU from, U8CPU to) {
        return static_cast<U8CPU>(from + (static_cast<float>(to) - from) * amount);
    };
    return SkColorSetARGB(0xFF, part(SkColorGetR(a), SkColorGetR(b)),
                          part(SkColorGetG(a), SkColorGetG(b)),
                          part(SkColorGetB(a), SkColorGetB(b)));
}

const sk_sp<SkFontMgr>& fontManager() {
    static const sk_sp<SkFontMgr> manager = SkFontMgr_New_DirectWrite();
    return manager;
}

// The bundled Inter at one weight; Segoe UI if it can't be loaded.
sk_sp<SkTypeface> inter(float weight) {
    const HRSRC found = FindResourceW(nullptr, MAKEINTRESOURCEW(2), MAKEINTRESOURCEW(10));
    const HGLOBAL loaded = found ? LoadResource(nullptr, found) : nullptr;
    if (loaded) {
        auto data = SkData::MakeWithoutCopy(LockResource(loaded), SizeofResource(nullptr, found));
        if (auto base = fontManager()->makeFromData(std::move(data))) {
            const SkFontArguments::VariationPosition::Coordinate axes[] = {
                {SkSetFourByteTag('w', 'g', 'h', 't'), weight},
                {SkSetFourByteTag('o', 'p', 's', 'z'), 14}};
            SkFontArguments arguments;
            arguments.setVariationDesignPosition({axes, 2});
            if (auto face = base->makeClone(arguments)) return face;
            return base;
        }
    }
    return fontManager()->matchFamilyStyle("Segoe UI", SkFontStyle::Normal());
}

sk_sp<SkTypeface> typeface(bool bold) {
    static const sk_sp<SkTypeface> regular = inter(400);
    static const sk_sp<SkTypeface> semibold = inter(600);
    return bold ? semibold : regular;
}

SkFont make(sk_sp<SkTypeface> face, float size) {
    SkFont f(std::move(face), size);
    f.setEdging(SkFont::Edging::kAntiAlias);
    f.setSubpixel(true);
    return f;
}

constexpr const char* kIconData[] = {
    "M5 3H19A2 2 0 0 1 21 5V19A2 2 0 0 1 19 21H5A2 2 0 0 1 3 19V5A2 2 0 0 1 5 3ZM9 3V21",
    "M11 4A7 7 0 1 0 11 18A7 7 0 1 0 11 4M20 20L16 16",
    "M3 7A2 2 0 0 1 5 5H9L11 7H19A2 2 0 0 1 21 9V17A2 2 0 0 1 19 19H5A2 2 0 0 1 3 17ZM12 10V16M9 13H15",
    "M12 5V19M5 12H19",
    "M3 7A2 2 0 0 1 5 5H9L11 7H19A2 2 0 0 1 21 9V17A2 2 0 0 1 19 19H5A2 2 0 0 1 3 17Z",
    "M6 3V15M18 9A3 3 0 1 0 18 3A3 3 0 1 0 18 9M6 21A3 3 0 1 0 6 15A3 3 0 1 0 6 21M18 9A9 9 0 0 1 9 18",
    "M10 2H14L14.6 5L17 6.2L19.8 4.8L21.8 8.2L19.5 10.2V13.8L21.8 15.8L19.8 19.2L17 17.8L14.6 19L14 22H10L9.4 19L7 17.8L4.2 19.2L2.2 15.8L4.5 13.8V10.2L2.2 8.2L4.2 4.8L7 6.2L9.4 5ZM12 9A3 3 0 1 0 12 15A3 3 0 1 0 12 9",
    "M12 8A4 4 0 1 0 12 16A4 4 0 1 0 12 8M12 2V4M12 20V22M2 12H4M20 12H22M5 5L6.5 6.5M17.5 17.5L19 19M19 5L17.5 6.5M6.5 17.5L5 19",
    "M20 14.5A8.5 8.5 0 1 1 9.5 4A7 7 0 0 0 20 14.5Z",
    "M5 3H19A2 2 0 0 1 21 5V19A2 2 0 0 1 19 21H5A2 2 0 0 1 3 19V5A2 2 0 0 1 5 3ZM15 3V21",
    "M5 12L10 17L19 7",
    "M6 6L18 18M18 6L6 18",
    "M5 7L10 12L5 17M12 18H19",
    "M10 9H19A1 1 0 0 1 20 10V19A1 1 0 0 1 19 20H10A1 1 0 0 1 9 19V10A1 1 0 0 1 10 9ZM5 15H4V4H15V5",
    "M4 7H20M9 7V4H15V7M6 7L7 20H17L18 7",
    "M4 7H11M17 7H20M4 17H7M13 17H20M14 4A3 3 0 1 0 14 10A3 3 0 1 0 14 4M10 14A3 3 0 1 0 10 20A3 3 0 1 0 10 14",
    "M12 3A9 9 0 1 0 12 21C14 21 13 17 15 16C17 15 21 17 21 12A9 9 0 0 0 12 3ZM7.5 11V11.1M11 7.5V7.6M15.5 9V9.1",
    "M5 8H19V20H5ZM12 8V4M9 13V15M15 13V15M2 14H5M19 14H22",
    "M5 3H19A2 2 0 0 1 21 5V19A2 2 0 0 1 19 21H5A2 2 0 0 1 3 19V5A2 2 0 0 1 5 3ZM3 9H21M9 9V21",
    "M5 4H19A2 2 0 0 1 21 6V15A2 2 0 0 1 19 17H9L4 21V17A2 2 0 0 1 3 15V6A2 2 0 0 1 5 4ZM8 9H16M8 13H13",
    "M4 6H20A1 1 0 0 1 21 7V17A1 1 0 0 1 20 18H4A1 1 0 0 1 3 17V7A1 1 0 0 1 4 6ZM7 10V10.1M12 10V10.1M17 10V10.1M8 14H16",
    "M4 4H15A1 1 0 0 1 16 5V12A1 1 0 0 1 15 13H8L4 16V5A1 1 0 0 1 5 4M19 9H20V20L17 17H10V16",
    "M7 4V20M7 9C7 13 17 11 17 15V20M17 4V9",
    "M4 4H20V8H4ZM5 8V20H19V8M10 12H14",
    "M3 12H7L10 5L14 19L17 12H21",
    "M12 3A9 9 0 1 0 12 21A9 9 0 1 0 12 3M12 11V16M12 8V8.1",
    "M11 4H5A2 2 0 0 0 3 6V19A2 2 0 0 0 5 21H18A2 2 0 0 0 20 19V13M18.4 2.6A2 2 0 0 1 21.4 5.6L12 15L8 16L9 12Z",
    "M12 19V5M6 11L12 5L18 11",
    "M8 8H16V16H8Z",
    "M6 9L12 15L18 9",
    "M20 11L12.5 18.5A5 5 0 0 1 5.5 11.5L13.5 3.5A3.3 3.3 0 0 1 18.2 8.2L10.4 16A1.7 1.7 0 0 1 8 13.6L15 6.6",
    "M12 3A3 3 0 0 0 9 6V11A3 3 0 0 0 15 11V6A3 3 0 0 0 12 3ZM5 11A7 7 0 0 0 19 11M12 18V21",
    "M12 3L20 6V11C20 16 16.5 19.5 12 21C7.5 19.5 4 16 4 11V6Z",
    "M4 6H20M7 12H17M10 18H14",
    "M5 4H19A2 2 0 0 1 21 6V15A2 2 0 0 1 19 17H5A2 2 0 0 1 3 15V6A2 2 0 0 1 5 4ZM8 21H16M12 17V21",
    "M6 3H15L19 7V21H6ZM9 10H15M12 7V13M9 17H15",
    "M4 12A8 8 0 1 0 7 6M4 4V9H9",
};

}  // namespace

std::pair<std::string, std::vector<std::string>> splitAttachments(const std::string& message) {
    std::pair<std::string, std::vector<std::string>> out{message, {}};
    const size_t at = message.rfind(kAttached);
    if (at == std::string::npos) return out;
    std::vector<std::string> files;
    size_t start = at + kAttached.size();
    while (start < message.size()) {
        size_t end = message.find('\n', start);
        if (end == std::string::npos) end = message.size();
        std::string path = message.substr(start, end - start);
        std::erase(path, '\r');
        start = end + 1;
        // Only the app's own copies, so ordinary text is never taken for a file.
        if (path.find("\\attachments\\") == std::string::npos) return out;
        files.push_back(std::move(path));
    }
    return {message.substr(0, at), std::move(files)};
}

bool isImage(const std::string& path) {
    std::string ending = path.substr(path.find_last_of('.') + 1);
    for (char& c : ending) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ending == "png" || ending == "jpg" || ending == "jpeg" || ending == "gif" ||
           ending == "webp" || ending == "bmp";
}

sk_sp<SkImage> thumbnail(const std::string& path) {
    static std::map<std::string, sk_sp<SkImage>> cache;
    const auto known = cache.find(path);
    if (known != cache.end()) return known->second;
    if (cache.size() > 40) cache.clear();  // Keeps memory small in long conversations.
    sk_sp<SkImage>& slot = cache[path];
    std::ifstream file(std::filesystem::path(std::u8string(path.begin(), path.end())),
                       std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(file), {}};
    const auto full =
        SkImages::DeferredFromEncodedData(SkData::MakeWithCopy(bytes.data(), bytes.size()));
    if (!full) return nullptr;
    const float scale = std::min(1.0f, 420.0f / std::max(full->width(), full->height()));
    const int w = std::max(1, static_cast<int>(full->width() * scale));
    const int h = std::max(1, static_cast<int>(full->height() * scale));
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(w, h));
    if (!surface) return nullptr;
    surface->getCanvas()->drawImageRect(full, SkRect::MakeIWH(w, h),
                                        SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
    return slot = surface->makeImageSnapshot();
}

void attachment(SkCanvas& canvas, const std::string& path, const SkRect& r) {
    if (const sk_sp<SkImage> image = isImage(path) ? thumbnail(path) : nullptr) {
        const float scale = std::max(r.width() / image->width(), r.height() / image->height());
        const float w = r.width() / scale, h = r.height() / scale;
        const SkRect part = SkRect::MakeXYWH((image->width() - w) / 2, (image->height() - h) / 2, w, h);
        canvas.save();
        canvas.clipRRect(SkRRect::MakeRectXY(r, 10, 10), true);
        canvas.drawImageRect(image, part, r, SkSamplingOptions(SkFilterMode::kLinear), nullptr,
                             SkCanvas::kStrict_SrcRectConstraint);
        canvas.restore();
        canvas.drawRoundRect(r, 10, 10, stroke(colors().border, 1));
        return;
    }
    box(canvas, r, 10, colors().raised, colors().border);
    icon(canvas, kCopy, r.left() + 10, r.centerY() - 8, 16, colors().muted);
    const SkFont f = font(12);
    text(canvas, fit(path.substr(path.find_last_of('\\') + 1), f, r.width() - 40), r.left() + 32,
         r.centerY() + 4.5f, f, colors().text);
}

const Palette& colors() { return palette; }

void setLook(bool dark, int theme) {
    if (theme == kChristmas) {
        palette = dark ? kWinterNight : kSnowDay;
        return;
    }
    palette = dark ? kDark : kLight;
    if (theme <= 0 || theme >= kThemes) return;
    const Look& look = kLooks[theme];
    palette.accent = look.accent;
    palette.accentHover = look.hover;
    const float amount = dark ? 0.07f : 0.05f;
    for (SkColor* surface : {&palette.background, &palette.sidebar, &palette.card, &palette.border,
                             &palette.raised, &palette.raisedHover})
        *surface = mix(*surface, look.tint, amount);
}

const char* themeName(int theme) { return kLooks[theme].name; }

void themeSwatch(int theme, bool dark, SkColor& base, SkColor& above, SkColor& below) {
    // Sampled from T3 Code's theme circles: a base, a color top right and one bottom left.
    constexpr SkColor kPale[kThemes][3] = {
        {0xFFF7F6FA, 0xFFF4F3F8, 0xFFB9B2F2}, {0xFFF6D6E6, 0xFFE0408A, 0xFFF9E3EE},
        {0xFFEFE9DA, 0xFF3F8F6A, 0xFFD9BC91}, {0xFFD5E4E4, 0xFF3A7FB5, 0xFF9CC7C2},
        {0xFFF0DCD6, 0xFFB56642, 0xFFDFB0B0}, {0xFFE9E2F0, 0xFF7A63C0, 0xFFDBA8D0},
        {0xFFF7FAFD, 0xFFD04550, 0xFF5AA876}};
    constexpr SkColor kDeep[kThemes][3] = {
        {0xFF17161C, 0xFF34406A, 0xFF1B1A20}, {0xFF4A0F2E, 0xFF3A1430, 0xFFA30D55},
        {0xFF1F3A2A, 0xFF6B5730, 0xFF5CC48C}, {0xFF152A38, 0xFF2F6368, 0xFF5E9ED6},
        {0xFF2E1A18, 0xFF6E3F38, 0xFFE09258}, {0xFF2A1C38, 0xFF6C3F63, 0xFF9276E0},
        {0xFF10241C, 0xFF9B1C28, 0xFF23794A}};
    const SkColor* set = dark ? kDeep[theme] : kPale[theme];
    base = set[0];
    above = set[1];
    below = set[2];
}

SkFont font(float size, bool bold) { return make(typeface(bold), size); }

SkFont monoFont(float size) {
    static const sk_sp<SkTypeface> face =
        fontManager()->matchFamilyStyle("Consolas", SkFontStyle::Normal());
    return make(face, size);
}

SkPaint fill(SkColor color) {
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color);
    return paint;
}

SkPaint stroke(SkColor color, float width) {
    SkPaint paint = fill(color);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(width);
    return paint;
}

float textWidth(const std::string& s, const SkFont& f) {
    return f.measureText(s.data(), s.size(), SkTextEncoding::kUTF8);
}

void text(SkCanvas& canvas, const std::string& s, float x, float baseline, const SkFont& f,
          SkColor color) {
    canvas.drawSimpleText(s.data(), s.size(), SkTextEncoding::kUTF8, x, baseline, f, fill(color));
}

void centered(SkCanvas& canvas, const std::string& s, float cx, float baseline, const SkFont& f,
              SkColor color) {
    text(canvas, s, cx - textWidth(s, f) / 2, baseline, f, color);
}

void textRight(SkCanvas& canvas, const std::string& s, float right, float baseline,
               const SkFont& f, SkColor color) {
    text(canvas, s, right - textWidth(s, f), baseline, f, color);
}

std::string fit(std::string s, const SkFont& f, float width) {
    if (textWidth(s, f) <= width) return s;
    const std::string dots = "\xE2\x80\xA6";
    const auto cut = [&s](size_t length) {
        while (length > 0 && (s[length] & 0xC0) == 0x80) --length;  // Whole UTF-8 characters.
        return s.substr(0, length);
    };
    size_t low = 0, high = s.size();
    while (low < high) {  // Longest beginning that still fits.
        const size_t middle = (low + high + 1) / 2;
        if (textWidth(cut(middle) + dots, f) <= width) low = middle;
        else high = middle - 1;
    }
    return cut(low) + dots;
}

void round(SkCanvas& canvas, const SkRect& r, float radius, SkColor color) {
    canvas.drawRRect(SkRRect::MakeRectXY(r, radius, radius), fill(color));
}

void box(SkCanvas& canvas, const SkRect& r, float radius, SkColor background, SkColor border) {
    round(canvas, r, radius, background);
    canvas.drawRRect(SkRRect::MakeRectXY(r.makeInset(0.5f, 0.5f), radius, radius), stroke(border));
}

void line(SkCanvas& canvas, float x0, float y0, float x1, float y1) {
    canvas.drawLine(x0, y0, x1, y1, stroke(colors().border));
}

void logo(SkCanvas& canvas, Provider provider, float x, float y, float size, SkColor color) {
    static const auto parse = [](const char* data) {
        SkPath path;
        SkParsePath::FromSVGString(data, &path);
        path.setFillType(SkPathFillType::kEvenOdd);
        return path;
    };
    static const SkPath paths[] = {parse(kClaudePath), parse(kOpenAiPath)};
    canvas.save();
    canvas.translate(x, y);
    canvas.scale(size / 24, size / 24);
    canvas.drawPath(paths[provider], fill(color));
    canvas.restore();
}

float easeOut(float t) {
    const float left = 1 - t;
    return 1 - left * left * left;
}

SkColor faded(SkColor color, float alpha) {
    return SkColorSetA(color, static_cast<U8CPU>(SkColorGetA(color) * alpha));
}

void badge(SkCanvas& canvas, const std::string& name, float x, float y) {
    constexpr SkColor kHues[] = {0xFF14B8A6, 0xFF8B5CF6, 0xFF22C55E, 0xFFF59E0B,
                                 0xFF3B82F6, 0xFFEC4899, 0xFFEF4444, 0xFF06B6D4};
    unsigned hash = 0;
    std::string initials;
    for (const char c : name) {
        hash = hash * 31 + static_cast<unsigned char>(c);
        if (initials.size() < 2 && std::isalnum(static_cast<unsigned char>(c)))
            initials += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    const SkColor hue = kHues[hash % std::size(kHues)];
    round(canvas, SkRect::MakeXYWH(x, y, 18, 18), 5, SkColorSetA(hue, 0x30));
    centered(canvas, initials, x + 9, y + 12.5f, font(9, true), hue);
}

void icon(SkCanvas& canvas, Icon which, float x, float y, float size, SkColor color) {
    static const std::vector<SkPath> paths = [] {
        std::vector<SkPath> result;
        for (const char* data : kIconData) {
            SkPath path;
            SkParsePath::FromSVGString(data, &path);
            result.push_back(path);
        }
        return result;
    }();
    SkPaint paint = stroke(color, 1.8f);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeJoin(SkPaint::kRound_Join);
    canvas.save();
    canvas.translate(x, y);
    canvas.scale(size / 24, size / 24);
    canvas.drawPath(paths[which], paint);
    canvas.restore();
}

bool View::hit(const SkRect& r, Action action, int arg, bool enabled, const SkRect* clip) {
    SkRect bounds = r;
    if (clip && !bounds.intersect(*clip)) return false;
    const int index = static_cast<int>(frame.hits.size());
    frame.hits.push_back({bounds, action, arg, enabled});
    return enabled && index == hovered;
}

void View::button(const SkRect& r, const std::string& label, Action action, int arg, bool primary,
                  bool enabled) {
    const bool hot = hit(r, action, arg, enabled);
    const SkColor background = primary ? colors().accent : colors().raised;
    canvas.saveLayerAlphaf(nullptr, enabled ? 1.0f : 0.45f);
    box(canvas, r, 9, background, primary ? background : colors().border);
    if (hot) round(canvas, r, 9, hover(primary ? colors().accentHover : colors().raisedHover));
    centered(canvas, label, r.centerX(), r.centerY() + 5, font(13.5f, true),
             primary ? kWhite : colors().text);
    canvas.restore();
}

void View::iconButton(float x, float y, Icon which, Action action, bool on) {
    const SkRect r = SkRect::MakeXYWH(x, y, 28, 28);
    const bool hot = hit(r, action);
    if (on) round(canvas, r, 7, colors().raised);
    if (hot) round(canvas, r, 7, hover(colors().raisedHover));
    icon(canvas, which, x + 6, y + 6, 16, hot || on ? colors().text : colors().muted);
}

void View::dropdown(const SkRect& r, const std::string& label, Menu menu, const SkRect* clip) {
    const bool open = model.menu == menu;
    const bool hot = hit(r, Action::OpenMenu, static_cast<int>(menu), true, clip);
    box(canvas, r, 8, colors().card, open ? colors().accent : colors().border);
    if (hot) round(canvas, r, 8, hover(SkColorSetA(colors().raisedHover, 0x90)));
    text(canvas, fit(label, font(13, true), r.width() - 34), r.left() + 11, r.centerY() + 4.5f,
         font(13, true), colors().text);
    icon(canvas, kChevronDown, r.right() - 22, r.centerY() - 6, 12, colors().muted);
    if (open) frame.anchor = r;
}

void View::focusRing() const {
    if (focused >= 0 && focused < static_cast<int>(frame.hits.size()))
        canvas.drawRRect(SkRRect::MakeRectXY(frame.hits[focused].bounds.makeOutset(2, 2), 9, 9),
                         stroke(colors().accentHover, 2));
}

}  // namespace ui
