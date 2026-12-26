#include "draftui/Flow.h"

#include <algorithm>
#include <cmath>

namespace draftui {

Color blend(Color from, Color to, float t) {
    if (t <= 0.0f || from == to) return from;
    if (t >= 1.0f) return to;
    const auto mix = [t](std::uint8_t a, std::uint8_t b) { return std::uint32_t(std::lround(float(a) + (float(b) - float(a)) * t)); };
    return {mix(from.r(), to.r()) << 24 | mix(from.g(), to.g()) << 16 | mix(from.b(), to.b()) << 8 | mix(from.a(), to.a())};
}

void Flow::begin(Clock::time_point now) {
    m_now = now;
    // What no paint has asked for in a while belongs to a screen that is gone.
    if (++m_paint % 256 == 0) std::erase_if(m_kept, [this](const auto& k) { return k.second.seen + 256 < m_paint; });
}

void Flow::step(std::string_view key, const float* first, const float (&target)[4], float ms, const design::Curve& curve, float (&out)[4]) {
    auto it = m_kept.find(key);
    if (it == m_kept.end()) {
        it = m_kept.try_emplace(std::string(key)).first;
        std::copy_n(first ? first : target, 4, it->second.from);
        std::copy_n(target, 4, it->second.to);
        it->second.start = m_now;
        it->second.ms = first ? ms : 0.0f;
        it->second.curve = curve;
    }
    Kept& k = it->second;
    k.seen = m_paint;
    const auto at = [&](float (&into)[4]) {
        const double gone = std::chrono::duration<double, std::milli>(m_now - k.start).count();
        const float t = k.ms <= 0.0f || gone >= double(k.ms) || reducedMotion() ? 1.0f : along(k.curve, float(gone / double(k.ms)));
        for (int i = 0; i < 4; ++i) into[i] = t >= 1.0f ? k.to[i] : k.from[i] + (k.to[i] - k.from[i]) * t;
        return t < 1.0f;
    };
    if (!std::equal(target, target + 4, k.to)) {
        float here[4];
        at(here);
        std::copy_n(here, 4, k.from);
        std::copy_n(target, 4, k.to);
        k.start = m_now;
        k.ms = ms;
        k.curve = curve;
    }
    if (at(out)) m_until = std::max(m_until, k.start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double, std::milli>(double(k.ms))));
}

float Flow::to(std::string_view key, float target, float ms, const design::Curve& curve) {
    const float t[4]{target, 0, 0, 0};
    float out[4];
    step(key, nullptr, t, ms, curve, out);
    return out[0];
}

float Flow::in(std::string_view key, float first, float target, float ms, const design::Curve& curve) {
    const float f[4]{first, 0, 0, 0}, t[4]{target, 0, 0, 0};
    float out[4];
    step(key, f, t, ms, curve, out);
    return out[0];
}

Color Flow::to(std::string_view key, Color target, float ms, const design::Curve& curve) {
    const float t[4]{float(target.r()), float(target.g()), float(target.b()), float(target.a())};
    float out[4];
    step(key, nullptr, t, ms, curve, out);
    const auto whole = [](float v) { return std::uint32_t(std::clamp(std::lround(v), 0L, 255L)); };
    return {whole(out[0]) << 24 | whole(out[1]) << 16 | whole(out[2]) << 8 | whole(out[3])};
}

Rect Flow::to(std::string_view key, const Rect& target, float ms, const design::Curve& curve) {
    const float t[4]{target.x, target.y, target.w, target.h};
    float out[4];
    step(key, nullptr, t, ms, curve, out);
    return {out[0], out[1], out[2], out[3]};
}

void Flow::forget(std::string_view key) {
    if (const auto it = m_kept.find(key); it != m_kept.end()) m_kept.erase(it);
}

void Flow::finish() {
    for (auto& [key, k] : m_kept) k.ms = 0.0f;
    m_until = m_now;
}

}  // namespace draftui
