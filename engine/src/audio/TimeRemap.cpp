// Draft Core engine (EffectDraft Space) - audio for clips with speed / reverse (see TimeRemap.h).
#include "qd/audio/TimeRemap.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace qd::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;

int64_t floorDiv(int64_t a, int64_t b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

// Source window [lo, lo + n) in forward or reversed order. Reversed sample i is forward
// sample span - 1 - i, so the reversed clip starts on the last sample of its range.
Result<AudioBuffer> fetch(const TimeRemap& map, const SourceSamples& source, int64_t lo, size_t n) {
    if (!map.reverse) return source(lo, n);
    const int64_t fwdLo = map.spanSamples - lo - static_cast<int64_t>(n);
    auto r = source(fwdLo, n);
    if (!r) return r;
    AudioBuffer& b = r.value();
    const int ch = b.channels();
    float* d = b.data();
    for (size_t i = 0, j = n ? n - 1 : 0; i < j; ++i, --j)
        for (int c = 0; c < ch; ++c) std::swap(d[i * ch + c], d[j * ch + c]);
    return r;
}

// ---------------------------------------------------------------- varispeed
// Windowed-sinc (Blackman) interpolation; the kernel widens with speed so fast playback is low-passed
// instead of aliasing. At speed 1 and integer positions the kernel is a unit impulse (bit-exact copy).
Result<AudioBuffer> varispeed(const TimeRemap& map, int64_t outFirst, size_t count, int channels,
                              const SourceSamples& source) {
    const double s = map.speed.toDouble();
    const double fc = std::min(1.0, 1.0 / s);
    const int half = static_cast<int>(std::ceil(16.0 / fc));
    // Exact source position of output sample j: j * num / den.
    auto pos = [&](int64_t j) { return static_cast<double>(j) * static_cast<double>(map.speed.num) / static_cast<double>(map.speed.den); };
    const int64_t lo = static_cast<int64_t>(std::floor(pos(outFirst))) - half;
    const int64_t hi = static_cast<int64_t>(std::floor(pos(outFirst + static_cast<int64_t>(count)))) + half + 2;
    auto in = fetch(map, source, lo, static_cast<size_t>(hi - lo));
    if (!in) return in.error();
    const float* x = in.value().data();
    const int64_t inLen = hi - lo;

    AudioBuffer out(count, channels);
    float* y = out.data();
    std::vector<double> acc(static_cast<size_t>(channels));
    for (size_t k = 0; k < count; ++k) {
        const double p = pos(outFirst + static_cast<int64_t>(k));
        const int64_t base = static_cast<int64_t>(std::floor(p));
        const double frac = p - static_cast<double>(base);
        std::fill(acc.begin(), acc.end(), 0.0);
        if (frac == 0.0 && fc == 1.0) { // exactly on a source sample: copy
            const int64_t i = base - lo;
            for (int c = 0; c < channels; ++c) acc[size_t(c)] = x[i * channels + c];
        } else {
            for (int t = -half + 1; t <= half; ++t) {
                const int64_t i = base + t - lo;
                if (i < 0 || i >= inLen) continue;
                const double u = static_cast<double>(t) - frac; // distance from p
                const double a = std::abs(u) / half;
                if (a >= 1.0) continue;
                const double w = 0.42 + 0.5 * std::cos(kPi * a) + 0.08 * std::cos(2 * kPi * a);
                const double xu = kPi * fc * u;
                const double sinc = xu == 0.0 ? 1.0 : std::sin(xu) / xu;
                const double h = fc * sinc * w;
                for (int c = 0; c < channels; ++c) acc[size_t(c)] += h * x[i * channels + c];
            }
        }
        for (int c = 0; c < channels; ++c) y[k * channels + c] = static_cast<float>(acc[size_t(c)]);
    }
    return out;
}

// ---------------------------------------------------------------- WSOLA time-stretch
constexpr int kFrame = 1024;          // analysis/synthesis frame
constexpr int kHop = kFrame / 2;      // synthesis hop (periodic Hann sums to 1 at 50 %)
constexpr int kTolerance = 256;       // max alignment shift, samples
constexpr int kCorr = 256;            // correlation length
constexpr int64_t kAnchor = 8;        // frames between alignment re-anchors (keeps it stateless)

Result<AudioBuffer> wsola(const TimeRemap& map, int64_t outFirst, size_t count, int channels, const SourceSamples& source) {
    const double s = map.speed.toDouble();
    auto nominal = [&](int64_t m) { return static_cast<int64_t>(std::llround(static_cast<double>(m * kHop) * s)); };
    const int64_t outEnd = outFirst + static_cast<int64_t>(count);
    const int64_t mFirst = floorDiv(outFirst, kHop) - 1; // frames m cover [m*hop, m*hop + frame)
    const int64_t mLast = floorDiv(outEnd - 1, kHop);
    const int64_t mStart = floorDiv(mFirst, kAnchor) * kAnchor;

    const int64_t lo = std::min(nominal(mStart), nominal(mStart) + kHop) - kTolerance;
    const int64_t hi = nominal(mLast) + kTolerance + kFrame + kHop + kCorr;
    auto in = fetch(map, source, lo, static_cast<size_t>(hi - lo));
    if (!in) return in.error();
    const float* x = in.value().data();
    const int64_t inLen = hi - lo;

    // Mono mix for alignment search.
    std::vector<float> mono(static_cast<size_t>(inLen));
    for (int64_t i = 0; i < inLen; ++i) {
        float v = 0;
        for (int c = 0; c < channels; ++c) v += x[i * channels + c];
        mono[size_t(i)] = v;
    }
    auto monoAt = [&](int64_t abs) -> float {
        const int64_t i = abs - lo;
        return i >= 0 && i < inLen ? mono[size_t(i)] : 0.0f;
    };

    // Frame start positions in the source (nominal + alignment offset), deterministic per frame index.
    std::vector<int64_t> startOf(static_cast<size_t>(mLast - mStart + 1));
    startOf[0] = nominal(mStart);
    for (int64_t m = mStart + 1; m <= mLast; ++m) {
        const size_t idx = static_cast<size_t>(m - mStart);
        if (m % kAnchor == 0) { startOf[idx] = nominal(m); continue; }
        const int64_t natural = startOf[idx - 1] + kHop; // where the previous frame would continue
        const int64_t nom = nominal(m);
        int64_t best = nom;
        double bestScore = -1e300;
        for (int d = -kTolerance; d <= kTolerance; ++d) {
            double score = 0;
            for (int k = 0; k < kCorr; ++k) score += double(monoAt(natural + k)) * double(monoAt(nom + d + k));
            if (score > bestScore) { bestScore = score; best = nom + d; }
        }
        startOf[idx] = best;
    }

    static const std::vector<float> window = [] {
        std::vector<float> w(kFrame);
        for (int n = 0; n < kFrame; ++n) w[size_t(n)] = static_cast<float>(0.5 - 0.5 * std::cos(2 * kPi * n / kFrame));
        return w;
    }();

    AudioBuffer out(count, channels);
    float* y = out.data();
    for (int64_t m = std::max(mFirst, mStart); m <= mLast; ++m) {
        const int64_t src = startOf[static_cast<size_t>(m - mStart)];
        const int64_t o0 = std::max(outFirst, m * kHop), o1 = std::min(outEnd, m * kHop + kFrame);
        for (int64_t j = o0; j < o1; ++j) {
            const int64_t n = j - m * kHop;
            const int64_t i = src + n - lo;
            if (i < 0 || i >= inLen) continue;
            const float w = window[size_t(n)];
            for (int c = 0; c < channels; ++c) y[(j - outFirst) * channels + c] += w * x[i * channels + c];
        }
    }
    return out;
}

} // namespace

Result<AudioBuffer> remapAudioCurve(const std::function<double(int64_t)>& position, const std::function<double(int64_t)>& speed,
                                    int64_t outFirst, size_t count, int channels, const SourceSamples& source) {
    AudioBuffer out(count, channels);
    if (count == 0) return out;
    // Source window: positions over the range plus the widest kernel used.
    double lo = 1e300, hi = -1e300, maxSpeed = 0;
    std::vector<double> pos(count), spd(count);
    for (size_t k = 0; k < count; ++k) {
        pos[k] = position(outFirst + int64_t(k));
        spd[k] = std::fabs(speed(outFirst + int64_t(k)));
        lo = std::min(lo, pos[k]);
        hi = std::max(hi, pos[k]);
        maxSpeed = std::max(maxSpeed, spd[k]);
    }
    const int maxHalf = static_cast<int>(std::ceil(16.0 * std::max(1.0, std::min(maxSpeed, 64.0))));
    const int64_t first = static_cast<int64_t>(std::floor(lo)) - maxHalf;
    const int64_t last = static_cast<int64_t>(std::floor(hi)) + maxHalf + 2;
    auto in = source(first, static_cast<size_t>(last - first));
    if (!in) return in.error();
    const float* x = in.value().data();
    const int64_t inLen = last - first;
    float* y = out.data();
    std::vector<double> acc(static_cast<size_t>(channels));
    for (size_t k = 0; k < count; ++k) {
        if (spd[k] < 1e-3) continue; // freeze frame: silence
        const double fc = std::min(1.0, 1.0 / spd[k]);
        const int half = static_cast<int>(std::ceil(16.0 / fc));
        const double p = pos[k];
        const int64_t base = static_cast<int64_t>(std::floor(p));
        const double frac = p - static_cast<double>(base);
        std::fill(acc.begin(), acc.end(), 0.0);
        if (frac == 0.0 && fc == 1.0) {
            const int64_t i = base - first;
            for (int c = 0; c < channels; ++c) acc[size_t(c)] = x[i * channels + c];
        } else {
            for (int t = -half + 1; t <= half; ++t) {
                const int64_t i = base + t - first;
                if (i < 0 || i >= inLen) continue;
                const double u = static_cast<double>(t) - frac;
                const double a = std::abs(u) / half;
                if (a >= 1.0) continue;
                const double w = 0.42 + 0.5 * std::cos(kPi * a) + 0.08 * std::cos(2 * kPi * a);
                const double xu = kPi * fc * u;
                const double h = fc * (xu == 0.0 ? 1.0 : std::sin(xu) / xu) * w;
                for (int c = 0; c < channels; ++c) acc[size_t(c)] += h * x[i * channels + c];
            }
        }
        for (int c = 0; c < channels; ++c) y[k * channels + c] = static_cast<float>(acc[size_t(c)]);
    }
    return out;
}

Result<AudioBuffer> remapAudio(const TimeRemap& map, int64_t outFirst, size_t count, int channels, const SourceSamples& source) {
    if (count == 0) return AudioBuffer(0, channels);
    if (map.speed <= Rational(0)) return makeError("speed must be positive");
    if (map.speed == Rational(1) || !map.maintainPitch) return varispeed(map, outFirst, count, channels, source);
    return wsola(map, outFirst, count, channels, source);
}

} // namespace qd::audio
