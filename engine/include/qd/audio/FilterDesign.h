#pragma once
// Draft Core engine (EffectDraft Suite) - the filters behind the equalizers, as numbers: what an effect runs and what its
// window draws come from the same sections, so the line on the graph is the sound. Header only.
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

namespace qd::audio {

inline constexpr double kFilterPi = 3.14159265358979323846;

// Two poles and two zeros.
struct Section {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::complex<double> at(double hz, double rate) const {
        const std::complex<double> z = std::polar(1.0, -2 * kFilterPi * hz / rate), z2 = z * z;
        return (b0 + b1 * z + b2 * z2) / (1.0 + a1 * z + a2 * z2);
    }
};
using Sections = std::vector<Section>;

inline double gainDb(const Sections& all, double hz, double rate) {
    std::complex<double> h = 1;
    for (const Section& s : all) h *= s.at(hz, rate);
    return 20 * std::log10(std::abs(h) + 1e-12);
}

enum class Shape { Peak, LowShelf, HighShelf, LowPass, HighPass, BandPass, Notch };

// One band (RBJ cookbook).
inline Section band(Shape shape, double hz, double q, double gain, double rate) {
    hz = std::clamp(hz, 5.0, rate * 0.49);
    q = std::max(0.01, q);
    const double A = std::pow(10.0, gain / 40), w = 2 * kFilterPi * hz / rate, cs = std::cos(w), alpha = std::sin(w) / (2 * q), s = 2 * std::sqrt(A) * alpha;
    double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
    switch (shape) {
    case Shape::Peak: b0 = 1 + alpha * A, b1 = -2 * cs, b2 = 1 - alpha * A, a0 = 1 + alpha / A, a1 = -2 * cs, a2 = 1 - alpha / A; break;
    case Shape::LowShelf:
        b0 = A * ((A + 1) - (A - 1) * cs + s), b1 = 2 * A * ((A - 1) - (A + 1) * cs), b2 = A * ((A + 1) - (A - 1) * cs - s);
        a0 = (A + 1) + (A - 1) * cs + s, a1 = -2 * ((A - 1) + (A + 1) * cs), a2 = (A + 1) + (A - 1) * cs - s;
        break;
    case Shape::HighShelf:
        b0 = A * ((A + 1) + (A - 1) * cs + s), b1 = -2 * A * ((A - 1) + (A + 1) * cs), b2 = A * ((A + 1) + (A - 1) * cs - s);
        a0 = (A + 1) - (A - 1) * cs + s, a1 = 2 * ((A - 1) - (A + 1) * cs), a2 = (A + 1) - (A - 1) * cs - s;
        break;
    case Shape::LowPass: b0 = b2 = (1 - cs) / 2, b1 = 1 - cs, a0 = 1 + alpha, a1 = -2 * cs, a2 = 1 - alpha; break;
    case Shape::HighPass: b0 = b2 = (1 + cs) / 2, b1 = -(1 + cs), a0 = 1 + alpha, a1 = -2 * cs, a2 = 1 - alpha; break;
    case Shape::BandPass: b0 = alpha, b2 = -alpha, a0 = 1 + alpha, a1 = -2 * cs, a2 = 1 - alpha; break;
    case Shape::Notch: b0 = b2 = 1, b1 = -2 * cs, a0 = 1 + alpha, a1 = -2 * cs, a2 = 1 - alpha; break;
    }
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

// The steep end of an equalizer: `poles` 2, 4, 6 or 8, flat until the cut.
inline void cut(Sections& out, bool low, double hz, int poles, double rate) {
    const int n = std::clamp(poles / 2, 1, 4);
    for (int k = 0; k < n; ++k) out.push_back(band(low ? Shape::HighPass : Shape::LowPass, hz, 1 / (2 * std::cos(kFilterPi * (2 * k + 1) / (4.0 * n))), 0, rate));
}

// ---------------------------------------------------------------- the classic families
enum class Family { Bessel, Butterworth, Chebyshev, Chebyshev2 };
enum class Pass { Low, High, Band, Stop };

namespace design {
using C = std::complex<double>;
struct Zpk { std::vector<C> z, p; };

// The low-pass of each family with its edge at 1 rad/s.
inline Zpk prototype(Family family, int n, double ripple, double attenuation) {
    Zpk f;
    const auto pole = [n](int k) { return kFilterPi * (2 * k + n + 1) / (2.0 * n); };
    if (family == Family::Butterworth) {
        for (int k = 0; k < n; ++k) f.p.push_back(std::polar(1.0, pole(k)));
    } else if (family == Family::Chebyshev) {
        const double mu = std::asinh(1 / std::sqrt(std::pow(10, std::max(0.01, ripple) / 10) - 1)) / n;
        for (int k = 0; k < n; ++k) f.p.push_back({std::sinh(mu) * std::cos(pole(k)), std::cosh(mu) * std::sin(pole(k))});
    } else if (family == Family::Chebyshev2) {
        const double mu = std::asinh(std::sqrt(std::pow(10, std::max(3.1, attenuation) / 10) - 1)) / n;
        // its own edge is where the stop begins; moved so that it is 3 dB down at 1 as the others are
        const double edge = std::cosh(std::acosh(std::sqrt(std::pow(10, std::max(3.1, attenuation) / 10) - 1)) / n);
        for (int k = 0; k < n; ++k) {
            f.p.push_back(edge / C{std::sinh(mu) * std::cos(pole(k)), std::cosh(mu) * std::sin(pole(k))});
            if (const double c = std::sin(pole(k)); std::fabs(c) > 1e-9) f.z.push_back(C{0, edge / c});
        }
    } else {
        // Roots of the reverse Bessel polynomial, all at once (Durand-Kerner), then scaled to 3 dB at 1.
        std::vector<double> a(std::size_t(n) + 1);
        for (int k = 0; k <= n; ++k) a[std::size_t(k)] = std::exp(std::lgamma(2.0 * n - k + 1) - std::lgamma(k + 1.0) - std::lgamma(double(n - k) + 1) - (n - k) * std::log(2.0));
        const auto value = [&](C s) {
            C y = 0;
            for (int k = n; k >= 0; --k) y = y * s + a[std::size_t(k)];
            return y;
        };
        const double size = std::pow(a[0], 1.0 / n);
        for (int k = 0; k < n; ++k) f.p.push_back(std::polar(size, 0.4 + 2 * kFilterPi * k / n));
        for (int turn = 0; turn < 200; ++turn)
            for (int i = 0; i < n; ++i) {
                C under = 1;
                for (int j = 0; j < n; ++j)
                    if (j != i) under *= f.p[std::size_t(i)] - f.p[std::size_t(j)];
                f.p[std::size_t(i)] -= value(f.p[std::size_t(i)]) / under;
            }
        double lo = 0.01, hi = 100;
        for (int turn = 0; turn < 80; ++turn) {
            const double mid = std::sqrt(lo * hi);
            (std::abs(a[0] / value({0, mid})) > std::sqrt(0.5) ? lo : hi) = mid;
        }
        for (C& p : f.p) p = {std::min(-1e-9, p.real() / lo), std::fabs(p.imag()) < 1e-7 * size ? 0.0 : p.imag() / lo};
    }
    for (C& p : f.p)
        if (std::fabs(p.imag()) < 1e-9) p = p.real();
    return f;
}
}  // namespace design

// A filter of `order` as sections, 3 dB down at its edges (Chebyshev: down by its ripple). `high` is the second edge of a
// band. Its level in the middle of what passes is 1.
inline Sections classic(Family family, Pass pass, int order, double low, double high, double ripple, double attenuation, double rate) {
    using design::C;
    order = std::clamp(order, 1, 10);
    const double most = rate * 0.49;
    low = std::clamp(low, 1.0, most * 0.98);
    high = std::clamp(high, low * 1.01, most);
    const auto warp = [rate](double hz) { return 2 * rate * std::tan(kFilterPi * hz / rate); };
    design::Zpk f = design::prototype(family, order, ripple, attenuation);
    const std::size_t atInfinity = f.p.size() - f.z.size();
    const double w1 = warp(low), w2 = warp(high), wide = w2 - w1, mid2 = w1 * w2;
    std::vector<C> z, p;
    const auto two = [mid2](std::vector<C>& into, C at) {  // one place becomes two, one at each side of the middle
        const C half = at / 2.0, root = std::sqrt(half * half - mid2);
        into.push_back(half + root);
        into.push_back(half - root);
    };
    if (pass == Pass::Low) {
        for (C a : f.z) z.push_back(a * w1);
        for (C a : f.p) p.push_back(a * w1);
    } else if (pass == Pass::High) {
        for (C a : f.z) z.push_back(w1 / a);
        for (C a : f.p) p.push_back(w1 / a);
        z.insert(z.end(), atInfinity, C(0));
    } else if (pass == Pass::Band) {
        for (C a : f.z) two(z, a * wide);
        for (C a : f.p) two(p, a * wide);
        z.insert(z.end(), atInfinity, C(0));
    } else {
        for (C a : f.z) two(z, wide / a);
        for (C a : f.p) two(p, wide / a);
        for (std::size_t i = 0; i < atInfinity; ++i) z.push_back({0, std::sqrt(mid2)}), z.push_back({0, -std::sqrt(mid2)});
    }
    const auto toZ = [rate](C s) { return (2 * rate + s) / (2 * rate - s); };
    for (C& a : z) a = toZ(a);
    for (C& a : p) a = toZ(a);
    z.resize(p.size(), C(-1));
    // Pairs that are each other's mirror; what is left lies on the real line and is paired as it comes.
    const auto pairs = [](std::vector<C> v) {
        std::vector<std::pair<C, C>> out;
        std::vector<C> real;
        for (const C& a : v) {
            if (std::fabs(a.imag()) < 1e-10) real.push_back(a.real());
            else if (a.imag() > 0) out.emplace_back(a, std::conj(a));
        }
        std::ranges::sort(real, {}, [](const C& a) { return a.real(); });
        for (std::size_t i = 0; i < real.size(); i += 2) out.emplace_back(real[i], i + 1 < real.size() ? real[i + 1] : C(0));
        return out;
    };
    auto pp = pairs(p), zz = pairs(z);
    std::ranges::sort(pp, {}, [](const auto& a) { return -std::abs(a.first); });  // the sharpest first, with the zeros nearest to it
    const double middle = pass == Pass::Low || pass == Pass::Stop ? 0 : pass == Pass::High ? rate / 2 : rate / kFilterPi * std::atan(std::sqrt(mid2) / (2 * rate));
    Sections out;
    for (const auto& [a, b] : pp) {
        std::pair<C, C> q{0, 0};
        if (!zz.empty()) {
            const auto near = std::ranges::min_element(zz, {}, [&a](const auto& c) { return std::abs(c.first - a); });
            q = *near;
            zz.erase(near);
        }
        Section s{1, -(q.first + q.second).real(), (q.first * q.second).real(), -(a + b).real(), (a * b).real()};
        const double level = std::abs(s.at(middle, rate));
        const double k = level > 1e-12 ? 1 / level : 1;
        s.b0 *= k, s.b1 *= k, s.b2 *= k;
        out.push_back(s);
    }
    if (family == Family::Chebyshev && order % 2 == 0) {  // an even one starts at the bottom of its ripple
        const double k = std::pow(10, -std::max(0.01, ripple) / 20);
        out.front().b0 *= k, out.front().b1 *= k, out.front().b2 *= k;
    }
    return out;
}

// ---------------------------------------------------------------- a line drawn over the pitches
struct CurvePoint { float hz = 0, db = 0; };

// The level of a drawn line at `hz`: straight between its points along the ratio of the pitches, or bent through them.
inline float drawnDb(const std::vector<CurvePoint>& p, float hz, bool smooth) {
    if (p.empty()) return 0;
    if (hz <= p.front().hz) return p.front().db;
    if (hz >= p.back().hz) return p.back().db;
    const auto after = std::ranges::upper_bound(p, hz, {}, &CurvePoint::hz);
    const std::size_t i = std::size_t(after - p.begin()) - 1;
    const auto x = [&](std::size_t k) { return std::log(std::max(1.f, p[k].hz)); };
    const float wide = x(i + 1) - x(i), t = wide > 1e-6f ? (std::log(hz) - x(i)) / wide : 1.f;
    if (!smooth) return p[i].db + (p[i + 1].db - p[i].db) * t;
    // Hermite with slopes that never pass the points above or below them
    const auto slope = [&](std::size_t k) {
        if (k == 0 || k + 1 >= p.size()) return 0.f;
        const float a = (p[k].db - p[k - 1].db) / std::max(1e-6f, x(k) - x(k - 1)), b = (p[k + 1].db - p[k].db) / std::max(1e-6f, x(k + 1) - x(k));
        return a * b <= 0 ? 0.f : 2 * a * b / (a + b);
    };
    const float t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * p[i].db + (t3 - 2 * t2 + t) * wide * slope(i) + (-2 * t3 + 3 * t2) * p[i + 1].db + (t3 - t2) * wide * slope(i + 1);
}

// ---------------------------------------------------------------- which sections an effect runs, by its settings
// Get: float(std::string key).
template <typename Get>
Sections parametricSections(const Get& get, double rate) {
    Sections out;
    if (get("hp_on") > 0.5f) cut(out, true, get("hpFreq"), int(std::lround(get("hpSlope"))) * 2, rate);
    if (get("low_on") > 0.5f) out.push_back(band(Shape::LowShelf, get("lowFreq"), 0.707, get("lowGain"), rate));
    for (int i = 1; i <= 5; ++i) {
        const std::string n = "p" + std::to_string(i);
        if (get(n + "_on") > 0.5f) out.push_back(band(Shape::Peak, get(n + "Freq"), get(n + "Q"), get(n + "Gain"), rate));
    }
    if (get("high_on") > 0.5f) out.push_back(band(Shape::HighShelf, get("highFreq"), 0.707, get("highGain"), rate));
    if (get("lp_on") > 0.5f) cut(out, false, get("lpFreq"), int(std::lround(get("lpSlope"))) * 2, rate);
    return out;
}

template <typename Get>
Sections scientificSections(const Get& get, double rate) {
    return classic(Family(std::clamp(int(std::lround(get("family"))), 0, 3)), Pass(std::clamp(int(std::lround(get("mode"))), 0, 3)), int(std::lround(get("order"))), get("cutoff"),
                   get("highCutoff"), get("ripple"), get("attenuation"), rate);
}

inline constexpr int kNotches = 6;
template <typename Get>
Sections notchSections(const Get& get, double rate) {
    Sections out;
    static constexpr double kQ[] = {8, 30, 100};  // Narrow, Very Narrow, Super Narrow
    const double q = kQ[std::clamp(int(std::lround(get("width"))), 0, 2)];
    for (int i = 1; i <= kNotches; ++i) {
        const std::string n = "n" + std::to_string(i);
        if (get(n + "_on") < 0.5f) continue;
        // A notch as deep as asked for: a peak turned down, which has a bottom, where a notch proper has none.
        out.push_back(band(Shape::Peak, get(n + "Freq"), q * std::pow(10.0, get(n + "Gain") / 40), get(n + "Gain"), rate));
    }
    return out;
}

}  // namespace qd::audio
