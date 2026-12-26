#include "qd/audio/Repair.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

#include "qd/audio/FilterRun.h"

namespace qd::audio {
namespace {
using Bins = std::vector<std::complex<float>>;

std::vector<float> sineWindow(std::size_t size) {  // twice over (in and out), four to a window, it adds up to 2
    std::vector<float> w(size);
    for (std::size_t i = 0; i < size; ++i) w[i] = float(std::sin(std::numbers::pi * (double(i) + 0.5) / double(size)));
    return w;
}
std::size_t windowFor(int rate, double seconds) {  // short for a click, long for a tone
    std::size_t size = 256;
    while (size < 2048 && double(size) * 2 < seconds * rate) size *= 2;
    return size * (rate > 60000 ? 2 : 1);
}
}  // namespace

Result<RepairPatch> repairPatch(const RepairSpot& spot, int rate, int channels, const SourceSamples& source) {
    const double seconds = spot.to - spot.from;
    if (!(seconds > 0) || seconds > kLongestRepair || !(spot.high > spot.low) || rate <= 0 || channels <= 0) return makeError("this part of the sound cannot be repaired");
    const std::size_t size = windowFor(rate, seconds), hop = size / 4;
    const auto window = sineWindow(size);
    const std::int64_t from = std::llround(spot.from * rate), until = std::llround(spot.to * rate);
    const std::int64_t beside = std::int64_t(size) * 3;  // what the place sounds like without it
    RepairPatch out;
    out.first = from - std::int64_t(size);
    const std::size_t length = std::size_t(until - from) + 2 * size;
    auto got = source(from - beside - std::int64_t(size), std::size_t(until - from + 2 * (beside + std::int64_t(size))));
    if (!got) return got.error();
    const AudioBuffer& sound = got.value();
    out.add = AudioBuffer(length, channels);
    const std::int64_t base = from - beside - std::int64_t(size);
    const std::size_t half = size / 2, lowest = std::size_t(std::clamp<std::int64_t>(std::llround(spot.low * double(size) / rate), 1, std::int64_t(half))),
                      highest = std::size_t(std::clamp<std::int64_t>(std::llround(spot.high * double(size) / rate), std::int64_t(lowest), std::int64_t(half)));
    Bins room(size);
    const auto take = [&](std::int64_t at, int c) {
        for (std::size_t i = 0; i < size; ++i) {
            const std::int64_t k = at - base + std::int64_t(i);
            room[i] = k >= 0 && k < std::int64_t(sound.frames()) ? window[i] * sound.data()[std::size_t(k) * std::size_t(channels) + std::size_t(c)] : 0.f;
        }
        fft(room, false);
    };
    for (int c = 0; c < channels; ++c) {
        // How loud each pitch is before and after, away from the spot by a window.
        std::vector<double> before(half + 1, 0), after(half + 1, 0);
        int counted[2] = {0, 0};
        const auto listen = [&](std::int64_t first, std::int64_t last, std::vector<double>& to, int& n) {
            for (std::int64_t at = first; at <= last; at += std::int64_t(hop)) {
                if (at < base || at + std::int64_t(size) > base + std::int64_t(sound.frames())) continue;
                take(at, c);
                for (std::size_t k = lowest; k <= highest; ++k) to[k] += std::log(std::norm(room[k]) + 1e-12);
                ++n;
            }
        };
        listen(from - beside, from - std::int64_t(size), before, counted[0]);
        listen(until, until + beside - std::int64_t(size), after, counted[1]);
        for (std::size_t k = lowest; k <= highest; ++k) {
            const double a = counted[0] ? before[k] / counted[0] : 0, z = counted[1] ? after[k] / counted[1] : 0;
            before[k] = counted[0] ? a : z, after[k] = counted[1] ? z : a;
        }
        if (!counted[0] && !counted[1]) continue;
        for (std::int64_t at = from - std::int64_t(size) + std::int64_t(hop); at < until; at += std::int64_t(hop)) {
            take(at, c);
            const double middle = double(at + std::int64_t(half)), along = std::clamp((middle - double(from)) / double(until - from), 0.0, 1.0);
            // How much of this window lies in the spot: its edges come in and go out softly.
            const double inside = std::clamp((std::min(double(until), double(at) + double(size)) - std::max(double(from), double(at))) / std::min(double(size), double(until - from)), 0.0, 1.0);
            for (std::size_t k = 0; k <= half; ++k) {
                if (k < lowest || k > highest) {
                    room[k] = 0;
                } else {
                    const double level = std::exp(0.5 * (before[k] + (after[k] - before[k]) * along)), now = std::abs(room[k]);
                    room[k] *= float(now > level && now > 0 ? (level / now - 1) * inside * double(spot.amount) : 0.0);  // only what stands over the rest
                }
                if (k && k < half) room[size - k] = std::conj(room[k]);
            }
            fft(room, true);
            for (std::size_t i = 0; i < size; ++i)
                if (const std::int64_t k = at - out.first + std::int64_t(i); k >= 0 && k < std::int64_t(length)) out.add.data()[std::size_t(k) * std::size_t(channels) + std::size_t(c)] += 0.5f * window[i] * room[i].real();
        }
    }
    return out;
}

Json repairsJson(const std::vector<RepairSpot>& spots) {
    Json all = Json::array();
    for (const auto& r : spots) {
        Json one = Json::array();
        for (const double v : {r.from, r.to, r.low, r.high, double(r.amount)}) one.push(v);
        all.push(std::move(one));
    }
    return all;
}

std::vector<RepairSpot> readRepairs(const Json& list) {
    std::vector<RepairSpot> out;
    if (!list.isArray()) return out;
    for (const Json& one : list.asArray()) {
        if (out.size() == 2000) break;
        if (!one.isArray() || one.size() != 5) continue;
        const auto& v = one.asArray();
        const RepairSpot r{v[0].asNumber(), v[1].asNumber(), v[2].asNumber(), v[3].asNumber(), std::clamp(float(v[4].asNumber()), 0.f, 1.f)};
        if (r.from >= 0 && r.to > r.from && r.to - r.from <= kLongestRepair && r.to < 1e6 && r.low >= 0 && r.high > r.low && r.high < 1e6) out.push_back(r);
    }
    return out;
}

void addPatch(AudioBuffer& sound, int64_t first, const RepairPatch& patch) {
    const int64_t channels = sound.channels(), a = std::max(first, patch.first), z = std::min(first + int64_t(sound.frames()), patch.first + int64_t(patch.add.frames()));
    if (patch.add.channels() != sound.channels()) return;
    for (int64_t i = a * channels; i < z * channels; ++i) sound.data()[i - first * channels] += patch.add.data()[i - patch.first * channels];
}

double pitchAt(double up) { return kLowest * std::pow(kHighest / kLowest, up); }
double upOf(double hz) { return std::log(std::max(hz, 1.0) / kLowest) / std::log(kHighest / kLowest); }

Result<std::vector<std::uint8_t>> spectrogram(double from, double to, int wide, int high, int rate, const SourceSamples& mono, const std::function<bool()>& stop) {
    if (!(to > from) || wide < 1 || high < 1 || wide > 8192 || high > 4096) return makeError("nothing to show");
    const double each = (to - from) / wide;
    std::size_t size = 512;
    while (size < 4096 && double(size) < each * rate * 2) size *= 2;
    size = std::max<std::size_t>(size, 1024);
    const auto window = sineWindow(size);
    std::vector<std::uint8_t> out(std::size_t(wide) * std::size_t(high), 0);
    Bins room(size);
    std::vector<float> level(size / 2 + 1);
    // Read in long pieces; a column looks at one window in its middle.
    constexpr int kColumns = 64;
    for (int x0 = 0; x0 < wide; x0 += kColumns) {
        if (stop && stop()) return makeError("stopped");
        const int x1 = std::min(wide, x0 + kColumns);
        const std::int64_t a = std::llround((from + (x0 + 0.5) * each) * rate) - std::int64_t(size / 2), z = std::llround((from + (x1 - 0.5) * each) * rate) + std::int64_t(size / 2);
        const bool apart = double(z - a) > double(size) * kColumns * 4;  // zoomed far out: only what is looked at is read
        AudioBuffer all;
        if (!apart) {
            auto got = mono(a, std::size_t(z - a) + 1);
            if (!got) return got.error();
            all = std::move(got.value());
        }
        for (int x = x0; x < x1; ++x) {
            const std::int64_t at = std::llround((from + (x + 0.5) * each) * rate) - std::int64_t(size / 2);
            if (apart) {
                auto got = mono(at, size);
                if (!got) return got.error();
                all = std::move(got.value());
            }
            const std::int64_t shift = apart ? 0 : at - a;
            for (std::size_t i = 0; i < size; ++i) room[i] = std::size_t(shift) + i < all.frames() ? window[i] * all.data()[(std::size_t(shift) + i) * std::size_t(all.channels())] : 0.f;
            fft(room, false);
            for (std::size_t k = 0; k <= size / 2; ++k) level[k] = std::abs(room[k]) * 3.14159f / float(size);
            for (int y = 0; y < high; ++y) {
                const double bottom = pitchAt(double(high - 1 - y) / high) * double(size) / rate, top = pitchAt(double(high - y) / high) * double(size) / rate;
                float most = 0;
                if (bottom < double(size) / 2) {
                    const std::size_t k = std::size_t(bottom);
                    most = level[k] + (level[std::min(size / 2, k + 1)] - level[k]) * float(bottom - double(k));
                    for (std::size_t i = k + 1; double(i) < top && i <= size / 2; ++i) most = std::max(most, level[i]);
                }
                out[std::size_t(y) * std::size_t(wide) + std::size_t(x)] = std::uint8_t(std::clamp((20 * std::log10(most + 1e-9f) + 110) * 2.55f, 0.f, 255.f));
            }
        }
    }
    return out;
}

}  // namespace qd::audio
