// Draft Core engine - audio effects that take out what a microphone hears too much of: Breath Control and Pop Remover.
#include <algorithm>
#include <cmath>

#include "qd/audio/AudioEffects.h"
#include "qd/audio/FilterRun.h"

namespace qd {
namespace {
using audio::Section;
using audio::Shape;

float slow(float ms, int sr) { return std::exp(-1.0f / (0.001f * ms * float(sr))); }
float toDb(float power) { return 10 * std::log10(power + 1e-12f); }

// One channel through one section.
struct Ear {
    Section s;
    double z1 = 0, z2 = 0;
    float hear(float in) {
        const double y = s.b0 * in + z1;
        z1 = s.b1 * in - s.a1 * y + z2 + 1e-24, z2 = s.b2 * in - s.a2 * y;
        return float(y);
    }
};
struct Level {  // the power of a sound, quick to rise and slower to fall
    float now = 0;
    float take(float v, float up, float down) {
        const float p = v * v, k = p > now ? up : down;
        return now = p + k * (now - p);
    }
};

// ================================================================ Breath Control
// A breath is air: it has no voice under it, it is well below the words, and it lasts. An "s" is air too, but it is over
// sooner and lies higher; it is let through.
class BreathFx final : public AudioEffect {
public:
    BreathFx() : AudioEffect("afx.breath_control") {
        add("sensitivity", "Sensitivity", 50, 0, 100, "%");
        add("reduction", "Reduction", 12, 0, 60, "dB");
        add("release", "Release", 40, 5, 500, "ms");
    }

protected:
    void reset(int sr, int) override {
        m_low.s = audio::band(Shape::BandPass, 220, 0.6, 0, sr), m_mid.s = audio::band(Shape::BandPass, 1800, 0.6, 0, sr), m_top.s = audio::band(Shape::HighPass, 6000, 0.7, 0, sr);
        m_low.z1 = m_low.z2 = m_mid.z1 = m_mid.z2 = m_top.z1 = m_top.z2 = 0;
        m_lowIs = m_midIs = m_topIs = m_all = {};
        m_voice = 1e-9f, m_floor = 1e-4f, m_for = 0, m_down = 0;
    }
    void process(AudioBuffer& b, int sr) override {
        const float sense = get("sensitivity") / 100, most = get("reduction");
        const float up = slow(4, sr), down = slow(25, sr), hold = slow(6000, sr), attack = slow(8, sr), back = slow(get("release"), sr), word = slow(3, sr);
        const float drop = slow(60, sr), rise = std::pow(10.0f, 0.2f / float(sr));  // up 2 dB a second
        const float under = 22 - 14 * sense, air = 9 - 12 * sense;  // dB: below the words; the air over the voice in it
        const int ch = b.channels(), wait = int(0.03f * float(sr));
        float* d = b.data();
        for (std::size_t i = 0; i < b.frames(); ++i, d += ch) {
            float in = 0;
            for (int c = 0; c < ch; ++c) in += d[c];
            in /= float(ch);
            const float low = m_lowIs.take(m_low.hear(in), up, down), mid = m_midIs.take(m_mid.hear(in), up, down), top = m_topIs.take(m_top.hear(in), up, down);
            const float all = m_all.take(in, up, down);
            m_voice = std::max(all, all + hold * (m_voice - all));
            m_floor = all < m_floor ? all + drop * (m_floor - all) : m_floor * rise;  // the room itself
            const float said = toDb(m_voice), now = toDb(all);
            const bool breath = now < said - under && now > toDb(m_floor) + 6 && now > said - 60 && toDb(mid) > toDb(low) + air && toDb(top) < toDb(mid) + 6;
            m_for = breath ? std::min(m_for + 1, wait) : std::max(0, m_for - 4);
            const float to = m_for >= wait ? most : m_for == 0 ? 0 : m_down;
            m_down = to + (to > m_down ? attack : now > said - under ? word : back) * (m_down - to);  // a word is never cut into
            if (m_down > 0.01f) {
                const float g = std::pow(10.0f, -m_down / 20);
                for (int c = 0; c < ch; ++c) d[c] *= g;
            }
        }
    }

private:
    Ear m_low, m_mid, m_top;
    Level m_lowIs, m_midIs, m_topIs, m_all;
    float m_voice = 0, m_floor = 0, m_down = 0;
    int m_for = 0;
};

// ================================================================ Pop Remover
// The burst of a "p" or a "b" on a close microphone is nearly all below the voice. While there is far more down there than a
// voice brings with it, what is below the cutoff is taken out; the rest of the time the sound is not touched.
class PopFx final : public AudioEffect {
public:
    PopFx() : AudioEffect("afx.pop_remover") {
        add("sensitivity", "Sensitivity", 50, 0, 100, "%");
        add("frequency", "Frequency", 140, 60, 300, "Hz");
        add("amount", "Amount", 100, 0, 100, "%");
    }

protected:
    void reset(int, int ch) override {
        m_cut.assign(std::size_t(ch) * 2, {});
        m_low = m_mid = {};
        m_lowIs = m_midIs = {};
        m_on = 0;
    }
    void process(AudioBuffer& b, int sr) override {
        const float hz = get("frequency"), amount = get("amount") / 100, from = 16 - 12 * get("sensitivity") / 100;  // dB of low over voice
        const int ch = b.channels();
        for (std::size_t k = 0; k < m_cut.size(); ++k) m_cut[k].s = audio::band(Shape::HighPass, hz * 1.4, k % 2 ? 1.3066 : 0.5412, 0, sr);
        m_low.s = audio::band(Shape::LowPass, hz * 0.7, 0.7, 0, sr), m_mid.s = audio::band(Shape::BandPass, 700, 0.5, 0, sr);
        const float up = slow(1.5f, sr), down = slow(30, sr), in1 = slow(2, sr), out1 = slow(45, sr);
        float* d = b.data();
        for (std::size_t i = 0; i < b.frames(); ++i, d += ch) {
            float in = 0;
            for (int c = 0; c < ch; ++c) in += d[c];
            in /= float(ch);
            const float low = toDb(m_lowIs.take(m_low.hear(in), up, down)), mid = toDb(m_midIs.take(m_mid.hear(in), up, down));
            const float to = low > -48 ? std::clamp((low - mid - from) / 6, 0.0f, 1.0f) : 0.0f;
            m_on = to + (to > m_on ? in1 : out1) * (m_on - to);
            for (int c = 0; c < ch; ++c) {
                const float without = m_cut[std::size_t(c) * 2 + 1].hear(m_cut[std::size_t(c) * 2].hear(d[c]));
                if (m_on > 1e-4f) d[c] += (without - d[c]) * m_on * amount;
            }
        }
    }

private:
    std::vector<Ear> m_cut;
    Ear m_low, m_mid;
    Level m_lowIs, m_midIs;
    float m_on = 0;
};
}  // namespace

void registerAudioEffectsRepair(AudioEffectRegistry& reg);
void registerAudioEffectsRepair(AudioEffectRegistry& reg) {
    const std::string repair = "Noise Reduction/Restoration";
    reg.add({"afx.breath_control", "Breath Control", repair, "", [] { return std::make_shared<BreathFx>(); }});
    reg.add({"afx.pop_remover", "Pop Remover", repair, "", [] { return std::make_shared<PopFx>(); }});
}

}  // namespace qd
