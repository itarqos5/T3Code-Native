// The themes: each is a full palette, light and dark, with its own code colors.

#include "draw.h"

namespace ui {
namespace {

struct Look {
    const char* name;
    SkColor second;  // Its other color, for the circle in Settings and the sidebar's scenery.
    Palette dark, light;
};

constexpr Look kLooks[kThemes] = {
    {"T3 Code", 0xFF6D5ACF,
     {.dark = true, .christmas = false, .background = 0xFF000000, .sidebar = 0xFF030303, .card = 0xFF0E0E0E, .border = 0xFF1F1F1F, .raised = 0xFF181818, .raisedHover = 0xFF222222, .text = 0xFFF5F5F5, .muted = 0xFF9A9A9A, .dim = 0xFF6E6E6E, .accent = 0xFF346BF1, .accentHover = 0xFF4A7DF7, .success = 0xFF34D399, .warning = 0xFFF59E0B, .error = 0xFFF87171, .link = 0xFF38BDF8, .keyword = 0xFFC792EA, .string = 0xFFA5D6A7, .comment = 0xFF6B7280, .number = 0xFFF7A46C, .function = 0xFF82AAFF, .type = 0xFF5CCFE6},
     {.dark = false, .christmas = false, .background = 0xFFFFFFFF, .sidebar = 0xFFF7F7F8, .card = 0xFFF9F9FA, .border = 0xFFE4E4E7, .raised = 0xFFEEEEF0, .raisedHover = 0xFFE4E4E8, .text = 0xFF18181B, .muted = 0xFF5F5F68, .dim = 0xFF8A8A93, .accent = 0xFF2F5FE0, .accentHover = 0xFF2450C8, .success = 0xFF059669, .warning = 0xFFB45309, .error = 0xFFDC2626, .link = 0xFF0369A1, .keyword = 0xFF8B2FC9, .string = 0xFF18794E, .comment = 0xFF8A8A93, .number = 0xFFB45309, .function = 0xFF1F5FD0, .type = 0xFF0E7490}},
    {"T3 Chat", 0xFFF2A7C8,
     {.dark = true, .christmas = false, .background = 0xFF190E16, .sidebar = 0xFF120A10, .card = 0xFF25141F, .border = 0xFF40213A, .raised = 0xFF301A2A, .raisedHover = 0xFF3D2236, .text = 0xFFFBEAF4, .muted = 0xFFCC9FBD, .dim = 0xFF8F6A84, .accent = 0xFFD6336C, .accentHover = 0xFFE64980, .success = 0xFF4ADE80, .warning = 0xFFFBBF24, .error = 0xFFFF7B8B, .link = 0xFFF0A6D0, .keyword = 0xFFFF79C6, .string = 0xFFF1C4A2, .comment = 0xFF8A667E, .number = 0xFFFFB86C, .function = 0xFFD9A2FF, .type = 0xFFFF9EC4},
     {.dark = false, .christmas = false, .background = 0xFFFFF6FB, .sidebar = 0xFFFBE9F4, .card = 0xFFFFFFFF, .border = 0xFFEFCFE2, .raised = 0xFFF8E2EF, .raisedHover = 0xFFF2D3E6, .text = 0xFF3D1231, .muted = 0xFF80466B, .dim = 0xFFA57A95, .accent = 0xFFC02668, .accentHover = 0xFFA81D58, .success = 0xFF0F7A52, .warning = 0xFFA85D00, .error = 0xFFC8243C, .link = 0xFFA3126C, .keyword = 0xFFB0146F, .string = 0xFF8A4B1F, .comment = 0xFFA57A95, .number = 0xFFA85D00, .function = 0xFF7B2FB5, .type = 0xFFB5306B}},
    {"Grove", 0xFFC9A15A,
     {.dark = true, .christmas = false, .background = 0xFF0F1712, .sidebar = 0xFF0B120E, .card = 0xFF17221B, .border = 0xFF2B4033, .raised = 0xFF1F2D24, .raisedHover = 0xFF283A2E, .text = 0xFFE9F2E6, .muted = 0xFF9FB5A3, .dim = 0xFF6D8474, .accent = 0xFF3F9D62, .accentHover = 0xFF52B375, .success = 0xFF6EE7A0, .warning = 0xFFE8C468, .error = 0xFFF2877A, .link = 0xFF8FD3B6, .keyword = 0xFFE5A96B, .string = 0xFFB7D989, .comment = 0xFF66806E, .number = 0xFFE8C468, .function = 0xFF7FD1A8, .type = 0xFFD6C98F},
     {.dark = false, .christmas = false, .background = 0xFFF6F8F1, .sidebar = 0xFFEBF0E2, .card = 0xFFFFFFFF, .border = 0xFFD3DDC4, .raised = 0xFFE4EBD8, .raisedHover = 0xFFD8E2C9, .text = 0xFF1D2A1F, .muted = 0xFF52664F, .dim = 0xFF7E8F79, .accent = 0xFF2F7D4A, .accentHover = 0xFF256A3D, .success = 0xFF1E7A46, .warning = 0xFF8F6200, .error = 0xFFB4402F, .link = 0xFF1F6F57, .keyword = 0xFF9A5317, .string = 0xFF4F6B12, .comment = 0xFF8B9A84, .number = 0xFF8F6200, .function = 0xFF186A4A, .type = 0xFF6D5A10}},
    {"Ocean", 0xFF4FD6C0,
     {.dark = true, .christmas = false, .background = 0xFF0A151D, .sidebar = 0xFF071016, .card = 0xFF10202B, .border = 0xFF1F3B4D, .raised = 0xFF152B39, .raisedHover = 0xFF1D384A, .text = 0xFFE6F4FA, .muted = 0xFF93B4C4, .dim = 0xFF64879A, .accent = 0xFF1390B8, .accentHover = 0xFF25A6CF, .success = 0xFF4FD6A8, .warning = 0xFFECC462, .error = 0xFFFF8A80, .link = 0xFF6FD3EF, .keyword = 0xFF82CFFF, .string = 0xFF9BE3C4, .comment = 0xFF5D7F91, .number = 0xFFF4B183, .function = 0xFF57D5E8, .type = 0xFFB3C7FF},
     {.dark = false, .christmas = false, .background = 0xFFF4FAFC, .sidebar = 0xFFE5F1F6, .card = 0xFFFFFFFF, .border = 0xFFC6DDE7, .raised = 0xFFDCEDF3, .raisedHover = 0xFFCEE4ED, .text = 0xFF0F2B39, .muted = 0xFF436779, .dim = 0xFF71909F, .accent = 0xFF0B7595, .accentHover = 0xFF09627D, .success = 0xFF0F7A5C, .warning = 0xFF8F6200, .error = 0xFFC13B32, .link = 0xFF0B6E99, .keyword = 0xFF1A5FB4, .string = 0xFF116A52, .comment = 0xFF7C98A5, .number = 0xFFA4520F, .function = 0xFF0B7595, .type = 0xFF4A4FB0}},
    {"Ember", 0xFFF2B24A,
     {.dark = true, .christmas = false, .background = 0xFF18110F, .sidebar = 0xFF120C0A, .card = 0xFF231915, .border = 0xFF43312A, .raised = 0xFF2E211C, .raisedHover = 0xFF3B2A23, .text = 0xFFFBEEE5, .muted = 0xFFC4A596, .dim = 0xFF8C7165, .accent = 0xFFE2632A, .accentHover = 0xFFF0763D, .success = 0xFF86D68C, .warning = 0xFFFFC453, .error = 0xFFFF7A66, .link = 0xFFFFB286, .keyword = 0xFFFF8F5C, .string = 0xFFE9C46A, .comment = 0xFF85695C, .number = 0xFFFFB454, .function = 0xFFFFD089, .type = 0xFFF4A3A3},
     {.dark = false, .christmas = false, .background = 0xFFFFF8F3, .sidebar = 0xFFF8ECE3, .card = 0xFFFFFFFF, .border = 0xFFEAD5C6, .raised = 0xFFF3E3D7, .raisedHover = 0xFFECD8C9, .text = 0xFF31190F, .muted = 0xFF74503F, .dim = 0xFF9C7D6D, .accent = 0xFFBF4D17, .accentHover = 0xFFA54012, .success = 0xFF2E7D32, .warning = 0xFF8F5B00, .error = 0xFFBF2F1F, .link = 0xFFA8440F, .keyword = 0xFFB6420F, .string = 0xFF7A5A00, .comment = 0xFFA0857A, .number = 0xFF9A5B00, .function = 0xFF8A3B0F, .type = 0xFFA13D52}},
    {"Iris", 0xFFD977C8,
     {.dark = true, .christmas = false, .background = 0xFF12101B, .sidebar = 0xFF0D0B15, .card = 0xFF1C1927, .border = 0xFF37314D, .raised = 0xFF252136, .raisedHover = 0xFF302B45, .text = 0xFFEFECFB, .muted = 0xFFADA6CB, .dim = 0xFF7A749A, .accent = 0xFF8366F0, .accentHover = 0xFF957CF6, .success = 0xFF6EE7B7, .warning = 0xFFF4C56A, .error = 0xFFFF829B, .link = 0xFFBFA8FF, .keyword = 0xFFBD9BFF, .string = 0xFFA6E3C0, .comment = 0xFF6F6990, .number = 0xFFF6B08A, .function = 0xFF8AB4FF, .type = 0xFFE7A6F0},
     {.dark = false, .christmas = false, .background = 0xFFFAF9FF, .sidebar = 0xFFF0EEFB, .card = 0xFFFFFFFF, .border = 0xFFDCD6F2, .raised = 0xFFE9E5F9, .raisedHover = 0xFFDED9F4, .text = 0xFF1F1938, .muted = 0xFF5A5180, .dim = 0xFF857DAA, .accent = 0xFF6847D9, .accentHover = 0xFF5736C4, .success = 0xFF0F7A5C, .warning = 0xFF8F6200, .error = 0xFFC42A4B, .link = 0xFF5B3FC0, .keyword = 0xFF6A2FC7, .string = 0xFF0F6E52, .comment = 0xFF8B84AB, .number = 0xFFA4520F, .function = 0xFF2F55C4, .type = 0xFF9A2FA6}},
    {"Christmas", 0xFF1F8F4E,
     {.dark = true, .christmas = true, .background = 0xFF0A1322, .sidebar = 0xFF0C2019, .card = 0xFF122139, .border = 0xFF2B4666, .raised = 0xFF19304D, .raisedHover = 0xFF223D60, .text = 0xFFF4F8FC, .muted = 0xFFABC0D6, .dim = 0xFF7690AB, .accent = 0xFFC9303C, .accentHover = 0xFFE04450, .success = 0xFF4ADE80, .warning = 0xFFF5C451, .error = 0xFFFF8A8A, .link = 0xFF7DD3FC, .keyword = 0xFFFF7B7B, .string = 0xFF8FE3A2, .comment = 0xFF6B85A3, .number = 0xFFF5C451, .function = 0xFFFFFFFF, .type = 0xFF9FD8FF},
     {.dark = false, .christmas = true, .background = 0xFFF7FBFF, .sidebar = 0xFFE8F3EC, .card = 0xFFFFFFFF, .border = 0xFFCBDCEA, .raised = 0xFFE4EEF7, .raisedHover = 0xFFD5E4F2, .text = 0xFF13233A, .muted = 0xFF4B5F7A, .dim = 0xFF7C8DA5, .accent = 0xFFB92531, .accentHover = 0xFF9C1C27, .success = 0xFF15803D, .warning = 0xFFA16207, .error = 0xFFC81E1E, .link = 0xFF0369A1, .keyword = 0xFFB92531, .string = 0xFF15803D, .comment = 0xFF8494AC, .number = 0xFFA16207, .function = 0xFF13233A, .type = 0xFF0369A1}},
};

Palette palette = kLooks[0].dark;

}  // namespace

const Palette& colors() { return palette; }

void setLook(bool dark, int theme) {
    theme = theme >= 0 && theme < kThemes ? theme : 0;
    palette = dark ? kLooks[theme].dark : kLooks[theme].light;
    palette.theme = theme;
    palette.second = kLooks[theme].second;
}

SkColor tokenColor(Token token) {
    switch (token) {
        case Token::Keyword: return palette.keyword;
        case Token::String: return palette.string;
        case Token::Comment: return palette.comment;
        case Token::Number: return palette.number;
        case Token::Function: return palette.function;
        case Token::Type: return palette.type;
        case Token::Added: return palette.success;
        case Token::Removed: return palette.error;
        default: return palette.text;
    }
}

const char* themeName(int theme) { return kLooks[theme].name; }

void themeSwatch(int theme, bool dark, SkColor& base, SkColor& above, SkColor& below) {
    const Palette& look = dark ? kLooks[theme].dark : kLooks[theme].light;
    base = dark ? look.raised : look.background;
    above = look.accent;
    below = kLooks[theme].second;
}

}  // namespace ui
