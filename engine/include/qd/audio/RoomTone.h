#pragma once
// Draft Core engine (EffectDraft Suite) - the sound of a room when nobody speaks in it, made as long as it is needed from the
// quiet moments of a recording: the same pitches at the same levels, and never the same twice, so no loop is heard.
#include <functional>
#include <string>

#include "qd/audio/AudioBuffer.h"
#include "qd/audio/TimeRemap.h"
#include "qd/core/Result.h"

namespace qd::audio {

// Listens to [from, to) seconds of `source` and gives back `seconds` of its room. `tell` returns false to stop.
Result<AudioBuffer> roomTone(double from, double to, double seconds, int rate, int channels, const SourceSamples& source, const std::function<bool(double)>& tell = {});
Result<void> writeWav(const std::string& path, const AudioBuffer& sound, int rate);  // 32-bit float

}  // namespace qd::audio
