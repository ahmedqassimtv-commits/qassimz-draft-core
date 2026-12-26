#include "qd/photo/Brush.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#ifndef __wasm__
#include <mutex>
#endif

#include "qd/core/JobSystem.h"
#include "qd/photo/Document.h"
#include "qd/photo/Paint.h"

namespace qd::photo {
namespace {
constexpr float kPi = std::numbers::pi_v<float>;

#ifdef __wasm__  // the browser's build has one thread, and a library without locks
struct Lock { explicit Lock(int&) {} };
int g_mutex = 0;
#else
using Lock = std::lock_guard<std::mutex>;
std::mutex g_mutex;
#endif

float noise(int x, int y, uint32_t seed = 0) {
    uint32_t h = (static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u) ^ (seed * 2246822519u);
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65535;
}
float smooth(float x, float y, uint32_t seed) {  // noise without steps
    const float fx = std::floor(x), fy = std::floor(y);
    float kx = x - fx, ky = y - fy;
    kx = kx * kx * (3 - 2 * kx);
    ky = ky * ky * (3 - 2 * ky);
    const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    const float a = noise(ix, iy, seed), b = noise(ix + 1, iy, seed), c = noise(ix, iy + 1, seed), d = noise(ix + 1, iy + 1, seed);
    return (a + (b - a) * kx) * (1 - ky) + (c + (d - c) * kx) * ky;
}

BrushTipPtr made(BrushTip t) {
    t.smaller.clear();
    int w = t.width, h = t.height;
    while (w > 8 && h > 8 && t.smaller.size() < 8) {
        const std::vector<uint8_t>& from = t.smaller.empty() ? t.grey : t.smaller.back();
        const int nw = (w + 1) / 2, nh = (h + 1) / 2;
        std::vector<uint8_t> to(static_cast<size_t>(nw) * nh);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x) {
                const auto at = [&](int i, int j) { return i < w && j < h ? int{from[static_cast<size_t>(j) * w + i]} : 0; };
                to[static_cast<size_t>(y) * nw + x] = static_cast<uint8_t>((at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1) + 2) / 4);
            }
        t.smaller.push_back(std::move(to));
        w = nw;
        h = nh;
    }
    return std::make_shared<const BrushTip>(std::move(t));
}

// The tips the program comes with, drawn here: nobody's pictures, and nothing to install.
std::vector<BrushTipPtr> ours() {
    std::vector<BrushTipPtr> list;
    const auto add = [&](const char* id, const char* name, int size, auto&& at) {  // at(x, y) from -1 to 1: how much it paints
        BrushTip t{std::string("effectdraft-") + id, name, size, size, {}};
        t.grey.reserve(static_cast<size_t>(size) * size);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2 - 1, v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * 2 - 1;
                t.grey.push_back(static_cast<uint8_t>(std::lround(255 * std::clamp(at(u, v, x, y), 0.0f, 1.0f))));
            }
        list.push_back(made(std::move(t)));
    };
    const auto soft = [](float d, float from, float to) { const float k = std::clamp((to - d) / (to - from), 0.0f, 1.0f); return k * k * (3 - 2 * k); };
    // An outline that is not quite round.
    const auto blob = [](float u, float v, float by, uint32_t seed) { const float a = std::atan2(v, u); return std::hypot(u, v) + by * (smooth(std::cos(a) * 2 + 9, std::sin(a) * 2 + 9, seed) - 0.5f) + by * 0.6f * (smooth(std::cos(a) * 6 + 19, std::sin(a) * 6 + 19, seed) - 0.5f); };
    add("chalk", "Chalk", 96, [&](float u, float v, int x, int y) {
        const float edge = soft(std::max(std::fabs(u), std::fabs(v) * 1.25f) + 0.22f * (smooth(u * 9 + 20, v * 9 + 20, 3) - 0.5f), 0.7f, 0.9f), g = smooth(static_cast<float>(x) / 3, static_cast<float>(y) / 3, 5) * 0.6f + noise(x, y, 6) * 0.4f;
        return edge * std::clamp((g - 0.36f) * 4.5f, 0.0f, 1.0f);
    });
    add("charcoal", "Charcoal", 128, [&](float u, float v, int x, int y) {
        const float g = smooth(static_cast<float>(x) / 2.2f, static_cast<float>(y) / 7, 11) * 0.65f + noise(x, y, 12) * 0.35f;
        return soft(blob(u, v * 1.6f, 0.35f, 13), 0.35f, 0.92f) * std::clamp((g - 0.42f) * 4, 0.0f, 1.0f);
    });
    add("pastel", "Pastel", 112, [&](float u, float v, int x, int y) {
        const float g = smooth(static_cast<float>(x) / 5, static_cast<float>(y) / 5, 21) * 0.7f + noise(x, y, 22) * 0.3f;
        return soft(blob(u, v, 0.3f, 23), 0.55f, 0.92f) * std::clamp((g - 0.25f) * 2.4f, 0.0f, 1.0f);
    });
    add("bristles", "Dry Bristles", 128, [&](float u, float v, int x, int y) {
        // Hairs side by side, each a spot of its own weight.
        float best = 0;
        for (int i = 0; i < 46; ++i) {
            const float hx = (static_cast<float>(i) + 0.5f) / 23 - 1 + (noise(i, 1, 31) - 0.5f) * 0.05f, hy = (noise(i, 2, 31) - 0.5f) * 0.5f * std::sqrt(std::max(0.0f, 1 - hx * hx));
            const float r = 0.018f + 0.03f * noise(i, 3, 31), d = std::hypot(u - hx * 0.95f, (v - hy) * 0.8f);
            best = std::max(best, soft(d, r * 0.4f, r * 1.3f) * (0.35f + 0.65f * noise(i, 4, 31)));
        }
        return best * (0.75f + 0.25f * noise(x, y, 32));
    });
    add("sponge", "Sponge", 128, [&](float u, float v, int x, int y) {
        const float g = smooth(static_cast<float>(x) / 9, static_cast<float>(y) / 9, 41) * 0.6f + smooth(static_cast<float>(x) / 4, static_cast<float>(y) / 4, 42) * 0.4f;
        return soft(blob(u, v, 0.4f, 43), 0.6f, 0.9f) * std::clamp((g - 0.48f) * 8, 0.0f, 1.0f);
    });
    add("watercolour", "Watercolor", 160, [&](float u, float v, int x, int y) {
        const float d = blob(u, v, 0.28f, 51), body = soft(d, 0.76f, 0.88f), rim = body * std::clamp((d - 0.6f) * 4.2f, 0.0f, 1.0f);
        return body * (0.34f + 0.22f * smooth(static_cast<float>(x) / 22, static_cast<float>(y) / 22, 52)) + rim * 0.42f;
    });
    add("spatter", "Spatter", 160, [&](float u, float v, int, int) {
        float best = 0;
        for (int i = 0; i < 90; ++i) {
            const float a = noise(i, 1, 61) * 2 * kPi, far = std::pow(noise(i, 2, 61), 0.8f) * 0.92f, r = 0.012f + 0.085f * std::pow(noise(i, 3, 61), 4.0f) * (1.2f - far);
            best = std::max(best, soft(std::hypot(u - std::cos(a) * far, v - std::sin(a) * far), r * 0.75f, r * 1.25f));
        }
        return best;
    });
    add("smoke", "Smoke", 192, [&](float u, float v, int, int) {
        float g = 0;
        for (int k = 0; k < 4; ++k) g += smooth(u * (2 << k) + 30, v * (2 << k) + 30, 71 + static_cast<uint32_t>(k)) / static_cast<float>(2 << k);
        return soft(std::hypot(u, v), 0.1f, 1.0f) * std::clamp((g - 0.28f) * 1.9f, 0.0f, 1.0f);
    });
    add("star", "Star", 128, [&](float u, float v, int, int) {
        const float a = std::atan2(u, -v), wedge = std::fabs(std::remainder(a, 2 * kPi / 5)), r = std::hypot(u, v), x = r * std::cos(wedge), y = r * std::sin(wedge);
        const float ox = 0.96f, ix = 0.38f * std::cos(kPi / 5), iy = 0.38f * std::sin(kPi / 5), len = std::hypot(ox - ix, iy);
        return std::clamp(0.5f + ((ox - x) * iy - y * (ox - ix)) / len * 64, 0.0f, 1.0f);
    });
    add("leaf", "Leaf", 160, [&](float u, float v, int, int) {
        const float half = 0.36f * std::sin(std::clamp((v + 0.9f) / 1.55f, 0.0f, 1.0f) * kPi) * (1.1f - 0.25f * v), d = half - std::fabs(u);
        const float stem = v > 0.6f && v < 0.95f ? 0.02f - std::fabs(u) : -1, vein = std::min(std::fabs(u) * 60, std::fabs(std::remainder(v + std::fabs(u) * 0.8f, 0.17f)) * 60);
        return std::max(std::clamp(d * 70, 0.0f, 1.0f) * (0.62f + 0.38f * std::clamp(vein, 0.0f, 1.0f)), std::clamp(stem * 70 + 0.5f, 0.0f, 1.0f));
    });
    add("grass", "Grass", 160, [&](float u, float v, int, int) {
        const float t = std::clamp((0.95f - v) / 1.9f, 0.0f, 1.0f), mid = -0.35f + 0.75f * t * t, half = 0.085f * std::pow(1 - t, 0.7f);
        return v > 0.95f || v < -0.95f ? 0.0f : std::clamp((half - std::fabs(u - mid)) * 60 + 0.5f, 0.0f, 1.0f) * (0.7f + 0.3f * t);
    });
    add("block", "Block", 16, [](float, float, int, int) { return 1.0f; });
    add("flat", "Flat", 128, [&](float u, float v, int, int) { return std::clamp((0.96f - std::fabs(u)) * 60, 0.0f, 1.0f) * std::clamp((0.2f - std::fabs(v)) * 60, 0.0f, 1.0f); });
    return list;
}
std::vector<BrushTipPtr>& all() { static std::vector<BrushTipPtr> list = ours(); return list; }

// ---- JSON
constexpr std::array<std::string_view, static_cast<size_t>(Sway::By::Count)> kBy{"off", "fade", "pressure", "tilt", "wheel", "firstWay", "way", "firstTurn", "turn"};
constexpr std::array<std::string_view, static_cast<size_t>(Grain::Count)> kGrain{"multiply", "subtract", "darken", "overlay", "colorDodge", "colorBurn", "linearBurn", "hardMix", "linearHeight", "height"};
constexpr std::array<std::string_view, static_cast<size_t>(Brush::Look::Count)> kLook{"always", "once", "back"};
constexpr std::array<std::string_view, 3> kUnder{"no", "behind", "clear"};
constexpr std::array<std::string_view, static_cast<size_t>(Brush::Fold::Count)> kFold{"off", "upright", "level", "both", "diagonal", "radial", "mandala"};

// The same list of members writes and reads, so that neither can forget one the other knows.
struct Out {
    Json j = Json::object();
    void num(const char* k, float v) { j[k] = Json(static_cast<double>(v)); }
    void num(const char* k, int v) { j[k] = Json(static_cast<double>(v)); }
    void yes(const char* k, bool v) { j[k] = Json(v); }
    void word(const char* k, const std::string& v) { j[k] = Json(v); }
    template <typename E, size_t N> void pick(const char* k, E v, const std::array<std::string_view, N>& names) { j[k] = Json(std::string(names[static_cast<size_t>(v)])); }
    template <typename Fn> void part(const char* k, Fn&& fn) { Out o; fn(o); j[k] = std::move(o.j); }
};
struct In {
    const Json& j;
    void num(const char* k, float& v) { if (const double n = j.at(k).asNumber(v); std::isfinite(n)) v = static_cast<float>(n); }
    void num(const char* k, int& v) { if (const double n = j.at(k).asNumber(v); std::isfinite(n)) v = static_cast<int>(std::clamp(n, -1e6, 1e6)); }
    void yes(const char* k, bool& v) { v = j.at(k).asBool(v); }
    void word(const char* k, std::string& v) { if (j.contains(k)) v = j.at(k).asString(); }
    template <typename E, size_t N> void pick(const char* k, E& v, const std::array<std::string_view, N>& names) {
        if (const auto it = std::ranges::find(names, std::string_view(j.at(k).asString())); it != names.end()) v = static_cast<E>(it - names.begin());
    }
    template <typename Fn> void part(const char* k, Fn&& fn) { if (j.contains(k)) { In i{j.at(k)}; fn(i); } }
};
template <typename Io, typename S>
void sway(Io& io, const char* k, S& s) { io.part(k, [&](auto& o) { o.pick("by", s.by, kBy); o.num("steps", s.steps); o.num("jitter", s.jitter); o.num("least", s.least); }); }
template <typename Io, typename B>
void fields(Io& io, B& b) {
    io.num("size", b.size); io.num("hardness", b.hardness); io.num("opacity", b.opacity); io.num("flow", b.flow); io.num("spacing", b.spacing);
    io.yes("pressureSize", b.pressureSize); io.yes("pressureFlow", b.pressureFlow);
    io.word("tip", b.tip); io.num("angle", b.angle); io.num("roundness", b.roundness); io.yes("flipX", b.flipX); io.yes("flipY", b.flipY); io.yes("pencil", b.pencil);
    io.pick("under", b.under, kUnder);
    io.yes("shapes", b.shapes); sway(io, "sizes", b.sizes); sway(io, "angles", b.angles); sway(io, "rounds", b.rounds); io.num("tiltScale", b.tiltScale); io.yes("flipsX", b.flipsX); io.yes("flipsY", b.flipsY); io.yes("projected", b.projected);
    io.yes("scatters", b.scatters); io.yes("bothWays", b.bothWays); sway(io, "scatter", b.scatter); sway(io, "counts", b.counts); io.num("count", b.count);
    io.yes("textured", b.textured); io.yes("textureInvert", b.textureInvert); io.yes("textureEach", b.textureEach); io.word("texture", b.texture); io.num("textureScale", b.textureScale); io.num("textureBright", b.textureBright); io.num("textureContrast", b.textureContrast); io.num("depth", b.depth); io.pick("grain", b.grain, kGrain); sway(io, "depths", b.depths);
    io.yes("dual", b.dual);
    io.part("second", [&](auto& o) {
        auto& s = b.second;
        o.word("tip", s.tip); o.num("size", s.size); o.num("hardness", s.hardness); o.num("angle", s.angle); o.num("roundness", s.roundness); o.num("spacing", s.spacing); o.yes("flipX", s.flipX); o.yes("flipY", s.flipY); o.yes("flips", s.flips); o.yes("bothWays", s.bothWays);
        sway(o, "scatter", s.scatter); sway(o, "counts", s.counts); o.num("count", s.count); o.pick("grain", s.grain, kGrain);
    });
    io.yes("colours", b.colours); io.yes("coloursEach", b.coloursEach); sway(io, "inks", b.inks); io.num("hue", b.hue); io.num("saturation", b.saturation); io.num("brightness", b.brightness); io.num("purity", b.purity);
    io.yes("transfers", b.transfers); sway(io, "opacities", b.opacities); sway(io, "flows", b.flows);
    io.yes("posed", b.posed); io.yes("poseTilt", b.poseTilt); io.yes("poseTurn", b.poseTurn); io.yes("posePressure", b.posePressure);
    io.part("pose", [&](auto& o) { o.num("pressure", b.pose.pressure); o.num("tilt", b.pose.tilt); o.num("leaning", b.pose.leaning); o.num("turn", b.pose.turn); });
    io.yes("noise", b.noise); io.yes("wetEdges", b.wetEdges); io.yes("buildUp", b.buildUp); io.yes("keepsTexture", b.keepsTexture);
    io.yes("smooth", b.smooth); io.num("smoothing", b.smoothing); io.yes("pulled", b.pulled); io.yes("catchesUp", b.catchesUp); io.yes("catchesUpAtEnd", b.catchesUpAtEnd);
    io.word("pattern", b.pattern); io.num("wet", b.wet); io.num("load", b.load); io.num("mix", b.mix); io.yes("finger", b.finger); io.num("tolerance", b.tolerance); io.pick("look", b.look, kLook); io.yes("sparesFront", b.sparesFront); io.yes("pieces", b.pieces);
    io.pick("fold", b.fold, kFold); io.num("foldX", b.foldX); io.num("foldY", b.foldY); io.num("folds", b.folds);
}
void kept(Sway& s, float most = 1) { s.steps = std::clamp(s.steps, 1, 9999); s.jitter = std::clamp(s.jitter, 0.0f, most); s.least = std::clamp(s.least, 0.0f, 1.0f); }

}  // namespace

void keepTip(BrushTipPtr p) {
    if (!p || p->id.empty() || p->width < 1 || p->height < 1 || p->grey.size() != static_cast<size_t>(p->width) * p->height) return;
    BrushTipPtr whole = made(*p);
    const Lock lock(g_mutex);
    if (std::ranges::none_of(all(), [&](const BrushTipPtr& q) { return q->id == p->id; })) all().push_back(std::move(whole));
}
BrushTipPtr tipOf(std::string_view id) {
    const Lock lock(g_mutex);
    const auto it = std::ranges::find_if(all(), [&](const BrushTipPtr& q) { return q->id == id; });
    return it == all().end() ? nullptr : *it;
}
std::vector<BrushTipPtr> knownTips() {
    const Lock lock(g_mutex);
    return all();
}

Json brushToJson(const Brush& b) {
    Out o;
    fields(o, b);
    o.j["mode"] = Json(std::string(blendPsdKey(b.mode)));
    return std::move(o.j);
}
Brush brushFromJson(const Json& j, Brush b) {
    In i{j};
    fields(i, b);
    if (j.contains("mode")) b.mode = blendFromPsdKey(j.at("mode").asString());
    b.size = std::clamp(b.size, 1.0f, 5000.0f);
    b.hardness = std::clamp(b.hardness, 0.0f, 1.0f);
    b.opacity = std::clamp(b.opacity, 0.0f, 1.0f);
    b.flow = std::clamp(b.flow, 0.0f, 1.0f);
    b.spacing = std::clamp(b.spacing, 0.0f, 10.0f);
    b.roundness = std::clamp(b.roundness, 0.01f, 1.0f);
    b.count = std::clamp(b.count, 1, 16);
    b.depth = std::clamp(b.depth, 0.0f, 1.0f);
    b.textureScale = std::clamp(b.textureScale, 0.01f, 10.0f);
    b.smoothing = std::clamp(b.smoothing, 0.0f, 1.0f);
    b.folds = std::clamp(b.folds, 2, 24);
    for (float* v : {&b.wet, &b.load, &b.mix, &b.tolerance}) *v = std::clamp(*v, 0.0f, 1.0f);
    b.purity = std::clamp(b.purity, -1.0f, 1.0f);
    for (float* v : {&b.hue, &b.saturation, &b.brightness}) *v = std::clamp(*v, 0.0f, 1.0f);
    for (Sway* s : {&b.sizes, &b.angles, &b.rounds, &b.counts, &b.depths, &b.inks, &b.opacities, &b.flows, &b.second.counts}) kept(*s);
    kept(b.scatter, 10);
    kept(b.second.scatter, 10);
    b.second.size = std::clamp(b.second.size, 1.0f, 5000.0f);
    b.second.hardness = std::clamp(b.second.hardness, 0.0f, 1.0f);
    b.second.roundness = std::clamp(b.second.roundness, 0.01f, 1.0f);
    b.second.spacing = std::clamp(b.second.spacing, 0.01f, 10.0f);
    b.second.count = std::clamp(b.second.count, 1, 16);
    return b;
}

// ---------------------------------------------------------------- one mark

Rect boxOf(const Mark& m, const BrushTip* tip) {
    const float a = m.angle * kPi / 180, c = std::fabs(std::cos(a)), s = std::fabs(std::sin(a));
    float w = m.size / 2, h = m.size / 2;
    if (tip) { const float k = m.size / static_cast<float>(std::max(tip->width, tip->height)); w = static_cast<float>(tip->width) * k / 2; h = static_cast<float>(tip->height) * k / 2; }
    w = std::max(0.5f, w);
    h = std::max(0.5f, h * m.round);
    // An ellipse reaches less far than the box round it does; a picture may fill its corners.
    const float ex = (tip ? w * c + h * s : std::hypot(w * c, h * s)) + 1, ey = (tip ? w * s + h * c : std::hypot(w * s, h * c)) + 1;
    const int l = static_cast<int>(std::floor(m.x - ex)), t = static_cast<int>(std::floor(m.y - ey));
    return {l, t, static_cast<int>(std::ceil(m.x + ex)) - l, static_cast<int>(std::ceil(m.y + ey)) - t};
}

void coverOf(const Mark& m, const BrushTip* tip, float hardness, bool pencil, const Rect& box, std::span<float> out) {
    const float a = m.angle * kPi / 180, c = std::cos(a), s = std::sin(a);
    const auto width = static_cast<size_t>(box.w);
    const auto each = [&](auto&& fn) {
        const auto some = [&](size_t from, size_t to) {
            for (size_t y = from; y < to; ++y) {
                const float dy = static_cast<float>(box.y + static_cast<int>(y)) + 0.5f - m.y;
                float* row = out.data() + y * width;
                for (size_t x = 0; x < width; ++x) { const float dx = static_cast<float>(box.x + static_cast<int>(x)) + 0.5f - m.x; row[x] = fn(dx, dy); }
            }
        };
        const auto h = static_cast<size_t>(box.h);
        if (h * width > 60000) JobSystem::instance().parallelFor(0, h, 24, some); else some(0, h);
    };
    if (!tip) {
        const float r = std::max(0.5f, m.size / 2), solid = r * hardness, flat = 1 / std::max(m.round, 0.5f / r);
        each([&](float dx, float dy) {
            const float u = dx * c - dy * s, v = (dx * s + dy * c) * flat, d = std::sqrt(u * u + v * v);
            // How fast the distance grows here on the page: a squeezed tip's edge is as thin as any other's.
            const float g = flat > 1.0001f && d > 1e-3f ? std::sqrt(u * u + v * v * flat * flat) / d : 1.0f, edge = (r - d) / g + 0.5f;
            if (edge <= 0) return 0.0f;
            if (pencil) return d <= r ? 1.0f : 0.0f;
            float k = std::min(1.0f, edge);  // the edge pixel is partly covered
            if (d > solid && r - solid > 1) { const float q = std::min(1.0f, (d - solid) / (r - solid)); k *= 1 - q * q * (3 - 2 * q); }
            return k;
        });
        return;
    }
    // A picture: the copy of it nearest in size, read between its pixels.
    int w = tip->width, h = tip->height;
    const float whole = static_cast<float>(std::max(w, h)) / std::max(0.5f, m.size);
    const std::vector<uint8_t>* px = &tip->grey;
    float scale = whole;
    for (size_t i = 0; i < tip->smaller.size() && scale > 1.5f; ++i, scale /= 2) { px = &tip->smaller[i]; w = (w + 1) / 2; h = (h + 1) / 2; }
    const float kx = m.flipX ? -scale : scale, ky = (m.flipY ? -scale : scale) / m.round, mx = static_cast<float>(tip->width) * scale / whole / 2 - 0.5f, my = static_cast<float>(tip->height) * scale / whole / 2 - 0.5f;
    each([&, w, h](float dx, float dy) {
        const float u = (dx * c - dy * s) * kx + mx, v = (dx * s + dy * c) * ky + my;
        if (u <= -1 || v <= -1 || u >= static_cast<float>(w) || v >= static_cast<float>(h)) return 0.0f;
        const int x = static_cast<int>(std::floor(u)), y = static_cast<int>(std::floor(v));
        const auto at = [&](int i, int j) { return i >= 0 && j >= 0 && i < w && j < h ? static_cast<float>((*px)[static_cast<size_t>(j) * w + i]) : 0.0f; };
        const float p = u - static_cast<float>(x), q = v - static_cast<float>(y);
        const float k = ((at(x, y) * (1 - p) + at(x + 1, y) * p) * (1 - q) + (at(x, y + 1) * (1 - p) + at(x + 1, y + 1) * p) * q) / 255;
        return pencil ? (k >= 0.5f ? 1.0f : 0.0f) : k;
    });
}

float bitten(Grain grain, float c, float t, float depth) {
    if (c <= 0) return 0;
    const float g = 1 - depth * (1 - t);  // a shallow texture is a lighter one
    switch (grain) {
        case Grain::Multiply: return c * g;
        case Grain::Subtract: return std::max(0.0f, c - (1 - g));
        case Grain::Darken: return std::min(c, g);
        case Grain::Overlay: return c < 0.5f ? 2 * c * g : 1 - 2 * (1 - c) * (1 - g);
        case Grain::ColorDodge: return g >= 1 ? 1.0f : std::min(1.0f, c / (1 - g) * (1 - depth) + c * depth * (g > 0.5f ? 1.0f : 2 * g));
        case Grain::ColorBurn: return g <= 0 ? 0.0f : std::max(0.0f, 1 - (1 - c) / g);
        case Grain::LinearBurn: return std::max(0.0f, c + g - 1);
        case Grain::HardMix: return c + g >= 1 ? c + (1 - c) * depth : c * (1 - depth);
        case Grain::LinearHeight: { const float m = c * (1 + 9 * depth); return std::clamp(std::max((1 - t) * m, m - t), 0.0f, 1.0f); }
        case Grain::Height: return std::clamp(c * (1 + 9 * depth) - (1 - t) * 9 * depth, 0.0f, 1.0f);
        default: return c;
    }
}

std::vector<uint8_t> strokePreview(const Brush& brush, int w, int h) {
    std::vector<uint8_t> out(static_cast<size_t>(std::max(0, w)) * std::max(0, h));
    if (out.empty()) return out;
    Brush b = brush;
    // The stroke of a large brush is shown smaller, tip and texture alike.
    const float most = static_cast<float>(h) * 0.56f, k = std::min(1.0f, most / b.size);
    b.size = std::max(1.0f, b.size * k);
    b.second.size = std::max(1.0f, b.second.size * k);
    b.textureScale = std::max(0.05f, b.textureScale * std::max(k, 0.35f));
    b.opacity = 1;
    b.fold = Brush::Fold::Off;
    b.mode = Blend::Normal;
    b.under = Brush::Under::No;
    b.smooth = true;
    b.smoothing = 0;
    b.colours = false;
    const auto on = std::make_shared<Raster>(4);
    Stroke s(on, Ink::Paint, b, {0, 0, 0, 255}, {});
    const float in = b.size / 2 + 4, wide = static_cast<float>(w) - 2 * in;
    constexpr int kSteps = 40;
    for (int i = 0; i <= kSteps; ++i) {
        const float t = static_cast<float>(i) / kSteps;
        Pen pen(std::sin(t * kPi));
        pen.tilt = 0.5f * t;
        (void)s.to({in + wide * t, static_cast<float>(h) / 2 - std::sin(t * 2 * kPi) * (static_cast<float>(h) / 2 - most / 2 - 2)}, pen);
    }
    (void)s.finish();
    const std::vector<uint8_t> px = on->read({0, 0, w, h});
    for (size_t i = 0; i < out.size(); ++i) out[i] = px[i * 4 + 3];
    return out;
}

Result<BrushTipPtr> tipFrom(const Document& doc, const std::string& name) {
    Rect r = doc.selectionBox();
    if (r.empty()) r = {0, 0, doc.width(), doc.height()};
    if (r.w > 5000 || r.h > 5000) return makeError("a tip is 5000 pixels across at most; select less, or make the picture smaller");
    const std::vector<uint8_t> px = doc.flat(r), chosen = doc.state().selection ? doc.state().selection->read(r) : std::vector<uint8_t>{};
    std::vector<uint8_t> grey(static_cast<size_t>(r.w) * r.h);
    int l = r.w, t = r.h, rr = 0, b = 0;
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            const size_t i = static_cast<size_t>(y) * r.w + x;
            const uint8_t* p = px.data() + i * 4;
            const float dark = (255 - (0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2])) * p[3] / 255 * (chosen.empty() ? 1.0f : chosen[i] / 255.0f);
            grey[i] = static_cast<uint8_t>(dark + 0.5f);
            if (grey[i]) { l = std::min(l, x); rr = std::max(rr, x + 1); t = std::min(t, y); b = std::max(b, y + 1); }
        }
    if (rr <= l) return makeError("there is nothing dark enough here to paint with");
    BrushTip tip{{}, name, rr - l, b - t, {}};
    uint64_t h = 1469598103934665603ull;
    for (int y = t; y < b; ++y)
        for (int x = l; x < rr; ++x) { const uint8_t v = grey[static_cast<size_t>(y) * r.w + x]; tip.grey.push_back(v); h = (h ^ v) * 1099511628211ull; }
    constexpr std::string_view kDigits = "0123456789abcdef";
    tip.id = "own-" + std::to_string(tip.width) + "x" + std::to_string(tip.height) + "-";
    for (int i = 60; i >= 0; i -= 4) tip.id += kDigits[h >> i & 15];
    const std::string id = tip.id;
    keepTip(std::make_shared<const BrushTip>(std::move(tip)));
    return tipOf(id);
}

// ---------------------------------------------------------------- the brushes it comes with

std::vector<BrushPreset> ownBrushes() {
    using By = Sway::By;
    std::vector<BrushPreset> list;
    const auto add = [&](const char* group, const char* name, Brush b) { b.smooth = true; list.push_back({name, group, std::move(b)}); };
    const auto by = [](By what, float jitter = 0, float least = 0) { return Sway{.by = what, .jitter = jitter, .least = least}; };
    const char* general = "General Brushes";
    add(general, "Soft Round", {.size = 30, .hardness = 0});
    add(general, "Hard Round", {.size = 30, .hardness = 1});
    add(general, "Soft Round Pressure Size", {.size = 30, .hardness = 0, .shapes = true, .sizes = by(By::Pressure)});
    add(general, "Hard Round Pressure Size", {.size = 30, .hardness = 1, .shapes = true, .sizes = by(By::Pressure)});
    add(general, "Soft Round Pressure Opacity", {.size = 30, .hardness = 0, .transfers = true, .opacities = by(By::Pressure)});
    add(general, "Hard Round Pressure Opacity", {.size = 30, .hardness = 1, .transfers = true, .opacities = by(By::Pressure)});
    add(general, "Hard Round Pressure Opacity and Flow", {.size = 30, .hardness = 1, .transfers = true, .opacities = by(By::Pressure), .flows = by(By::Pressure)});
    const char* dry = "Dry Media Brushes";
    add(dry, "Chalk", {.size = 40, .spacing = 0.12f, .tip = "effectdraft-chalk", .shapes = true, .sizes = by(By::Pressure, 0.1f, 0.4f), .angles = by(By::Off, 0.08f), .transfers = true, .opacities = by(By::Off, 0.2f), .flows = by(By::Pressure, 0.2f, 0.3f)});
    add(dry, "Charcoal", {.size = 46, .spacing = 0.08f, .tip = "effectdraft-charcoal", .shapes = true, .sizes = by(By::Pressure, 0.12f, 0.35f), .angles = by(By::Way, 0.05f), .textured = true, .texture = "effectdraft-paper", .depth = 0.7f, .grain = Grain::Subtract, .transfers = true, .flows = by(By::Pressure, 0.1f, 0.2f)});
    add(dry, "Pastel", {.size = 60, .spacing = 0.1f, .tip = "effectdraft-pastel", .shapes = true, .sizes = by(By::Off, 0.1f), .angles = by(By::Off, 1), .transfers = true, .opacities = by(By::Pressure, 0.1f, 0.2f)});
    add(dry, "Pencil", {.size = 5, .hardness = 0.7f, .spacing = 0.1f, .shapes = true, .sizes = by(By::Pressure, 0.1f, 0.5f), .textured = true, .texture = "effectdraft-grain", .depth = 0.8f, .grain = Grain::Subtract, .transfers = true, .opacities = by(By::Pressure, 0, 0.15f)});
    add(dry, "Dry Brush", {.size = 70, .spacing = 0.03f, .tip = "effectdraft-bristles", .angle = 90, .shapes = true, .sizes = by(By::Pressure, 0, 0.6f), .angles = by(By::Way), .transfers = true, .flows = by(By::Pressure, 0.2f, 0.3f)});
    const char* wet = "Wet Media Brushes";
    add(wet, "Watercolor", {.size = 90, .flow = 0.35f, .spacing = 0.14f, .tip = "effectdraft-watercolour", .shapes = true, .sizes = by(By::Pressure, 0.2f, 0.5f), .angles = by(By::Off, 1), .transfers = true, .flows = by(By::Pressure, 0.3f, 0.2f), .wetEdges = true});
    add(wet, "Round Wash", {.size = 60, .hardness = 0.6f, .spacing = 0.06f, .shapes = true, .sizes = by(By::Pressure, 0, 0.3f), .textured = true, .texture = "effectdraft-paper", .textureScale = 1.5f, .depth = 0.35f, .wetEdges = true});
    add(wet, "Ink Pen", {.size = 9, .hardness = 1, .spacing = 0.05f, .shapes = true, .sizes = by(By::Pressure, 0, 0.12f), .smoothing = 0.2f});
    add(wet, "Lettering Pen", {.size = 24, .hardness = 1, .spacing = 0.02f, .angle = 40, .roundness = 0.16f, .smoothing = 0.25f});
    add(wet, "Marker", {.size = 26, .opacity = 0.6f, .spacing = 0.04f, .tip = "effectdraft-flat", .angle = 30, .mode = Blend::Multiply});
    add(wet, "Sponge", {.size = 90, .spacing = 0.4f, .tip = "effectdraft-sponge", .shapes = true, .sizes = by(By::Off, 0.3f), .angles = by(By::Off, 1), .scatters = true, .bothWays = true, .scatter = {.jitter = 0.4f}, .transfers = true, .opacities = by(By::Off, 0.4f)});
    const char* fx = "Special Effects Brushes";
    add(fx, "Spatter", {.size = 90, .spacing = 0.35f, .tip = "effectdraft-spatter", .shapes = true, .sizes = by(By::Off, 0.6f), .angles = by(By::Off, 1), .scatters = true, .bothWays = true, .scatter = {.jitter = 0.8f}});
    add(fx, "Smoke", {.size = 160, .flow = 0.25f, .spacing = 0.12f, .tip = "effectdraft-smoke", .shapes = true, .sizes = by(By::Off, 0.4f), .angles = by(By::Off, 1), .scatters = true, .scatter = {.jitter = 0.25f}, .transfers = true, .opacities = by(By::Off, 0.5f)});
    add(fx, "Stars", {.size = 34, .spacing = 0.7f, .tip = "effectdraft-star", .shapes = true, .sizes = by(By::Off, 0.8f), .angles = by(By::Off, 1), .scatters = true, .bothWays = true, .scatter = {.jitter = 2.5f}, .count = 2, .transfers = true, .opacities = by(By::Off, 0.6f)});
    add(fx, "Scattered Leaves", {.size = 60, .spacing = 0.5f, .tip = "effectdraft-leaf", .shapes = true, .sizes = by(By::Off, 0.6f), .angles = by(By::Off, 1), .rounds = {.jitter = 0.6f, .least = 0.25f}, .scatters = true, .bothWays = true, .scatter = {.jitter = 1.5f}, .count = 2, .colours = true, .inks = {.jitter = 1}, .hue = 0.04f, .saturation = 0.15f, .brightness = 0.15f});
    add(fx, "Grass", {.size = 80, .spacing = 0.12f, .tip = "effectdraft-grass", .shapes = true, .sizes = by(By::Off, 0.7f), .angles = by(By::Off, 0.08f), .flipsX = true, .scatters = true, .scatter = {.jitter = 0.4f}, .colours = true, .inks = {.jitter = 1}, .hue = 0.03f, .brightness = 0.1f});
    return list;
}

} // namespace qd::photo
