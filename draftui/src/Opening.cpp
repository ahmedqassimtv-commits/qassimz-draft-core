// DraftUI - the opening screen (Opening.h). Numbers are the design's: design/effectdraft-suite-2027/boards/Splash
// and design/motiondraft-pro-2027/boards/Splash.
#include "draftui/Opening.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

namespace opening {
using namespace draftui;

namespace {
using Three = std::array<float, 3>;
Three parts(Color c) { return {static_cast<float>(c.r()), static_cast<float>(c.g()), static_cast<float>(c.b())}; }
Three mix(const Three& a, const Three& b, float t) { return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t}; }
float along(float v, float a, float b) { return std::clamp((v - a) / (b - a), 0.0f, 1.0f); }

// How much of each pixel the contours cover, counted even-odd on four lines a pixel.
std::vector<float> cover(const std::vector<Contour>& contours, int w, int h, float left, float top, float scale) {
    constexpr int kLines = 4;
    std::vector<float> out(static_cast<std::size_t>(w) * h, 0);
    std::vector<float> cuts;
    for (int line = 0; line < h * kLines; ++line) {
        const float y = (static_cast<float>(line) + 0.5f) / kLines;
        cuts.clear();
        for (const Contour& c : contours)
            for (std::size_t i = 0; i < c.size(); ++i) {
                const auto &p = c[i], &q = c[(i + 1) % c.size()];
                const float y0 = top + p.y * scale, y1 = top + q.y * scale;
                if ((y0 <= y) != (y1 <= y)) cuts.push_back(left + scale * (p.x + (q.x - p.x) * (y - y0) / (y1 - y0)));
            }
        std::ranges::sort(cuts);
        float* row = out.data() + static_cast<std::size_t>(line / kLines) * w;
        for (std::size_t i = 0; i + 1 < cuts.size(); i += 2) {
            const float a = std::clamp(cuts[i], 0.0f, static_cast<float>(w)), b = std::clamp(cuts[i + 1], 0.0f, static_cast<float>(w));
            for (int x = static_cast<int>(a); x < w && static_cast<float>(x) < b; ++x)
                row[x] += (std::min(b, static_cast<float>(x + 1)) - std::max(a, static_cast<float>(x))) / kLines;
        }
    }
    return out;
}
}  // namespace

void Opening::prepare(int w, int h, float f) {
    if (w == m_w && h == m_h) return;
    m_w = w;
    m_h = h;
    const std::size_t n = static_cast<std::size_t>(w) * h;
    m_under.resize(n);
    m_shown.resize(n);
    m_pixels.assign(n * 4, 255);
    m_lit = cover(m_look.mark, w, h, m_look.left * f, m_look.top * f, m_look.scale * f);
    const Three back = parts(m_look.back), heart = parts(m_look.heart), mid = parts(m_look.mid);
    const float side = 240 * m_look.scale;
    for (int py = 0; py < h; ++py)
        for (int px = 0; px < w; ++px) {
            const std::size_t i = static_cast<std::size_t>(py) * w + px;
            const float x = (static_cast<float>(px) + 0.5f) / f, y = (static_cast<float>(py) + 0.5f) / f;
            // radial-gradient(120% 90% at 90% 30%, heart 0, mid 38%, back 70%)
            const float d = std::hypot((x - 0.9f * kWidth) / (1.2f * kWidth), (y - 0.3f * kHeight) / (0.9f * kHeight));
            m_under[i] = d < 0.38f ? mix(heart, mid, d / 0.38f) : mix(mid, back, along(d, 0.38f, 0.70f));
            m_lit[i] *= along(x, m_look.left, m_look.left + side * 0.38f);  // it comes out of the dark, with no edge on the left
            // Over it: the window's colour from the left, where the words are, and from below, where the loading is.
            const float byLeft = x < 0.34f * kWidth ? 1 - 0.05f * x / (0.34f * kWidth) : 0.95f * (1 - along(x, 0.34f * kWidth, 0.62f * kWidth));
            const float byFoot = 1 - along(kHeight - y, 14, 140);
            m_shown[i] = (1 - byLeft) * (1 - byFoot);
            // The corners, for where it is drawn over something else than its own window.
            const float cx = std::max({kRadius - x, x - (kWidth - kRadius), 0.0f}), cy = std::max({kRadius - y, y - (kHeight - kRadius), 0.0f});
            m_pixels[i * 4 + 3] = static_cast<std::uint8_t>(std::lround(255 * std::clamp((kRadius - std::hypot(cx, cy)) * f + 0.5f, 0.0f, 1.0f)));
        }
    m_rows.resize(static_cast<std::size_t>(h));
    const Three accent = parts(m_look.accent), light = parts(m_look.light), deep = parts(m_look.deep);
    for (int py = 0; py < h; ++py) {  // the light falls across the mark's middle
        const float t = ((static_cast<float>(py) + 0.5f) / f - m_look.top) / side;
        Three c = accent;
        float a = 1;
        if (t < 0.42f) a = 0.35f + 0.65f * std::max(0.0f, t) / 0.42f;
        else if (t < 0.52f) c = mix(accent, light, (t - 0.42f) / 0.10f);
        else if (t < 0.68f) c = mix(light, deep, (t - 0.52f) / 0.16f);
        else { c = deep; a = 1 - 0.7f * along(t, 0.68f, 1); }
        m_rows[static_cast<std::size_t>(py)] = {c[0], c[1], c[2], a};
    }
}

void Opening::paint(Canvas& c, float x, float y, double seconds, const std::string& status, float progress, bool still, double busy) {
    const float f = c.scale().factor();
    const int w = static_cast<int>(std::lround(kWidth * f)), h = static_cast<int>(std::lround(kHeight * f));
    prepare(w, h, f);
    // The mark breathes, 3.2 s a breath, and every 4.2 s a white line passes over it, leaning 14 degrees.
    const float breath = still ? 0.62f : 0.61f - 0.11f * static_cast<float>(std::cos(seconds * 2 * std::numbers::pi / 3.2));
    const double turn = std::fmod(seconds, 4.2) / 4.2 / 0.6;
    const float go = static_cast<float>(turn < 1 ? turn * turn * (3 - 2 * turn) : 1);
    const float side = 240 * m_look.scale, lean = 0.2493f, wide = 0.25f * side, at = m_look.left + side * (-0.35f + 1.75f * go);
    const Three back = parts(m_look.back);
    for (int py = 0; py < h; ++py) {
        const auto& row = m_rows[static_cast<std::size_t>(py)];
        const float middle = at - ((static_cast<float>(py) + 0.5f) / f - kHeight / 2) * lean;
        for (int px = 0; px < w; ++px) {
            const std::size_t i = static_cast<std::size_t>(py) * w + px;
            Three v = m_under[i];
            if (const float lit = m_lit[i]; lit > 0 && m_shown[i] > 0) {
                v = mix(v, {row[0], row[1], row[2]}, std::min(1.0f, lit * row[3] * breath * 1.18f));
                if (!still) {
                    const float off = std::fabs((static_cast<float>(px) + 0.5f) / f - middle) / (wide / 2);
                    if (off < 1) v = mix(v, {255, 255, 255}, lit * 0.5f * (1 - off));
                }
            }
            v = mix(back, v, m_shown[i]);
            // Half a step of noise that is always the same: a dark gradient on 8 bits shows its bands without it.
            const float grain = static_cast<float>((px * 7 + py * 13 + (px * py) % 11) % 16) / 16;
            std::uint8_t* o = m_pixels.data() + i * 4;
            for (std::size_t k = 0; k < 3; ++k) o[k] = static_cast<std::uint8_t>(std::clamp(v[k] + grain, 0.0f, 255.0f));
        }
    }
    c.drawImage(m_pixels.data(), w, h, w * 4, {x, y, kWidth, kHeight});
    c.strokeRoundRect({x, y, kWidth, kHeight}, kRadius, 1, rgba(0xFFFFFF1F));

    const auto words = [&](const std::string& s, float left, float top, float width, float height, float size, Color colour, Weight weight = Weight::Regular) {
        TextStyle t;
        t.size = size;
        t.color = colour;
        t.weight = weight;
        (void)c.text(s, {x + left, y + top, width, height}, t);
        return c.measureText(s, t);
    };
    (void)c.drawSvg(m_look.markSvg, {x + 36, y + 34, 52, 52}, m_look.accent);
    words(m_look.name, 36, 98, 420, 41, 34, rgb(0xFFFFFF), Weight::Bold);
    const float year = words(m_look.year, 36, 141, 60, 18, 14, m_look.accent, Weight::Medium);
    words("Version " + m_look.version, 36 + std::ceil(year) + 8, 142, 200, 17, 12, rgb(0xAFAFAF));
    words(status, 36, 313, 340, 16, 12, rgb(0xDBDBDB));
    if (progress >= 0) {
        c.fillRect({x + 36, y + 339, 340, 2}, rgba(0xFFFFFF1F));
        c.fillRect({x + 36, y + 339, 340 * std::clamp(progress, 0.02f, 1.0f), 2}, m_look.accent);
        if (!still && busy > 1.5 && progress < 1) {
            const float light = 60, from = static_cast<float>(std::fmod(seconds / 1.6, 1.0)) * (340 + light) - light, l = std::max(0.0f, from), z = std::min(340.0f, from + light);
            if (z > l) c.fillRect({x + 36 + l, y + 339, z - l, 2}, rgba(0xFFFFFF40));
        }
    }
    words("\u00A9 2026 EffectDraft. All rights reserved.", 36, 374, 340, 15, 10.5f, rgb(0x8A8A8A));
    words("Artwork: " + m_look.artwork, 36, 393, 340, 15, 10.5f, rgb(0x8A8A8A));
    (void)c.drawSvg(m_look.wordmarkSvg, {x + kWidth - 30 - 108, y + 392, 108, 16}, rgba(0xFFFFFFEB));
}

start::Paint painted(Look look) {
    return [back = look.back, one = std::make_shared<Opening>(std::move(look))](Canvas& c, const start::Progress::Now& now, double shown, double seconds, bool still) {
        c.begin();
        c.clear(back);
        one->paint(c, 0, 0, seconds, now.slow ? now.text + "  (this is taking longer than usual)" : now.text, static_cast<float>(shown), still, now.ready ? 0 : now.running);
        (void)c.end();
    };
}

}  // namespace opening
