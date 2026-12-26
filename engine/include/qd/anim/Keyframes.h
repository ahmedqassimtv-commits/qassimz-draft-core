#pragma once
// Draft Core engine (EffectDraft Suite) - keyframe animation (After Effects style).
// Every animatable parameter in the engine (opacity, position, blur radius, colors...)
// is an AnimatedProperty<T>. Interpolation: hold, linear, or cubic-bezier easing.
#include <algorithm>
#include <cmath>
#include <vector>

#include "qd/core/Json.h"
#include "qd/core/Math.h"
#include "qd/core/Time.h"

namespace qd {

enum class Interpolation { Hold, Linear, Bezier };

// CSS-style cubic-bezier easing curve (P0=(0,0), P3=(1,1)).
struct Easing {
    float x1 = 0.25f, y1 = 0.1f, x2 = 0.25f, y2 = 1.0f;
    static Easing linear() { return {0, 0, 1, 1}; }
    static Easing easeIn() { return {0.42f, 0, 1, 1}; }
    static Easing easeOut() { return {0, 0, 0.58f, 1}; }
    static Easing easeInOut() { return {0.42f, 0, 0.58f, 1}; }
    float evaluate(float t) const; // maps progress (time) -> eased progress
};

inline float lerpValue(float a, float b, float t) { return lerp(a, b, t); }
inline Vec2 lerpValue(Vec2 a, Vec2 b, float t) { return lerp(a, b, t); }
inline Color lerpValue(Color a, Color b, float t) { return lerp(a, b, t); }

template <typename T>
struct Keyframe {
    Time time;
    T value{};
    Interpolation interp = Interpolation::Linear; // interpolation towards the NEXT keyframe
    Easing easing{};
};

template <typename T>
class AnimatedProperty {
public:
    AnimatedProperty() = default;
    AnimatedProperty(T staticValue) : m_value(staticValue) {}

    bool isAnimated() const { return !m_keys.empty(); }
    const std::vector<Keyframe<T>>& keyframes() const { return m_keys; }

    // Static value used when there are no keyframes.
    void set(T v) { m_value = v; }
    T staticValue() const { return m_value; }

    // Adds or replaces the keyframe at `time`.
    void setKeyframe(Time time, T value, Interpolation interp = Interpolation::Linear, Easing ease = {}) {
        auto it = std::lower_bound(m_keys.begin(), m_keys.end(), time,
                                   [](const Keyframe<T>& k, const Time& t) { return k.time < t; });
        if (it != m_keys.end() && it->time == time) {
            it->value = value; it->interp = interp; it->easing = ease;
        } else {
            m_keys.insert(it, Keyframe<T>{time, value, interp, ease});
        }
    }

    // A new value at `time`; a keyframe already there keeps its way to the next one.
    void putKeyframe(Time time, T value) {
        for (auto& k : m_keys)
            if (k.time == time) { k.value = value; return; }
        setKeyframe(time, value);
    }

    bool removeKeyframe(Time time) {
        auto n = std::erase_if(m_keys, [&](const Keyframe<T>& k) { return k.time == time; });
        return n > 0;
    }

    void clearKeyframes() { m_keys.clear(); }
    // Every value, with and without keyframes, put through `f`; the times and the ways between them stay.
    template <typename F>
    void mapValues(F f) {
        m_value = f(m_value);
        for (auto& k : m_keys) k.value = f(k.value);
    }

    // Every keyframe where `to` puts its time. The order must stay.
    template <typename F>
    void moveKeyframes(F to) {
        for (auto& k : m_keys) k.time = to(k.time);
    }
    // Every keyframe later by `by` (earlier when negative).
    void shiftKeyframes(Time by) {
        for (auto& k : m_keys) k.time = k.time + by;
    }

    // The keyframe within `tolerance` of `time` (Effect Controls' right-click): its interpolation, or removed.
    bool setInterpolationNear(Time time, Time tolerance, Interpolation interp, Easing ease) {
        for (auto& k : m_keys)
            if (k.time - time <= tolerance && time - k.time <= tolerance) {
                k.interp = interp;
                k.easing = ease;
                return true;
            }
        return false;
    }
    bool removeKeyframeNear(Time time, Time tolerance) {
        auto n = std::erase_if(m_keys, [&](const Keyframe<T>& k) { return k.time - time <= tolerance && time - k.time <= tolerance; });
        return n > 0;
    }

    T valueAt(Time time) const {
        if (m_keys.empty()) return m_value;
        if (time <= m_keys.front().time) return m_keys.front().value;
        if (time >= m_keys.back().time) return m_keys.back().value;
        auto next = std::upper_bound(m_keys.begin(), m_keys.end(), time,
                                     [](const Time& t, const Keyframe<T>& k) { return t < k.time; });
        auto prev = next - 1;
        if (prev->interp == Interpolation::Hold) return prev->value;
        float t = static_cast<float>(((time - prev->time) / (next->time - prev->time)).toDouble());
        if (prev->interp == Interpolation::Bezier) t = prev->easing.evaluate(t);
        return lerpValue(prev->value, next->value, t);
    }

    Json toJson() const;
    void fromJson(const Json& j);

private:
    T m_value{};
    std::vector<Keyframe<T>> m_keys;
};

// ---- JSON helpers for value types
Json valueToJson(float v);
Json valueToJson(Vec2 v);
Json valueToJson(Color v);
void valueFromJson(const Json& j, float& out);
void valueFromJson(const Json& j, Vec2& out);
void valueFromJson(const Json& j, Color& out);
Json timeToJson(Time t);
Time timeFromJson(const Json& j);

template <typename T>
Json AnimatedProperty<T>::toJson() const {
    Json j = Json::object();
    j["value"] = valueToJson(m_value);
    if (!m_keys.empty()) {
        Json keys = Json::array();
        for (const auto& k : m_keys) {
            Json kj = Json::object();
            kj["t"] = timeToJson(k.time);
            kj["v"] = valueToJson(k.value);
            kj["interp"] = k.interp == Interpolation::Hold ? "hold" : k.interp == Interpolation::Bezier ? "bezier" : "linear";
            if (k.interp == Interpolation::Bezier)
                kj["ease"] = Json(Json::Array{k.easing.x1, k.easing.y1, k.easing.x2, k.easing.y2});
            keys.push(std::move(kj));
        }
        j["keys"] = std::move(keys);
    }
    return j;
}

template <typename T>
void AnimatedProperty<T>::fromJson(const Json& j) {
    valueFromJson(j.at("value"), m_value);
    m_keys.clear();
    for (const auto& kj : j.at("keys").asArray()) {
        Keyframe<T> k;
        k.time = timeFromJson(kj.at("t"));
        valueFromJson(kj.at("v"), k.value);
        const auto& ip = kj.at("interp").asString();
        k.interp = ip == "hold" ? Interpolation::Hold : ip == "bezier" ? Interpolation::Bezier : Interpolation::Linear;
        const auto& e = kj.at("ease").asArray();
        if (e.size() == 4)
            k.easing = {float(e[0].asNumber()), float(e[1].asNumber()), float(e[2].asNumber()), float(e[3].asNumber())};
        setKeyframe(k.time, k.value, k.interp, k.easing);
    }
}

} // namespace qd
