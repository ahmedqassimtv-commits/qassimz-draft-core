#include "qd/audio/SoundSync.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <functional>
#include <numbers>

#include "qd/audio/FilterRun.h"

namespace qd::audio {
namespace {

constexpr int kStep = kSyncRate / 100, kSize = 256;
constexpr std::size_t kBands = 12;
using Bins = std::vector<std::complex<float>>;

std::size_t powerOver(std::size_t n) {
    std::size_t p = 1;
    while (p < n) p <<= 1;
    return p;
}

float middleOf(std::vector<float> v) {
    if (v.empty()) return 0;
    const auto mid = v.begin() + std::ptrdiff_t(v.size() / 2);
    std::ranges::nth_element(v, mid);
    return *mid;
}

struct Near { double by = 0, sure = 0; };  // seconds the other comes later than expected

// Around an expected place: the frames of the first from `at` on for `length`, against the other's from `to` on, `reach` frames
// earlier and later.
Near roughly(const SoundPrint& a, const SoundPrint& b, std::ptrdiff_t at, std::ptrdiff_t to, std::ptrdiff_t length, std::ptrdiff_t reach) {
    std::vector<float> sums;
    for (std::ptrdiff_t lag = -reach; lag <= reach; ++lag) {
        double sum = 0;
        for (std::size_t band = 0; band < kBands; ++band) {
            const auto &x = a.change[band], &y = b.change[band];
            const std::ptrdiff_t from = std::max<std::ptrdiff_t>({0, -at, -(to + lag)}), until = std::min<std::ptrdiff_t>({length, std::ptrdiff_t(x.size()) - at, std::ptrdiff_t(y.size()) - to - lag});
            for (std::ptrdiff_t i = from; i < until; ++i) sum += x[std::size_t(at + i)] * y[std::size_t(to + lag + i)];
        }
        sums.push_back(float(sum));
    }
    const auto best = std::ranges::max_element(sums);
    double square = 0;
    std::size_t n = 0;
    for (auto it = sums.begin(); it != sums.end(); ++it)
        if (std::abs(it - best) > 4) square += double(*it) * *it, ++n;
    return {double(best - sums.begin() - reach) * kStep / kSyncRate, *best / std::sqrt(square / double(std::max<std::size_t>(1, n)) + 1e-9)};
}

// To a fraction of a sample, by the phase of what the two have in common, `reach` seconds about the place.
Near topOf(const std::vector<float>& curve) {  // of the places from -reach to reach, one a sample
    const auto top = std::ranges::max_element(curve);
    double square = 0;
    for (const float v : curve) square += double(v) * v;
    double by = double(top - curve.begin()) - double(curve.size() / 2);
    if (top != curve.begin() && top + 1 != curve.end()) {  // the top of the curve through three samples
        const double l = top[-1], m = *top, r = top[1], bend = l - 2 * m + r;
        if (bend < 0) by += std::clamp(0.5 * (l - r) / bend, -0.5, 0.5);
    }
    return {by / kSyncRate, *top / std::sqrt(square / double(curve.size()) + 1e-30)};
}

std::vector<float> finely(const SoundPrint& a, const SoundPrint& b, std::ptrdiff_t at, std::ptrdiff_t to, double reach) {
    constexpr std::size_t kLong = 1u << 15;
    Bins x(kLong), y(kLong);
    for (std::size_t i = 0; i < kLong; ++i) {
        const float w = float(0.5 - 0.5 * std::cos(2 * std::numbers::pi * double(i) / kLong));
        const std::ptrdiff_t p = at + std::ptrdiff_t(i), q = to + std::ptrdiff_t(i);
        if (p >= 0 && p < std::ptrdiff_t(a.sound.size())) x[i] = w * float(a.sound[std::size_t(p)]) / 32768.f;
        if (q >= 0 && q < std::ptrdiff_t(b.sound.size())) y[i] = w * float(b.sound[std::size_t(q)]) / 32768.f;
    }
    fft(x, false), fft(y, false);
    for (std::size_t i = 0; i < kLong; ++i) {
        const double hz = double(std::min(i, kLong - i)) * kSyncRate / kLong;
        const std::complex<float> c = std::conj(x[i]) * y[i];
        const float size = std::abs(c);
        // Whitened, but not wholly: a band with nothing in it but noise says less than one with a voice in it.
        x[i] = hz < 100 || hz > 3600 || size < 1e-12f ? std::complex<float>{} : c / std::pow(size, 0.8f);
    }
    fft(x, true);
    const int most = int(reach * kSyncRate);
    std::vector<float> curve;
    for (int lag = -most; lag <= most; ++lag) curve.push_back(x[std::size_t(lag < 0 ? lag + int(kLong) : lag)].real());
    return curve;
}

}  // namespace

SoundPrint soundPrint(const std::vector<float>& mono) {
    SoundPrint out;
    float most = 0;
    for (const float v : mono) most = std::max(most, std::fabs(v));
    const float gain = most > 1e-7f ? 32000.f / most : 0.f;
    out.sound.resize(mono.size());
    std::ranges::transform(mono, out.sound.begin(), [gain](float v) { return std::int16_t(std::lround(v * gain)); });

    const std::size_t frames = mono.size() / kStep;
    out.change.assign(kBands, std::vector<float>(frames, 0.f));
    if (gain == 0 || frames < 8) return out;
    std::array<int, kBands + 1> edge{};
    for (std::size_t b = 0; b <= kBands; ++b) edge[b] = std::max(int(b) + 3, int(std::lround(130 * std::pow(3700.0 / 130, double(b) / kBands) * kSize / kSyncRate)));
    std::array<float, kSize> window{};
    for (int i = 0; i < kSize; ++i) window[std::size_t(i)] = float(0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / kSize));
    std::vector<std::vector<float>> power(kBands, std::vector<float>(frames));
    Bins room(kSize);
    for (std::size_t f = 0; f < frames; ++f) {
        for (int i = 0; i < kSize; ++i) {
            const std::ptrdiff_t k = std::ptrdiff_t(f) * kStep + i - kSize / 2;
            room[std::size_t(i)] = k >= 0 && k < std::ptrdiff_t(mono.size()) ? window[std::size_t(i)] * mono[std::size_t(k)] * gain : 0.f;
        }
        fft(room, false);
        for (std::size_t b = 0; b < kBands; ++b) {
            float sum = 0;
            for (int k = edge[b]; k < std::max(edge[b] + 1, edge[b + 1]); ++k) sum += std::norm(room[std::size_t(k)]);
            power[b][f] = sum;
        }
    }
    for (std::size_t b = 0; b < kBands; ++b) {
        // The noise of the place is the floor: below it nothing counts as a change.
        std::vector<float> some;
        for (std::size_t f = 0; f < frames; f += 1 + frames / 20000) some.push_back(power[b][f]);
        std::ranges::sort(some);
        const float floor = 2 * some[some.size() / 5] + 1e-4f * some[some.size() * 95 / 100] + 1.f;
        auto& to = out.change[b];
        for (std::size_t f = 2; f < frames; ++f) to[f] = std::log((power[b][f] + floor) / (power[b][f - 2] + floor));
        double square = 0;
        for (const float v : to) square += double(v) * v;
        const float unit = square > 1e-9 ? float(1 / std::sqrt(square / double(frames))) : 0.f;
        for (float& v : to) v = std::clamp(v * unit, -4.f, 4.f);
    }
    return out;
}

std::optional<SoundMatch> matchSounds(const SoundPrint& first, const SoundPrint& other, bool drift, const std::function<bool(double)>& tell) {
    const std::size_t n = first.change.empty() ? 0 : first.change[0].size(), m = other.change.empty() ? 0 : other.change[0].size();
    if (n < 100 || m < 100) return std::nullopt;
    // Everywhere at once: the bands' correlations, added up.
    const std::size_t size = powerOver(n + m);
    Bins sum(size), x(size), y(size);
    for (std::size_t b = 0; b < kBands; ++b) {
        if (tell && !tell(0.7 * double(b) / kBands)) return std::nullopt;
        std::ranges::fill(x, std::complex<float>{});
        std::ranges::fill(y, std::complex<float>{});
        std::ranges::copy(first.change[b], x.begin());
        std::ranges::copy(other.change[b], y.begin());
        fft(x, false), fft(y, false);
        for (std::size_t i = 0; i < size; ++i) sum[i] += std::conj(x[i]) * y[i];
    }
    fft(sum, true);  // sum[k]: the other lies k frames later in itself than the first does
    const std::ptrdiff_t least = std::ptrdiff_t(std::min<std::size_t>({150, n / 2, m / 2}));
    double best = 0, square = 0;
    std::ptrdiff_t lag = 0;
    std::size_t places = 0;
    for (std::ptrdiff_t k = least - std::ptrdiff_t(n); k <= std::ptrdiff_t(m) - least; ++k) {
        const std::ptrdiff_t together = std::min<std::ptrdiff_t>(std::ptrdiff_t(n), std::ptrdiff_t(m) - k) - std::max<std::ptrdiff_t>(0, -k);
        const double v = sum[std::size_t(k < 0 ? k + std::ptrdiff_t(size) : k)].real() / std::sqrt(double(together));
        square += v * v, ++places;
        if (v > best) best = v, lag = k;
    }
    SoundMatch out;
    out.sure = best / std::sqrt(square / double(std::max<std::size_t>(1, places)) + 1e-12);
    out.offset = -double(lag) * kStep / kSyncRate;
    if (out.sure < kSure) return out;

    // Along the part they share: where each stretch of the first lies in the other.
    const double from = std::max(0.0, out.offset), until = std::min(first.seconds(), out.offset + other.seconds()), shared = until - from;
    constexpr double kStretch = double(1u << 15) / kSyncRate;  // 4 seconds
    const int count = shared < kStretch * 2 ? 1 : std::clamp(int(shared / 15), 5, 60);
    struct Spot { double at, by; };  // second of the other's own time, and what that is in the first's time, less the offset
    std::vector<Spot> spots;
    std::vector<float> all;  // the curves of every stretch as if the clocks were one: for a sound that no single stretch settles
    // From the middle outwards, so what was found so far says where to look.
    std::vector<int> order;
    for (int i = 0; i < count; ++i) order.push_back(i);
    std::ranges::stable_sort(order, {}, [count](int i) { return std::abs(2 * i - count + 1); });
    const double wander = std::min(3.0, 0.15 + shared * 0.0004);  // seconds two clocks may have run apart
    for (std::size_t i = 0; i < order.size(); ++i) {
        if (tell && !tell(0.7 + 0.3 * double(i) / double(order.size()))) return std::nullopt;
        const double at = count == 1 ? from + std::max(0.0, shared - kStretch) / 2 : from + (shared - kStretch) * order[i] / (count - 1);
        const std::ptrdiff_t a = std::llround(at * 100), b = std::llround((at - out.offset) * 100);
        const Near rough = roughly(first, other, a, b, std::llround(std::min(kStretch, shared) * 100), std::llround(wander * 100));
        const auto still = finely(first, other, a * kStep, b * kStep, 0.03);
        all.resize(still.size());
        std::ranges::transform(all, still, all.begin(), std::plus{});
        if (rough.sure < 4.5 && count > 1) continue;
        const std::ptrdiff_t sa = a * kStep, sb = b * kStep + std::llround((count > 1 ? rough.by : 0.0) * kSyncRate);
        const Near fine = topOf(finely(first, other, sa, sb, 0.03));
        if (fine.sure < 5) continue;
        const double t = double(sb) / kSyncRate + fine.by;  // of the other, where the first is at sa
        spots.push_back({t, double(sa) / kSyncRate - t - out.offset});
    }
    if (spots.empty()) {
        if (const Near sum = topOf(all); sum.sure > 5) out.offset -= sum.by;
        return out;
    }
    std::vector<float> by;
    for (const Spot& s : spots) by.push_back(float(s.by));
    double slope = 0;
    if (drift && shared > 60 && spots.size() >= 5) {  // the middle one of all the slopes: a stretch gone wrong does not bend it
        std::vector<float> slopes;
        for (std::size_t i = 0; i < spots.size(); ++i)
            for (std::size_t j = 0; j < i; ++j)
                if (std::fabs(spots[i].at - spots[j].at) > shared / 5) slopes.push_back(float((spots[i].by - spots[j].by) / (spots[i].at - spots[j].at) * 1e6));
        slope = middleOf(slopes) * 1e-6;
        std::vector<float> rest, off;
        for (const Spot& s : spots) rest.push_back(float(s.by - slope * s.at));
        const float mid = middleOf(rest);
        for (const float r : rest) off.push_back(std::fabs(r - mid));
        if (std::fabs(slope) * shared < 0.004 || std::fabs(slope) > 0.005 || middleOf(off) > 0.003f) slope = 0;
        else by = rest;
    }
    out.offset += middleOf(by);
    out.rate = 1 + slope;
    return out;
}

}  // namespace qd::audio
