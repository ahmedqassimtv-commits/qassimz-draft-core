#pragma once
// Draft Core engine (EffectDraft Suite) - where nobody speaks. The level of the sound is taken in short blocks; a pause is a
// stretch that stays well under the level of the talk around it, whatever noise the room has.
#include <optional>
#include <utility>
#include <vector>

namespace qd {

struct PauseOptions {
    std::optional<double> below;  // dB: quieter than this is a pause; none: found from the sound itself
    double shortest = 0.5;        // seconds
    double keep = 0.15;           // seconds of it left before and after the talk
};

// levels[i]: the RMS of block i, 0..1. Returns [from, to) in seconds, in order, the kept parts already left out.
std::vector<std::pair<double, double>> pausesIn(const std::vector<float>& levels, double blockSeconds, const PauseOptions& options);

}  // namespace qd
