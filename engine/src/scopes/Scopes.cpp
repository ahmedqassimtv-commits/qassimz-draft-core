// Draft Core engine (EffectDraft Space) - video scopes (see Scopes.h).
#include "qd/scopes/Scopes.h"

#include <algorithm>
#include <cmath>
#include <mutex>

#include "qd/core/JobSystem.h"
#include "qd/image/BitmapFont.h"

namespace qd::scopes {
namespace {

constexpr float kKr = 0.2126f, kKb = 0.0722f, kKg = 1.0f - kKr - kKb;

float encode(float linear) { return linear < 0 ? -linearToSrgb(-linear) : linearToSrgb(linear); }

int levelBin(float v, int levels) { // v in 0..1 nominal
    const float ire = v * 100.0f;
    const float t = (ire - kWaveMinIre) / (kWaveMaxIre - kWaveMinIre);
    return std::clamp(static_cast<int>(t * levels), 0, levels - 1);
}

int byteBin(float v) { return std::clamp(static_cast<int>(v * 255.0f + 0.5f), 0, 255); }

// Rows [0, h) in chunks, each with its own accumulator, merged at the end.
template <typename Acc, typename Row, typename Merge>
void forRows(int height, int step, Acc proto, Row row, Merge merge) {
    std::mutex m;
    const size_t rows = static_cast<size_t>((height + step - 1) / step);
    JobSystem::instance().parallelFor(0, rows, 16, [&](size_t a, size_t b) {
        Acc acc = proto;
        for (size_t i = a; i < b; ++i) row(acc, static_cast<int>(i) * step);
        std::lock_guard lock(m);
        merge(acc);
    });
}

void addInto(std::vector<uint32_t>& dst, const std::vector<uint32_t>& src) {
    for (size_t i = 0; i < dst.size(); ++i) dst[i] += src[i];
}


// Pixel blend helpers on a premultiplied image.
void plotAdd(Image& img, int x, int y, float r, float g, float b) {
    if (x < 0 || y < 0 || x >= img.width() || y >= img.height()) return;
    float* p = img.row(y) + x * 4;
    p[0] = std::min(1.0f, p[0] + r);
    p[1] = std::min(1.0f, p[1] + g);
    p[2] = std::min(1.0f, p[2] + b);
    p[3] = 1;
}
void hline(Image& img, int y, int x0, int x1, Color c) {
    for (int x = std::max(0, x0); x < std::min(img.width(), x1); ++x)
        if (y >= 0 && y < img.height()) img.setPixel(x, y, c);
}
void vline(Image& img, int x, int y0, int y1, Color c) {
    for (int y = std::max(0, y0); y < std::min(img.height(), y1); ++y)
        if (x >= 0 && x < img.width()) img.setPixel(x, y, c);
}
// Log-ish density -> brightness, so faint traces stay visible next to dense ones.
float density(uint32_t n, uint32_t peak) {
    if (n == 0 || peak == 0) return 0;
    return std::min(1.0f, std::log1p(static_cast<float>(n)) / std::log1p(static_cast<float>(peak)) * 1.15f);
}
uint32_t peakOf(const std::vector<uint32_t>& v) { return v.empty() ? 0 : *std::max_element(v.begin(), v.end()); }

const Color kBg = Color(0.012f, 0.012f, 0.014f, 1);
const Color kGrid = Color(0.06f, 0.06f, 0.07f, 1);
const Color kGridStrong = Color(0.12f, 0.12f, 0.13f, 1);
const Color kLabel = Color(0.35f, 0.35f, 0.38f, 1);

} // namespace

Signal signalOf(Color c) {
    Signal s{};
    const float a = c.a;
    const float r = a > 0 ? c.r / a : 0, g = a > 0 ? c.g / a : 0, b = a > 0 ? c.b / a : 0;
    s.r = encode(r);
    s.g = encode(g);
    s.b = encode(b);
    s.y = kKr * s.r + kKg * s.g + kKb * s.b;
    s.cb = (s.b - s.y) / (2.0f * (1.0f - kKb));
    s.cr = (s.r - s.y) / (2.0f * (1.0f - kKr));
    return s;
}

Waveform waveform(const Image& img, int columns, int levels, int step) {
    Waveform wf;
    wf.columns = std::max(1, columns);
    wf.levels = std::max(2, levels);
    step = std::max(1, step);
    const size_t n = static_cast<size_t>(wf.columns) * wf.levels;
    struct Acc { std::vector<uint32_t> y, r, g, b; };
    Acc proto{std::vector<uint32_t>(n), std::vector<uint32_t>(n), std::vector<uint32_t>(n), std::vector<uint32_t>(n)};
    wf.luma = proto.y; wf.r = proto.r; wf.g = proto.g; wf.b = proto.b;
    const int w = img.width();
    forRows(img.height(), step, proto,
        [&](Acc& acc, int y) {
            const float* p = img.row(y);
            for (int x = 0; x < w; x += step) {
                const Signal s = signalOf(Color(p[x * 4], p[x * 4 + 1], p[x * 4 + 2], p[x * 4 + 3]));
                const size_t col = static_cast<size_t>(std::min(wf.columns - 1, x * wf.columns / std::max(1, w))) * wf.levels;
                ++acc.y[col + size_t(levelBin(s.y, wf.levels))];
                ++acc.r[col + size_t(levelBin(s.r, wf.levels))];
                ++acc.g[col + size_t(levelBin(s.g, wf.levels))];
                ++acc.b[col + size_t(levelBin(s.b, wf.levels))];
            }
        },
        [&](const Acc& acc) { addInto(wf.luma, acc.y); addInto(wf.r, acc.r); addInto(wf.g, acc.g); addInto(wf.b, acc.b); });
    return wf;
}

Vectorscope vectorscope(const Image& img, int size, int step) {
    Vectorscope vs;
    vs.size = std::max(16, size);
    step = std::max(1, step);
    vs.counts.assign(static_cast<size_t>(vs.size) * vs.size, 0);
    const int w = img.width();
    const float half = vs.size * 0.5f;
    forRows(img.height(), step, std::vector<uint32_t>(vs.counts.size()),
        [&](std::vector<uint32_t>& acc, int y) {
            const float* p = img.row(y);
            for (int x = 0; x < w; x += step) {
                const Signal s = signalOf(Color(p[x * 4], p[x * 4 + 1], p[x * 4 + 2], p[x * 4 + 3]));
                // Cb/Cr span +-0.5 across the full width (graticule circle = 100 % saturation).
                const int px = static_cast<int>(half + s.cb * vs.size * 0.9f);
                const int py = static_cast<int>(half - s.cr * vs.size * 0.9f);
                if (px < 0 || py < 0 || px >= vs.size || py >= vs.size) continue;
                ++acc[static_cast<size_t>(py) * vs.size + px];
            }
        },
        [&](const std::vector<uint32_t>& acc) { addInto(vs.counts, acc); });
    return vs;
}

Histogram histogram(const Image& img, int step) {
    Histogram h;
    step = std::max(1, step);
    const int w = img.width();
    forRows(img.height(), step, Histogram{},
        [&](Histogram& acc, int y) {
            const float* p = img.row(y);
            for (int x = 0; x < w; x += step) {
                const Signal s = signalOf(Color(p[x * 4], p[x * 4 + 1], p[x * 4 + 2], p[x * 4 + 3]));
                ++acc.r[size_t(byteBin(s.r))];
                ++acc.g[size_t(byteBin(s.g))];
                ++acc.b[size_t(byteBin(s.b))];
                ++acc.luma[size_t(byteBin(s.y))];
                ++acc.pixels;
            }
        },
        [&](const Histogram& acc) {
            for (size_t i = 0; i < 256; ++i) { h.r[i] += acc.r[i]; h.g[i] += acc.g[i]; h.b[i] += acc.b[i]; h.luma[i] += acc.luma[i]; }
            h.pixels += acc.pixels;
        });
    return h;
}

Stats stats(const Image& img, int step) {
    struct Acc { double sum = 0; float mn = 1e9f, mx = -1e9f; uint64_t n = 0, hi = 0, lo = 0; };
    Acc total;
    step = std::max(1, step);
    const int w = img.width();
    forRows(img.height(), step, Acc{},
        [&](Acc& a, int y) {
            const float* p = img.row(y);
            for (int x = 0; x < w; x += step) {
                const Signal s = signalOf(Color(p[x * 4], p[x * 4 + 1], p[x * 4 + 2], p[x * 4 + 3]));
                const float ire = s.y * 100.0f;
                a.sum += ire; a.mn = std::min(a.mn, ire); a.mx = std::max(a.mx, ire); ++a.n;
                const float hiC = std::max({s.r, s.g, s.b}), loC = std::min({s.r, s.g, s.b});
                if (hiC > 1.0f + 1e-4f) ++a.hi;
                if (loC < -1e-4f) ++a.lo;
            }
        },
        [&](const Acc& a) {
            total.sum += a.sum; total.n += a.n; total.hi += a.hi; total.lo += a.lo;
            total.mn = std::min(total.mn, a.mn); total.mx = std::max(total.mx, a.mx);
        });
    Stats st;
    if (total.n == 0) return st;
    st.minLuma = total.mn;
    st.maxLuma = total.mx;
    st.meanLuma = static_cast<float>(total.sum / double(total.n));
    st.clippedHigh = static_cast<float>(double(total.hi) / double(total.n));
    st.clippedLow = static_cast<float>(double(total.lo) / double(total.n));
    return st;
}

std::array<Target, 6> barTargets75() {
    auto t = [](const char* n, float r, float g, float b) {
        const float y = kKr * r + kKg * g + kKb * b;
        return Target{n, (b - y) / (2.0f * (1.0f - kKb)), (r - y) / (2.0f * (1.0f - kKr))};
    };
    return {t("R", 0.75f, 0, 0), t("MG", 0.75f, 0, 0.75f), t("B", 0, 0, 0.75f),
            t("CY", 0, 0.75f, 0.75f), t("G", 0, 0.75f, 0), t("YL", 0.75f, 0.75f, 0)};
}

// ---------------------------------------------------------------- drawing
Image drawWaveform(const Waveform& wf, WaveformMode mode, int width, int height) {
    Image img(width, height, kBg);
    if (wf.columns <= 0 || width < 8 || height < 8) return img;
    const int left = 28, top = 6, bottom = 6;
    const int plotW = width - left - 4, plotH = height - top - bottom;
    auto yOfIre = [&](float ire) { return top + static_cast<int>((1.0f - (ire - kWaveMinIre) / (kWaveMaxIre - kWaveMinIre)) * plotH); };
    for (int ire = 0; ire <= 100; ire += 10) {
        const int y = yOfIre(float(ire));
        hline(img, y, left, left + plotW, ire % 50 == 0 ? kGridStrong : kGrid);
        if (ire % 20 == 0) font::drawText(img, 2, y - 3, std::to_string(ire), 1, kLabel);
    }
    struct Ch { const std::vector<uint32_t>* data; float r, g, b; };
    std::vector<std::pair<Ch, std::pair<int, int>>> plots; // channel, x-range
    if (mode == WaveformMode::Luma) {
        plots.push_back({{&wf.luma, 0.55f, 0.85f, 0.6f}, {left, left + plotW}});
    } else if (mode == WaveformMode::RgbOverlay) {
        for (auto ch : {Ch{&wf.r, 0.9f, 0.15f, 0.15f}, Ch{&wf.g, 0.15f, 0.9f, 0.15f}, Ch{&wf.b, 0.2f, 0.35f, 1.0f}})
            plots.push_back({ch, {left, left + plotW}});
    } else {
        const int third = plotW / 3;
        int x = left;
        for (auto ch : {Ch{&wf.r, 0.9f, 0.15f, 0.15f}, Ch{&wf.g, 0.15f, 0.9f, 0.15f}, Ch{&wf.b, 0.2f, 0.35f, 1.0f}}) {
            plots.push_back({ch, {x + 2, x + third - 2}});
            x += third;
        }
    }
    for (const auto& [ch, range] : plots) {
        const uint32_t peak = peakOf(*ch.data);
        const int x0 = range.first, x1 = range.second, pw = std::max(1, x1 - x0);
        for (int px = 0; px < pw; ++px) {
            const int col = std::min(wf.columns - 1, px * wf.columns / pw);
            for (int l = 0; l < wf.levels; ++l) {
                const uint32_t n = wf.at(*ch.data, col, l);
                if (!n) continue;
                const float d = density(n, peak);
                const float ire = kWaveMinIre + (l + 0.5f) / wf.levels * (kWaveMaxIre - kWaveMinIre);
                const int y = yOfIre(ire);
                const int y2 = yOfIre(ire - (kWaveMaxIre - kWaveMinIre) / wf.levels);
                for (int yy = y; yy <= std::max(y, y2 - 1); ++yy) plotAdd(img, x0 + px, yy, ch.r * d, ch.g * d, ch.b * d);
            }
        }
    }
    return img;
}

Image drawVectorscope(const Vectorscope& vs, int size) {
    Image img(size, size, kBg);
    if (vs.size <= 0 || size < 16) return img;
    const float c = size * 0.5f, scale = size * 0.9f;
    // Graticule: 100 % and 75 % circles, axes, skin-tone line (~123 deg, the I axis).
    for (int a = 0; a < 720; ++a) {
        const float t = a * 3.14159265f / 360.0f;
        for (float rad : {0.5f, 0.375f}) {
            const int x = static_cast<int>(c + std::cos(t) * rad * scale), y = static_cast<int>(c - std::sin(t) * rad * scale);
            if (x >= 0 && y >= 0 && x < size && y < size) img.setPixel(x, y, rad == 0.5f ? kGridStrong : kGrid);
        }
    }
    hline(img, static_cast<int>(c), 0, size, kGrid);
    vline(img, static_cast<int>(c), 0, size, kGrid);
    const float skin = 123.0f * 3.14159265f / 180.0f;
    for (float r = 0; r < 0.5f * scale; r += 0.5f)
        img.setPixel(static_cast<int>(c + std::cos(skin) * r), static_cast<int>(c - std::sin(skin) * r), Color(0.22f, 0.16f, 0.1f, 1));
    // Density.
    const uint32_t peak = peakOf(vs.counts);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const int sx = x * vs.size / size, sy = y * vs.size / size;
            const uint32_t n = vs.counts[static_cast<size_t>(sy) * vs.size + sx];
            if (!n) continue;
            const float d = density(n, peak);
            // Tint by position: what colour this Cb/Cr would be, at mid luma.
            const float cb = (x - c) / scale, cr = (c - y) / scale;
            const float r = std::clamp(0.5f + 1.5748f * cr, 0.2f, 1.0f), b = std::clamp(0.5f + 1.8556f * cb, 0.2f, 1.0f);
            const float g = std::clamp(0.5f - 0.1873f * cb - 0.4681f * cr, 0.2f, 1.0f);
            plotAdd(img, x, y, r * d, g * d, b * d);
        }
    // 75 % targets.
    for (const auto& t : barTargets75()) {
        const int x = static_cast<int>(c + t.cb * scale), y = static_cast<int>(c - t.cr * scale);
        for (int k = -4; k <= 4; ++k) {
            for (int e : {-4, 4}) {
                if (x + k >= 0 && x + k < size && y + e >= 0 && y + e < size) img.setPixel(x + k, y + e, kLabel);
                if (x + e >= 0 && x + e < size && y + k >= 0 && y + k < size) img.setPixel(x + e, y + k, kLabel);
            }
        }
        font::drawText(img, x + 6, y - 3, t.name, 1, kLabel);
    }
    return img;
}

Image drawHistogram(const Histogram& h, int width, int height) {
    Image img(width, height, kBg);
    if (width < 8 || height < 8) return img;
    for (int q = 1; q < 4; ++q) vline(img, q * width / 4, 0, height, kGrid);
    uint32_t peak = 1;
    for (size_t i = 1; i + 1 < 256; ++i) peak = std::max({peak, h.r[i], h.g[i], h.b[i]}); // ignore pure black/white spikes
    struct Ch { const std::array<uint32_t, 256>* d; float r, g, b; };
    for (auto ch : {Ch{&h.r, 0.75f, 0.12f, 0.12f}, Ch{&h.g, 0.12f, 0.75f, 0.12f}, Ch{&h.b, 0.15f, 0.3f, 0.9f}}) {
        for (int x = 0; x < width; ++x) {
            const size_t bin = static_cast<size_t>(x * 256 / width);
            const float v = std::min(1.0f, static_cast<float>((*ch.d)[bin]) / static_cast<float>(peak));
            const int top = height - 1 - static_cast<int>(v * (height - 2));
            for (int y = top; y < height; ++y) plotAdd(img, x, y, ch.r * 0.6f, ch.g * 0.6f, ch.b * 0.6f);
        }
    }
    return img;
}

} // namespace qd::scopes
