// Text set as painters set it: every letter may have a look of its own, lines are filled to both edges with Arabic letters
// stretched where a calligrapher would, and what comes out is outlines, so that it can be bent, filled or kept as a shape.
// FriBidi finds the directions, HarfBuzz the glyphs and FreeType their outlines.
#include "qd/photo/Type.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <fribidi.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H
#include <hb-ot.h>
#include <hb.h>

#include "Hyphens.h"
#include "qd/photo/Paint.h"
#include "qd/text/Text.h"

namespace qd::photo {
namespace {

std::mutex g_mutex;  // FreeType's faces serve one at a time

struct Curve { char kind; Point a, b, c; };  // m, l, q, c; in ems, y up
struct Face {
    FT_Face ft = nullptr;
    hb_font_t* hb = nullptr;
    float em = 1000, ascent = 0.8f, descent = 0.2f;  // these and the rest in ems
    float high = 0.72f, capital = 0.7f, deepest = 0.25f;  // of the letter d; of a capital; how far down anything goes
    float under = 0.159f, thick = 0.073f, through = 0.26f, throughThick = 0.05f;  // the lines under and through
    std::map<std::pair<unsigned, bool>, std::vector<Curve>> outlines;
};
struct Faces {
    FT_Library lib = nullptr;
    std::map<std::string, Face> all;
    Faces() { FT_Init_FreeType(&lib); }
    // One file may hold every weight between two: each asked for is a face of its own.
    Face* at(const std::string& path, int weight) {
        const std::string key = path + "#" + (varies(path) ? std::to_string(weight) : std::string());
        if (const auto it = all.find(key); it != all.end()) return it->second.ft ? &it->second : nullptr;
        Face& f = all[key];
        if (path.empty() || FT_New_Face(lib, path.c_str(), 0, &f.ft) != 0) { f.ft = nullptr; return nullptr; }
        hb_blob_t* blob = hb_blob_create_from_file(path.c_str());
        hb_face_t* face = hb_face_create(blob, 0);
        f.hb = hb_font_create(face);
        f.em = static_cast<float>(std::max(1u, hb_face_get_upem(face)));
        if (varies(path)) {
            FT_MM_Var* var = nullptr;
            if (FT_Get_MM_Var(f.ft, &var) == 0) {
                std::vector<FT_Fixed> at_(var->num_axis);
                for (FT_UInt i = 0; i < var->num_axis; ++i) at_[i] = var->axis[i].tag == FT_MAKE_TAG('w', 'g', 'h', 't') ? std::clamp<FT_Fixed>(static_cast<FT_Fixed>(weight) * 65536, var->axis[i].minimum, var->axis[i].maximum) : var->axis[i].def;
                FT_Set_Var_Design_Coordinates(f.ft, var->num_axis, at_.data());
                FT_Done_MM_Var(lib, var);
            }
            const hb_variation_t v{HB_TAG('w', 'g', 'h', 't'), static_cast<float>(weight)};
            hb_font_set_variations(f.hb, &v, 1);
        }
        hb_font_set_scale(f.hb, 65536, 65536);  // positions in 1/65536 of an em
        hb_font_extents_t e{};
        if (hb_font_get_h_extents(f.hb, &e) && e.ascender > 0) { f.ascent = static_cast<float>(e.ascender) / 65536; f.descent = static_cast<float>(-e.descender) / 65536; }
        const auto tall = [&](FT_ULong c) { const FT_UInt g = FT_Get_Char_Index(f.ft, c); return g && FT_Load_Glyph(f.ft, g, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP) == 0 ? static_cast<float>(f.ft->glyph->metrics.horiBearingY) / f.em : 0.0f; };
        const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(f.ft, FT_SFNT_OS2));
        f.capital = os2 && os2->version >= 2 && os2->version != 0xFFFF && os2->sCapHeight > 0 ? static_cast<float>(os2->sCapHeight) / f.em : tall(U'H') > 0 ? tall(U'H') : 0.7f;
        f.high = tall(U'd') > 0 ? tall(U'd') : f.capital;
        if (f.ft->bbox.yMin < 0) f.deepest = static_cast<float>(-f.ft->bbox.yMin) / f.em;
        if (f.ft->underline_thickness > 0) { f.under = static_cast<float>(-f.ft->underline_position) / f.em; f.thick = static_cast<float>(f.ft->underline_thickness) / f.em; }
        if (os2 && os2->version != 0xFFFF && os2->yStrikeoutSize > 0) { f.through = static_cast<float>(os2->yStrikeoutPosition) / f.em; f.throughThick = static_cast<float>(os2->yStrikeoutSize) / f.em; }
        hb_face_destroy(face);
        hb_blob_destroy(blob);
        return &f;
    }

private:
    bool varies(const std::string& path) {
        const auto [it, fresh] = m_varies.try_emplace(path, false);
        if (!fresh || path.empty()) return it->second;
        FT_Face face = nullptr;
        if (FT_New_Face(lib, path.c_str(), 0, &face) != 0) return false;
        FT_MM_Var* var = nullptr;
        if (FT_HAS_MULTIPLE_MASTERS(face) && FT_Get_MM_Var(face, &var) == 0) {
            for (FT_UInt i = 0; i < var->num_axis; ++i) it->second = it->second || var->axis[i].tag == FT_MAKE_TAG('w', 'g', 'h', 't');
            FT_Done_MM_Var(lib, var);
        }
        FT_Done_Face(face);
        return it->second;
    }
    std::map<std::string, bool> m_varies;
};
Faces& faces() { static Faces* f = new Faces(); return *f; }  // kept to the end of the program

const std::vector<Curve>& outlineOf(Face& f, unsigned glyph, bool bolder) {
    const auto [it, fresh] = f.outlines.try_emplace({glyph, bolder});
    if (!fresh || FT_Load_Glyph(f.ft, glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP) != 0 || f.ft->glyph->format != FT_GLYPH_FORMAT_OUTLINE) return it->second;
    FT_Outline& o = f.ft->glyph->outline;
    if (bolder) { const auto by = static_cast<FT_Pos>(f.em / 36); FT_Outline_Embolden(&o, by); FT_Outline_Translate(&o, -by / 2, -by / 2); }
    struct Into { std::vector<Curve>* v; float em; } into{&it->second, f.em};
    const auto at = [](const FT_Vector* p, void* u) { const float em = static_cast<Into*>(u)->em; return Point{static_cast<float>(p->x) / em, static_cast<float>(p->y) / em}; };
    static const auto point = at;
    FT_Outline_Funcs funcs{};
    funcs.move_to = [](const FT_Vector* p, void* u) { static_cast<Into*>(u)->v->push_back({'m', point(p, u), {}, {}}); return 0; };
    funcs.line_to = [](const FT_Vector* p, void* u) { static_cast<Into*>(u)->v->push_back({'l', point(p, u), {}, {}}); return 0; };
    funcs.conic_to = [](const FT_Vector* q, const FT_Vector* p, void* u) { static_cast<Into*>(u)->v->push_back({'q', point(q, u), point(p, u), {}}); return 0; };
    funcs.cubic_to = [](const FT_Vector* q, const FT_Vector* r, const FT_Vector* p, void* u) { static_cast<Into*>(u)->v->push_back({'c', point(q, u), point(r, u), point(p, u)}); return 0; };
    FT_Outline_Decompose(&o, &funcs, &into);
    return it->second;
}

std::u32string lettersIn(std::string_view s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        uint32_t c = static_cast<uint8_t>(s[i]);
        const int more = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        c = more == 0 ? c : more == 1 ? c & 0x1F : more == 2 ? c & 0x0F : c & 0x07;
        ++i;
        for (int k = 0; k < more && i < s.size(); ++k, ++i) c = c << 6 | (static_cast<uint8_t>(s[i]) & 0x3F);
        out.push_back(c);
    }
    return out;
}

constexpr char32_t kBreak = 0x2028;  // a line ends here, its paragraph does not
bool isSpace(char32_t c) { return c == U' ' || c == U'\t' || c == 0x3000; }
bool isMark(char32_t c) { return (c >= 0x064B && c <= 0x065F) || c == 0x0670 || (c >= 0x06D6 && c <= 0x06ED && c != 0x06DD && c != 0x06DE) || (c >= 0x0300 && c <= 0x036F) || (c >= 0x0610 && c <= 0x061A); }
bool isArabic(char32_t c) { return (c >= 0x0620 && c <= 0x064A) || (c >= 0x066E && c <= 0x06D3) || (c >= 0x0750 && c <= 0x077F) || (c >= 0x08A0 && c <= 0x08C7); }
bool joinsNext(char32_t c) {  // a letter that holds hands with the one after it
    if (c == 0x0640) return true;
    if (!isArabic(c) || c == 0x0621) return false;
    for (const char32_t alone : {0x0622, 0x0623, 0x0624, 0x0625, 0x0627, 0x0629, 0x062F, 0x0630, 0x0631, 0x0632, 0x0648, 0x0649, 0x0671, 0x0672, 0x0673, 0x0675, 0x0676, 0x0677, 0x0688, 0x0689, 0x068A, 0x068B, 0x068C, 0x068D, 0x068E, 0x068F, 0x0690, 0x0691, 0x0692, 0x0693, 0x0694, 0x0695, 0x0696, 0x0697, 0x0698, 0x0699, 0x06C0, 0x06C3, 0x06C4, 0x06C5, 0x06C6, 0x06C7, 0x06C8, 0x06C9, 0x06CA, 0x06CB, 0x06CD, 0x06CF, 0x06D2, 0x06D3, 0x06D5}) if (c == alone) return false;
    return true;
}
bool isLatin(char32_t c) { return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z'); }
bool joinsBefore(char32_t c) { return c == 0x0640 || (isArabic(c) && c != 0x0621); }
bool among(char32_t c, std::u32string_view s) { return s.find(c) != std::u32string_view::npos; }

// How well a stretch sits after letter `a` before `b`, `last` when b ends the word: as calligraphers choose. 0: not here.
int stretchWorth(char32_t a, char32_t b, bool last) {
    if (!joinsNext(a) || !joinsBefore(b)) return 0;
    if (among(a, U"لﻟ") && among(b, U"اأإآٱ")) return 0;  // lam-alef is one letter
    if (a == 0x0640 || b == 0x0640) return 9;
    if (among(a, U"سشصض")) return 8;
    if (last && among(b, U"هةدذ")) return 7;
    if (last && among(b, U"اأإآطظلكگ")) return 6;
    if (among(b, U"ريىزي") && among(a, U"بتثنيئپ")) return 5;
    if (last && among(b, U"وؤعغقف")) return 4;
    return last ? 3 : 2;
}

char32_t upper(char32_t c) {
    if (c >= U'a' && c <= U'z') return c - 32;
    if ((c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) || (c >= 0x430 && c <= 0x44F)) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    if (c >= 0x100 && c <= 0x17F && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x17F) { const bool odd = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E); return (c % 2 == (odd ? 0u : 1u)) ? c - 1 : c; }
    return c;
}
char32_t digit(char32_t c, TextLook::Digits d) {
    int v = -1;
    if (c >= U'0' && c <= U'9') v = static_cast<int>(c - U'0');
    else if (c >= 0x0660 && c <= 0x0669) v = static_cast<int>(c - 0x0660);
    else if (c >= 0x06F0 && c <= 0x06F9) v = static_cast<int>(c - 0x06F0);
    if (v < 0 || d == TextLook::Digits::Asis) return c;
    return static_cast<char32_t>((d == TextLook::Digits::Western ? 0x30 : d == TextLook::Digits::Arabic ? 0x0660 : 0x06F0) + v);
}

std::vector<hb_feature_t> featuresOf(const TextLook& l, bool smallCaps) {
    std::vector<hb_feature_t> out;
    const auto add = [&](std::string_view tag, unsigned v) { if (tag.size() == 4) out.push_back({hb_tag_from_string(tag.data(), 4), v, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END}); };
    if (l.kerning == TextLook::Kerning::None) add("kern", 0);
    if (smallCaps) add("smcp", 1);
    const std::string_view s = l.features;
    for (size_t i = 0; i < s.size();) {
        size_t e = std::min(s.find(' ', i), s.size());
        std::string_view one = s.substr(i, e - i);
        unsigned v = 1;
        if (one.starts_with('-')) { v = 0; one.remove_prefix(1); }
        if (const size_t eq = one.find('='); eq != std::string_view::npos) { v = static_cast<unsigned>(std::strtoul(std::string(one.substr(eq + 1)).c_str(), nullptr, 10)); one = one.substr(0, eq); }
        add(one, v);
        i = e + 1;
    }
    return out;
}
bool has(Face& f, const char* tag) {
    std::array<hb_tag_t, 128> tags{};
    unsigned n = static_cast<unsigned>(tags.size());
    hb_ot_layout_table_get_feature_tags(hb_font_get_face(f.hb), HB_OT_TAG_GSUB, 0, &n, tags.data());
    return std::find(tags.begin(), tags.begin() + n, hb_tag_from_string(tag, 4)) != tags.begin() + n;
}

// One letter as it goes to the shaper.
struct Letter {
    char32_t c = 0;
    size_t from = 0;             // which letter of the text it is, or stretches
    const TextLook* look = nullptr;
    int face = 0;
    float size = 1;              // pixels of an em, small caps and raised figures included
    FriBidiLevel level = 0;
    bool same(const Letter& o) const { return face == o.face && size == o.size && level == o.level && (look == o.look || *look == *o.look); }
};
struct Glyph {
    unsigned id = 0;
    int face = 0;
    size_t letter = 0;           // of the text
    const TextLook* look = nullptr;
    float x = 0, y = 0, size = 1, advance = 0, slot = 0;  // slot: which run it came in, for lines under it
    bool rtl = false;
};

class Setter {
public:
    explicit Setter(const TextSpec& s) : m_spec(s) {}

    Result<TextSet> set(float scale, bool outlines) {
        m_scale = scale;
        const std::u32string all = lettersIn(m_spec.text);
        TextSet out;
        // Every letter's look: the text's own, or its span's.
        std::vector<const TextLook*> looks(all.size() + 1, &m_spec);
        for (const TextSpan& p : m_spec.spans) for (size_t i = p.begin; i < std::min(p.end, all.size()); ++i) looks[i] = &p.look;
        if (!all.empty()) looks.back() = looks[all.size() - 1];

        float y = 0;
        bool first = true;
        size_t para = 0;
        for (size_t at = 0; at <= all.size(); ++para) {
            size_t end = at;
            while (end < all.size() && all[end] != U'\n') ++end;
            TextPara p = m_spec.paras.empty() ? m_spec.para : m_spec.paras[std::min(para, m_spec.paras.size() - 1)];
            if (m_spec.paras.empty() && p.align == "start") p.align = m_spec.align;
            if (!paragraph(all, looks, at, end, p, y, first, out)) return makeError("no font found for '" + m_spec.family + "'");
            at = end + 1;
        }
        out.bottom = out.lines.empty() ? 0 : out.lines.back().bottom;
        if (m_spec.boxWidth > 0) { out.left = 0; out.right = m_spec.boxWidth * scale; if (m_spec.boxHeight > 0) { out.more = out.bottom > m_spec.boxHeight * scale + 0.5f; out.bottom = m_spec.boxHeight * scale; } }
        if (m_spec.vertical) stand(out);
        else if (m_spec.boxWidth > 0 && m_spec.boxHeight > 0) {  // a line that does not stand in the box is not shown
            size_t kept = 0;
            for (size_t i = 0; i < m_glyphs.size(); ++i) if (out.lines[m_lineOf[i]].baseline <= m_spec.boxHeight * scale + 0.5f) { m_glyphs[kept] = m_glyphs[i]; m_lineOf[kept++] = m_lineOf[i]; }
            m_glyphs.resize(kept);
            m_lineOf.resize(kept);
        }
        // What a warp bends: from between a capital and the em down to the lowest any letter of the font goes, over all the lines.
        if (!out.lines.empty() && !m_spec.vertical && m_spec.boxWidth <= 0) {
            const auto of = [&](const TextLook& l) { const int k = faceFor(l, U'H'); return k < 0 ? std::pair{0.85f, 0.25f} : std::pair{(m_faces[static_cast<size_t>(k)]->capital + 1) / 2, m_faces[static_cast<size_t>(k)]->deepest}; };
            float up = 0, low = 0;
            const auto each = [&](const TextLine& t, auto&& fn) { for (size_t i = t.begin; i < std::max(t.end, t.begin + 1); ++i) fn(*looks[std::min(i, looks.size() - 1)]); };
            each(out.lines.front(), [&](const TextLook& l) { up = std::max(up, of(l).first * l.size * l.high * scale); });
            each(out.lines.back(), [&](const TextLook& l) { low = std::max(low, of(l).second * l.size * l.high * scale); });
            out.bendTop = out.lines.front().baseline - up;
            out.bendBottom = out.lines.back().baseline + low;
        } else { out.bendTop = out.top; out.bendBottom = out.bottom; }
        if (outlines) draw(out);
        return out;
    }
    unsigned glyphOf(size_t letter) const { const auto it = std::ranges::find(m_glyphs, letter, &Glyph::letter); return it == m_glyphs.end() ? 0 : it->id; }

private:
    int faceFor(const TextLook& l, char32_t c) {
        const auto key = std::make_tuple(l.family, l.weight, l.italic);
        auto it = m_first.find(key);
        if (it == m_first.end()) it = m_first.emplace(key, index(text::resolveFont(l.family, l.weight, l.italic), l.weight)).first;
        const int own = it->second;
        if (own >= 0 && (l.glyph || c < 32 || FT_Get_Char_Index(m_faces[static_cast<size_t>(own)]->ft, c))) return own;
        const auto other = m_other.find({c, l.weight, l.italic});
        if (other != m_other.end()) return other->second >= 0 ? other->second : own;
        const int f = index(text::fallbackFont(c, l.weight, l.italic), l.weight);
        m_other[{c, l.weight, l.italic}] = f;
        return f >= 0 ? f : own;
    }
    int index(const std::string& path, int weight) {
        Face* f = faces().at(path, weight);
        if (!f) return -1;
        const auto it = std::ranges::find(m_faces, f);
        if (it != m_faces.end()) return static_cast<int>(it - m_faces.begin());
        m_faces.push_back(f);
        return static_cast<int>(m_faces.size()) - 1;
    }

    // Shapes [a, b), runs of one direction, face and look each, and lays them out in the order they are seen.
    std::vector<Glyph> shape(const std::vector<Letter>& v, size_t a, size_t b, float& width) {
        struct Run { size_t a, b; };
        std::vector<Run> runs;
        for (size_t i = a; i < b;) { size_t j = i + 1; while (j < b && v[j].same(v[i])) ++j; runs.push_back({i, j}); i = j; }
        int hi = 0, low = 255;
        for (const Run& r : runs) { hi = std::max<int>(hi, v[r.a].level); if (v[r.a].level & 1) low = std::min<int>(low, v[r.a].level); }
        for (int k = hi; k >= low && k > 0; --k)
            for (size_t i = 0; i < runs.size();) {
                if (v[runs[i].a].level < k) { ++i; continue; }
                size_t j = i;
                while (j < runs.size() && v[runs[j].a].level >= k) ++j;
                std::reverse(runs.begin() + static_cast<std::ptrdiff_t>(i), runs.begin() + static_cast<std::ptrdiff_t>(j));
                i = j;
            }
        std::vector<uint32_t> letters(v.size());
        for (size_t i = 0; i < v.size(); ++i) letters[i] = v[i].c;
        std::vector<Glyph> out;
        float x = 0;
        int slot = 0;
        for (const Run& r : runs) {
            const Letter& l = v[r.a];
            const TextLook& look = *l.look;
            Face& f = *m_faces[static_cast<size_t>(l.face)];
            const bool rtl = l.level & 1;
            hb_buffer_t* buf = hb_buffer_create();
            hb_buffer_add_utf32(buf, letters.data(), static_cast<int>(letters.size()), static_cast<unsigned>(r.a), static_cast<int>(r.b - r.a));
            hb_buffer_set_direction(buf, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
            if (!look.language.empty()) hb_buffer_set_language(buf, hb_language_from_string(look.language.c_str(), -1));
            hb_buffer_guess_segment_properties(buf);
            auto features = featuresOf(look, look.caps == TextLook::Caps::Small && has(f, "smcp"));
            if (m_spec.vertical) features.push_back({HB_TAG('v', 'e', 'r', 't'), 1, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END});
            hb_shape(f.hb, buf, features.data(), static_cast<unsigned>(features.size()));
            unsigned n = 0;
            const hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buf, &n);
            const hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buf, &n);
            const float w = l.size * look.wide / 65536, h = l.size * look.high / 65536, raise = (look.raise + (look.script == TextLook::Script::Super ? look.size * 0.333f : look.script == TextLook::Script::Sub ? -look.size * 0.333f : 0.0f)) * m_scale;
            for (unsigned i = 0; i < n; ++i) {
                const size_t c = info[i].cluster;
                Glyph g{info[i].codepoint, l.face, v[c].from, l.look, x + static_cast<float>(pos[i].x_offset) * w, -static_cast<float>(pos[i].y_offset) * h - raise, l.size, static_cast<float>(pos[i].x_advance) * w, static_cast<float>(slot), rtl};
                const bool lastOfCluster = rtl ? i == 0 || info[i - 1].cluster != c : i + 1 == n || info[i + 1].cluster != c;
                if (lastOfCluster && !isMark(v[c].c)) {
                    size_t next = c + 1;
                    while (next < v.size() && isMark(v[next].c)) ++next;
                    const bool joined = next < v.size() && joinsNext(v[c].c) && joinsBefore(v[next].c);
                    if (!joined) { const float em = look.size * m_scale / 1000; const float more = look.tracking * em + look.kern * em + optical(v, c, next); g.advance += more; if (rtl) g.x += more; }  // letters that hold hands are not pulled apart
                }
                if (look.glyph && !isMark(v[c].c)) { const float was = static_cast<float>(pos[i].x_advance) * w; g.id = look.glyph; g.advance += static_cast<float>(hb_font_get_glyph_h_advance(f.hb, look.glyph)) * w - was; }
                if (look.bolder && !isMark(v[c].c) && !isArabic(v[c].c) && g.advance > 0) g.advance += w * 65536 / 36;  // as much as the letters grew; those that hold hands stay where they were
                if (v[c].c == kBreak) g.advance = 0;
                x += g.advance;
                out.push_back(g);
            }
            hb_buffer_destroy(buf);
            ++slot;
        }
        width = x;
        return out;
    }
    // Optical kerning: the white between two letters is made the same as between two upright stems, by their outlines.
    float optical(const std::vector<Letter>& v, size_t a, size_t b) {
        if (v[a].look->kerning != TextLook::Kerning::Optical || b >= v.size() || isSpace(v[a].c) || isSpace(v[b].c) || isArabic(v[a].c) || isArabic(v[b].c) || !v[a].same(v[b])) return 0;
        Face& f = *m_faces[static_cast<size_t>(v[a].face)];
        const unsigned ga = FT_Get_Char_Index(f.ft, v[a].c), gb = FT_Get_Char_Index(f.ft, v[b].c);
        constexpr int bands = 12;
        const auto side = [&](unsigned g, bool right) {
            std::array<float, bands> s;
            s.fill(right ? -1e3f : 1e3f);
            for (const Curve& k : outlineOf(f, g, false)) for (const Point& p : {k.a, k.kind == 'q' ? k.b : k.a, k.kind == 'c' ? k.c : k.a}) { const int i = std::clamp(static_cast<int>((p.y + 0.25f) * 10), 0, bands - 1); s[static_cast<size_t>(i)] = right ? std::max(s[static_cast<size_t>(i)], p.x) : std::min(s[static_cast<size_t>(i)], p.x); }
            return s;
        };
        const auto l = side(ga, true), r = side(gb, false);
        const float advance = static_cast<float>(hb_font_get_glyph_h_advance(f.hb, ga)) / 65536;
        float white = 0, least = 1e3f;
        int n = 0;
        for (size_t i = 0; i < bands; ++i) if (l[i] > -100 && r[i] < 100) { const float gap = std::min(advance - l[i] + r[i], 0.35f); white += gap; least = std::min(least, gap); ++n; }
        if (!n) return 0;
        return std::clamp((0.13f - (white / static_cast<float>(n) * 0.5f + least * 0.5f)) * 0.6f, -0.12f, 0.06f) * v[a].size * v[a].look->wide;
    }

    bool paragraph(const std::u32string& all, const std::vector<const TextLook*>& looks, size_t from, size_t to, const TextPara& p, float& y, bool& first, TextSet& out) {
        const size_t n = to - from;
        std::vector<Letter> v(n);
        std::vector<FriBidiLevel> levels(n);
        FriBidiParType base = p.way == TextPara::Way::RightToLeft ? FRIBIDI_PAR_RTL : p.way == TextPara::Way::LeftToRight ? FRIBIDI_PAR_LTR : FRIBIDI_PAR_ON;
        std::u32string shown = all.substr(from, n);
        for (size_t i = 0; i < n; ++i) {
            const TextLook& l = *looks[from + i];
            Letter& o = v[i];
            shown[i] = digit(shown[i], l.digits);
            o.look = &l;
            o.from = from + i;
            o.face = faceFor(l, shown[i]);
            if (o.face < 0) return false;
            o.size = l.size * m_scale * (l.script == TextLook::Script::Normal ? 1.0f : 0.583f);
            o.c = shown[i];
            if (l.caps == TextLook::Caps::All) o.c = upper(o.c);
            else if (l.caps == TextLook::Caps::Small && upper(o.c) != o.c && !has(*m_faces[static_cast<size_t>(o.face)], "smcp")) { o.c = upper(o.c); o.size *= 0.7f; }
        }
        if (n) {
            std::vector<FriBidiCharType> types(n);
            std::vector<FriBidiBracketType> brackets(n);
            const auto* chars = reinterpret_cast<const FriBidiChar*>(shown.data());
            fribidi_get_bidi_types(chars, static_cast<FriBidiStrIndex>(n), types.data());
            fribidi_get_bracket_types(chars, static_cast<FriBidiStrIndex>(n), types.data(), brackets.data());
            (void)fribidi_get_par_embedding_levels_ex(types.data(), brackets.data(), static_cast<FriBidiStrIndex>(n), &base, levels.data());
        } else if (base == FRIBIDI_PAR_ON) base = !out.lines.empty() && out.lines.back().rtl ? FRIBIDI_PAR_RTL : FRIBIDI_PAR_LTR;
        const bool rtl = FRIBIDI_IS_RTL(base);
        for (size_t i = 0; i < n; ++i) v[i].level = levels[i];
        // Spaces and marks go with the letter before them, so that nothing joined is taken apart.
        for (size_t i = 1; i < n; ++i) if ((isSpace(v[i].c) || isMark(v[i].c) || v[i].c == 0x200C || v[i].c == 0x200D) && *v[i].look == *v[i - 1].look) v[i].face = v[i - 1].face;

        // How wide each letter is, to find where the lines break.
        std::vector<float> wide(n, 0);
        if (n && m_spec.vertical) for (size_t i = 0; i < n; ++i) wide[i] = isMark(v[i].c) ? 0 : v[i].size * (1 + v[i].look->tracking / 1000);  // one under another
        else if (n) { float w = 0; for (const Glyph& g : shape(v, 0, n, w)) wide[g.letter - from] += g.advance; }
        const float box = (m_spec.vertical ? m_spec.boxWidth > 0 ? m_spec.boxHeight : 0.0f : m_spec.boxWidth) * m_scale, in = (p.left + p.right) * m_scale;
        std::vector<std::pair<size_t, size_t>> ranges;
        std::set<size_t> cut, forced;  // lines that end inside a word
        const bool both = p.fill != TextPara::Fill::No;
        const float squeeze = both ? 0.2f : 0.0f;  // how much of its spaces a line may give up before a word leaves it
        float gaps = 0;
        size_t start = 0;
        float acc = 0;
        for (size_t i = 0; i < n;) {
            size_t word = i;
            while (word < n && isSpace(v[word].c)) ++word;
            size_t end = word;
            while (end < n && !isSpace(v[end].c) && v[end].c != kBreak) ++end;
            float gap = 0, w = 0;
            for (size_t k = i; k < word; ++k) gap += wide[k];
            for (size_t k = word; k < end; ++k) w += wide[k];
            const float room = std::max(1.0f, box - in - (ranges.empty() ? p.first * m_scale : 0));
            const auto trail = [&](size_t k) { return !m_spec.vertical && !isArabic(v[k].c) ? (v[k].look->tracking + v[k].look->kern) * v[k].look->size * m_scale / 1000 : 0.0f; };  // what is put after a letter needs no room at the end
            if (box > 0 && acc > 0 && acc + gap + w - (end > word ? trail(end - 1) : 0.0f) > room + (gaps + gap) * squeeze + 0.01f) {
                size_t part = 0;
                if (p.hyphens && !m_spec.vertical && (both || room - acc > 36 * m_scale)) {  // the most of the word that still fits, with its hyphen
                    size_t a = word, b = end;
                    while (a < b && !isLatin(v[a].c)) ++a;
                    while (b > a && !isLatin(v[b - 1].c)) --b;
                    std::u32string bare;
                    for (size_t k = a; k < b; ++k) bare += v[k].c;
                    const float dash = v[word].size * 0.333f;
                    for (const size_t at : hyphensIn(bare)) { float have = acc + gap + dash; for (size_t k = word; k < a + at; ++k) have += wide[k]; if (have <= room + (gaps + gap) * squeeze) part = a + at; }
                }
                if (part) {
                    cut.insert(ranges.size());
                    ranges.push_back({start, part});
                    start = word = part;
                    w = 0;
                    for (size_t k = word; k < end; ++k) w += wide[k];
                } else { ranges.push_back({start, i}); start = word; }
                acc = gap = gaps = 0;
            }
            // A word too long for any line breaks where it must.
            if (box > 0 && w > room && acc == 0)
                for (size_t k = word; k < end; ++k) { if (acc + wide[k] > room && k > start) { ranges.push_back({start, k}); start = k; acc = 0; } acc += wide[k]; }
            else { acc += gap + w; gaps += gap; }
            i = end;
            if (i < n && v[i].c == kBreak) { ranges.push_back({start, i}); start = ++i; acc = gaps = 0; forced.insert(ranges.size() - 1); }
        }
        ranges.push_back({start, n});

        y += p.before * m_scale;
        for (size_t li = 0; li < ranges.size(); ++li) {
            auto [a, b] = ranges[li];
            const size_t told = b;  // the spaces at its end belong to it, but take no room
            while (b > a && isSpace(v[b - 1].c)) --b;
            const bool last = li + 1 == ranges.size() || forced.contains(li);
            // The tallest letter of a line says how far it is from the one before.
            float up = 0, down = 0, pitch = 0;
            const auto count = [&](const TextLook& l, const Face& f) { up = std::max(up, f.ascent * l.size * l.high * m_scale); down = std::max(down, f.descent * l.size * l.high * m_scale); pitch = std::max(pitch, (l.pitch > 0 ? l.pitch : l.leading * l.size) * m_scale); };
            for (size_t i = a; i < told; ++i) count(*v[i].look, *m_faces[static_cast<size_t>(v[i].face)]);
            if (a == told) { const TextLook& l = *looks[std::min(from + a, looks.size() - 1)]; const int f = faceFor(l, U' '); if (f < 0) return false; count(l, *m_faces[static_cast<size_t>(f)]); }
            float stands = up;  // in a box the first line hangs by its letter d, not by the room the font asks for
            if (first && box > 0) { stands = 0; for (size_t i = a; i < std::max(told, a + 1); ++i) { const TextLook& l = *looks[std::min(from + i, looks.size() - 1)]; const int f = i < n ? v[i].face : faceFor(l, U'd'); if (f >= 0) stands = std::max(stands, m_faces[static_cast<size_t>(f)]->high * l.size * l.high * m_scale); } }
            const float baseline = first ? stands : y + pitch;
            first = false;
            y = baseline;

            const float indent = li == 0 ? p.first * m_scale : 0, room = std::max(0.0f, box - in - indent);
            std::vector<Letter> line(v.begin() + static_cast<std::ptrdiff_t>(a), v.begin() + static_cast<std::ptrdiff_t>(b));
            if (cut.contains(li) && !line.empty()) { Letter dash = line.back(); dash.c = U'-'; line.push_back(dash); }
            float width = 0;
            std::vector<Glyph> glyphs = shape(line, 0, line.size(), width);
            if (box > 0 && !line.empty() && !rtl && !isArabic(line.back().c)) width -= (line.back().look->tracking + line.back().look->kern) * line.back().look->size * m_scale / 1000;
            const bool fills = box > 0 && p.fill != TextPara::Fill::No && (!last || p.fill == TextPara::Fill::All || width > room) && !m_spec.vertical;
            float spare = 0;
            if (fills) {
                if (p.kashida > 0 && width < room) stretch(line, glyphs, width, room, p.kashida);
                size_t gaps = 0;
                for (const Letter& l : line) gaps += isSpace(l.c);
                if (gaps) spare = (room - width) / static_cast<float>(gaps);
                if (spare != 0) { float add = 0; for (Glyph& g : glyphs) { g.x += add; if (g.letter - from < n && isSpace(v[g.letter - from].c)) { g.advance += spare; add += spare; } } width = room; }
            }
            std::string align = p.align;
            if (p.fill != TextPara::Fill::No && last) align = p.fill == TextPara::Fill::Center ? "center" : p.fill == TextPara::Fill::End ? "end" : "start";
            const bool right = align == "right" || (align == "start" && rtl) || (align == "end" && !rtl), middle = align == "center";
            // Point text hangs from where it was put; text in a box keeps to its edges.
            const float edge = p.left * m_scale + (rtl ? 0 : indent);
            const float x0 = box > 0 ? edge + (right ? room - width : middle ? (room - width) / 2 : 0) : right ? -width - (rtl ? indent : 0) : middle ? -width / 2 : indent;
            TextLine t{from + a, from + told, baseline - up, baseline + down, baseline, x0, x0 + width, rtl, {}, {}};
            places(t, glyphs, x0, from + b);
            if (!out.lines.empty() || !glyphs.empty()) { out.left = out.lines.empty() ? t.left : std::min(out.left, t.left); out.right = out.lines.empty() ? t.right : std::max(out.right, t.right); }
            for (Glyph& g : glyphs) { g.x += x0; g.y += baseline; m_glyphs.push_back(g); m_lineOf.push_back(out.lines.size()); }
            out.lines.push_back(std::move(t));
        }
        y += p.after * m_scale;
        return true;
    }

    // Arabic letters reach for one another over the room that is left: one stretch a word, where it suits it best.
    void stretch(std::vector<Letter>& line, std::vector<Glyph>& glyphs, float& width, float room, float share) {
        struct Place { size_t after; int worth; };
        std::vector<Place> places_;
        for (size_t i = 0; i < line.size();) {
            while (i < line.size() && isSpace(line[i].c)) ++i;
            size_t end = i;
            while (end < line.size() && !isSpace(line[end].c)) ++end;
            Place best{0, 0};
            // The name of God keeps its own shape.
            std::u32string word;
            for (size_t k = i; k < end; ++k) if (!isMark(line[k].c)) word += line[k].c;
            if (word.ends_with(U"لله")) { i = end; continue; }
            for (size_t k = i; k < end; ++k) {
                if (isMark(line[k].c)) continue;
                size_t next = k + 1;
                while (next < end && isMark(line[next].c)) ++next;
                if (next >= end) break;
                size_t beyond = next + 1;
                while (beyond < end && isMark(line[beyond].c)) ++beyond;
                if (const int w = stretchWorth(line[k].c, line[next].c, beyond >= end); w > 0 && w >= best.worth) best = {next - 1, w};  // of two alike, the later
            }
            if (best.worth) places_.push_back(best);
            i = end;
        }
        if (places_.empty()) return;
        std::ranges::stable_sort(places_, [](const Place& a, const Place& b) { return a.worth > b.worth; });
        const Letter& any = line[places_.front().after];
        Face& f = *m_faces[static_cast<size_t>(any.face)];
        const unsigned g = FT_Get_Char_Index(f.ft, 0x0640);
        const float one = g ? static_cast<float>(hb_font_get_glyph_h_advance(f.hb, g)) / 65536 * any.size * any.look->wide : 0;
        if (one <= 0.5f) return;
        int left = static_cast<int>((room - width) * std::min(1.0f, share) / one);
        std::vector<int> times(line.size(), 0);
        const int most = share > 0.75f ? 12 : share > 0.4f ? 6 : 3;
        for (int k = 0; k < most && left > 0; ++k) for (const Place& p : places_) { if (left <= 0) break; ++times[p.after]; --left; }
        std::vector<Letter> longer;
        for (size_t i = 0; i < line.size(); ++i) { longer.push_back(line[i]); for (int k = 0; k < times[i]; ++k) { Letter t = line[i]; t.c = 0x0640; longer.push_back(t); } }
        float w = 0;
        std::vector<Glyph> made = shape(longer, 0, longer.size(), w);
        if (w > room + 0.5f) return;
        line = std::move(longer);
        glyphs = std::move(made);
        width = w;
    }

    // Where the caret stands: at the edge of each letter, and inside a ligature a part of the way across it.
    static void places(TextLine& t, const std::vector<Glyph>& glyphs, float x0, size_t inked) {
        const size_t n = t.end - t.begin;
        std::vector<float> l(n, 1e9f), r(n, -1e9f);
        std::vector<bool> rtl(n, t.rtl);
        float x = x0;
        for (const Glyph& g : glyphs) {
            const size_t i = g.letter - t.begin;
            if (i < n) { l[i] = std::min(l[i], x); r[i] = std::max(r[i], x + g.advance); rtl[i] = g.rtl; }
            x += g.advance;
        }
        for (size_t i = 0; i < n; ++i) {  // letters without a glyph of their own share that of the one before
            if (r[i] >= l[i]) {
                size_t j = i + 1;
                while (j < n && r[j] < l[j] && t.begin + j < inked) ++j;
                const float part = (r[i] - l[i]) / static_cast<float>(j - i), a = l[i], b = r[i];
                const bool back = rtl[i];
                for (size_t k = i; k < j; ++k) { const auto q = static_cast<float>(k - i); l[k] = back ? b - part * (q + 1) : a + part * q; r[k] = l[k] + part; rtl[k] = back; }
                i = j - 1;
            } else { const float end = t.rtl ? t.left : t.right; l[i] = r[i] = end; }
        }
        t.places.resize(n + 1);
        for (size_t i = 0; i < n; ++i) t.cells.push_back({l[i], r[i]});
        for (size_t i = 0; i < n; ++i) t.places[i] = rtl[i] ? r[i] : l[i];
        t.places[n] = n ? (rtl[n - 1] ? l[n - 1] : r[n - 1]) : t.rtl ? t.right : t.left;
    }

    void draw(TextSet& out) {
        const float bw = std::max(1.0f, out.right - out.left), bh = std::max(1.0f, out.bendBottom - out.bendTop);
        const bool bends = m_spec.warp.style != "none";
        const auto put = [&](const Colour& c) -> std::vector<Contour>& { if (out.shapes.empty() || out.shapes.back().colour != c) out.shapes.push_back({c, {}}); return out.shapes.back().contours; };
        const auto place = [&](Point p) { return bends ? bent(m_spec.warp, p, out.left, out.bendTop, bw, bh) : p; };
        for (size_t gi = 0; gi < m_glyphs.size(); ++gi) {
            const Glyph& g = m_glyphs[gi];
            const TextLook& l = *g.look;
            std::vector<Contour>& into = put(l.colour);
            const float kx = g.size * l.wide, ky = g.size * l.high;
            const auto at = [&](Point p) { return Point{g.x + (p.x + (l.slanted ? p.y * 0.21f : 0.0f)) * kx, g.y - p.y * ky}; };
            Point pen;
            const auto line = [&](Point to) {  // a bent straight is a curve
                if (bends) { const int k = std::clamp(static_cast<int>(std::hypot(to.x - pen.x, to.y - pen.y) / 6), 1, 40); for (int i = 1; i < k; ++i) { const float q = static_cast<float>(i) / static_cast<float>(k); into.back().push_back(place({pen.x + (to.x - pen.x) * q, pen.y + (to.y - pen.y) * q})); } }
                into.back().push_back(place(to));
                pen = to;
            };
            for (const Curve& k : outlineOf(*m_faces[static_cast<size_t>(g.face)], g.id, l.bolder)) {
                if (k.kind == 'm') { into.emplace_back(); pen = at(k.a); into.back().push_back(place(pen)); continue; }
                if (k.kind == 'l') { line(at(k.a)); continue; }
                const Point p0 = pen, p1 = at(k.a), p2 = at(k.b), p3 = k.kind == 'c' ? at(k.c) : p2;
                const float len = std::hypot(p1.x - p0.x, p1.y - p0.y) + std::hypot(p2.x - p1.x, p2.y - p1.y) + (k.kind == 'c' ? std::hypot(p3.x - p2.x, p3.y - p2.y) : 0.0f);
                const int n = std::clamp(static_cast<int>(std::sqrt(len) * 1.6f) + 1, 2, 48);
                for (int i = 1; i <= n; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(n), u = 1 - t;
                    const Point q = k.kind == 'c' ? Point{u * u * u * p0.x + 3 * u * u * t * p1.x + 3 * u * t * t * p2.x + t * t * t * p3.x, u * u * u * p0.y + 3 * u * u * t * p1.y + 3 * u * t * t * p2.y + t * t * t * p3.y}
                                                 : Point{u * u * p0.x + 2 * u * t * p1.x + t * t * p2.x, u * u * p0.y + 2 * u * t * p1.y + t * t * p2.y};
                    into.back().push_back(place(q));
                }
                pen = k.kind == 'c' ? p3 : p2;
            }
        }
        // The lines under and through: one for as long as the look goes on.
        if (!m_spec.vertical)
            for (size_t i = 0; i < m_glyphs.size();) {
                const TextLook& l = *m_glyphs[i].look;
                size_t j = i;
                float x0 = 1e9f, x1 = -1e9f;
                while (j < m_glyphs.size() && m_lineOf[j] == m_lineOf[i] && *m_glyphs[j].look == l) { x0 = std::min(x0, m_glyphs[j].x); x1 = std::max(x1, m_glyphs[j].x + m_glyphs[j].advance); ++j; }
                const float base = out.lines[m_lineOf[i]].baseline, s = l.size * m_scale;
                const auto bar = [&](float y, float h) {
                    Contour c;
                    const int n = bends ? std::max(2, static_cast<int>((x1 - x0) / 6)) : 1;
                    for (int k = 0; k <= n; ++k) c.push_back(place({x0 + (x1 - x0) * static_cast<float>(k) / static_cast<float>(n), y}));
                    for (int k = n; k >= 0; --k) c.push_back(place({x0 + (x1 - x0) * static_cast<float>(k) / static_cast<float>(n), y + h}));
                    put(l.colour).push_back(std::move(c));
                };
                const Face& f = *m_faces[static_cast<size_t>(m_glyphs[i].face)];
                if (l.underline && x1 > x0) bar(base + s * f.under, std::max(1.0f, s * f.thick));
                if (l.struck && x1 > x0) bar(base - s * f.through, std::max(1.0f, s * f.throughThick));
                i = j;
            }
    }

    // Upright letters one under another, the lines from the right to the left.
    void stand(TextSet& out) {
        float x = m_spec.boxWidth > 0 ? m_spec.boxWidth * m_scale - m_spec.size * m_scale / 2 : 0.0f, bottom = 0;  // in a box from its right side
        for (size_t li = 0, gi = 0; li < out.lines.size(); ++li) {
            TextLine& t = out.lines[li];
            float y = 0;
            const size_t from = gi;
            while (gi < m_glyphs.size() && m_lineOf[gi] == li) ++gi;
            std::vector<Glyph> line(m_glyphs.begin() + static_cast<std::ptrdiff_t>(from), m_glyphs.begin() + static_cast<std::ptrdiff_t>(gi));
            std::ranges::stable_sort(line, {}, &Glyph::letter);
            const float pitch = line.empty() ? m_spec.size * m_spec.leading * m_scale : line.front().look->size * line.front().look->leading * m_scale;
            std::ranges::fill(t.places, 0.0f);
            std::ranges::fill(t.cells, std::array<float, 2>{0, 0});
            for (size_t i = 0; i < line.size(); ++i) {
                Glyph g = line[i];
                const float step = g.size * 1.0f + g.look->tracking / 1000 * g.size;
                if (i > 0 && line[i - 1].letter == g.letter) { g.x = x - g.advance / 2; g.y = y - step + g.size * 0.86f; }
                else { if (g.letter >= t.begin && g.letter - t.begin < t.places.size()) { t.places[g.letter - t.begin] = y; t.cells[g.letter - t.begin] = {y, y + step}; } g.x = x - g.advance / 2; g.y = y + g.size * 0.86f; y += step; }
                m_glyphs[from + i] = g;
            }
            t.left = x - pitch / 2;
            t.right = x + pitch / 2;
            t.top = 0;
            t.bottom = y;
            if (!t.places.empty()) t.places.back() = y;
            for (size_t i = 1; i < t.cells.size(); ++i) if (t.cells[i][1] <= 0) { t.cells[i] = {t.cells[i - 1][1], t.cells[i - 1][1]}; t.places[i] = t.cells[i][0]; }  // joined with the one before
            bottom = std::max(bottom, y);
            x -= pitch;
        }
        if (out.lines.empty()) return;
        out.left = out.lines.back().left;
        out.right = out.lines.front().right;
        out.top = 0;
        out.bottom = bottom;
    }

    const TextSpec& m_spec;
    float m_scale = 1;
    std::vector<Face*> m_faces;
    std::map<std::tuple<std::string, int, bool>, int> m_first;
    std::map<std::tuple<char32_t, int, bool>, int> m_other;
    std::vector<Glyph> m_glyphs;
    std::vector<size_t> m_lineOf;
};
}  // namespace

Result<TextSet> setText(const TextSpec& spec, float scale, bool outlines) {
    const std::lock_guard lock(g_mutex);
    return Setter(spec).set(std::clamp(scale, 0.001f, 1000.0f), outlines);
}

Result<Raster> textRaster(const TextSpec& spec, float scale) {
    Raster out(4);
    if (spec.text.empty()) return out;
    auto set = setText(spec, scale);
    if (!set) return set.error();
    for (const TextShape& s : set->shapes) {
        const Raster in = cover(s.contours, {-60000, -60000, 120000, 120000}, Rule::NonZero, !spec.sharp, 16);
        paintThrough(out, in, s.colour, {});
    }
    return out;
}

std::vector<FontStyle> stylesOf(const std::string& family) {
    std::vector<FontStyle> out;
    std::set<std::string> seen;
    constexpr std::array<const char*, 9> names{"Thin", "ExtraLight", "Light", "Regular", "Medium", "SemiBold", "Bold", "ExtraBold", "Black"};
    const auto called = [&](int weight, bool italic) { const std::string n = names[static_cast<size_t>(std::clamp((weight + 50) / 100, 1, 9) - 1)]; return !italic ? n : weight >= 350 && weight < 450 ? std::string("Italic") : n + " Italic"; };
    for (const bool italic : {false, true})
        for (int w = 100; w <= 900; w += 100) {
            const std::string path = text::resolveFont(family, w, italic);
            if (path.empty() || !seen.insert(path).second) continue;
            const std::lock_guard lock(g_mutex);
            FT_Face f = nullptr;
            if (FT_New_Face(faces().lib, path.c_str(), 0, &f) != 0) continue;
            const bool leans = f->style_flags & FT_STYLE_FLAG_ITALIC;
            const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(f, FT_SFNT_OS2));
            const int own = os2 && os2->usWeightClass >= 1 && os2->usWeightClass <= 1000 ? os2->usWeightClass : f->style_flags & FT_STYLE_FLAG_BOLD ? 700 : 400;
            FT_MM_Var* var = nullptr;
            bool varies = false;
            if (FT_HAS_MULTIPLE_MASTERS(f) && FT_Get_MM_Var(f, &var) == 0) {
                for (FT_UInt i = 0; i < var->num_axis; ++i)
                    if (var->axis[i].tag == FT_MAKE_TAG('w', 'g', 'h', 't')) { varies = true; for (int k = 100; k <= 900; k += 100) if (k * 65536L >= var->axis[i].minimum && k * 65536L <= var->axis[i].maximum) out.push_back({called(k, leans), k, leans}); }
                FT_Done_MM_Var(faces().lib, var);
            }
            if (!varies) out.push_back({called(own, leans), own, leans});
            FT_Done_Face(f);
        }
    std::ranges::stable_sort(out, {}, [](const FontStyle& s) { return std::pair(s.weight, s.italic); });
    const auto again = std::ranges::unique(out, {}, [](const FontStyle& s) { return std::pair(s.weight, s.italic); });
    out.erase(again.begin(), again.end());
    return out;
}

std::string postscriptName(const std::string& family, int weight, bool italic) {
    const std::string path = text::resolveFont(family, weight, italic);
    const auto bare = [](std::string_view s) { std::string o; for (const char c : s) if (c != ' ' && c != '-') o += c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; return o; };
    {
        const std::lock_guard lock(g_mutex);
        FT_Face f = nullptr;
        if (!path.empty() && FT_New_Face(faces().lib, path.c_str(), 0, &f) == 0) {
            const char* name = FT_Get_Postscript_Name(f);
            const std::string got = name ? name : "";
            const bool same = f->family_name && bare(f->family_name) == bare(family), varies = FT_HAS_MULTIPLE_MASTERS(f);
            FT_Done_Face(f);
            if (same && !varies && !got.empty()) return got;
        }
    }
    std::string out;
    for (const char c : family) if (c != ' ') out += c;
    constexpr std::array<const char*, 9> names{"Thin", "ExtraLight", "Light", "Regular", "Medium", "SemiBold", "Bold", "ExtraBold", "Black"};
    const std::string style = names[static_cast<size_t>(std::clamp((weight + 50) / 100, 1, 9) - 1)];
    return out + "-" + (!italic ? style : style == "Regular" ? std::string("Italic") : style + "Italic");
}
bool fontNamed(const std::string& postscript, TextLook& look) {
    const auto bare = [](std::string_view s) { std::string o; for (const char c : s) if (c != ' ' && c != '-' && c != '_') o += c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; return o; };
    const std::string all = bare(postscript);
    static const std::vector<std::string> families = text::fontFamilies();
    std::string best;
    for (const std::string& f : families) if (const std::string b = bare(f); !b.empty() && all.starts_with(b) && b.size() > bare(best).size()) best = f;
    // What is left of the name is the style; "MT" and "PS" are nobody's.
    const size_t dash = postscript.find('-');
    std::string style = best.empty() ? (dash == std::string::npos ? "" : bare(postscript.substr(dash + 1))) : all.substr(bare(best).size());
    const auto has_ = [&](std::string_view w) { return style.find(w) != std::string::npos; };
    look.weight = has_("thin") || has_("hairline") ? 100 : has_("extralight") || has_("ultralight") ? 200 : has_("semibold") || has_("demi") ? 600 : has_("extrabold") || has_("ultrabold") || has_("heavy") ? 800 : has_("black") ? 900 : has_("light") ? 300 : has_("medium") ? 500 : has_("bold") ? 700 : 400;
    look.italic = has_("italic") || has_("oblique");
    // "LatoVF" is not Lato: what is left has to say a style, or nothing.
    for (const std::string_view w : {"italic", "oblique", "thin", "hairline", "extra", "ultra", "light", "semi", "demi", "bold", "heavy", "black", "medium", "regular", "roman", "normal", "book", "psmt", "mt", "ps", "std", "pro", "vf"}) for (size_t i; (i = style.find(w)) != std::string::npos;) style.erase(i, w.size());
    if (!best.empty() && style.empty()) { look.family = best; return true; }
    look.family.clear();  // "MyriadPro" is said "Myriad Pro"
    std::string own = postscript.substr(0, dash);
    for (const std::string_view end : {"PSMT", "MT", "TT", "PS"}) if (own.size() > end.size() + 2 && own.ends_with(end)) { own.erase(own.size() - end.size()); break; }
    for (size_t i = 0; i < own.size(); ++i) { if (i > 0 && own[i] >= 'A' && own[i] <= 'Z' && own[i - 1] >= 'a' && own[i - 1] <= 'z') look.family += ' '; look.family += own[i]; }
    if (look.family.empty()) look.family = "Vazirmatn";
    return false;
}

std::vector<Alternate> alternatesOf(const TextSpec& spec, size_t letter) {
    // Only the line it is in, so that a long text is not set again and again.
    TextSpec s = spec;
    const std::u32string all = lettersIn(spec.text);
    std::vector<Alternate> out;
    if (letter >= all.size()) return out;
    size_t a = letter, b = letter;
    while (a > 0 && all[a - 1] != U'\n' && letter - a < 40) --a;
    while (b < all.size() && all[b] != U'\n' && b - letter < 40) ++b;
    typeOver(s, b, all.size(), "");
    typeOver(s, 0, a, "");
    s.boxWidth = 0;
    s.vertical = false;
    s.paras.clear();
    const size_t at = letter - a;
    dress(s, at, at + 1, [](TextLook& l) { l.glyph = 0; });
    const std::lock_guard lock(g_mutex);
    const auto shown = [&](const TextSpec& t) { Setter k(t); return k.set(1, false).ok() ? k.glyphOf(at) : 0u; };
    const TextLook& look = lookAt(s, at);
    Face* f = faces().at(text::resolveFont(look.family, look.weight, look.italic), look.weight);
    if (!f) return out;
    std::array<hb_tag_t, 256> tags{};
    unsigned n = static_cast<unsigned>(tags.size());
    hb_ot_layout_table_get_feature_tags(hb_font_get_face(f->hb), HB_OT_TAG_GSUB, 0, &n, tags.data());
    std::set<std::string> offered;
    for (unsigned i = 0; i < n; ++i) {
        std::array<char, 5> name{};
        hb_tag_to_string(tags[i], name.data());
        const std::string tag(name.data(), 4);
        for (const std::string_view kind : {"ss", "cv", "salt", "swsh", "cswh", "titl", "hist", "ornm", "aalt", "zero", "ordn", "case", "onum", "lnum", "pnum", "tnum", "frac", "calt", "dlig", "smcp", "c2sc", "jalt"}) if (tag.starts_with(kind)) offered.insert(tag);
    }
    out.push_back({"", shown(s)});
    std::set<unsigned> seen{out.front().glyph};
    for (const std::string& tag : offered)
        for (int v = 1; v <= (tag == "salt" || tag == "aalt" || tag == "swsh" ? 9 : 1); ++v) {
            TextSpec t = s;
            const std::string f_ = v > 1 ? tag + "=" + std::to_string(v) : tag;
            dress(t, at, at + 1, [&](TextLook& l) { l.features += (l.features.empty() ? "" : " ") + f_; });
            const unsigned g = shown(t);
            if (!g || !seen.insert(g).second) { if (v > 1) break; continue; }
            out.push_back({f_, g});
        }
    return out;
}

std::vector<GlyphInfo> glyphsOf(const std::string& family, int weight, bool italic) {
    const std::string path = text::resolveFont(family, weight, italic);
    const std::lock_guard lock(g_mutex);
    std::vector<GlyphInfo> out;
    Face* f = faces().at(path, weight);
    if (!f) return out;
    std::set<unsigned> seen;
    const auto add = [&](unsigned g, char32_t c) {
        if (!g || !seen.insert(g).second) return;
        std::array<char, 64> name{};
        if (FT_HAS_GLYPH_NAMES(f->ft)) FT_Get_Glyph_Name(f->ft, g, name.data(), static_cast<FT_UInt>(name.size()));
        out.push_back({g, c, name.data()});
    };
    FT_UInt g = 0;
    for (FT_ULong c = FT_Get_First_Char(f->ft, &g); g && out.size() < 60000; c = FT_Get_Next_Char(f->ft, c, &g)) if (c > 32) add(g, static_cast<char32_t>(c));
    for (FT_Long i = 1; i < f->ft->num_glyphs && out.size() < 60000; ++i) add(static_cast<unsigned>(i), 0);
    return out;
}

std::vector<uint8_t> glyphPicture(const std::string& family, int weight, bool italic, unsigned glyph, int w, int h) {
    std::vector<uint8_t> out(static_cast<size_t>(std::max(0, w)) * std::max(0, h));
    const std::string path = text::resolveFont(family, weight, italic);
    const std::lock_guard lock(g_mutex);
    Face* f = faces().at(path, weight);
    if (!f || out.empty()) return out;
    const float size = static_cast<float>(h) * 0.62f, advance = static_cast<float>(hb_font_get_glyph_h_advance(f->hb, glyph)) / 65536 * size, x0 = (static_cast<float>(w) - advance) / 2, y0 = static_cast<float>(h) * 0.68f;
    std::vector<Contour> all;
    Point pen;
    for (const Curve& k : outlineOf(*f, glyph, false)) {
        const auto at = [&](Point p) { return Point{x0 + p.x * size, y0 - p.y * size}; };
        if (k.kind == 'm') { all.emplace_back(); pen = at(k.a); all.back().push_back(pen); continue; }
        if (all.empty()) continue;
        if (k.kind == 'l') { pen = at(k.a); all.back().push_back(pen); continue; }
        const Point p0 = pen, p1 = at(k.a), p2 = at(k.b), p3 = k.kind == 'c' ? at(k.c) : p2;
        for (int i = 1; i <= 8; ++i) {
            const float t = static_cast<float>(i) / 8, u = 1 - t;
            all.back().push_back(k.kind == 'c' ? Point{u * u * u * p0.x + 3 * u * u * t * p1.x + 3 * u * t * t * p2.x + t * t * t * p3.x, u * u * u * p0.y + 3 * u * u * t * p1.y + 3 * u * t * t * p2.y + t * t * t * p3.y}
                                               : Point{u * u * p0.x + 2 * u * t * p1.x + t * t * p2.x, u * u * p0.y + 2 * u * t * p1.y + t * t * p2.y});
        }
        pen = k.kind == 'c' ? p3 : p2;
    }
    cover(all, {0, 0, w, h}).read({0, 0, w, h}, out.data());
    return out;
}

} // namespace qd::photo
