// Draft Core engine (EffectDraft Suite) - text engine implementation.
#include "qd/text/Text.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>

#include <fribidi.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_STROKER_H
#include <hb.h>
#include <hb-ot.h>

#include "qd/core/Log.h"
#include "qd/text/Spans.h"
#include "FontLocator.h"

namespace qd::text {
namespace {

// FreeType faces are not thread-safe: one lock serialises text work (titles are small).
std::mutex g_mutex;

struct Font {
    FT_Face ft = nullptr;
    hb_font_t* hb = nullptr;
};

struct Library {
    FT_Library ft = nullptr;
    std::map<std::string, Font> fonts;
    Library() {
        FT_Init_FreeType(&ft);
        fonts_os::init();
    }
    // Intentionally never destroyed (process-lifetime cache; avoids static destruction order issues).
    Result<Font*> font(const std::string& path) {
        auto it = fonts.find(path);
        if (it != fonts.end()) return &it->second;
        Font f;
        if (FT_New_Face(ft, path.c_str(), 0, &f.ft) != 0) return makeError("cannot load font " + path);
        hb_blob_t* blob = hb_blob_create_from_file(path.c_str());
        hb_face_t* face = hb_face_create(blob, 0);
        f.hb = hb_font_create(face);
        hb_face_destroy(face);
        hb_blob_destroy(blob);
        return &(fonts[path] = f);
    }
};
Library& lib() {
    static Library* l = new Library();
    return *l;
}

std::u32string utf8To32(const std::string& s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        uint32_t c = uint8_t(s[i]);
        int n = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        c = n == 0 ? c : n == 1 ? c & 0x1F : n == 2 ? c & 0x0F : c & 0x07;
        ++i;
        for (int k = 0; k < n && i < s.size(); ++k, ++i) c = (c << 6) | (uint8_t(s[i]) & 0x3F);
        out.push_back(c);
    }
    return out;
}

struct Shaped {
    unsigned glyph, cluster;
    float advance, dx, dy;
};

// Shapes text[a, b) with the whole paragraph as context (so Arabic joining sees its neighbours).
std::vector<Shaped> shape(hb_font_t* font, const std::u32string& para, size_t a, size_t b, bool rtl,
                          const std::vector<hb_feature_t>& features) {
    hb_buffer_t* buf = hb_buffer_create();
    hb_buffer_add_utf32(buf, reinterpret_cast<const uint32_t*>(para.data()), int(para.size()), unsigned(a), int(b - a));
    hb_buffer_set_direction(buf, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
    hb_buffer_guess_segment_properties(buf);
    hb_shape(font, buf, features.data(), unsigned(features.size()));
    unsigned n = 0;
    hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buf, &n);
    hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buf, &n);
    std::vector<Shaped> out(n);
    for (unsigned i = 0; i < n; ++i)
        out[i] = {info[i].codepoint, info[i].cluster, pos[i].x_advance / 64.0f, pos[i].x_offset / 64.0f, pos[i].y_offset / 64.0f};
    hb_buffer_destroy(buf);
    return out;  // visual order (left -> right)
}

// The features that reach the paragraph starting at code point `base`, in its own positions (HarfBuzz counts clusters).
std::vector<hb_feature_t> featuresFor(const std::vector<Feature>& all, size_t base, size_t length) {
    std::vector<hb_feature_t> out;
    for (const Feature& f : all) {
        if (f.tag.size() != 4 || f.end <= f.begin || f.end <= base || f.begin >= base + length) continue;
        const size_t from = f.begin > base ? f.begin - base : 0;
        const size_t to = f.end - base;
        out.push_back({hb_tag_from_string(f.tag.data(), 4), f.value, unsigned(from),
                       to >= length ? HB_FEATURE_GLOBAL_END : unsigned(to)});
    }
    return out;
}

bool isSpace(char32_t c) { return c == U' ' || c == U'\t' || c == 0x3000 || c == 0x00A0; }
bool joinsArabic(char32_t c) { return (c >= 0x0600 && c <= 0x06FF) || (c >= 0x0750 && c <= 0x077F) || (c >= 0xFB50 && c <= 0xFEFF); }

// A letter that is written apart from the one after it even inside a word: alef, dal, reh, waw and theirs, and the hamza.
bool standsApart(char32_t c) {
    return c == 0x0621 || (c >= 0x0622 && c <= 0x0625) || c == 0x0627 || c == 0x0629 || (c >= 0x062F && c <= 0x0632) || c == 0x0648 || c == 0x0649 || (c >= 0x0671 && c <= 0x0677) ||
           (c >= 0x0688 && c <= 0x0699) || c == 0x06C0 || (c >= 0x06C3 && c <= 0x06CB) || c == 0x06CD || c == 0x06CF || c == 0x06D2 || c == 0x06D3 || c == 0x06D5;
}

struct Run { size_t a, b; int level; int font = 0; };

// Runs of equal bidi level and font.
std::vector<Run> levelRuns(const std::vector<FriBidiLevel>& lv, const std::vector<int>& fontOf, size_t a, size_t b) {
    std::vector<Run> runs;
    for (size_t i = a; i < b;) {
        size_t j = i;
        while (j < b && lv[j] == lv[i] && fontOf[j] == fontOf[i]) ++j;
        runs.push_back({i, j, lv[i], fontOf[i]});
        i = j;
    }
    return runs;
}

// Unicode bidi rule L2: reverse sequences of runs from the highest level down to the lowest odd level.
void visualOrder(std::vector<Run>& runs) {
    if (runs.empty()) return;
    int hi = 0, lowOdd = 255;
    for (auto& r : runs) {
        hi = std::max(hi, r.level);
        if (r.level & 1) lowOdd = std::min(lowOdd, r.level);
    }
    for (int lvl = hi; lvl >= lowOdd && lvl > 0; --lvl) {
        for (size_t i = 0; i < runs.size();) {
            if (runs[i].level < lvl) { ++i; continue; }
            size_t j = i;
            while (j < runs.size() && runs[j].level >= lvl) ++j;
            std::reverse(runs.begin() + long(i), runs.begin() + long(j));
            i = j;
        }
    }
}

} // namespace

std::string resolveFont(const std::string& family, int weight, bool italic) {
    std::lock_guard lock(g_mutex);
    lib();
    return fonts_os::match(family, std::clamp(weight, 100, 900), italic);
}

std::vector<std::string> fontFamilies() {
    std::lock_guard lock(g_mutex);
    lib();
    std::vector<std::string> out = fonts_os::families();
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<std::string> fontFeatures(const std::string& fontPath) {
    std::lock_guard lock(g_mutex);
    auto font = lib().font(fontPath);
    if (!font) return {};
    std::vector<std::string> out;
    for (const hb_tag_t table : {HB_OT_TAG_GSUB, HB_OT_TAG_GPOS}) {
        hb_face_t* face = hb_font_get_face(font.value()->hb);
        std::vector<hb_tag_t> tags(hb_ot_layout_table_get_feature_tags(face, table, 0, nullptr, nullptr));
        unsigned count = unsigned(tags.size());
        hb_ot_layout_table_get_feature_tags(face, table, 0, &count, tags.data());
        for (const hb_tag_t tag : tags) {
            char name[4];
            hb_tag_to_string(tag, name);
            out.emplace_back(name, 4);
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

namespace {

// Font that has `c`, close to the requested style (per-character fallback from the OS font service).
std::string fallbackFor(char32_t c, int weight, bool italic) {
    static std::map<std::tuple<char32_t, int, bool>, std::string> cache;
    auto key = std::make_tuple(c, weight, italic);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    return cache[key] = fonts_os::fallback(c, std::clamp(weight, 100, 900), italic);
}

} // namespace

std::string fallbackFont(char32_t letter, int weight, bool italic) {
    std::lock_guard lock(g_mutex);
    lib();
    return fallbackFor(letter, weight, italic);
}

namespace {
char32_t capital(char32_t c) {
    if ((c >= U'a' && c <= U'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) || (c >= 0x430 && c <= 0x44F)) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    if (c >= 0x100 && c <= 0x17F && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x17F) {
        const bool evenFirst = c < 0x139 || (c > 0x149 && c < 0x179);
        return evenFirst ? c & ~char32_t(1) : ((c & 1) ? c : c - 1);
    }
    return c;
}
constexpr float kSmallCapital = 0.76f, kThicker = 0.035f;

// The font of words that look different, where it may be another one than the text's. The lock is held.
std::string spanPath(const TextStyle& st, const Span& span) {
    if (span.family.empty() && !span.weight && span.italic < 0) return {};
    return fonts_os::match(span.family.empty() ? st.family : span.family, std::clamp(span.weight ? span.weight : st.weight, 100, 900), span.italic < 0 ? st.italic : span.italic != 0);
}

// Letters under one another: each in the middle of its column, the columns from the right to the left.
Result<Layout> stackedLocked(const TextStyle& st, const std::string& fontPath) {
    auto fr = lib().font(fontPath);
    if (!fr) return fr.error();
    const int scale = int(std::lround(st.size * 64));
    hb_font_set_scale(fr.value()->hb, scale, scale);
    hb_font_extents_t ext{};
    hb_font_get_h_extents(fr.value()->hb, &ext);
    const float ascender = ext.ascender / 64.0f, step = (ext.ascender - ext.descender) / 64.0f + st.tracking, across = st.size * st.lineSpacing;
    Layout L;
    L.fontPath = fontPath;
    L.fonts.push_back(fontPath);
    int column = 0, row = 0, most = 0, order = 0;
    for (char32_t c : utf8To32(st.text)) {
        if (c == U'\r') continue;
        ++order;
        {
            const float x = -float(column) * across, y = float(row) * step, below = c == U'\n' ? y : y + step;
            L.spots.push_back({{{x - st.size / 2, y}, {x + st.size / 2, y}}, {{x - st.size / 2, below}, {x + st.size / 2, below}}});
        }
        if (c == U'\n') {
            ++column, row = 0;
            continue;
        }
        if (st.caps != TextStyle::Caps::AsTyped) c = capital(c);
        int font = 0;
        if (FT_Get_Char_Index(fr.value()->ft, FT_ULong(c)) == 0) {
            const std::string other = fallbackFor(c, st.weight, st.italic);
            if (auto f = other.empty() ? lib().font(fontPath) : lib().font(other); f && !other.empty()) {
                const auto at = std::find(L.fonts.begin(), L.fonts.end(), other);
                font = int(at - L.fonts.begin());
                if (at == L.fonts.end()) L.fonts.push_back(other);
                hb_font_set_scale(f.value()->hb, scale, scale);
            }
        }
        hb_font_t* hb = lib().font(L.fonts[size_t(font)]).value()->hb;
        hb_codepoint_t glyph = 0;
        (void)hb_font_get_nominal_glyph(hb, hb_codepoint_t(c), &glyph);
        PlacedGlyph g;
        g.glyph = glyph;
        g.x = -float(column) * across - hb_font_get_glyph_h_advance(hb, glyph) / 128.0f;
        g.y = ascender + float(row) * step;
        g.order = order - 1;
        for (size_t k = 0; k < st.spans.size(); ++k)
            if (size_t(order - 1) >= st.spans[k].from && size_t(order - 1) < st.spans[k].to) g.span = int(k);
        g.font = font;
        L.glyphs.push_back(g);
        most = std::max(most, ++row);
    }
    {
        const float x = -float(column) * across, y = float(row) * step;
        L.spots.push_back({{{x - st.size / 2, y}, {x + st.size / 2, y}}, {{x - st.size / 2, y}, {x + st.size / 2, y}}});
    }
    L.lines = column + 1;
    L.clusters = order;
    L.width = float(column + 1) * across;
    L.height = float(most) * step;
    for (auto& g : L.glyphs) g.x += L.width - across / 2;
    for (Spot& at : L.spots)
        for (Vec2* v : {at.first, at.second}) v[0].x += L.width - across / 2, v[1].x += L.width - across / 2;
    return L;
}

Result<Layout> layoutLocked(const TextStyle& st, const std::string& fontPath) {
    if (st.vertical) return stackedLocked(st, fontPath);
    auto fr = lib().font(fontPath);
    if (!fr) return fr.error();
    hb_font_t* font = fr.value()->hb;
    FT_Face primaryFt = fr.value()->ft;
    const int scale = int(std::lround(st.size * 64));
    hb_font_set_scale(font, scale, scale);
    hb_font_extents_t ext{};
    hb_font_get_h_extents(font, &ext);
    std::vector<hb_font_t*> hbFonts{font};
    const float ascender = ext.ascender / 64.0f, descender = -ext.descender / 64.0f;
    const float lineH = (ascender + descender + ext.line_gap / 64.0f) * st.lineSpacing;

    Layout L;
    L.fontPath = fontPath;
    L.fonts.push_back(fontPath);
    // The fonts of the words that look different.
    std::vector<int> spanFont(st.spans.size(), 0);
    for (size_t i = 0; i < st.spans.size(); ++i) {
        const std::string own = spanPath(st, st.spans[i]);
        if (own.empty()) continue;
        const auto at = std::find(L.fonts.begin(), L.fonts.end(), own);
        spanFont[i] = int(at - L.fonts.begin());
        if (at != L.fonts.end()) continue;
        auto f = lib().font(own);
        if (!f) {
            spanFont[i] = 0;
            continue;
        }
        hb_font_set_scale(f.value()->hb, scale, scale);
        L.fonts.push_back(own);
        hbFonts.push_back(f.value()->hb);
    }
    const auto spanOf = [&](size_t i) {
        for (size_t k = 0; k < st.spans.size(); ++k)
            if (i >= st.spans[k].from && i < st.spans[k].to) return int(k);
        return -1;
    };
    // Per-character font: the chosen font, or a fallback for characters it doesn't have.
    auto fontIndexFor = [&](char32_t c, int span) -> int {
        const int own = span < 0 ? 0 : spanFont[size_t(span)];
        if (own && FT_Get_Char_Index(lib().font(L.fonts[size_t(own)]).value()->ft, FT_ULong(c)) != 0) return own;
        if (FT_Get_Char_Index(primaryFt, FT_ULong(c)) != 0) return 0;
        const std::string fb = fallbackFor(c, st.weight, st.italic);
        if (fb.empty() || fb == fontPath) return 0;
        for (size_t i = 1; i < L.fonts.size(); ++i)
            if (L.fonts[i] == fb) return int(i);
        auto f = lib().font(fb);
        if (!f) return 0;
        hb_font_set_scale(f.value()->hb, scale, scale);
        L.fonts.push_back(fb);
        hbFonts.push_back(f.value()->hb);
        return int(L.fonts.size() - 1);
    };
    struct Stand { size_t index; float first, second, tall = 1; };  // a code point on its line, along it
    struct Line { std::vector<PlacedGlyph> g; float width; bool rtl; std::vector<Stand> stands; float tall = 1; };  // tall: its largest letters over the text's size
    std::vector<Line> lines;

    // Split into paragraphs.
    const std::u32string all = utf8To32(st.text);
    std::vector<std::u32string> paras(1);
    for (char32_t c : all) {
        if (c == U'\r') continue;
        if (c == U'\n') paras.emplace_back(); else paras.back().push_back(c);
    }
    int orderBase = 0;
    size_t textBase = 0;  // where the paragraph starts in the text, line breaks counted
    for (size_t pi = 0; pi < paras.size(); ++pi) {
        std::u32string& p = paras[pi];
        const size_t n = p.size();
        const size_t paraBase = textBase;
        std::vector<float> small(n, 1.0f);
        if (st.caps != TextStyle::Caps::AsTyped)
            for (size_t k = 0; k < n; ++k)
                if (const char32_t big = capital(p[k]); big != p[k]) {
                    p[k] = big;
                    if (st.caps == TextStyle::Caps::Small) small[k] = kSmallCapital;
                }
        std::vector<int> looks(n, -1);
        if (!st.spans.empty())
            for (size_t k = 0; k < n; ++k)
                if ((looks[k] = spanOf(paraBase + k)) >= 0) small[k] *= std::max(0.01f, st.spans[size_t(looks[k])].times);
        const auto tallAt = [&](size_t k) { return looks[k] < 0 ? 1.0f : std::max(0.01f, st.spans[size_t(looks[k])].times); };
        const float thicker = st.bolder ? st.size * kThicker : 0;
        const std::vector<hb_feature_t> features = featuresFor(st.features, textBase, n);
        textBase += n + 1;
        FriBidiParType base = st.direction == Direction::RTL ? FRIBIDI_PAR_RTL
                              : st.direction == Direction::LTR ? FRIBIDI_PAR_LTR : FRIBIDI_PAR_ON;
        std::vector<FriBidiLevel> lv(n);
        if (n) {
            std::vector<FriBidiCharType> types(n);
            std::vector<FriBidiBracketType> brackets(n);
            const auto* chars = reinterpret_cast<const FriBidiChar*>(p.data());
            fribidi_get_bidi_types(chars, FriBidiStrIndex(n), types.data());
            fribidi_get_bracket_types(chars, FriBidiStrIndex(n), types.data(), brackets.data());
            fribidi_get_par_embedding_levels_ex(types.data(), brackets.data(), FriBidiStrIndex(n), &base, lv.data());
        } else if (base == FRIBIDI_PAR_ON) {
            base = (pi > 0 && !lines.empty() && lines.back().rtl) ? FRIBIDI_PAR_RTL : FRIBIDI_PAR_LTR;
        }
        const bool rtlPara = FRIBIDI_IS_RTL(base);
        if (pi == 0) L.rtlBase = rtlPara;
        // Font per character; spaces and marks follow their neighbour so runs (and Arabic joining) aren't split.
        std::vector<int> fontOf(n, 0);
        for (size_t k = 0; k < n; ++k) {
            const char32_t c = p[k];
            const bool sameLook = k == 0 || looks[k] == looks[k - 1];
            const bool neutral = isSpace(c) || (c >= 0x064B && c <= 0x065F) || c == 0x0670 || c == 0x200C || c == 0x200D;
            fontOf[k] = (neutral && k > 0 && sameLook) ? fontOf[k - 1] : neutral && looks[k] < 0 ? -1 : fontIndexFor(c, looks[k]);
        }
        for (size_t k = n; k-- > 0;)
            if (fontOf[k] < 0) fontOf[k] = (k + 1 < n) ? fontOf[k + 1] : 0;
        for (auto& f : fontOf) f = std::max(f, 0);

        // Tsume: the room the font leaves on either side of a letter, less a part of it. {to the left, off the advance}
        const auto squeezed = [&](int font, const Shaped& g) -> std::pair<float, float> {
            const std::size_t k = g.cluster;
            if (st.tsume <= 0 || isSpace(p[k]) || g.advance <= 0 || joinsArabic(p[k])) return {0.0f, 0.0f};
            hb_glyph_extents_t box{};
            if (!hb_font_get_glyph_extents(hbFonts[size_t(font)], g.glyph, &box) || box.width == 0) return {0.0f, 0.0f};
            const float left = std::max(0.0f, float(box.x_bearing) / 64.0f), right = std::max(0.0f, g.advance - float(box.x_bearing + box.width) / 64.0f);
            const float part = std::min(st.tsume, 1.0f);
            return {left * part, (left + right) * part};
        };
        // Character widths (for wrapping), from shaping each level run of the paragraph.
        std::vector<float> cw(n, 0.0f);
        for (const Run& r : levelRuns(lv, fontOf, 0, n))
            for (const Shaped& g : shape(hbFonts[size_t(r.font)], p, r.a, r.b, r.level & 1, features)) cw[g.cluster] += (g.advance - squeezed(r.font, g).second) * small[g.cluster] + thicker;
        auto trackAfter = [&](size_t i) {
            if ((st.tracking == 0 && st.kern.empty()) || i + 1 >= n) return 0.0f;
            const bool word = joinsArabic(p[i]) && joinsArabic(p[i + 1]);  // Arabic joins are not broken
            if (word && !standsApart(p[i])) return 0.0f;
            float by = word ? 0.0f : st.tracking;
            for (const auto& [after, em] : st.kern)
                if (after == paraBase + i) by += em * st.size / 1000;
            return by;
        };

        // How far a tab goes from `at` on its line, to the next stop.
        const auto tabbed = [&](float at) { return st.tab - std::fmod(at, st.tab); };
        const bool stops = st.tab > 0 && p.find(U'\t') != std::u32string::npos;

        // Greedy word wrap in logical order.
        std::vector<std::pair<size_t, size_t>> ranges;
        size_t lineStart = 0;
        float acc = 0;
        size_t i = 0;
        while (i < n) {
            size_t ws = i;
            while (ws < n && isSpace(p[ws])) ++ws;
            size_t we = ws;
            while (we < n && !isSpace(p[we])) ++we;
            float wW = 0, sW = 0;
            for (size_t k = i; k < ws; ++k) sW += stops && p[k] == U'\t' ? tabbed(acc + sW) : cw[k] + trackAfter(k);
            for (size_t k = ws; k < we; ++k) wW += cw[k] + trackAfter(k);
            if (st.maxWidth > 0 && acc > 0 && acc + sW + wW > st.maxWidth) {
                ranges.push_back({lineStart, i});
                lineStart = ws;
                acc = wW;
            } else {
                acc += sW + wW;
            }
            i = we;
        }
        ranges.push_back({lineStart, n});

        for (auto [a, b] : ranges) {
            const size_t whole = b;
            while (b > a && isSpace(p[b - 1])) --b;  // trailing spaces don't count
            Line line{{}, 0, rtlPara, {}, 1};
            if (!st.spans.empty() && b > a) {
                line.tall = 0;
                for (size_t k = a; k < b; ++k) line.tall = std::max(line.tall, tallAt(k));
            }
            std::vector<float> tabs(stops ? b - a : 0);  // counted from where the line begins, whichever side that is
            if (stops) {
                float at = 0;
                for (size_t k = a; k < b; ++k) at += p[k] == U'\t' ? tabs[k - a] = tabbed(at) : cw[k] + trackAfter(k);
            }
            auto runs = levelRuns(lv, fontOf, a, b);
            visualOrder(runs);
            float x = 0;
            std::vector<std::pair<float, float>> sides(b - a, {0.0f, 0.0f});  // the left and the right side of what each code point became
            std::vector<char> led(b - a, 0);                                    // it is the first of them
            const auto stood = [&](size_t k, float left, float right) {
                auto& side = sides[k - a];
                side = led[k - a] ? std::pair{std::min(side.first, left), std::max(side.second, right)} : std::pair{left, right};
                led[k - a] = 1;
            };
            for (const Run& r : runs) {
                const std::vector<Shaped> signs = shape(hbFonts[size_t(r.font)], p, r.a, r.b, r.level & 1, features);
                const bool back = r.level & 1;
                for (size_t gi = 0; gi < signs.size(); ++gi) {
                    const Shaped& g = signs[gi];
                    if (stops && p[g.cluster] == U'\t') {
                        stood(g.cluster, x, x + tabs[g.cluster - a]);
                        x += tabs[g.cluster - a];
                        continue;
                    }
                    const auto [left, less] = squeezed(r.font, g);
                    // The room after a letter lies on the side its next one is on, once for all the signs it became.
                    const bool edge = back ? gi == 0 || signs[gi - 1].cluster != g.cluster : gi + 1 == signs.size() || signs[gi + 1].cluster != g.cluster;
                    const size_t next = back ? (gi ? signs[gi - 1].cluster : r.b) : (gi + 1 < signs.size() ? signs[gi + 1].cluster : r.b);
                    const float room = edge && next > g.cluster ? trackAfter(next - 1) : 0.0f, from = x;
                    if (back) x += room;
                    PlacedGlyph pg;
                    pg.glyph = g.glyph;
                    pg.scale = small[g.cluster];
                    pg.span = looks[g.cluster];
                    pg.x = x + (g.dx - left) * pg.scale;
                    pg.y = -g.dy * pg.scale - (pg.span < 0 ? 0.0f : st.spans[size_t(pg.span)].raise);
                    pg.cluster = g.cluster;
                    pg.paragraph = int(pi);
                    pg.order = orderBase + int(g.cluster);
                    pg.rtl = r.level & 1;
                    pg.font = r.font;
                    line.g.push_back(pg);
                    x += (g.advance - less) * pg.scale + thicker + (back ? 0.0f : room);
                    stood(g.cluster, from, x);
                }
            }
            line.width = x;
            for (const Run& r : runs)
                for (size_t k = r.a; k < r.b;) {  // letters that became one sign share its width
                    size_t end = k + 1;
                    while (end < r.b && !led[end - a]) ++end;
                    const auto [left, right] = sides[k - a];
                    const float each = (right - left) / float(end - k);
                    for (size_t j = 0; j < end - k; ++j) {
                        const float from = (r.level & 1) ? right - each * float(j) : left + each * float(j);
                        line.stands.push_back({paraBase + k + j, from, (r.level & 1) ? from - each : from + each, tallAt(k + j)});
                    }
                    k = end;
                }
            {
                const float way = rtlPara ? -1.0f : 1.0f;
                float at = rtlPara ? 0.0f : x;
                for (size_t k = b; k < whole; ++k) {  // the spaces at the end of the line, past it
                    line.stands.push_back({paraBase + k, at, at + way * cw[k], tallAt(k)});
                    at += way * cw[k];
                }
                if (whole == n) {  // the end of the paragraph
                    if (b == whole && b > a)
                        for (const Stand& o : line.stands)
                            if (o.index == paraBase + b - 1) at = o.second;
                    line.stands.push_back({paraBase + n, at, at, n ? tallAt(n - 1) : 1.0f});
                }
            }
            lines.push_back(std::move(line));
        }
        orderBase += int(n);
    }
    L.clusters = orderBase;
    L.lines = int(lines.size());

    float blockW = st.maxWidth > 0 ? st.maxWidth : 0;
    for (auto& l : lines) blockW = std::max(blockW, l.width);
    L.width = blockW;
    std::vector<float> runs(lines.size());  // where each line runs: the room above it is that of its largest letters
    for (size_t li = 0; li < lines.size(); ++li) runs[li] = li ? runs[li - 1] + lineH * lines[li].tall : ascender * lines[li].tall;
    L.height = lines.empty() ? 0 : runs.back() + descender * lines.back().tall;
    for (size_t li = 0; li < lines.size(); ++li) {
        Line& l = lines[li];
        Align a = st.align;
        if (a == Align::Start) a = l.rtl ? Align::Right : Align::Left;
        if (a == Align::End) a = l.rtl ? Align::Left : Align::Right;
        const float off = a == Align::Left ? 0 : a == Align::Right ? blockW - l.width : (blockW - l.width) * 0.5f;
        const float baseline = runs[li];
        L.rules.push_back({off, baseline, l.width});
        for (const Stand& o : l.stands) {
            if (L.spots.size() <= o.index) L.spots.resize(o.index + 1);
            L.spots[o.index] = {{{off + o.first, baseline - ascender * o.tall}, {off + o.first, baseline + descender * o.tall}}, {{off + o.second, baseline - ascender * o.tall}, {off + o.second, baseline + descender * o.tall}}};
        }
        for (auto& g : l.g) {
            g.x += off;
            g.y += baseline;
            L.glyphs.push_back(g);
        }
    }
    return L;
}

using Mask = std::vector<float>;

void blitBitmap(Mask& m, int W, int H, const FT_Bitmap& bm, int x0, int y0) {
    for (unsigned y = 0; y < bm.rows; ++y) {
        const int yy = y0 + int(y);
        if (yy < 0 || yy >= H) continue;
        const unsigned char* src = bm.buffer + long(y) * bm.pitch;
        for (unsigned x = 0; x < bm.width; ++x) {
            const int xx = x0 + int(x);
            if (xx < 0 || xx >= W) continue;
            float& d = m[size_t(yy) * W + xx];
            d = std::max(d, src[x] / 255.0f);  // max: overlapping joined Arabic letters leave no seams
        }
    }
}

void boxBlur(Mask& m, int W, int H, int r) {
    if (r <= 0) return;
    Mask tmp(m.size());
    const float inv = 1.0f / float(2 * r + 1);
    for (int y = 0; y < H; ++y) {
        float acc = 0;
        for (int x = -r; x <= r; ++x) acc += m[size_t(y) * W + std::clamp(x, 0, W - 1)];
        for (int x = 0; x < W; ++x) {
            tmp[size_t(y) * W + x] = acc * inv;
            acc += m[size_t(y) * W + std::min(x + r + 1, W - 1)] - m[size_t(y) * W + std::max(x - r, 0)];
        }
    }
    for (int x = 0; x < W; ++x) {
        float acc = 0;
        for (int y = -r; y <= r; ++y) acc += tmp[size_t(std::clamp(y, 0, H - 1)) * W + x];
        for (int y = 0; y < H; ++y) {
            m[size_t(y) * W + x] = acc * inv;
            acc += tmp[size_t(std::min(y + r + 1, H - 1)) * W + x] - tmp[size_t(std::max(y - r, 0)) * W + x];
        }
    }
}

void over(float* d, Color c, float cov) {
    const float a = c.a * cov;
    if (a <= 0) return;
    const float k = 1 - a;
    d[0] = c.r * a + d[0] * k;
    d[1] = c.g * a + d[1] * k;
    d[2] = c.b * a + d[2] * k;
    d[3] = a + d[3] * k;
}

} // namespace

// Raised and lowered letters are smaller ones, and the plate, the lines and the shadow stay the size they were given.
TextStyle settled(TextStyle st) {
    if (st.script == TextStyle::Script::Normal) return st;
    st.baseline += st.script == TextStyle::Script::Super ? st.size * 0.33f : -st.size * 0.17f;
    st.size *= 0.583f;
    st.script = TextStyle::Script::Normal;
    return st;
}

std::string kernMoved(const std::string& kern, const std::string& before, const std::string& after) {
    if (kern.empty()) return kern;
    std::u32string a = utf8To32(before), b = utf8To32(after);
    std::erase(a, U'\r'), std::erase(b, U'\r');
    const size_t least = std::min(a.size(), b.size());
    size_t head = 0, tail = 0;
    while (head < least && a[head] == b[head]) ++head;
    while (tail < least - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) ++tail;
    std::vector<std::pair<size_t, float>> out;
    for (auto [i, v] : kernFrom(kern)) {
        if (i < head) out.emplace_back(i, v);
        else if (i >= a.size() - tail) out.emplace_back(i + b.size() - a.size(), v);
    }
    return kernText(out);
}

std::string looksMoved(const std::string& looks, const std::string& before, const std::string& after) {
    if (looks.empty()) return looks;
    std::u32string a = utf8To32(before), b = utf8To32(after);
    std::erase(a, U'\r'), std::erase(b, U'\r');
    const size_t least = std::min(a.size(), b.size());
    size_t head = 0, tail = 0;
    while (head < least && a[head] == b[head]) ++head;
    while (tail < least - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) ++tail;
    const size_t end = a.size() - tail;  // [head, end) went, and as much as [head, b.size() - tail) came
    const auto along = [&](size_t i) { return i + b.size() - a.size(); };
    auto all = looksFrom(looks);
    for (Look& l : all) {
        l.from = l.from < head ? l.from : l.from >= end && (l.from > 0 || end > 0) ? along(l.from) : l.from <= head ? l.from : along(end);
        l.to = l.to >= end ? along(l.to) : l.to <= head ? l.to : head;
    }
    return lookText(std::move(all));
}

Result<Layout> layout(const TextStyle& asked) {
    const TextStyle st = settled(asked);
    const std::string path = resolveFont(st.family, st.weight, st.italic);
    if (path.empty()) return makeError("no font found for '" + st.family + "'");
    std::lock_guard lock(g_mutex);
    return layoutLocked(st, path);
}

namespace {

bool shadowed(const TextStyle& st) {
    return st.shadow.a > 0 && (st.shadowBlur > 0 || st.shadowOffset.x != 0 || st.shadowOffset.y != 0);
}

// How far a shadow reaches from the letter that throws it.
float shadowReach(const TextStyle& st) {
    return shadowed(st) ? st.shadowBlur * 1.5f + std::max(std::abs(st.shadowOffset.x), std::abs(st.shadowOffset.y)) : 0.0f;
}

float largest(const TextStyle& st) {
    float most = 1;
    for (const Span& o : st.spans) most = std::max(most, o.times + std::abs(o.raise) / std::max(1.0f, st.size) * 2);
    return most;
}

Block blockOf(const TextStyle& st, const Layout& L) {
    const int pad = int(std::ceil(std::max(std::max(0.0f, st.strokeWidth) + std::max(0.0f, st.stroke2Width) + st.size * 0.5f * largest(st) + shadowReach(st) + std::abs(st.baseline), st.behind.a > 0 ? st.behindRoom + 2 : 0.0f)));
    return {std::max(1, int(std::ceil(L.width)) + 2 * pad), std::max(1, int(std::ceil(L.height)) + 2 * pad), pad};
}

} // namespace

Result<Block> measure(const TextStyle& asked) {
    const TextStyle st = settled(asked);
    auto l = layout(st);
    if (!l) return l.error();
    return blockOf(st, l.value());
}

Result<Image> render(const TextStyle& asked, Vec2* origin, const Part* part) {
    const TextStyle st = settled(asked);
    const std::string path = resolveFont(st.family, st.weight, st.italic);
    if (path.empty()) return makeError("no font found for '" + st.family + "'");
    std::lock_guard lock(g_mutex);
    auto lr = layoutLocked(st, path);
    if (!lr) return lr.error();
    const Layout& L = lr.value();
    // A font with no italic of its own is leaned over.
    const bool upright = st.italic && fonts_os::match(st.family, std::clamp(st.weight, 100, 900), false) == path;
    std::vector<FT_Face> faces;
    for (const auto& fp : L.fonts) {
        FT_Face f = lib().font(fp).value()->ft;
        FT_Set_Char_Size(f, 0, FT_F26Dot6(std::lround(st.size * 64)), 72, 72);
        faces.push_back(f);
    }

    const bool hasShadow = shadowed(st);
    const float sw = std::max(0.0f, st.strokeWidth);
    const Block block = blockOf(st, L);
    Part p{0, 0, block.width, block.height};
    if (part) {
        const int reach = int(std::ceil(shadowReach(st))) + 1;
        p = {std::clamp(part->x0 - reach, 0, block.width - 1), std::clamp(part->y0 - reach, 0, block.height - 1), 0, 0};
        p.x1 = std::clamp(part->x1 + reach, p.x0 + 1, block.width);
        p.y1 = std::clamp(part->y1 + reach, p.y0 + 1, block.height);
    }
    const int W = p.x1 - p.x0, H = p.y1 - p.y0;
    const float left = float(block.pad - p.x0), top = float(block.pad - p.y0);
    if (origin) *origin = Vec2(left, top);
    Mask fill(size_t(W) * H, 0.0f), stroke;
    // Words of another colour are kept apart, each colour by itself; `plain` is what is left for the text's own.
    std::vector<Mask> tints(st.spans.size());
    Mask plain;
    if (std::any_of(st.spans.begin(), st.spans.end(), [](const Span& o) { return o.fill.has_value(); })) plain.assign(size_t(W) * H, 0.0f);
    std::vector<char> leans(st.spans.size(), 0);
    for (size_t i = 0; i < st.spans.size(); ++i) {
        const Span& o = st.spans[i];
        if (!(o.italic < 0 ? st.italic : o.italic != 0)) continue;
        const std::string own = spanPath(st, o);
        leans[i] = fonts_os::match(o.family.empty() ? st.family : o.family, std::clamp(o.weight ? o.weight : st.weight, 100, 900), false) == (own.empty() ? path : own);
    }
    if (sw > 0) stroke.assign(size_t(W) * H, 0.0f);
    const float sw2 = std::max(0.0f, st.stroke2Width);
    Mask around;
    if (sw2 > 0) around.assign(size_t(W) * H, 0.0f);
    using At = TextStyle::StrokeAt;

    FT_Stroker stroker = nullptr, wide = nullptr;
    if (sw > 0) {
        FT_Stroker_New(lib().ft, &stroker);
        FT_Stroker_Set(stroker, FT_Fixed(std::lround((st.strokeAt == At::Center ? sw / 2 : sw) * 64)), FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
    }
    if (sw2 > 0) {
        FT_Stroker_New(lib().ft, &wide);
        FT_Stroker_Set(wide, FT_Fixed(std::lround(((st.strokeAt == At::Outer ? sw : st.strokeAt == At::Center ? sw / 2 : 0) + sw2) * 64)), FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
    }
    const float most = largest(st);
    const float limit = std::clamp(st.reveal, 0.0f, 1.0f) * float(L.clusters);
    for (const PlacedGlyph& g : L.glyphs) {
        if (float(g.order) >= limit - 1e-4f) continue;
        const float px = left + g.x, py = top + g.y - st.baseline;
        // A line far above or below the part asked for: no need to draw its letters to find that out.
        if (part && (py < -4.0f * st.size * most - sw || py > float(H) + 4.0f * st.size * most + sw)) continue;
        FT_Face face = faces[size_t(g.font)];
        if (FT_Load_Glyph(face, g.glyph, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0) continue;
        FT_Glyph glyph = nullptr;
        if (FT_Get_Glyph(face->glyph, &glyph) != 0) continue;
        const float fx = std::floor(px), fy = std::floor(py);
        FT_Vector delta{FT_Pos(std::lround((px - fx) * 64)), FT_Pos(-std::lround((py - fy) * 64))};
        if (glyph->format == FT_GLYPH_FORMAT_OUTLINE && st.bolder) (void)FT_Outline_Embolden(&reinterpret_cast<FT_OutlineGlyph>(glyph)->outline, FT_Pos(std::lround(st.size * kThicker * 64)));
        const bool lean = g.span < 0 ? st.italic && upright : leans[size_t(g.span)] != 0;
        FT_Matrix shape{FT_Fixed(std::lround(g.scale * 65536)), FT_Fixed(lean ? std::lround(g.scale * 0.21f * 65536) : 0), 0, FT_Fixed(std::lround(g.scale * 65536))};
        FT_Glyph_Transform(glyph, g.scale != 1 || lean ? &shape : nullptr, &delta);
        if (wide) {
            FT_Glyph sg = nullptr;
            if (FT_Glyph_Copy(glyph, &sg) == 0) {
                if (FT_Glyph_Stroke(&sg, wide, 1) == 0 && FT_Glyph_To_Bitmap(&sg, FT_RENDER_MODE_NORMAL, nullptr, 1) == 0) {
                    auto* bg = reinterpret_cast<FT_BitmapGlyph>(sg);
                    blitBitmap(around, W, H, bg->bitmap, int(fx) + bg->left, int(fy) - bg->top);
                }
                FT_Done_Glyph(sg);
            }
        }
        if (stroker) {
            FT_Glyph sg = nullptr;
            if (FT_Glyph_Copy(glyph, &sg) == 0) {
                if (FT_Glyph_Stroke(&sg, stroker, 1) == 0 && FT_Glyph_To_Bitmap(&sg, FT_RENDER_MODE_NORMAL, nullptr, 1) == 0) {
                    auto* bg = reinterpret_cast<FT_BitmapGlyph>(sg);
                    blitBitmap(stroke, W, H, bg->bitmap, int(fx) + bg->left, int(fy) - bg->top);
                }
                FT_Done_Glyph(sg);
            }
        }
        if (FT_Glyph_To_Bitmap(&glyph, FT_RENDER_MODE_NORMAL, nullptr, 1) == 0) {
            auto* bg = reinterpret_cast<FT_BitmapGlyph>(glyph);
            blitBitmap(fill, W, H, bg->bitmap, int(fx) + bg->left, int(fy) - bg->top);
            if (!plain.empty()) {
                const bool own = g.span >= 0 && st.spans[size_t(g.span)].fill.has_value();
                Mask& to = own ? tints[size_t(g.span)] : plain;
                if (to.empty()) to.assign(size_t(W) * H, 0.0f);
                blitBitmap(to, W, H, bg->bitmap, int(fx) + bg->left, int(fy) - bg->top);
            }
        }
        FT_Done_Glyph(glyph);
    }
    if (stroker) FT_Stroker_Done(stroker);
    if (wide) FT_Stroker_Done(wide);
    const bool someRuled = std::ranges::any_of(st.spans, [](const Span& s) { return s.underline >= 0 || s.strike >= 0; });
    if (st.underline || st.strike || someRuled) {
        const float thick = std::max(1.0f, st.size * 0.055f);
        const auto rule = [&](float x0, float x1, float y, int span = -1) {
            Mask* own = !plain.empty() && span >= 0 && st.spans[size_t(span)].fill ? &tints[size_t(span)] : nullptr;
            if (own && own->empty()) own->assign(size_t(W) * H, 0.0f);
            Mask& tint = own ? *own : plain;
            const float a = left + x0, b = left + x1, t = top + y - st.baseline - thick / 2, u = t + thick;
            for (int yy = std::max(0, int(std::floor(t))); yy < std::min(H, int(std::ceil(u))); ++yy) {
                const float cover = std::min(u, float(yy + 1)) - std::max(t, float(yy));
                for (int xx = std::max(0, int(std::floor(a))); xx < std::min(W, int(std::ceil(b))); ++xx) {
                    fill[size_t(yy) * W + xx] = std::max(fill[size_t(yy) * W + xx], std::clamp(cover, 0.0f, 1.0f));
                    if (!tint.empty()) tint[size_t(yy) * W + xx] = std::max(tint[size_t(yy) * W + xx], std::clamp(cover, 0.0f, 1.0f));
                }
            }
        };
        if (someRuled) {  // letter by letter: some are ruled and some are not
            const size_t letters = L.spots.empty() ? 0 : L.spots.size() - 1, shown = size_t(std::lround(double(letters) * std::clamp(st.reveal, 0.0f, 1.0f)));
            for (size_t i = 0; i < shown; ++i) {
                const Spot& at = L.spots[i];
                const float x0 = std::min(at.first[0].x, at.second[0].x), x1 = std::max(at.first[0].x, at.second[0].x);
                const auto line = std::ranges::find_if(L.rules, [&](const Layout::Rule& l) { return l.baseline > at.first[0].y && l.baseline < at.first[1].y; });
                if (x1 <= x0 || line == L.rules.end()) continue;
                const auto span = std::ranges::find_if(st.spans, [i](const Span& s) { return i >= s.from && i < s.to; });
                const int which = span == st.spans.end() ? -1 : int(span - st.spans.begin());
                if (which >= 0 && span->underline >= 0 ? span->underline : int(st.underline)) rule(x0, x1, line->baseline + st.size * 0.12f, which);
                if (which >= 0 && span->strike >= 0 ? span->strike : int(st.strike)) rule(x0, x1, line->baseline - st.size * 0.28f, which);
            }
        } else for (const Layout::Rule& l : L.rules) {
            const float end = l.x + l.width * std::clamp(st.reveal, 0.0f, 1.0f);
            if (st.underline) rule(l.x, end, l.baseline + st.size * 0.12f);
            if (st.strike) rule(l.x, end, l.baseline - st.size * 0.28f);
        }
    }
    if (sw > 0 && st.strokeAt == At::Outer)  // stroke ring + glyph body = the outlined shape (stroke sits outside the fill)
        for (size_t i = 0; i < stroke.size(); ++i) stroke[i] = std::max(stroke[i], fill[i]);
    if (sw > 0 && st.strokeAt == At::Inner)
        for (size_t i = 0; i < stroke.size(); ++i) stroke[i] = std::min(stroke[i], fill[i]);
    if (sw2 > 0)
        for (size_t i = 0; i < around.size(); ++i) around[i] = std::max(around[i], fill[i]);

    Image img(W, H);
    if (st.behind.a > 0) {  // the plate: as large as the words and the room round them, its corners round
        const float x0 = left - st.behindRoom, y0 = top - st.behindRoom, x1 = left + L.width + st.behindRoom, y1 = top + L.height + st.behindRoom;
        const float radius = std::clamp(st.behindRadius, 0.0f, std::min(x1 - x0, y1 - y0) / 2), cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hw = (x1 - x0) / 2 - radius, hh = (y1 - y0) / 2 - radius;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float dx = std::abs(float(x) + 0.5f - cx) - hw, dy = std::abs(float(y) + 0.5f - cy) - hh;
                const float far = std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) + std::min(std::max(dx, dy), 0.0f) - radius;
                over(img.data() + (size_t(y) * W + x) * 4, st.behind, std::clamp(0.5f - far, 0.0f, 1.0f));
            }
    }
    if (hasShadow) {
        const Mask& src = sw2 > 0 ? around : sw > 0 && st.strokeAt == At::Outer ? stroke : fill;
        Mask sh(src.size(), 0.0f);
        const int ox = int(std::lround(st.shadowOffset.x)), oy = int(std::lround(st.shadowOffset.y));
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const int sx = x - ox, sy = y - oy;
                if (sx >= 0 && sy >= 0 && sx < W && sy < H) sh[size_t(y) * W + x] = src[size_t(sy) * W + sx];
            }
        // Three box passes ~ Gaussian with sigma = blur / 2.
        const int r = int(std::lround(st.shadowBlur * 0.5f));
        for (int k = 0; k < 3; ++k) boxBlur(sh, W, H, r);
        for (size_t i = 0; i < sh.size(); ++i) over(img.data() + i * 4, st.shadow, sh[i]);
    }
    float* d = img.data();
    // Where along its way a coloured fill is at a pixel: from 0 at one edge of the words to 1 at the other.
    const float turn = st.paintAngle * 3.14159265f / 180, ux = std::cos(turn), uy = std::sin(turn), midX = left + L.width / 2, midY = top + L.height / 2;
    const float half = st.paint == TextStyle::Paint::Radial ? std::max(1.0f, std::max(L.width, L.height) / 2) : std::max(1.0f, (std::abs(ux) * L.width + std::abs(uy) * L.height) / 2);
    const auto colourAt = [&](size_t i) {
        if (st.paint == TextStyle::Paint::Solid) return st.fill;
        const float x = float(i % size_t(W)) + 0.5f - midX, y = float(i / size_t(W)) + 0.5f - midY;
        const float k = std::clamp(st.paint == TextStyle::Paint::Radial ? std::hypot(x, y) / half : (x * ux + y * uy) / half * 0.5f + 0.5f, 0.0f, 1.0f);
        return Color(st.fill.r + (st.fill2.r - st.fill.r) * k, st.fill.g + (st.fill2.g - st.fill.g) * k, st.fill.b + (st.fill2.b - st.fill.b) * k, st.fill.a + (st.fill2.a - st.fill.a) * k);
    };
    for (size_t i = 0; i < fill.size(); ++i, d += 4) {
        if (sw2 > 0) over(d, st.stroke2, around[i]);
        if (sw > 0 && st.strokeAt == At::Outer) over(d, st.stroke, stroke[i]);
        if (plain.empty()) {
            if (fill[i] > 0) over(d, colourAt(i), fill[i]);
        } else {
            if (plain[i] > 0) over(d, colourAt(i), plain[i]);
            for (size_t k = 0; k < tints.size(); ++k)
                if (!tints[k].empty() && tints[k][i] > 0) over(d, *st.spans[k].fill, tints[k][i]);
        }
        if (sw > 0 && st.strokeAt != At::Outer) over(d, st.stroke, stroke[i]);
    }
    return img;
}

} // namespace qd::text
