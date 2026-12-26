#pragma once
// How times are written and read: hours, minutes, seconds and pictures. At 29.97 and 59.94 pictures a second the numbers run ahead
// of the clock; dropped-frame numbering leaves out the first two (four) of every minute but each tenth, and is written with
// semicolons, so that the hour written is an hour (SMPTE 12M).
#include <cmath>
#include <cstdio>
#include <string>

namespace fd {

inline bool dropRate(double fps) { return std::fabs(fps - 30000.0 / 1001) < 0.005 || std::fabs(fps - 60000.0 / 1001) < 0.005; }
inline bool& dropsFrames() {  // as the person chose it; only at the two rates it is for
    static bool drops = true;
    return drops;
}

inline std::string timeCode(long long frame, double fps, bool drop) {
    const long long rate = std::max(1LL, std::llround(fps));
    frame = std::max(0LL, frame);
    drop = drop && dropRate(fps);
    if (drop) {
        const long long left = rate / 15, minute = rate * 60 - left, ten = rate * 600 - 9 * left, tens = frame / ten, rest = frame % ten;
        frame += 9 * left * tens + (rest >= left ? left * ((rest - left) / minute) : 0);
    }
    char b[64];
    std::snprintf(b, sizeof b, drop ? "%02lld;%02lld;%02lld;%02lld" : "%02lld:%02lld:%02lld:%02lld", frame / (rate * 3600), frame / (rate * 60) % 60, frame / rate % 60, frame % rate);
    return b;
}
inline std::string timeCode(double seconds, double fps) { return timeCode((long long)std::floor(std::max(0.0, seconds) * fps + 1e-4), fps, dropsFrames()); }

// The picture that carries these numbers.
inline long long frameOfTimeCode(long long hours, long long minutes, long long seconds, long long pictures, double fps, bool drop) {
    const long long rate = std::max(1LL, std::llround(fps)), all = hours * 60 + minutes + seconds / 60;
    long long frame = ((hours * 60 + minutes) * 60 + seconds) * rate + pictures;
    if (drop && dropRate(fps)) frame -= rate / 15 * (all - all / 10);
    return std::max(0LL, frame);
}

}  // namespace fd
