#pragma once
// DraftUI - changes that take time, for an interface that is drawn whole in every paint. A control says what it should
// look like now; Flow remembers what it looked like and hands back where it is on the way. Nothing is told when a change
// starts: asking for another value starts it, from wherever the last one had got to, so a change of mind half way turns
// round instead of jumping.
//
//     const float over = flow.to(id + "/over", hovered ? 1 : 0, motion::hoverMs);
//
// The times and the curves are those of the design data (Motion.h). With motion off every answer is the end at once.
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

#include "draftui/Motion.h"
#include "draftui/Scale.h"
#include "draftui/Tokens.h"

namespace draftui {

Color blend(Color from, Color to, float t);  // every channel, alpha too; 0 and 1 are the ends exactly

class Flow {
public:
    using Clock = std::chrono::steady_clock;

    void begin(Clock::time_point now = Clock::now());  // once, before a paint: everything in it is asked at one moment

    float to(std::string_view key, float target, float ms = motion::hoverMs, const design::Curve& curve = design::easeInOut);
    Color to(std::string_view key, Color target, float ms = motion::hoverMs, const design::Curve& curve = design::easeInOut);
    Rect to(std::string_view key, const Rect& target, float ms = motion::slideMs, const design::Curve& curve = design::easeOut);
    // From `first` to `target` when the key is new: what comes in. The others take a new key as being there already.
    float in(std::string_view key, float first, float target, float ms, const design::Curve& curve = design::easeOut);

    void forget(std::string_view key);  // the next one asked for under it is new
    // When the last of the changes asked for since mark() is over: a place that is painted by itself marks before it and
    // reads after it, and is painted until then. A time that is past means that nothing in it moves.
    void mark(Clock::time_point at = {}) { m_until = at; }
    Clock::time_point until() const { return m_until; }
    bool moving() const { return m_now < m_until; }
    void finish();                      // everything is where it was going
    std::size_t size() const { return m_kept.size(); }

private:
    struct Kept {
        float from[4]{}, to[4]{};
        Clock::time_point start{};
        float ms = 0;
        design::Curve curve{};
        std::uint64_t seen = 0;
    };
    void step(std::string_view key, const float* first, const float (&target)[4], float ms, const design::Curve& curve, float (&out)[4]);

    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };
    std::unordered_map<std::string, Kept, Hash, std::equal_to<>> m_kept;
    Clock::time_point m_now{}, m_until{};
    std::uint64_t m_paint = 0;
};

}  // namespace draftui
