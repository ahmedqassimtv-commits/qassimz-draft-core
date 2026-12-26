// FilmDraft Pro 2027 - the speed of a clip as it is worked on: stretches of one speed with a keyframe between each two, and a
// keyframe pulled apart into a ramp. What is changed is how long each part lasts; which frames it plays stays, so a stretch
// made slower gets longer and everything after it on the clip moves along.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace fd::speed {

struct Key { double at = 0, speed = 1; bool ramp = false; double bend = 0; };  // as the engine has them; speed 1 = as recorded

struct Ramp {
    struct Stretch { double speed = 1, length = 0; };
    struct Bend { double length = 0, bend = 0; };  // between two stretches; length 0: a keyframe not pulled apart
    std::vector<Stretch> parts;
    std::vector<Bend> joints;  // one fewer than parts

    static constexpr double kLeast = 0.01, kMost = 10;

    static Ramp of(const std::vector<Key>& keys, double still, double duration) {
        Ramp r;
        if (keys.empty()) {
            r.parts.push_back({still, duration});
            return r;
        }
        r.parts.push_back({keys[0].speed, 0});
        double at = 0;
        const auto upTo = [&](double t) { r.parts.back().length = std::max(0.0, t - at), at = t; };
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const Key& k = keys[i];
            if (k.at >= duration && i) break;
            if (i && !keys[i - 1].ramp && (std::fabs(k.speed - r.parts.back().speed) > 1e-9 || !k.ramp)) {
                upTo(k.at);
                r.joints.push_back({0, 0});
                r.parts.push_back({k.speed, 0});
            }
            if (k.ramp && i + 1 < keys.size()) {
                upTo(k.at);
                r.joints.push_back({keys[i + 1].at - k.at, k.bend});
                r.parts.push_back({keys[i + 1].speed, 0});
                at = keys[i + 1].at;
            }
        }
        upTo(std::max(at, duration));
        return r;
    }
    std::vector<Key> keys() const {
        std::vector<Key> out;
        double at = 0;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            out.push_back({at, parts[i].speed, false, 0});
            at += parts[i].length;
            if (i < joints.size() && joints[i].length > 0) out.push_back({at, parts[i].speed, true, joints[i].bend}), at += joints[i].length;
        }
        // Two at one moment: the later one counts, as the engine takes them.
        std::vector<Key> clean;
        for (const Key& k : out) {
            if (!clean.empty() && std::fabs(clean.back().at - k.at) < 1e-9) clean.back() = k;
            else clean.push_back(k);
        }
        return clean;
    }
    double length() const {
        double all = 0;
        for (const Stretch& p : parts) all += p.length;
        for (const Bend& j : joints) all += j.length;
        return all;
    }
    double startOf(std::size_t part) const {
        double at = 0;
        for (std::size_t i = 0; i < part; ++i) at += parts[i].length + joints[i].length;
        return at;
    }
    double jointAt(std::size_t j) const { return startOf(j) + parts[j].length; }
    double mean(std::size_t j) const { return (parts[j].speed + parts[j + 1].speed) / 2; }
    std::size_t partAt(double t) const {
        std::size_t i = 0;
        while (i < joints.size() && t >= jointAt(i) + joints[i].length / 2) ++i;
        return i;
    }
    double speedAt(double t) const {
        for (std::size_t j = 0; j < joints.size(); ++j) {
            const double from = jointAt(j);
            if (t < from) return parts[j].speed;
            if (t < from + joints[j].length) {
                const double u = (t - from) / joints[j].length, b = joints[j].bend;
                return parts[j].speed + (parts[j + 1].speed - parts[j].speed) * ((1 - b) * u + b * u * u * (3 - 2 * u));
            }
        }
        return parts.back().speed;
    }

    // The same frames at another speed. A stretch that stands still or runs backwards is as long as it was.
    void setSpeed(std::size_t part, double to) {
        const auto again = [](double frames, double speed, double length) { return speed > 1e-6 && frames > 0 ? frames / speed : length; };
        const double own = parts[part].speed * parts[part].length;
        const double before = part ? mean(part - 1) * joints[part - 1].length : 0, after = part < joints.size() ? mean(part) * joints[part].length : 0;
        parts[part] = {to, again(own, to, parts[part].length)};
        if (part) joints[part - 1].length = again(before, mean(part - 1), joints[part - 1].length);
        if (part < joints.size()) joints[part].length = again(after, mean(part), joints[part].length);
    }
    // A keyframe at t. Returns which joint it is, or -1 where one stands already.
    int add(double t) {
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const double from = startOf(i), len = parts[i].length;
            if (t <= from + 1e-9 || t >= from + len - 1e-9) continue;
            parts[i].length = t - from;
            parts.insert(parts.begin() + std::ptrdiff_t(i) + 1, {parts[i].speed, from + len - t});
            joints.insert(joints.begin() + std::ptrdiff_t(i), Bend{});
            return int(i);
        }
        return -1;
    }
    void remove(std::size_t j) {
        const double frames = parts[j].speed * parts[j].length + mean(j) * joints[j].length + parts[j + 1].speed * parts[j + 1].length;
        const double all = parts[j].length + joints[j].length + parts[j + 1].length;
        parts[j].length = parts[j].speed > 1e-6 && frames > 0 ? frames / parts[j].speed : all;
        parts.erase(parts.begin() + std::ptrdiff_t(j) + 1);
        joints.erase(joints.begin() + std::ptrdiff_t(j));
    }
    // One half of a keyframe pulled to t: the ramp grows into the stretch on that side and plays the frames it takes from it.
    void pull(std::size_t j, bool right, double t) {
        const double m = std::max(mean(j), 1e-3), from = jointAt(j);
        Stretch& side = parts[right ? j + 1 : j];
        const double frames = side.speed * side.length;
        if (side.speed <= 1e-6 || parts[right ? j : j + 1].speed <= 1e-6) {  // beside a frame that stands: time is all there is to take
            const double want = std::clamp((right ? t - from : from + joints[j].length - t) - joints[j].length, -joints[j].length, side.length);
            joints[j].length += want, side.length -= want;
            return;
        }
        double want;  // how much longer the ramp gets
        if (right) want = t - from - joints[j].length;
        else {
            // Its beginning goes to t: the stretch before ends there, and what it no longer plays the ramp does.
            const double start = startOf(j), len = std::clamp(t - start, 0.0, side.length + joints[j].length * m / side.speed);
            want = (side.length - len) * side.speed / m;
        }
        want = std::clamp(want, -joints[j].length, frames / m);
        joints[j].length += want;
        side.length = std::max(0.0, frames - want * m) / side.speed;
    }
    // Both halves along the clip: what one side gives up the other plays.
    void slide(std::size_t j, double by) {
        Stretch &a = parts[j], &b = parts[j + 1];
        if (a.speed <= 1e-6 || b.speed <= 1e-6) {
            by = std::clamp(by, -a.length, b.length);
            a.length += by, b.length -= by;
            return;
        }
        by = std::clamp(by, -a.length, b.length * b.speed / a.speed);
        a.length += by;
        b.length = std::max(0.0, b.length - by * a.speed / b.speed);
    }
    // The frame at a keyframe held for `length`: a stretch that stands still, which a ramp there comes to rest in.
    void hold(std::size_t j, double length) {
        const double frames = mean(j) * joints[j].length;
        joints.insert(joints.begin() + std::ptrdiff_t(j) + 1, Bend{});
        parts.insert(parts.begin() + std::ptrdiff_t(j) + 1, Stretch{0, length});
        if (joints[j].length > 0 && mean(j) > 1e-6) joints[j].length = frames / mean(j);
    }
};

// How high a speed stands: 100 % in the middle, ten times as fast at the top and a tenth at the bottom.
inline double heightOf(double speed) { return speed <= 0 ? 0 : std::clamp(0.5 + std::log10(speed) / 2, 0.0, 1.0); }
inline double speedOf(double height) {
    const double v = std::pow(10.0, (std::clamp(height, 0.0, 1.0) - 0.5) * 2), whole = std::round(v * 100) / 100;
    return std::fabs(whole - 1) < 0.03 ? 1 : std::clamp(whole, Ramp::kLeast, Ramp::kMost);
}

}  // namespace fd::speed
