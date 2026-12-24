// Draft Core engine - Missing FX batch 3 (audio crossfade transitions and restoration/dynamics DSP).
// Constant Gain, Constant Power, Exponential Fade, Dynamics, Multiband Compressor,
// DeNoise, DeReverb, and Enhance Speech.
#include "qd/audio/AudioEffects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "qd/core/Math.h"

namespace qd {

namespace {

float db(float v) { return std::pow(10.0f, v / 20.0f); }
float toDb(float g) { return g > 1e-9f ? 20.0f * std::log10(g) : -180.0f; }
float coef(float ms, int sr) { return ms <= 0.0f ? 0.0f : std::exp(-1.0f / (0.001f * ms * static_cast<float>(sr))); }

struct Biquad2 {
    enum Type { LowPass, HighPass, Peak };
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::vector<float> z1, z2;

    void setup(Type t, float f, float q, float gainDb, int sr) {
        f = std::clamp(f, 10.0f, static_cast<float>(sr) * 0.49f);
        q = std::max(q, 0.05f);
        const float A = std::pow(10.0f, gainDb / 40.0f);
        const float w = 2.0f * kPi * f / static_cast<float>(sr);
        const float cs = std::cos(w), sn = std::sin(w);
        const float alpha = sn / (2.0f * q);
        float a0 = 1.0f;
        if (t == LowPass) {
            b0 = (1.0f - cs) * 0.5f; b1 = 1.0f - cs; b2 = (1.0f - cs) * 0.5f;
            a0 = 1.0f + alpha; a1 = -2.0f * cs; a2 = 1.0f - alpha;
        } else if (t == HighPass) {
            b0 = (1.0f + cs) * 0.5f; b1 = -(1.0f + cs); b2 = (1.0f + cs) * 0.5f;
            a0 = 1.0f + alpha; a1 = -2.0f * cs; a2 = 1.0f - alpha;
        } else {
            b0 = 1.0f + alpha * A; b1 = -2.0f * cs; b2 = 1.0f - alpha * A;
            a0 = 1.0f + alpha / A; a1 = -2.0f * cs; a2 = 1.0f - alpha / A;
        }
        b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
    }
    void reset(int ch) {
        z1.assign(static_cast<size_t>(ch), 0.0f);
        z2.assign(static_cast<size_t>(ch), 0.0f);
    }
    float tick(float x, int c) {
        const size_t i = static_cast<size_t>(c);
        const float y = b0 * x + z1[i];
        z1[i] = b1 * x - a1 * y + z2[i];
        z2[i] = b2 * x - a2 * y;
        return y;
    }
};

// 4th-order Linkwitz-Riley crossover pair (two cascaded Butterworth biquads): LP + HP sum flat.
struct LR4Split {
    Biquad2 lp1, lp2, hp1, hp2;
    void setup(float freq, int sr) {
        constexpr float kButterQ = 0.70710678f;
        lp1.setup(Biquad2::LowPass, freq, kButterQ, 0.0f, sr);
        lp2.setup(Biquad2::LowPass, freq, kButterQ, 0.0f, sr);
        hp1.setup(Biquad2::HighPass, freq, kButterQ, 0.0f, sr);
        hp2.setup(Biquad2::HighPass, freq, kButterQ, 0.0f, sr);
    }
    void reset(int ch) {
        lp1.reset(ch); lp2.reset(ch);
        hp1.reset(ch); hp2.reset(ch);
    }
    void split(float x, int c, float& lo, float& hi) {
        lo = lp2.tick(lp1.tick(x, c), c);
        hi = hp2.tick(hp1.tick(x, c), c);
    }
};

float bandFocusWeight(int focus, int bandIdx) {
    // bandIdx: 0 = Low, 1 = Mid, 2 = High
    // focus: 0 = All, 1 = Low, 2 = Low & High, 3 = Mid, 4 = High
    switch (std::clamp(focus, 0, 4)) {
        case 1: return bandIdx == 0 ? 1.0f : 0.25f;
        case 2: return bandIdx == 1 ? 0.25f : 1.0f;
        case 3: return bandIdx == 1 ? 1.0f : 0.25f;
        case 4: return bandIdx == 2 ? 1.0f : 0.25f;
        default: return 1.0f;
    }
}

// ================================================================ 1-3. Audio Crossfades
enum class CrossfadeKind { ConstantGain, ConstantPower, ExponentialFade };

float fadeCurveIn(CrossfadeKind kind, float t) {
    t = clamp01(t);
    if (kind == CrossfadeKind::ConstantGain) return t;
    if (kind == CrossfadeKind::ConstantPower) return std::sin(0.5f * kPi * t);
    // Exponential Fade: smooth logarithmic climb (~-40 dB curve)
    constexpr float kExp = 4.60517019f;
    return (std::exp(kExp * t) - 1.0f) / (std::exp(kExp) - 1.0f);
}

class AudioCrossfadeFx final : public AudioEffect {
public:
    AudioCrossfadeFx(std::string type, CrossfadeKind kind) : AudioEffect(std::move(type)), m_kind(kind) {
        add("duration", "Duration", 1.0f, 0.01f, 10.0f, "s");
        add("alignment", "Alignment", 0.0f, 0.0f, 2.0f, "");
    }
    void reset(int, int) override { m_pos = 0; }
    void process(AudioBuffer& b, int sr) override {
        const double durSamples = std::max(1.0, static_cast<double>(get("duration")) * static_cast<double>(sr));
        const int ch = b.channels();
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            const float t = static_cast<float>(std::min(1.0, static_cast<double>(m_pos) / durSamples));
            const float g = fadeCurveIn(m_kind, t);
            for (int c = 0; c < ch; ++c) d[i * ch + c] *= g;
            ++m_pos;
        }
    }

private:
    CrossfadeKind m_kind;
    size_t m_pos = 0;
};

// ================================================================ 4. Dynamics (AutoGate + Compressor + Limiter)
class DynamicsFx final : public AudioEffect {
public:
    DynamicsFx() : AudioEffect("afx.dynamics") {
        add("gate_enabled", "AutoGate", 0.0f, 0.0f, 1.0f, "");
        add("gate_threshold", "Gate Threshold", -50.0f, -90.0f, 0.0f, "dB");
        add("comp_enabled", "Compressor", 1.0f, 0.0f, 1.0f, "");
        add("comp_threshold", "Threshold", -18.0f, -60.0f, 0.0f, "dB");
        add("comp_ratio", "Ratio", 3.0f, 1.0f, 30.0f, ":1");
        add("comp_attack", "Attack", 10.0f, 0.1f, 200.0f, "ms");
        add("comp_release", "Release", 100.0f, 5.0f, 2000.0f, "ms");
        add("comp_auto", "Auto", 0.0f, 0.0f, 1.0f, "");
        add("comp_makeup", "Makeup", 2.0f, -12.0f, 24.0f, "dB");
        add("lim_enabled", "Limiter", 1.0f, 0.0f, 1.0f, "");
        add("lim_threshold", "Limiter Threshold", -1.0f, -24.0f, 0.0f, "dB");
        add("lim_soft_clip", "Soft Clip", 0.0f, 0.0f, 1.0f, "");
    }
    void reset(int, int) override {
        m_gateGain = 1.0f;
        m_compEnv = 0.0f;
        m_limGain = 1.0f;
    }
    void process(AudioBuffer& b, int sr) override {
        const bool gateOn = get("gate_enabled") > 0.5f;
        const float gateTh = db(get("gate_threshold"));
        const float gateAtt = coef(2.0f, sr), gateRel = coef(100.0f, sr);

        const bool compOn = get("comp_enabled") > 0.5f;
        const float compTh = get("comp_threshold");
        const float compRatio = std::max(1.0f, get("comp_ratio"));
        const float compAtt = coef(get("comp_attack"), sr);
        const float compRel = coef(get("comp_release"), sr);
        const bool autoMk = get("comp_auto") > 0.5f;
        const float autoDb = autoMk ? std::max(0.0f, -compTh * (1.0f - 1.0f / compRatio) * 0.5f) : 0.0f;
        const float compMk = db(get("comp_makeup") + autoDb);

        const bool limOn = get("lim_enabled") > 0.5f;
        const float limCeil = db(get("lim_threshold"));
        const float limRel = coef(60.0f, sr);
        const bool softClip = get("lim_soft_clip") > 0.5f;

        const int ch = b.channels();
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            float peak = 0.0f;
            for (int c = 0; c < ch; ++c) peak = std::max(peak, std::fabs(d[i * ch + c]));

            float g = 1.0f;
            if (gateOn) {
                const float target = peak >= gateTh ? 1.0f : 0.001f;
                const float cGate = target > m_gateGain ? gateAtt : gateRel;
                m_gateGain = target + cGate * (m_gateGain - target);
                g *= m_gateGain;
            }
            if (compOn) {
                const float inDb = toDb(peak * g);
                const float over = std::max(0.0f, inDb - compTh);
                const float gr = over * (1.0f - 1.0f / compRatio);
                const float cComp = gr > m_compEnv ? compAtt : compRel;
                m_compEnv = gr + cComp * (m_compEnv - gr);
                g *= db(-m_compEnv) * compMk;
            }
            for (int c = 0; c < ch; ++c) d[i * ch + c] *= g;

            if (limOn) {
                float postPeak = 0.0f;
                for (int c = 0; c < ch; ++c) postPeak = std::max(postPeak, std::fabs(d[i * ch + c]));
                const float target = postPeak > limCeil ? limCeil / postPeak : 1.0f;
                m_limGain = target < m_limGain ? target : target + limRel * (m_limGain - target);
                for (int c = 0; c < ch; ++c) {
                    float s = d[i * ch + c] * m_limGain;
                    if (softClip && limCeil > 1e-6f) {
                        s = limCeil * std::tanh(s / limCeil);
                    } else {
                        s = std::clamp(s, -limCeil, limCeil);
                    }
                    d[i * ch + c] = s;
                }
            }
        }
    }

private:
    float m_gateGain = 1.0f;
    float m_compEnv = 0.0f;
    float m_limGain = 1.0f;
};

// ================================================================ 5. Multiband Compressor (4-band LR4)
class MultibandCompressorFx final : public AudioEffect {
public:
    MultibandCompressorFx() : AudioEffect("afx.multiband_compressor") {
        add("preset", "Presets", 0.0f, 0.0f, 3.0f, "");
        add("b1_thresh", "Band 1 Threshold", -24.0f, -60.0f, 0.0f, "dB");
        add("b1_ratio", "Band 1 Ratio", 2.0f, 1.0f, 20.0f, ":1");
        add("b2_thresh", "Band 2 Threshold", -20.0f, -60.0f, 0.0f, "dB");
        add("b2_ratio", "Band 2 Ratio", 3.0f, 1.0f, 20.0f, ":1");
        add("b3_thresh", "Band 3 Threshold", -22.0f, -60.0f, 0.0f, "dB");
        add("b3_ratio", "Band 3 Ratio", 3.0f, 1.0f, 20.0f, ":1");
        add("b4_thresh", "Band 4 Threshold", -26.0f, -60.0f, 0.0f, "dB");
        add("b4_ratio", "Band 4 Ratio", 2.0f, 1.0f, 20.0f, ":1");
        add("output_gain", "Output Gain", 0.0f, -24.0f, 24.0f, "dB");
        add("limiter", "Limiter", 1.0f, 0.0f, 1.0f, "");
        add("brickwall", "Brickwall Limiter", 0.0f, 0.0f, 1.0f, "");
        // Added later. Every default is the number that was fixed in the code before, so a project saved without these
        // keys sounds as it did.
        add("x_low", "Crossover Low", 120.0f, 20.0f, 20000.0f, "Hz");
        add("x_mid", "Crossover Mid", 2000.0f, 20.0f, 20000.0f, "Hz");
        add("x_high", "Crossover High", 10000.0f, 20.0f, 20000.0f, "Hz");
        for (int k = 1; k <= 4; ++k) {
            const std::string key = "b" + std::to_string(k), name = "Band " + std::to_string(k);
            add(key + "_gain", name + " Gain", 0.0f, -30.0f, 30.0f, "dB");
            add(key + "_attack", name + " Attack", 10.0f, 0.1f, 500.0f, "ms");
            add(key + "_release", name + " Release", 120.0f, 5.0f, 5000.0f, "ms");
            add(key + "_solo", name + " Solo", 0.0f, 0.0f, 1.0f, "");
            add(key + "_bypass", name + " Bypass", 0.0f, 0.0f, 1.0f, "");
        }
        add("lim_thresh", "Limiter Threshold", 0.0f, -60.0f, 0.0f, "dB");
        add("lim_attack", "Limiter Attack", 0.0f, 0.0f, 500.0f, "ms");
        add("lim_release", "Limiter Release", 60.0f, 5.0f, 5000.0f, "ms");
        add("lim_margin", "Margin", 0.0f, -30.0f, 0.0f, "dB");
    }
    void reset(int, int ch) override {
        for (LR4Split* x : {&m_x1, &m_x2, &m_x3}) x->reset(ch);
        m_env.fill(0.0f);
        m_limGain = 1.0f;
    }
    void process(AudioBuffer& b, int sr) override {
        const float th[4] = {get("b1_thresh"), get("b2_thresh"), get("b3_thresh"), get("b4_thresh")};
        const float rat[4] = {std::max(1.0f, get("b1_ratio")), std::max(1.0f, get("b2_ratio")),
                              std::max(1.0f, get("b3_ratio")), std::max(1.0f, get("b4_ratio"))};
        // The crossovers stay in order whatever is asked for: a band can be squeezed to nothing, not turned inside out.
        const float low = get("x_low"), mid = std::max(low, get("x_mid")), high = std::max(mid, get("x_high"));
        m_x1.setup(low, sr);
        m_x2.setup(mid, sr);
        m_x3.setup(high, sr);
        float att[4], rel[4], makeup[4];
        bool bypass[4], solo[4];
        for (int k = 0; k < 4; ++k) {
            const std::string key = "b" + std::to_string(k + 1);
            att[k] = coef(get(key + "_attack"), sr);
            rel[k] = coef(get(key + "_release"), sr);
            makeup[k] = get(key + "_gain");
            bypass[k] = get(key + "_bypass") > 0.5f;
            solo[k] = get(key + "_solo") > 0.5f;
        }
        const bool anySolo = std::any_of(std::begin(solo), std::end(solo), [](bool s) { return s; });
        const float outG = db(get("output_gain"));
        const bool limOn = get("limiter") > 0.5f;
        const bool brickwall = get("brickwall") > 0.5f;
        const float ceil = db(get("lim_thresh") + (brickwall ? -0.1f : -0.5f));  // a little under what is asked for
        const float margin = db(get("lim_margin"));
        const float limAtt = coef(get("lim_attack"), sr), limRel = coef(get("lim_release"), sr);

        const int ch = b.channels();
        float* d = b.data();
        std::vector<float> bands(static_cast<size_t>(ch) * 4);
        for (size_t i = 0; i < b.frames(); ++i) {
            float bPeak[4] = {0, 0, 0, 0};
            for (int c = 0; c < ch; ++c) {
                const float x = d[i * ch + c];
                float b1 = 0, hi1 = 0, b2 = 0, hi2 = 0, b3 = 0, b4 = 0;
                m_x1.split(x, c, b1, hi1);
                m_x2.split(hi1, c, b2, hi2);
                m_x3.split(hi2, c, b3, b4);
                bands[static_cast<size_t>(c) * 4 + 0] = b1;
                bands[static_cast<size_t>(c) * 4 + 1] = b2;
                bands[static_cast<size_t>(c) * 4 + 2] = b3;
                bands[static_cast<size_t>(c) * 4 + 3] = b4;
                bPeak[0] = std::max(bPeak[0], std::fabs(b1));
                bPeak[1] = std::max(bPeak[1], std::fabs(b2));
                bPeak[2] = std::max(bPeak[2], std::fabs(b3));
                bPeak[3] = std::max(bPeak[3], std::fabs(b4));
            }
            float bGain[4];
            for (int k = 0; k < 4; ++k) {
                const float over = std::max(0.0f, toDb(bPeak[k]) - th[k]);
                const float gr = over * (1.0f - 1.0f / rat[k]);
                const float cEnv = gr > m_env[static_cast<size_t>(k)] ? att[k] : rel[k];
                m_env[static_cast<size_t>(k)] = gr + cEnv * (m_env[static_cast<size_t>(k)] - gr);
                bGain[k] = anySolo && !solo[k] ? 0.0f : bypass[k] ? 1.0f : db(makeup[k] - m_env[static_cast<size_t>(k)]);
            }
            float sumPeak = 0.0f;
            for (int c = 0; c < ch; ++c) {
                float y = 0.0f;
                for (int k = 0; k < 4; ++k) y += bands[static_cast<size_t>(c) * 4 + k] * bGain[k];
                y *= outG;
                d[i * ch + c] = y;
                sumPeak = std::max(sumPeak, std::fabs(y));
            }
            if (limOn || brickwall) {
                const float target = sumPeak > ceil ? ceil / sumPeak : 1.0f;
                m_limGain = target + (target < m_limGain ? limAtt : limRel) * (m_limGain - target);
                for (int c = 0; c < ch; ++c) {
                    float s = d[i * ch + c] * m_limGain;
                    if (brickwall) s = std::clamp(s, -ceil, ceil);
                    d[i * ch + c] = s * margin;
                }
            }
        }
    }

private:
    LR4Split m_x1, m_x2, m_x3;
    std::array<float, 4> m_env{};
    float m_limGain = 1.0f;
};

// ================================================================ 6. DeNoise (3-band adaptive noise-floor reduction)
class DeNoiseFx final : public AudioEffect {
public:
    DeNoiseFx() : AudioEffect("afx.denoise") {
        add("amount", "Amount", 40.0f, 0.0f, 100.0f, "%");
        add("focus", "Processing focus", 0.0f, 0.0f, 4.0f, "");
        add("gain", "Gain", 0.0f, -24.0f, 24.0f, "dB");
        add("noise_only", "Output noise only", 0.0f, 0.0f, 1.0f, "");
    }
    void reset(int sr, int ch) override {
        m_loSplit.setup(300.0f, sr); m_loSplit.reset(ch);
        m_hiSplit.setup(3500.0f, sr); m_hiSplit.reset(ch);
        m_fast.fill(1e-5f);
        m_floor.fill(0.05f);
        m_gain.fill(1.0f);
    }
    void process(AudioBuffer& b, int sr) override {
        const float amt = clamp01(get("amount") / 100.0f);
        const int focus = static_cast<int>(std::lround(get("focus")));
        const float outG = db(get("gain"));
        const bool noiseOnly = get("noise_only") > 0.5f;

        const float cFast = coef(12.0f, sr);
        const float cFloorDown = coef(40.0f, sr);
        const float cFloorUp = coef(1500.0f, sr);
        const float cGainAtt = coef(6.0f, sr);
        const float cGainRel = coef(45.0f, sr);

        const int ch = b.channels();
        float* d = b.data();
        std::vector<float> bands(static_cast<size_t>(ch) * 3);
        for (size_t i = 0; i < b.frames(); ++i) {
            float bPeak[3] = {0, 0, 0};
            for (int c = 0; c < ch; ++c) {
                const float x = d[i * ch + c];
                float lo = 0, hi1 = 0, mid = 0, hi = 0;
                m_loSplit.split(x, c, lo, hi1);
                m_hiSplit.split(hi1, c, mid, hi);
                bands[static_cast<size_t>(c) * 3 + 0] = lo;
                bands[static_cast<size_t>(c) * 3 + 1] = mid;
                bands[static_cast<size_t>(c) * 3 + 2] = hi;
                bPeak[0] = std::max(bPeak[0], std::fabs(lo));
                bPeak[1] = std::max(bPeak[1], std::fabs(mid));
                bPeak[2] = std::max(bPeak[2], std::fabs(hi));
            }
            for (int k = 0; k < 3; ++k) {
                const size_t ki = static_cast<size_t>(k);
                m_fast[ki] = bPeak[k] + cFast * (m_fast[ki] - bPeak[k]);
                // Noise floor tracks steady low-level noise smoothly without chasing loud speech peaks.
                const float cf = m_fast[ki] < m_floor[ki] ? cFloorDown : cFloorUp;
                m_floor[ki] = m_fast[ki] + cf * (m_floor[ki] - m_fast[ki]);
                const float snrDb = toDb(m_fast[ki] + 1e-9f) - toDb(m_floor[ki] + 1e-9f);
                // Signals within ~6 dB of the tracked steady floor are attenuated up to -28 dB * amount.
                const float noiseProb = clamp01(1.0f - (snrDb - 3.0f) / 10.0f);
                const float maxAttenDb = 28.0f * amt * bandFocusWeight(focus, k);
                const float target = db(-maxAttenDb * noiseProb);
                const float cg = target < m_gain[ki] ? cGainRel : cGainAtt;
                m_gain[ki] = target + cg * (m_gain[ki] - target);
            }
            for (int c = 0; c < ch; ++c) {
                const float raw = d[i * ch + c];
                float clean = 0.0f;
                for (int k = 0; k < 3; ++k)
                    clean += bands[static_cast<size_t>(c) * 3 + k] * m_gain[static_cast<size_t>(k)];
                d[i * ch + c] = (noiseOnly ? (raw - clean) : clean) * outG;
            }
        }
    }

private:
    LR4Split m_loSplit, m_hiSplit;
    std::array<float, 3> m_fast{}, m_floor{}, m_gain{};
};

// ================================================================ 7. DeReverb (3-band transient vs decay separator)
class DeReverbFx final : public AudioEffect {
public:
    DeReverbFx() : AudioEffect("afx.dereverb") {
        add("amount", "Amount", 50.0f, 0.0f, 100.0f, "%");
        add("focus", "Processing focus", 0.0f, 0.0f, 4.0f, "");
        add("gain", "Gain", 0.0f, -24.0f, 24.0f, "dB");
        add("auto_gain", "Auto gain", 1.0f, 0.0f, 1.0f, "");
    }
    void reset(int sr, int ch) override {
        m_loSplit.setup(300.0f, sr); m_loSplit.reset(ch);
        m_hiSplit.setup(3500.0f, sr); m_hiSplit.reset(ch);
        m_fast.fill(0.0f);
        m_slow.fill(0.0f);
        m_gain.fill(1.0f);
    }
    void process(AudioBuffer& b, int sr) override {
        const float amt = clamp01(get("amount") / 100.0f);
        const int focus = static_cast<int>(std::lround(get("focus")));
        const bool autoG = get("auto_gain") > 0.5f;
        const float outG = db(get("gain") + (autoG ? amt * 1.5f : 0.0f));

        const float cFastAtt = coef(4.0f, sr), cFastRel = coef(25.0f, sr);
        const float cSlowAtt = coef(20.0f, sr), cSlowRel = coef(320.0f, sr);
        const float cGAtt = coef(5.0f, sr), cGRel = coef(30.0f, sr);

        const int ch = b.channels();
        float* d = b.data();
        std::vector<float> bands(static_cast<size_t>(ch) * 3);
        for (size_t i = 0; i < b.frames(); ++i) {
            float bPeak[3] = {0, 0, 0};
            for (int c = 0; c < ch; ++c) {
                const float x = d[i * ch + c];
                float lo = 0, hi1 = 0, mid = 0, hi = 0;
                m_loSplit.split(x, c, lo, hi1);
                m_hiSplit.split(hi1, c, mid, hi);
                bands[static_cast<size_t>(c) * 3 + 0] = lo;
                bands[static_cast<size_t>(c) * 3 + 1] = mid;
                bands[static_cast<size_t>(c) * 3 + 2] = hi;
                bPeak[0] = std::max(bPeak[0], std::fabs(lo));
                bPeak[1] = std::max(bPeak[1], std::fabs(mid));
                bPeak[2] = std::max(bPeak[2], std::fabs(hi));
            }
            for (int k = 0; k < 3; ++k) {
                const size_t ki = static_cast<size_t>(k);
                const float cf = bPeak[k] > m_fast[ki] ? cFastAtt : cFastRel;
                m_fast[ki] = bPeak[k] + cf * (m_fast[ki] - bPeak[k]);
                const float cs = bPeak[k] > m_slow[ki] ? cSlowAtt : cSlowRel;
                m_slow[ki] = bPeak[k] + cs * (m_slow[ki] - bPeak[k]);
                // When slow reverberant tail exceeds fast direct sound, attenuate the tail.
                const float ratio = m_slow[ki] > 1e-7f ? clamp01(m_fast[ki] / m_slow[ki]) : 1.0f;
                const float tailFactor = 1.0f - ratio;
                const float attenDb = 24.0f * amt * bandFocusWeight(focus, k) * tailFactor;
                const float target = db(-attenDb);
                const float cg = target < m_gain[ki] ? cGRel : cGAtt;
                m_gain[ki] = target + cg * (m_gain[ki] - target);
            }
            for (int c = 0; c < ch; ++c) {
                float y = 0.0f;
                for (int k = 0; k < 3; ++k)
                    y += bands[static_cast<size_t>(c) * 3 + k] * m_gain[static_cast<size_t>(k)];
                d[i * ch + c] = y * outG;
            }
        }
    }

private:
    LR4Split m_loSplit, m_hiSplit;
    std::array<float, 3> m_fast{}, m_slow{}, m_gain{};
};

// ================================================================ 8. Enhance Speech (on-device dialogue cleanup)
class EnhanceSpeechFx final : public AudioEffect {
public:
    EnhanceSpeechFx() : AudioEffect("afx.enhance_speech") {
        add("mix", "Mix Amount", 70.0f, 0.0f, 100.0f, "%");
        add("reduce_background", "Reduce background", 1.0f, 0.0f, 1.0f, "");
        add("keep_breaths", "Keep breaths", 0.0f, 0.0f, 1.0f, "");
    }
    void reset(int sr, int ch) override {
        m_hp.setup(Biquad2::HighPass, 85.0f, 0.70710678f, 0.0f, sr);
        m_hp.reset(ch);
        m_presence.setup(Biquad2::Peak, 3000.0f, 1.1f, 2.5f, sr);
        m_presence.reset(ch);
        m_loSplit.setup(300.0f, sr); m_loSplit.reset(ch);
        m_hiSplit.setup(3500.0f, sr); m_hiSplit.reset(ch);
        m_fast.fill(1e-5f);
        m_floor.fill(0.05f);
        m_bgGain.fill(1.0f);
        m_breathGain = 1.0f;
        m_compEnv = 0.0f;
        m_limGain = 1.0f;
    }
    void process(AudioBuffer& b, int sr) override {
        const float mix = clamp01(get("mix") / 100.0f);
        if (mix <= 1e-4f) return;
        const bool reduceBg = get("reduce_background") > 0.5f;
        const bool keepBreaths = get("keep_breaths") > 0.5f;

        const float cFast = coef(12.0f, sr);
        const float cFloorDown = coef(40.0f, sr), cFloorUp = coef(1500.0f, sr);
        const float cBgAtt = coef(6.0f, sr), cBgRel = coef(40.0f, sr);
        const float cBrAtt = coef(5.0f, sr), cBrRel = coef(80.0f, sr);
        const float cCompAtt = coef(10.0f, sr), cCompRel = coef(120.0f, sr);
        const float cLimRel = coef(60.0f, sr);
        const float breathTh = db(-40.0f);
        const float ceil = db(-0.5f);

        const int ch = b.channels();
        float* d = b.data();
        std::vector<float> wet(static_cast<size_t>(ch));
        std::vector<float> bands(static_cast<size_t>(ch) * 3);
        for (size_t i = 0; i < b.frames(); ++i) {
            float bPeak[3] = {0, 0, 0};
            for (int c = 0; c < ch; ++c) {
                const float x = m_hp.tick(d[i * ch + c], c);
                float lo = 0, hi1 = 0, mid = 0, hi = 0;
                m_loSplit.split(x, c, lo, hi1);
                m_hiSplit.split(hi1, c, mid, hi);
                bands[static_cast<size_t>(c) * 3 + 0] = lo;
                bands[static_cast<size_t>(c) * 3 + 1] = mid;
                bands[static_cast<size_t>(c) * 3 + 2] = hi;
                bPeak[0] = std::max(bPeak[0], std::fabs(lo));
                bPeak[1] = std::max(bPeak[1], std::fabs(mid));
                bPeak[2] = std::max(bPeak[2], std::fabs(hi));
            }
            for (int k = 0; k < 3; ++k) {
                const size_t ki = static_cast<size_t>(k);
                m_fast[ki] = bPeak[k] + cFast * (m_fast[ki] - bPeak[k]);
                const float cf = m_fast[ki] < m_floor[ki] ? cFloorDown : cFloorUp;
                m_floor[ki] = m_fast[ki] + cf * (m_floor[ki] - m_fast[ki]);
                float target = 1.0f;
                if (reduceBg) {
                    const float snrDb = toDb(m_fast[ki] + 1e-9f) - toDb(m_floor[ki] + 1e-9f);
                    const float noiseProb = clamp01(1.0f - (snrDb - 3.0f) / 10.0f);
                    target = db(-22.0f * noiseProb);
                }
                const float cg = target < m_bgGain[ki] ? cBgRel : cBgAtt;
                m_bgGain[ki] = target + cg * (m_bgGain[ki] - target);
            }
            float postPeak = 0.0f;
            for (int c = 0; c < ch; ++c) {
                float y = 0.0f;
                for (int k = 0; k < 3; ++k)
                    y += bands[static_cast<size_t>(c) * 3 + k] * m_bgGain[static_cast<size_t>(k)];
                y = m_presence.tick(y, c);
                wet[static_cast<size_t>(c)] = y;
                postPeak = std::max(postPeak, std::fabs(y));
            }
            if (!keepBreaths) {
                const float bTarget = postPeak >= breathTh ? 1.0f : db(-18.0f);
                const float cb = bTarget > m_breathGain ? cBrAtt : cBrRel;
                m_breathGain = bTarget + cb * (m_breathGain - bTarget);
            } else {
                m_breathGain = 1.0f;
            }
            // Gentle dialogue leveling compressor + limiter.
            const float over = std::max(0.0f, toDb(postPeak * m_breathGain) - (-20.0f));
            const float gr = over * (1.0f - 1.0f / 2.5f);
            const float cc = gr > m_compEnv ? cCompAtt : cCompRel;
            m_compEnv = gr + cc * (m_compEnv - gr);
            const float lvlGain = m_breathGain * db(-m_compEnv + 3.0f);

            float limPeak = 0.0f;
            for (int c = 0; c < ch; ++c) {
                wet[static_cast<size_t>(c)] *= lvlGain;
                limPeak = std::max(limPeak, std::fabs(wet[static_cast<size_t>(c)]));
            }
            const float lTarget = limPeak > ceil ? ceil / limPeak : 1.0f;
            m_limGain = lTarget < m_limGain ? lTarget : lTarget + cLimRel * (m_limGain - lTarget);
            for (int c = 0; c < ch; ++c) {
                const float wSample = std::clamp(wet[static_cast<size_t>(c)] * m_limGain, -ceil, ceil);
                d[i * ch + c] = lerp(d[i * ch + c], wSample, mix);
            }
        }
    }

private:
    Biquad2 m_hp, m_presence;
    LR4Split m_loSplit, m_hiSplit;
    std::array<float, 3> m_fast{}, m_floor{}, m_bgGain{};
    float m_breathGain = 1.0f;
    float m_compEnv = 0.0f;
    float m_limGain = 1.0f;
};

template <typename T> std::function<AudioEffectPtr()> mk() { return [] { return std::make_shared<T>(); }; }

} // namespace

void audioTransitionGains(const std::string& type, float t, float& outGain, float& inGain) {
    t = clamp01(t);
    if (type == "atrans.constant_gain") {
        outGain = 1.0f - t;
        inGain = t;
    } else if (type == "atrans.exponential_fade") {
        constexpr float kExp = 4.60517019f;
        const float denom = std::exp(kExp) - 1.0f;
        outGain = (std::exp(kExp * (1.0f - t)) - 1.0f) / denom;
        inGain = (std::exp(kExp * t) - 1.0f) / denom;
    } else {
        // Default / Constant Power: equal-power cos/sin crossfade
        outGain = std::cos(0.5f * kPi * t);
        inGain = std::sin(0.5f * kPi * t);
    }
}

void registerAudioEffectsBatch3(AudioEffectRegistry& reg) {
    auto A = [&](std::string t, std::string n, std::string cat, std::string adobe, std::function<AudioEffectPtr()> f) {
        reg.add({std::move(t), std::move(n), std::move(cat), std::move(adobe), std::move(f)});
    };
    const std::string xfade = "Crossfade";
    const std::string amp = "Amplitude and Compression";
    const std::string nr = "Noise Reduction/Restoration";

    A("atrans.constant_gain", "Constant Gain", xfade, "Constant Gain",
      [] { return std::make_shared<AudioCrossfadeFx>("atrans.constant_gain", CrossfadeKind::ConstantGain); });
    A("atrans.constant_power", "Constant Power", xfade, "Constant Power",
      [] { return std::make_shared<AudioCrossfadeFx>("atrans.constant_power", CrossfadeKind::ConstantPower); });
    A("atrans.exponential_fade", "Exponential Fade", xfade, "Exponential Fade",
      [] { return std::make_shared<AudioCrossfadeFx>("atrans.exponential_fade", CrossfadeKind::ExponentialFade); });

    A("afx.dynamics", "Dynamics", amp, "Dynamics", mk<DynamicsFx>());
    A("afx.multiband_compressor", "Multiband Compressor", amp, "Multiband Compressor", mk<MultibandCompressorFx>());
    A("afx.denoise", "DeNoise", nr, "DeNoise", mk<DeNoiseFx>());
    A("afx.dereverb", "DeReverb", nr, "DeReverb", mk<DeReverbFx>());
    A("afx.enhance_speech", "Enhance Speech", nr, "Enhance Speech", mk<EnhanceSpeechFx>());
}

} // namespace qd
