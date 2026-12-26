#pragma once
// Draft Core engine (EffectDraft Suite) - a piece of music made longer or shorter. The beats of the sound are found, each
// is compared with every other, and the shortest way through the music that has the wanted length is taken: it starts at
// the beginning, ends at the end, and jumps only between beats that sound alike.
#include <functional>
#include <vector>
#include "qd/audio/AudioBuffer.h"
#include "qd/audio/TimeRemap.h"
#include "qd/core/Result.h"

namespace qd::audio {

// From `at` seconds of the new sound on, the old one is heard from `from` seconds on.
struct RemixPiece {
    double at = 0, from = 0;
    bool operator==(const RemixPiece&) const = default;
};

struct RemixWish {
    double seconds = 0;
    float segments = 0.5f;    // 0: as few cuts as can be; 1: many short pieces
    float variations = 0.5f;  // 0: beats are alike by their notes; 1: by their instruments
};

struct Remixed {
    std::vector<RemixPiece> pieces;
    double seconds = 0;
};

struct Beats {
    std::vector<double> at;                 // seconds, in order
    std::vector<std::vector<float>> notes;  // of each beat: the twelve notes, of length 1
    std::vector<std::vector<float>> tone;   // and how its power is spread from low to high, about its mean
    std::vector<int> place;                 // where each beat stands in its bar, from 0
    int bar = 4;                            // beats to a bar, as far as the music tells
    std::vector<float> sound;               // one channel, for the exact place of a cut
    int rate = 22050;
    double seconds = 0;
};

// `mono` at 22050 samples a second. `tell` returns false to stop.
Result<Beats> beatsOf(std::vector<float> mono, const std::function<bool(double)>& tell = {});
Result<Remixed> remix(const Beats& beats, const RemixWish& wish);

// Sound of the remixed music from sample `first` on: each piece fades into the next over a few hundredths of a second.
Result<AudioBuffer> readRemixed(const std::vector<RemixPiece>& pieces, int64_t first, std::size_t count, int rate, int channels, const SourceSamples& source);

}  // namespace qd::audio
