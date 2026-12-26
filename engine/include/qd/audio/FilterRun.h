#pragma once
// Draft Core engine (EffectDraft Suite) - sound through a chain of sections, and through an impulse of any length without
// a delay. Header only.
#include <vector>

#include "qd/audio/AudioBuffer.h"
#include "qd/audio/FilterDesign.h"

namespace qd::audio {

class SectionRun {
public:
    void reset(int channels) { m_channels = std::max(1, channels), m_state.assign(m_sections.size() * std::size_t(m_channels), {}); }
    void set(Sections s) {
        if (s.size() != m_sections.size()) m_state.assign(s.size() * std::size_t(m_channels), {});  // another chain: it starts from silence
        m_sections = std::move(s);
    }
    void run(AudioBuffer& b) {
        const std::size_t ch = std::size_t(b.channels());
        if (int(ch) != m_channels) reset(int(ch));
        float* d = b.data();
        for (std::size_t k = 0; k < m_sections.size(); ++k) {
            const Section s = m_sections[k];
            for (std::size_t c = 0; c < ch; ++c) {
                auto [z1, z2] = m_state[k * ch + c];
                for (std::size_t i = c, n = b.frames() * ch; i < n; i += ch) {
                    const double x = d[i], y = s.b0 * x + z1;
                    z1 = s.b1 * x - s.a1 * y + z2;
                    z2 = s.b2 * x - s.a2 * y;
                    d[i] = float(y);
                }
                m_state[k * ch + c] = {std::fabs(z1) < 1e-20 ? 0 : z1, std::fabs(z2) < 1e-20 ? 0 : z2};
            }
        }
    }

private:
    Sections m_sections;
    int m_channels = 1;
    std::vector<std::pair<double, double>> m_state;
};

// In place; its size a power of two. `back` divides by the size.
inline void fft(std::vector<std::complex<float>>& a, bool back) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    thread_local std::vector<std::complex<float>> turn;
    if (turn.size() != n / 2) {
        turn.resize(n / 2);
        for (std::size_t k = 0; k < n / 2; ++k) turn[k] = std::polar(1.0f, float(-2 * kFilterPi * double(k) / double(n)));
    }
    for (std::size_t len = 2; len <= n; len <<= 1)
        for (std::size_t i = 0, each = n / len; i < n; i += len)
            for (std::size_t k = 0; k < len / 2; ++k) {
                const std::complex<float> w = back ? std::conj(turn[k * each]) : turn[k * each], q = a[i + k + len / 2];
                const std::complex<float> v{q.real() * w.real() - q.imag() * w.imag(), q.real() * w.imag() + q.imag() * w.real()}, u = a[i + k];
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
    if (back)
        for (auto& x : a) x /= float(n);
}

// Convolution with nothing between what goes in and what comes out: the first kPart samples of the impulse are summed
// directly, and the rest, which is owed only from the next part on, in the spectrum.
class Convolver {
public:
    static constexpr std::size_t kPart = 256;
    void set(const std::vector<float>& impulse) {
        m_head.assign(impulse.begin(), impulse.begin() + std::ptrdiff_t(std::min(kPart, impulse.size())));
        m_head.resize(kPart, 0.f);
        const std::size_t parts = impulse.size() > kPart ? (impulse.size() - 1) / kPart : 0;
        m_tail.assign(parts, Spectrum(2 * kPart));
        for (std::size_t p = 0; p < parts; ++p) {
            for (std::size_t i = 0; i < kPart && (p + 1) * kPart + i < impulse.size(); ++i) m_tail[p][i] = impulse[(p + 1) * kPart + i];
            fft(m_tail[p], false);
        }
        if (m_past.size() != parts) m_past.assign(parts, Spectrum(2 * kPart)), m_at = 0;
    }
    void reset() {
        for (auto& p : m_past) std::ranges::fill(p, std::complex<float>());
        m_in.fill(0), m_owed.fill(0), m_fill = 0, m_at = 0;
    }
    bool empty() const { return m_head.empty(); }
    void run(float* d, std::size_t frames, std::size_t stride) {
        if (empty()) return;
        for (std::size_t i = 0; i < frames; ++i) {
            const std::size_t now = kPart + m_fill;  // m_in: the part before this one, and this one
            m_in[now] = d[i * stride];
            float y = m_owed[m_fill];
            for (std::size_t k = 0; k < kPart; ++k) y += m_head[k] * m_in[now - k];
            d[i * stride] = y;
            if (++m_fill == kPart) next();
        }
    }

private:
    using Spectrum = std::vector<std::complex<float>>;
    void next() {
        m_fill = 0;
        if (!m_past.empty()) {
            m_at = (m_at + m_past.size() - 1) % m_past.size();
            for (std::size_t i = 0; i < 2 * kPart; ++i) m_past[m_at][i] = m_in[i];
            fft(m_past[m_at], false);
            Spectrum sum(2 * kPart);
            for (std::size_t p = 0; p < m_tail.size(); ++p) {
                const Spectrum &x = m_past[(m_at + p) % m_past.size()], &h = m_tail[p];
                for (std::size_t i = 0; i <= kPart; ++i)
                    sum[i] += std::complex<float>{x[i].real() * h[i].real() - x[i].imag() * h[i].imag(), x[i].real() * h[i].imag() + x[i].imag() * h[i].real()};
            }
            for (std::size_t i = kPart + 1; i < 2 * kPart; ++i) sum[i] = std::conj(sum[2 * kPart - i]);
            fft(sum, true);
            for (std::size_t i = 0; i < kPart; ++i) m_owed[i] = sum[kPart + i].real();
        }
        std::copy_n(m_in.begin() + kPart, kPart, m_in.begin());
    }
    std::vector<float> m_head;
    std::vector<Spectrum> m_tail, m_past;
    std::array<float, 2 * kPart> m_in{};
    std::array<float, kPart> m_owed{};
    std::size_t m_fill = 0, m_at = 0;
};

// The shortest impulse with these levels at n/2+1 even steps from 0 Hz to half the rate: all of it as early as it can be.
inline std::vector<float> minimumPhase(const std::vector<float>& level) {
    const std::size_t n = (level.size() - 1) * 2;
    std::vector<std::complex<float>> a(n);
    for (std::size_t i = 0; i < level.size(); ++i) {
        a[i] = std::log(std::max(1e-6f, level[i]));
        if (i && i < n / 2) a[n - i] = a[i];
    }
    fft(a, true);
    for (std::size_t i = 1; i < n / 2; ++i) a[i] *= 2.f, a[n - i] = 0;
    fft(a, false);
    for (auto& x : a) x = std::exp(x);
    fft(a, true);
    std::vector<float> out(n / 2);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = a[i].real() * (i < out.size() * 3 / 4 ? 1.f : float(0.5 + 0.5 * std::cos(kFilterPi * (double(i) - double(out.size()) * 0.75) / (double(out.size()) * 0.25))));
    return out;
}

}  // namespace qd::audio
