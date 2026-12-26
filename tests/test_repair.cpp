// A sound taken out of a sound: what is beside it stays, and the place is filled with what is around it.
#include <cmath>
#include <numbers>
#include <random>

#include "qd/audio/AudioEffects.h"
#include "qd/audio/FilterRun.h"
#include "qd/audio/Repair.h"
#include "qd/audio/RoomTone.h"
#include <algorithm>
#include <functional>

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define TEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define CHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::audio;

namespace {
constexpr int kRate = 48000;
struct Room {  // a hum of 300 Hz and a little hiss; a whistle of 3 kHz from 1.0 to 1.4 s
    std::vector<float> clean, heard;
    Room() {
        std::mt19937 r(7);
        std::normal_distribution<float> hiss(0, 0.003f);
        for (int i = 0; i < kRate * 3; ++i) {
            const double t = double(i) / kRate;
            clean.push_back(float(0.2 * std::sin(2 * std::numbers::pi * 300 * t)) + hiss(r));
            const double in = std::clamp(std::min(t - 1.0, 1.4 - t) / 0.01, 0.0, 1.0);
            heard.push_back(clean.back() + float(0.3 * in * std::sin(2 * std::numbers::pi * 3000 * t)));
        }
    }
    SourceSamples of(const std::vector<float>& s) const {
        return [&s](std::int64_t first, std::size_t count) -> Result<AudioBuffer> {
            AudioBuffer out(count, 1);
            for (std::size_t i = 0; i < count; ++i)
                if (const std::int64_t k = first + std::int64_t(i); k >= 0 && k < std::int64_t(s.size())) out.data()[i] = s[std::size_t(k)];
            return out;
        };
    }
};
double level(const std::vector<float>& s, double from, double to, double hz) {  // of one pitch, dB
    double a = 0, b = 0, n = 0;
    for (int i = int(from * kRate); i < int(to * kRate); ++i, ++n) a += s[std::size_t(i)] * std::cos(2 * std::numbers::pi * hz * i / kRate), b += s[std::size_t(i)] * std::sin(2 * std::numbers::pi * hz * i / kRate);
    return 20 * std::log10(2 * std::hypot(a, b) / n + 1e-9);
}
}  // namespace

TEST(repair_takes_a_whistle_out_and_leaves_the_rest) {
    const Room room;
    auto made = repairPatch({1.0, 1.4, 2500, 3500, 1}, kRate, 1, room.of(room.heard));
    CHECK(made.ok());
    if (!made) return;
    AudioBuffer all(room.heard.size(), 1);
    std::ranges::copy(room.heard, all.data());
    addPatch(all, 0, made.value());
    const std::vector<float> out(all.data(), all.data() + all.frames());
    CHECK(level(room.heard, 1.05, 1.35, 3000) > -12);
    CHECK(level(out, 1.05, 1.35, 3000) < -50);                                                              // gone
    CHECK(std::fabs(level(out, 1.05, 1.35, 300) - level(room.clean, 1.05, 1.35, 300)) < 0.05);               // the hum under it
    float most = 0;
    for (int i = 0; i < kRate * 3; ++i)
        if (i < int(0.95 * kRate) || i > int(1.45 * kRate)) most = std::max(most, std::fabs(out[std::size_t(i)] - room.heard[std::size_t(i)]));
    CHECK(most == 0.f);  // elsewhere, sample for sample
    // The same read in pieces is the same sound, and nothing chosen does nothing.
    AudioBuffer piece(1000, 1);
    std::copy_n(room.heard.begin() + 50000, 1000, piece.data());
    addPatch(piece, 50000, made.value());
    CHECK(std::equal(piece.data(), piece.data() + 1000, out.begin() + 50000));
    auto none = repairPatch({1.0, 1.4, 2500, 3500, 0}, kRate, 1, room.of(room.heard));
    CHECK(none.ok() && std::ranges::all_of(none.value().add.samples(), [](float v) { return std::fabs(v) < 1e-6f; }));
    CHECK(!repairPatch({1.0, 1.0, 100, 200, 1}, kRate, 1, room.of(room.heard)).ok());
    CHECK(!repairPatch({0, 60, 100, 200, 1}, kRate, 1, room.of(room.heard)).ok());
}

TEST(spectrogram_shows_a_sound_where_it_is) {
    const Room room;
    auto seen = spectrogram(0, 3, 300, 200, kRate, room.of(room.heard));
    CHECK(seen.ok());
    if (!seen) return;
    const auto at = [&](double t, double hz) { return int(seen.value()[std::size_t(199 - int(upOf(hz) * 200)) * 300 + std::size_t(t * 100)]); };
    CHECK(at(1.2, 3000) > 230);
    CHECK(at(0.5, 3000) < 140);
    CHECK(at(0.5, 300) > 220);
    CHECK(std::fabs(pitchAt(upOf(1234)) - 1234) < 1e-6);
    CHECK(readRepairs(repairsJson({{1, 2, 100, 200, 0.5f}})) == std::vector<RepairSpot>({{1, 2, 100, 200, 0.5f}}));
    CHECK(readRepairs(repairsJson({{2, 1, 100, 200, 1}, {0, 1, 300, 200, 1}})).empty());
}

namespace {
float power(const std::vector<float>& s, double from, double to) {  // dB
    double sum = 0, n = 0;
    for (int i = int(from * kRate); i < int(to * kRate); ++i, ++n) sum += double(s[std::size_t(i)]) * s[std::size_t(i)];
    return float(10 * std::log10(sum / n + 1e-12));
}
std::vector<float> through(const std::string& type, const std::vector<float>& s, const std::function<void(AudioEffect&)>& set = {}) {
    const auto fx = AudioEffectRegistry::instance().create(type);
    CHECK(fx != nullptr);
    if (!fx) return s;
    if (set) set(*fx);
    std::vector<float> out;
    for (std::size_t at = 0; at < s.size(); at += 700) {
        AudioBuffer b(std::min<std::size_t>(700, s.size() - at), 1);
        std::copy_n(s.begin() + std::ptrdiff_t(at), b.frames(), b.data());
        fx->run(b, kRate, std::int64_t(at), Rational(std::int64_t(at), kRate));
        out.insert(out.end(), b.data(), b.data() + b.frames());
    }
    return out;
}
// Words (a voice of 130 Hz with its overtones) at 0..1 and 2..3 s, an "s" at 1.0..1.12, a breath at 1.4..1.9.
struct Speech {
    std::vector<float> s;
    Speech() {
        std::mt19937 r(3);
        std::normal_distribution<float> hiss(0, 1);
        std::vector<float> air(std::size_t(3 * kRate)), top(air.size());
        for (std::size_t i = 0; i < air.size(); ++i) air[i] = hiss(r), top[i] = hiss(r);
        const auto shape = [](std::vector<float>& v, Sections all) {
            AudioBuffer b(v.size(), 1);
            std::ranges::copy(v, b.data());
            SectionRun run;
            run.set(std::move(all)), run.reset(1), run.run(b);
            std::copy_n(b.data(), v.size(), v.begin());
        };
        shape(air, {band(Shape::BandPass, 1700, 0.8, 0, kRate)});
        shape(top, {band(Shape::HighPass, 6000, 0.7, 0, kRate), band(Shape::HighPass, 6000, 0.7, 0, kRate)});
        const auto in = [](double t, double a, double z, double soft) { return std::clamp(std::min(t - a, z - t) / soft, 0.0, 1.0); };
        for (int i = 0; i < 3 * kRate; ++i) {
            const double t = double(i) / kRate, word = in(t, 0, 1, 0.03) + in(t, 2, 3, 0.03);
            double v = 0;
            for (int h = 1; h <= 24; ++h) v += std::sin(2 * std::numbers::pi * 130 * h * t + h) / h;
            s.push_back(float(0.15 * v * word + 0.12 * in(t, 1.0, 1.12, 0.01) * top[std::size_t(i)] + 0.02 * in(t, 1.4, 1.9, 0.08) * air[std::size_t(i)]) + 0.0003f * hiss(r));
        }
    }
};
}  // namespace

TEST(breath_control_lowers_breaths_and_nothing_else) {
    const Speech speech;
    const auto out = through("afx.breath_control", speech.s, [](AudioEffect& fx) { fx.set("reduction", 20); });
    const auto change = [&](double a, double z) { return power(out, a, z) - power(speech.s, a, z); };
    std::printf("  breath %.1f dB; words %.2f and %.2f dB; s %.2f dB\n", double(change(1.55, 1.8)), double(change(0.1, 0.95)), double(change(2.05, 2.9)), double(change(1.0, 1.12)));
    CHECK(change(1.55, 1.8) < -17);
    CHECK(std::fabs(change(0.1, 0.95)) < 0.1f && std::fabs(change(2.05, 2.9)) < 0.1f && std::fabs(change(1.0, 1.12)) < 0.2f);
}

TEST(pop_remover_takes_the_burst_and_leaves_the_voice) {
    const Speech speech;
    auto popped = speech.s;
    for (int i = 0; i < int(0.09 * kRate); ++i) {  // a "p" on the microphone, 45 Hz, just before the second word
        const double t = double(i) / kRate;
        popped[std::size_t(int(1.95 * kRate) + i)] += float(0.6 * std::sin(2 * std::numbers::pi * 45 * t) * std::sin(std::numbers::pi * t / 0.09));
    }
    const auto out = through("afx.pop_remover", popped), clean = through("afx.pop_remover", speech.s);
    std::printf("  burst %.1f dB; word after it %.2f dB; clean speech %.2f dB\n", double(power(out, 1.95, 2.0) - power(popped, 1.95, 2.0)), double(power(out, 2.2, 2.9) - power(speech.s, 2.2, 2.9)), double(power(clean, 0.05, 0.95) - power(speech.s, 0.05, 0.95)));
    CHECK(power(out, 1.95, 2.0) - power(popped, 1.95, 2.0) < -10);
    CHECK(std::fabs(power(out, 2.2, 2.9) - power(speech.s, 2.2, 2.9)) < 0.1f);
    CHECK(std::fabs(power(clean, 0.05, 0.95) - power(speech.s, 0.05, 0.95)) < 0.1f);
}

TEST(room_tone_sounds_like_the_room) {
    std::mt19937 r(5);
    std::normal_distribution<float> hiss(0, 0.004f);
    AudioBuffer take(std::size_t(12 * kRate), 2);  // a stereo room with a hum in it, somebody talking over 80 % of it
    for (std::size_t i = 0; i < take.frames(); ++i) {
        const double t = double(i) / kRate, hum = 0.004 * std::sin(2 * std::numbers::pi * 120 * t), talk = std::fmod(t, 3) < 2.4 ? 0.2 * std::sin(2 * std::numbers::pi * 400 * t) : 0;
        const float both = hiss(r);
        take.data()[i * 2] = float(hum + talk) + both, take.data()[i * 2 + 1] = float(hum + talk) + 0.5f * both + 0.5f * hiss(r);
    }
    const SourceSamples of = [&](std::int64_t first, std::size_t count) -> Result<AudioBuffer> {
        AudioBuffer out(count, 2);
        for (std::size_t i = 0; i < count; ++i)
            if (const std::int64_t k = first + std::int64_t(i); k >= 0 && k < std::int64_t(take.frames())) out.data()[i * 2] = take.data()[k * 2], out.data()[i * 2 + 1] = take.data()[k * 2 + 1];
        return out;
    };
    auto made = roomTone(0, 12, 5, kRate, 2, of);
    CHECK(made.ok());
    if (!made) return;
    const auto side = [](const AudioBuffer& b, std::size_t c, double from, double to) {
        std::vector<float> s(b.frames());
        for (std::size_t i = 0; i < s.size(); ++i) s[i] = b.data()[i * 2 + c];
        return power(s, from, to);
    };
    CHECK(made.value().frames() == std::size_t(5 * kRate));
    for (const std::size_t c : {0u, 1u}) CHECK(std::fabs(side(made.value(), c, 0.2, 4.8) - side(take, c, 2.5, 2.95)) < 1.0f);
    float most = 0;
    for (const float v : made.value().samples()) most = std::max(most, std::fabs(v));
    CHECK(most < 0.04f);  // no word in it
    CHECK(!roomTone(0, 12, 5, kRate, 2, [](std::int64_t, std::size_t n) -> Result<AudioBuffer> { return AudioBuffer(n, 2); }).ok());
}
