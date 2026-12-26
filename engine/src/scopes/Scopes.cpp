// Draft Core engine (EffectDraft Suite) - video scopes (see Scopes.h).
#include "qd/scopes/Scopes.h"

#include <algorithm>
#include <cmath>
#include <mutex>

#include "qd/core/JobSystem.h"
#include "qd/image/BitmapFont.h"

namespace qd::scopes {
namespace {

constexpr float kKr = 0.2126f, kKb = 0.0722f, kKg = 1.0f - kKr - kKb;

// linearToSrgb from a table: a scope asks for it three times for every pixel of the frame. Read between its entries it is
// within 0.000002 of the formula everywhere.
constexpr int kEncodeSteps = 16384;
float encode(float linear) {
    static const std::vector<float> table = [] {
        std::vector<float> t(kEncodeSteps + 2);
        for (size_t i = 0; i < t.size(); ++i) t[i] = linearToSrgb(static_cast<float>(i) / kEncodeSteps);
        return t;
    }();
    const float v = std::fabs(linear);
    if (!(v <= 1.0f)) return linear < 0 ? -linearToSrgb(v) : linearToSrgb(v);
    const float at = v * kEncodeSteps;
    const size_t i = static_cast<size_t>(at);
    const float e = table[i] + (table[i + 1] - table[i]) * (at - static_cast<float>(i));
    return linear < 0 ? -e : e;
}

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

// ---------------------------------------------------------------- traces
namespace {

struct Weights { float r, g, b; };
Weights weightsOf(Matrix m) {
    switch (m) {
        case Matrix::Rec601: return {0.299f, 0.587f, 0.114f};
        case Matrix::Rec2020: return {0.2627f, 0.6780f, 0.0593f};
        case Matrix::Rec709: break;
    }
    return {kKr, kKg, kKb};
}

struct Rgb { float r, g, b; };  // display values
Color fromDisplay(Rgb c) {
    auto v = [](float x) { return srgbToLinear(std::clamp(x, 0.0f, 1.0f)); };
    return Color(v(c.r), v(c.g), v(c.b), 1);
}

// Brightness of a point from its share of what an even spread would put there. The share does not depend on what else
// is in the picture, so a black bar at the top of a frame does not dim the rest of it and the trace does not flicker
// while a clip plays, which is what dividing by the busiest point does.
float glow(float share, float gain) { return 1.0f - std::exp(-share * gain); }

// Most footage arrives in 8 bits, so on a trace taller than its 256 codes whole rows can never be hit and an even sky is
// drawn as stripes. Each row is averaged over the height one code covers, which joins them and moves nothing: the
// weights are the same above and below. `rows` values in each of `columns`.
void joinCodes(std::vector<float>& v, int rows, int columns, float rowsPerCode) {
    const int reach = static_cast<int>(std::ceil(rowsPerCode));
    if (reach < 1 || rowsPerCode <= 0.75f) return;
    std::vector<float> weight(static_cast<size_t>(reach) + 1);
    float sum = 0;
    for (int i = 0; i <= reach; ++i) {
        weight[static_cast<size_t>(i)] = std::max(0.0f, 1.0f - static_cast<float>(i) / (rowsPerCode + 1.0f));
        sum += weight[static_cast<size_t>(i)] * (i ? 2.0f : 1.0f);
    }
    std::vector<float> column(static_cast<size_t>(rows));
    for (int x = 0; x < columns; ++x) {
        auto at = [&](int y) -> float& { return v[static_cast<size_t>(y) * static_cast<size_t>(columns) + static_cast<size_t>(x)]; };
        for (int y = 0; y < rows; ++y) column[static_cast<size_t>(y)] = at(y);
        for (int y = 0; y < rows; ++y) {
            float t = 0;
            for (int i = -reach; i <= reach; ++i)
                if (y + i >= 0 && y + i < rows) t += column[static_cast<size_t>(y + i)] * weight[static_cast<size_t>(std::abs(i))];
            at(y) = t / sum;
        }
    }
}

constexpr float kShare = 256;  // what one pixel of the frame adds up to

// Up to three channels drawn over the whole width (waveforms) or side by side (parades).
Image drawLanes(const Image& img, Trace kind, int width, int height, const TraceOptions& opt) {
    const Weights w = weightsOf(opt.matrix);
    const TraceRange range = traceRange(kind);
    const bool parade = kind == Trace::ParadeRgb || kind == Trace::ParadeYuv || kind == Trace::ParadeRgbWhite || kind == Trace::ParadeYuvWhite;
    const bool yuv = kind == Trace::ParadeYuv || kind == Trace::ParadeYuvWhite;
    constexpr Rgb white{0.95f, 1.0f, 0.95f}, red{1.0f, 0.12f, 0.10f}, green{0.12f, 1.0f, 0.12f}, blue{0.14f, 0.20f, 1.0f},
        chroma{0.25f, 0.45f, 1.0f}, difference{1.0f, 0.27f, 0.30f};
    std::vector<Rgb> colours;
    switch (kind) {
        case Trace::Rgb: colours = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; break;  // these three add up to white where they agree
        case Trace::Yc: colours = {{1.0f, 0.98f, 0.85f}, chroma}; break;
        case Trace::ParadeRgb: colours = {red, green, blue}; break;
        case Trace::ParadeYuv: colours = {white, chroma, difference}; break;
        case Trace::ParadeRgbWhite:
        case Trace::ParadeYuvWhite: colours = {white, white, white}; break;
        default: colours = {white}; break;
    }
    const int lanes = static_cast<int>(colours.size());
    const int laneW = parade ? width / lanes : width;
    const int cols = std::max(1, std::min(laneW, img.width()));
    const size_t cells = static_cast<size_t>(cols) * static_cast<size_t>(height);
    std::vector<std::vector<uint32_t>> counts(static_cast<size_t>(lanes), std::vector<uint32_t>(cells));
    const int step = std::max(1, opt.step), iw = img.width();
    // Most footage arrives in 8 bits. A level is drawn over just the height one code has on this scale (never less than a
    // row), shared out between the rows by how much of each it covers: codes side by side then meet exactly, and an even sky
    // is an even surface at any size - no gaps where the trace is taller than the codes, no bars where the two beat.
    const float tall = std::max(1.0f, static_cast<float>(height - 1) * 100.0f / (range.high - range.low) / 255.0f);
    forRows(img.height(), step, counts,
        [&](auto& acc, int y) {
            const float* p = img.row(y);
            for (int x = 0; x < iw; x += step) {
                const Signal s = signalOf(Color(p[x * 4], p[x * 4 + 1], p[x * 4 + 2], p[x * 4 + 3]));
                const float luma = w.r * s.r + w.g * s.g + w.b * s.b;
                const size_t col = static_cast<size_t>(static_cast<int64_t>(x) * cols / iw);
                auto put = [&](size_t lane, float v) {
                    v *= 100.0f;
                    if (opt.clamp) v = std::clamp(v, 0.0f, 100.0f);
                    const float at = (range.high - v) / (range.high - range.low) * static_cast<float>(height - 1);
                    if (!(at > -0.5f && at < static_cast<float>(height) - 0.5f)) return;
                    const float from = at + 0.5f - tall * 0.5f, to = from + tall;
                    for (int row = static_cast<int>(std::floor(from)); static_cast<float>(row) < to; ++row) {
                        const float part = std::min(to, static_cast<float>(row + 1)) - std::max(from, static_cast<float>(row));
                        acc[lane][static_cast<size_t>(std::clamp(row, 0, height - 1)) * static_cast<size_t>(cols) + col] += static_cast<uint32_t>(part / tall * kShare + 0.5f);
                    }
                };
                const float cb = (s.b - luma) / (2.0f * (1.0f - w.b)), cr = (s.r - luma) / (2.0f * (1.0f - w.r));
                if (kind == Trace::Rgb || kind == Trace::ParadeRgb || kind == Trace::ParadeRgbWhite) {
                    put(0, s.r); put(1, s.g); put(2, s.b);
                } else if (yuv) {
                    put(0, luma); put(1, cb + 0.5f); put(2, cr + 0.5f);
                } else {
                    put(0, luma);
                    // The chroma of a composite signal rides on its luma, as far above it as below.
                    if (kind == Trace::Yc) {
                        const float c = std::sqrt(cb * cb + cr * cr);
                        put(1, luma + c); put(1, luma - c);
                    }
                }
            }
        },
        [&](const auto& acc) { for (size_t l = 0; l < counts.size(); ++l) addInto(counts[l], acc[l]); });
    Image out(width, height, Color(0, 0, 0, 1));
    const float samples = static_cast<float>((img.height() + step - 1) / step) * static_cast<float>((iw + step - 1) / step);
    const float even = samples / static_cast<float>(cells);  // a picture with every level in every column
    for (int l = 0; l < lanes; ++l) {
        const Rgb c = colours[static_cast<size_t>(l)];
        const int left = parade ? l * laneW : 0;
        std::vector<float> smooth(counts[static_cast<size_t>(l)].begin(), counts[static_cast<size_t>(l)].end());
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < laneW; ++x) {
                // Fewer columns than pixels: neighbours are blended, so a small picture gives a smooth trace, not bars.
                const float fx = (static_cast<float>(x) + 0.5f) * static_cast<float>(cols) / static_cast<float>(laneW) - 0.5f;
                const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, cols - 1), x1 = std::min(x0 + 1, cols - 1);
                const float t = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);
                const float* row = smooth.data() + static_cast<size_t>(y) * static_cast<size_t>(cols);
                const float n = row[x0] * (1 - t) + row[x1] * t;
                if (n <= 0) continue;
                const float d = glow(n / (even * kShare), 0.6f);
                const Color add = fromDisplay({c.r * d, c.g * d, c.b * d});
                plotAdd(out, left + x, y, add.r, add.g, add.b);
            }
    }
    return out;
}

Rgb hueColour(float hue) {  // 0..1, full saturation
    auto ch = [hue](float shift) {
        const float t = std::fabs(std::fmod(hue + shift, 1.0f) * 6.0f - 3.0f) - 1.0f;
        return std::clamp(t, 0.0f, 1.0f);
    };
    return {ch(1.0f), ch(2.0f / 3.0f), ch(1.0f / 3.0f)};
}

Image drawVector(const Image& img, Trace kind, int size, const TraceOptions& opt) {
    const Weights w = weightsOf(opt.matrix);
    const bool hls = kind == Trace::VectorHls, ranged = kind == Trace::VectorShadows || kind == Trace::VectorMidtones || kind == Trace::VectorHighlights;
    const size_t n = static_cast<size_t>(size) * static_cast<size_t>(size);
    const float c = static_cast<float>(size) * 0.5f, scale = static_cast<float>(size) * kVectorScale;
    struct Acc { std::vector<uint32_t> at; uint64_t pixels = 0; };
    Acc total{std::vector<uint32_t>(n), 0};
    const int step = std::max(1, opt.step), iw = img.width();
    forRows(img.height(), step, total,
        [&](Acc& acc, int y) {
            const float* p = img.row(y);
            for (int x = 0; x < iw; x += step) {
                Signal s = signalOf(Color(p[x * 4], p[x * 4 + 1], p[x * 4 + 2], p[x * 4 + 3]));
                if (opt.clamp || hls) {
                    s.r = std::clamp(s.r, 0.0f, 1.0f); s.g = std::clamp(s.g, 0.0f, 1.0f); s.b = std::clamp(s.b, 0.0f, 1.0f);
                }
                const float luma = w.r * s.r + w.g * s.g + w.b * s.b;
                // The three ranges split the scale in thirds, each pixel in exactly one of them.
                if (ranged) {
                    const Trace of = luma < 1.0f / 3 ? Trace::VectorShadows : luma < 2.0f / 3 ? Trace::VectorMidtones : Trace::VectorHighlights;
                    if (of != kind) { ++acc.pixels; continue; }
                }
                float dx = 0, dy = 0;
                if (hls) {
                    const float hi = std::max({s.r, s.g, s.b}), lo = std::min({s.r, s.g, s.b}), d = hi - lo, sum = hi + lo;
                    if (d > 1e-6f) {
                        const float sat = d / std::max(1e-6f, sum > 1.0f ? 2.0f - sum : sum);
                        float h = hi == s.r ? (s.g - s.b) / d : hi == s.g ? 2.0f + (s.b - s.r) / d : 4.0f + (s.r - s.g) / d;
                        // Red at the top and the hues the way the Y'CbCr scope turns, so the two read alike.
                        const float a = (h / 6.0f + 0.25f) * 6.28318531f;
                        dx = std::cos(a) * std::min(sat, 1.0f) * 0.5f;
                        dy = std::sin(a) * std::min(sat, 1.0f) * 0.5f;
                    }
                } else {
                    dx = (s.b - luma) / (2.0f * (1.0f - w.b));
                    dy = (s.r - luma) / (2.0f * (1.0f - w.r));
                }
                const int px = static_cast<int>(std::floor(c + dx * scale)), py = static_cast<int>(std::floor(c - dy * scale));
                ++acc.pixels;
                if (px >= 0 && py >= 0 && px < size && py < size) ++acc.at[static_cast<size_t>(py) * static_cast<size_t>(size) + static_cast<size_t>(px)];
            }
        },
        [&](const Acc& acc) { addInto(total.at, acc.at); total.pixels += acc.pixels; });
    Image out(size, size, Color(0, 0, 0, 0));
    const float even = std::max(1.0f, static_cast<float>(total.pixels)) / static_cast<float>(n);
    const float ring = std::max(1.5f, c * 0.013f);
    auto count = [&](int x, int y) {
        return x < 0 || y < 0 || x >= size || y >= size ? 0.0f : static_cast<float>(total.at[static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)]);
    };
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - c, dy = c - static_cast<float>(y) - 0.5f, r = std::sqrt(dx * dx + dy * dy);
            const float cover = std::clamp(c - r, 0.0f, 1.0f);
            if (cover <= 0) continue;
            // The disc tells which way each colour lies: tinted by its own Cb/Cr, or a hue ring round black.
            Rgb back{};
            const float k = std::min(r / c, 1.0f);
            if (hls || ranged) {
                float hue = std::atan2(dy, dx) / 6.28318531f - (hls ? 0.25f : 103.0f / 360.0f);
                hue -= std::floor(hue);
                const float on = std::clamp(r - (c - ring - 1.0f), 0.0f, 1.0f);
                const Rgb h = hueColour(hue);
                back = {h.r * 0.9f * on, h.g * 0.9f * on, h.b * 0.9f * on};
            } else {
                const float cb = dx / c * 0.5f, cr = dy / c * 0.5f, base = 0.13f, tint = 0.09f * k;
                back = {base + tint * 1.5748f * cr, base - tint * (0.1873f * cb + 0.4681f * cr), base + tint * 1.8556f * cb};
            }
            float sum = 0;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i) sum += count(x + i, y + j) * static_cast<float>((2 - std::abs(i)) * (2 - std::abs(j)));
            const float d = glow(sum / 16.0f / even, 0.35f);
            const Color px = fromDisplay({back.r + (1 - back.r) * d, back.g + (1 - back.g) * d, back.b + (1 - back.b) * d});
            out.setPixel(x, y, Color(px.r * cover, px.g * cover, px.b * cover, cover));
        }
    return out;
}

// Level up the side, count from the right edge. Where channels overlap the colour says which ones: every colour here
// has a channel above 150 of 255 exactly when that channel is present, so the picture can be read back.
Image drawHistogramTrace(const Image& img, int width, int height, const TraceOptions& opt) {
    const int step = std::max(1, opt.step), iw = img.width();
    std::vector<std::vector<uint32_t>> bins(3, std::vector<uint32_t>(static_cast<size_t>(height)));
    forRows(img.height(), step, bins,
        [&](auto& acc, int y) {
            const float* p = img.row(y);
            for (int x = 0; x < iw; x += step) {
                const Signal s = signalOf(Color(p[x * 4], p[x * 4 + 1], p[x * 4 + 2], p[x * 4 + 3]));
                const float v[3] = {s.r, s.g, s.b};
                for (size_t c = 0; c < 3; ++c) {
                    const float q = opt.clamp ? std::clamp(v[c], 0.0f, 1.0f) : v[c];
                    if (q < -1e-4f || q > 1.0001f) continue;
                    ++acc[c][static_cast<size_t>(std::clamp(static_cast<int>((1.0f - q) * static_cast<float>(height - 1) + 0.5f), 0, height - 1))];
                }
            }
        },
        [&](const auto& acc) { for (size_t c = 0; c < 3; ++c) addInto(bins[c], acc[c]); });
    // The busiest level between the ends sets the width, so clipped black or white does not flatten everything else.
    std::vector<std::vector<float>> smooth;
    for (const auto& ch : bins) {
        smooth.emplace_back(ch.begin(), ch.end());
        joinCodes(smooth.back(), height, 1, static_cast<float>(height - 1) / 255.0f);
    }
    // A photograph's levels run into each other: what stands up by itself from one code to the next is the count's noise.
    const float sigma = std::max(0.6f, static_cast<float>(height - 1) / 255.0f * 1.7f);
    const int near = static_cast<int>(std::ceil(sigma * 3));
    std::vector<float> weight;
    for (int d = 0; d <= near; ++d) weight.push_back(std::exp(-0.5f * static_cast<float>(d * d) / (sigma * sigma)));
    for (auto& ch : smooth) {
        const std::vector<float> was = ch;
        for (int y = 0; y < height; ++y) {
            float sum = 0, of = 0;
            for (int d = -near; d <= near; ++d) {
                if (y + d < 0 || y + d >= height) continue;
                sum += was[static_cast<size_t>(y + d)] * weight[static_cast<size_t>(std::abs(d))];
                of += weight[static_cast<size_t>(std::abs(d))];
            }
            // The ends stay what they are: clipped black and white are a line there, and no slope.
            if (y > near && y < height - 1 - near) ch[static_cast<size_t>(y)] = sum / of;
        }
    }
    const size_t edge = static_cast<size_t>(height) / 100 + 2;
    float peak = 0;
    for (const auto& ch : smooth)
        for (size_t y = edge; y + edge < ch.size(); ++y) peak = std::max(peak, ch[y]);
    if (peak <= 0)
        for (const auto& ch : smooth) peak = std::max(peak, *std::max_element(ch.begin(), ch.end()));
    Image out(width, height, Color(0, 0, 0, 1));
    if (peak <= 0) return out;
    // Light on light: each channel is a veil of its own colour with its outline drawn brighter, and where they lie over
    // each other they add up - to grey where all three are. The outline falls between pixels, so it is as wide as it is.
    static constexpr float kVeil[3][3] = {{0.36f, 0.06f, 0.05f}, {0.05f, 0.33f, 0.07f}, {0.07f, 0.13f, 0.44f}};
    static constexpr float kLine[3][3] = {{0.50f, 0.14f, 0.12f}, {0.12f, 0.46f, 0.15f}, {0.14f, 0.24f, 0.50f}};
    const auto reachOf = [&](size_t c, int y) {
        const float n = std::min(1.0f, smooth[c][static_cast<size_t>(std::clamp(y, 0, height - 1))] / peak) * static_cast<float>(width - 1);
        // One pixel is left for a level that is there at all, and none for one that is only next to it.
        return bins[c][static_cast<size_t>(std::clamp(y, 0, height - 1))] ? std::max(1.0f, n) : n;
    };
    for (int y = 0; y < height; ++y) {
        float reach[3], low[3];
        for (size_t c = 0; c < 3; ++c) {
            reach[c] = reachOf(c, y);
            // Between this row and its neighbours the outline runs across: it is drawn over all of the way it takes.
            low[c] = std::min({reach[c], (reach[c] + reachOf(c, y - 1)) / 2, (reach[c] + reachOf(c, y + 1)) / 2});
        }
        const int most = std::min(width, static_cast<int>(std::ceil(std::max({reach[0], reach[1], reach[2]}))));
        for (int i = 0; i < most; ++i) {
            float rgb[3] = {0, 0, 0};
            const float at = static_cast<float>(i);
            for (size_t c = 0; c < 3; ++c) {
                const float inside = std::clamp(reach[c] - at, 0.0f, 1.0f);
                if (inside <= 0) continue;
                const float line = inside * std::clamp(at + 1.6f - low[c], 0.0f, 1.0f);
                for (size_t k = 0; k < 3; ++k) rgb[k] += kVeil[c][k] * inside + kLine[c][k] * line;
            }
            out.setPixel(width - 1 - i, y, fromDisplay({std::min(1.0f, rgb[0]), std::min(1.0f, rgb[1]), std::min(1.0f, rgb[2])}));
        }
    }
    return out;
}

} // namespace

TraceRange traceRange(Trace kind) {
    return kind == Trace::Luma ? TraceRange{-20.0f, 120.0f} : TraceRange{0.0f, 100.0f};
}

Image drawTrace(const Image& img, Trace kind, int width, int height, const TraceOptions& opt) {
    width = std::max(1, width);
    height = std::max(2, height);
    if (img.width() <= 0 || img.height() <= 0) return Image(width, height, Color(0, 0, 0, 1));
    switch (kind) {
        case Trace::VectorYuv: case Trace::VectorHls: case Trace::VectorShadows: case Trace::VectorMidtones: case Trace::VectorHighlights:
            return drawVector(img, kind, std::max(16, std::min(width, height)), opt);
        case Trace::Histogram: return drawHistogramTrace(img, width, height, opt);
        default: return drawLanes(img, kind, width, height, opt);
    }
}

} // namespace qd::scopes
