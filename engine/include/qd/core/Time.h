#pragma once
// Draft Core engine (Qassimz Draft) - exact rational time.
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

    friend constexpr Rational operator+(Rational a, Rational b) { return {a.num * b.den + b.num * a.den, a.den * b.den}; }
    friend constexpr Rational operator-(Rational a, Rational b) { return {a.num * b.den - b.num * a.den, a.den * b.den}; }
    friend constexpr Rational operator*(Rational a, Rational b) { return {a.num * b.num, a.den * b.den}; }
    friend constexpr Rational operator/(Rational a, Rational b) { return {a.num * b.den, a.den * b.num}; }
    constexpr Rational& operator+=(Rational o) { return *this = *this + o; }
    constexpr Rational& operator-=(Rational o) { return *this = *this - o; }

    friend constexpr bool operator==(Rational a, Rational b) { return a.num * b.den == b.num * a.den; }
    friend constexpr std::strong_ordering operator<=>(Rational a, Rational b) {
        return (a.num * b.den) <=> (b.num * a.den);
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
