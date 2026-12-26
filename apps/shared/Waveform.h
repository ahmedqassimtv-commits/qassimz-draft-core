#pragma once
// The drawing of a waveform, the same in every program: FilmDraft's timeline and Source monitor, AudioDraft, MotionDraft.
// It draws numbers it is given (qd_waveform_columns) and makes none up: each pixel column is filled from the lowest to
// the highest sample under it, with its RMS brighter inside, edges covered by how much of a pixel they fill.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "draftui/Canvas.h"
#include "qassimz/draft.h"

namespace waveform {

struct Look {
    draftui::Color peak, body, clipped;  // the extremes, the RMS inside them, and a column that reached full scale
};

// RGBA8 rows of `width` x `height` device pixels, transparent where there is no sound. gain: the clip's own, linear.
inline void draw(std::span<const qd_peak> columns, int height, float gain, const Look& look, std::vector<std::uint8_t>& out) {
    const int width = static_cast<int>(columns.size());
    out.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(std::max(0, height)) * 4, 0);
    if (height < 2) return;
    const float middle = static_cast<float>(height) / 2, reach = middle - 0.5f;
    for (int x = 0; x < width; ++x) {
        const qd_peak& p = columns[static_cast<std::size_t>(x)];
        const float high = std::clamp(p.high * gain, -1.0f, 1.0f), low = std::clamp(p.low * gain, -1.0f, 1.0f), rms = std::min(p.rms * gain, 1.0f);
        const bool clip = std::max(p.high, -p.low) * gain >= 0.9999f;
        // Silence is a line, half a pixel either side of the middle.
        const float top = std::min(middle - high * reach, middle - 0.5f), bottom = std::max(middle - low * reach, middle + 0.5f);
        const float innerTop = std::max(top, middle - rms * reach), innerBottom = std::min(bottom, middle + rms * reach);
        const auto covered = [](float a, float b, int y) { return std::clamp(std::min(b, static_cast<float>(y) + 1) - std::max(a, static_cast<float>(y)), 0.0f, 1.0f); };
        for (int y = std::max(0, static_cast<int>(top)); y < std::min(height, static_cast<int>(std::ceil(bottom))); ++y) {
            const float edge = covered(top, bottom, y), inside = covered(innerTop, innerBottom, y);
            if (edge <= 0) continue;
            const draftui::Color c = clip ? look.clipped : look.peak;
            const auto mix = [inside](std::uint8_t a, std::uint8_t b) { return static_cast<std::uint8_t>(std::lround(a + (b - a) * inside)); };
            std::uint8_t* px = out.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4;
            px[0] = mix(c.r(), clip ? c.r() : look.body.r());
            px[1] = mix(c.g(), clip ? c.g() : look.body.g());
            px[2] = mix(c.b(), clip ? c.b() : look.body.b());
            px[3] = static_cast<std::uint8_t>(std::lround(edge * mix(c.a(), clip ? c.a() : look.body.a())));
        }
    }
}

// The timeline's drawing: one lane for each channel, the sound standing on the lane's floor, one flat colour, every
// column a whole number of pixels. It is the picture editors read at a glance: the height is the loudest sample under
// the column, whichever way it went. `logarithmic` spreads quiet sound out: the lane then runs from -60 dB to 0.
inline float height(const qd_peak& p, float gain, bool logarithmic) {
    const float a = std::clamp(std::max(p.high, -p.low) * gain, 0.0f, 1.0f);
    if (!logarithmic) return a;
    return a <= 0.001f ? 0.0f : 1.0f + std::log10(a) / 3.0f;
}

// Sound swings through zero twice in every cycle, so columns narrower than half a cycle catch the peaks and the zeros
// between them, and the picture turns into a comb. A valley shorter than `reach` columns is such a swing and is filled;
// a longer one is a quieter moment and stays. It is the closing of the columns: the highest within reach of each, then
// the lowest of those within the same reach. No peak moves, grows or spreads, and a sound still starts where it starts.
// `reach` columns at each end only lend their height. The work is the same for any reach (a queue of candidates).
inline void close(std::vector<float>& heights, int reach) {
    if (reach < 1 || heights.empty()) return;
    const auto best = [reach](const std::vector<float>& in, auto wins) {
        const int n = static_cast<int>(in.size());
        std::vector<float> out(in.size());
        std::vector<int> queue(in.size());
        std::size_t first = 0, last = 0;
        for (int i = 0, next = 0; i < n; ++i) {
            for (; next < n && next <= i + reach; ++next) {
                while (last > first && !wins(in[static_cast<std::size_t>(queue[last - 1])], in[static_cast<std::size_t>(next)])) --last;
                queue[last++] = next;
            }
            while (queue[first] < i - reach) ++first;
            out[static_cast<std::size_t>(i)] = in[static_cast<std::size_t>(queue[first])];
        }
        return out;
    };
    heights = best(best(heights, [](float a, float b) { return a > b; }), [](float a, float b) { return a < b; });
}

// How many columns of `seconds` each a valley may be and still be a swing of the sound: half a cycle at 80 Hz, a deep
// voice: more than that rounds off what is said between two words. Once a cycle is wide enough to be looked at (under 0.05 ms a column) nothing is filled.
inline int reachOf(double seconds) {
    constexpr double kHalfCycle = 1.0 / 160.0;
    if (seconds <= 0.00005 || seconds >= kHalfCycle) return 0;
    return static_cast<int>(std::ceil(kHalfCycle / seconds / 2));
}

// `columns` holds `reach` more columns at each end than are drawn.
inline void drawStanding(std::span<const qd_peak> columns, int reach, int rows, float gain, draftui::Color colour, bool logarithmic, std::vector<std::uint8_t>& out) {
    std::vector<float> heights(columns.size());
    for (std::size_t i = 0; i < columns.size(); ++i) heights[i] = height(columns[i], gain, logarithmic);
    close(heights, reach);
    const std::size_t edge = static_cast<std::size_t>(std::max(0, reach)), width = columns.size() > 2 * edge ? columns.size() - 2 * edge : 0;
    out.assign(width * static_cast<std::size_t>(std::max(0, rows)) * 4, 0);
    if (rows < 2) return;
    for (std::size_t x = 0; x < width; ++x) {
        // The top pixel is covered by as much of it as is reached, so a slow swell is a slope and not a stair.
        const float reached = std::max(1.0f, heights[x + edge] * static_cast<float>(rows));  // silence is the floor
        const int tall = std::clamp(static_cast<int>(reached), 1, rows);
        if (const float part = reached - static_cast<float>(tall); tall < rows && part > 0.02f) {
            std::uint8_t* px = out.data() + (static_cast<std::size_t>(rows - tall - 1) * width + x) * 4;
            px[0] = colour.r();
            px[1] = colour.g();
            px[2] = colour.b();
            px[3] = static_cast<std::uint8_t>(std::lround(part * colour.a()));
        }
        for (int y = rows - tall; y < rows; ++y) {
            std::uint8_t* px = out.data() + (static_cast<std::size_t>(y) * width + x) * 4;
            px[0] = colour.r();
            px[1] = colour.g();
            px[2] = colour.b();
            px[3] = colour.a();
        }
    }
}

}  // namespace waveform
