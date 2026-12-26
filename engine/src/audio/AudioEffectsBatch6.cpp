// Draft Core engine - audio effects, batch 6: Surround Reverb, a room heard from all the speakers of 5.1, and Loudness
// Meter, which changes nothing and measures what runs through it.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

#include "RoomImpulse.h"
#include "qd/audio/AudioEffects.h"
#include "qd/audio/FilterRun.h"
#include "qd/audio/Loudness.h"

namespace qd {
namespace {

float db(float v) { return std::pow(10.0f, v / 20.0f); }

template <class T>
std::function<AudioEffectPtr()> mk() { return [] { return std::make_shared<T>(); }; }

// ================================================================ Surround Reverb
class SurroundReverbFx final : public AudioEffect {
public:
    SurroundReverbFx() : AudioEffect("afx.surround_reverb") {
        add("impulse", "Impulse", 1, 0, static_cast<float>(audio::kRooms.size() - 1));
        add("inCenter", "Center Input", 50, 0, 100, "%");
        add("inLfe", "LFE Input", 0, 0, 100, "%");
        add("size", "Room Size", 100, 20, 200, "%");
        add("dampLow", "Damping LF", 0, 0, 100, "%");
        add("dampHigh", "Damping HF", 30, 0, 100, "%");
        add("predelay", "Pre-Delay", 0, 0, 200, "ms");
        add("frontWidth", "Front Width", 100, 0, 200, "%");
        add("rearWidth", "Surround Width", 100, 0, 200, "%");
        add("centerWet", "Center Wet Level", 30, 0, 100, "%");
        add("leftRight", "L/R Balance", 0, -100, 100);
        add("frontBack", "F/B Balance", 0, -100, 100);
        add("mix", "Mix", 35, 0, 100, "%");
        add("output", "Gain", 0, -24, 24, "dB");
    }
    double tailSeconds() const override { return audio::kRooms[which()].seconds * most("size") / 100 * 1.2 + most("predelay") / 1000; }

protected:
    void reset(int sr, int ch) override {
        // Where the sound is of 5.1 each speaker but the low one has its own place in the room; else each channel has.
        m_run.assign(ch == 6 ? 5u : static_cast<std::size_t>(ch), {});
        m_line.assign(m_run.size() * static_cast<std::size_t>(sr / 4 + 1), 0.0f);
        m_at = 0;
        m_now = {};
    }
    void process(AudioBuffer& b, int sr) override {
        const std::size_t ch = static_cast<std::size_t>(b.channels()), n = b.frames(), wide = m_run.size();
        const std::array<float, 5> now{static_cast<float>(which()), get("size"), get("dampLow"), get("dampHigh"), static_cast<float>(sr)};
        if (now != m_now) {
            m_now = now;
            for (std::size_t c = 0; c < wide; ++c)
                m_run[c].set(audio::roomImpulse(audio::kRooms[which()], get("size") / 100, get("dampHigh") / 100, get("dampLow") / 100, sr, 15485863u + static_cast<unsigned>(c) * 32452843u));
        }
        const std::size_t line = m_line.size() / wide, late = std::min(line - 1, static_cast<std::size_t>(get("predelay") * 0.001f * static_cast<float>(sr)));
        float* d = b.data();
        m_wet.resize(n * wide);
        const float center = get("inCenter") / 100, low = get("inLfe") / 100;
        for (std::size_t i = 0; i < n; ++i) {
            const float* x = d + i * ch;
            float* in = &m_line[m_at * wide];
            if (ch == 6) {
                // A wall answers what is before it first, and what is across the room under it.
                const float mid = x[2] * center * 0.7f + x[3] * low * 0.7f;
                in[kL] = x[0] + 0.5f * x[4] + mid, in[kR] = x[1] + 0.5f * x[5] + mid, in[kC] = 0.5f * (x[0] + x[1]) + mid;
                in[kLs] = x[4] + 0.5f * x[0] + 0.7f * mid, in[kRs] = x[5] + 0.5f * x[1] + 0.7f * mid;
            } else {
                std::copy_n(x, wide, in);
            }
            std::copy_n(&m_line[(m_at + line - late) % line * wide], wide, &m_wet[i * wide]);
            m_at = (m_at + 1) % line;
        }
        for (std::size_t c = 0; c < wide; ++c) m_run[c].run(m_wet.data() + c, n, wide);

        const float mix = get("mix") / 100, g = db(get("output")), front = get("frontWidth") / 100, rear = get("rearWidth") / 100, middle = get("centerWet") / 100;
        const float side = get("leftRight") / 100, ends = get("frontBack") / 100;  // 100: only left, only front
        const float left = std::min(1.0f, 1 + side), right = std::min(1.0f, 1 - side), fore = std::min(1.0f, 1 + ends), back = std::min(1.0f, 1 - ends);
        const auto spread = [](float& a, float& z, float width) {
            const float m = (a + z) / 2, s = (a - z) / 2 * width;
            a = m + s, z = m - s;
        };
        for (std::size_t i = 0; i < n; ++i) {
            float* w = &m_wet[i * wide];
            float* x = d + i * ch;
            if (ch == 6) {
                const float m = (w[kL] + w[kR]) / 2;
                w[kC] = (m + (w[kC] - m) * std::min(1.0f, front)) * middle * fore;
                spread(w[kL], w[kR], front), spread(w[kLs], w[kRs], rear);
                w[kL] *= left * fore, w[kR] *= right * fore, w[kLs] *= left * back, w[kRs] *= right * back;
                constexpr std::array<std::size_t, 5> kTo{0, 1, 2, 4, 5};
                for (std::size_t c = 0; c < kTo.size(); ++c) x[kTo[c]] = (x[kTo[c]] * (1 - mix) + w[c] * mix) * g;
                x[3] *= g;  // the low channel excites the room and is not in it
            } else {
                if (ch == 2) spread(w[0], w[1], front), w[0] *= left, w[1] *= right;
                for (std::size_t c = 0; c < ch; ++c) x[c] = (x[c] * (1 - mix) + w[c] * mix) * g;
            }
        }
    }

private:
    enum Out : std::size_t { kL, kR, kC, kLs, kRs };
    std::size_t which() const { return static_cast<std::size_t>(std::clamp(static_cast<int>(std::lround(most("impulse"))), 0, static_cast<int>(audio::kRooms.size()) - 1)); }
    std::vector<audio::Convolver> m_run;
    std::vector<float> m_line, m_wet;
    std::size_t m_at = 0;
    std::array<float, 5> m_now{};
};

// ================================================================ Loudness Meter
// The sound is mixed ahead of what is heard, so a reading is kept for every tenth of a second and told at the playhead.
class LoudnessMeterFx final : public AudioEffect {
public:
    LoudnessMeterFx() : AudioEffect("afx.loudness_meter") {
        add("target", "Target Loudness", -23, -40, -5, "LUFS");
        add("peak", "Maximum True Peak", -1, -12, 0, "dB");
    }
    std::optional<LoudnessReading> loudnessAt(double seconds) const override {
        std::lock_guard lock(m_mutex);
        for (auto r = m_read.rbegin(); r != m_read.rend(); ++r)
            if (r->at <= seconds + 1e-6 && r->at > seconds - 0.5) {
                m_told = r->what;
                break;
            }
        return m_told;
    }
    void startOver() override {
        m_over.store(true, std::memory_order_relaxed);
        std::lock_guard lock(m_mutex);
        m_read.clear();
        m_told.reset();
    }

protected:
    void reset(int sr, int ch) override {
        m_meter.emplace(sr, ch);
        m_filled = 0;
        std::lock_guard lock(m_mutex);
        m_read.clear();
    }
    void process(AudioBuffer& b, int sr) override {
        if (m_over.exchange(false, std::memory_order_relaxed)) m_meter->reset(), m_filled = 0;
        const std::size_t tenth = static_cast<std::size_t>(std::max(1, sr / 10));
        for (std::size_t done = 0; done < b.frames();) {
            const std::size_t n = std::min(b.frames() - done, tenth - m_filled);
            m_meter->add(b.data() + done * static_cast<std::size_t>(b.channels()), n, b.channels());
            done += n;
            if ((m_filled += n) < tenth) break;
            m_filled = 0;
            const audio::LoudnessMeter& m = *m_meter;
            const Read read{double(startSample() + static_cast<int64_t>(done)) / sr,
                            {m.momentary(), m.shortTerm(), m.integrated(), m.loudnessRange(), m.truePeakDb(), m.maxMomentary(), m.maxShortTerm(), m.seconds()}};
            std::lock_guard lock(m_mutex);
            m_read.push_back(read);
            if (m_read.size() > 100) m_read.pop_front();
        }
    }

private:
    struct Read { double at; LoudnessReading what; };
    std::optional<audio::LoudnessMeter> m_meter;
    std::size_t m_filled = 0;
    std::atomic<bool> m_over{false};
    mutable std::mutex m_mutex;  // of what follows
    std::deque<Read> m_read;
    mutable std::optional<LoudnessReading> m_told;
};

}  // namespace

void registerAudioEffectsBatch6(AudioEffectRegistry& reg);
void registerAudioEffectsBatch6(AudioEffectRegistry& reg) {
    reg.add({"afx.surround_reverb", "Surround Reverb", "Reverb", "Surround Reverb", mk<SurroundReverbFx>()});
    reg.add({"afx.loudness_meter", "Loudness Meter", "Special", "Loudness Meter", mk<LoudnessMeterFx>()});
}

}  // namespace qd
