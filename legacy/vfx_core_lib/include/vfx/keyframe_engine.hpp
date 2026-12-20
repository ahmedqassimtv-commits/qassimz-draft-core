#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace vfx {

enum class InterpType {
    Linear,
    Hold,
    Bezier
};

enum class LoopMode {
    None,
    Cycle,
    PingPong,
    Continue
};

struct PropertyKey {
    double timeSec = 0.0;
    double value = 0.0;
    InterpType interp = InterpType::Linear;
    double outInfluence = 33.33; // [0..100] %
    double inInfluence = 33.33;
};

class AnimatedProperty {
public:
    void addKey(const PropertyKey& key);
    void clear();
    size_t keyCount() const { return keys_.size(); }

    double evaluate(double timeSec, LoopMode loopOut = LoopMode::None) const;
    double velocity(double timeSec, double dt = 1e-3) const;

private:
    double evaluateCore(double timeSec) const;
    std::vector<PropertyKey> keys_;
};

class Expressions {
public:
    // Smooth procedural wiggle(freq, amp, octaves)
    static double wiggle(
        double baseValue, double timeSec, double freqHz, double amplitude,
        int octaves = 2, uint32_t seed = 1337);

    // Linear / ease value remapping (maps t in [tMin..tMax] -> [vMin..vMax])
    static double linearRemap(double t, double tMin, double tMax, double vMin, double vMax);
    static double easeRemap(double t, double tMin, double tMax, double vMin, double vMax);
};

} // namespace vfx
