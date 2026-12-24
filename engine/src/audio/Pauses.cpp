// Draft Core engine (EffectDraft Suite) - see Pauses.h.
#include "qd/audio/Pauses.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace qd {
namespace {

double dB(float level) { return level > 1e-5f ? 20.0 * std::log10(double(level)) : -100.0; }

// The level between the room and the voice, or none when the sound does not have both.
std::optional<double> between(std::vector<double> loudness) {
    std::erase_if(loudness, [](double v) { return v <= -90; });  // digital silence says nothing about the room
    if (loudness.empty()) return std::nullopt;
    std::ranges::sort(loudness);
    const auto at = [&](double share) { return loudness[std::size_t(share * double(loudness.size() - 1))]; };
    const double room = at(0.05), voice = at(0.95);
    if (voice - room < 9) return room - 6;  // one level throughout: only silence itself is a pause
    return std::max(room + 0.4 * (voice - room), voice - 40);
}

}  // namespace

std::vector<std::pair<double, double>> pausesIn(const std::vector<float>& levels, double blockSeconds, const PauseOptions& options) {
    std::vector<std::pair<double, double>> out;
    if (levels.empty() || !(blockSeconds > 0)) return out;
    std::vector<double> loudness(levels.size());
    std::ranges::transform(levels, loudness.begin(), dB);
    const double below = options.below ? *options.below : between(loudness).value_or(-60);
    const auto blip = std::size_t(std::lround(0.04 / blockSeconds));  // a click does not end a pause
    const double keep = std::max(0.0, options.keep), shortest = std::max({options.shortest, blockSeconds, 2 * keep + blockSeconds});
    const std::size_t n = loudness.size();
    for (std::size_t i = 0; i < n;) {
        if (loudness[i] >= below) { ++i; continue; }
        std::size_t end = i;
        for (std::size_t k = i; k < n; ++k) {
            if (loudness[k] < below) end = k + 1;
            else if (k - end >= blip) break;
        }
        const double from = double(i) * blockSeconds, to = double(end) * blockSeconds;
        // Nothing to lead in or out of at the two ends of the sound.
        const double a = i == 0 ? from : from + keep, b = end == n ? to : to - keep;
        if (to - from >= shortest - 1e-9 && b > a) out.emplace_back(a, b);
        i = end;
    }
    return out;
}

}  // namespace qd
