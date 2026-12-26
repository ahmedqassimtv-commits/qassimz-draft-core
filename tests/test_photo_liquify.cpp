// Liquify: where a stroke moves the picture to, that what is frozen stays, and that the same strokes make the same picture.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "qassimz/draft_photo.h"
#include "qd/core/Json.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Document.h"
#include "qd/photo/Liquify.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define LTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define LCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::photo;

namespace {
constexpr int W = 200, H = 120;
std::vector<uint8_t> dot(int cx, int cy, int r = 6) {
    std::vector<uint8_t> p(static_cast<size_t>(W) * H * 4, 255);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) if (std::hypot(x - cx, y - cy) <= r) for (size_t c = 0; c < 3; ++c) p[(static_cast<size_t>(y) * W + x) * 4 + c] = 0;
    return p;
}
struct Where { double x = 0, y = 0, n = 0; };
Where dark(const std::vector<uint8_t>& p) { Where w; for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { const double k = (255 - p[(static_cast<size_t>(y) * W + x) * 4]) / 255.0; w.x += x * k; w.y += y * k; w.n += k; } if (w.n > 0) { w.x /= w.n; w.y /= w.n; } return w; }
LiquidStroke stroke(const char* tool, std::vector<std::array<float, 3>> points, float size = 60) { LiquidStroke s; s.tool = tool; s.points = std::move(points); s.size = size; return s; }
std::vector<uint8_t> made(const std::vector<uint8_t>& p, const std::vector<LiquidStroke>& all) { LiquidNet net({0, 0, W, H}); for (const auto& s : all) net.play(s); return liquified(net, RawSource(p, {0, 0, W, H}), {0, 0, 1, W, H}, true); }
}  // namespace

LTEST(photo_liquify_moves_with_the_hand) {
    const auto p = dot(80, 60);
    LCHECK(made(p, {}) == p);
    // Pushed to the right by twenty the dot goes most of the way; more pressure, farther; and it keeps about its size.
    const Where a = dark(made(p, {stroke("warp", {{80, 60, 0}, {100, 60, 0}})}));
    LCHECK(a.x > 90 && a.x < 101 && std::fabs(a.y - 60) < 0.5 && std::fabs(a.n / dark(p).n - 1) < 0.35);
    auto soft = stroke("warp", {{80, 60, 0}, {100, 60, 0}});
    soft.pressure = 30;
    LCHECK(dark(made(p, {soft})).x < a.x - 4 && dark(made(p, {soft})).x > 81);
    // A quick hand and a slow one come to the same.
    LCHECK(std::fabs(dark(made(p, {stroke("warp", {{80, 60, 0}, {85, 60, 0}, {90, 60, 0}, {95, 60, 0}, {100, 60, 0}})})).x - a.x) < 1);
    // Up: to the left, down: to the right.
    LCHECK(dark(made(p, {stroke("push", {{80, 60, 0}, {80, 50, 0}})})).x < 78 && dark(made(p, {stroke("push", {{80, 60, 0}, {80, 70, 0}})})).x > 82);
}
LTEST(photo_liquify_swells_shrinks_and_turns) {
    const auto p = dot(80, 60, 10);
    const double was = dark(p).n;
    LCHECK(dark(made(p, {stroke("bloat", {{80, 60, 0.5f}})})).n > was * 1.3 && dark(made(p, {stroke("pucker", {{80, 60, 0.5f}})})).n < was * 0.75);
    const auto beside = dot(95, 60, 4);  // turned round the middle of the brush it goes down, and back it goes up
    LCHECK(dark(made(beside, {stroke("twirl", {{80, 60, 0.6f}})})).y > 63 && dark(made(beside, {stroke("twirlBack", {{80, 60, 0.6f}})})).y < 57);
}
LTEST(photo_liquify_ice_and_going_back) {
    const auto p = dot(80, 60);
    std::vector<LiquidStroke> all;
    auto ice = stroke("freeze", {{80, 60, 0}, {80, 61, 0}, {80, 59, 0}, {80, 60, 0}, {81, 60, 0}, {80, 60, 0}}, 80);
    ice.density = 100;
    const auto push = stroke("warp", {{80, 60, 0}, {100, 60, 0}});
    LCHECK(std::fabs(dark(made(p, {ice, push})).x - 80) < 2);
    LiquidStroke none;
    none.tool = "maskNone";
    LCHECK(made(p, {ice, none, push}) == made(p, {push}));
    LiquidStroke every = none, turned = none, restore = none, fade = none;
    every.tool = "maskAll"; turned.tool = "maskInvert"; restore.tool = "restore"; fade.tool = "fade"; fade.amount = 50;
    LCHECK(made(p, {every, push}) == p && made(p, {every, turned, push}) == made(p, {push}) && made(p, {push, restore}) == p);
    const double full = dark(made(p, {push})).x, half = dark(made(p, {push, fade})).x;
    LCHECK(half > 82 && half < full - 4);
    std::vector<LiquidStroke> back{push};
    for (int i = 0; i < 4; ++i) back.push_back(stroke("reconstruct", {{90, 60, 0}, {95, 60, 0}, {85, 60, 0}, {90, 60, 0}}, 120));
    LCHECK(dark(made(p, back)).x < full - 6);
    // Kept and read again it is the same; and nothing out of a file does harm.
    const auto kept = liquidFromJson(*Json::parse(liquidToJson(std::vector{ice, push, fade}).dump(0)));
    LCHECK(kept.size() == 3 && made(p, kept) == made(p, {ice, push, fade}));
    LCHECK(liquidFromJson(*Json::parse(R"([{"tool":"none"},{"tool":"warp","size":1e99,"points":[1,2]},7,{"tool":"bloat","points":[1e99,null,-4]}])")).size() == 2);
    LiquidNet strip({0, 0, 3000, 2});
    strip.play(stroke("twirl", {{1500, 1, 1}, {1600, 1, 1}}, 15000));
    LCHECK(std::isfinite(strip.moved(1500, 1)[0]));
}
LTEST(photo_liquify_through_the_library) {
    qd_photo* doc = qd_photo_new(W, H, "#FFFFFF");
    LCHECK(doc && qd_photo_do(doc, "shape.new", R"({"kind":"ellipse","x":70,"y":50,"w":20,"h":20,"fill":"#000000"})") != 0);
    LCHECK(qd_photo_do(doc, "layer.rasterize", "{}") != 0);
    qd_photo_liquid* net = qd_photo_liquid_open(doc);
    LCHECK(net != nullptr);
    if (net) {
        LCHECK(!qd_photo_liquid_to(net, 1, 1, 0) && !qd_photo_liquid_begin(net, R"({"tool":"hammer"})") && !qd_photo_liquid_undo(net, 1));
        LCHECK(qd_photo_liquid_begin(net, R"({"tool":"warp","size":60})") && qd_photo_liquid_to(net, 80, 60, 0) && qd_photo_liquid_to(net, 100, 60, 0));
        double by[3] = {};
        LCHECK(qd_photo_liquid_net(net, 95, 60, by) && by[0] < -5 && by[2] == 0);
        const std::string kept = qd_photo_liquid_strokes(net);
        LCHECK(qd_photo_liquid_undo(net, 1) && qd_photo_liquid_net(net, 95, 60, by) && by[0] == 0 && qd_photo_liquid_undo(net, -1) && qd_photo_liquid_strokes(net) == kept && qd_photo_liquid_net(net, 95, 60, by) && by[0] < -5);
        LCHECK(qd_photo_liquid_load(net, "[]") && qd_photo_liquid_load(net, kept.c_str()) && !qd_photo_liquid_load(net, "{"));
        LCHECK(qd_photo_do(doc, "filter.liquify", ("{\"strokes\":" + kept + "}").c_str()) != 0 && !qd_photo_do(doc, "filter.liquify", R"({"strokes":[]})"));
        qd_photo_liquid_close(net);
    }
    qd_photo_free(doc);
}
