// The sound effects that are read as a line over the pitches: what the window draws is what the sound does.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>

#include "qd/audio/AudioEffects.h"
#include "qd/audio/FilterRun.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define STEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define SFCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
constexpr int kSr = 48000;

using Setup = std::function<void(AudioEffect&)>;
AudioBuffer through(const std::string& type, AudioBuffer in, const Setup& setup, std::size_t block = 500) {
    const auto fx = AudioEffectRegistry::instance().create(type);
    if (!fx) return {};
    setup(*fx);
    const std::size_t ch = std::size_t(in.channels());
    for (std::size_t off = 0; off < in.frames(); off += block) {
        AudioBuffer part(std::min(block, in.frames() - off), in.channels());
        std::copy_n(in.data() + off * ch, part.frames() * ch, part.data());
        fx->run(part, kSr, std::int64_t(off), Rational(std::int64_t(off), kSr));
        std::copy_n(part.data(), part.frames() * ch, in.data() + off * ch);
    }
    return in;
}

// The level a pitch comes out at, in dB, against what went in.
double heard(const std::string& type, float hz, const Setup& setup) {
    const AudioBuffer in = audio::sine(hz, kSr, kSr, 1, 0.1f), out = through(type, in, setup);
    double a = 0, b = 0;
    for (std::size_t i = kSr / 2; i < out.frames(); ++i) a += double(in.data()[i]) * in.data()[i], b += double(out.data()[i]) * out.data()[i];
    return 10 * std::log10(b / a + 1e-20);
}
double lineOf(const std::string& type, float hz, const Setup& setup) {
    const auto fx = AudioEffectRegistry::instance().create(type);
    setup(*fx);
    const auto get = [&](const std::string& k) { return fx->params().at(k).value.valueAt(Time{}); };
    return audio::gainDb(type == "afx.parametric_eq" ? audio::parametricSections(get, kSr) : type == "afx.notch_filter" ? audio::notchSections(get, kSr) : audio::scientificSections(get, kSr), hz, kSr);
}
}  // namespace

STEST(sound_line_on_the_graph_is_what_is_heard) {
    const std::pair<const char*, Setup> cases[] = {
        {"afx.parametric_eq", [](AudioEffect& f) {
             f.set("p1Gain", 9), f.set("p4Gain", -12), f.set("p4Freq", 700), f.set("p4Q", 3), f.set("hp_on", 1), f.set("hpFreq", 150), f.set("hpSlope", 4), f.set("lp_on", 1), f.set("lpFreq", 6000);
         }},
        {"afx.notch_filter", [](AudioEffect& f) { f.set("n1Freq", 700), f.set("n1Gain", -24), f.set("width", 0); }},
        {"afx.scientific_filter", [](AudioEffect& f) { f.set("family", 2), f.set("mode", 2), f.set("cutoff", 300), f.set("highCutoff", 3000), f.set("order", 4); }},
        {"afx.scientific_filter", [](AudioEffect& f) { f.set("family", 0), f.set("mode", 1), f.set("cutoff", 400), f.set("order", 5); }},
    };
    for (const auto& [type, setup] : cases)
        for (const float hz : {100.f, 400.f, 700.f, 2000.f, 7000.f}) {
            const double drawn = lineOf(type, hz, setup), got = heard(type, hz, setup);
            const bool ok = std::fabs(drawn - got) < 0.3 || (drawn < -70 && got < -70);
            if (!ok) std::printf("  %s at %.0f Hz: drawn %.2f, heard %.2f\n", type, double(hz), drawn, got);
            SFCHECK(ok);
        }
}

STEST(sound_classic_filters_meet_their_edges) {
    using namespace audio;
    for (const Family f : {Family::Bessel, Family::Butterworth, Family::Chebyshev, Family::Chebyshev2})
        for (int order = 1; order <= 10; ++order) {
            const double edge = f == Family::Chebyshev ? -1 : -3.01;
            for (const auto& [pass, at, stop] : {std::tuple{Pass::Low, 1000.0, 15000.0}, {Pass::High, 1000.0, 40.0}, {Pass::Band, 1000.0, 40.0}, {Pass::Band, 5000.0, 22000.0}, {Pass::Stop, 1000.0, 2300.0}}) {
                const auto s = classic(f, pass, order, 1000, 5000, 1, 60, kSr);
                SFCHECK(std::fabs(gainDb(s, at, kSr) - edge) < 0.05);
                SFCHECK(gainDb(s, stop, kSr) < -18);
            }
        }
}

STEST(sound_drawn_filter_follows_its_line_and_is_not_late) {
    const Setup line = [](AudioEffect& f) {
        f.set("points", 4);
        const float at[4][2] = {{20, 0}, {800, 0}, {1600, -30}, {20000, -30}};
        for (int i = 0; i < 4; ++i) f.set("p" + std::to_string(i + 1) + "_hz", at[i][0]), f.set("p" + std::to_string(i + 1) + "_db", at[i][1]);
    };
    SFCHECK(std::fabs(heard("afx.fft_filter", 300, line)) < 0.3);
    SFCHECK(std::fabs(heard("afx.fft_filter", 5000, line) + 30) < 0.5);
    // A flat line leaves the sound as it was, sample for sample: nothing comes out late against the picture.
    const AudioBuffer in = audio::sine(440, 9000, kSr, 2, 0.5f), out = through("afx.fft_filter", in, [](AudioEffect&) {}, 333);
    float worst = 0;
    for (std::size_t i = 0; i < in.samples().size(); ++i) worst = std::max(worst, std::fabs(in.data()[i] - out.data()[i]));
    SFCHECK(worst < 1e-3f);
}

STEST(sound_long_impulse_is_the_plain_sum) {
    std::vector<float> h(1999), x(7000);
    unsigned seed = 1;
    const auto roll = [&seed] { return float(((seed = seed * 1103515245u + 12345u) >> 16) & 32767u) / 16384 - 1; };
    for (float& v : h) v = roll() * 0.1f;
    for (float& v : x) v = roll();
    std::vector<float> y = x;
    audio::Convolver c;
    c.set(h);
    for (std::size_t i = 0, n = 1; i < y.size(); i += n, n = n * 3 % 701 + 1) c.run(y.data() + i, std::min(n, y.size() - i), 1), n = std::min(n, y.size() - i);
    double worst = 0;
    for (std::size_t i = 0; i < x.size(); i += 5) {
        double sum = 0;
        for (std::size_t t = 0; t < h.size() && t <= i; ++t) sum += double(h[t]) * x[i - t];
        worst = std::max(worst, std::fabs(sum - y[i]));
    }
    SFCHECK(worst < 1e-4);
}

STEST(sound_new_effects_do_what_they_say_and_keep_up) {
    // The reverb rings on after the sound, longer in a cathedral than in a room.
    AudioBuffer click(kSr * 2, 2);
    click.data()[0] = click.data()[1] = 1;
    const auto rings = [&](float impulse) {
        const AudioBuffer out = through("afx.convolution_reverb", click, [&](AudioEffect& f) { f.set("impulse", impulse), f.set("mix", 100); });
        double late = 0;
        for (std::size_t i = kSr; i < out.samples().size() / 2; ++i) late += double(out.data()[i * 2]) * out.data()[i * 2];
        return late;
    };
    SFCHECK(rings(2) > 100 * rings(0));
    // The maximizer brings a quiet mix up and stays under its ceiling.
    const AudioBuffer quiet = audio::sine(330, kSr, kSr, 2, 0.4f), up = through("afx.mastering", quiet, [](AudioEffect& f) { f.set("loudness", 100); });
    SFCHECK(up.peak() > 0.9f && up.peak() <= 1.0f);
    const AudioBuffer same = through("afx.mastering", quiet, [](AudioEffect&) {});
    float worst = 0;
    for (std::size_t i = 0; i < same.samples().size(); ++i) worst = std::max(worst, std::fabs(same.data()[i] - quiet.data()[i]));
    SFCHECK(worst < 1e-4f);  // at rest it changes nothing
    // Each runs well faster than the sound lasts, or it could not be played.
    for (const char* type : {"afx.convolution_reverb", "afx.fft_filter", "afx.mastering", "afx.guitar_suite", "afx.graphic_eq30", "afx.scientific_filter", "afx.parametric_eq"}) {
        const AudioBuffer in = audio::sine(220, kSr * 2, kSr, 2, 0.3f);
        const auto began = std::chrono::steady_clock::now();
        (void)through(type, in, [&](AudioEffect& f) { if (std::string(type) == "afx.convolution_reverb") f.set("impulse", 2); else if (std::string(type) == "afx.mastering") f.set("reverb", 50), f.set("exciter", 50); }, 1024);
        const double share = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() / 2;
        std::printf("  %s: %.1f %% of real time\n", type, share * 100);
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
        SFCHECK(share < 10);  // the sanitizers make everything many times slower; that it ends is what is asked of it here
#else
        SFCHECK(share < 0.5);
#endif
    }
}
