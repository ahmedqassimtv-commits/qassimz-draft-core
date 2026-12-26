// Draft Core engine - audio effects, batch 4: Analog Delay, Dynamics Processing, Graphic Equalizer, Tube-modeled
// Compressor, Vocal Enhancer, Automatic Click Remover.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <span>
#include <vector>

#include "qd/audio/AudioEffects.h"
#include "qd/audio/DynamicsCurve.h"
#include "qd/core/Math.h"

namespace qd {
namespace {

float db(float v) { return std::pow(10.0f, v / 20.0f); }
float toDb(float g) { return g > 1e-9f ? 20.0f * std::log10(g) : -180.0f; }
float coef(float ms, int sr) { return ms <= 0.0f ? 0.0f : std::exp(-1.0f / (0.001f * ms * static_cast<float>(sr))); }
float onePole(float hz, int sr) { return 1.0f - std::exp(-2.0f * kPi * hz / static_cast<float>(sr)); }
std::size_t at(int i) { return static_cast<std::size_t>(i); }

float peakOf(const float* frame, int ch) {
    float peak = 0.0f;
    for (int c = 0; c < ch; ++c) peak = std::max(peak, std::fabs(frame[c]));
    return peak;
}

// A peaking or shelving biquad (RBJ cookbook), transposed direct form II, one state per channel.
class Band {
public:
    enum class Shape { Peak, LowShelf, HighShelf, HighPass };
    void setup(Shape shape, float hz, float q, float gainDb, int sr) {
        hz = std::clamp(hz, 10.0f, static_cast<float>(sr) * 0.49f);
        const float A = std::pow(10.0f, gainDb / 40.0f), w = 2.0f * kPi * hz / static_cast<float>(sr);
        const float cs = std::cos(w), alpha = std::sin(w) / (2.0f * q), s = 2.0f * std::sqrt(A) * alpha;
        float a0 = 1.0f;
        switch (shape) {
        case Shape::Peak:
            b0 = 1 + alpha * A; b1 = -2 * cs; b2 = 1 - alpha * A;
            a0 = 1 + alpha / A; a1 = -2 * cs; a2 = 1 - alpha / A;
            break;
        case Shape::LowShelf:
            b0 = A * ((A + 1) - (A - 1) * cs + s); b1 = 2 * A * ((A - 1) - (A + 1) * cs); b2 = A * ((A + 1) - (A - 1) * cs - s);
            a0 = (A + 1) + (A - 1) * cs + s; a1 = -2 * ((A - 1) + (A + 1) * cs); a2 = (A + 1) + (A - 1) * cs - s;
            break;
        case Shape::HighShelf:
            b0 = A * ((A + 1) + (A - 1) * cs + s); b1 = -2 * A * ((A - 1) + (A + 1) * cs); b2 = A * ((A + 1) + (A - 1) * cs - s);
            a0 = (A + 1) - (A - 1) * cs + s; a1 = 2 * ((A - 1) - (A + 1) * cs); a2 = (A + 1) - (A - 1) * cs - s;
            break;
        case Shape::HighPass:
            b0 = (1 + cs) / 2; b1 = -(1 + cs); b2 = (1 + cs) / 2;
            a0 = 1 + alpha; a1 = -2 * cs; a2 = 1 - alpha;
            break;
        }
        b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
    }
    void reset(int ch) { m_z.assign(at(ch), {}); }
    void run(AudioBuffer& b) {
        const int ch = b.channels();
        float* d = b.data();
        for (std::size_t i = 0; i < b.frames(); ++i)
            for (int c = 0; c < ch; ++c) {
                float& s = d[i * at(ch) + at(c)];
                auto& z = m_z[at(c)];
                const float y = b0 * s + z[0];
                z[0] = b1 * s - a1 * y + z[1];
                z[1] = b2 * s - a2 * y;
                s = y;
            }
    }

private:
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::vector<std::array<float, 2>> m_z;
};

// ================================================================ Analog Delay
// Echoes that lose something at every pass, as a machine's do: each repeat goes through the mode's own tone and a
// saturation. The saturation is also what bounds the loop, so feedback over 100 % builds up and holds, never runs away.
class AnalogDelayFx final : public AudioEffect {
public:
    AnalogDelayFx() : AudioEffect("afx.analog_delay") {
        add("mode", "Mode", 0, 0, 2);
        add("dry", "Dry Out", 70, 0, 100, "%");
        add("wet", "Wet Out", 30, 0, 100, "%");
        add("delay", "Delay", 200, 10, kMaxMs, "ms");
        add("feedback", "Feedback", 20, 0, 200, "%");
        add("trash", "Trash", 25, 0, 100, "%");
        add("spread", "Spread", 100, 0, 200, "%");
    }
    // Until the echoes are 60 dB down, or ten seconds when they never are.
    double tailSeconds() const override {
        const double fb = most("feedback") / 100.0, each = most("delay") / 1000.0;
        if (fb >= 1.0) return kLongestTail;
        return std::min(kLongestTail, each * (1.0 + (fb > 0.001 ? std::ceil(std::log(0.001) / std::log(fb)) : 0.0)));
    }

protected:
    void reset(int sr, int ch) override {
        m_len = static_cast<std::size_t>(static_cast<double>(sr) * (kMaxMs / 1000.0 + 0.05));
        m_line.assign(m_len * at(ch), 0.0f);
        m_low.assign(at(ch), 0.0f);
        m_high.assign(at(ch), 0.0f);
        m_wet.assign(at(ch), 0.0f);
        m_pos = 0;
        m_delay = wanted(sr);
    }
    void process(AudioBuffer& b, int sr) override {
        struct Tone { float low, high, bias; };  // what a pass leaves: up to `high` Hz, from `low` Hz; bias: even harmonics
        static constexpr std::array<Tone, 3> kTones{{{60, 7000, 0.0f}, {40, 9000, 0.25f}, {120, 3500, 0.0f}}};
        const Tone tone = kTones[at(std::clamp(static_cast<int>(std::lround(get("mode"))), 0, 2))];
        const float dry = get("dry") / 100, wet = get("wet") / 100, fb = get("feedback") / 100, width = get("spread") / 100;
        const float drive = 0.5f + 5.5f * get("trash") / 100, bias = tone.bias, rest = std::tanh(bias);
        // Unity gain for quiet sound whatever the drive: the slope of the curve at rest is divided out.
        const float level = 1.0f / (drive * (1 - rest * rest));
        const float cLow = onePole(tone.high, sr), cHigh = onePole(tone.low, sr), glide = coef(60, sr), target = wanted(sr);
        const int ch = b.channels();
        float* d = b.data();
        for (std::size_t i = 0; i < b.frames(); ++i) {
            m_delay = target + glide * (m_delay - target);  // a delay being changed slides, as tape does, and never clicks
            const auto whole = static_cast<std::size_t>(m_delay);
            const float part = m_delay - static_cast<float>(whole);
            const std::size_t r0 = (m_pos + m_len - whole) % m_len, r1 = (r0 + m_len - 1) % m_len;
            float* frame = d + i * at(ch);
            for (int c = 0; c < ch; ++c) {
                const std::size_t k = at(c);
                const float back = m_line[r0 * at(ch) + k] * (1 - part) + m_line[r1 * at(ch) + k] * part;
                m_low[k] += cLow * (back - m_low[k]);
                m_high[k] += cHigh * (m_low[k] - m_high[k]);
                m_wet[k] = m_low[k] - m_high[k];
                m_line[m_pos * at(ch) + k] = (std::tanh((frame[c] + m_wet[k] * fb) * drive + bias) - rest) * level;
            }
            if (ch == 2) {  // spread: 0 puts the echoes in the middle, 200 twice as wide as they were
                const float mid = (m_wet[0] + m_wet[1]) / 2, side = (m_wet[0] - m_wet[1]) / 2 * width;
                frame[0] = frame[0] * dry + (mid + side) * wet;
                frame[1] = frame[1] * dry + (mid - side) * wet;
            } else {
                for (int c = 0; c < ch; ++c) frame[c] = frame[c] * dry + m_wet[at(c)] * wet;
            }
            m_pos = (m_pos + 1) % m_len;
        }
    }

private:
    static constexpr float kMaxMs = 8000;
    static constexpr double kLongestTail = 10.0;
    float wanted(int sr) const { return std::clamp(get("delay"), 10.0f, kMaxMs) * 0.001f * static_cast<float>(sr); }

    std::vector<float> m_line, m_low, m_high, m_wet;
    std::size_t m_len = 1, m_pos = 0;
    float m_delay = 1;  // samples
};

// ================================================================ Dynamics Processing
// Any compressor, expander, limiter or gate, drawn as one curve through its points. Out of the box it changes nothing.
class DynamicsProcessingFx final : public AudioEffect {
public:
    DynamicsProcessingFx() : AudioEffect("afx.dynamics_processing") {
        const DynamicsCurve straight;
        for (std::size_t i = 0; i < DynamicsCurve::kPoints; ++i) {
            const std::string n = std::to_string(i + 1);
            add("p" + n + "_in", "Point " + n + " In", straight.points()[i].in, DynamicsCurve::kFloor, 0, "dB");
            add("p" + n + "_out", "Point " + n + " Out", straight.points()[i].out, DynamicsCurve::kFloor, 0, "dB");
        }
        add("spline", "Spline Curves", 0, 0, 1);
        add("attack", "Attack", 10, 0.1f, 500, "ms");
        add("release", "Release", 100, 5, 5000, "ms");
        add("makeup", "Make-Up Gain", 0, -30, 30, "dB");
        add("points", "Points", float(DynamicsCurve::kUsual), 2, float(DynamicsCurve::kPoints));
    }

protected:
    void reset(int, int) override { m_gain = 0; }
    void process(AudioBuffer& b, int sr) override {
        std::array<DynamicsPoint, DynamicsCurve::kPoints> points;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const std::string n = std::to_string(i + 1);
            points[i] = {get("p" + n + "_in"), get("p" + n + "_out")};
        }
        const DynamicsCurve curve(points, get("spline") > 0.5f, static_cast<std::size_t>(std::lround(get("points"))));
        const float attack = coef(get("attack"), sr), release = coef(get("release"), sr), makeup = get("makeup");
        const int ch = b.channels();
        float* d = b.data();
        for (std::size_t i = 0; i < b.frames(); ++i) {
            float* frame = d + i * at(ch);
            const float want = curve.gain(std::max(DynamicsCurve::kFloor, toDb(peakOf(frame, ch))));
            m_gain = want + (want < m_gain ? attack : release) * (m_gain - want);
            const float g = db(m_gain + makeup);
            for (int c = 0; c < ch; ++c) frame[c] *= g;
        }
    }

private:
    float m_gain = 0;  // dB
};

// ================================================================ Graphic Equalizer (10 octave bands)
class GraphicEqFx final : public AudioEffect {
public:
    // `perOctave` bands to an octave, from the lowest up; as narrow as they are close.
    GraphicEqFx(std::string type, std::span<const float> hz, float q) : AudioEffect(std::move(type)), m_hz(hz.begin(), hz.end()), m_q(q), m_bands(hz.size()) {
        for (std::size_t i = 0; i < m_hz.size(); ++i) add(key(i), named(m_hz[i]), 0, -24, 24, "dB");
        add("master", "Master Gain", 0, -24, 24, "dB");
    }

protected:
    void reset(int, int ch) override {
        for (auto& f : m_bands) f.reset(ch);
    }
    void process(AudioBuffer& b, int sr) override {
        for (std::size_t i = 0; i < m_hz.size(); ++i) {
            const float gain = get(key(i));
            // A flat band still runs while its neighbours ring; it costs what the others cost and never clicks.
            if (m_hz[i] < static_cast<float>(sr) * 0.49f) {
                m_bands[i].setup(Band::Shape::Peak, m_hz[i], m_q, gain, sr);
                m_bands[i].run(b);
            }
        }
        const float g = db(get("master"));
        for (float& s : b.samples()) s *= g;
    }

private:
    static std::string key(std::size_t i) { return "band" + std::string(i < 9 ? "0" : "") + std::to_string(i + 1); }
    static std::string named(float hz) {
        char s[24];
        if (hz >= 1000) std::snprintf(s, sizeof s, "%.3g kHz", static_cast<double>(hz / 1000));
        else std::snprintf(s, sizeof s, "%.0f Hz", static_cast<double>(std::round(hz)));
        return s;
    }
    std::vector<float> m_hz;
    float m_q;
    std::vector<Band> m_bands;
};
constexpr std::array<float, 10> kOctaves{31.25f, 62.5f, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
constexpr std::array<float, 20> kHalves{31.25f, 44, 63, 88, 125, 180, 250, 355, 500, 710, 1000, 1400, 2000, 2800, 4000, 5600, 8000, 11300, 16000, 20000};
constexpr std::array<float, 30> kThirds{25, 31.25f, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000};

// ================================================================ Tube-modeled Compressor
// A soft-knee compressor whose release slows as it works harder, into a stage that adds even harmonics.
class TubeCompressorFx final : public AudioEffect {
public:
    TubeCompressorFx() : AudioEffect("afx.tube_compressor") {
        add("threshold", "Threshold", -18, -60, 0, "dB");
        add("ratio", "Ratio", 3, 1, 30, ":1");
        add("attack", "Attack", 15, 0.1f, 200, "ms");
        add("release", "Release", 150, 5, 2000, "ms");
        add("drive", "Tube Drive", 25, 0, 100, "%");
        add("output", "Output Gain", 0, -30, 30, "dB");
    }

protected:
    void reset(int, int ch) override {
        m_cut = 0;
        m_dc.assign(at(ch), 0.0f);
    }
    void process(AudioBuffer& b, int sr) override {
        constexpr float kKnee = 10;
        const float threshold = get("threshold"), slope = 1 - 1 / std::max(1.0f, get("ratio"));
        const float attack = coef(get("attack"), sr), releaseMs = get("release"), out = db(get("output"));
        const float quick = coef(releaseMs, sr), slow = coef(releaseMs * 2.5f, sr), block = onePole(8, sr);
        const float drive = get("drive") / 100, push = 0.25f + 1.75f * drive, bias = 0.35f * drive, rest = std::tanh(bias);
        const float level = 1.0f / (push * (1 - rest * rest));
        const int ch = b.channels();
        float* d = b.data();
        for (std::size_t i = 0; i < b.frames(); ++i) {
            float* frame = d + i * at(ch);
            const float over = toDb(peakOf(frame, ch)) - threshold;
            float want = 0;
            if (2 * over > kKnee) want = over * slope;
            else if (2 * over > -kKnee) want = slope * (over + kKnee / 2) * (over + kKnee / 2) / (2 * kKnee);
            const float release = quick + (slow - quick) * std::min(1.0f, m_cut / 12);
            m_cut = want + (want > m_cut ? attack : release) * (m_cut - want);
            const float g = db(-m_cut);
            for (int c = 0; c < ch; ++c) {
                float s = frame[c] * g;
                if (drive > 0) {
                    s = (std::tanh(s * push + bias) - rest) * level;
                    m_dc[at(c)] += block * (s - m_dc[at(c)]);  // a lopsided curve moves the middle; this puts it back
                    s -= m_dc[at(c)];
                }
                frame[c] = s * out;
            }
        }
    }

private:
    float m_cut = 0;  // dB
    std::vector<float> m_dc;
};

// ================================================================ Vocal Enhancer
// Male and Female lift the voice out of the recording; Music makes room for one in what plays under it.
class VocalEnhancerFx final : public AudioEffect {
public:
    VocalEnhancerFx() : AudioEffect("afx.vocal_enhancer") {
        add("mode", "Mode", 0, 0, 2);
        add("amount", "Amount", 100, 0, 100, "%");
    }

protected:
    void reset(int, int ch) override {
        for (auto& f : m_f) f.reset(ch);
    }
    void process(AudioBuffer& b, int sr) override {
        struct Voice { Band::Shape shape; float hz, q, gain; };
        using S = Band::Shape;
        static constexpr std::array<std::array<Voice, 4>, 3> kModes{{
            {{{S::LowShelf, 90, 0.7f, -9}, {S::Peak, 280, 1.0f, -3}, {S::Peak, 3000, 0.9f, 4}, {S::HighShelf, 9000, 0.7f, 2.5f}}},
            {{{S::LowShelf, 140, 0.7f, -9}, {S::Peak, 400, 1.0f, -2.5f}, {S::Peak, 4200, 0.9f, 3.5f}, {S::HighShelf, 10500, 0.7f, 2.5f}}},
            {{{S::LowShelf, 90, 0.7f, 1.5f}, {S::Peak, 700, 0.8f, -2.5f}, {S::Peak, 2600, 0.7f, -4.5f}, {S::HighShelf, 10000, 0.7f, 1}}},
        }};
        const auto& mode = kModes[at(std::clamp(static_cast<int>(std::lround(get("mode"))), 0, 2))];
        const float amount = get("amount") / 100;
        for (std::size_t i = 0; i < m_f.size(); ++i) {
            m_f[i].setup(mode[i].shape, mode[i].hz, mode[i].q, mode[i].gain * amount, sr);
            m_f[i].run(b);
        }
    }

private:
    std::array<Band, 4> m_f;
};

// ================================================================ Automatic Click Remover
// A click bends the wave far more sharply than the sound around it does. The bend is the second difference; where it
// stands far over its own recent average the samples are redrawn from the good ones either side. The sound comes out
// kDelay samples late, which is the room needed to see the far side of a click.
class ClickRemoverFx final : public AudioEffect {
public:
    ClickRemoverFx() : AudioEffect("afx.click_remover") {
        add("threshold", "Threshold", 30, 1, 100, "%");
        add("complexity", "Complexity", 16, 1, 100, "%");
    }

protected:
    void reset(int, int ch) override {
        m_ch.assign(at(ch), {});
    }
    void process(AudioBuffer& b, int sr) override {
        const float over = 4.0f + 0.26f * get("threshold");  // times the average bend: 4 catches the faintest clicks
        const int longest = 4 + static_cast<int>(std::lround(get("complexity") * 0.2f));  // samples a click may last
        const float follow = 1.0f - coef(8, sr);
        const int ch = b.channels();
        float* d = b.data();
        for (std::size_t i = 0; i < b.frames(); ++i)
            for (int c = 0; c < ch; ++c) {
                float& s = d[i * at(ch) + at(c)];
                s = tick(m_ch[at(c)], s, over, longest, follow);
            }
    }

private:
    static constexpr int kRing = 64, kDelay = 32;
    struct Channel {
        std::array<float, kRing> x{};
        std::int64_t n = 0;             // samples taken in
        std::int64_t from = -1, last = -1;  // the click being looked at: its first and latest bent sample
        float bend = 0;
    };
    static float& sample(Channel& h, std::int64_t i) { return h.x[static_cast<std::size_t>(i & (kRing - 1))]; }

    static float tick(Channel& h, float in, float over, int longest, float follow) {
        const std::int64_t n = h.n++;
        sample(h, n) = in;
        if (n >= 2) {
            const float bend = std::fabs(in - 2 * sample(h, n - 1) + sample(h, n - 2));
            const bool sharp = n > 64 && bend > over * h.bend + 1e-3f;
            if (sharp) {
                if (h.from < 0) h.from = n;
                h.last = n;
            }
            // The average learns nothing from a click; it does learn from a sound that stays sharp.
            if (!sharp || n - h.from > longest) h.bend += follow * (bend - h.bend);
            if (h.from >= 0 && n - h.last >= 3) {  // three calm samples: it is over
                if (h.last - h.from <= longest) redraw(h, h.from - 1, h.last);
                h.from = h.last = -1;
            }
        }
        return n >= kDelay ? sample(h, n - kDelay) : 0.0f;
    }
    // Samples a..b again, as a cubic from the slope before them to the slope after.
    static void redraw(Channel& h, std::int64_t a, std::int64_t b) {
        const float p0 = sample(h, a - 1), p1 = sample(h, b + 1), w = static_cast<float>(b + 1 - (a - 1));
        const float m0 = (p0 - sample(h, a - 2)) * w, m1 = (sample(h, b + 2) - p1) * w;
        for (std::int64_t i = a; i <= b; ++i) {
            const float t = static_cast<float>(i - (a - 1)) / w, t2 = t * t, t3 = t2 * t;
            sample(h, i) = (2 * t3 - 3 * t2 + 1) * p0 + (t3 - 2 * t2 + t) * m0 + (3 * t2 - 2 * t3) * p1 + (t3 - t2) * m1;
        }
    }
    std::vector<Channel> m_ch;
};

template <typename T> std::function<AudioEffectPtr()> mk() { return [] { return std::make_shared<T>(); }; }

}  // namespace

void registerAudioEffectsBatch4(AudioEffectRegistry& reg) {
    const std::string amp = "Amplitude and Compression";
    reg.add({"afx.analog_delay", "Analog Delay", "Delay and Echo", "Analog Delay", mk<AnalogDelayFx>()});
    reg.add({"afx.dynamics_processing", "Dynamics Processing", amp, "Dynamics Processing", mk<DynamicsProcessingFx>()});
    reg.add({"afx.tube_compressor", "Tube-modeled Compressor", amp, "Tube-modeled Compressor", mk<TubeCompressorFx>()});
    reg.add({"afx.graphic_eq", "Graphic Equalizer (10 Bands)", "Filter and EQ", "Graphic Equalizer (10 Bands)", [] { return std::make_shared<GraphicEqFx>("afx.graphic_eq", kOctaves, 1.41f); }});
    reg.add({"afx.graphic_eq20", "Graphic Equalizer (20 Bands)", "Filter and EQ", "Graphic Equalizer (20 Bands)", [] { return std::make_shared<GraphicEqFx>("afx.graphic_eq20", kHalves, 2.87f); }});
    reg.add({"afx.graphic_eq30", "Graphic Equalizer (30 Bands)", "Filter and EQ", "Graphic Equalizer (30 Bands)", [] { return std::make_shared<GraphicEqFx>("afx.graphic_eq30", kThirds, 4.32f); }});
    reg.add({"afx.vocal_enhancer", "Vocal Enhancer", "Special", "Vocal Enhancer", mk<VocalEnhancerFx>()});
    reg.add({"afx.click_remover", "Automatic Click Remover", "Noise Reduction/Restoration", "Automatic Click Remover", mk<ClickRemoverFx>()});
}

}  // namespace qd
