#pragma once

// Colors, text, icons and buttons shared by all screens.

#include <string>
#include <vector>

#include "include/core/SkImage.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPath.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "highlight.h"
#include "ui.h"

namespace ui {

struct Palette {
    bool dark;
    bool christmas;
    SkColor background, sidebar, card, border, raised, raisedHover, text, muted, dim;
    SkColor accent, accentHover, success, warning, error, link;
    SkColor keyword, string, comment, number, function, type;  // Code.
    int theme = 0;
    SkColor second = 0;
};

const Palette& colors();

constexpr SkColor kClaudeOrange = 0xFFD97757;
constexpr SkColor kWhite = 0xFFFFFFFF;

SkFont font(float size, bool bold = false);
SkFont monoFont(float size);
SkPaint fill(SkColor color);
SkPaint stroke(SkColor color, float width = 1);
float textWidth(const std::string& s, const SkFont& f);
void text(SkCanvas& canvas, const std::string& s, float x, float baseline, const SkFont& f,
          SkColor color);
void centered(SkCanvas& canvas, const std::string& s, float cx, float baseline, const SkFont& f,
              SkColor color);
void textRight(SkCanvas& canvas, const std::string& s, float right, float baseline,
               const SkFont& f, SkColor color);
// Cuts text that does not fit and ends it with an ellipsis.
std::string fit(std::string s, const SkFont& f, float width);
void round(SkCanvas& canvas, const SkRect& r, float radius, SkColor color);
void box(SkCanvas& canvas, const SkRect& r, float radius, SkColor background, SkColor border);
void line(SkCanvas& canvas, float x0, float y0, float x1, float y1);
void logo(SkCanvas& canvas, Provider provider, float x, float y, float size, SkColor color);
void badge(SkCanvas& canvas, const std::string& name, float x, float y);
float easeOut(float t);
SkColor faded(SkColor color, float alpha);  // Multiplies the color's own alpha.

// Icons: line drawings on a 24x24 grid.
enum Icon {
    kSidebarToggle, kSearch, kFolderPlus, kPlus, kFolder, kBranch, kGear, kSun, kMoon,
    kRightPanel, kCheck, kCross, kTerminal, kCopy, kTrash, kSliders, kPalette, kBot, kLayout,
    kChat, kKeyboard, kThreads, kBranches, kArchive, kPulse, kInfo, kCompose, kArrowUp, kStop,
    kChevronDown,
    kPaperclip, kMic, kShield, kFilter, kMonitor, kDiff, kRestore,
    kGlobe, kPullRequest, kIssue, kRefresh, kArrowLeft, kArrowRight, kExternal, kMinus, kChart,
};
void icon(SkCanvas& canvas, Icon which, float x, float y, float size, SkColor color);
SkColor tokenColor(Token token);  // For highlighted code.

// One frame being drawn.
struct View {
    SkCanvas& canvas;
    Frame& frame;
    const Model& model;
    int hovered;
    int focused;

    // Makes an area clickable, limited to clip if given. Returns true while hovered.
    bool hit(const SkRect& r, Action action, int arg = 0, bool enabled = true,
             const SkRect* clip = nullptr);
    void button(const SkRect& r, const std::string& label, Action action, int arg = 0,
                bool primary = false, bool enabled = true);
    void iconButton(float x, float y, Icon which, Action action, bool on = false);
    void focusRing() const;
    // A closed dropdown showing label. Opens the given list.
    void dropdown(const SkRect& r, const std::string& label, Menu menu, const SkRect* clip = nullptr);
    // A hover color, fading in.
    SkColor hover(SkColor color) const { return faded(color, easeOut(model.motion.hover)); }
};

// The rows of a dropdown list and which one is chosen.
struct MenuList {
    std::vector<std::string> labels;
    std::vector<int> logos;  // Provider of each row, when the list mixes them.
    int current = 0;
    int split = -1;  // A divider goes above this row.
};
MenuList menuList(const Model& model, Menu menu);

// The open thread's provider when it can be continued, otherwise the one for new threads.
int composerProvider(const Model& model);
bool continuable(const Model& model);

constexpr const char* kPlaceholder = "Ask anything. @ files, $ skills, / commands";

void drawMain(View& view, float width, float height);
void drawDiff(View& view, const SkRect& area);
float askCard(View& view, float x, float composerTop, float width);  // Returns its height.
void suggestionMenu(View& view, float x, float composerTop, float width);
void drawAgents(View& view, const SkRect& area);  // Every subagent of the open conversation.
void drawBrowser(View& view, const SkRect& area);
void drawPane(View& view, const SkRect& area);  // The tabs, then whichever is chosen.
void drawTerminal(View& view, const SkRect& area);
// One character, from another font when the code font lacks it.
void glyph(SkCanvas& canvas, char32_t ch, float x, float baseline, float size, SkColor color);
void drawHub(View& view, float left, float width, float height);
void drawUsage(View& view, float left, float width, float height);
void usageHeader(View& view, float x, float end);
void drawConnect(View& view, float left, float width, float height);
void drawRequest(View& view, float width, float height);  // A PC is asking to come in.

// A message with attachments ends in this line, then one path per line.
inline constexpr std::string_view kAttached = "\n\nAttached files:\n";
std::pair<std::string, std::vector<std::string>> splitAttachments(const std::string& message);
bool isImage(const std::string& path);
// A picture file, decoded once at a small size. Null when it can't be shown.
sk_sp<SkImage> thumbnail(const std::string& path);
// A picture filling r (cropped), or a file's name in a box.
void attachment(SkCanvas& canvas, const std::string& path, const SkRect& r);

// One row of the command palette.
struct PaletteItem {
    std::string section, label, detail, keys;
    Action action = Action::None;
    int arg = 0;
    int mark = -1;  // An Icon, or -1 for a project badge.
};
std::vector<PaletteItem> paletteItems(const Model& model);
void drawSettings(View& view, float width, float height);

}  // namespace ui
