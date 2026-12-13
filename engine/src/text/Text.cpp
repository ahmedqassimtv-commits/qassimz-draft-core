// Draft Core engine (Qassimz Draft) - text engine implementation.
#include "qd/text/Text.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>

#include <fontconfig/fontconfig.h>
#include <fribidi.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_STROKER_H
#include <hb.h>

#include "qd/core/Log.h"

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
        FcInit();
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
std::vector<Shaped> shape(hb_font_t* font, const std::u32string& para, size_t a, size_t b, bool rtl) {
    hb_buffer_t* buf = hb_buffer_create();
    hb_buffer_add_utf32(buf, reinterpret_cast<const uint32_t*>(para.data()), int(para.size()), unsigned(a), int(b - a));
    hb_buffer_set_direction(buf, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
    hb_buffer_guess_segment_properties(buf);
    hb_shape(font, buf, nullptr, 0);
    unsigned n = 0;
    hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buf, &n);
    hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buf, &n);
    std::vector<Shaped> out(n);
    for (unsigned i = 0; i < n; ++i)
        out[i] = {info[i].codepoint, info[i].cluster, pos[i].x_advance / 64.0f, pos[i].x_offset / 64.0f, pos[i].y_offset / 64.0f};
    hb_buffer_destroy(buf);
    return out;  // visual order (left -> right)
}

bool isSpace(char32_t c) { return c == U' ' || c == U'\t' || c == 0x3000 || c == 0x00A0; }
bool joinsArabic(char32_t c) { return (c >= 0x0600 && c <= 0x06FF) || (c >= 0x0750 && c <= 0x077F) || (c >= 0xFB50 && c <= 0xFEFF); }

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
    FcPattern* pat = FcPatternCreate();
    FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
    FcPatternAddInteger(pat, FC_WEIGHT, FcWeightFromOpenType(std::clamp(weight, 100, 900)));
    FcPatternAddInteger(pat, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    FcPatternAddBool(pat, FC_SCALABLE, FcTrue);
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcPattern* match = FcFontMatch(nullptr, pat, &res);
    std::string path;
    FcChar8* file = nullptr;
    if (match && FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch) path = reinterpret_cast<char*>(file);
    if (match) FcPatternDestroy(match);
    FcPatternDestroy(pat);
    return path;
}

std::vector<std::string> fontFamilies() {
    std::lock_guard lock(g_mutex);
    lib();
    std::vector<std::string> out;
    FcPattern* pat = FcPatternCreate();
    FcObjectSet* os = FcObjectSetBuild(FC_FAMILY, nullptr);
    FcFontSet* fs = FcFontList(nullptr, pat, os);
    for (int i = 0; fs && i < fs->nfont; ++i) {
        FcChar8* fam = nullptr;
        if (FcPatternGetString(fs->fonts[i], FC_FAMILY, 0, &fam) == FcResultMatch) out.emplace_back(reinterpret_cast<char*>(fam));
    }
    if (fs) FcFontSetDestroy(fs);
    FcObjectSetDestroy(os);
    FcPatternDestroy(pat);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

namespace {

// Font that has `c`, close to the requested style (fontconfig's per-character fallback).
std::string fallbackFor(char32_t c, int weight, bool italic) {
    static std::map<std::tuple<char32_t, int, bool>, std::string> cache;
    auto key = std::make_tuple(c, weight, italic);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    FcPattern* pat = FcPatternCreate();
    FcCharSet* cs = FcCharSetCreate();
    FcCharSetAddChar(cs, FcChar32(c));
    FcPatternAddCharSet(pat, FC_CHARSET, cs);
    FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8*>("Noto Sans"));
    FcPatternAddInteger(pat, FC_WEIGHT, FcWeightFromOpenType(std::clamp(weight, 100, 900)));
    FcPatternAddInteger(pat, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    FcPatternAddBool(pat, FC_SCALABLE, FcTrue);
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    std::string path;
    if (FcFontSet* set = FcFontSort(nullptr, pat, FcTrue, nullptr, &res)) {
        for (int i = 0; i < set->nfont && path.empty(); ++i) {
            FcCharSet* fcs = nullptr;
            FcChar8* file = nullptr;
            if (FcPatternGetCharSet(set->fonts[i], FC_CHARSET, 0, &fcs) == FcResultMatch && FcCharSetHasChar(fcs, FcChar32(c)) &&
                FcPatternGetString(set->fonts[i], FC_FILE, 0, &file) == FcResultMatch)
                path = reinterpret_cast<char*>(file);
        }
        FcFontSetDestroy(set);
    }
    FcCharSetDestroy(cs);
    FcPatternDestroy(pat);
    return cache[key] = path;
}

Result<Layout> layoutLocked(const TextStyle& st, const std::string& fontPath) {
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
    // Per-character font: the chosen font, or a fallback for characters it doesn't have.
    auto fontIndexFor = [&](char32_t c) -> int {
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
    struct Line { std::vector<PlacedGlyph> g; float width; bool rtl; };
    std::vector<Line> lines;

    // Split into paragraphs.
    const std::u32string all = utf8To32(st.text);
    std::vector<std::u32string> paras(1);
    for (char32_t c : all) {
        if (c == U'\r') continue;
        if (c == U'\n') paras.emplace_back(); else paras.back().push_back(c);
    }
    int orderBase = 0;
    for (size_t pi = 0; pi < paras.size(); ++pi) {
        const std::u32string& p = paras[pi];
        const size_t n = p.size();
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
            const bool neutral = isSpace(c) || (c >= 0x064B && c <= 0x065F) || c == 0x0670 || c == 0x200C || c == 0x200D;
            fontOf[k] = (neutral && k > 0) ? fontOf[k - 1] : neutral ? -1 : fontIndexFor(c);
        }
        for (size_t k = n; k-- > 0;)
            if (fontOf[k] < 0) fontOf[k] = (k + 1 < n) ? fontOf[k + 1] : 0;
        for (auto& f : fontOf) f = std::max(f, 0);

        // Character widths (for wrapping), from shaping each level run of the paragraph.
        std::vector<float> cw(n, 0.0f);
        for (const Run& r : levelRuns(lv, fontOf, 0, n))
            for (const Shaped& g : shape(hbFonts[size_t(r.font)], p, r.a, r.b, r.level & 1)) cw[g.cluster] += g.advance;
        auto trackAfter = [&](size_t i) {
            if (st.tracking == 0 || i + 1 >= n) return 0.0f;
            return (joinsArabic(p[i]) && joinsArabic(p[i + 1])) ? 0.0f : st.tracking;  // don't break Arabic joins
        };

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
            for (size_t k = i; k < ws; ++k) sW += cw[k] + trackAfter(k);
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
            while (b > a && isSpace(p[b - 1])) --b;  // trailing spaces don't count
            Line line{{}, 0, rtlPara};
            auto runs = levelRuns(lv, fontOf, a, b);
            visualOrder(runs);
            float x = 0;
            for (const Run& r : runs) {
                for (const Shaped& g : shape(hbFonts[size_t(r.font)], p, r.a, r.b, r.level & 1)) {
                    PlacedGlyph pg;
                    pg.glyph = g.glyph;
                    pg.x = x + g.dx;
                    pg.y = -g.dy;
                    pg.cluster = g.cluster;
                    pg.paragraph = int(pi);
                    pg.order = orderBase + int(g.cluster);
                    pg.rtl = r.level & 1;
                    pg.font = r.font;
                    line.g.push_back(pg);
                    x += g.advance + trackAfter(g.cluster);
                }
            }
            line.width = x;
            lines.push_back(std::move(line));
        }
        orderBase += int(n);
    }
    L.clusters = orderBase;
    L.lines = int(lines.size());

    float blockW = st.maxWidth > 0 ? st.maxWidth : 0;
    for (auto& l : lines) blockW = std::max(blockW, l.width);
    L.width = blockW;
    L.height = lines.empty() ? 0 : ascender + descender + lineH * float(lines.size() - 1);
    for (size_t li = 0; li < lines.size(); ++li) {
        Line& l = lines[li];
        Align a = st.align;
        if (a == Align::Start) a = l.rtl ? Align::Right : Align::Left;
        if (a == Align::End) a = l.rtl ? Align::Left : Align::Right;
        const float off = a == Align::Left ? 0 : a == Align::Right ? blockW - l.width : (blockW - l.width) * 0.5f;
        const float baseline = ascender + lineH * float(li);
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

Result<Layout> layout(const TextStyle& st) {
    const std::string path = resolveFont(st.family, st.weight, st.italic);
    if (path.empty()) return makeError("no font found for '" + st.family + "'");
    std::lock_guard lock(g_mutex);
    return layoutLocked(st, path);
}

Result<Image> render(const TextStyle& st, Vec2* origin) {
    const std::string path = resolveFont(st.family, st.weight, st.italic);
    if (path.empty()) return makeError("no font found for '" + st.family + "'");
    std::lock_guard lock(g_mutex);
    auto lr = layoutLocked(st, path);
    if (!lr) return lr.error();
    const Layout& L = lr.value();
    std::vector<FT_Face> faces;
    for (const auto& fp : L.fonts) {
        FT_Face f = lib().font(fp).value()->ft;
        FT_Set_Char_Size(f, 0, FT_F26Dot6(std::lround(st.size * 64)), 72, 72);
        faces.push_back(f);
    }

    const bool hasShadow = st.shadow.a > 0 && (st.shadowBlur > 0 || st.shadowOffset.x != 0 || st.shadowOffset.y != 0);
    const float sw = std::max(0.0f, st.strokeWidth);
    const int pad = int(std::ceil(sw + st.size * 0.5f +
                                  (hasShadow ? st.shadowBlur * 1.5f + std::max(std::abs(st.shadowOffset.x), std::abs(st.shadowOffset.y)) : 0)));
    const int W = std::max(1, int(std::ceil(L.width)) + 2 * pad), H = std::max(1, int(std::ceil(L.height)) + 2 * pad);
    if (origin) *origin = Vec2(float(pad), float(pad));
    Mask fill(size_t(W) * H, 0.0f), stroke;
    if (sw > 0) stroke.assign(size_t(W) * H, 0.0f);

    FT_Stroker stroker = nullptr;
    if (sw > 0) {
        FT_Stroker_New(lib().ft, &stroker);
        FT_Stroker_Set(stroker, FT_Fixed(std::lround(sw * 64)), FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
    }
    const float limit = std::clamp(st.reveal, 0.0f, 1.0f) * float(L.clusters);
    for (const PlacedGlyph& g : L.glyphs) {
        if (float(g.order) >= limit - 1e-4f) continue;
        FT_Face face = faces[size_t(g.font)];
        if (FT_Load_Glyph(face, g.glyph, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0) continue;
        FT_Glyph glyph = nullptr;
        if (FT_Get_Glyph(face->glyph, &glyph) != 0) continue;
        const float px = float(pad) + g.x, py = float(pad) + g.y;
        const float fx = std::floor(px), fy = std::floor(py);
        FT_Vector delta{FT_Pos(std::lround((px - fx) * 64)), FT_Pos(-std::lround((py - fy) * 64))};
        FT_Glyph_Transform(glyph, nullptr, &delta);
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
        }
        FT_Done_Glyph(glyph);
    }
    if (stroker) FT_Stroker_Done(stroker);
    if (sw > 0)  // stroke ring + glyph body = the outlined shape (stroke sits outside the fill)
        for (size_t i = 0; i < stroke.size(); ++i) stroke[i] = std::max(stroke[i], fill[i]);

    Image img(W, H);
    if (hasShadow) {
        const Mask& src = sw > 0 ? stroke : fill;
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
    for (size_t i = 0; i < fill.size(); ++i, d += 4) {
        if (sw > 0) over(d, st.stroke, stroke[i]);
        over(d, st.fill, fill[i]);
    }
    return img;
}

} // namespace qd::text
