#pragma once
// Draft Core engine (EffectDraft Suite) - two recordings of one event brought to one time. Loud or quiet, near or far, with
// other noise about them: what is compared is how each band of the sound changes, not how loud it is. The place is then found
// to a fraction of a millisecond, and again along the whole length: two recorders' clocks are never quite the same.
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace qd::audio {

inline constexpr int kSyncRate = 8000;

struct SoundPrint {
    std::vector<std::int16_t> sound;         // one channel at kSyncRate, as loud as it goes
    std::vector<std::vector<float>> change;  // of each band, a hundred times a second; 0 is no change
    double seconds() const { return double(sound.size()) / kSyncRate; }
};
SoundPrint soundPrint(const std::vector<float>& mono);

struct SoundMatch {
    double offset = 0;  // second t of the other one is second offset + t * rate of the first
    double rate = 1;
    double sure = 0;    // how far the best place stands out from all others; kSure and over is a match
};
inline constexpr double kSure = 7;
// The place is tried everywhere the two could lie over each other for a second and a half or more. `drift`: the rate is
// measured as well, when they run together for a minute or longer; without it, 1.
std::optional<SoundMatch> matchSounds(const SoundPrint& first, const SoundPrint& other, bool drift, const std::function<bool(double)>& tell = {});

}  // namespace qd::audio
