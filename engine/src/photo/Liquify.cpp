#include "qd/photo/Liquify.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"

namespace qd::photo {
namespace {
constexpr float kPi = std::numbers::pi_v<float>;
constexpr std::array<std::string_view, 15> kTools{"warp", "twirl", "twirlBack", "pucker", "bloat", "push", "reconstruct", "smooth", "freeze", "thaw", "maskNone", "maskAll", "maskInvert", "restore", "fade"};
template <typename Fn>
void rows(int h, Fn&& fn) { JobSystem::instance().parallelFor(0, static_cast<size_t>(std::max(0, h)), 8, [&](size_t a, size_t b) { for (size_t y = a; y < b; ++y) fn(static_cast<int>(y)); }); }
}  // namespace

Json liquidToJson(std::span<const LiquidStroke> strokes) {
    Json all = Json::array();
    for (const LiquidStroke& s : strokes) {
        Json j = Json::object(), p = Json::array();
        const auto rounded = [](float v) { return Json(std::round(v * 100) / 100.0); };
        j["tool"] = Json(s.tool);
        if (s.tool == "fade") j["amount"] = rounded(s.amount);
        if (!s.points.empty()) {
            j["size"] = rounded(s.size); j["density"] = rounded(s.density); j["pressure"] = rounded(s.pressure); j["rate"] = rounded(s.rate);
            if (!s.pin) j["pin"] = Json(false);
            for (const auto& q : s.points) for (const float v : q) p.push(rounded(v));
            j["points"] = std::move(p);
        }
        all.push(std::move(j));
    }
    return all;
}
std::vector<LiquidStroke> liquidFromJson(const Json& j) {
    std::vector<LiquidStroke> all;
    size_t points = 0;
    for (const Json& o : j.asArray()) {
        LiquidStroke s;
        s.tool = o.at("tool").asString();
        if (std::ranges::find(kTools, s.tool) == kTools.end() || all.size() >= 5000) continue;
        const auto num = [&](const char* k, double without, double lo, double hi) { const double v = o.at(k).asNumber(without); return static_cast<float>(std::isfinite(v) ? std::clamp(v, lo, hi) : without); };
        s.size = num("size", 100, 1, 15000); s.density = num("density", 50, 0, 100); s.pressure = num("pressure", 100, 1, 100); s.rate = num("rate", 80, 0, 100); s.amount = num("amount", 0, 0, 100);
        s.pin = o.at("pin").asBool(true);
        const auto& p = o.at("points").asArray();
        for (size_t i = 0; i + 2 < p.size() && points < 400000; i += 3, ++points) {
            std::array<float, 3> q{};
            for (size_t c = 0; c < 3; ++c) { const double v = p[i + c].asNumber(); q[c] = static_cast<float>(std::isfinite(v) ? std::clamp(v, c == 2 ? 0.0 : -1e6, c == 2 ? 10.0 : 1e6) : 0.0); }
            s.points.push_back(q);
        }
        all.push_back(std::move(s));
    }
    return all;
}

LiquidNet::LiquidNet(const Rect& area) : m_at(area), m_step(std::max(1.0f, static_cast<float>(std::max(area.w, area.h)) / 1200)) {
    m_w = static_cast<int>(std::ceil(static_cast<float>(area.w) / m_step)) + 1;
    m_h = static_cast<int>(std::ceil(static_cast<float>(area.h) / m_step)) + 1;
    m_by.assign(static_cast<size_t>(m_w) * m_h, {0, 0});
    m_ice.assign(m_by.size(), 0);
}
bool LiquidNet::plain() const noexcept { return std::ranges::all_of(m_by, [](const auto& v) { return std::fabs(v[0]) < 1e-3f && std::fabs(v[1]) < 1e-3f; }); }
std::array<float, 2> LiquidNet::moved(double x, double y) const {
    if (m_by.empty()) return {0, 0};
    const auto fx = static_cast<float>(std::clamp((x - m_at.x) / m_step, 0.0, m_w - 1.0)), fy = static_cast<float>(std::clamp((y - m_at.y) / m_step, 0.0, m_h - 1.0));
    const int i = std::min(m_w - 2, static_cast<int>(fx)), j = std::min(m_h - 2, static_cast<int>(fy));
    const float kx = fx - static_cast<float>(i), ky = fy - static_cast<float>(j);
    const auto* a = m_by.data() + static_cast<size_t>(j) * m_w + i;
    const auto* b = a + m_w;
    std::array<float, 2> o{};
    for (size_t c = 0; c < 2; ++c) o[c] = (a[0][c] * (1 - kx) + a[1][c] * kx) * (1 - ky) + (b[0][c] * (1 - kx) + b[1][c] * kx) * ky;
    return o;
}
float LiquidNet::held(double x, double y) const {
    if (m_ice.empty()) return 0;
    const auto fx = static_cast<float>(std::clamp((x - m_at.x) / m_step, 0.0, m_w - 1.0)), fy = static_cast<float>(std::clamp((y - m_at.y) / m_step, 0.0, m_h - 1.0));
    const int i = std::min(m_w - 2, static_cast<int>(fx)), j = std::min(m_h - 2, static_cast<int>(fy));
    const float kx = fx - static_cast<float>(i), ky = fy - static_cast<float>(j), *a = m_ice.data() + static_cast<size_t>(j) * m_w + i, *b = a + m_w;
    return (a[0] * (1 - kx) + a[1] * kx) * (1 - ky) + (b[0] * (1 - kx) + b[1] * kx) * ky;
}
// Every knot under the brush: where it is, and how strongly the brush is on it. Dense: strong nearly to its rim.
template <typename Fn>
void LiquidNet::under(float x, float y, float radius, float density, Fn&& fn) {
    const float gx = (x - static_cast<float>(m_at.x)) / m_step, gy = (y - static_cast<float>(m_at.y)) / m_step, r = std::max(0.75f, radius / m_step);
    const int y0 = std::max(0, static_cast<int>(std::floor(gy - r))), y1 = std::min(m_h - 1, static_cast<int>(std::ceil(gy + r))), x0 = std::max(0, static_cast<int>(std::floor(gx - r))), x1 = std::min(m_w - 1, static_cast<int>(std::ceil(gx + r)));
    if (y0 > y1 || x0 > x1) return;
    const float power = 0.6f + density / 100 * 2.6f;
    rows(y1 - y0 + 1, [&](int row) {
        const int j = y0 + row;
        for (int i = x0; i <= x1; ++i) {
            const float dx = (static_cast<float>(i) - gx) / r, dy = (static_cast<float>(j) - gy) / r, d = std::hypot(dx, dy);
            if (d >= 1) continue;
            const float edge = 1 - std::pow(d, power), w = edge * edge * (3 - 2 * edge);
            fn(static_cast<size_t>(j) * m_w + i, w, static_cast<float>(i), static_cast<float>(j));
        }
    });
}
void LiquidNet::dab(const LiquidStroke& s, float x, float y, float dx, float dy, float seconds) {
    const float radius = s.size / 2, strong = s.pressure / 100;
    const std::string_view t = s.tool;
    if (t == "freeze" || t == "thaw") { under(x, y, radius, s.density, [&](size_t i, float w, float, float) { m_ice[i] = std::clamp(m_ice[i] + (t == "freeze" ? 1.0f : -1.0f) * w * strong * 0.5f, 0.0f, 1.0f); }); return; }
    if (t == "reconstruct") { under(x, y, radius, s.density, [&](size_t i, float w, float, float) { const float k = 1 - w * strong * 0.18f * (1 - m_ice[i]); m_by[i][0] *= k; m_by[i][1] *= k; }); return; }
    // The rest read the net as it was before the dab: the part of it that the brush can reach.
    const float room = radius / m_step + std::hypot(dx, dy) / m_step + 3, gx = (x - static_cast<float>(m_at.x)) / m_step, gy = (y - static_cast<float>(m_at.y)) / m_step;
    const Rect part = intersect(Rect{static_cast<int>(std::floor(gx - room)), static_cast<int>(std::floor(gy - room)), static_cast<int>(2 * room) + 3, static_cast<int>(2 * room) + 3}, Rect{0, 0, m_w, m_h});
    if (part.w < 2 || part.h < 2) return;
    std::vector<std::array<float, 2>> was(static_cast<size_t>(part.w) * part.h);
    for (int j = 0; j < part.h; ++j) std::copy_n(m_by.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(part.y + j) * m_w + part.x), part.w, was.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(j) * part.w));
    const auto before = [&](float i, float j) {  // the net between its knots
        i = std::clamp(i - static_cast<float>(part.x), 0.0f, static_cast<float>(part.w - 1)); j = std::clamp(j - static_cast<float>(part.y), 0.0f, static_cast<float>(part.h - 1));
        const int a = std::min(part.w - 2, static_cast<int>(i)), b = std::min(part.h - 2, static_cast<int>(j));
        const float kx = i - static_cast<float>(a), ky = j - static_cast<float>(b);
        const auto* p = was.data() + static_cast<size_t>(b) * part.w + a;
        const auto* q = p + part.w;
        return std::array{(p[0][0] * (1 - kx) + p[1][0] * kx) * (1 - ky) + (q[0][0] * (1 - kx) + q[1][0] * kx) * ky, (p[0][1] * (1 - kx) + p[1][1] * kx) * (1 - ky) + (q[0][1] * (1 - kx) + q[1][1] * kx) * ky};
    };
    if (t == "smooth") {
        const float reach = std::max(1.0f, radius / m_step * 0.12f);
        under(x, y, radius, s.density, [&](size_t i, float w, float a, float b) {
            std::array<float, 2> m{};
            for (const auto& [u, v] : {std::pair{-1.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, -1.0f}, {0.0f, 1.0f}, {-0.7f, -0.7f}, {0.7f, -0.7f}, {-0.7f, 0.7f}, {0.7f, 0.7f}}) { const auto q = before(a + u * reach, b + v * reach); m[0] += q[0] / 8; m[1] += q[1] / 8; }
            const float k = w * strong * 0.35f * (1 - m_ice[i]);
            for (size_t c = 0; c < 2; ++c) m_by[i][c] += (m[c] - m_by[i][c]) * k;
        });
        return;
    }
    const float turn = s.rate / 100 * seconds * strong;
    under(x, y, radius, s.density, [&](size_t i, float w, float a, float b) {
        w *= 1 - m_ice[i];
        if (w <= 0) return;
        const float px = static_cast<float>(m_at.x) + a * m_step - x, py = static_cast<float>(m_at.y) + b * m_step - y;  // from the middle of the brush
        float fx = 0, fy = 0;  // what is here now comes from so far away
        if (t == "warp") { fx = -dx * w * strong; fy = -dy * w * strong; }
        else if (t == "push") { fx = -dy * w * strong; fy = dx * w * strong; }
        else if (t == "twirl" || t == "twirlBack") { const float g = (t == "twirl" ? -1.0f : 1.0f) * w * turn * kPi * 0.9f, c = std::cos(g), q = std::sin(g); fx = px * c - py * q - px; fy = px * q + py * c - py; }
        else { const float g = (t == "pucker" ? 1.0f : -1.0f) * w * std::min(0.6f, turn * 1.1f); fx = px * g; fy = py * g; }
        const auto q = before(a + fx / m_step, b + fy / m_step);
        m_by[i] = {q[0] + fx, q[1] + fy};
    });
}
void LiquidNet::begin(const LiquidStroke& s) {
    m_left = 0;
    if (s.tool == "maskNone") std::ranges::fill(m_ice, 0.0f);
    else if (s.tool == "maskAll") std::ranges::fill(m_ice, 1.0f);
    else if (s.tool == "maskInvert") for (float& v : m_ice) v = 1 - v;
    else if (s.tool == "restore") std::ranges::fill(m_by, std::array<float, 2>{0, 0});
    else if (s.tool == "fade") for (auto& v : m_by) { v[0] *= s.amount / 100; v[1] *= s.amount / 100; }
}
void LiquidNet::to(const LiquidStroke& s, size_t n) {
    if (m_by.empty() || n >= s.points.size()) return;
    const auto& p = s.points[n];
    const std::string_view t = s.tool;
    const bool stays = t == "twirl" || t == "twirlBack" || t == "pucker" || t == "bloat";
    if (n == 0) { if (t != "warp" && t != "push") dab(s, p[0], p[1], 0, 0, std::max(stays ? 0.03f : 0.0f, p[2])); return; }
    const auto& a = s.points[n - 1];
    const float dx = p[0] - a[0], dy = p[1] - a[1], way = std::hypot(dx, dy);
    if (way < 1e-3f) { if (p[2] > 0) dab(s, p[0], p[1], 0, 0, p[2]); return; }
    // In steps small beside the brush, so that a quick hand does what a slow one does.
    const float each = std::max(m_step * 0.5f, s.size * (t == "warp" || t == "push" ? 0.06f : 0.12f));
    const int count = std::clamp(static_cast<int>(std::ceil(way / each)), 1, 400);
    for (int i = 1; i <= count; ++i) {
        const float k = static_cast<float>(i) / static_cast<float>(count), from = static_cast<float>(i - 1) / static_cast<float>(count);
        const bool moves = t == "warp" || t == "push";
        const float at = moves ? from : k;
        dab(s, a[0] + dx * at, a[1] + dy * at, dx / static_cast<float>(count), dy / static_cast<float>(count), std::max(p[2] / static_cast<float>(count), stays ? 0.012f : 0.0f));
    }
}

std::vector<uint8_t> liquified(const LiquidNet& net, const RawSource& from, const RawFrame& f, bool pin, bool ice, std::array<uint8_t, 3> tint) {
    if (f.w < 1 || f.h < 1 || from.empty()) return {};
    std::vector<uint8_t> out(static_cast<size_t>(f.w) * f.h * 4);
    const Rect& a = from.area();
    const double step = 1 / f.scale;
    const auto to8 = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); };
    rows(f.h, [&](int y) {
        for (int x = 0; x < f.w; ++x) {
            const double sx = f.x + (x + 0.5) * step, sy = f.y + (y + 0.5) * step;
            uint8_t* o = out.data() + (static_cast<size_t>(y) * f.w + x) * 4;
            if (sx < a.x || sy < a.y || sx >= a.right() || sy >= a.bottom()) continue;
            const auto by = net.moved(sx - 0.5, sy - 0.5);
            double px = sx + by[0], py = sy + by[1];
            if (pin) { px = std::clamp(px, a.x + 0.5, a.right() - 0.5); py = std::clamp(py, a.y + 0.5, a.bottom() - 0.5); }  // past the edge there is only the edge
            const auto p = from.at(px, py, step);
            if (p[3] > 0) for (size_t c = 0; c < 3; ++c) o[c] = to8(p[c] / p[3]);
            o[3] = to8(p[3]);
            if (ice) if (const float k = net.held(sx - 0.5, sy - 0.5) * 0.5f; k > 0) { for (size_t c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>(o[c] + (tint[c] - o[c]) * k); o[3] = std::max(o[3], static_cast<uint8_t>(k * 255)); }
        }
    });
    return out;
}

}  // namespace qd::photo
