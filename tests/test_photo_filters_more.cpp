// The filters that need more than a look round a pixel: what each does to a picture that is known, and that a part of a
// picture comes out as it does in all of it.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "qd/photo/Filters.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define MTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define MCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd::photo;

namespace {
constexpr int W = 120, H = 80;
using Bytes = std::vector<uint8_t>;
Bytes painted(const std::function<std::array<int, 3>(int, int)>& f) {
    Bytes p(static_cast<size_t>(W) * H * 4);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { const auto c = f(x, y); uint8_t* o = p.data() + (static_cast<size_t>(y) * W + x) * 4; for (size_t k = 0; k < 3; ++k) o[k] = static_cast<uint8_t>(std::clamp(c[k], 0, 255)); o[3] = 255; }
    return p;
}
Bytes scene() { return painted([](int x, int y) { const int v = (x / 9 + y / 7) % 2 * 90; return std::array{40 + x + v / 2, 60 + y + v, 200 - x + v / 3}; }); }
Filter filter(const char* type, std::map<std::string, double, std::less<>> n = {}, std::map<std::string, std::string, std::less<>> w = {}) { Filter f; f.type = type; f.numbers = std::move(n); f.words = std::move(w); return f; }
Bytes run(const Filter& f, const Bytes& from, const Rect& r = {0, 0, W, H}) { Bytes out(static_cast<size_t>(r.w) * r.h * 4); runFilter(f, Source{{0, 0, W, H}, from}, r, out); return out; }
int at(const Bytes& p, int x, int y, int c = 1) { return p[(static_cast<size_t>(y) * W + x) * 4 + static_cast<size_t>(c)]; }
int apart(const Bytes& a, const Bytes& b) { int m = 0; for (size_t i = 0; i < a.size(); ++i) m = std::max(m, std::abs(a[i] - b[i])); return m; }
double off(const Bytes& a, const Bytes& b) { double s = 0; for (int y = 12; y < H - 12; ++y) for (int x = 12; x < W - 12; ++x) s += std::abs(at(a, x, y) - at(b, x, y)); return s; }
constexpr std::array<const char*, 15> kAll{"lensBlur", "tiltShift", "iris", "field", "path", "spin", "shear", "reduceNoise", "smartSharpen", "oilPaint", "extrude", "lensFlare", "lighting", "deinterlace", "ntsc"};
}  // namespace

MTEST(photo_filters_more_are_known_and_come_out_the_same) {
    const Bytes p = scene();
    for (const char* t : kAll) {
        MCHECK(filterType(t) != nullptr);
        const Bytes a = run(filter(t), p);
        MCHECK(a == run(filter(t), p) && (std::string(t) == "ntsc" || a != p));
        // The ones that do not go by the page: a part is as it is in the whole.
        if (filterType(t)->page) continue;
        const Rect part{37, 21, 50, 40};
        const Bytes b = run(filter(t), p, part);
        int most = 0;
        for (int y = 0; y < part.h; ++y) for (int x = 0; x < part.w * 4; ++x) most = std::max(most, std::abs(b[static_cast<size_t>(y) * part.w * 4 + x] - a[static_cast<size_t>(y + part.y) * W * 4 + part.x * 4 + x]));
        MCHECK(most <= (std::string(t) == "oilPaint" ? 12 : 1));
    }
    // What is all of one grey stays so.
    const Bytes grey = painted([](int, int) { return std::array{120, 120, 120}; });
    for (const char* t : {"lensBlur", "tiltShift", "iris", "field", "path", "spin", "shear", "reduceNoise", "smartSharpen", "deinterlace", "ntsc"}) MCHECK(apart(run(filter(t), grey), grey) <= 1);
}
MTEST(photo_filters_a_lens_blurs_by_its_hole) {
    const Bytes dot = painted([](int x, int y) { const int v = std::abs(x - 60) < 2 && std::abs(y - 40) < 2 ? 255 : 0; return std::array{v, v, v}; });
    const auto lit = [](const Bytes& p) { int n = 0; for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) n += at(p, x, y) > 2; return n; };
    const Bytes round_ = run(filter("lensBlur", {{"radius", 10}, {"curvature", 100}}), dot), three = run(filter("lensBlur", {{"radius", 10}}, {{"shape", "triangle"}}), dot);
    MCHECK(lit(round_) > 300 && lit(round_) < 560 && lit(three) < lit(round_) * 0.65);
    // As light in the middle of the disc as near its edge, and a bright point far lighter when it is said to be one.
    MCHECK(std::abs(at(round_, 60, 40) - at(round_, 66, 40)) <= 2);
    MCHECK(at(run(filter("lensBlur", {{"radius", 10}, {"brightness", 100}, {"threshold", 200}}), dot), 60, 40) > at(round_, 60, 40) * 4);
    const Bytes p = scene();
    MCHECK(run(filter("lensBlur", {{"radius", 0}}), p) == p);
    // Beyond the radius that is done in full it goes on as smoothly.
    MCHECK(off(run(filter("lensBlur", {{"radius", 14}}), p), run(filter("lensBlur", {{"radius", 15}}), p)) / (96 * 56) < 4);
}
MTEST(photo_filters_the_gallery_is_sharp_where_it_should_be) {
    const Bytes p = scene();
    const Bytes tilt = run(filter("tiltShift", {{"blur", 12}, {"sharp", 30}, {"soft", 10}}), p), iris = run(filter("iris", {{"blur", 12}, {"across", 50}, {"down", 50}}), p), field = run(filter("field", {{"blur", 0}, {"blur2", 20}, {"x", 0}, {"y", 50}, {"x2", 100}, {"y2", 50}}), p), spin = run(filter("spin"), p);
    MCHECK(at(tilt, 30, 40) == at(p, 30, 40) && at(tilt, 90, 45) == at(p, 90, 45) && at(tilt, 30, 3) != at(p, 30, 3));
    MCHECK(at(iris, 60, 40) == at(p, 60, 40) && at(iris, 58, 36) == at(p, 58, 36) && at(iris, 4, 4) != at(p, 4, 4));
    MCHECK(at(field, 0, 40) == at(p, 0, 40) && at(field, 110, 40) != at(p, 110, 40));
    MCHECK(at(spin, 2, 2) == at(p, 2, 2) && at(spin, 75, 40) != at(p, 75, 40));
    MCHECK(run(filter("path", {{"speed", 0}}), p) == p);
}
MTEST(photo_filters_smart_sharpen_undoes_what_blurred) {
    const Bytes p = painted([](int x, int y) { const int v = 70 + (x / 9 + y / 7) % 2 * 110; return std::array{v, v, v}; });
    const Bytes soft = run(filter("lensBlur", {{"radius", 2}, {"curvature", 100}}), p), back = run(filter("smartSharpen", {{"amount", 100}, {"radius", 2}, {"noise", 0}}), soft);
    MCHECK(off(back, p) < off(soft, p) * 0.8);
    const Bytes moved = run(filter("motion", {{"distance", 6}}), p), still = run(filter("smartSharpen", {{"amount", 100}, {"radius", 6}, {"noise", 0}}, {{"remove", "motion"}}), moved);
    MCHECK(off(still, p) < off(moved, p) * 0.95);
    // Faded all the way in the dark and in the light it leaves them.
    const Bytes dark = painted([](int x, int) { const int v = x < 60 ? 6 : 14; return std::array{v, v, v}; });
    MCHECK(apart(run(filter("smartSharpen", {{"amount", 400}, {"noise", 0}, {"shadowFade", 100}, {"shadowWidth", 50}}), dark), dark) == 0 && apart(run(filter("smartSharpen", {{"amount", 400}, {"noise", 0}}), dark), dark) > 0);
}
MTEST(photo_filters_less_noise_and_the_edge_stays) {
    const Bytes step = painted([](int x, int) { const int v = x < 60 ? 70 : 180; return std::array{v, v, v}; });
    const Bytes noisy = run(filter("addNoise", {{"amount", 8}}), step), calm = run(filter("reduceNoise", {{"strength", 8}, {"details", 30}, {"colour", 80}, {"sharpen", 0}}), noisy);
    MCHECK(off(calm, step) < off(noisy, step) * 0.55);
    MCHECK(at(calm, 57, 40) < 100 && at(calm, 62, 40) > 150);
}
MTEST(photo_filters_light_fields_and_colours) {
    const Bytes p = painted([](int, int) { return std::array{60, 60, 60}; });
    const Bytes flare = run(filter("lensFlare", {{"x", 25}, {"y", 25}}), p), spot = run(filter("lighting", {{"intensity", 60}, {"ambience", -80}, {"size", 60}}, {{"kind", "point"}}), p);
    MCHECK(at(flare, 30, 20) > 220 && at(flare, 110, 75) < 110 && at(flare, 110, 5) >= 60);
    MCHECK(at(spot, 60, 40) > at(spot, 4, 4) + 40);
    const Bytes lines = painted([](int, int y) { const int v = y % 2 ? 200 : 40; return std::array{v, v, v}; });
    const Bytes one = run(filter("deinterlace"), lines), two = run(filter("deinterlace", {}, {{"drop", "even"}}), lines);
    MCHECK(at(one, 10, 10) == 200 && at(one, 10, 11) == 200 && at(two, 10, 10) == 40 && at(two, 10, 11) == 40);
    const Bytes red = painted([](int, int) { return std::array{255, 0, 0}; }), safe = run(filter("ntsc"), red);
    MCHECK(at(safe, 5, 5, 0) < 255 && at(safe, 5, 5, 1) > 0 && apart(run(filter("ntsc"), scene()), scene()) < 80);
    // Pushed by all of it the picture is half of its width aside; not pushed, it is as it was.
    const Bytes q = scene();
    MCHECK(run(filter("shear", {{"middle", 0}}), q) == q);
    const Bytes pushed = run(filter("shear", {{"top", 64}, {"upper", 64}, {"middle", 64}, {"lower", 64}, {"bottom", 64}}, {{"outside", "wrap"}}), q);
    MCHECK(at(pushed, 70, 30) == at(q, 10, 30) && at(pushed, 10, 30) == at(q, 70, 30));
}
