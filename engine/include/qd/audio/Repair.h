#pragma once
// Draft Core engine (EffectDraft Suite) - a sound that does not belong (a cough, a phone, a chair, a click) taken out of a stretch
// of time and of pitch, and what lies before and after it carried through. The file is never written to: what is made is the
// difference, which is added as the sound is read.
#include <functional>
#include <vector>
#include "qd/audio/AudioBuffer.h"
#include "qd/audio/TimeRemap.h"
#include "qd/core/Json.h"
#include "qd/core/Result.h"

namespace qd::audio {

struct RepairSpot {
    double from = 0, to = 0;    // seconds of the file
    double low = 0, high = 0;   // Hz
    float amount = 1;           // 0 nothing .. 1 all of it
    bool operator==(const RepairSpot&) const = default;
};
inline constexpr double kLongestRepair = 20;  // seconds

Json repairsJson(const std::vector<RepairSpot>& spots);
std::vector<RepairSpot> readRepairs(const Json& list);  // what makes no sense is left out

struct RepairPatch {
    int64_t first = 0;   // sample of the file
    AudioBuffer add;     // what is added from there on
};
Result<RepairPatch> repairPatch(const RepairSpot& spot, int rate, int channels, const SourceSamples& source);

// Loudness of a stretch of sound by time and pitch: `wide` columns of `high` rows, the lowest pitch in the last row, 0..255 for
// -110..-10 dB. The pitches are spaced as they are heard, from kLowest to kHighest.
inline constexpr double kLowest = 40, kHighest = 20000;
double pitchAt(double up);     // 0 lowest .. 1 highest, in Hz
double upOf(double hz);
Result<std::vector<std::uint8_t>> spectrogram(double from, double to, int wide, int high, int rate, const SourceSamples& mono, const std::function<bool()>& stop = {});

// What of a patch lies in `sound`, which starts at sample `first` of the file, is added to it.
void addPatch(AudioBuffer& sound, int64_t first, const RepairPatch& patch);

}  // namespace qd::audio
