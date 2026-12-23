// Waveforms: what is drawn is what is in the file, at every zoom, and the drawing fills the pixels its numbers say.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "../apps/shared/Waveform.h"
#include "qassimz/draft.h"
#include "qd/audio/AudioBuffer.h"
#include "qd/audio/Peaks.h"
#include "qd/media/Media.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define WTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define WCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path dir() {
    const fs::path d = fs::temp_directory_path() / "qd_waveform_tests";
    fs::create_directories(d);
    return d;
}

// A 16-bit stereo WAV, written by hand so nothing of the engine is on both sides of the test.
std::string wav(const char* name, int rate, const std::vector<float>& left, const std::vector<float>& right) {
    const auto path = (dir() / name).string();
    std::ofstream f(path, std::ios::binary);
    auto put = [&f](std::uint32_t v, int n) { f.write(reinterpret_cast<const char*>(&v), n); };
    const auto bytes = static_cast<std::uint32_t>(left.size() * 4);
    f.write("RIFF", 4); put(36 + bytes, 4); f.write("WAVEfmt ", 8); put(16, 4); put(1, 2); put(2, 2);
    put(static_cast<std::uint32_t>(rate), 4); put(static_cast<std::uint32_t>(rate) * 4, 4); put(4, 2); put(16, 2); f.write("data", 4); put(bytes, 4);
    for (std::size_t i = 0; i < left.size(); ++i)
        for (const float v : {left[i], right[i]}) {
            const auto s = static_cast<std::int16_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767));
            f.write(reinterpret_cast<const char*>(&s), 2);
        }
    return path;
}

// A sound with something to find: a rising tone, quiet noise, one loud sample below the line, silence at the end.
struct Sound { std::vector<float> l, r; int rate = 48000; };
Sound sound(double seconds) {
    Sound s;
    const auto n = static_cast<std::size_t>(seconds * s.rate);
    s.l.resize(n);
    s.r.resize(n);
    unsigned seed = 7;
    for (std::size_t i = 0; i < n; ++i) {
        const double t = double(i) / s.rate;
        seed = seed * 1664525u + 1013904223u;
        const float noise = float(seed >> 16) / 65535.0f - 0.5f;
        s.l[i] = t > seconds * 0.9 ? 0.0f : float((0.1 + 0.7 * t / seconds) * std::sin(2 * 3.14159265358979 * 90 * t)) + noise * 0.05f;
        s.r[i] = t > seconds * 0.9 ? 0.0f : noise * 0.4f;
    }
    s.r[n / 3] = -0.95f;
    return s;
}

bool waitUntil(const std::function<bool()>& done) {
    for (int i = 0; i < 1000 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return done();
}

// The extremes of the samples under each column, counted plainly.
qd_peak plain(const std::vector<float>& s, double a, double b) {
    const auto lo = std::size_t(std::max(0.0, std::floor(a))), hi = std::min(s.size(), std::size_t(std::max(std::ceil(b), std::floor(a) + 1)));
    qd_peak p{1, -1, 0};
    double e = 0;
    for (std::size_t i = lo; i < hi; ++i) { p.low = std::min(p.low, s[i]); p.high = std::max(p.high, s[i]); e += double(s[i]) * s[i]; }
    p.rms = float(std::sqrt(e / double(std::max<std::size_t>(1, hi - lo))));
    return p;
}

} // namespace

WTEST(a_waveform_shows_the_extremes_of_the_samples_at_every_zoom) {
    const Sound s = sound(40);
    const std::string path = wav("rising.wav", s.rate, s.l, s.r);
    qd_waveform* w = qd_waveform_open(path.c_str(), nullptr);
    WCHECK(w != nullptr);
    WCHECK(waitUntil([&] { return qd_waveform_status(w, nullptr, nullptr, nullptr, nullptr) == 1; }));
    double seconds = 0, ready = 0;
    int channels = 0, rate = 0;
    WCHECK(qd_waveform_status(w, &seconds, &ready, &channels, &rate) == 1);
    WCHECK(std::fabs(seconds - 40) < 0.01 && std::fabs(ready - 40) < 0.01 && channels == 2 && rate == 48000);
    const float bit = 2.0f / 32767;
    // From the whole file across a screen to ten samples a pixel.
    for (const double span : {40.0, 11.0, 3.0, 0.8, 0.25})
        for (const int channel : {0, 1}) {
            const int columns = 1000;
            const double from = 13.0 / 40 * (40 - span);
            std::vector<qd_peak> got(columns);
            unsigned before = qd_waveform_revision(w);
            WCHECK(qd_waveform_columns(w, channel, from, from + span, columns, got.data()) == 1);
            const double per = span / columns * s.rate;
            if (per < audio::Peaks::kStretch) {  // the samples are fetched: ask again when they are there
                waitUntil([&] { return qd_waveform_revision(w) != before || channel == 1; });
                (void)qd_waveform_columns(w, channel, from, from + span, columns, got.data());
            }
            const auto& mine = channel ? s.r : s.l;
            int tooSmall = 0, tooBig = 0, rmsOff = 0;
            for (int c = 0; c < columns; ++c) {
                const double a = from * s.rate + per * c;
                const qd_peak exact = plain(mine, a, a + per);
                // Never less than what is there, and never more than what is within a stretch of the column.
                const double slack = per < audio::Peaks::kStretch ? 1 : std::max(256.0, per / 2);
                const qd_peak near = plain(mine, a - slack - 1, a + per + slack + 1);
                const auto& g = got[std::size_t(c)];
                tooSmall += g.high < exact.high - bit || g.low > exact.low + bit;
                tooBig += g.high > near.high + bit || g.low < near.low - bit;
                rmsOff += std::fabs(g.rms - exact.rms) > 0.05f;
            }
            WCHECK(tooSmall == 0);
            WCHECK(tooBig == 0);
            WCHECK(rmsOff < columns / 20);
        }
    // One loud sample in forty seconds is there with the whole file on screen: averages lose it, extremes do not.
    std::vector<qd_peak> all(500);
    WCHECK(qd_waveform_columns(w, 1, 0, 40, 500, all.data()) == 1);
    WCHECK(std::fabs(std::min_element(all.begin(), all.end(), [](auto& a, auto& b) { return a.low < b.low; })->low + 0.95f) < 0.001f);
    // Outside the file and in its silent end there is nothing.
    WCHECK(qd_waveform_columns(w, 0, 38, 46, 100, all.data()) == 1);
    WCHECK(all[10].high == 0 && all[10].low == 0 && all[99].high == 0 && all[99].low == 0);
    qd_waveform_free(w);
}

WTEST(a_waveform_is_measured_once_and_again_when_the_file_changes) {
    const fs::path cache = dir() / "cache";
    std::error_code ec;
    fs::remove_all(cache, ec);
    Sound s = sound(6);
    const std::string path = wav("kept.wav", s.rate, s.l, s.r);
    auto peakOfAll = [&] {
        qd_waveform* w = qd_waveform_open(path.c_str(), cache.string().c_str());
        WCHECK(waitUntil([&] { return qd_waveform_status(w, nullptr, nullptr, nullptr, nullptr) == 1; }));
        std::vector<qd_peak> p(100);
        (void)qd_waveform_columns(w, 0, 0, 6, 100, p.data());
        qd_waveform_free(w);
        return std::max_element(p.begin(), p.end(), [](auto& a, auto& b) { return a.high < b.high; })->high;
    };
    const float first = peakOfAll();
    auto files = [&] { return std::distance(fs::directory_iterator(cache), fs::directory_iterator{}); };
    WCHECK(files() == 1);
    WCHECK(std::fabs(peakOfAll() - first) < 1e-6f && files() == 1);
    for (auto& v : s.l) v *= 0.5f;
    s.l.push_back(0);
    s.r.push_back(0);
    wav("kept.wav", s.rate, s.l, s.r);
    WCHECK(std::fabs(peakOfAll() - first / 2) < 0.01f);
    // A damaged file in the cache is measured again, not believed.
    for (const auto& f : fs::directory_iterator(cache)) fs::resize_file(f.path(), fs::file_size(f.path()) / 2);
    WCHECK(std::fabs(peakOfAll() - first / 2) < 0.01f);
}

WTEST(a_waveform_that_cannot_be_read_says_so_and_closing_early_is_safe) {
    qd_waveform* none = qd_waveform_open((dir() / "missing.wav").string().c_str(), nullptr);
    WCHECK(waitUntil([&] { return qd_waveform_status(none, nullptr, nullptr, nullptr, nullptr) == -1; }));
    WCHECK(std::string(qd_waveform_error(none)).size() > 3);
    qd_peak p[4];
    WCHECK(qd_waveform_columns(none, 0, 0, 1, 4, p) == 1 && p[2].high == 0);
    qd_waveform_free(none);
    WCHECK(qd_waveform_open("", nullptr) == nullptr && qd_waveform_columns(nullptr, 0, 0, 1, 4, p) == 0);
    const Sound s = sound(30);
    const std::string path = wav("early.wav", s.rate, s.l, s.r);
    for (int i = 0; i < 5; ++i) {
        qd_waveform* w = qd_waveform_open(path.c_str(), nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(i * 3));
        qd_waveform_free(w);
    }
}

WTEST(a_drawn_waveform_fills_the_pixels_its_numbers_say) {
    const waveform::Look look{draftui::rgb(0x204060), draftui::rgb(0x80C0FF), draftui::rgb(0xFF0000)};
    const std::vector<qd_peak> c = {{-0.5f, 0.5f, 0.25f}, {0, 0, 0}, {-0.2f, 1.0f, 0.4f}, {0.2f, 0.6f, 0.4f}};
    std::vector<std::uint8_t> px;
    waveform::draw(c, 101, 1.0f, look, px);
    auto at = [&](int x, int y) { return px.data() + (std::size_t(y) * c.size() + std::size_t(x)) * 4; };
    WCHECK(at(0, 24)[3] == 0 && at(0, 26)[3] == 255 && at(0, 74)[3] == 255 && at(0, 76)[3] == 0);  // half of the reach each way
    WCHECK(at(0, 30)[0] == 0x20 && at(0, 50)[0] == 0x80);                                         // the RMS brighter inside
    WCHECK(at(1, 50)[3] == 255 && at(1, 48)[3] == 0 && at(1, 52)[3] == 0);                        // silence is a line
    WCHECK(at(2, 1)[0] == 0xFF && at(2, 1)[1] == 0);                                              // full scale is marked
    // Twice the gain is twice the height, and it does not leave the lane.
    waveform::draw(c, 101, 2.0f, look, px);
    WCHECK(at(0, 1)[3] == 255 && at(0, 99)[3] == 255 && px.size() == 101 * 4 * 4);
}

// A tone drawn closer than its own cycle is a solid block, not a comb; a pause stays a pause and starts where it starts.
WTEST(a_standing_waveform_has_no_gaps_inside_a_sound_and_keeps_its_edges) {
    constexpr int kColumns = 400, kFrom = 100, kTo = 300;
    constexpr double kEach = 0.0005;  // half a millisecond a column
    const int reach = waveform::reachOf(kEach);
    WCHECK(reach == 13);
    WCHECK(waveform::reachOf(0.02) == 0 && waveform::reachOf(0.00002) == 0);  // far out, and close enough to see a cycle
    std::vector<qd_peak> c(std::size_t(kColumns + 2 * reach));
    for (int i = kFrom; i < kTo; ++i) {
        const float v = float(0.8 * std::sin(2 * 3.14159265358979 * 100 * (i - kFrom + 0.5) * kEach));  // 100 Hz
        c[std::size_t(i + reach)] = {std::min(v, 0.f), std::max(v, 0.f), std::fabs(v)};
    }
    std::vector<std::uint8_t> px;
    constexpr int kRows = 100;
    waveform::drawStanding(c, reach, kRows, 1.0f, draftui::rgb(0x80C0FF), false, px);
    WCHECK(px.size() == std::size_t(kColumns) * kRows * 4);
    const auto tall = [&](int x) {
        int n = 0;
        for (int y = 0; y < kRows; ++y) n += px[(std::size_t(y) * kColumns + std::size_t(x)) * 4 + 3] != 0;
        return n;
    };
    int least = kRows, most = 0;
    for (int x = kFrom + 8; x < kTo - 8; ++x) {
        least = std::min(least, tall(x));
        most = std::max(most, tall(x));
    }
    WCHECK(least >= 78 && most <= 80);
    WCHECK(tall(kFrom - 1) == 1 && tall(kTo) == 1 && tall(10) == 1 && tall(390) == 1);  // nothing leaks into the silence
}
