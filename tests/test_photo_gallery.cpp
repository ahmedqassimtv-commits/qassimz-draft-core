// The filters of the Filter Gallery: each does something at its own values and at the ends of them, a part of a picture comes
// out as it does in all of it, and they lie one on the other in the order that was asked for.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "qassimz/draft_photo.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Filters.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define GTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define GCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd::photo;
namespace {
constexpr int W = 430, H = 90;  // over the side of one tile
using Bytes = std::vector<uint8_t>;
Bytes scene() {
    Bytes p(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int v = (x / 19 + y / 13) % 2 * 90;
            uint8_t* o = p.data() + (static_cast<size_t>(y) * W + x) * 4;
            o[0] = static_cast<uint8_t>(40 + x / 4 + v / 2); o[1] = static_cast<uint8_t>(50 + y + v); o[2] = static_cast<uint8_t>(200 - x / 4 + v / 3); o[3] = x > 400 ? 90 : 255;
        }
    return p;
}
Bytes run(const Filter& f, const Bytes& from, const Rect& r = {0, 0, W, H}) {
    Bytes out(static_cast<size_t>(r.w) * r.h * 4);
    runFilter(f, Source{{0, 0, W, H}, from}, r, out);
    return out;
}
std::vector<const FilterType*> gallery() { std::vector<const FilterType*> all; for (const FilterType& t : filterTypes()) if (!t.group.empty()) all.push_back(&t); return all; }
}  // namespace

GTEST(photo_gallery_has_its_forty_seven_filters) {
    const auto all = gallery();
    GCHECK(all.size() == 47);
    const auto in = [&](const char* g) { return std::ranges::count(all, std::string_view(g), &FilterType::group); };
    GCHECK(in("Artistic") == 15 && in("Brush Strokes") == 8 && in("Distort") == 3 && in("Sketch") == 14 && in("Stylize") == 1 && in("Texture") == 6);
}
GTEST(photo_gallery_a_part_is_as_in_the_whole) {
    const Bytes p = scene();
    const Rect part{341, 23, 60, 41};
    for (const FilterType* t : gallery()) {
        Filter f;
        f.type = t->id;
        f.front = {20, 40, 90, 255};
        const Bytes a = run(f, p);
        f.page = {0, 0, W, H};
        const Bytes b = run(f, p, part);
        size_t off = 0, moved = 0;
        bool clear = true;
        for (int y = 0; y < part.h; ++y) for (int x = 0; x < part.w * 4; ++x) off += b[static_cast<size_t>(y) * part.w * 4 + x] != a[static_cast<size_t>(y + part.y) * W * 4 + part.x * 4 + x];
        for (size_t i = 0; i < p.size(); ++i) { moved += a[i] != p[i]; if (i % 4 == 3) clear = clear && a[i] == p[i]; }
        if (off || !clear || moved < p.size() / 50) std::fprintf(stderr, "%s: %zu off, %zu moved\n", f.type.c_str(), off, moved);
        GCHECK(off == 0 && clear && moved >= p.size() / 50);
    }
}
GTEST(photo_gallery_holds_at_the_ends_of_every_value) {
    const Bytes p = scene();
    const Rect part{360, 10, 40, 30};
    for (const FilterType* t : gallery())
        for (const bool most : {false, true}) {
            Filter f;
            f.type = t->id;
            for (const FilterValue& v : t->values) { if (v.choices.empty()) f.numbers[std::string(v.name)] = most ? v.max : v.min; else f.words[std::string(v.name)] = most ? v.choices.back().id : v.choices.front().id; }
            const Bytes a = run(f, p, part);
            GCHECK(a == run(f, p, part));
            const int reach = filterReach(f);
            GCHECK(reach >= 0 && reach < 400);
            // What it says it looks at is all that it looks at: with only that much round the part it is the same.
            const Rect near_{std::max(0, part.x - reach), std::max(0, part.y - reach), 0, 0}, have{near_.x, near_.y, std::min(W, part.right() + reach) - near_.x, std::min(H, part.bottom() + reach) - near_.y};
            Bytes some(static_cast<size_t>(have.w) * have.h * 4);
            for (int y = 0; y < have.h; ++y) std::copy_n(p.data() + (static_cast<size_t>(y + have.y) * W + have.x) * 4, static_cast<size_t>(have.w) * 4, some.data() + static_cast<size_t>(y) * have.w * 4);
            Bytes b(a.size());
            runFilter(f, Source{have, some}, part, b);
            if (a != b) std::fprintf(stderr, "%s at its %s reaches further than %d\n", f.type.c_str(), most ? "most" : "least", reach);
            GCHECK(a == b);
        }
}
GTEST(photo_gallery_goes_from_the_first_to_the_last_in_one_step) {
    qd_photo* d = qd_photo_new(120, 80, "#406080");
    GCHECK(d && qd_photo_do(d, "edit.gradient", R"({"x0":0,"y0":0,"x1":120,"y1":80,"from":"#201040","to":"#F0D080"})"));
    int at[4] = {};
    GCHECK(qd_photo_gallery_area(d, at) && at[2] == 120 && at[3] == 80);
    const auto draw = [&](const char* e) { Bytes px(120 * 80 * 4); GCHECK(qd_photo_gallery_draw(d, e, 0, 0, 120, 80, px.data())); return px; };
    const Bytes plain = draw(R"({"effects":[]})");
    const char* ab = R"({"effects":[{"type":"mosaicTiles"},{"type":"stamp","balance":30}]})";
    const Bytes one = draw(ab), other = draw(R"({"effects":[{"type":"stamp","balance":30},{"type":"mosaicTiles"}]})");
    GCHECK(one != plain && other != plain && one != other);
    GCHECK(draw(R"({"effects":[{"type":"mosaicTiles"},{"type":"stamp","balance":30},{"type":"grain","on":false}]})") == one);
    GCHECK(qd_photo_do(d, "filter.gallery", ab) && draw(R"({"effects":[]})") == one);
    GCHECK(qd_photo_do(d, "history.undo", "{}") && draw(R"({"effects":[]})") == plain);
    GCHECK(!qd_photo_do(d, "filter.gallery", R"({"effects":[]})") && !qd_photo_do(d, "filter.gallery", R"({"effects":[{"type":"nothing"}]})"));
    Bytes px(4);
    GCHECK(!qd_photo_gallery_draw(d, "{", 0, 0, 1, 1, px.data()) && !qd_photo_gallery_draw(d, ab, 0, 0, 0, 1, px.data()));
    qd_photo_free(d);
}
