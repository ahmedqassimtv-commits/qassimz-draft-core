#pragma once
// Draft Core engine (EffectDraft Suite) - audio buffers and mixing.
// Engine-wide audio format: 32-bit float, interleaved, 48 kHz, stereo (configurable).
#include <cstddef>
#include <utility>
#include <vector>

namespace qd {

struct AudioFormat {
    int sampleRate = 48000;
    int channels = 2;
};

class AudioBuffer {
public:
    AudioBuffer() = default;
    AudioBuffer(size_t frames, int channels = 2) : m_channels(channels), m_samples(frames * channels, 0.0f) {}

    int channels() const { return m_channels; }
    size_t frames() const { return m_channels ? m_samples.size() / static_cast<size_t>(m_channels) : 0; }
    float* data() { return m_samples.data(); }
    const float* data() const { return m_samples.data(); }
    std::vector<float>& samples() { return m_samples; }
    const std::vector<float>& samples() const { return m_samples; }

    void resize(size_t frames) { m_samples.assign(frames * static_cast<size_t>(m_channels), 0.0f); }
    void clear() { std::fill(m_samples.begin(), m_samples.end(), 0.0f); }

    // Peak absolute value (for meters / tests).
    float peak() const;
    float rms() const;

private:
    int m_channels = 2;
    std::vector<float> m_samples;
};

namespace audio {
// dst += src * gain, with equal-power pan (-1 = left, 0 = center, +1 = right). Stereo only for pan.
void mixInto(AudioBuffer& dst, const AudioBuffer& src, float gainStart, float gainEnd, float pan = 0.0f);
// Generate a sine tone (tests / placeholder media).
AudioBuffer sine(float freq, size_t frames, int sampleRate, int channels = 2, float amplitude = 0.5f);
// Soft clipper to keep the master bus in range.
void softClip(AudioBuffer& buf);
float dbToGain(float db);
// The points of a line that are needed for it to stay within `tolerance` of what it was, times rising.
std::vector<std::pair<double, double>> thinned(const std::vector<std::pair<double, double>>& line, double tolerance);
} // namespace audio

} // namespace qd
