#include "qd/audio/AudioBuffer.h"

#include <algorithm>
#include <cmath>

#include "qd/core/Math.h"

namespace qd {

float AudioBuffer::peak() const {
    float p = 0;
    for (float s : m_samples) p = std::max(p, std::fabs(s));
    return p;
}

float AudioBuffer::rms() const {
    if (m_samples.empty()) return 0;
    double acc = 0;
    for (float s : m_samples) acc += static_cast<double>(s) * s;
    return static_cast<float>(std::sqrt(acc / m_samples.size()));
}

namespace audio {

void mixInto(AudioBuffer& dst, const AudioBuffer& src, float gainStart, float gainEnd, float pan) {
    const size_t frames = std::min(dst.frames(), src.frames());
    const int dch = dst.channels(), sch = src.channels();
    // Equal-power pan law.
    const float angle = (std::clamp(pan, -1.0f, 1.0f) + 1.0f) * 0.25f * kPi;
    const float panL = std::cos(angle) * std::sqrt(2.0f), panR = std::sin(angle) * std::sqrt(2.0f);
    float* d = dst.data();
    const float* s = src.data();
    for (size_t f = 0; f < frames; ++f) {
        const float g = frames > 1 ? gainStart + (gainEnd - gainStart) * (static_cast<float>(f) / (frames - 1)) : gainStart;
        for (int c = 0; c < dch; ++c) {
            float v = s[f * sch + std::min(c, sch - 1)];
            float p = dch == 2 ? (c == 0 ? panL : panR) : 1.0f;
            d[f * dch + c] += v * g * p;
        }
    }
}

AudioBuffer sine(float freq, size_t frames, int sampleRate, int channels, float amplitude) {
    AudioBuffer b(frames, channels);
    for (size_t f = 0; f < frames; ++f) {
        float v = amplitude * std::sin(2.0f * kPi * freq * static_cast<float>(f) / sampleRate);
        for (int c = 0; c < channels; ++c) b.data()[f * channels + c] = v;
    }
    return b;
}

void softClip(AudioBuffer& buf) {
    for (float& s : buf.samples()) {
        if (std::fabs(s) > 0.9f) s = std::copysign(0.9f + 0.1f * std::tanh((std::fabs(s) - 0.9f) * 10.0f), s);
    }
}

float dbToGain(float db) { return std::pow(10.0f, db / 20.0f); }

} // namespace audio
} // namespace qd
