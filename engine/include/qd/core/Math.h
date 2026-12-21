#pragma once
// Draft Core engine (EffectDraft Suite) - small math library for 2D compositing.
#include <algorithm>
#include <cmath>

namespace qd {

constexpr float kPi = 3.14159265358979323846f;

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float degToRad(float d) { return d * kPi / 180.0f; }

struct Vec2 {
    float x = 0, y = 0;
    constexpr Vec2() = default;
    constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}
    friend constexpr Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
    friend constexpr Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
    friend constexpr Vec2 operator*(Vec2 a, float s) { return {a.x * s, a.y * s}; }
    friend constexpr bool operator==(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }
    float length() const { return std::sqrt(x * x + y * y); }
};

inline Vec2 lerp(Vec2 a, Vec2 b, float t) { return {lerp(a.x, b.x, t), lerp(a.y, b.y, t)}; }

// Linear-light RGBA, premultiplied alpha is used inside the compositor.
struct Color {
    float r = 0, g = 0, b = 0, a = 1;
    constexpr Color() = default;
    constexpr Color(float r_, float g_, float b_, float a_ = 1.0f) : r(r_), g(g_), b(b_), a(a_) {}
    friend constexpr Color operator+(Color x, Color y) { return {x.r + y.r, x.g + y.g, x.b + y.b, x.a + y.a}; }
    friend constexpr Color operator*(Color x, float s) { return {x.r * s, x.g * s, x.b * s, x.a * s}; }
    friend constexpr bool operator==(Color x, Color y) {
        return x.r == y.r && x.g == y.g && x.b == y.b && x.a == y.a;
    }
};

inline Color lerp(Color a, Color b, float t) {
    return {lerp(a.r, b.r, t), lerp(a.g, b.g, t), lerp(a.b, b.b, t), lerp(a.a, b.a, t)};
}

// 2D affine transform stored as 3x3 matrix (row-major, last row 0 0 1).
struct Mat3 {
    float m[6] = {1, 0, 0, 0, 1, 0}; // a b tx / c d ty

    static Mat3 identity() { return {}; }
    static Mat3 translate(Vec2 t) { Mat3 r; r.m[2] = t.x; r.m[5] = t.y; return r; }
    static Mat3 scale(Vec2 s) { Mat3 r; r.m[0] = s.x; r.m[4] = s.y; return r; }
    static Mat3 rotate(float radians) {
        Mat3 r;
        float c = std::cos(radians), s = std::sin(radians);
        r.m[0] = c; r.m[1] = -s; r.m[3] = s; r.m[4] = c;
        return r;
    }

    friend Mat3 operator*(const Mat3& A, const Mat3& B) {
        Mat3 r;
        r.m[0] = A.m[0] * B.m[0] + A.m[1] * B.m[3];
        r.m[1] = A.m[0] * B.m[1] + A.m[1] * B.m[4];
        r.m[2] = A.m[0] * B.m[2] + A.m[1] * B.m[5] + A.m[2];
        r.m[3] = A.m[3] * B.m[0] + A.m[4] * B.m[3];
        r.m[4] = A.m[3] * B.m[1] + A.m[4] * B.m[4];
        r.m[5] = A.m[3] * B.m[2] + A.m[4] * B.m[5] + A.m[5];
        return r;
    }

    Vec2 apply(Vec2 p) const { return {m[0] * p.x + m[1] * p.y + m[2], m[3] * p.x + m[4] * p.y + m[5]}; }

    bool inverse(Mat3& out) const {
        float det = m[0] * m[4] - m[1] * m[3];
        if (std::fabs(det) < 1e-12f) return false;
        float inv = 1.0f / det;
        out.m[0] = m[4] * inv;
        out.m[1] = -m[1] * inv;
        out.m[3] = -m[3] * inv;
        out.m[4] = m[0] * inv;
        out.m[2] = -(out.m[0] * m[2] + out.m[1] * m[5]);
        out.m[5] = -(out.m[3] * m[2] + out.m[4] * m[5]);
        return true;
    }
};

// Standard layer transform used by clips/layers: anchor -> scale -> rotate -> position.
struct Transform2D {
    Vec2 position{0, 0};   // pixels, where the anchor lands in the output
    Vec2 anchor{0, 0};     // pixels, in source image space
    Vec2 scale{1, 1};
    float rotationDeg = 0;

    Mat3 matrix() const {
        return Mat3::translate(position) * Mat3::rotate(degToRad(rotationDeg)) * Mat3::scale(scale) *
               Mat3::translate(anchor * -1.0f);
    }
};

} // namespace qd
