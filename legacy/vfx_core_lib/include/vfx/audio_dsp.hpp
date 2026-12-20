#pragma once

#include <cstddef>
#include <vector>

namespace vfx {

struct AudioBufferF {
    int sampleRate = 48000;
    int channels = 2;
    std::vector<float> samples; // interleaved [L0, R0, L1, R1, ...]

    size_t frameCount() const {
        return (channels > 0) ? (samples.size() / static_cast<size_t>(channels)) : 0;
    }
};

enum class BiquadType {
    LowPass,
    HighPass,
    PeakingEQ,
    LowShelf,
    HighShelf
};

class AudioDSP {
public:
    static AudioBufferF applyBiquadFilter(
        const AudioBufferF& in, BiquadType type, float freqHz, float q, float gainDb = 0.0f);

    static AudioBufferF applyDelay(
        const AudioBufferF& in, float delayMs, float feedback = 0.35f, float wetMix = 0.3f);

    static AudioBufferF applyReverb(
        const AudioBufferF& in, float roomSize = 0.6f, float damping = 0.4f, float wetMix = 0.3f);

    static AudioBufferF applyFlanger(
        const AudioBufferF& in, float rateHz = 0.5f, float depthMs = 3.0f, float wetMix = 0.5f);

    static AudioBufferF applyCompressor(
        const AudioBufferF& in, float thresholdDb = -12.0f, float ratio = 4.0f, float makeupDb = 0.0f);

    static AudioBufferF reverse(const AudioBufferF& in);
    static AudioBufferF generateSineTone(int sampleRate, int channels, float durationSec, float freqHz, float amplitude = 0.5f);
};

} // namespace vfx
