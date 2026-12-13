// Audio effects tests: measurable DSP behaviour, not just "it runs".
#include <cmath>
#include <cstdio>
#include <functional>

#include "qd/audio/AudioEffects.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define ATEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define ACHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
constexpr int SR = 48000;
float rmsDb(const AudioBuffer& b, size_t from = 0) {
    double acc = 0;
    size_t n = 0;
    for (size_t i = from * b.channels(); i < b.samples().size(); ++i, ++n) acc += double(b.samples()[i]) * b.samples()[i];
    return n ? 10.0f * std::log10(float(acc / n) + 1e-20f) : -200.0f;
}
AudioBuffer runFx(const std::string& type, AudioBuffer in, std::function<void(AudioEffect&)> setup = {}) {
    auto fx = AudioEffectRegistry::instance().create(type);
    if (setup) setup(*fx);
    // process in 512-sample blocks like real playback, to exercise state continuity
    for (size_t off = 0; off < in.frames(); off += 512) {
        size_t n = std::min<size_t>(512, in.frames() - off);
        AudioBuffer blk(n, in.channels());
        std::copy_n(in.data() + off * in.channels(), n * in.channels(), blk.data());
        fx->run(blk, SR, static_cast<int64_t>(off), Rational(static_cast<int64_t>(off), SR));
        std::copy_n(blk.data(), n * in.channels(), in.data() + off * in.channels());
    }
    return in;
}
} // namespace

ATEST(audio_every_effect_is_stable) {
    int n = 0;
    for (const auto& e : AudioEffectRegistry::instance().entries()) {
        AudioBuffer in = audio::sine(440, SR / 2, SR, 2, 0.5f);
        AudioBuffer out = runFx(e.type, in);
        bool ok = true;
        for (float s : out.samples()) ok &= std::isfinite(s) && std::fabs(s) < 8.0f;
        if (!ok) std::printf("  %s unstable\n", e.type.c_str());
        ACHECK(ok);
        // JSON round trip keeps parameters
        auto fx = e.factory();
        auto again = audioEffectFromJson(fx->toJson());
        ACHECK(again && again->params().size() == fx->params().size());
        ++n;
    }
    std::printf("  %d audio effects tested\n", n);
}

ATEST(audio_filters_have_correct_response) {
    // Lowpass at 1 kHz: 100 Hz passes, 8 kHz is strongly attenuated.
    auto lp = [](AudioEffect& f) { f.set("frequency", 1000); };
    float pass = rmsDb(runFx("afx.lowpass", audio::sine(100, SR, SR, 1, 0.5f), lp), SR / 2);
    float stop = rmsDb(runFx("afx.lowpass", audio::sine(8000, SR, SR, 1, 0.5f), lp), SR / 2);
    float ref = rmsDb(audio::sine(100, SR, SR, 1, 0.5f));
    ACHECK(std::fabs(pass - ref) < 0.5f);
    ACHECK(ref - stop > 30.0f);            // 12 dB/oct * 3 octaves = ~36 dB
    // At the cutoff, a Butterworth (Q=0.707) is -3 dB.
    float atCut = rmsDb(runFx("afx.lowpass", audio::sine(1000, SR, SR, 1, 0.5f), lp), SR / 2);
    ACHECK(std::fabs((ref - atCut) - 3.0f) < 0.5f);
    // Parametric EQ +6 dB peak at 1 kHz.
    float boosted = rmsDb(runFx("afx.parametric_eq", audio::sine(1500, SR, SR, 1, 0.25f), [](AudioEffect& f) { f.set("p2Gain", 6); }), SR / 2);
    ACHECK(std::fabs(boosted - rmsDb(audio::sine(1500, SR, SR, 1, 0.25f)) - 6.0f) < 0.5f);
}

ATEST(audio_dynamics_behave) {
    // Limiter: nothing exceeds the ceiling.
    AudioBuffer loud = audio::sine(200, SR / 2, SR, 2, 1.5f);
    AudioBuffer lim = runFx("afx.hard_limiter", loud, [](AudioEffect& f) { f.set("ceiling", -1); });
    ACHECK(lim.peak() <= std::pow(10.0f, -1.0f / 20.0f) + 1e-4f);
    // Compressor (peak detector): tone peaks at -3 dBFS, 15 dB over a -18 dB threshold at 4:1
    // -> ~11.25 dB of gain reduction (knee 0).
    AudioBuffer tone = audio::sine(300, SR, SR, 1, std::pow(10.0f, -6.0f / 20.0f) * std::sqrt(2.0f));
    AudioBuffer comp = runFx("afx.compressor", tone, [](AudioEffect& f) { f.set("knee", 0); f.set("attack", 0.1f); });
    float reduction = rmsDb(tone, SR / 2) - rmsDb(comp, SR / 2);
    if (!(reduction > 10.0f && reduction < 12.5f)) std::printf("  compressor reduction %.2f dB\n", reduction);
    ACHECK(reduction > 10.0f && reduction < 12.5f);
    // Gate: a -60 dB signal is pushed down to the range floor.
    AudioBuffer quiet = audio::sine(300, SR, SR, 1, 0.001f);
    AudioBuffer gated = runFx("afx.noise_gate", quiet);
    ACHECK(rmsDb(quiet, SR / 2) - rmsDb(gated, SR / 2) > 40.0f);
}

ATEST(audio_delay_and_reverb_timing) {
    // Impulse through a 100 ms delay at 100% wet: energy appears at sample 4800.
    AudioBuffer imp(SR / 2, 1);
    imp.data()[0] = 1.0f;
    AudioBuffer d = runFx("afx.delay", imp, [](AudioEffect& f) { f.set("time", 100); f.set("mix", 100); f.set("feedback", 0); });
    size_t argmax = 0;
    for (size_t i = 0; i < d.frames(); ++i) if (std::fabs(d.data()[i]) > std::fabs(d.data()[argmax])) argmax = i;
    ACHECK(argmax == 4800);
    // Reverb produces a decaying tail after the impulse.
    AudioBuffer r = runFx("afx.studio_reverb", imp, [](AudioEffect& f) { f.set("mix", 100); f.set("predelay", 0); });
    float early = 0, late = 0;
    for (size_t i = 2000; i < 6000; ++i) early += std::fabs(r.data()[i * 1]);
    for (size_t i = 18000; i < 22000; ++i) late += std::fabs(r.data()[i * 1]);
    ACHECK(early > 0.0f && late > 0.0f && late < early);
}

ATEST(audio_pitch_shifter_shifts_frequency) {
    // +12 semitones doubles 220 Hz -> 440 Hz: count zero crossings over 0.5 s.
    AudioBuffer in = audio::sine(220, SR, SR, 1, 0.5f);
    AudioBuffer out = runFx("afx.pitch_shifter", in, [](AudioEffect& f) { f.set("semitones", 12); });
    int zc = 0;
    for (size_t i = SR / 2 + 1; i < SR; ++i) zc += (out.data()[i - 1] < 0) != (out.data()[i] < 0);
    float freq = zc / 2.0f / 0.5f;
    ACHECK(std::fabs(freq - 440.0f) < 30.0f);
}
