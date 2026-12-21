#pragma once
// Draft Core engine (EffectDraft Suite) - audio for clips with speed / reverse.
//
// Stateless by design: the samples produced for a clip-local output range depend only on that
// range, never on what was rendered before, so playback, scrubbing and export (which all ask for
// different chunk sizes) get bit-identical audio.
//
//   varispeed (maintainPitch = false): band-limited resampling, pitch follows speed (tape style).
//   time-stretch (maintainPitch = true): WSOLA, pitch kept. Frame alignment is re-anchored every
//   few frames so any chunk can be computed on its own.
#include <cstdint>
#include <functional>

#include "qd/audio/AudioBuffer.h"
#include "qd/core/Result.h"
#include "qd/core/Time.h"

namespace qd::audio {

// Reads `count` source samples starting at source sample `first`, where sample 0 is the clip's
// sourceIn (in the output sample rate). `first` may be negative or run past the used range:
// return real source audio there if it exists, silence otherwise.
using SourceSamples = std::function<Result<AudioBuffer>(int64_t first, size_t count)>;

struct TimeRemap {
    Rational speed{1};
    bool reverse = false;
    bool maintainPitch = true;
    int64_t spanSamples = 0; // source samples the clip uses (duration * speed * rate), for reverse
};

// Keyframed speed (time remapping): output sample j plays source position position(j) (in source
// samples from sourceIn, may move backwards or stand still); speed(j) its local speed. Varispeed with a
// band-limited kernel that follows the local speed; silence while frozen (|speed| < 0.001).
Result<AudioBuffer> remapAudioCurve(const std::function<double(int64_t)>& position,
                                    const std::function<double(int64_t)>& speed, int64_t outFirst, size_t count,
                                    int channels, const SourceSamples& source);

// Audio for clip-local output samples [outFirst, outFirst + count).
Result<AudioBuffer> remapAudio(const TimeRemap& map, int64_t outFirst, size_t count, int channels,
                               const SourceSamples& source);

} // namespace qd::audio
