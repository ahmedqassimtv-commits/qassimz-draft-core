// Tests for the sound effects of batch 4, what batch 4 added to the Hard Limiter and the Multiband Compressor, the
// rows Effect Controls lays them out in, and the colours of clips.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <vector>

#include "../apps/filmdraft-2027/ui/AudioFxRows.h"
#include "../apps/shared/ClipLook.h"
#include "draftui/Tokens.h"
#include "qd/audio/AudioEffects.h"
#include "qd/audio/DynamicsCurve.h"
#include "qd/audio/Loudness.h"
#include "qd/core/Math.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define B4TEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define B4CHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

constexpr int SR = 48000;
using Setup = std::function<void(AudioEffect&)>;

AudioBuffer run(const std::string& type, AudioBuffer in, const Setup& setup = {}, std::size_t block = 512) {
    auto fx = AudioEffectRegistry::instance().create(type);
    B4CHECK(fx != nullptr);
    if (!fx) return in;
    if (setup) setup(*fx);
    const auto ch = static_cast<std::size_t>(in.channels());
    for (std::size_t off = 0; off < in.frames(); off += block) {
        const std::size_t n = std::min(block, in.frames() - off);
        AudioBuffer part(n, in.channels());
        std::copy_n(in.data() + off * ch, n * ch, part.data());
        fx->run(part, SR, static_cast<int64_t>(off), Rational(static_cast<int64_t>(off), SR));
        std::copy_n(part.data(), n * ch, in.data() + off * ch);
    }
    return in;
}

AudioBuffer tone(double hz, float amp, double seconds, int ch = 1, double phase = 0) {
    AudioBuffer b(static_cast<std::size_t>(seconds * SR), ch);
    for (std::size_t i = 0; i < b.frames(); ++i)
        for (int c = 0; c < ch; ++c)
            b.data()[i * static_cast<std::size_t>(ch) + static_cast<std::size_t>(c)] = amp * static_cast<float>(std::sin(2 * 3.14159265358979 * hz * static_cast<double>(i) / SR + phase));
    return b;
}

float peak(const AudioBuffer& b, std::size_t from = 0) {
    float p = 0;
    for (std::size_t i = from * static_cast<std::size_t>(b.channels()); i < b.frames() * static_cast<std::size_t>(b.channels()); ++i) p = std::max(p, std::fabs(b.data()[i]));
    return p;
}

float levelDb(const AudioBuffer& b, std::size_t from) {
    double sum = 0;
    const std::size_t ch = static_cast<std::size_t>(b.channels()), n = (b.frames() - from) * ch;
    for (std::size_t i = from * ch; i < b.frames() * ch; ++i) sum += static_cast<double>(b.data()[i]) * b.data()[i];
    return 10 * std::log10(static_cast<float>(sum / static_cast<double>(n)) + 1e-20f);
}

double truePeakDb(const AudioBuffer& b) {
    audio::LoudnessMeter m(SR, b.channels());
    m.add(b);
    return m.truePeakDb();
}

bool finite(const AudioBuffer& b) {
    return std::all_of(b.data(), b.data() + b.frames() * static_cast<std::size_t>(b.channels()), [](float v) { return std::isfinite(v); });
}

const std::vector<std::string> kNew{"afx.analog_delay", "afx.dynamics_processing", "afx.tube_compressor", "afx.graphic_eq", "afx.vocal_enhancer", "afx.click_remover"};

}  // namespace

B4TEST(fx_batch4_is_registered_and_survives_being_saved) {
    for (const auto& type : kNew) {
        auto fx = AudioEffectRegistry::instance().create(type);
        B4CHECK(fx != nullptr);
        if (!fx) continue;
        const auto& [key, param] = *fx->params().begin();
        fx->set(key, param.maxValue);
        auto again = audioEffectFromJson(fx->toJson());
        B4CHECK(again && again->type() == type && again->get(key) == param.maxValue);
    }
}

// Every value at either end, silence, and full scale: the sound stays a number, whatever the size of the blocks.
B4TEST(fx_batch4_stays_finite_at_every_limit_and_does_not_depend_on_the_block) {
    std::vector<std::string> all = kNew;
    all.insert(all.end(), {"afx.hard_limiter", "afx.multiband_compressor"});
    const AudioBuffer loud = tone(997, 1.0f, 0.4, 2), none(4800, 2);
    for (const auto& type : all) {
        for (const bool high : {false, true}) {
            const Setup ends = [high](AudioEffect& f) {
                for (const auto& [key, p] : std::map<std::string, AudioParam>(f.params())) f.set(key, high ? p.maxValue : p.minValue);
            };
            const AudioBuffer out = run(type, loud, ends);
            B4CHECK(finite(out));
            B4CHECK(finite(run(type, none, ends)));
            const AudioBuffer small = run(type, loud, ends, 37);
            B4CHECK(std::equal(out.data(), out.data() + out.frames() * 2, small.data()));
        }
    }
}

B4TEST(fx_analog_delay_repeats_where_it_is_told_and_never_runs_away) {
    AudioBuffer click(SR, 1);
    click.data()[0] = 0.5f;
    const auto loudest = [](const AudioBuffer& b, std::size_t from, std::size_t to) {
        const float* first = b.data() + from;
        return from + static_cast<std::size_t>(std::max_element(first, b.data() + to, [](float x, float y) { return std::fabs(x) < std::fabs(y); }) - first);
    };
    const AudioBuffer out = run("afx.analog_delay", click, [](AudioEffect& f) { f.set("dry", 0); f.set("wet", 100); f.set("feedback", 60); });
    const std::size_t one = loudest(out, 100, 14000), two = loudest(out, 15000, 24000);
    B4CHECK(one >= 9600 && one < 9610);   // 200 ms
    B4CHECK(two >= 19200 && two < 19220);
    B4CHECK(std::fabs(out.data()[two]) < std::fabs(out.data()[one]));
    const AudioBuffer howl = run("afx.analog_delay", tone(440, 0.8f, 12), [](AudioEffect& f) { f.set("feedback", 200); f.set("wet", 100); f.set("delay", 50); });
    B4CHECK(finite(howl) && peak(howl) < 6.0f);
    // Spread 0: the echoes of a sound on one side come out of the middle.
    AudioBuffer side(SR / 2, 2);
    side.data()[0] = 0.5f;
    const AudioBuffer middle = run("afx.analog_delay", side, [](AudioEffect& f) { f.set("dry", 0); f.set("spread", 0); });
    bool same = true;
    for (std::size_t i = 0; i < middle.frames(); ++i) same = same && std::fabs(middle.data()[i * 2] - middle.data()[i * 2 + 1]) < 1e-7f;
    B4CHECK(same && peak(middle) > 0.001f);
    auto fx = AudioEffectRegistry::instance().create("afx.analog_delay");
    fx->set("feedback", 0);
    B4CHECK(std::fabs(fx->tailSeconds() - 0.2) < 1e-6);
    fx->set("feedback", 150);
    B4CHECK(fx->tailSeconds() == 10.0);
}

B4TEST(fx_dynamics_processing_follows_its_curve) {
    const AudioBuffer loud = tone(1000, 0.5f, 1), before = loud;
    const AudioBuffer untouched = run("afx.dynamics_processing", loud);
    float off = 0;
    for (std::size_t i = 0; i < before.frames(); ++i) off = std::max(off, std::fabs(untouched.data()[i] - before.data()[i]));
    B4CHECK(off < 1e-5f);
    // Everything over -20 dB held to -20: a sine that peaks at -6 comes out near -20.
    const AudioBuffer held = run("afx.dynamics_processing", loud, [](AudioEffect& f) { f.set("p4_out", -20); f.set("attack", 0.1f); f.set("release", 1000); });
    const float peakDb = 20 * std::log10(peak(held, SR / 2));
    B4CHECK(std::fabs(peakDb + 20) < 0.6f);
    // Points given out of order, or on top of one another, still make a curve that only rises, smooth or not.
    for (const bool smooth : {false, true}) {
        const DynamicsCurve curve({{{0, -10}, {-100, -100}, {-40, -45}, {-40, -20}, {}, {}, {}, {}}}, smooth);
        bool rises = true;
        for (float x = -100; x < 0; x += 0.25f) rises = rises && curve.out(x + 0.25f) >= curve.out(x) - 1e-3f;
        B4CHECK(rises && std::fabs(curve.out(0) + 10) < 1e-3f && std::fabs(curve.out(-100) + 100) < 1e-3f);
    }
}

B4TEST(fx_hard_limiter_true_peak_and_unlinked_channels) {
    // A quarter of the sample rate, 45 degrees off: every sample is 3 dB under what the wave reaches.
    const AudioBuffer in = tone(12000, 1.0f, 1, 2, 3.14159265358979 / 4);
    const Setup plain = [](AudioEffect& f) { f.set("ceiling", -1); f.set("inputBoost", 6); };
    const AudioBuffer samples = run("afx.hard_limiter", in, plain);
    const AudioBuffer between = run("afx.hard_limiter", in, [&](AudioEffect& f) { plain(f); f.set("truePeak", 1); });
    B4CHECK(truePeakDb(samples) > 0.5);
    B4CHECK(truePeakDb(between) <= -0.95);
    // Bursts of noise, where the gain has to move: it is still held.
    AudioBuffer bursts(SR, 1);
    std::uint32_t s = 1;
    for (std::size_t i = 0; i < bursts.frames(); ++i) {
        s = s * 1664525u + 1013904223u;
        bursts.data()[i] = (static_cast<float>(s >> 8) / 8388608.0f - 1) * ((i / 3000) % 2 ? 1.0f : 0.05f);
    }
    B4CHECK(truePeakDb(run("afx.hard_limiter", bursts, [&](AudioEffect& f) { plain(f); f.set("truePeak", 1); })) <= -0.9);
    // Loud on the left, quiet on the right: linked, the right goes down with it; unlinked, it is left alone.
    AudioBuffer sides(SR, 2);
    for (std::size_t i = 0; i < sides.frames(); ++i) {
        const float x = static_cast<float>(std::sin(0.13 * static_cast<double>(i)));
        sides.data()[i * 2] = 2 * x;
        sides.data()[i * 2 + 1] = 0.1f * x;
    }
    const auto right = [&](float link) {
        const AudioBuffer out = run("afx.hard_limiter", sides, [link](AudioEffect& f) { f.set("ceiling", 0); f.set("link", link); });
        float p = 0;
        for (std::size_t i = SR / 2; i < out.frames(); ++i) p = std::max(p, std::fabs(out.data()[i * 2 + 1]));
        return p;
    };
    B4CHECK(right(1) < 0.06f);
    B4CHECK(right(0) > 0.099f);
}

B4TEST(fx_multiband_solo_bypass_gain_and_crossovers) {
    const AudioBuffer low = tone(60, 0.1f, 1), high = tone(5000, 0.1f, 1);
    const std::size_t from = SR / 2;
    const Setup firstAlone = [](AudioEffect& f) { f.set("b1_solo", 1); };
    B4CHECK(levelDb(run("afx.multiband_compressor", low, firstAlone), from) > levelDb(low, from) - 6);
    B4CHECK(levelDb(run("afx.multiband_compressor", high, firstAlone), from) < -80);
    const Setup up = [](AudioEffect& f) { f.set("b3_gain", 6); f.set("b3_thresh", 0); f.set("limiter", 0); };
    const float raised = levelDb(run("afx.multiband_compressor", high, up), from) - levelDb(high, from);
    B4CHECK(std::fabs(raised - 6) < 0.5f);
    const float passed = levelDb(run("afx.multiband_compressor", high, [&](AudioEffect& f) { up(f); f.set("b3_bypass", 1); }), from) - levelDb(high, from);
    B4CHECK(std::fabs(passed) < 0.5f);
    // Move the crossovers and 5 kHz is in band 4.
    const Setup fourth = [](AudioEffect& f) { f.set("x_high", 2500); f.set("b4_solo", 1); };
    B4CHECK(levelDb(run("afx.multiband_compressor", high, fourth), from) > levelDb(high, from) - 6);
}

B4TEST(fx_graphic_eq_tube_and_vocal_enhancer_do_what_they_say) {
    const std::size_t from = SR / 2;
    const auto change = [&](const std::string& type, double hz, float amp, const Setup& setup) {
        const AudioBuffer in = tone(hz, amp, 1);
        return levelDb(run(type, in, setup), from) - levelDb(in, from);
    };
    B4CHECK(std::fabs(change("afx.graphic_eq", 1000, 0.1f, {})) < 0.01f);
    B4CHECK(std::fabs(change("afx.graphic_eq", 1000, 0.1f, [](AudioEffect& f) { f.set("band06", 12); }) - 12) < 0.2f);
    B4CHECK(std::fabs(change("afx.graphic_eq", 125, 0.1f, [](AudioEffect& f) { f.set("band06", 12); })) < 0.3f);
    B4CHECK(std::fabs(change("afx.tube_compressor", 1000, 0.01f, {})) < 0.1f);       // quiet: left as it is
    B4CHECK(change("afx.tube_compressor", 1000, 0.9f, {}) < -8);                      // loud: held down
    B4CHECK(change("afx.vocal_enhancer", 3000, 0.1f, {}) > 3);                        // a voice is lifted
    B4CHECK(change("afx.vocal_enhancer", 2600, 0.1f, [](AudioEffect& f) { f.set("mode", 2); }) < -3);  // music makes room
    B4CHECK(std::fabs(change("afx.vocal_enhancer", 3000, 0.1f, [](AudioEffect& f) { f.set("amount", 0); })) < 0.01f);
}

B4TEST(fx_click_remover_takes_the_clicks_and_leaves_the_sound) {
    constexpr std::size_t kLate = 32;
    const AudioBuffer clean = tone(440, 0.3f, 2);
    AudioBuffer dirty = clean;
    const std::vector<std::size_t> clicks{10000, 25001, 40007, 61234, 80000};
    for (const std::size_t at : clicks) {
        dirty.data()[at] += 0.5f;
        dirty.data()[at + 1] -= 0.4f;
    }
    const AudioBuffer out = run("afx.click_remover", dirty), kept = run("afx.click_remover", clean);
    float left = 0, harm = 0;
    for (std::size_t i = 200; i + kLate < clean.frames(); ++i) {
        left = std::max(left, std::fabs(out.data()[i + kLate] - clean.data()[i]));
        harm = std::max(harm, std::fabs(kept.data()[i + kLate] - clean.data()[i]));
    }
    std::printf("  clicks of 0.5 leave %.4f; a clean tone is changed by %.6f\n", static_cast<double>(left), static_cast<double>(harm));
    B4CHECK(left < 0.02f);
    B4CHECK(harm == 0.0f);
}

// Effect Controls: every parameter of every sound effect is reachable exactly once, as a row or in the graph.
B4TEST(audio_fx_rows_show_every_parameter_once) {
    namespace ax = fd::audiofx;
    for (const auto& entry : AudioEffectRegistry::instance().entries()) {
        std::vector<std::pair<std::string, ax::Limits>> has;
        const auto fx = entry.factory();
        for (const auto& [key, p] : fx->params()) has.emplace_back(key, ax::Limits{p.minValue, p.maxValue, p.unit});
        std::multiset<std::string> seen;
        for (const auto& row : ax::rows(entry.type, has)) {
            if (row.kind == ax::Kind::Heading || row.kind == ax::Kind::Graph) continue;
            seen.insert(row.key);
            if (row.kind == ax::Kind::Choice)  // a word for every value the engine takes
                B4CHECK(row.choices.size() == static_cast<std::size_t>(std::lround(fx->params().at(row.key).maxValue)) + 1);
        }
        for (const auto& [key, limits] : has) B4CHECK(seen.count(key) == (ax::drawnInGraph(entry.type, key) ? 0u : 1u));
        for (const auto& row : ax::layout(entry.type))  // and no row names a parameter that is not there
            if (row.kind == ax::Kind::Value || row.kind == ax::Kind::Choice) B4CHECK(fx->params().count(row.key) == 1);
    }
    const ax::Limits delay{10, 8000, "ms"}, gain{-24, 24, "dB"};
    B4CHECK(std::fabs(ax::fromSlider(ax::toSlider(200, delay), delay) - 200) < 1e-6);
    B4CHECK(ax::shown(200, delay) == "200 ms" && ax::shown(-0.01, gain) == "0.0 dB" && ax::shown(2, {1, 30, ":1"}) == "2.0:1");
}

// A name can be read on every label, and a wave on its ground.
B4TEST(clip_look_reads_on_every_label) {
    int black = 0;
    for (const auto& label : draftui::kLabels) {
        const auto look = cliplook::picture(label.clip);
        B4CHECK(cliplook::contrast(look.name, look.fill) >= 3.0);
        black += look.name.rgba != 0xFFFFFFFFu;
        for (const bool soft : {false, true}) {
            const auto sound = cliplook::sound(label.clip, soft);
            B4CHECK(cliplook::contrast(sound.wave, sound.fill) >= (soft ? 3.0 : 4.5));
            B4CHECK(sound.name.rgba == 0xFFFFFFFFu);
        }
    }
    B4CHECK(black >= 2 && black <= 6);  // only the light labels
}
