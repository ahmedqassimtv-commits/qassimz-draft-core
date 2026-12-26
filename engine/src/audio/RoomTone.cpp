#include "qd/audio/RoomTone.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <random>

#include "qd/audio/FilterRun.h"

namespace qd::audio {
namespace {
constexpr std::size_t kSize = 4096, kHop = kSize / 2;
using Bins = std::vector<std::complex<float>>;
}  // namespace

Result<AudioBuffer> roomTone(double from, double to, double seconds, int rate, int channels, const SourceSamples& source, const std::function<bool(double)>& tell) {
    if (!(to > from) || !(seconds > 0) || seconds > 3600 || rate <= 0 || channels <= 0) return makeError("nothing to listen to");
    std::vector<float> window(kSize);  // its square adds up to 1 at every second half
    for (std::size_t i = 0; i < kSize; ++i) window[i] = float(std::sin(std::numbers::pi * (double(i) + 0.5) / double(kSize)));
    const std::int64_t first = std::llround(from * rate), last = std::llround(to * rate);
    const std::size_t ch = std::size_t(channels), half = kSize / 2;

    // How loud each moment is; the room is the quietest of them. Digital silence is no room.
    struct Moment { float level; std::int64_t at; };
    std::vector<Moment> moments;
    const std::int64_t piece = std::int64_t(kHop) * 256;
    for (std::int64_t at = first; at + std::int64_t(kSize) <= last; at += piece) {
        if (tell && !tell(0.6 * double(at - first) / double(last - first))) return makeError("stopped");
        auto got = source(at, std::size_t(std::min(piece + std::int64_t(kHop), last - at)));
        if (!got) return got.error();
        for (std::size_t k = 0; k + kSize <= got.value().frames() && k < std::size_t(piece); k += kHop) {
            double sum = 0;
            for (std::size_t i = k * ch; i < (k + kSize) * ch; ++i) sum += double(got.value().data()[i]) * got.value().data()[i];
            const float level = float(10 * std::log10(sum / double(kSize * ch) + 1e-20));
            if (level > -110) moments.push_back({level, at + std::int64_t(k)});
        }
    }
    if (moments.empty()) return makeError("there is no quiet moment in this sound to take the room from");
    std::ranges::sort(moments, {}, &Moment::level);
    // Those within 6 dB of the quiet ones, so that a breath or a word is never among them.
    const float quiet = moments[moments.size() / 50].level;
    std::size_t kept = 0;
    while (kept < moments.size() && moments[kept].level <= quiet + 6 && kept < std::max<std::size_t>(4, moments.size() / 8) && kept < 400) ++kept;

    // How loud each pitch is in each channel, and how much of it all channels share.
    std::vector<std::vector<double>> power(ch, std::vector<double>(half + 1, 0));
    std::vector<std::vector<std::complex<double>>> cross(ch, std::vector<std::complex<double>>(half + 1));
    std::vector<Bins> bins(ch, Bins(kSize));
    for (std::size_t m = 0; m < kept; ++m) {
        auto got = source(moments[m].at, kSize);
        if (!got) return got.error();
        for (std::size_t c = 0; c < ch; ++c) {
            for (std::size_t i = 0; i < kSize; ++i) bins[c][i] = window[i] * (i < got.value().frames() ? got.value().data()[i * ch + c] : 0.f);
            fft(bins[c], false);
        }
        for (std::size_t c = 0; c < ch; ++c)
            for (std::size_t k = 0; k <= half; ++k) power[c][k] += std::norm(bins[c][k]), cross[c][k] += std::complex<double>(bins[c][k]) * std::conj(std::complex<double>(bins[0][k]));
    }

    AudioBuffer out(std::size_t(std::llround(seconds * rate)), channels);
    std::mt19937 dice(20270101);
    std::normal_distribution<double> some(0, std::numbers::sqrt2 / 2);
    // A window's square is 1/2 on average, and both of them passed over the sound once in each direction.
    std::vector<std::complex<double>> shared(half + 1);
    for (std::int64_t at = -std::int64_t(kHop); at < std::int64_t(out.frames()); at += std::int64_t(kHop)) {
        if (tell && (at / std::int64_t(kHop)) % 64 == 0 && !tell(0.6 + 0.4 * double(std::max<std::int64_t>(0, at)) / double(out.frames()))) return makeError("stopped");
        for (auto& v : shared) v = {some(dice), some(dice)};
        for (std::size_t c = 0; c < ch; ++c) {
            Bins& room = bins[c];
            for (std::size_t k = 0; k <= half; ++k) {
                const double loud = std::sqrt(power[c][k] / double(kept) * 2);  // of a sound with no window over it
                std::complex<double> v = shared[k];
                if (c) {
                    const double both = std::sqrt(power[c][k] * power[0][k]);
                    const std::complex<double> with = both > 0 ? cross[c][k] / both : 0;
                    v = v * with + std::complex<double>(some(dice), some(dice)) * std::sqrt(std::max(0.0, 1 - std::norm(with)));
                }
                room[k] = std::complex<float>(v * loud);
                if (k == 0 || k == half) room[k] = room[k].real() * std::numbers::sqrt2_v<float>;
                if (k && k < half) room[kSize - k] = std::conj(room[k]);
            }
            fft(room, true);
            for (std::size_t i = 0; i < kSize; ++i)
                if (const std::int64_t to2 = at + std::int64_t(i); to2 >= 0 && to2 < std::int64_t(out.frames())) out.data()[std::size_t(to2) * ch + c] += window[i] * room[i].real();
        }
    }
    return out;
}

Result<void> writeWav(const std::string& path, const AudioBuffer& sound, int rate) {
    const std::uint64_t bytes = std::uint64_t(sound.samples().size()) * 4;
    if (bytes > 0xFFFFFF00u - 64) return makeError("the sound is too long for one file");
    std::ofstream out(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary | std::ios::trunc);
    if (!out) return makeError("could not write " + path);
    const auto word = [&out](std::uint32_t v, int size) {
        for (int i = 0; i < size; ++i) out.put(char((v >> (8 * i)) & 0xFF));
    };
    const std::uint32_t ch = std::uint32_t(sound.channels());
    out.write("RIFF", 4), word(std::uint32_t(bytes) + 36, 4), out.write("WAVEfmt ", 8), word(16, 4), word(3, 2), word(ch, 2);
    word(std::uint32_t(rate), 4), word(std::uint32_t(rate) * ch * 4, 4), word(ch * 4, 2), word(32, 2), out.write("data", 4), word(std::uint32_t(bytes), 4);
    out.write(reinterpret_cast<const char*>(sound.data()), std::streamsize(bytes));
    out.flush();
    if (!out) return makeError("could not write " + path);
    return {};
}

}  // namespace qd::audio
