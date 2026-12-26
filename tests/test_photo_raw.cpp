// Camera Raw: what each slider does to pixels that are known, that a small picture of the result is the result made small,
// and that settings out of a file cannot do harm.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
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
        WCHECK(now.ok() && now->at("history").asArray().back().asString() == "Camera Raw Filter");
        WCHECK(!qd_photo_do(d, "filter.raw", R"({"raw":{}})"));  // nothing asked for is no step
    }
    qd_photo_free(d);
}
