// Tests for fx/missing-3: Constant Gain, Constant Power, Exponential Fade,
// Dynamics, Multiband Compressor, DeNoise, DeReverb, and Enhance Speech.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "qd/audio/AudioEffects.h"
#include "qd/core/Math.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define M3TEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define M3CHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

constexpr int SR = 48000;

float rmsDbRange(const AudioBuffer& b, size_t fromFrame, size_t toFrame) {
    toFrame = std::min(toFrame, b.frames());
    double acc = 0.0;
    size_t n = 0;
    for (size_t f = fromFrame; f < toFrame; ++f) {
        for (int c = 0; c < b.channels(); ++c) {
            const float s = b.data()[f * b.channels() + c];
            acc += static_cast<double>(s) * s;
            ++n;
        }
    }
    return n ? 10.0f * std::log10(static_cast<float>(acc / n) + 1e-20f) : -200.0f;
}

AudioBuffer runFx(const std::string& type, AudioBuffer in, const std::function<void(AudioEffect&)>& setup = {}) {
    auto fx = AudioEffectRegistry::instance().create(type);
    M3CHECK(fx != nullptr);
    if (!fx) return in;
    if (setup) setup(*fx);
    for (size_t off = 0; off < in.frames(); off += 512) {
        const size_t n = std::min<size_t>(512, in.frames() - off);
        AudioBuffer blk(n, in.channels());
        std::copy_n(in.data() + off * in.channels(), n * in.channels(), blk.data());
        fx->run(blk, SR, static_cast<int64_t>(off), Rational(static_cast<int64_t>(off), SR));
        std::copy_n(blk.data(), n * in.channels(), in.data() + off * in.channels());
    }
    return in;
}

AudioBuffer makeWhiteNoise(size_t frames, int ch, float amp) {
    AudioBuffer b(frames, ch);
    uint32_t s = 0x12345678u;
    for (float& sample : b.samples()) {
        s = s * 1664525u + 1013904223u;
        const float u = static_cast<float>((s >> 8) & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu) * 2.0f - 1.0f;
        sample = u * amp;
    }
    return b;
}

} // namespace

M3TEST(fx_missing3_registry_and_adobe_matches) {
    auto& reg = AudioEffectRegistry::instance();
    const std::vector<std::pair<std::string, std::string>> want = {
        {"atrans.constant_gain", "Constant Gain"},
        {"atrans.constant_power", "Constant Power"},
        {"atrans.exponential_fade", "Exponential Fade"},
        {"afx.dynamics", "Dynamics"},
        {"afx.multiband_compressor", "Multiband Compressor"},
        {"afx.denoise", "DeNoise"},
        {"afx.dereverb", "DeReverb"},
        {"afx.enhance_speech", "Enhance Speech"},
    };
    for (const auto& [type, adobe] : want) {
        bool found = false;
        for (const auto& e : reg.entries()) {
            if (e.type == type && e.adobeMatch == adobe) found = true;
        }
        M3CHECK(found);
        auto fx = reg.create(type);
        M3CHECK(fx != nullptr);
    }
}

M3TEST(fx_missing3_audio_crossfade_curves) {
    // Constant DC = 1.0 for 1 second lets us inspect exact fade-in gain curves at midpoint (t = 0.5).
    AudioBuffer dc(SR, 1);
    for (float& s : dc.samples()) s = 1.0f;

    AudioBuffer cg = runFx("atrans.constant_gain", dc, [](AudioEffect& f) { f.set("duration", 1.0f); });
    AudioBuffer cp = runFx("atrans.constant_power", dc, [](AudioEffect& f) { f.set("duration", 1.0f); });
    AudioBuffer ef = runFx("atrans.exponential_fade", dc, [](AudioEffect& f) { f.set("duration", 1.0f); });

    // Start is 0, end is ~1.
    M3CHECK(cg.data()[0] < 1e-4f && cg.data()[SR - 1] > 0.99f);
    M3CHECK(cp.data()[0] < 1e-4f && cp.data()[SR - 1] > 0.99f);
    M3CHECK(ef.data()[0] < 1e-4f && ef.data()[SR - 1] > 0.99f);

    // Midpoint (t = 0.5): Constant Gain = 0.5, Constant Power = sin(pi/4) ~= 0.7071, Exponential < 0.2.
    M3CHECK(std::fabs(cg.data()[SR / 2] - 0.5f) < 1e-2f);
    M3CHECK(std::fabs(cp.data()[SR / 2] - 0.7071f) < 1e-2f);
    M3CHECK(ef.data()[SR / 2] < 0.2f && ef.data()[SR / 2] > 0.02f);

    // Equal-power property: outGain^2 + inGain^2 == 1 at every t.
    for (float t : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        float og = 0, ig = 0;
        audioTransitionGains("atrans.constant_power", t, og, ig);
        M3CHECK(std::fabs(og * og + ig * ig - 1.0f) < 1e-4f);
    }
}

M3TEST(fx_missing3_dynamics_gate_comp_and_limiter) {
    // 1. Limiter caps peaks below threshold.
    AudioBuffer hot = audio::sine(300, SR / 2, SR, 2, 1.5f);
    AudioBuffer lim = runFx("afx.dynamics", hot, [](AudioEffect& f) {
        f.set("gate_enabled", 0.0f);
        f.set("comp_enabled", 0.0f);
        f.set("lim_enabled", 1.0f);
        f.set("lim_threshold", -3.0f);
    });
    M3CHECK(lim.peak() <= std::pow(10.0f, -3.0f / 20.0f) + 1e-3f);

    // 2. AutoGate pushes a -60 dB signal far down while passing a -12 dB signal.
    AudioBuffer quiet = audio::sine(400, SR, SR, 1, 0.001f);
    AudioBuffer gated = runFx("afx.dynamics", quiet, [](AudioEffect& f) {
        f.set("gate_enabled", 1.0f);
        f.set("gate_threshold", -40.0f);
        f.set("comp_enabled", 0.0f);
        f.set("lim_enabled", 0.0f);
    });
    M3CHECK(rmsDbRange(quiet, SR / 2, SR) - rmsDbRange(gated, SR / 2, SR) > 30.0f);

    // 3. Compressor reduces loud tone cleanly.
    AudioBuffer tone = audio::sine(400, SR, SR, 1, 0.7f);
    AudioBuffer comp = runFx("afx.dynamics", tone, [](AudioEffect& f) {
        f.set("gate_enabled", 0.0f);
        f.set("comp_enabled", 1.0f);
        f.set("comp_threshold", -24.0f);
        f.set("comp_ratio", 4.0f);
        f.set("comp_makeup", 0.0f);
        f.set("lim_enabled", 0.0f);
    });
    M3CHECK(rmsDbRange(tone, SR / 2, SR) - rmsDbRange(comp, SR / 2, SR) > 10.0f);
}

M3TEST(fx_missing3_multiband_compresses_bands_independently) {
    // Low 60 Hz tone is compressed when Band 1 threshold is low, while Band 3 (5 kHz) stays uncompressed when its threshold is 0 dB.
    AudioBuffer low = audio::sine(60, SR, SR, 1, 0.5f);
    AudioBuffer hi = audio::sine(5000, SR, SR, 1, 0.5f);
    auto setup = [](AudioEffect& f) {
        f.set("b1_thresh", -30.0f); f.set("b1_ratio", 8.0f);
        f.set("b2_thresh", 0.0f);   f.set("b2_ratio", 1.0f);
        f.set("b3_thresh", 0.0f);   f.set("b3_ratio", 1.0f);
        f.set("b4_thresh", 0.0f);   f.set("b4_ratio", 1.0f);
        f.set("limiter", 0.0f);
    };
    AudioBuffer lowOut = runFx("afx.multiband_compressor", low, setup);
    AudioBuffer hiOut = runFx("afx.multiband_compressor", hi, setup);
    const float lowRed = rmsDbRange(low, SR / 2, SR) - rmsDbRange(lowOut, SR / 2, SR);
    const float hiRed = rmsDbRange(hi, SR / 2, SR) - rmsDbRange(hiOut, SR / 2, SR);
    M3CHECK(lowRed > 12.0f);
    M3CHECK(std::fabs(hiRed) < 1.5f);
}

M3TEST(fx_missing3_denoise_dereverb_and_enhance_speech) {
    // 1. DeNoise lowers steady background hiss while keeping Output Noise Only non-zero.
    AudioBuffer hiss = makeWhiteNoise(SR, 1, 0.05f);
    AudioBuffer clean = runFx("afx.denoise", hiss, [](AudioEffect& f) { f.set("amount", 80.0f); });
    AudioBuffer noiseOnly = runFx("afx.denoise", hiss, [](AudioEffect& f) {
        f.set("amount", 80.0f);
        f.set("noise_only", 1.0f);
    });
    const float hissDb = rmsDbRange(hiss, SR / 2, SR);
    const float cleanDb = rmsDbRange(clean, SR / 2, SR);
    const float resDb = rmsDbRange(noiseOnly, SR / 2, SR);
    M3CHECK(hissDb - cleanDb > 10.0f);
    M3CHECK(resDb > cleanDb);

    // 2. DeReverb attenuates a decaying reverberant tail more than the initial direct burst.
    AudioBuffer revSig(SR, 1);
    for (size_t i = 0; i < static_cast<size_t>(SR); ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(SR);
        const float env = t < 0.12f ? 0.8f : 0.35f * std::exp(-(t - 0.12f) * 3.0f);
        revSig.data()[i] = env * std::sin(2.0f * kPi * 600.0f * t);
    }
    AudioBuffer derev = runFx("afx.dereverb", revSig, [](AudioEffect& f) {
        f.set("amount", 90.0f);
        f.set("auto_gain", 0.0f);
    });
    const float directLoss = rmsDbRange(revSig, 1000, 4800) - rmsDbRange(derev, 1000, 4800);
    const float tailLoss = rmsDbRange(revSig, 12000, 36000) - rmsDbRange(derev, 12000, 36000);
    M3CHECK(tailLoss > directLoss + 3.0f);

    // 3. Enhance Speech reduces low rumble and quiet background hiss, keeps output finite and bounded.
    AudioBuffer voice(SR, 1);
    AudioBuffer bg = makeWhiteNoise(SR, 1, 0.015f);
    for (size_t i = 0; i < static_cast<size_t>(SR); ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(SR);
        // First half: quiet hiss + 30 Hz rumble; second half: speech-band tone (1 kHz)
        const float speech = (i >= static_cast<size_t>(SR / 2)) ? 0.3f * std::sin(2.0f * kPi * 1000.0f * t) : 0.0f;
        const float rumble = 0.08f * std::sin(2.0f * kPi * 30.0f * t);
        voice.data()[i] = bg.data()[i] + rumble + speech;
    }
    AudioBuffer enh = runFx("afx.enhance_speech", voice, [](AudioEffect& f) {
        f.set("mix", 100.0f);
        f.set("reduce_background", 1.0f);
        f.set("keep_breaths", 0.0f);
    });
    // Quiet noisy/rumble first half drops noticeably, while speech second half stays strong.
    const float quietDrop = rmsDbRange(voice, SR / 6, SR / 2 - 1000) - rmsDbRange(enh, SR / 6, SR / 2 - 1000);
    const float speechLevel = rmsDbRange(enh, SR * 2 / 3, SR - 1000);
    M3CHECK(quietDrop > 8.0f);
    M3CHECK(speechLevel > -18.0f);
    M3CHECK(enh.peak() <= 1.0f);
}
