#include "vfx/audio_dsp.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
constexpr float kPiF = 3.14159265358979323846f;
inline float clampAudio(float v) { return std::max(-1.0f, std::min(1.0f, v)); }
} // namespace

AudioBufferF AudioDSP::applyBiquadFilter(
    const AudioBufferF& in, BiquadType type, float freqHz, float q, float gainDb) {
    AudioBufferF out = in;
    if (in.samples.empty() || in.channels <= 0) return out;

    float w0 = 2.0f * kPiF * std::max(10.0f, freqHz) / static_cast<float>(std::max(8000, in.sampleRate));
    float cs = std::cos(w0), sn = std::sin(w0);
    float alpha = sn / (2.0f * std::max(0.1f, q));
    float A = std::pow(10.0f, gainDb / 40.0f);

    float b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
    switch (type) {
        case BiquadType::LowPass:
            b0 = (1 - cs) * 0.5f; b1 = 1 - cs; b2 = (1 - cs) * 0.5f;
            a0 = 1 + alpha; a1 = -2 * cs; a2 = 1 - alpha;
            break;
        case BiquadType::HighPass:
            b0 = (1 + cs) * 0.5f; b1 = -(1 + cs); b2 = (1 + cs) * 0.5f;
            a0 = 1 + alpha; a1 = -2 * cs; a2 = 1 - alpha;
            break;
        case BiquadType::PeakingEQ:
            b0 = 1 + alpha * A; b1 = -2 * cs; b2 = 1 - alpha * A;
            a0 = 1 + alpha / A; a1 = -2 * cs; a2 = 1 - alpha / A;
            break;
        case BiquadType::LowShelf: {
            float sa = 2.0f * std::sqrt(A) * alpha;
            b0 = A * ((A + 1) - (A - 1) * cs + sa);
            b1 = 2 * A * ((A - 1) - (A + 1) * cs);
            b2 = A * ((A + 1) - (A - 1) * cs - sa);
            a0 = (A + 1) + (A - 1) * cs + sa;
            a1 = -2 * ((A - 1) + (A + 1) * cs);
            a2 = (A + 1) + (A - 1) * cs - sa;
            break;
        }
        case BiquadType::HighShelf: {
            float sa = 2.0f * std::sqrt(A) * alpha;
            b0 = A * ((A + 1) + (A - 1) * cs + sa);
            b1 = -2 * A * ((A - 1) + (A + 1) * cs);
            b2 = A * ((A + 1) + (A - 1) * cs - sa);
            a0 = (A + 1) - (A - 1) * cs + sa;
            a1 = 2 * ((A - 1) - (A + 1) * cs);
            a2 = (A + 1) - (A - 1) * cs - sa;
            break;
        }
    }
    b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;

    size_t frames = in.frameCount();
    for (int ch = 0; ch < in.channels; ++ch) {
        float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (size_t i = 0; i < frames; ++i) {
            size_t idx = i * static_cast<size_t>(in.channels) + ch;
            float x0 = in.samples[idx];
            float y0 = b0 * x0 + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            out.samples[idx] = clampAudio(y0);
            x2 = x1; x1 = x0; y2 = y1; y1 = y0;
        }
    }
    return out;
}

AudioBufferF AudioDSP::applyDelay(const AudioBufferF& in, float delayMs, float feedback, float wetMix) {
    AudioBufferF out = in;
    if (in.samples.empty() || in.channels <= 0) return out;
    size_t delayFrames = static_cast<size_t>(std::max(1.0f, delayMs * 0.001f * in.sampleRate));
    float fb = std::max(0.0f, std::min(0.95f, feedback));
    float wet = std::max(0.0f, std::min(1.0f, wetMix));

    size_t frames = in.frameCount();
    for (int ch = 0; ch < in.channels; ++ch) {
        std::vector<float> buf(delayFrames, 0.0f);
        size_t pos = 0;
        for (size_t i = 0; i < frames; ++i) {
            size_t idx = i * static_cast<size_t>(in.channels) + ch;
            float dry = in.samples[idx];
            float delayed = buf[pos];
            buf[pos] = dry + delayed * fb;
            pos = (pos + 1) % delayFrames;
            out.samples[idx] = clampAudio(dry * (1.0f - wet) + delayed * wet);
        }
    }
    return out;
}

AudioBufferF AudioDSP::applyReverb(const AudioBufferF& in, float roomSize, float damping, float wetMix) {
    AudioBufferF out = in;
    if (in.samples.empty() || in.channels <= 0) return out;
    static constexpr int kCombDelays[4] = {1116, 1188, 1277, 1356};
    float fb = std::max(0.1f, std::min(0.92f, 0.5f + roomSize * 0.4f));
    float damp = std::max(0.0f, std::min(0.9f, damping));
    float wet = std::max(0.0f, std::min(1.0f, wetMix));
    size_t frames = in.frameCount();

    for (int ch = 0; ch < in.channels; ++ch) {
        std::vector<float> combs[4];
        size_t pos[4] = {};
        float filt[4] = {};
        for (int c = 0; c < 4; ++c) {
            combs[c].assign(static_cast<size_t>(kCombDelays[c] + ch * 23), 0.0f);
        }
        for (size_t i = 0; i < frames; ++i) {
            size_t idx = i * static_cast<size_t>(in.channels) + ch;
            float dry = in.samples[idx];
            float sum = 0.0f;
            for (int c = 0; c < 4; ++c) {
                float d = combs[c][pos[c]];
                filt[c] = d * (1.0f - damp) + filt[c] * damp;
                combs[c][pos[c]] = dry + filt[c] * fb;
                pos[c] = (pos[c] + 1) % combs[c].size();
                sum += d;
            }
            out.samples[idx] = clampAudio(dry * (1.0f - wet) + (sum * 0.25f) * wet);
        }
    }
    return out;
}

AudioBufferF AudioDSP::applyFlanger(const AudioBufferF& in, float rateHz, float depthMs, float wetMix) {
    AudioBufferF out = in;
    if (in.samples.empty() || in.channels <= 0) return out;
    float maxDelay = std::max(1.0f, depthMs * 0.001f * in.sampleRate);
    size_t bufLen = static_cast<size_t>(std::ceil(maxDelay)) + 4;
    float wet = std::max(0.0f, std::min(1.0f, wetMix));
    size_t frames = in.frameCount();

    for (int ch = 0; ch < in.channels; ++ch) {
        std::vector<float> buf(bufLen, 0.0f);
        size_t wp = 0;
        for (size_t i = 0; i < frames; ++i) {
            size_t idx = i * static_cast<size_t>(in.channels) + ch;
            float dry = in.samples[idx];
            buf[wp] = dry;
            float lfo = 0.5f * (1.0f + std::sin(2.0f * kPiF * rateHz * static_cast<float>(i) / in.sampleRate));
            float d = 1.0f + lfo * maxDelay;
            float rp = static_cast<float>(wp) - d;
            while (rp < 0.0f) rp += static_cast<float>(bufLen);
            size_t i0 = static_cast<size_t>(rp) % bufLen;
            size_t i1 = (i0 + 1) % bufLen;
            float frac = rp - std::floor(rp);
            float delayed = buf[i0] * (1.0f - frac) + buf[i1] * frac;
            out.samples[idx] = clampAudio(dry * (1.0f - wet) + delayed * wet);
            wp = (wp + 1) % bufLen;
        }
    }
    return out;
}

AudioBufferF AudioDSP::applyCompressor(const AudioBufferF& in, float thresholdDb, float ratio, float makeupDb) {
    AudioBufferF out = in;
    float r = std::max(1.0f, ratio);
    float makeup = std::pow(10.0f, makeupDb / 20.0f);
    for (size_t i = 0; i < out.samples.size(); ++i) {
        float x = in.samples[i];
        float ax = std::max(1e-6f, std::abs(x));
        float db = 20.0f * std::log10(ax);
        float gain = 1.0f;
        if (db > thresholdDb) {
            float targetDb = thresholdDb + (db - thresholdDb) / r;
            gain = std::pow(10.0f, (targetDb - db) / 20.0f);
        }
        out.samples[i] = clampAudio(x * gain * makeup);
    }
    return out;
}

AudioBufferF AudioDSP::reverse(const AudioBufferF& in) {
    AudioBufferF out = in;
    size_t frames = in.frameCount();
    for (size_t i = 0; i < frames; ++i) {
        size_t rev = frames - 1 - i;
        for (int ch = 0; ch < in.channels; ++ch) {
            out.samples[i * in.channels + ch] = in.samples[rev * in.channels + ch];
        }
    }
    return out;
}

AudioBufferF AudioDSP::generateSineTone(int sampleRate, int channels, float durationSec, float freqHz, float amplitude) {
    AudioBufferF out;
    out.sampleRate = sampleRate;
    out.channels = std::max(1, channels);
    size_t frames = static_cast<size_t>(std::max(0.0f, durationSec * sampleRate));
    out.samples.resize(frames * static_cast<size_t>(out.channels));
    for (size_t i = 0; i < frames; ++i) {
        float v = amplitude * std::sin(2.0f * kPiF * freqHz * static_cast<float>(i) / sampleRate);
        for (int ch = 0; ch < out.channels; ++ch) {
            out.samples[i * out.channels + ch] = v;
        }
    }
    return out;
}

} // namespace vfx
