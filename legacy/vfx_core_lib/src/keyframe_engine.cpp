#include "vfx/keyframe_engine.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
double clampD(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}

double cubic1D(double u, double c1, double c2) {
    double inv = 1.0 - u;
    return 3.0 * inv * inv * u * c1 + 3.0 * inv * u * u * c2 + u * u * u;
}

double cubic1DDeriv(double u, double c1, double c2) {
    double inv = 1.0 - u;
    return 3.0 * inv * inv * c1 + 6.0 * inv * u * (c2 - c1) + 3.0 * u * u * (1.0 - c2);
}

double solveBezierUnit(double t, double outInfPct, double inInfPct) {
    double x1 = clampD(outInfPct, 0.0, 100.0) / 100.0;
    double x2 = 1.0 - clampD(inInfPct, 0.0, 100.0) / 100.0;
    double u = t;
    for (int i = 0; i < 8; ++i) {
        double err = cubic1D(u, x1, x2) - t;
        if (std::abs(err) < 1e-7) break;
        double d = cubic1DDeriv(u, x1, x2);
        if (std::abs(d) < 1e-6) break;
        u = clampD(u - err / d, 0.0, 1.0);
    }
    return cubic1D(u, 0.0, 1.0);
}

double hash1D(int i, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(i) * 374761393u + seed * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return (static_cast<double>(h & 0xFFFFu) / 32767.5) - 1.0; // [-1..1]
}
} // namespace

void AnimatedProperty::addKey(const PropertyKey& key) {
    keys_.push_back(key);
    std::sort(keys_.begin(), keys_.end(),
              [](const PropertyKey& a, const PropertyKey& b) { return a.timeSec < b.timeSec; });
}

void AnimatedProperty::clear() {
    keys_.clear();
}

double AnimatedProperty::evaluateCore(double timeSec) const {
    if (keys_.empty()) return 0.0;
    if (timeSec <= keys_.front().timeSec) return keys_.front().value;
    if (timeSec >= keys_.back().timeSec) return keys_.back().value;

    for (size_t i = 0; i + 1 < keys_.size(); ++i) {
        const auto& k0 = keys_[i];
        const auto& k1 = keys_[i + 1];
        if (timeSec <= k1.timeSec) {
            if (k0.interp == InterpType::Hold) return k0.value;
            double span = std::max(1e-9, k1.timeSec - k0.timeSec);
            double t = clampD((timeSec - k0.timeSec) / span, 0.0, 1.0);
            if (k0.interp == InterpType::Bezier) {
                t = solveBezierUnit(t, k0.outInfluence, k1.inInfluence);
            }
            return k0.value + (k1.value - k0.value) * t;
        }
    }
    return keys_.back().value;
}

double AnimatedProperty::evaluate(double timeSec, LoopMode loopOut) const {
    if (keys_.size() < 2 || loopOut == LoopMode::None || timeSec <= keys_.back().timeSec) {
        return evaluateCore(timeSec);
    }

    double tStart = keys_.front().timeSec;
    double tEnd = keys_.back().timeSec;
    double dur = tEnd - tStart;
    if (dur <= 1e-9) return keys_.back().value;

    if (loopOut == LoopMode::Continue) {
        double vel = velocity(tEnd - 1e-3);
        return keys_.back().value + vel * (timeSec - tEnd);
    }

    double elapsed = timeSec - tEnd;
    if (loopOut == LoopMode::Cycle) {
        double local = std::fmod(elapsed, dur);
        return evaluateCore(tStart + local);
    }

    if (loopOut == LoopMode::PingPong) {
        int cycleIdx = static_cast<int>(std::floor(elapsed / dur));
        double local = std::fmod(elapsed, dur);
        bool reverse = (cycleIdx % 2 == 0);
        return evaluateCore(reverse ? (tEnd - local) : (tStart + local));
    }

    return evaluateCore(timeSec);
}

double AnimatedProperty::velocity(double timeSec, double dt) const {
    return (evaluateCore(timeSec + dt) - evaluateCore(timeSec - dt)) / (2.0 * dt);
}

double Expressions::wiggle(
    double baseValue, double timeSec, double freqHz, double amplitude, int octaves, uint32_t seed) {
    double sum = 0.0, amp = amplitude, freq = freqHz;
    int oct = std::max(1, std::min(6, octaves));
    for (int o = 0; o < oct; ++o) {
        double p = timeSec * freq;
        int i0 = static_cast<int>(std::floor(p));
        double f = p - i0;
        double u = f * f * (3.0 - 2.0 * f); // smoothstep
        double v0 = hash1D(i0, seed + static_cast<uint32_t>(o) * 131u);
        double v1 = hash1D(i0 + 1, seed + static_cast<uint32_t>(o) * 131u);
        sum += (v0 + (v1 - v0) * u) * amp;
        amp *= 0.5;
        freq *= 2.0;
    }
    return baseValue + sum;
}

double Expressions::linearRemap(double t, double tMin, double tMax, double vMin, double vMax) {
    double span = tMax - tMin;
    if (std::abs(span) < 1e-9) return vMin;
    double alpha = clampD((t - tMin) / span, 0.0, 1.0);
    return vMin + (vMax - vMin) * alpha;
}

double Expressions::easeRemap(double t, double tMin, double tMax, double vMin, double vMax) {
    double span = tMax - tMin;
    if (std::abs(span) < 1e-9) return vMin;
    double a = clampD((t - tMin) / span, 0.0, 1.0);
    double s = a * a * (3.0 - 2.0 * a);
    return vMin + (vMax - vMin) * s;
}

} // namespace vfx
