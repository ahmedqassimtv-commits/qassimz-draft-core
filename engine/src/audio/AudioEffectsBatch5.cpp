// Draft Core engine - audio effects, batch 5: Notch Filter, Scientific Filter, FFT Filter, Mastering, Convolution Reverb,
// Guitar Suite. The impulses of the reverb are made here from numbers; there is no recording in the program.
#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <vector>

#include "qd/audio/AudioEffects.h"
#include "qd/audio/FilterRun.h"

namespace qd {
namespace {
using audio::Convolver;
using audio::SectionRun;

float db(float v) { return std::pow(10.0f, v / 20.0f); }
std::size_t at(int i) { return static_cast<std::size_t>(i); }
float slow(float ms, int sr) { return std::exp(-1.0f / (0.001f * std::max(0.01f, ms) * static_cast<float>(sr))); }

template <class T>
std::function<AudioEffectPtr()> mk() { return [] { return std::make_shared<T>(); }; }

// ================================================================ Notch Filter: six at once
class NotchesFx final : public AudioEffect {
public:
    NotchesFx() : AudioEffect("afx.notch_filter") {
        constexpr std::array<float, audio::kNotches> hz{60, 120, 180, 240, 300, 360};
        for (int i = 1; i <= audio::kNotches; ++i) {
            const std::string n = std::to_string(i);
            add("n" + n + "_on", "Notch " + n, i == 1 ? 1.0f : 0.0f, 0, 1);
            add("n" + n + "Freq", "Notch " + n + " Frequency", hz[at(i - 1)], 20, 20000, "Hz");
            add("n" + n + "Gain", "Notch " + n + " Gain", -30, -60, 0, "dB");
        }
        add("width", "Notch Width", 1, 0, 2);
        add("output", "Gain", 0, -24, 24, "dB");
    }

protected:
    void reset(int, int ch) override { m_run.reset(ch); }
    void process(AudioBuffer& b, int sr) override {
        m_run.set(audio::notchSections([this](const std::string& k) { return get(k); }, sr));
        m_run.run(b);
        const float g = db(get("output"));
        for (float& s : b.samples()) s *= g;
    }

private:
    SectionRun m_run;
};

// ================================================================ Scientific Filter: the classic families
class ScientificFx final : public AudioEffect {
public:
    ScientificFx() : AudioEffect("afx.scientific_filter") {
        add("family", "Type", 1, 0, 3);
        add("mode", "Mode", 0, 0, 3);
        add("cutoff", "Cutoff", 1000, 20, 20000, "Hz");
        add("highCutoff", "High Cut", 5000, 20, 20000, "Hz");
        add("order", "Order", 6, 1, 10);
        add("ripple", "Pass Ripple", 1, 0.1f, 6, "dB");
        add("attenuation", "Stop Attenuation", 60, 10, 120, "dB");
        add("output", "Master Gain", 0, -24, 24, "dB");
    }

protected:
    void reset(int, int ch) override { m_run.reset(ch), m_now = {}; }
    void process(AudioBuffer& b, int sr) override {
        std::array<float, 8> now{get("family"), get("mode"), get("cutoff"), get("highCutoff"), get("order"), get("ripple"), get("attenuation"), static_cast<float>(sr)};
        if (now != m_now) m_run.set(audio::scientificSections([this](const std::string& k) { return get(k); }, sr)), m_now = now;
        m_run.run(b);
        const float g = db(get("output"));
        for (float& s : b.samples()) s *= g;
    }

private:
    SectionRun m_run;
    std::array<float, 8> m_now{};
};

// ================================================================ FFT Filter: a drawn line is the level of every pitch
class FftFilterFx final : public AudioEffect {
public:
    FftFilterFx() : AudioEffect("afx.fft_filter") {
        add("points", "Points", 2, 2, kPoints);
        for (int i = 1; i <= kPoints; ++i) {
            const std::string n = "p" + std::to_string(i);
            add(n + "_hz", "Point " + std::to_string(i) + " Frequency", i == 1 ? 20.0f : 20000.0f, 20, 20000, "Hz");
            add(n + "_db", "Point " + std::to_string(i) + " Gain", 0, -60, 24, "dB");
        }
        add("spline", "Spline Curves", 1, 0, 1);
        add("size", "FFT Size", 2, 0, 4);
    }

protected:
    void reset(int, int ch) override {
        m_run.assign(at(ch), {});
        m_now.clear();
    }
    void process(AudioBuffer& b, int sr) override {
        std::vector<float> now{get("spline"), get("size"), static_cast<float>(sr)};
        std::vector<audio::CurvePoint> line(at(std::clamp(static_cast<int>(std::lround(get("points"))), 2, kPoints)));
        for (std::size_t i = 0; i < line.size(); ++i) {
            const std::string n = "p" + std::to_string(i + 1);
            line[i] = {get(n + "_hz"), get(n + "_db")};
            now.insert(now.end(), {line[i].hz, line[i].db});
        }
        if (now != m_now) {
            m_now = std::move(now);
            std::ranges::stable_sort(line, {}, &audio::CurvePoint::hz);
            const std::size_t n = std::size_t(1024) << std::clamp(static_cast<int>(std::lround(get("size"))), 0, 4);
            std::vector<float> level(n + 1);
            for (std::size_t i = 0; i <= n; ++i) level[i] = db(audio::drawnDb(line, static_cast<float>(i) * static_cast<float>(sr) / static_cast<float>(2 * n), get("spline") > 0.5f));
            const auto impulse = audio::minimumPhase(level);
            for (auto& c : m_run) c.set(impulse);
        }
        for (std::size_t c = 0; c < m_run.size(); ++c) m_run[c].run(b.data() + c, b.frames(), m_run.size());
    }

private:
    static constexpr int kPoints = 8;
    std::vector<Convolver> m_run;
    std::vector<float> m_now;
};

// ================================================================ a room made of numbers
struct Room { float seconds, first, dense, low, high; };  // how long it rings, when the first wall answers (ms), how soon it is full, its tone (Hz)

std::vector<float> roomImpulse(const Room& room, float size, float damp, float dampLow, int sr, unsigned seed) {
    const float seconds = std::clamp(room.seconds * size, 0.05f, 6.0f);
    const std::size_t n = static_cast<std::size_t>(seconds * 1.2f * static_cast<float>(sr));
    std::vector<float> out(n, 0.0f);
    std::minstd_rand dice(seed);  // its own arithmetic is the same on every machine, unlike the distributions
    const auto roll = [&dice] { return static_cast<float>(dice() - 1) / static_cast<float>(std::minstd_rand::max()) * 2 - 1; };
    const float first = room.first * size * 0.001f * static_cast<float>(sr);
    float low = 0, high = 0;
    for (std::size_t i = static_cast<std::size_t>(first); i < n; ++i) {
        const float t = (static_cast<float>(i) - first) / static_cast<float>(sr);
        const float full = std::min(1.0f, t / (0.001f * room.dense * size + 1e-4f));
        const float fall = std::pow(10.0f, -3.0f * t / seconds);
        // Walls take the high end first: what is left of it closes as the sound grows old.
        const float top = std::max(300.0f, room.high * std::pow(10.0f, -damp * 1.4f * t / seconds));
        const float c = 1 - std::exp(-2 * static_cast<float>(audio::kFilterPi) * top / static_cast<float>(sr));
        const float hit = roll() * full * fall;
        low += c * (hit - low);
        const float under = room.low * (1 + 6 * dampLow);
        high += (1 - std::exp(-2 * static_cast<float>(audio::kFilterPi) * under / static_cast<float>(sr))) * (low - high);
        out[i] = low - high;
    }
    // The walls nearest: a few answers on their own before the rest runs together.
    for (int k = 0; k < 7; ++k) {
        const float when = first * (1 + static_cast<float>(k) * 0.9f + 0.4f * roll());
        const std::size_t i = static_cast<std::size_t>(std::max(1.0f, when));
        if (i < n) out[i] += 0.35f * roll() * std::pow(0.75f, static_cast<float>(k));
    }
    double energy = 0;
    for (const float x : out) energy += double(x) * x;
    const float level = energy > 0 ? static_cast<float>(1 / std::sqrt(energy)) : 0.0f;
    for (float& x : out) x *= level;
    return out;
}

// ================================================================ Convolution Reverb
class ConvolutionReverbFx final : public AudioEffect {
public:
    ConvolutionReverbFx() : AudioEffect("afx.convolution_reverb") {
        add("impulse", "Impulse", 1, 0, static_cast<float>(kRooms.size() - 1));
        add("mix", "Mix", 35, 0, 100, "%");
        add("size", "Room Size", 100, 20, 200, "%");
        add("dampLow", "Damping LF", 0, 0, 100, "%");
        add("dampHigh", "Damping HF", 30, 0, 100, "%");
        add("predelay", "Pre-Delay", 0, 0, 200, "ms");
        add("width", "Width", 100, 0, 200, "%");
        add("output", "Gain", 0, -24, 24, "dB");
    }
    double tailSeconds() const override { return kRooms[at(which())].seconds * most("size") / 100 * 1.2 + most("predelay") / 1000; }

protected:
    void reset(int sr, int ch) override {
        m_run.assign(at(ch), {});
        m_line.assign(at(ch) * at(sr / 4 + 1), 0.0f);
        m_at = 0;
        m_now = {};
    }
    void process(AudioBuffer& b, int sr) override {
        const std::array<float, 5> now{static_cast<float>(which()), get("size"), get("dampLow"), get("dampHigh"), static_cast<float>(sr)};
        if (now != m_now) {
            m_now = now;
            for (std::size_t c = 0; c < m_run.size(); ++c)  // every side hears the same room from its own place
                m_run[c].set(roomImpulse(kRooms[at(which())], get("size") / 100, get("dampHigh") / 100, get("dampLow") / 100, sr, 7919u + static_cast<unsigned>(c) * 104729u));
        }
        const std::size_t ch = m_run.size(), n = b.frames(), line = m_line.size() / ch;
        const std::size_t late = std::min(line - 1, static_cast<std::size_t>(get("predelay") * 0.001f * static_cast<float>(sr)));
        m_wet.resize(n * ch);
        const float* d = b.data();
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t c = 0; c < ch; ++c) {
                m_line[m_at * ch + c] = d[i * ch + c];
                m_wet[i * ch + c] = m_line[(m_at + line - late) % line * ch + c];
            }
            m_at = (m_at + 1) % line;
        }
        for (std::size_t c = 0; c < ch; ++c) m_run[c].run(m_wet.data() + c, n, ch);
        const float mix = get("mix") / 100, side = get("width") / 100, g = db(get("output"));
        float* out = b.data();
        for (std::size_t i = 0; i < n; ++i) {
            if (ch == 2) {
                const float m = (m_wet[i * 2] + m_wet[i * 2 + 1]) / 2, s = (m_wet[i * 2] - m_wet[i * 2 + 1]) / 2 * side;
                m_wet[i * 2] = m + s, m_wet[i * 2 + 1] = m - s;
            }
            for (std::size_t c = 0; c < ch; ++c) out[i * ch + c] = (out[i * ch + c] * (1 - mix) + m_wet[i * ch + c] * mix) * g;
        }
    }

private:
    // Room, Hall, Cathedral, Plate, Chamber, Spring, Small Speaker, Tunnel
    static constexpr std::array<Room, 8> kRooms{{{0.6f, 4, 12, 90, 9000}, {2.2f, 18, 45, 60, 7500}, {4.8f, 32, 90, 50, 5000}, {1.8f, 0.5f, 3, 150, 12000}, {1.2f, 9, 22, 80, 8000},
                                                 {1.5f, 28, 5, 250, 3800}, {0.05f, 0.2f, 0.5f, 500, 3200}, {3.4f, 11, 30, 180, 2600}}};
    int which() const { return std::clamp(static_cast<int>(std::lround(most("impulse"))), 0, static_cast<int>(kRooms.size()) - 1); }
    std::vector<Convolver> m_run;
    std::vector<float> m_line, m_wet;
    std::size_t m_at = 0;
    std::array<float, 5> m_now{};
};

// ================================================================ Mastering: the last hand on a mix, in one window
class MasteringFx final : public AudioEffect {
public:
    MasteringFx() : AudioEffect("afx.mastering") {
        add("low_on", "Low Shelf", 1, 0, 1); add("lowFreq", "Low Shelf Frequency", 120, 20, 1000, "Hz"); add("lowGain", "Low Shelf Gain", 0, -18, 18, "dB");
        add("peak_on", "Peaking", 1, 0, 1); add("peakFreq", "Peaking Frequency", 1500, 20, 20000, "Hz"); add("peakGain", "Peaking Gain", 0, -18, 18, "dB"); add("peakQ", "Peaking Q", 1, 0.1f, 20);
        add("high_on", "High Shelf", 1, 0, 1); add("highFreq", "High Shelf Frequency", 7000, 1000, 20000, "Hz"); add("highGain", "High Shelf Gain", 0, -18, 18, "dB");
        add("reverb", "Reverb", 0, 0, 100, "%");
        add("exciter", "Exciter", 0, 0, 100, "%");
        add("mode", "Exciter Mode", 0, 0, 2);
        add("widener", "Widener", 0, -100, 100);
        add("loudness", "Loudness Maximizer", 0, 0, 100, "%");
        add("output", "Output Gain", 0, -30, 12, "dB");
    }
    double tailSeconds() const override { return most("reverb") > 0 ? 1.1 : 0.0; }

protected:
    void reset(int sr, int ch) override {
        m_eq.reset(ch);
        m_air.reset(ch);
        m_air.set({audio::band(audio::Shape::HighPass, 3000, 0.707, 0, sr)});
        m_room.assign(at(ch), {});
        for (std::size_t c = 0; c < m_room.size(); ++c) m_room[c].set(roomImpulse({0.9f, 6, 18, 160, 7000}, 1, 0.35f, 0, sr, 31u + static_cast<unsigned>(c) * 977u));
        m_env = 1;
    }
    void process(AudioBuffer& b, int sr) override {
        const std::size_t ch = at(b.channels()), n = b.frames();
        audio::Sections eq;
        if (get("low_on") > 0.5f) eq.push_back(audio::band(audio::Shape::LowShelf, get("lowFreq"), 0.707, get("lowGain"), sr));
        if (get("peak_on") > 0.5f) eq.push_back(audio::band(audio::Shape::Peak, get("peakFreq"), get("peakQ"), get("peakGain"), sr));
        if (get("high_on") > 0.5f) eq.push_back(audio::band(audio::Shape::HighShelf, get("highFreq"), 0.707, get("highGain"), sr));
        m_eq.set(eq);
        m_eq.run(b);
        float* d = b.data();
        if (const float air = get("exciter") / 100; air > 0) {  // new overtones above what is there
            m_side = b;
            m_air.run(m_side);
            const int mode = std::clamp(static_cast<int>(std::lround(get("mode"))), 0, 2);  // Retro, Tape, Tube
            const float bias = mode == 2 ? 0.35f : mode == 0 ? 0.15f : 0.0f, drive = mode == 1 ? 4.0f : 7.0f, rest = std::tanh(bias);
            const float* s = m_side.data();
            for (std::size_t i = 0; i < n * ch; ++i) d[i] += (std::tanh(s[i] * drive + bias) - rest) * 0.25f * air;
        }
        if (const float wet = get("reverb") / 100 * 0.5f; wet > 0) {
            m_side = b;
            for (std::size_t c = 0; c < ch; ++c) m_room[c].run(m_side.data() + c, n, ch);
            const float* s = m_side.data();
            for (std::size_t i = 0; i < n * ch; ++i) d[i] += (s[i] - d[i] * 0.4f) * wet;
        }
        if (const float wide = 1 + get("widener") / 100; ch == 2 && wide != 1)
            for (std::size_t i = 0; i < n; ++i) {
                const float m = (d[i * 2] + d[i * 2 + 1]) / 2, s = (d[i * 2] - d[i * 2 + 1]) / 2 * wide;
                d[i * 2] = m + s, d[i * 2 + 1] = m - s;
            }
        if (const float push = db(get("loudness") * 0.12f); push > 1.0001f) {  // up to 12 dB louder under a ceiling that gives slowly
            const float ceiling = db(-0.3f), back = slow(120, sr);
            for (std::size_t i = 0; i < n; ++i) {
                float peak = 0;
                for (std::size_t c = 0; c < ch; ++c) peak = std::max(peak, std::fabs(d[i * ch + c]) * push);
                const float want = peak > ceiling ? ceiling / peak : 1.0f;
                m_env = want < m_env ? want : want + back * (m_env - want);
                for (std::size_t c = 0; c < ch; ++c) d[i * ch + c] *= push * m_env;
            }
        }
        const float g = db(get("output"));
        for (std::size_t i = 0; i < n * ch; ++i) d[i] *= g;
    }

private:
    SectionRun m_eq, m_air;
    std::vector<Convolver> m_room;
    AudioBuffer m_side;
    float m_env = 1;
};

// ================================================================ Guitar Suite: pressed, coloured, driven, and out of a box
class GuitarSuiteFx final : public AudioEffect {
public:
    GuitarSuiteFx() : AudioEffect("afx.guitar_suite") {
        add("comp_on", "Compressor", 1, 0, 1); add("comp", "Compression", 30, 0, 100, "%");
        add("filter_on", "Filter", 0, 0, 1); add("filter", "Filter Type", 1, 0, 2); add("filterFreq", "Filter Frequency", 1200, 60, 12000, "Hz"); add("resonance", "Resonance", 20, 0, 100, "%");
        add("dist_on", "Distortion", 1, 0, 1); add("dist", "Distortion Type", 0, 0, 3); add("drive", "Drive", 40, 0, 100, "%");
        add("amp_on", "Amplifier", 1, 0, 1); add("amp", "Amplifier Box", 0, 0, 4);
        add("mix", "Mix", 100, 0, 100, "%");
        add("output", "Output Gain", 0, -24, 24, "dB");
    }

protected:
    void reset(int, int ch) override {
        m_tone.reset(ch), m_box.reset(ch);
        m_env = 0;
    }
    void process(AudioBuffer& b, int sr) override {
        m_dry = b;
        const std::size_t ch = at(b.channels()), n = b.frames();
        float* d = b.data();
        if (get("comp_on") > 0.5f) {
            const float amount = get("comp") / 100, over = db(-10 - 25 * amount), up = db(10 * amount), in = slow(4, sr), out = slow(140, sr);
            for (std::size_t i = 0; i < n; ++i) {
                float peak = 0;
                for (std::size_t c = 0; c < ch; ++c) peak = std::max(peak, std::fabs(d[i * ch + c]));
                m_env = peak + (peak > m_env ? in : out) * (m_env - peak);
                const float g = m_env > over ? std::pow(over / m_env, 0.75f * amount) : 1.0f;
                for (std::size_t c = 0; c < ch; ++c) d[i * ch + c] *= g * up;
            }
        }
        if (get("filter_on") > 0.5f) {
            constexpr std::array<audio::Shape, 3> kShapes{audio::Shape::LowPass, audio::Shape::HighPass, audio::Shape::BandPass};
            m_tone.set({audio::band(kShapes[at(std::clamp(static_cast<int>(std::lround(get("filter"))), 0, 2))], get("filterFreq"), 0.7 + 9 * get("resonance") / 100, 0, sr)});
            m_tone.run(b);
        }
        if (get("dist_on") > 0.5f) {
            const int kind = std::clamp(static_cast<int>(std::lround(get("dist"))), 0, 3);  // Overdrive, Fuzz, Crunch, Metal
            const float drive = 1 + get("drive") / 100 * (kind == 3 ? 60.0f : kind == 1 ? 40.0f : 18.0f), level = 1 / std::pow(drive, 0.55f);
            for (std::size_t i = 0; i < n * ch; ++i) {
                const float x = d[i] * drive;
                float y = 0;
                switch (kind) {
                case 0: y = std::tanh(x); break;
                case 1: y = x >= 0 ? 1 - std::exp(-x) : -0.8f + 0.8f * std::exp(x * 1.6f); break;
                case 2: y = x / (1 + std::fabs(x)) + 0.15f * std::tanh(x * 3); break;
                default: y = std::clamp(1.5f * std::tanh(x) - 0.5f * std::tanh(x * 3), -1.0f, 1.0f); break;
                }
                d[i] = y * level;
            }
        }
        if (get("amp_on") > 0.5f) {
            struct Box { double low, high, body, bodyDb, bite, biteDb; };
            // Small Combo, British Stack, American Stack, Bass Cabinet, Pocket Radio
            constexpr std::array<Box, 5> kBoxes{{{110, 5200, 400, 3, 2400, 4}, {80, 4600, 130, 4, 3100, 6}, {70, 5600, 100, 3, 4000, 3}, {40, 3200, 90, 6, 900, 2}, {450, 3400, 1100, 6, 2200, 5}}};
            const Box& x = kBoxes[at(std::clamp(static_cast<int>(std::lround(get("amp"))), 0, 4))];
            audio::Sections s{audio::band(audio::Shape::Peak, x.body, 1.0, x.bodyDb, sr), audio::band(audio::Shape::Peak, x.bite, 1.4, x.biteDb, sr)};
            audio::cut(s, true, x.low, 4, sr);
            audio::cut(s, false, x.high, 4, sr);
            m_box.set(std::move(s));
            m_box.run(b);
        }
        const float mix = get("mix") / 100, g = db(get("output"));
        const float* dry = m_dry.data();
        for (std::size_t i = 0; i < n * ch; ++i) d[i] = (dry[i] + (d[i] - dry[i]) * mix) * g;
    }

private:
    SectionRun m_tone, m_box;
    AudioBuffer m_dry;
    float m_env = 0;
};

}  // namespace

void registerAudioEffectsBatch5(AudioEffectRegistry& reg);
void registerAudioEffectsBatch5(AudioEffectRegistry& reg) {
    const std::string eq = "Filter and EQ", special = "Special";
    reg.add({"afx.notch_filter", "Notch Filter", eq, "Notch Filter", mk<NotchesFx>()});
    reg.add({"afx.scientific_filter", "Scientific Filter", eq, "Scientific Filter", mk<ScientificFx>()});
    reg.add({"afx.fft_filter", "FFT Filter", eq, "FFT Filter", mk<FftFilterFx>()});
    reg.add({"afx.convolution_reverb", "Convolution Reverb", "Reverb", "Convolution Reverb", mk<ConvolutionReverbFx>()});
    reg.add({"afx.mastering", "Mastering", special, "Mastering", mk<MasteringFx>()});
    reg.add({"afx.guitar_suite", "Guitar Suite", special, "Guitar Suite", mk<GuitarSuiteFx>()});
}

}  // namespace qd
