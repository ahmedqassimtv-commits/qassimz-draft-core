#pragma once
// Draft Core engine (EffectDraft Suite) - exact rational time.
// Video editing must never accumulate floating point drift (e.g. 29.97 fps = 30000/1001),
// so all timeline positions are stored as exact rationals.
#include <compare>
#include <cstdint>
#include <numeric>
#include <string>

namespace qd {

struct Rational {
    int64_t num = 0;
    int64_t den = 1;

    constexpr Rational() = default;
    constexpr Rational(int64_t n, int64_t d = 1) : num(n), den(d) { normalize(); }

    constexpr void normalize() {
        if (den < 0) { num = -num; den = -den; }
        if (den == 0) { den = 1; num = 0; return; }
        int64_t g = std::gcd(num < 0 ? -num : num, den);
        if (g > 1) { num /= g; den /= g; }
    }

    constexpr double toDouble() const { return static_cast<double>(num) / static_cast<double>(den); }
    constexpr Rational inverse() const { return Rational(den, num); }

    // gcd of the two denominators, never 0 (a hand-built {n, 0} stays harmless).
    static constexpr int64_t commonDen(Rational a, Rational b) {
        const int64_t g = std::gcd(a.den, b.den);
        return g == 0 ? 1 : g;
    }

    // The operands are reduced against each other before multiplying, so values that
    // share a timebase (Premiere ticks, a sequence rate) never form den*den.
    friend constexpr Rational operator+(Rational a, Rational b) {
        const int64_t g = commonDen(a, b);
        return {a.num * (b.den / g) + b.num * (a.den / g), a.den / g * b.den};
    }
    friend constexpr Rational operator-(Rational a, Rational b) {
        const int64_t g = commonDen(a, b);
        return {a.num * (b.den / g) - b.num * (a.den / g), a.den / g * b.den};
    }
    friend constexpr Rational operator*(Rational a, Rational b) {
        const int64_t g1 = std::gcd(a.num, b.den);
        const int64_t g2 = std::gcd(b.num, a.den);
        const int64_t d1 = g1 == 0 ? 1 : g1;
        const int64_t d2 = g2 == 0 ? 1 : g2;
        return {(a.num / d1) * (b.num / d2), (a.den / d2) * (b.den / d1)};
    }
    friend constexpr Rational operator/(Rational a, Rational b) { return a * Rational(b.den, b.num); }
    constexpr Rational& operator+=(Rational o) { return *this = *this + o; }
    constexpr Rational& operator-=(Rational o) { return *this = *this - o; }

    friend constexpr bool operator==(Rational a, Rational b) { return (a <=> b) == 0; }
    friend constexpr std::strong_ordering operator<=>(Rational a, Rational b) {
        const int64_t g = commonDen(a, b);
        return (a.num * (b.den / g)) <=> (b.num * (a.den / g));
    }
};

// A point on a timeline, in seconds (exact).
using Time = Rational;

// Frame rate helpers. fps is frames per second as rational, e.g. {30000,1001}.
struct FrameRate {
    Rational fps{30, 1};

    constexpr Rational frameDuration() const { return fps.inverse(); }
    constexpr Time timeOfFrame(int64_t frame) const { return Rational(frame) * frameDuration(); }
    // Frame index containing time t (floor).
    constexpr int64_t frameAt(Time t) const {
        Rational f = t * fps;
        int64_t q = f.num / f.den;
        if (f.num < 0 && f.num % f.den != 0) --q;
        return q;
    }
};

// "HH:MM:SS:FF" timecode (non-drop-frame).
std::string toTimecode(Time t, FrameRate rate);

} // namespace qd
