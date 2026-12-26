// The Raw window: what each slider does to pixels that are known, that a small picture of the result is the result made small,
// and that settings out of a file cannot do harm.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "qassimz/draft_photo.h"
#include "qd/core/Json.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Document.h"
#include "qd/photo/Raw.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define WTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define WCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::photo;

namespace {
constexpr int W = 96, H = 64;
using Px = std::vector<uint8_t>;
Px painted(const std::function<std::array<int, 3>(int, int)>& f, int w = W, int h = H) {
    Px p(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { const auto c = f(x, y); uint8_t* o = p.data() + (static_cast<size_t>(y) * w + x) * 4; for (size_t k = 0; k < 3; ++k) o[k] = static_cast<uint8_t>(c[k]); o[3] = 255; }
    return p;
}
Px flat(int r, int g, int b) { return painted([=](int, int) { return std::array{r, g, b}; }); }
Px ramp() { return painted([](int x, int) { const int v = x * 255 / (W - 1); return std::array{v, v, v}; }); }
Raw settings(const char* json) { return rawFromJson(*Json::parse(json)); }
Px made(const Px& from, const Raw& raw, int w = W, int h = H) { return develop(raw, RawSource(from, {0, 0, w, h}), {0, 0, 1, w, h}); }
Px made(const Px& from, const char* json) { return made(from, settings(json)); }
int px(const Px& p, int x, int y, int c) { return p[(static_cast<size_t>(y) * W + x) * 4 + static_cast<size_t>(c)]; }
double spread(const Px& p, int c = 1) { double s = 0, q = 0; const double n = static_cast<double>(p.size()) / 4; for (size_t i = static_cast<size_t>(c); i < p.size(); i += 4) { s += p[i]; q += p[i] * p[i]; } return std::sqrt(std::max(0.0, q / n - s / n * s / n)); }
int apart(const Px& a, const Px& b) { int m = 0; for (size_t i = 0; i < a.size() && i < b.size(); ++i) m = std::max(m, std::abs(a[i] - b[i])); return m; }
}  // namespace

WTEST(photo_raw_the_values_are_all_there_and_start_plain) {
    std::set<std::string_view> ids;
    for (const RawValue& v : rawValues()) { WCHECK(ids.insert(v.id).second); WCHECK(v.min < v.max && v.start >= v.min && v.start <= v.max && !v.label.empty() && !v.panel.empty()); }
    WCHECK(ids.size() > 90);
    for (const RawValue& v : rawLocalValues()) WCHECK(v.min < v.max && v.start == 0);
    WCHECK(Raw{}.plain() && rawToJson(Raw{}).asObject().empty());
    // Nothing asked for: the pixels as they were.
    const Px p = painted([](int x, int y) { return std::array{x * 2, y * 3, (x * y) % 256}; });
    WCHECK(made(p, "{}") == p);
    // Every slider at either end does something, and nothing it does leaves the picture without its shape.
    const Px busy = painted([](int x, int y) { return std::array{(x * 5 + y * 3) % 256, (x * 2 + y * 7) % 200 + 20, (x * y) % 230}; });
    const std::set<std::string_view> together{"split1", "split2", "split3", "refine", "blending", "balance", "lensMiddle", "sharpenRadius", "sharpenDetail", "sharpenMask", "noiseDetail", "noiseContrast", "colourDetail", "colourSmooth", "glowRange", "glowSpread", "glowWarmth", "glowTurn", "glowSoft", "vignetteMiddle", "vignetteRound", "vignetteFeather", "vignetteLights", "grainSize", "grainRough", "purpleFrom", "purpleTo", "greenFrom", "greenTo"};
    for (const RawValue& v : rawValues()) {
        if (together.contains(v.id) || v.id.starts_with("grey.") || v.id.ends_with(".hue")) continue;  // these say how another works
        for (const double end : {v.min, v.max}) {
            if (end == v.start) continue;
            Raw r;
            r.set(v.id, end);
            const Px q = made(busy, r);
            WCHECK(q.size() == busy.size());
            if (apart(q, busy) == 0) std::fprintf(stderr, "%s at %g changes nothing\n", std::string(v.id).c_str(), end);
            WCHECK(apart(q, busy) > 0);
        }
    }
}
WTEST(photo_raw_light_does_what_its_names_say) {
    const Px grey = flat(100, 100, 100), r = ramp();
    // A stop of light is twice the light: 100 is 0.127 of white, twice that is 0.254, which is 138; the shoulder may hold it back.
    WCHECK(std::abs(px(made(grey, R"({"values":{"exposure":1}})"), 40, 30, 1) - 138) <= 6);
    WCHECK(px(made(grey, R"({"values":{"exposure":-1}})"), 40, 30, 1) < 76);
    const Px hard = made(r, R"({"values":{"contrast":60}})"), soft = made(r, R"({"values":{"contrast":-60}})");
    WCHECK(spread(hard) > spread(r) + 2 && spread(soft) < spread(r) - 2);
    // Highlights keep to the light end and shadows to the dark one.
    const auto moved = [&](const char* json, int x) { return px(made(r, json), x, 30, 1) - px(r, x, 30, 1); };
    WCHECK(moved(R"({"values":{"highlights":-80}})", 76) < -5 && std::abs(moved(R"({"values":{"highlights":-80}})", 14)) <= 2);
    WCHECK(moved(R"({"values":{"shadows":80}})", 20) > 5 && std::abs(moved(R"({"values":{"shadows":80}})", 88)) <= 2);
    // No tone goes over another: the ramp still climbs.
    for (const char* j : {R"({"values":{"contrast":100}})", R"({"values":{"highlights":-100,"shadows":100}})", R"({"values":{"whites":100,"blacks":-100}})", R"({"values":{"exposure":3}})"}) { const Px q = made(r, j); bool up = true; for (int x = 1; x < W; ++x) up = up && px(q, x, 30, 1) + 1 >= px(q, x - 1, 30, 1); WCHECK(up); }
}
WTEST(photo_raw_colour_curves_and_grading) {
    const Px grey = flat(120, 120, 120);
    const Px warm = made(grey, R"({"values":{"temp":40}})"), pink = made(grey, R"({"values":{"tint":40}})");
    WCHECK(px(warm, 9, 9, 0) > px(warm, 9, 9, 2) + 10 && px(pink, 9, 9, 1) < px(pink, 9, 9, 0) - 5);
    // What the eyedropper answers makes the colour it was asked about grey.
    for (const std::array<int, 3>& c : {std::array{140, 120, 98}, std::array{90, 110, 130}, std::array{128, 110, 122}}) {
        const auto [temp, tint] = rawNeutral({static_cast<float>(c[0]) / 255, static_cast<float>(c[1]) / 255, static_cast<float>(c[2]) / 255});
        Raw r;
        r.set("temp", temp);
        r.set("tint", tint);
        const Px q = made(flat(c[0], c[1], c[2]), r);
        const auto [lo, hi] = std::minmax({px(q, 5, 5, 0), px(q, 5, 5, 1), px(q, 5, 5, 2)});
        WCHECK(hi - lo <= 4);
    }
    const Px red = flat(180, 80, 70), blue = flat(70, 90, 180);
    const Px dull = made(red, R"({"values":{"saturation":-100}})");
    WCHECK(std::abs(px(dull, 3, 3, 0) - px(dull, 3, 3, 1)) <= 1 && std::abs(px(dull, 3, 3, 1) - px(dull, 3, 3, 2)) <= 1);
    // A row of the mixer is for its own colour.
    WCHECK(apart(made(blue, R"({"values":{"saturation.red":-100,"hue.red":60}})"), blue) <= 1 && apart(made(red, R"({"values":{"saturation.red":-100}})"), red) > 20);
    const Px bw = made(blue, R"({"grey":true,"values":{"grey.blue":-80}})"), plain = made(blue, R"({"grey":true})");
    WCHECK(px(bw, 3, 3, 0) == px(bw, 3, 3, 2) && px(bw, 3, 3, 0) < px(plain, 3, 3, 0) - 10);
    // A picked colour moves alone.
    const char* spot = R"({"spots":[{"hsl":[0.0151,0.44,0.49],"hue":0.6,"range":0.4}]})";
    WCHECK(apart(made(red, spot), red) > 10 && apart(made(blue, spot), blue) <= 1);
    // A curve goes through its points; one channel's bends that channel only.
    const Px bent = made(ramp(), R"({"values":{"refine":0},"curves":{"all":[[0,0],[128,180],[255,255]]}})");
    WCHECK(std::abs(px(bent, 48, 9, 1) - 180) <= 4);
    const Px one = made(grey, R"({"curves":{"red":[[0,0],[120,160],[255,255]]}})");
    WCHECK(std::abs(px(one, 9, 9, 0) - 160) <= 3 && std::abs(px(one, 9, 9, 1) - 120) <= 1);
    // Blue in the shadows, orange in the highlights.
    const Px graded = made(ramp(), R"({"values":{"shadow.hue":220,"shadow.saturation":60,"high.hue":35,"high.saturation":60}})");
    WCHECK(px(graded, 18, 9, 2) > px(graded, 18, 9, 0) + 4 && px(graded, 78, 9, 0) > px(graded, 78, 9, 2) + 4);
}
WTEST(photo_raw_detail_effects_and_the_lens) {
    const Px noisy = painted([](int x, int y) { const int v = 110 + static_cast<int>((static_cast<unsigned>(x * 7919 + y * 104729) * 2654435761u >> 27) & 31); return std::array{v, v, v}; });
    WCHECK(spread(made(noisy, R"({"values":{"noise":90}})")) < spread(noisy) * 0.6);
    const Px edge = painted([](int x, int) { const int v = x < W / 2 ? 90 : 160; return std::array{v, v, v}; });
    const Px sharp = made(edge, R"({"values":{"sharpen":120}})");
    WCHECK(px(sharp, W / 2, 30, 1) > 162 && px(sharp, W / 2 - 1, 30, 1) < 88 && std::abs(px(sharp, 8, 30, 1) - 90) <= 1);
    const Px grey = flat(128, 128, 128);
    const Px dark = made(grey, R"({"values":{"vignette":-80}})");
    WCHECK(px(dark, 0, 0, 1) < 90 && std::abs(px(dark, W / 2, H / 2, 1) - 128) <= 2);
    const Px grain = made(grey, R"({"values":{"grain":60}})");
    WCHECK(spread(grain) > 1.5 && made(grey, R"({"values":{"grain":60}})") == grain);  // the same grain each time
    // Turned, the corners have nothing in them; made larger, they are full again.
    const Px turned = made(grey, R"({"values":{"rotate":8}})");
    WCHECK(turned[3] == 0 && px(turned, W / 2, H / 2, 3) == 255);
    WCHECK(made(grey, R"({"values":{"rotate":8,"scale":140}})")[3] == 255);
}
WTEST(photo_raw_masks_hold_what_is_done_to_their_place) {
    const Px grey = flat(100, 100, 100);
    const auto lit = [&](const char* json, int x, int y) { return px(made(grey, json), x, y, 1); };
    const char* line = R"({"masks":[{"kind":"linear","from":[20,32],"to":[70,32],"values":{"exposure":2}}]})";
    WCHECK(lit(line, 5, 30) > 140 && lit(line, 90, 30) == 100 && lit(line, 45, 30) > 102 && lit(line, 45, 30) < lit(line, 5, 30));
    const char* ring = R"({"masks":[{"kind":"radial","from":[48,32],"to":[68,46],"feather":0.4,"values":{"exposure":2}}]})";
    WCHECK(lit(ring, 48, 32) > 140 && lit(ring, 4, 4) == 100);
    const char* out = R"({"masks":[{"kind":"radial","invert":true,"from":[48,32],"to":[68,46],"feather":0.4,"values":{"exposure":2}}]})";
    WCHECK(lit(out, 48, 32) == 100 && lit(out, 4, 4) > 140);
    const char* brush = R"({"masks":[{"kind":"brush","strokes":[{"points":[10,32,86,32],"size":16,"feather":0.2},{"points":[48,32],"size":20,"feather":0,"erase":true}],"values":{"exposure":2}}]})";
    WCHECK(lit(brush, 20, 32) > 140 && lit(brush, 20, 8) == 100 && lit(brush, 48, 32) == 100);
    WCHECK(made(grey, R"({"masks":[{"on":false,"kind":"radial","from":[48,32],"to":[68,46],"values":{"exposure":2}}]})") == grey);
    const Px light = made(ramp(), R"({"masks":[{"kind":"light","low":0.7,"high":1,"soft":0.05,"values":{"saturation":0,"exposure":-2}}]})");
    WCHECK(px(light, 90, 9, 1) < px(ramp(), 90, 9, 1) - 20 && px(light, 20, 9, 1) == px(ramp(), 20, 9, 1));
    // Where it reaches is shown in red.
    const Raw r = settings(ring);
    const Px seen = develop(r, RawSource(grey, {0, 0, W, H}), {0, 0, 1, W, H}, nullptr, 1);
    WCHECK(px(seen, 48, 32, 0) > px(seen, 48, 32, 1) + 60 && px(seen, 4, 4, 0) == px(seen, 4, 4, 1));
}
WTEST(photo_raw_a_small_picture_is_the_large_one_made_small) {
    constexpr int w = 640, h = 420;
    const Px p = painted([](int x, int y) { const int v = 60 + static_cast<int>(70 * std::sin(x / 23.0) * std::cos(y / 31.0) + 70); return std::array{std::min(255, v + 20), v, std::max(0, v - 30)}; }, w, h);
    const RawSource from(p, {0, 0, w, h});
    const Raw r = settings(R"({"values":{"exposure":0.4,"contrast":20,"clarity":40,"dehaze":25,"shadows":30,"vignette":-30,"temp":12,"glow":20,"rotate":2},"masks":[{"kind":"radial","from":[300,200],"to":[420,300],"values":{"exposure":0.8}}]})");
    const Px large = develop(r, from, {0, 0, 1, w, h}), little = develop(r, from, {0, 0, 0.25, w / 4, h / 4});
    double most = 0, sum = 0;
    int n = 0;
    for (int y = 4; y < h / 4 - 4; ++y) for (int x = 6; x < w / 4 - 6; ++x) {
        double s = 0;
        for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) s += large[(static_cast<size_t>(y * 4 + j) * w + x * 4 + i) * 4 + 1] / 16.0;
        const double d = std::fabs(s - little[(static_cast<size_t>(y) * (w / 4) + x) * 4 + 1]);
        most = std::max(most, d); sum += d; ++n;
    }
    std::printf("  a quarter of the size: %.2f of 255 apart on the whole, %.1f at the most\n", sum / n, most);
    WCHECK(sum / n < 1.5 && most < 8);
    // A part of the view is that part of the whole view.
    const Px part = develop(r, from, {200, 120, 1, 64, 48});
    int off = 0;
    for (int y = 0; y < 48; ++y) for (int x = 0; x < 64; ++x) for (size_t c = 0; c < 4; ++c) off = std::max(off, std::abs(part[(static_cast<size_t>(y) * 64 + x) * 4 + c] - large[(static_cast<size_t>(y + 120) * w + x + 200) * 4 + c]));
    std::printf("  a part of the view: %d of 255 from the same place in all of it\n", off);
    WCHECK(off <= 2);
}
WTEST(photo_raw_settings_out_of_a_file_do_no_harm) {
    const Raw r = settings(R"({"values":{"exposure":900,"nothing":4,"contrast":"x"},"glow":"none such","curves":{"all":[[300,-5],[10]],"red":7},"spots":[{},{},{},{},{},{},{},{},{},{}],"masks":[{"kind":"what","strokes":[{"points":[1]}],"from":[1e300,2]},5]})");
    WCHECK(r.number("exposure") == 5 && r.number("contrast") == 0 && r.glow == "bloom" && r.spots.size() == 8 && r.masks.size() == 2);
    WCHECK(made(ramp(), r).size() == ramp().size());
    // What is written is read again as it was.
    const Raw full = settings(R"({"values":{"temp":12,"shadow.hue":200},"grey":true,"glow":"streak","vignette":"paint","curves":{"all":[[0,10],[255,240]]},"spots":[{"hsl":[0.1,0.5,0.5],"hue":0.25}],"masks":[{"name":"Sky","kind":"brush","strokes":[{"points":[1,2,3,4],"size":30}],"values":{"dehaze":20}}]})");
    WCHECK(rawToJson(rawFromJson(rawToJson(full))).dump(0) == rawToJson(full).dump(0) && !full.plain());
    // Where the view is nowhere near the picture there is nothing in it.
    const Px none = develop(full, RawSource(ramp(), {0, 0, W, H}), {5000, 5000, 1, 8, 8});
    WCHECK(std::ranges::all_of(none, [&, i = size_t{0}](uint8_t v) mutable { return i++ % 4 != 3 || v == 0; }));
}
WTEST(photo_raw_auto_and_upright) {
    const Px dim = painted([](int x, int) { const int v = 10 + x / 3; return std::array{v, v, v}; });
    Raw a;
    rawAuto(RawSource(dim, {0, 0, W, H}), a);
    WCHECK(a.number("exposure") > 0.3 && spread(made(dim, a)) > spread(dim) && px(made(dim, a), W / 2, 9, 1) > px(dim, W / 2, 9, 1) + 15);
    // Bars that lean by three degrees stand again.
    constexpr int w = 480, h = 360;
    const Px bars = painted([](int x, int y) { const double t = 3 * 3.14159265 / 180, u = x * std::cos(t) + y * std::sin(t); const double near_ = std::sin(u / 30 * 3.14159265) * 30 / 3.14159265; const int v = 125 + static_cast<int>(75 * std::clamp(near_, -1.0, 1.0)); return std::array{v, v, v}; }, w, h);  // smooth at the edges, as a photograph is
    Raw u;
    rawUpright(RawSource(bars, {0, 0, w, h}), Upright::Vertical, u);
    WCHECK(std::fabs(std::fabs(u.number("rotate")) - 3) < 0.4);
    const Px stood = made(bars, u, w, h);
    int lean = 0;  // a column of the middle is one colour from top to bottom
    for (int x = 180; x < 300; ++x) { int lo = 255, hi = 0; for (int y = 60; y < 300; y += 8) { const int v = stood[(static_cast<size_t>(y) * w + x) * 4]; lo = std::min(lo, v); hi = std::max(hi, v); } lean += hi - lo > 60; }
    WCHECK(lean < 30);
    rawUpright(RawSource(bars, {0, 0, w, h}), Upright::Off, u);
    WCHECK(u.plain());
}
WTEST(photo_raw_places_are_mended_before_anything_else) {
    constexpr int w = 240, h = 160;
    // A soft slope with a dark spot on it, and a place that looks otherwise.
    const auto slope = [](int x, int y) { const int v = 110 + x / 4 + (x * 7 + y * 13) % 5; return std::array{v, v - 10, v - 20}; };
    const Px clean = painted(slope, w, h), dirty = painted([&](int x, int y) { return std::hypot(x - 120, y - 80) < 7 ? std::array{20, 15, 10} : slope(x, y); }, w, h);
    const RawSource from(dirty, {0, 0, w, h});
    const auto of = [&](const char* kind, const char* more = "") {
        const Raw r = settings((std::string(R"({"fixes":[{"kind":")") + kind + R"(","points":[120,80],"size":22,"feather":0.2)" + more + "}]}").c_str());
        RawFixed fixed;
        return develop(r, fixed.of(r, from), {0, 0, 1, w, h});
    };
    const auto near_ = [&](const Px& p) { int m = 0; for (int y = 70; y < 90; ++y) for (int x = 110; x < 130; ++x) for (size_t c = 0; c < 3; ++c) { const size_t i = (static_cast<size_t>(y) * w + static_cast<size_t>(x)) * 4 + c; m = std::max(m, std::abs(p[i] - clean[i])); } return m; };
    for (const char* kind : {"remove", "heal"}) { const Px p = of(kind); std::printf("  %s: %d of 255 from the picture without the spot\n", kind, near_(p)); WCHECK(near_(p) <= 14); bool rest = true; for (int x = 0; x < 100; ++x) rest = rest && p[(80u * w + static_cast<size_t>(x)) * 4] == dirty[(80u * w + static_cast<size_t>(x)) * 4]; WCHECK(rest); }
    // A clone is what lies where it was told, and half of it at half the strength.
    const Px copy = of("clone", R"(,"by":[60,0])"), half = of("clone", R"(,"by":[60,0],"opacity":0.5)");
    const auto at = [&](const Px& p, int x) { return static_cast<int>(p[(80u * w + static_cast<size_t>(x)) * 4]); };
    WCHECK(at(copy, 120) == at(dirty, 180) && std::abs(at(half, 120) - (at(dirty, 180) + at(dirty, 120)) / 2) <= 1);
    // An eye that shines red is dark again, and what is not red is left.
    const Px eye = painted([](int x, int y) { return std::hypot(x - 40, y - 30) < 8 ? std::array{210, 50, 50} : std::array{190, 160, 140}; });
    const Raw r = settings(R"({"fixes":[{"kind":"eye","points":[40,30],"size":30,"feather":0}]})");
    RawFixed fixed;
    const Px seen = develop(r, fixed.of(r, RawSource(eye, {0, 0, W, H})), {0, 0, 1, W, H});
    WCHECK(px(seen, 40, 30, 0) < 60 && px(seen, 51, 30, 0) == 190);
    // Told one more, it starts from what it had; told less, from the start; none: the very picture.
    Raw two = r;
    two.fixes.push_back(two.fixes[0]);
    const RawSource again(eye, {0, 0, W, H});
    (void)fixed.of(two, again);
    WCHECK(&fixed.of(Raw{}, again) == &again);
    WCHECK(!r.plain() && rawToJson(rawFromJson(rawToJson(r))).dump(0) == rawToJson(r).dump(0));
}
WTEST(photo_raw_a_mask_is_made_of_parts) {
    const Px grey = flat(100, 100, 100);
    const auto lit = [&](const char* how, int x, bool invert = false) {
        const std::string j = std::string(R"({"masks":[{"kind":"radial","invert":)") + (invert ? "true" : "false") + R"(,"from":[30,32],"to":[50,60],"feather":0.05,"values":{"exposure":2},"parts":[{"how":")" + how + R"(","kind":"radial","from":[55,32],"to":[75,60],"feather":0.05}]}]})";
        return px(made(grey, j.c_str()), x, 32, 1) > 140;
    };
    // x 20 is in the first only, 42 in both, 65 in the second only, 90 in none.
    WCHECK(lit("add", 20) && lit("add", 42) && lit("add", 65) && !lit("add", 90));
    WCHECK(lit("subtract", 20) && !lit("subtract", 42) && !lit("subtract", 65));
    WCHECK(!lit("intersect", 20) && lit("intersect", 42) && !lit("intersect", 65));
    WCHECK(!lit("add", 20, true) && lit("add", 90, true));
    const Raw r = settings(R"({"masks":[{"kind":"light","values":{"exposure":1},"parts":[{"how":"subtract","kind":"brush","strokes":[{"points":[1,2]}]}]}]})");
    WCHECK(r.masks[0].parts.size() == 1 && r.masks[0].parts[0].how == "subtract" && rawToJson(rawFromJson(rawToJson(r))).dump(0) == rawToJson(r).dump(0));
}
WTEST(photo_raw_looks_and_tables_of_colours) {
    WCHECK(rawLooks().size() >= 20);
    const Px busy = painted([](int x, int y) { return std::array{(x * 5 + y * 3) % 256, (x * 2 + y * 7) % 200 + 20, (x * y) % 230}; });
    for (const RawProfile& p : rawLooks()) {
        Raw r;
        r.look = {std::string(p.name), "", 1};
        const Px one = made(busy, r);
        WCHECK(apart(one, busy) > 8);
        r.look.amount = 0;
        WCHECK(r.plain() && made(busy, r) == busy);
        if (p.group == "B&W" && p.name != "Silver") { const Px g = [&] { Raw q; q.look = {std::string(p.name), "", 1}; return made(busy, q); }(); WCHECK(std::abs(px(g, 20, 20, 0) - px(g, 20, 20, 2)) <= 2); }
    }
    // Twice as strong is twice as far, where there is room for it.
    Raw r;
    r.look = {"Clean", "", 1};
    const Px mid = flat(90, 120, 150), one = made(mid, r);
    r.look.amount = 2;
    const Px two = made(mid, r);
    for (int c = 0; c < 3; ++c) WCHECK(std::abs((px(two, 5, 5, c) - px(mid, 5, 5, c)) - 2 * (px(one, 5, 5, c) - px(mid, 5, 5, c))) <= 2);
    // A table from a file, and one that is not there.
    const std::filesystem::path at = std::filesystem::temp_directory_path() / "raw-table-test.cube";
    { std::ofstream out(at); out << "LUT_3D_SIZE 2\n"; for (int b = 0; b < 2; ++b) for (int g = 0; g < 2; ++g) for (int q = 0; q < 2; ++q) out << b << " " << g << " " << q << "\n"; }  // red for blue
    const auto name = at.u8string();
    Raw t;
    t.tables.push_back({"swap", std::string(name.begin(), name.end()), 1});
    const Px swapped = made(flat(200, 100, 40), t);
    WCHECK(std::abs(px(swapped, 3, 3, 0) - 40) <= 1 && std::abs(px(swapped, 3, 3, 1) - 100) <= 1 && std::abs(px(swapped, 3, 3, 2) - 200) <= 1);
    t.tables[0].file += ".gone";
    WCHECK(made(busy, t) == busy);
    std::filesystem::remove(at);
}
WTEST(photo_raw_lines_that_are_drawn_stand_up_and_corners_are_filled) {
    constexpr int w = 400, h = 300;
    const Rect all{0, 0, w, h};
    Raw r = settings(R"({"values":{"vertical":30,"horizontal":-20,"rotate":4,"scale":120,"aspect":15,"distortion":25,"offsetX":6,"offsetY":-4}})");
    const RawMap map(r, all);
    double worst = 0;
    for (int y = 20; y < h; y += 40) for (int x = 20; x < w; x += 40) { double a = x, b = y; if (!map.under(a, b)) continue; map.over(a, b); worst = std::max(worst, std::hypot(a - x, b - y)); }
    WCHECK(worst < 0.05);
    // Two lines that lean towards each other: afterwards both stand. Two that lie as well: those lie.
    const RawSource from(painted([](int x, int y) { return std::array{x % 255, y % 255, 90}; }, w, h), all);
    for (const char* lines : {R"({"guides":[[100,40,70,260],[300,40,330,260]]})", R"({"guides":[[100,40,70,260],[300,40,330,260],[60,60,340,80],[60,240,340,225]]})"}) {
        Raw g = settings(lines);
        rawUpright(from, Upright::Guided, g);
        const RawMap m(g, all);
        for (const auto& l : g.guides) { double x0 = l[0], y0 = l[1], x1 = l[2], y1 = l[3]; const bool up = std::fabs(x1 - x0) < std::fabs(y1 - y0); m.over(x0, y0); m.over(x1, y1); const double lean = std::fabs(up ? std::atan2(x1 - x0, y1 - y0) : std::atan2(y1 - y0, x1 - x0)) * 180 / 3.14159265; WCHECK(std::min(lean, 180 - lean) < 0.6); }
        WCHECK(g.number("vertical") != 0);
    }
    r = settings(R"({"values":{"vertical":45,"rotate":5}})");
    const auto clear = [&](const Raw& q) { const Px p = develop(q, from, {0, 0, 1, w, h}); int n = 0; for (size_t i = 3; i < p.size(); i += 4) n += p[i] < 250; return n; };
    WCHECK(clear(r) > 1000);
    r.fit = true;
    WCHECK(clear(r) == 0);
}
WTEST(photo_raw_shows_what_is_sharpened_and_where_dust_is) {
    const Px edge = painted([](int x, int y) { const bool spot = std::hypot(x - 20, y - 20) < 1.6; const int v = spot ? 100 : x < 60 ? 130 : 200; return std::array{v, v, v}; });
    const Raw r = settings(R"({"values":{"sharpen":40,"sharpenMask":60}})");
    const RawSource from(edge, {0, 0, W, H});
    const Px sharp = develop(r, from, {0, 0, 1, W, H}, nullptr, kRawEdges), dust = develop(Raw{}, from, {0, 0, 1, W, H}, nullptr, kRawDust - 50);
    WCHECK(px(sharp, 60, 45, 0) > 200 && px(sharp, 85, 45, 0) < 10);
    WCHECK(px(dust, 20, 20, 0) > 200 && px(dust, 40, 40, 0) < 10);
}
WTEST(photo_raw_on_a_layer_and_through_the_library) {
    qd_photo* d = qd_photo_new(64, 48, "#646464");
    WCHECK(d != nullptr);
    if (!d) return;
    auto values = Json::parse(qd_photo_raw_values_json());
    WCHECK(values.ok() && values->at("whole").size() == rawValues().size() && values->at("mask").size() == rawLocalValues().size());
    qd_photo_raw* raw = qd_photo_raw_open(d);
    WCHECK(raw != nullptr);
    if (raw) {
        std::array<int, 4> at{};
        qd_photo_raw_area(raw, at.data());
        WCHECK(at[2] == 64 && at[3] == 48);
        Px out(64 * 48 * 4);
        std::array<uint32_t, 768> counts{};
        const char* set = R"({"values":{"exposure":1}})";
        WCHECK(qd_photo_raw_draw(raw, set, 0, 0, 1, 64, 48, 0, out.data(), counts.data()) && counts[256 + out[1]] == 64u * 48u);
        WCHECK(!qd_photo_raw_draw(raw, set, 0, 0, 0, 64, 48, 0, out.data(), nullptr));
        WCHECK(qd_photo_raw_draw(raw, set, 0, 0, 1, 64, 48, 0, out.data(), nullptr));
        qd_photo_raw_close(raw);
        // What the window showed is what the layer becomes, in one step that can be taken back.
        WCHECK(qd_photo_do(d, "filter.raw", R"({"raw":{"values":{"exposure":1}}})"));
        qd_photo_view v{};
        v.width = 64; v.height = 48; v.zoom = 1; v.ants = -1; v.ants_scale = 1;
        Px seen(64 * 48 * 4);
        WCHECK(qd_photo_draw(d, &v, seen.data()));
        WCHECK(std::abs(seen[(20 * 64 + 20) * 4 + 1] - out[(20 * 64 + 20) * 4 + 1]) <= 1);
        auto now = Json::parse(qd_photo_json(d));
        WCHECK(now.ok() && now->at("history").asArray().back().asString() == "Raw Develop");
        WCHECK(!qd_photo_do(d, "filter.raw", R"({"raw":{}})"));  // nothing asked for is no step
    }
    qd_photo_free(d);
}
