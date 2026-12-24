#pragma once
// The transfer curve of the Dynamics Processing effect: level in (dB) -> level out (dB) through four points, or up to eight.
// Header only, so the graph on screen and the sound are worked out by the same code.
#include <algorithm>
#include <array>
#include <cmath>

namespace qd {

struct DynamicsPoint {
    float in = 0, out = 0;  // dB
};

class DynamicsCurve {
public:
    static constexpr std::size_t kPoints = 8, kUsual = 4;
    static constexpr float kFloor = -100.0f;

    DynamicsCurve() = default;
    // The points may come in any order; two at the same level in are a step, and the later one wins above it.
    // smooth: a monotone cubic (Fritsch-Carlson) through the points, which never overshoots them.
    // Only the first `count` of them are used.
    DynamicsCurve(std::array<DynamicsPoint, kPoints> points, bool smooth, std::size_t count = kUsual)
        : m_p(points), m_n(std::clamp<std::size_t>(count, 2, kPoints)), m_smooth(smooth) {
        std::stable_sort(m_p.begin(), m_p.begin() + std::ptrdiff_t(m_n), [](const DynamicsPoint& a, const DynamicsPoint& b) { return a.in < b.in; });
        std::array<float, kPoints - 1> d{};
        for (std::size_t i = 0; i + 1 < m_n; ++i) {
            const float w = m_p[i + 1].in - m_p[i].in;
            d[i] = w > kStep ? (m_p[i + 1].out - m_p[i].out) / w : 0.0f;
        }
        m_slope.front() = d.front();
        m_slope[m_n - 1] = d[m_n - 2];
        for (std::size_t i = 1; i + 1 < m_n; ++i) m_slope[i] = d[i - 1] * d[i] <= 0 ? 0.0f : 0.5f * (d[i - 1] + d[i]);
        for (std::size_t i = 0; i + 1 < m_n; ++i) {
            if (d[i] == 0.0f) {
                m_slope[i] = m_slope[i + 1] = 0.0f;
                continue;
            }
            const float a = m_slope[i] / d[i], b = m_slope[i + 1] / d[i], s = a * a + b * b;
            if (s > 9.0f) {
                const float t = 3.0f / std::sqrt(s);
                m_slope[i] = t * a * d[i];
                m_slope[i + 1] = t * b * d[i];
            }
        }
    }

    // Below the first point and above the last the gain of that point is kept: the line runs on at 1:1.
    float out(float in) const {
        if (in <= m_p.front().in) return m_p.front().out + (in - m_p.front().in);
        if (in >= m_p[m_n - 1].in) return m_p[m_n - 1].out + (in - m_p[m_n - 1].in);
        std::size_t i = 0;
        while (i + 2 < m_n && in >= m_p[i + 1].in) ++i;
        const float w = m_p[i + 1].in - m_p[i].in;
        if (w <= kStep) return m_p[i + 1].out;
        const float t = (in - m_p[i].in) / w;
        if (!m_smooth) return m_p[i].out + t * (m_p[i + 1].out - m_p[i].out);
        const float t2 = t * t, t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * m_p[i].out + (t3 - 2 * t2 + t) * w * m_slope[i] + (3 * t2 - 2 * t3) * m_p[i + 1].out +
               (t3 - t2) * w * m_slope[i + 1];
    }
    float gain(float in) const { return out(in) - in; }  // dB
    const std::array<DynamicsPoint, kPoints>& points() const { return m_p; }  // the used ones first, by level in
    std::size_t count() const { return m_n; }

private:
    static constexpr float kStep = 1e-3f;
    std::array<DynamicsPoint, kPoints> m_p{{{-100, -100}, {-60, -60}, {-20, -20}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}}};
    std::size_t m_n = kUsual;
    std::array<float, kPoints> m_slope{1, 1, 1, 1, 1, 1, 1, 1};
    bool m_smooth = false;
};

}  // namespace qd
