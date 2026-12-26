// Draft Core engine (EffectDraft Suite) - audio effects library.
#include "qd/audio/AudioEffects.h"
#include "qd/audio/FilterRun.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>

#include "qd/core/Log.h"
#include "qd/core/Math.h"

namespace qd {

// ---------------------------------------------------------------- base
void AudioEffect::run(AudioBuffer& buf, int sampleRate, int64_t startSample, Time localTime) {
    if (!m_enabled || buf.frames() == 0) return;
    for (auto& [k, p] : m_params) m_now[k] = p.value.valueAt(localTime);
    m_start = startSample;
    if (startSample != m_expectedNext || sampleRate != m_sr || buf.channels() != m_ch) {
        m_sr = sampleRate;
        m_ch = buf.channels();
        reset(sampleRate, buf.channels());
    }
    process(buf, sampleRate);
    m_expectedNext = startSample + static_cast<int64_t>(buf.frames());
}

float AudioEffect::get(const std::string& key) const {
    if (auto it = m_now.find(key); it != m_now.end()) return it->second;
    auto p = m_params.find(key);
    return p != m_params.end() ? p->second.value.staticValue() : 0.0f;
}

float AudioEffect::most(const std::string& key) const {
    const auto p = m_params.find(key);
    if (p == m_params.end()) return 0.0f;
    const auto& value = p->second.value;
    if (!value.isAnimated()) return value.staticValue();
    float top = value.keyframes().front().value;
    for (const auto& k : value.keyframes()) top = std::max(top, k.value);
    return top;
}

AudioParam& AudioEffect::add(const std::string& key, std::string label, float def, float mn, float mx, std::string unit) {
    AudioParam& p = m_params[key];
    if (p.order == 0) p.order = static_cast<int>(m_params.size());
    p.label = std::move(label);
    p.unit = std::move(unit);
    p.minValue = mn;
    p.maxValue = mx;
    p.value.set(def);
    return p;
}

Json AudioEffect::toJson() const {
    Json j = Json::object();
    j["id"] = Json(m_id);
    j["type"] = m_type;
    j["enabled"] = m_enabled;
    Json ps = Json::object();
    for (const auto& [k, p] : m_params) ps[k] = p.value.toJson();
    j["params"] = std::move(ps);
    return j;
}

void AudioEffect::fromJson(const Json& j) {
    m_id = j.at("id").asU64(m_id);
    m_enabled = j.at("enabled").asBool(true);
    for (const auto& [k, pj] : j.at("params").asObject())
        if (auto it = m_params.find(k); it != m_params.end()) it->second.value.fromJson(pj);
}

double chainTailSeconds(const std::vector<AudioEffectPtr>& chain) {
    double tail = 0;
    for (const auto& fx : chain)
        if (fx->enabled()) tail += std::max(0.0, fx->tailSeconds());
    return std::min(tail, 30.0);
}

void runAudioChain(const std::vector<AudioEffectPtr>& chain, AudioBuffer& buf, int sr, int64_t start, Time lt) {
    for (const auto& fx : chain) fx->run(buf, sr, start, lt);
}

namespace {

float db(float v) { return std::pow(10.0f, v / 20.0f); }
float toDb(float g) { return g > 1e-9f ? 20.0f * std::log10(g) : -180.0f; }
float coef(float ms, int sr) { return ms <= 0 ? 0.0f : std::exp(-1.0f / (0.001f * ms * sr)); }

// RBJ "Audio EQ Cookbook" biquad, transposed direct form II.
struct Biquad {
    enum Type { LowPass, HighPass, BandPass, Notch, Peak, LowShelf, HighShelf };
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::vector<float> z1, z2;
    void setup(Type t, float f, float q, float gainDb, int sr) {
        f = std::clamp(f, 10.0f, sr * 0.49f);
        q = std::max(q, 0.05f);
        const float A = std::pow(10.0f, gainDb / 40.0f), w = 2 * kPi * f / sr, cs = std::cos(w), sn = std::sin(w);
        const float alpha = sn / (2 * q);
        float a0 = 1;
        switch (t) {
            case LowPass: b0 = (1 - cs) / 2; b1 = 1 - cs; b2 = (1 - cs) / 2; a0 = 1 + alpha; a1 = -2 * cs; a2 = 1 - alpha; break;
            case HighPass: b0 = (1 + cs) / 2; b1 = -(1 + cs); b2 = (1 + cs) / 2; a0 = 1 + alpha; a1 = -2 * cs; a2 = 1 - alpha; break;
            case BandPass: b0 = alpha; b1 = 0; b2 = -alpha; a0 = 1 + alpha; a1 = -2 * cs; a2 = 1 - alpha; break;
            case Notch: b0 = 1; b1 = -2 * cs; b2 = 1; a0 = 1 + alpha; a1 = -2 * cs; a2 = 1 - alpha; break;
            case Peak: b0 = 1 + alpha * A; b1 = -2 * cs; b2 = 1 - alpha * A; a0 = 1 + alpha / A; a1 = -2 * cs; a2 = 1 - alpha / A; break;
            case LowShelf: {
                float s = 2 * std::sqrt(A) * alpha;
                b0 = A * ((A + 1) - (A - 1) * cs + s); b1 = 2 * A * ((A - 1) - (A + 1) * cs); b2 = A * ((A + 1) - (A - 1) * cs - s);
                a0 = (A + 1) + (A - 1) * cs + s; a1 = -2 * ((A - 1) + (A + 1) * cs); a2 = (A + 1) + (A - 1) * cs - s;
                break;
            }
            case HighShelf: {
                float s = 2 * std::sqrt(A) * alpha;
                b0 = A * ((A + 1) + (A - 1) * cs + s); b1 = -2 * A * ((A - 1) + (A + 1) * cs); b2 = A * ((A + 1) + (A - 1) * cs - s);
                a0 = (A + 1) - (A - 1) * cs + s; a1 = 2 * ((A - 1) - (A + 1) * cs); a2 = (A + 1) - (A - 1) * cs - s;
                break;
            }
        }
        b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
    }
    void reset(int ch) { z1.assign(static_cast<size_t>(ch), 0); z2.assign(static_cast<size_t>(ch), 0); }
    float tick(float x, int c) {
        float y = b0 * x + z1[static_cast<size_t>(c)];
        z1[static_cast<size_t>(c)] = b1 * x - a1 * y + z2[static_cast<size_t>(c)];
        z2[static_cast<size_t>(c)] = b2 * x - a2 * y;
        return y;
    }
    void run(AudioBuffer& b) {
        if (z1.size() != static_cast<size_t>(b.channels())) reset(b.channels());
        const int ch = b.channels();
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i)
            for (int c = 0; c < ch; ++c) d[i * ch + c] = tick(d[i * ch + c], c);
    }
};

// ================================================================ Amplitude & Compression
class AmplifyFx final : public AudioEffect {
public:
    AmplifyFx() : AudioEffect("afx.amplify") { add("gain", "Gain", 0, -60, 24, "dB"); }
    void reset(int, int) override {}
    void process(AudioBuffer& b, int) override { float g = db(get("gain")); for (float& s : b.samples()) s *= g; }
};

class ChannelVolumeFx final : public AudioEffect {
public:
    ChannelVolumeFx() : AudioEffect("afx.channel_volume") { add("left", "Left", 0, -60, 24, "dB"); add("right", "Right", 0, -60, 24, "dB"); }
    void reset(int, int) override {}
    void process(AudioBuffer& b, int) override {
        if (b.channels() < 2) return;
        float gl = db(get("left")), gr = db(get("right"));
        for (size_t i = 0; i < b.frames(); ++i) { b.data()[i * 2] *= gl; b.data()[i * 2 + 1] *= gr; }
    }
};

// Feed-forward compressor with soft knee, linked stereo detection.
class CompressorFx final : public AudioEffect {
public:
    CompressorFx() : AudioEffect("afx.compressor") {
        add("threshold", "Threshold", -18, -60, 0, "dB");
        add("ratio", "Ratio", 4, 1, 30, ":1");
        add("attack", "Attack", 10, 0.1f, 200, "ms");
        add("release", "Release", 120, 5, 2000, "ms");
        add("knee", "Knee", 6, 0, 24, "dB");
        add("makeup", "Make-up Gain", 0, -12, 36, "dB");
    }
    void reset(int, int) override { m_env = 0; }
    void process(AudioBuffer& b, int sr) override {
        const float th = get("threshold"), ratio = get("ratio"), knee = get("knee"), mk = db(get("makeup"));
        const float ca = coef(get("attack"), sr), cr = coef(get("release"), sr);
        const int ch = b.channels();
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            float peak = 0;
            for (int c = 0; c < ch; ++c) peak = std::max(peak, std::fabs(d[i * ch + c]));
            float in = toDb(peak), over = in - th, gr = 0;
            if (2 * over > knee) gr = over * (1 - 1 / ratio);
            else if (2 * std::fabs(over) <= knee && knee > 0) gr = (1 - 1 / ratio) * (over + knee / 2) * (over + knee / 2) / (2 * knee);
            float c2 = gr > m_env ? ca : cr;
            m_env = gr + c2 * (m_env - gr);
            float g = db(-m_env) * mk;
            for (int c = 0; c < ch; ++c) d[i * ch + c] *= g;
        }
    }
private:
    float m_env = 0; // gain reduction in dB
};

// The loudest of the last `span` values, in constant time for each one that comes in: a queue that only falls.
class SlidingMax {
public:
    void reset(size_t span) {
        m_span = std::max<size_t>(1, span);
        m_ring.assign(m_span, {});
        m_first = m_count = 0;
        m_now = 0;
    }
    float push(float v) {
        if (m_count && m_now - m_ring[m_first].at >= m_span) drop();
        while (m_count && m_ring[(m_first + m_count - 1) % m_span].value <= v) --m_count;
        m_ring[(m_first + m_count++) % m_span] = {v, m_now++};
        return m_ring[m_first].value;
    }
private:
    struct Held { float value = 0; size_t at = 0; };
    void drop() { m_first = (m_first + 1) % m_span; --m_count; }
    std::vector<Held> m_ring;
    size_t m_span = 1, m_first = 0, m_count = 0, m_now = 0;
};

// What the wave reaches between its samples: 4x oversampling with a 12-tap windowed sinc for each quarter.
class BetweenSamples {
public:
    static constexpr size_t kTaps = 12, kLate = kTaps / 2;  // the answer is about the sample kLate ago
    float push(float x) {
        std::copy_backward(m_x.begin(), m_x.end() - 1, m_x.end());
        m_x[0] = x;
        float peak = std::fabs(m_x[kLate]);
        for (const auto& phase : coefficients()) {
            float y = 0;
            for (size_t k = 0; k < kTaps; ++k) y += phase[k] * m_x[k];
            peak = std::max(peak, std::fabs(y));
        }
        return peak;
    }
private:
    using Phases = std::array<std::array<float, kTaps>, 3>;
    static const Phases& coefficients() {
        static const Phases h = [] {
            Phases out{};
            for (size_t p = 0; p < out.size(); ++p) {
                double sum = 0;
                std::array<double, kTaps> t{};
                for (size_t k = 0; k < kTaps; ++k) {
                    const double x = static_cast<double>(k) - static_cast<double>(kLate) + 0.25 * static_cast<double>(p + 1);
                    const double w = std::cos(0.5 * kPi * x / (static_cast<double>(kLate) + 0.5));
                    t[k] = std::sin(kPi * x) / (kPi * x) * w * w;
                    sum += t[k];
                }
                for (size_t k = 0; k < kTaps; ++k) out[p][k] = static_cast<float>(t[k] / sum);
            }
            return out;
        }();
        return h;
    }
    std::array<float, kTaps> m_x{};
};

// Look-ahead brickwall limiter. True Peak also holds down what the wave reaches between samples, and there the gain
// comes down along a ramp as long as the look-ahead: a gain that falls in one step makes new peaks between samples.
class LimiterFx final : public AudioEffect {
public:
    LimiterFx() : AudioEffect("afx.hard_limiter") {
        add("ceiling", "Maximum Amplitude", -0.3f, -60, 0, "dB");
        add("lookahead", "Look-Ahead Time", 5, 0.5f, 20, "ms");
        add("release", "Release Time", 80, 5, 1000, "ms");
        add("inputBoost", "Input Boost", 0, -50, 50, "dB");
        add("truePeak", "True Peak", 0, 0, 1);
        add("link", "Link Channels", 1, 0, 1);
    }
    void reset(int sr, int ch) override {
        m_la = std::max<size_t>(1, static_cast<size_t>(get("lookahead") * 0.001f * sr));
        m_delay.assign(m_la * static_cast<size_t>(ch), 0.0f);
        m_pos = 0;
        m_true = get("truePeak") > 0.5f && m_la > 2 * BetweenSamples::kLate;
        m_ramp = m_true ? m_la - BetweenSamples::kLate - 1 : 0;
        m_between.assign(static_cast<size_t>(ch), {});
        m_side.assign(static_cast<size_t>(ch), {});
        for (Side& s : m_side) {
            s.loudest.reset(m_true ? m_la + 1 : m_la);
            s.ramp.assign(m_ramp, 1.0f);
            s.sum = static_cast<double>(m_ramp);
        }
    }
    void process(AudioBuffer& b, int sr) override {
        if ((get("truePeak") > 0.5f) != m_true && m_la > 2 * BetweenSamples::kLate) reset(sr, b.channels());
        const float ceil = db(get("ceiling")), boost = db(get("inputBoost")), cr = coef(get("release"), sr);
        // A hair under the ceiling, which is what a 4x reading can miss of a peak between its own points.
        const float aim = m_true ? ceil * 0.985f : ceil;
        const bool link = get("link") > 0.5f;
        const int ch = b.channels();
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            float all = 0;
            for (int c = 0; c < ch; ++c) {
                const float x = d[i * ch + c] * boost;
                Side& s = m_side[static_cast<size_t>(c)];
                s.peak = m_true ? m_between[static_cast<size_t>(c)].push(x) : std::fabs(x);
                all = std::max(all, s.peak);
            }
            for (int c = 0; c < ch; ++c) {
                Side& s = m_side[static_cast<size_t>(c)];
                const float g = step(s, link ? all : s.peak, aim, cr);
                float delayed = m_delay[m_pos * ch + c];
                m_delay[m_pos * ch + c] = d[i * ch + c] * boost;
                d[i * ch + c] = std::clamp(delayed * g, -ceil, ceil);
            }
            m_pos = (m_pos + 1) % m_la;
        }
    }
private:
    struct Side {  // one channel; linked, all of them are given the same peak and come to the same gain
        SlidingMax loudest;
        std::vector<float> ramp;
        double sum = 0;
        size_t at = 0;
        float gain = 1, peak = 0;
    };
    static float step(Side& s, float peak, float ceil, float release) {
        const float most = s.loudest.push(peak);
        const float target = most > ceil ? ceil / most : 1.0f;
        s.gain = target < s.gain ? target : target + release * (s.gain - target);  // the look-ahead covers the attack
        if (s.ramp.empty()) return s.gain;
        s.sum += static_cast<double>(s.gain) - static_cast<double>(s.ramp[s.at]);
        s.ramp[s.at] = s.gain;
        s.at = (s.at + 1) % s.ramp.size();
        return static_cast<float>(s.sum / static_cast<double>(s.ramp.size()));
    }
    size_t m_la = 1, m_pos = 0, m_ramp = 0;
    bool m_true = false;
    std::vector<float> m_delay;
    std::vector<BetweenSamples> m_between;
    std::vector<Side> m_side;
};

class NoiseGateFx final : public AudioEffect {
public:
    NoiseGateFx() : AudioEffect("afx.noise_gate") {
        add("threshold", "Threshold", -45, -90, 0, "dB");
        add("attack", "Attack", 2, 0.1f, 100, "ms");
        add("hold", "Hold", 50, 0, 1000, "ms");
        add("release", "Release", 150, 5, 2000, "ms");
        add("range", "Range", -80, -100, 0, "dB");
    }
    void reset(int, int) override { m_gain = 0; m_hold = 0; }
    void process(AudioBuffer& b, int sr) override {
        const float th = db(get("threshold")), floor = db(get("range"));
        const float ca = coef(get("attack"), sr), cr = coef(get("release"), sr);
        const int holdN = static_cast<int>(get("hold") * 0.001f * sr), ch = b.channels();
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            float peak = 0;
            for (int c = 0; c < ch; ++c) peak = std::max(peak, std::fabs(d[i * ch + c]));
            float target;
            if (peak >= th) { target = 1; m_hold = holdN; }
            else if (m_hold > 0) { target = 1; --m_hold; }
            else target = 0;
            float c2 = target > m_gain ? ca : cr;
            m_gain = target + c2 * (m_gain - target);
            float g = floor + (1 - floor) * m_gain;
            for (int c = 0; c < ch; ++c) d[i * ch + c] *= g;
        }
    }
private:
    float m_gain = 0;
    int m_hold = 0;
};

class DeEsserFx final : public AudioEffect {
public:
    DeEsserFx() : AudioEffect("afx.deesser") {
        add("frequency", "Center Frequency", 6500, 2000, 12000, "Hz");
        add("threshold", "Threshold", -30, -60, 0, "dB");
        add("amount", "Max Reduction", 8, 0, 24, "dB");
    }
    void reset(int, int ch) override { m_det.reset(ch); m_env = 0; }
    void process(AudioBuffer& b, int sr) override {
        m_det.setup(Biquad::BandPass, get("frequency"), 1.5f, 0, sr);
        const float th = get("threshold"), mx = get("amount"), cr = coef(60, sr), ca = coef(1, sr);
        const int ch = b.channels();
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            float sib = 0;
            for (int c = 0; c < ch; ++c) sib = std::max(sib, std::fabs(m_det.tick(d[i * ch + c], c)));
            float over = std::max(0.0f, toDb(sib) - th);
            float gr = std::min(mx, over);
            m_env = gr + (gr > m_env ? ca : cr) * (m_env - gr);
            float g = db(-m_env);
            for (int c = 0; c < ch; ++c) d[i * ch + c] *= g;
        }
    }
private:
    Biquad m_det;
    float m_env = 0;
};

// ================================================================ Filter & EQ
class FilterFx final : public AudioEffect {
public:
    FilterFx(std::string type, Biquad::Type t, float freq, bool hasGain, bool hasQ)
        : AudioEffect(std::move(type)), m_t(t) {
        add("frequency", "Cutoff", freq, 20, 20000, "Hz");
        if (hasQ) add("q", "Q", 0.707f, 0.1f, 20);
        if (hasGain) add("gain", "Gain", 0, -24, 24, "dB");
    }
    void reset(int, int ch) override { m_f.reset(ch); }
    void process(AudioBuffer& b, int sr) override {
        float q = params().count("q") ? get("q") : 0.707f;
        m_f.setup(m_t, get("frequency"), q, params().count("gain") ? get("gain") : 0, sr);
        m_f.run(b);
    }
private:
    Biquad::Type m_t;
    Biquad m_f;
};

class ParametricEqFx final : public AudioEffect {
public:
    ParametricEqFx() : AudioEffect("afx.parametric_eq") {
        add("lowFreq", "Low Shelf Freq", 100, 20, 1000, "Hz"); add("lowGain", "Low Shelf Gain", 0, -24, 24, "dB");
        const float freq[5] = {400, 1500, 5000, 200, 10000};
        for (int i = 1; i <= 5; ++i) {
            std::string n = std::to_string(i);
            add("p" + n + "Freq", "Band " + n + " Freq", freq[i - 1], 20, 20000, "Hz");
            add("p" + n + "Gain", "Band " + n + " Gain", 0, -24, 24, "dB");
            add("p" + n + "Q", "Band " + n + " Q", 1, 0.1f, 20);
        }
        add("highFreq", "High Shelf Freq", 8000, 1000, 20000, "Hz"); add("highGain", "High Shelf Gain", 0, -24, 24, "dB");
        add("output", "Output Gain", 0, -24, 24, "dB");
        add("hpFreq", "Highpass Freq", 40, 20, 20000, "Hz"); add("hpSlope", "Highpass Slope", 2, 1, 4);
        add("lpFreq", "Lowpass Freq", 16000, 20, 20000, "Hz"); add("lpSlope", "Lowpass Slope", 2, 1, 4);
        add("hp_on", "Highpass", 0, 0, 1); add("low_on", "Low Shelf", 1, 0, 1);
        for (int i = 1; i <= 5; ++i) add("p" + std::to_string(i) + "_on", "Band " + std::to_string(i), 1, 0, 1);
        add("high_on", "High Shelf", 1, 0, 1); add("lp_on", "Lowpass", 0, 0, 1);
    }
    void reset(int, int ch) override { m_run.reset(ch); }
    void process(AudioBuffer& b, int sr) override {
        m_run.set(audio::parametricSections([this](const std::string& k) { return get(k); }, sr));
        m_run.run(b);
        float g = db(get("output"));
        for (float& s : b.samples()) s *= g;
    }
private:
    audio::SectionRun m_run;
};

class HumRemoverFx final : public AudioEffect {
public:
    HumRemoverFx() : AudioEffect("afx.hum_remover") {
        add("frequency", "Frequency", 50, 40, 70, "Hz");
        add("harmonics", "Number of Harmonics", 4, 1, 8);
    }
    void reset(int, int ch) override { for (auto& f : m_f) f.reset(ch); }
    void process(AudioBuffer& b, int sr) override {
        int n = std::clamp(int(get("harmonics")), 1, 8);
        for (int h = 0; h < n; ++h) {
            m_f[h].setup(Biquad::Notch, get("frequency") * (h + 1), 30.0f, 0, sr);
            m_f[h].run(b);
        }
    }
private:
    Biquad m_f[8];
};

// ================================================================ Delay & Echo
class DelayFx final : public AudioEffect {
public:
    DelayFx() : AudioEffect("afx.delay") {
        add("time", "Delay Time", 350, 1, 3000, "ms");
        add("feedback", "Feedback", 35, 0, 95, "%");
        add("mix", "Mix", 30, 0, 100, "%");
    }
    // Until the echoes are 60 dB down.
    double tailSeconds() const override {
        const double fb = std::clamp(most("feedback") / 100.0, 0.0, 0.95), each = most("time") / 1000.0;
        return std::min(20.0, each * (1.0 + (fb > 0.001 ? std::ceil(std::log(0.001) / std::log(fb)) : 0.0)));
    }
    void reset(int sr, int ch) override { m_buf.assign(static_cast<size_t>(sr * 3.1) * ch, 0.0f); m_pos = 0; }
    void process(AudioBuffer& b, int sr) override {
        const int ch = b.channels();
        const size_t len = m_buf.size() / ch;
        const size_t dl = std::clamp<size_t>(static_cast<size_t>(get("time") * 0.001f * sr), 1, len - 1);
        const float fb = get("feedback") / 100, mix = get("mix") / 100;
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            size_t rp = (m_pos + len - dl) % len;
            for (int c = 0; c < ch; ++c) {
                float dry = d[i * ch + c], wet = m_buf[rp * ch + c];
                m_buf[m_pos * ch + c] = dry + wet * fb;
                d[i * ch + c] = dry * (1 - mix) + wet * mix;
            }
            m_pos = (m_pos + 1) % len;
        }
    }
private:
    std::vector<float> m_buf;
    size_t m_pos = 0;
};

// ================================================================ Modulation
class ModDelayFx : public AudioEffect {
public:
    ModDelayFx(std::string type, float baseMs, float depthMs, float rate, float fb, float mix) : AudioEffect(std::move(type)) {
        add("rate", "Speed", rate, 0.05f, 10, "Hz");
        add("depth", "Depth", depthMs, 0, 20, "ms");
        add("delay", "Delay", baseMs, 0.1f, 40, "ms");
        add("feedback", "Feedback", fb, -95, 95, "%");
        add("mix", "Mix", mix, 0, 100, "%");
    }
    void reset(int sr, int ch) override { m_buf.assign(static_cast<size_t>(sr * 0.1) * ch, 0.0f); m_pos = 0; m_phase = 0; }
    void process(AudioBuffer& b, int sr) override {
        const int ch = b.channels();
        const size_t len = m_buf.size() / ch;
        const float rate = get("rate"), depth = get("depth") * 0.001f * sr, base = get("delay") * 0.001f * sr;
        const float fb = get("feedback") / 100, mix = get("mix") / 100;
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            for (int c = 0; c < ch; ++c) {
                float ph = m_phase + (c == 1 ? 0.25f : 0.0f); // stereo spread
                float dl = std::clamp(base + depth * 0.5f * (1 + std::sin(2 * kPi * ph)), 1.0f, float(len - 2));
                float rp = float(m_pos) - dl;
                while (rp < 0) rp += float(len);
                size_t i0 = static_cast<size_t>(rp) % len, i1 = (i0 + 1) % len;
                float fr = rp - std::floor(rp);
                float wet = m_buf[i0 * ch + c] * (1 - fr) + m_buf[i1 * ch + c] * fr;
                float dry = d[i * ch + c];
                m_buf[m_pos * ch + c] = dry + wet * fb;
                d[i * ch + c] = dry * (1 - mix) + wet * mix;
            }
            m_pos = (m_pos + 1) % len;
            m_phase += rate / sr;
            if (m_phase >= 1) m_phase -= 1;
        }
    }
private:
    std::vector<float> m_buf;
    size_t m_pos = 0;
    float m_phase = 0;
};

class PhaserFx final : public AudioEffect {
public:
    PhaserFx() : AudioEffect("afx.phaser") {
        add("rate", "Speed", 0.5f, 0.05f, 10, "Hz");
        add("depth", "Depth", 70, 0, 100, "%");
        add("feedback", "Feedback", 40, 0, 95, "%");
        add("mix", "Mix", 50, 0, 100, "%");
    }
    void reset(int, int ch) override { m_z.assign(static_cast<size_t>(ch) * 6, 0.0f); m_fb.assign(static_cast<size_t>(ch), 0.0f); m_phase = 0; }
    void process(AudioBuffer& b, int sr) override {
        const int ch = b.channels();
        const float rate = get("rate"), depth = get("depth") / 100, fb = get("feedback") / 100, mix = get("mix") / 100;
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            float lfo = 0.5f * (1 + std::sin(2 * kPi * m_phase));
            float f = 200.0f * std::pow(20.0f, lfo * depth); // 200 Hz .. 4 kHz sweep
            float t = std::tan(kPi * f / sr), a = (t - 1) / (t + 1);
            for (int c = 0; c < ch; ++c) {
                float x = d[i * ch + c] + m_fb[c] * fb;
                for (int s = 0; s < 6; ++s) { // 6 first-order allpass stages
                    float& z = m_z[c * 6 + s];
                    float y = a * x + z;
                    z = x - a * y;
                    x = y;
                }
                m_fb[c] = x;
                d[i * ch + c] = d[i * ch + c] * (1 - mix) + x * mix;
            }
            m_phase += rate / sr;
            if (m_phase >= 1) m_phase -= 1;
        }
    }
private:
    std::vector<float> m_z, m_fb;
    float m_phase = 0;
};

class TremoloFx final : public AudioEffect {
public:
    TremoloFx() : AudioEffect("afx.tremolo") { add("rate", "Speed", 5, 0.1f, 20, "Hz"); add("depth", "Depth", 50, 0, 100, "%"); }
    void reset(int, int) override { m_phase = 0; }
    void process(AudioBuffer& b, int sr) override {
        const int ch = b.channels();
        const float rate = get("rate"), depth = get("depth") / 100;
        for (size_t i = 0; i < b.frames(); ++i) {
            float g = 1 - depth * 0.5f * (1 + std::sin(2 * kPi * m_phase));
            for (int c = 0; c < ch; ++c) b.data()[i * ch + c] *= g;
            m_phase += rate / sr;
            if (m_phase >= 1) m_phase -= 1;
        }
    }
private:
    float m_phase = 0;
};

// ================================================================ Reverb (Freeverb topology)
class ReverbFx final : public AudioEffect {
public:
    ReverbFx() : AudioEffect("afx.studio_reverb") {
        add("roomSize", "Room Size", 60, 0, 100, "%");
        add("damping", "High Frequency Damping", 40, 0, 100, "%");
        add("width", "Stereo Width", 100, 0, 100, "%");
        add("predelay", "Pre-Delay", 10, 0, 200, "ms");
        add("mix", "Wet", 25, 0, 100, "%");
    }
    double tailSeconds() const override { return 6.0; }
    void reset(int sr, int) override {
        static const int combs[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
        static const int aps[4] = {556, 441, 341, 225};
        const float sc = sr / 44100.0f;
        for (int s = 0; s < 2; ++s) {
            for (int k = 0; k < 8; ++k) { m_comb[s][k].assign(static_cast<size_t>((combs[k] + s * 23) * sc), 0); m_cpos[s][k] = 0; m_store[s][k] = 0; }
            for (int k = 0; k < 4; ++k) { m_ap[s][k].assign(static_cast<size_t>((aps[k] + s * 23) * sc), 0); m_apos[s][k] = 0; }
        }
        m_pre.assign(static_cast<size_t>(sr * 0.21) * 2, 0);
        m_ppos = 0;
    }
    void process(AudioBuffer& b, int sr) override {
        const int ch = b.channels();
        const float room = 0.7f + get("roomSize") / 100 * 0.28f, damp = get("damping") / 100 * 0.4f;
        const float wet = get("mix") / 100, width = get("width") / 100;
        const float w1 = wet * (width / 2 + 0.5f), w2 = wet * ((1 - width) / 2);
        const size_t plen = m_pre.size() / 2, pd = std::min(plen - 1, static_cast<size_t>(get("predelay") * 0.001f * sr));
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            float inL = d[i * ch], inR = ch > 1 ? d[i * ch + 1] : inL;
            m_pre[m_ppos * 2] = inL; m_pre[m_ppos * 2 + 1] = inR;
            size_t rp = (m_ppos + plen - pd) % plen;
            float input = (m_pre[rp * 2] + m_pre[rp * 2 + 1]) * 0.015f;
            m_ppos = (m_ppos + 1) % plen;
            float out[2] = {0, 0};
            for (int s = 0; s < 2; ++s) {
                for (int k = 0; k < 8; ++k) {
                    auto& buf = m_comb[s][k];
                    size_t& p = m_cpos[s][k];
                    float y = buf[p];
                    m_store[s][k] = y * (1 - damp) + m_store[s][k] * damp;
                    buf[p] = input + m_store[s][k] * room;
                    p = (p + 1) % buf.size();
                    out[s] += y;
                }
                for (int k = 0; k < 4; ++k) {
                    auto& buf = m_ap[s][k];
                    size_t& p = m_apos[s][k];
                    float bo = buf[p];
                    buf[p] = out[s] + bo * 0.5f;
                    out[s] = bo - out[s];
                    p = (p + 1) % buf.size();
                }
            }
            float l = out[0] * w1 + out[1] * w2, r = out[1] * w1 + out[0] * w2;
            d[i * ch] = inL * (1 - wet * 0.5f) + l;
            if (ch > 1) d[i * ch + 1] = inR * (1 - wet * 0.5f) + r;
        }
    }
private:
    std::vector<float> m_comb[2][8], m_ap[2][4], m_pre;
    size_t m_cpos[2][8] = {}, m_apos[2][4] = {}, m_ppos = 0;
    float m_store[2][8] = {};
};

// ================================================================ Special / Stereo / Time & Pitch
class DistortionFx final : public AudioEffect {
public:
    DistortionFx() : AudioEffect("afx.distortion") {
        add("drive", "Drive", 12, 0, 48, "dB"); add("tone", "Tone", 6000, 500, 18000, "Hz"); add("mix", "Mix", 100, 0, 100, "%");
    }
    void reset(int, int ch) override { m_lp.reset(ch); }
    void process(AudioBuffer& b, int sr) override {
        const float drv = db(get("drive")), mix = get("mix") / 100;
        m_lp.setup(Biquad::LowPass, get("tone"), 0.707f, 0, sr);
        const int ch = b.channels();
        for (size_t i = 0; i < b.frames(); ++i)
            for (int c = 0; c < ch; ++c) {
                float x = b.data()[i * ch + c];
                float y = m_lp.tick(std::tanh(x * drv) / std::tanh(drv), c);
                b.data()[i * ch + c] = x * (1 - mix) + y * mix;
            }
    }
private:
    Biquad m_lp;
};

class InvertPolarityFx final : public AudioEffect {
public:
    InvertPolarityFx() : AudioEffect("afx.invert") {}
    void reset(int, int) override {}
    void process(AudioBuffer& b, int) override { for (float& s : b.samples()) s = -s; }
};

class StereoExpanderFx final : public AudioEffect {
public:
    StereoExpanderFx() : AudioEffect("afx.stereo_expander") { add("width", "Stereo Width", 150, 0, 300, "%"); }
    void reset(int, int) override {}
    void process(AudioBuffer& b, int) override {
        if (b.channels() < 2) return;
        float w = get("width") / 100;
        for (size_t i = 0; i < b.frames(); ++i) {
            float& l = b.data()[i * 2]; float& r = b.data()[i * 2 + 1];
            float m = (l + r) * 0.5f, s = (l - r) * 0.5f * w;
            l = m + s; r = m - s;
        }
    }
};

class ChannelOpsFx final : public AudioEffect {
public:
    enum Mode { Swap, FillLeft, FillRight, Mono };
    ChannelOpsFx(std::string type, Mode m) : AudioEffect(std::move(type)), m_mode(m) {}
    void reset(int, int) override {}
    void process(AudioBuffer& b, int) override {
        if (b.channels() < 2) return;
        for (size_t i = 0; i < b.frames(); ++i) {
            float& l = b.data()[i * 2]; float& r = b.data()[i * 2 + 1];
            switch (m_mode) {
                case Swap: std::swap(l, r); break;
                case FillLeft: l = r; break;   // fill left with right
                case FillRight: r = l; break;  // fill right with left
                case Mono: { float m = (l + r) * 0.5f; l = r = m; break; }
            }
        }
    }
private:
    Mode m_mode;
};

class BalanceFx final : public AudioEffect {
public:
    BalanceFx() : AudioEffect("afx.balance") { add("balance", "Balance", 0, -100, 100); }
    void reset(int, int) override {}
    void process(AudioBuffer& b, int) override {
        if (b.channels() < 2) return;
        float bal = get("balance") / 100;
        float gl = bal > 0 ? 1 - bal : 1, gr = bal < 0 ? 1 + bal : 1;
        for (size_t i = 0; i < b.frames(); ++i) { b.data()[i * 2] *= gl; b.data()[i * 2 + 1] *= gr; }
    }
};

// Real-time pitch shifter: two crossfaded, modulated delay taps (classic "granular" design).
class PitchShiftFx final : public AudioEffect {
public:
    PitchShiftFx() : AudioEffect("afx.pitch_shifter") {
        add("semitones", "Semi-tones", 0, -12, 12, "st"); add("cents", "Cents", 0, -100, 100, "ct");
        add("window", "Grain Size", 60, 20, 200, "ms"); add("mix", "Mix", 100, 0, 100, "%");
    }
    void reset(int sr, int ch) override { m_buf.assign(static_cast<size_t>(sr * 0.5) * ch, 0.0f); m_pos = 0; m_phase = 0; }
    void process(AudioBuffer& b, int sr) override {
        const int ch = b.channels();
        const size_t len = m_buf.size() / ch;
        const float ratio = std::pow(2.0f, (get("semitones") + get("cents") / 100) / 12);
        const float win = std::min(float(len - 4), get("window") * 0.001f * sr), mix = get("mix") / 100;
        const float step = (1 - ratio) / win; // phase advance per sample
        float* d = b.data();
        for (size_t i = 0; i < b.frames(); ++i) {
            for (int c = 0; c < ch; ++c) m_buf[m_pos * ch + c] = d[i * ch + c];
            float out[8] = {0};
            for (int tap = 0; tap < 2; ++tap) {
                float ph = std::fmod(m_phase + tap * 0.5f, 1.0f);
                float dl = 2 + ph * win;
                float gain = std::sin(kPi * ph); // Hann-like crossfade
                float rp = float(m_pos) - dl;
                while (rp < 0) rp += float(len);
                size_t i0 = static_cast<size_t>(rp) % len, i1 = (i0 + 1) % len;
                float fr = rp - std::floor(rp);
                for (int c = 0; c < std::min(ch, 8); ++c) out[c] += gain * (m_buf[i0 * ch + c] * (1 - fr) + m_buf[i1 * ch + c] * fr);
            }
            for (int c = 0; c < std::min(ch, 8); ++c) d[i * ch + c] = d[i * ch + c] * (1 - mix) + out[c] * mix;
            m_pos = (m_pos + 1) % len;
            m_phase += step;
            m_phase -= std::floor(m_phase);
        }
    }
private:
    std::vector<float> m_buf;
    size_t m_pos = 0;
    float m_phase = 0;
};

template <typename T> std::function<AudioEffectPtr()> mk() { return [] { return std::make_shared<T>(); }; }

} // namespace

AudioEffectRegistry& AudioEffectRegistry::instance() {
    static AudioEffectRegistry r;
    return r;
}

void registerAudioEffectsBatch3(AudioEffectRegistry& reg);
void registerAudioEffectsBatch4(AudioEffectRegistry& reg);
void registerAudioEffectsBatch5(AudioEffectRegistry& reg);
void registerAudioEffectsBatch6(AudioEffectRegistry& reg);

AudioEffectRegistry::AudioEffectRegistry() {
    auto A = [this](std::string t, std::string n, std::string cat, std::string adobe, std::function<AudioEffectPtr()> f) {
        add({std::move(t), std::move(n), std::move(cat), std::move(adobe), std::move(f)});
    };
    const std::string amp = "Amplitude and Compression", del = "Delay and Echo", flt = "Filter and EQ",
                      mod = "Modulation", nr = "Noise Reduction/Restoration", rev = "Reverb", sp = "Special",
                      st = "Stereo Imagery", tp = "Time and Pitch";
    A("afx.amplify", "Amplify", amp, "Amplify", mk<AmplifyFx>());
    A("afx.channel_volume", "Channel Volume", amp, "Channel Volume", mk<ChannelVolumeFx>());
    A("afx.compressor", "Single-band Compressor", amp, "Single-band Compressor", mk<CompressorFx>());
    A("afx.hard_limiter", "Hard Limiter", amp, "Hard Limiter", mk<LimiterFx>());
    A("afx.noise_gate", "Noise Gate", amp, "Dynamics (Gate)", mk<NoiseGateFx>());
    A("afx.deesser", "DeEsser", amp, "DeEsser", mk<DeEsserFx>());
    A("afx.delay", "Delay", del, "Delay", mk<DelayFx>());
    A("afx.parametric_eq", "Parametric Equalizer", flt, "Parametric Equalizer", mk<ParametricEqFx>());
    A("afx.highpass", "Highpass", flt, "Highpass", [] { return std::make_shared<FilterFx>("afx.highpass", Biquad::HighPass, 80.0f, false, true); });
    A("afx.lowpass", "Lowpass", flt, "Lowpass", [] { return std::make_shared<FilterFx>("afx.lowpass", Biquad::LowPass, 8000.0f, false, true); });
    A("afx.bandpass", "Bandpass", flt, "Bandpass", [] { return std::make_shared<FilterFx>("afx.bandpass", Biquad::BandPass, 1000.0f, false, true); });
    A("afx.notch", "Simple Notch Filter", flt, "Simple Notch Filter", [] { return std::make_shared<FilterFx>("afx.notch", Biquad::Notch, 1000.0f, false, true); });
    A("afx.bass", "Bass", flt, "Bass", [] { return std::make_shared<FilterFx>("afx.bass", Biquad::LowShelf, 200.0f, true, false); });
    A("afx.treble", "Treble", flt, "Treble", [] { return std::make_shared<FilterFx>("afx.treble", Biquad::HighShelf, 4000.0f, true, false); });
    A("afx.chorus", "Chorus", mod, "Chorus/Flanger", [] { return std::make_shared<ModDelayFx>("afx.chorus", 15.0f, 6.0f, 0.8f, 0.0f, 50.0f); });
    A("afx.flanger", "Flanger", mod, "Flanger", [] { return std::make_shared<ModDelayFx>("afx.flanger", 1.0f, 3.0f, 0.25f, 60.0f, 50.0f); });
    A("afx.phaser", "Phaser", mod, "Phaser", mk<PhaserFx>());
    A("afx.tremolo", "Tremolo", mod, "", mk<TremoloFx>());
    A("afx.hum_remover", "Hum Remover", nr, "DeHummer", mk<HumRemoverFx>());
    A("afx.studio_reverb", "Studio Reverb", rev, "Studio Reverb", mk<ReverbFx>());
    A("afx.distortion", "Distortion", sp, "Distortion", mk<DistortionFx>());
    A("afx.invert", "Invert", sp, "Invert", mk<InvertPolarityFx>());
    A("afx.stereo_expander", "Stereo Expander", st, "Stereo Expander", mk<StereoExpanderFx>());
    A("afx.balance", "Balance", st, "Balance", mk<BalanceFx>());
    A("afx.swap_channels", "Swap Channels", st, "Swap Channels", [] { return std::make_shared<ChannelOpsFx>("afx.swap_channels", ChannelOpsFx::Swap); });
    A("afx.fill_left", "Fill Left with Right", st, "Fill Left with Right", [] { return std::make_shared<ChannelOpsFx>("afx.fill_left", ChannelOpsFx::FillLeft); });
    A("afx.fill_right", "Fill Right with Left", st, "Fill Right with Left", [] { return std::make_shared<ChannelOpsFx>("afx.fill_right", ChannelOpsFx::FillRight); });
    A("afx.mono", "Mono Mix", st, "", [] { return std::make_shared<ChannelOpsFx>("afx.mono", ChannelOpsFx::Mono); });
    A("afx.pitch_shifter", "Pitch Shifter", tp, "Pitch Shifter", mk<PitchShiftFx>());
    registerAudioEffectsBatch3(*this);
    registerAudioEffectsBatch4(*this);
    registerAudioEffectsBatch5(*this);
    registerAudioEffectsBatch6(*this);
}

AudioEffectPtr AudioEffectRegistry::create(const std::string& type) const {
    for (const auto& e : m_entries)
        if (e.type == type) return e.factory();
    QD_ERROR("unknown audio effect '{}'", type);
    return nullptr;
}

AudioEffectPtr audioEffectFromJson(const Json& j) {
    auto fx = AudioEffectRegistry::instance().create(j.at("type").asString());
    if (fx) fx->fromJson(j);
    return fx;
}

} // namespace qd
