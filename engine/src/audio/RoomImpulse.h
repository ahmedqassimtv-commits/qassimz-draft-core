#pragma once
// Draft Core engine - a room made of numbers: what the reverbs sound a click with. No recording is in the program.
#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <vector>

#include "qd/audio/FilterDesign.h"

namespace qd::audio {

struct Room { float seconds, first, dense, low, high; };  // how long it rings, when the first wall answers (ms), how soon it is full, its tone (Hz)

inline std::vector<float> roomImpulse(const Room& room, float size, float damp, float dampLow, int sr, unsigned seed) {
    const float seconds = std::clamp(room.seconds * size, 0.05f, 6.0f);
    const std::size_t n = static_cast<std::size_t>(seconds * 1.2f * static_cast<float>(sr));
    std::vector<float> out(n, 0.0f);
    std::minstd_rand dice(seed);  // its own arithmetic is the same on every machine, unlike the distributions
    const auto roll = [&dice] { return static_cast<float>(dice() - 1) / static_cast<float>(std::minstd_rand::max()) * 2 - 1; };
    const float first = room.first * size * 0.001f * static_cast<float>(sr);
    float low = 0, high = 0;
    for (std::size_t i = static_cast<std::size_t>(first); i < n; ++i) {
        const float t = (static_cast<float>(i) - first) / static_cast<float>(sr);
        const float full = std::min(1.0f, t / (0.001f * room.dense * size + 1e-4f));
        const float fall = std::pow(10.0f, -3.0f * t / seconds);
        // Walls take the high end first: what is left of it closes as the sound grows old.
        const float top = std::max(300.0f, room.high * std::pow(10.0f, -damp * 1.4f * t / seconds));
        const float c = 1 - std::exp(-2 * static_cast<float>(kFilterPi) * top / static_cast<float>(sr));
        const float hit = roll() * full * fall;
        low += c * (hit - low);
        const float under = room.low * (1 + 6 * dampLow);
        high += (1 - std::exp(-2 * static_cast<float>(kFilterPi) * under / static_cast<float>(sr))) * (low - high);
        out[i] = low - high;
    }
    // The walls nearest: a few answers on their own before the rest runs together.
    for (int k = 0; k < 7; ++k) {
        const float when = first * (1 + static_cast<float>(k) * 0.9f + 0.4f * roll());
        const std::size_t i = static_cast<std::size_t>(std::max(1.0f, when));
        if (i < n) out[i] += 0.35f * roll() * std::pow(0.75f, static_cast<float>(k));
    }
    double energy = 0;
    for (const float x : out) energy += double(x) * x;
    const float level = energy > 0 ? static_cast<float>(1 / std::sqrt(energy)) : 0.0f;
    for (float& x : out) x *= level;
    return out;
}

// Room, Hall, Cathedral, Plate, Chamber, Spring, Small Speaker, Tunnel
inline constexpr std::array<Room, 8> kRooms{{{0.6f, 4, 12, 90, 9000}, {2.2f, 18, 45, 60, 7500}, {4.8f, 32, 90, 50, 5000}, {1.8f, 0.5f, 3, 150, 12000}, {1.2f, 9, 22, 80, 8000},
                                             {1.5f, 28, 5, 250, 3800}, {0.05f, 0.2f, 0.5f, 500, 3200}, {3.4f, 11, 30, 180, 2600}}};

}  // namespace qd::audio
