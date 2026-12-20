#include "typography/typography_engine.hpp"

#include <algorithm>
#include <unordered_map>

namespace ps {

namespace {

struct ArabicForms {
    char32_t isolated, finalForm, initial, medial;
    bool joinsNext; // true for dual-joining letters, false for right-joining (Alef, Dal, Reh, Waw...)
};

const std::unordered_map<char32_t, ArabicForms>& arabicTable() {
    static const std::unordered_map<char32_t, ArabicForms> tbl = {
        {0x0622, {0xFE81, 0xFE82, 0xFE81, 0xFE82, false}}, // Alef Madda
        {0x0623, {0xFE83, 0xFE84, 0xFE83, 0xFE84, false}}, // Alef Hamza Above
        {0x0625, {0xFE87, 0xFE88, 0xFE87, 0xFE88, false}}, // Alef Hamza Below
        {0x0627, {0xFE8D, 0xFE8E, 0xFE8D, 0xFE8E, false}}, // Alef
        {0x0628, {0xFE8F, 0xFE90, 0xFE91, 0xFE92, true}},  // Beh
        {0x0629, {0xFE93, 0xFE94, 0xFE93, 0xFE94, false}}, // Teh Marbuta
        {0x062A, {0xFE95, 0xFE96, 0xFE97, 0xFE98, true}},  // Teh
        {0x062B, {0xFE99, 0xFE9A, 0xFE9B, 0xFE9C, true}},  // Theh
        {0x062C, {0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0, true}},  // Jeem
        {0x062D, {0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4, true}},  // Hah
        {0x062E, {0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8, true}},  // Khah
        {0x062F, {0xFEA9, 0xFEAA, 0xFEA9, 0xFEAA, false}}, // Dal
        {0x0630, {0xFEAB, 0xFEAC, 0xFEAB, 0xFEAC, false}}, // Thal
        {0x0631, {0xFEAD, 0xFEAE, 0xFEAD, 0xFEAE, false}}, // Reh
        {0x0632, {0xFEAF, 0xFEB0, 0xFEAF, 0xFEB0, false}}, // Zain
        {0x0633, {0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4, true}},  // Seen
        {0x0634, {0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8, true}},  // Sheen
        {0x0635, {0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC, true}},  // Sad
        {0x0636, {0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0, true}},  // Dad
        {0x0637, {0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4, true}},  // Tah
        {0x0638, {0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8, true}},  // Zah
        {0x0639, {0xFEC9, 0xFECA, 0xFECB, 0xFECC, true}},  // Ain
        {0x063A, {0xFECD, 0xFECE, 0xFECF, 0xFED0, true}},  // Ghain
        {0x0641, {0xFED1, 0xFED2, 0xFED3, 0xFED4, true}},  // Feh
        {0x0642, {0xFED5, 0xFED6, 0xFED7, 0xFED8, true}},  // Qaf
        {0x0643, {0xFED9, 0xFEDA, 0xFEDB, 0xFEDC, true}},  // Kaf
        {0x0644, {0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0, true}},  // Lam
        {0x0645, {0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4, true}},  // Meem
        {0x0646, {0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8, true}},  // Noon
        {0x0647, {0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC, true}},  // Heh
        {0x0648, {0xFEED, 0xFEEE, 0xFEED, 0xFEEE, false}}, // Waw
        {0x0649, {0xFEEF, 0xFEF0, 0xFEEF, 0xFEF0, false}}, // Alef Maksura
        {0x064A, {0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4, true}},  // Yeh
    };
    return tbl;
}

} // namespace

std::u32string TypographyEngine::utf8ToUtf32(const std::string& s) {
    std::u32string out;
    size_t i = 0;
    while (i < s.size()) {
        uint8_t c = static_cast<uint8_t>(s[i]);
        if (c < 0x80) {
            out.push_back(c); i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            char32_t cp = ((c & 0x1F) << 6) | (static_cast<uint8_t>(s[i + 1]) & 0x3F);
            out.push_back(cp); i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            char32_t cp = ((c & 0x0F) << 12) | ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 6) | (static_cast<uint8_t>(s[i + 2]) & 0x3F);
            out.push_back(cp); i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            char32_t cp = ((c & 0x07) << 18) | ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 12) | ((static_cast<uint8_t>(s[i + 2]) & 0x3F) << 6) | (static_cast<uint8_t>(s[i + 3]) & 0x3F);
            out.push_back(cp); i += 4;
        } else {
            ++i;
        }
    }
    return out;
}

std::string TypographyEngine::utf32ToUtf8(const std::u32string& u32) {
    std::string out;
    for (char32_t cp : u32) {
        if (cp < 0x80) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

bool TypographyEngine::isArabicChar(char32_t cp) {
    return (cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0xFE70 && cp <= 0xFEFF);
}

std::vector<ShapedGlyph> TypographyEngine::shapeAndLayout(const std::string& utf8Text, const TextLayoutOptions& opts) {
    std::u32string u32 = utf8ToUtf32(utf8Text);
    const auto& tbl = arabicTable();
    std::vector<ShapedGlyph> logical;

    // 1. Arabic contextual shaping + Lam-Alef ligatures
    for (size_t i = 0; i < u32.size(); ++i) {
        char32_t ch = u32[i];
        auto it = tbl.find(ch);
        if (it == tbl.end()) {
            logical.push_back(ShapedGlyph{ch, opts.fontSizePx * 0.6f + opts.trackingPx, false});
            continue;
        }

        bool prevJoins = false;
        if (i > 0) {
            auto pit = tbl.find(u32[i - 1]);
            if (pit != tbl.end() && pit->second.joinsNext) prevJoins = true;
        }

        // Lam-Alef ligature (U+0644 + U+0627 -> U+FEFB / U+FEFC)
        if (ch == 0x0644 && i + 1 < u32.size() && u32[i + 1] == 0x0627) {
            char32_t lig = prevJoins ? 0xFEFC : 0xFEFB;
            logical.push_back(ShapedGlyph{lig, opts.fontSizePx * 0.65f + opts.trackingPx, true});
            ++i;
            continue;
        }

        bool nextJoins = false;
        if (it->second.joinsNext && i + 1 < u32.size()) {
            if (tbl.find(u32[i + 1]) != tbl.end()) nextJoins = true;
        }

        char32_t shaped = it->second.isolated;
        if (prevJoins && nextJoins) shaped = it->second.medial;
        else if (prevJoins)         shaped = it->second.finalForm;
        else if (nextJoins)         shaped = it->second.initial;

        logical.push_back(ShapedGlyph{shaped, opts.fontSizePx * 0.6f + opts.trackingPx, true});
    }

    // 2. Visual BiDi run reordering (reverse contiguous RTL runs for visual display order)
    std::vector<ShapedGlyph> visual = logical;
    size_t i = 0;
    while (i < visual.size()) {
        if (visual[i].isRtl) {
            size_t j = i;
            while (j < visual.size() && (visual[j].isRtl || visual[j].codepoint == U' ')) ++j;
            // Trim trailing space from RTL run if followed by LTR
            size_t endRun = j;
            while (endRun > i && visual[endRun - 1].codepoint == U' ') --endRun;
            std::reverse(visual.begin() + static_cast<ptrdiff_t>(i), visual.begin() + static_cast<ptrdiff_t>(endRun));
            i = j;
        } else {
            ++i;
        }
    }
    return visual;
}

} // namespace ps
