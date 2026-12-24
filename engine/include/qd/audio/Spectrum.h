#pragma once
// Draft Core engine (EffectDraft Suite) - how loud a sound is at every pitch: the graph behind an equalizer or a
// multiband compressor. Header only.
#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

#include "qd/audio/AudioBuffer.h"

namespace qd::audio {

inline constexpr std::size_t kSpectrumFrames = 4096;  // the sound a spectrum is measured over

// `bins` levels in dBFS (a full-scale sine reads 0), evenly spaced by ratio from lowHz to highHz, of the last
// kSpectrumFrames of `sound`.
inline std::vector<float> spectrum(const AudioBuffer& sound, int rate, int bins, double lowHz = 20, double highHz = 20000) {
    constexpr std::size_t n = kSpectrumFrames;
    constexpr double pi = 3.14159265358979323846;
    std::vector<std::complex<double>> a(n);
    const std::size_t have = std::min(n, sound.frames()), from = sound.frames() - have, ch = std::size_t(std::max(1, sound.channels()));
    for (std::size_t i = 0; i < have; ++i) {
        double mono = 0;
        for (std::size_t c = 0; c < ch; ++c) mono += sound.data()[(from + i) * ch + c];
        a[i] = mono / double(ch) * (0.5 - 0.5 * std::cos(2 * pi * double(i) / double(n)));
    }
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> step = std::polar(1.0, -2 * pi / double(len));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<double> w = 1;
            for (std::size_t k = 0; k < len / 2; ++k, w *= step) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
    std::vector<float> out(std::size_t(std::max(0, bins)), -120.0f);
    const double each = double(rate) / double(n), ratio = std::log(highHz / lowHz) / std::max(1, bins);
    for (std::size_t b = 0; b < out.size(); ++b) {
        const double lo = lowHz * std::exp(ratio * double(b)) / each, hi = lowHz * std::exp(ratio * double(b + 1)) / each;
        double top = 0;
        const auto last = std::size_t(std::min(double(n / 2 - 1), std::floor(hi)));
        for (std::size_t k = std::size_t(std::ceil(lo)); k <= last; ++k) top = std::max(top, std::abs(a[k]));
        if (top == 0 && lo < double(n / 2 - 1)) {  // between two of them, low down
            const std::size_t k = std::size_t(lo);
            const double t = lo - double(k);
            top = std::abs(a[k]) * (1 - t) + std::abs(a[k + 1]) * t;
        }
        out[b] = float(std::max(-120.0, 20 * std::log10(top / (double(n) / 4) + 1e-9)));
    }
    return out;
}

}  // namespace qd::audio
