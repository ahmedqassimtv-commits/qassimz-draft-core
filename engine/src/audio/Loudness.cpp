// Draft Core engine (EffectDraft Suite) - BS.1770-4 / EBU R128 loudness meter (see Loudness.h).
#include "qd/audio/Loudness.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace qd::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kNegInf = -std::numeric_limits<double>::infinity();

// True-peak interpolator: 4 phases x 12 taps, windowed sinc (Kaiser beta 8), unity DC gain per phase.
constexpr int kTpPhases = 4, kTpTaps = 12;
const std::vector<double>& tpCoeffs() {
    static const std::vector<double> c = [] {
        auto bessel0 = [](double x) {
            double sum = 1, term = 1;
            for (int k = 1; k < 30; ++k) { term *= (x / (2 * k)) * (x / (2 * k)); sum += term; }
            return sum;
        };
        const int n = kTpPhases * kTpTaps;
        const double beta = 8.0, center = (n - 1) / 2.0;
        std::vector<double> h(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            const double t = (i - center) / kTpPhases;
            const double sinc = t == 0 ? 1.0 : std::sin(kPi * t) / (kPi * t);
            const double r = (i - center) / center;
            const double w = bessel0(beta * std::sqrt(std::max(0.0, 1 - r * r))) / bessel0(beta);
            h[size_t(i)] = sinc * w;
        }
        // Normalise each phase to unity gain.
        for (int p = 0; p < kTpPhases; ++p) {
            double s = 0;
            for (int k = 0; k < kTpTaps; ++k) s += h[size_t(k * kTpPhases + p)];
            for (int k = 0; k < kTpTaps; ++k) h[size_t(k * kTpPhases + p)] /= s;
        }
        return h;
    }();
    return c;
}

} // namespace

double lufsOf(double meanSquare) { return meanSquare > 0 ? -0.691 + 10.0 * std::log10(meanSquare) : kNegInf; }

LoudnessMeter::LoudnessMeter(int sampleRate, int channels, bool surround)
    : m_rate(sampleRate), m_channels(std::max(1, channels)), m_surround(surround && channels == 6) { reset(); }

void LoudnessMeter::reserve(double seconds) {
    const auto blocks = static_cast<std::size_t>(std::max(0.0, seconds) * 10) + 1;
    m_blocks400.reserve(blocks);
    m_blocks3s.reserve(blocks);
}

double LoudnessMeter::meanOfLast(std::size_t count) const {
    double s = 0;
    for (std::size_t i = m_subCount - count; i < m_subCount; ++i) s += m_subs[(m_subAt + i) % m_subs.size()];
    return s / double(count);
}

void LoudnessMeter::reset() {
    // K-weighting (BS.1770-4) designed for any rate from its analogue prototype (matches the 48 kHz
    // coefficients in the standard to ~1e-9).
    const double fs = m_rate;
    Biquad shelf, hp;
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan(kPi * f0 / fs);
        const double Vh = std::pow(10.0, G / 20.0), Vb = std::pow(Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelf.b1 = 2.0 * (K * K - Vh) / a0;
        shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0;
        shelf.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan(kPi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        hp.b0 = 1.0;
        hp.b1 = -2.0;
        hp.b2 = 1.0;
        hp.a1 = 2.0 * (K * K - 1.0) / a0;
        hp.a2 = (1.0 - K / Q + K * K) / a0;
    }
    m_shelf.assign(size_t(m_channels), shelf);
    m_highpass.assign(size_t(m_channels), hp);
    m_weight.assign(size_t(m_channels), 1.0);
    if (m_surround) { m_weight[3] = 0.0; m_weight[4] = m_weight[5] = 1.41; } // 5.1: LFE out, surrounds +1.5 dB
    m_subLen = std::max(1, m_rate / 10);
    m_subFill = 0;
    m_subSum = 0;
    m_subCount = m_subAt = 0;
    m_blocks400.clear();
    m_blocks3s.clear();
    m_samples = 0;
    m_maxMomentary = m_maxShortTerm = -1e300;
    m_tpHist.assign(size_t(m_channels), std::vector<float>(kTpTaps, 0.0f));
    m_tpPos.assign(size_t(m_channels), 0);
    m_truePeak = m_samplePeak = 0;
}

double LoudnessMeter::truePeakOf(int ch, float x) {
    auto& hist = m_tpHist[size_t(ch)];
    int& pos = m_tpPos[size_t(ch)];
    hist[size_t(pos)] = x;
    pos = (pos + 1) % kTpTaps;
    const auto& h = tpCoeffs();
    double peak = 0;
    for (int p = 0; p < kTpPhases; ++p) {
        double acc = 0;
        for (int k = 0; k < kTpTaps; ++k) acc += h[size_t(k * kTpPhases + p)] * hist[size_t((pos + kTpTaps - 1 - k) % kTpTaps)];
        peak = std::max(peak, std::abs(acc));
    }
    return peak;
}

void LoudnessMeter::add(const float* d, std::size_t n, int channels) {
    const int ch = std::min(m_channels, channels);
    for (size_t i = 0; i < n; ++i) {
        double e = 0;
        for (int c = 0; c < ch; ++c) {
            const float x = d[i * size_t(channels) + size_t(c)];
            m_samplePeak = std::max(m_samplePeak, double(std::fabs(x)));
            m_truePeak = std::max(m_truePeak, truePeakOf(c, x));
            const double k = m_highpass[size_t(c)].run(m_shelf[size_t(c)].run(x));
            e += m_weight[size_t(c)] * k * k;
        }
        m_subSum += e;
        ++m_samples;
        if (++m_subFill == m_subLen) closeSubBlock();
    }
}

void LoudnessMeter::closeSubBlock() {
    if (m_subCount < m_subs.size()) m_subs[(m_subAt + m_subCount++) % m_subs.size()] = m_subSum / m_subLen;
    else m_subs[m_subAt] = m_subSum / m_subLen, m_subAt = (m_subAt + 1) % m_subs.size();
    m_subSum = 0;
    m_subFill = 0;
    if (m_subCount >= 4) {
        const double ms = meanOfLast(4);
        m_blocks400.push_back(ms);
        m_maxMomentary = std::max(m_maxMomentary, lufsOf(ms));
    }
    if (m_subCount >= 30) {
        const double ms = meanOfLast(30);
        m_blocks3s.push_back(ms);
        m_maxShortTerm = std::max(m_maxShortTerm, lufsOf(ms));
    }
}

double LoudnessMeter::momentary() const { return m_subCount < 4 ? kNegInf : lufsOf(meanOfLast(4)); }
double LoudnessMeter::shortTerm() const { return m_subCount < 30 ? kNegInf : lufsOf(meanOfLast(30)); }

double LoudnessMeter::integrated() const {
    // Absolute gate -70 LUFS, then relative gate 10 LU below the loudness of what passed.
    const double absGate = std::pow(10.0, (-70.0 + 0.691) / 10.0);
    double sum = 0;
    size_t n = 0;
    for (double ms : m_blocks400) if (ms > absGate) { sum += ms; ++n; }
    if (n == 0) return kNegInf;
    const double relGate = (sum / double(n)) * std::pow(10.0, -10.0 / 10.0);
    sum = 0;
    n = 0;
    for (double ms : m_blocks400) if (ms > absGate && ms > relGate) { sum += ms; ++n; }
    return n ? lufsOf(sum / double(n)) : kNegInf;
}

double LoudnessMeter::loudnessRange() const {
    const double absGate = std::pow(10.0, (-70.0 + 0.691) / 10.0);
    double sum = 0;
    size_t n = 0;
    for (double ms : m_blocks3s) if (ms > absGate) { sum += ms; ++n; }
    if (n == 0) return 0;
    const double relGate = (sum / double(n)) * std::pow(10.0, -20.0 / 10.0);
    std::vector<double> l;
    for (double ms : m_blocks3s) if (ms > absGate && ms > relGate) l.push_back(lufsOf(ms));
    if (l.size() < 2) return 0;
    std::sort(l.begin(), l.end());
    auto pct = [&](double p) {
        const double idx = p * double(l.size() - 1);
        const size_t lo = static_cast<size_t>(std::floor(idx)), hi = std::min(l.size() - 1, lo + 1);
        return l[lo] + (l[hi] - l[lo]) * (idx - double(lo));
    };
    return pct(0.95) - pct(0.10);
}

double LoudnessMeter::truePeakDb() const { return m_truePeak > 0 ? 20.0 * std::log10(m_truePeak) : kNegInf; }
double LoudnessMeter::samplePeakDb() const { return m_samplePeak > 0 ? 20.0 * std::log10(m_samplePeak) : kNegInf; }

} // namespace qd::audio
