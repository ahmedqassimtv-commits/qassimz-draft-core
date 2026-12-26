#include "qd/anim/Keyframes.h"

namespace qd {

namespace {
inline float bez(float a, float b, float t) {
    // 1D cubic bezier with P0=0, P1=a, P2=b, P3=1
    float u = 1.0f - t;
    return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
}
inline float bezDeriv(float a, float b, float t) {
    float u = 1.0f - t;
    return 3 * u * u * a + 6 * u * t * (b - a) + 3 * t * t * (1.0f - b);
}
} // namespace

Vec2 alongPath(Vec2 a, Vec2 out, Vec2 in, Vec2 b, float t) {
    const Vec2 p1 = a + out, p2 = b + in;
    const auto at = [&](float u) {
        const float v = 1 - u;
        return a * (v * v * v) + p1 * (3 * v * v * u) + p2 * (3 * v * u * u) + b * (u * u * u);
    };
    if (t <= 0 || t >= 1) return at(t <= 0 ? std::max(t, -1.0f) : std::min(t, 2.0f));  // an ease that goes past an end goes on along the curve
    constexpr int kParts = 48;
    float lengths[kParts + 1] = {0};
    Vec2 last = a;
    for (int i = 1; i <= kParts; ++i) {
        const Vec2 now = at(float(i) / kParts);
        lengths[i] = lengths[i - 1] + (now - last).length();
        last = now;
    }
    const float want = lengths[kParts] * t;
    if (want <= 0) return at(t);
    int i = 1;
    while (i < kParts && lengths[i] < want) ++i;
    const float part = lengths[i] > lengths[i - 1] ? (want - lengths[i - 1]) / (lengths[i] - lengths[i - 1]) : 0.0f;
    return at((float(i - 1) + part) / kParts);
}

float Easing::evaluate(float x) const {
    x = clamp01(x);
    // Solve bez_x(t) = x with Newton-Raphson, fall back to bisection.
    float t = x;
    for (int i = 0; i < 8; ++i) {
        float err = bez(x1, x2, t) - x;
        if (std::fabs(err) < 1e-6f) return bez(y1, y2, t);
        float d = bezDeriv(x1, x2, t);
        if (std::fabs(d) < 1e-6f) break;
        t = clamp01(t - err / d);
    }
    float lo = 0, hi = 1;
    t = x;
    for (int i = 0; i < 40; ++i) {
        float v = bez(x1, x2, t);
        if (std::fabs(v - x) < 1e-6f) break;
        (v < x ? lo : hi) = t;
        t = 0.5f * (lo + hi);
    }
    return bez(y1, y2, t);
}

Json valueToJson(float v) { return Json(v); }
Json valueToJson(Vec2 v) { return Json(Json::Array{v.x, v.y}); }
Json valueToJson(Color v) { return Json(Json::Array{v.r, v.g, v.b, v.a}); }

void valueFromJson(const Json& j, float& out) {
    if (j.isNumber()) out = static_cast<float>(j.asNumber());
    else if (j.isArray() && j.size() == 1) out = static_cast<float>(j.asArray()[0].asNumber()); // tolerate [x]
}
void valueFromJson(const Json& j, Vec2& out) {
    const auto& a = j.asArray();
    if (a.size() >= 2) out = {float(a[0].asNumber()), float(a[1].asNumber())};
}
void valueFromJson(const Json& j, Color& out) {
    const auto& a = j.asArray();
    if (a.size() >= 4) out = {float(a[0].asNumber()), float(a[1].asNumber()), float(a[2].asNumber()), float(a[3].asNumber())};
}

Json timeToJson(Time t) { return Json(Json::Array{t.num, t.den}); }
Time timeFromJson(const Json& j) {
    const auto& a = j.asArray();
    if (a.size() == 2) return Rational(a[0].asInt(), a[1].asInt(1));
    if (j.isNumber()) return Rational(static_cast<int64_t>(j.asNumber() * 1000000), 1000000);
    return {};
}

} // namespace qd
