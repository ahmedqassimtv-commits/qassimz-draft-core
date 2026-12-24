#pragma once
// Draft Core engine (EffectDraft Suite) - as much of GLSL as the shared effect files (engine/shaders/tr_*.glsl, fx_*.glsl) are
// written in, so that C++ reads the same lines the graphics card does.
#include <cmath>
#include <cstdint>

namespace qd::glsl {

using uint = std::uint32_t;
struct vec2 {
    float x = 0, y = 0;
    vec2() = default;
    explicit vec2(float v) : x(v), y(v) {}
    vec2(float a, float b) : x(a), y(b) {}
};
struct vec3 {
    float x = 0, y = 0, z = 0;
    vec3() = default;
    explicit vec3(float v) : x(v), y(v), z(v) {}
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
};
struct vec4 {
    float x = 0, y = 0, z = 0, w = 0;
    vec4() = default;
    explicit vec4(float v) : x(v), y(v), z(v), w(v) {}
    vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    vec4(vec3 v, float d) : x(v.x), y(v.y), z(v.z), w(d) {}
};
inline vec2 operator+(vec2 a, vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline vec2 operator-(vec2 a, vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline vec2 operator*(vec2 a, float k) { return {a.x * k, a.y * k}; }
inline vec2 operator/(vec2 a, float k) { return {a.x / k, a.y / k}; }
inline vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline vec3 operator-(vec3 a, vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline vec3 operator*(vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline vec3 operator/(vec3 a, float k) { return {a.x / k, a.y / k, a.z / k}; }
inline vec4 operator+(vec4 a, vec4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline vec4 operator*(vec4 a, float k) { return {a.x * k, a.y * k, a.z * k, a.w * k}; }
inline vec4 operator/(vec4 a, float k) { return {a.x / k, a.y / k, a.z / k, a.w / k}; }
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline vec3 cross(vec3 a, vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(vec2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
inline vec3 normalize(vec3 a) { return a / std::sqrt(dot(a, a)); }
inline float sin(float v) { return std::sin(v); }
inline float cos(float v) { return std::cos(v); }
inline float tan(float v) { return std::tan(v); }
inline float asin(float v) { return std::asin(v); }
inline float acos(float v) { return std::acos(v); }
inline float atan(float y, float x) { return std::atan2(y, x); }
inline float exp(float v) { return std::exp(v); }
inline float pow(float a, float b) { return std::pow(a, b); }
inline float sqrt(float v) { return std::sqrt(v); }
inline float floor(float v) { return std::floor(v); }
inline float fract(float v) { return v - std::floor(v); }
inline float abs(float v) { return std::fabs(v); }
inline float min(float a, float b) { return b < a ? b : a; }
inline float max(float a, float b) { return a < b ? b : a; }
inline int min(int a, int b) { return b < a ? b : a; }
inline int max(int a, int b) { return a < b ? b : a; }
inline float clamp(float v, float a, float b) { return min(max(v, a), b); }
inline int clamp(int v, int a, int b) { return min(max(v, a), b); }
inline float mix(float a, float b, float k) { return a + (b - a) * k; }
inline vec3 mix(vec3 a, vec3 b, float k) { return a + (b - a) * k; }
inline vec4 mix(vec4 a, vec4 b, float k) { return {mix(a.x, b.x, k), mix(a.y, b.y, k), mix(a.z, b.z, k), mix(a.w, b.w, k)}; }

}  // namespace qd::glsl
