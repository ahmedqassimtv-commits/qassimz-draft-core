// Scopes (waveform, parade, vectorscope, histogram) and loudness (BS.1770-4 / EBU R128).
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <thread>

#include "qd/audio/Loudness.h"
#include "qd/image/ImageOps.h"
#include "qd/playback/Playback.h"
#include "qd/render/Analysis.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define STEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define SCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

constexpr double kTwoPi = 2 * 3.14159265358979323846;

// Linear colour whose display (sRGB-encoded) value is v.
Color display(float r, float g, float b) { return Color(srgbToLinear(r), srgbToLinear(g), srgbToLinear(b), 1); }

// Sine in dBFS (0 dBFS = full-scale sine), on the given channels.
AudioBuffer tone(double hz, double dbfs, double seconds, int rate, int channels, std::vector<int> on = {}, double phase = 0) {
    const size_t n = static_cast<size_t>(seconds * rate);
    AudioBuffer b(n, channels);
    const double a = std::pow(10.0, dbfs / 20.0);
    if (on.empty()) for (int c = 0; c < channels; ++c) on.push_back(c);
    for (size_t i = 0; i < n; ++i) {
        const float v = static_cast<float>(a * std::sin(kTwoPi * hz * double(i) / rate + phase));
        for (int c : on) b.data()[i * size_t(channels) + size_t(c)] = v;
    }
    return b;
}

double integratedOf(std::initializer_list<std::pair<double, double>> parts, int rate = 48000) { // (dBFS, seconds)
    audio::LoudnessMeter m(rate, 2);
    for (auto [db, s] : parts) m.add(tone(1000, db, s, rate, 2));
    return m.integrated();
}

} // namespace

STEST(scope_signal_is_display_referred_rec709) {
    auto s = scopes::signalOf(Color(1, 1, 1, 1));
    SCHECK(std::fabs(s.y - 1) < 1e-5f && std::fabs(s.cb) < 1e-5f && std::fabs(s.cr) < 1e-5f);
    auto half = scopes::signalOf(Color(0.5f, 0.5f, 0.5f, 0.5f)); // premultiplied white at 50 % alpha
    SCHECK(std::fabs(half.y - 1) < 1e-5f);
    auto red = scopes::signalOf(display(0.75f, 0, 0));
    const auto t = scopes::barTargets75()[0];
    SCHECK(std::fabs(red.r - 0.75f) < 1e-3f && std::fabs(red.cb - t.cb) < 1e-3f && std::fabs(red.cr - t.cr) < 1e-3f);
    SCHECK(red.cr > 0.3f && red.cb < -0.05f); // red sits up and to the left
    auto blue = scopes::signalOf(display(0, 0, 1));
    SCHECK(blue.cb > 0.49f && blue.cb < 0.51f);
}

STEST(waveform_histogram_vectorscope_count_what_is_there) {
    Image img(200, 100, Color(0, 0, 0, 1));
    for (int y = 0; y < 100; ++y)
        for (int x = 100; x < 200; ++x) img.setPixel(x, y, Color(1, 1, 1, 1));
    auto wf = scopes::waveform(img, 100, 120);
    // 120 levels over -10..110 IRE: 0 IRE is level 10, 100 IRE is level 110.
    SCHECK(wf.at(wf.luma, 10, 10) == 2 * 100); // 2 source columns per scope column, 100 rows
    SCHECK(wf.at(wf.luma, 90, 110) == 2 * 100);
    SCHECK(wf.at(wf.luma, 10, 110) == 0 && wf.at(wf.r, 90, 110) == 200);
    auto h = scopes::histogram(img);
    SCHECK(h.pixels == 20000 && h.luma[0] == 10000 && h.luma[255] == 10000);
    auto vs = scopes::vectorscope(img, 64);
    SCHECK(vs.counts[size_t(32 * 64 + 32)] == 20000); // everything neutral
    auto st = scopes::stats(img);
    SCHECK(std::fabs(st.minLuma) < 1e-3f && std::fabs(st.maxLuma - 100) < 1e-3f && std::fabs(st.meanLuma - 50) < 1e-3f);
    SCHECK(st.clippedHigh == 0);
    // Overs (HDR / super-white) are counted as clipped and stay visible above 100 IRE.
    img.fill(Color(2, 2, 2, 1));
    SCHECK(scopes::stats(img).clippedHigh == 1.0f);
    SCHECK(scopes::waveform(img, 10, 120).at(scopes::waveform(img, 10, 120).luma, 0, 110) == 0);
    // A 75 % red field lands on the red target.
    img.fill(display(0.75f, 0, 0));
    auto v2 = scopes::vectorscope(img, 256);
    size_t peakAt = 0;
    for (size_t i = 0; i < v2.counts.size(); ++i) if (v2.counts[i] > v2.counts[peakAt]) peakAt = i;
    const auto t = scopes::barTargets75()[0];
    const int px = int(peakAt % 256), py = int(peakAt / 256);
    SCHECK(std::abs(px - int(128 + t.cb * 256 * 0.9f)) <= 1 && std::abs(py - int(128 - t.cr * 256 * 0.9f)) <= 1);
    // Sampling every 2nd pixel sees a quarter of them.
    SCHECK(scopes::histogram(img, 2).pixels == 5000);
}

STEST(scopes_draw_and_render_from_a_sequence) {
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    NodeGraph g;
    auto grad = NodeRegistry::instance().create("source.gradient");
    g.setOutput(g.add(grad));
    MUST(ed.addGeneratorClip(*seq, v1->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(2)));
    Renderer r(*project);
    for (const char* name : {"waveform", "parade", "rgb", "vectorscope", "histogram"}) {
        ScopeKind k;
        SCHECK(scopeKindFromName(name, k));
        auto img = renderScope(r, *seq, Rational(1), k, 256, 160);
        SCHECK(img.ok());
        if (!img.ok()) continue;
        const int expectW = k == ScopeKind::Vectorscope ? 160 : 256;
        SCHECK(img.value().width() == expectW);
        float brightest = 0;
        for (int y = 0; y < img.value().height(); ++y)
            for (int x = 0; x < img.value().width(); ++x) brightest = std::max(brightest, img.value().pixel(x, y).g);
        SCHECK(brightest > 0.3f); // a trace was drawn
    }
    ScopeKind k;
    SCHECK(!scopeKindFromName("nope", k));
}

STEST(loudness_matches_ebu_tech_3341_reference_signals) {
    for (int rate : {48000, 44100}) {
        audio::LoudnessMeter m(rate, 2);
        m.add(tone(1000, -23, 20, rate, 2));
        SCHECK(std::fabs(m.integrated() + 23) < 0.1);
        SCHECK(std::fabs(m.momentary() + 23) < 0.1);
        SCHECK(std::fabs(m.shortTerm() + 23) < 0.1);
    }
    SCHECK(std::fabs(integratedOf({{-33, 20}}) + 33) < 0.1);
    SCHECK(std::fabs(integratedOf({{-36, 10}, {-23, 60}, {-36, 10}}) + 23) < 0.1);                     // case 3: relative gate
    SCHECK(std::fabs(integratedOf({{-72, 10}, {-36, 10}, {-23, 60}, {-36, 10}, {-72, 10}}) + 23) < 0.1); // case 4: + absolute gate
    // 0 dBFS 1 kHz on the left channel only reads -3.01 LUFS.
    audio::LoudnessMeter left(48000, 2);
    left.add(tone(1000, 0, 10, 48000, 2, {0}));
    SCHECK(std::fabs(left.integrated() + 3.01) < 0.1);
    // Silence is gated out entirely.
    audio::LoudnessMeter quiet(48000, 2);
    quiet.add(AudioBuffer(48000 * 3, 2));
    SCHECK(std::isinf(quiet.integrated()) && quiet.integrated() < 0);
}

STEST(loudness_range_true_peak_and_chunking) {
    // EBU Tech 3342: 20 s at -20 dBFS then 20 s at -30 dBFS -> LRA 10 LU.
    audio::LoudnessMeter m(48000, 2);
    m.add(tone(1000, -20, 20, 48000, 2));
    m.add(tone(1000, -30, 20, 48000, 2));
    SCHECK(std::fabs(m.loudnessRange() - 10) < 1.0);
    // A full-scale sine at fs/4, 45 degrees off the samples: sample peak -3 dB, true peak 0 dBTP.
    audio::LoudnessMeter tp(48000, 1);
    tp.add(tone(12000, 0, 1, 48000, 1, {}, kTwoPi / 8));
    SCHECK(std::fabs(tp.samplePeakDb() + 3.01) < 0.05);
    SCHECK(tp.truePeakDb() > -0.4 && tp.truePeakDb() < 0.2); // BS.1770 tolerance
    // Same numbers whatever the chunk size.
    AudioBuffer prog = tone(440, -18, 6, 48000, 2);
    audio::LoudnessMeter whole(48000, 2), parts(48000, 2);
    whole.add(prog);
    for (size_t at = 0; at < prog.frames();) {
        const size_t n = std::min<size_t>(777, prog.frames() - at);
        AudioBuffer c(n, 2);
        std::copy(prog.data() + at * 2, prog.data() + (at + n) * 2, c.data());
        parts.add(c);
        at += n;
    }
    SCHECK(whole.integrated() == parts.integrated() && whole.truePeakDb() == parts.truePeakDb() &&
           whole.shortTerm() == parts.shortTerm());
}

STEST(loudness_of_a_sequence_offline_and_live_in_playback) {
    if (!mediaBackendAvailable()) return;
    // 4 s of 1 kHz at -23 dBFS (AAC), placed on a timeline.
    auto dir = fs::temp_directory_path() / "qd_loudness";
    fs::create_directories(dir);
    const std::string path = (dir / "tone.mp4").string();
    {
        EncodeSettings es;
        es.width = 64;
        es.height = 36;
        es.frameRate = FrameRate{Rational(25)};
        es.audioFormat = AudioFormat{48000, 2};
        auto w = createMediaWriter(path, es);
        SCHECK(w.ok());
        if (!w.ok()) return;
        AudioBuffer all = tone(1000, -23, 4, 48000, 2);
        for (int f = 0; f < 100; ++f) {
            MUST(w.value()->writeVideo(ops::solid(64, 36, Color(0, 0, 0, 1))));
            AudioBuffer a(1920, 2);
            std::copy(all.data() + size_t(f) * 1920 * 2, all.data() + size_t(f + 1) * 1920 * 2, a.data());
            MUST(w.value()->writeAudio(a));
        }
        MUST(w.value()->finish());
    }
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 64, 36, FrameRate{Rational(25)});
    auto a1 = ed.addTrack(*seq, TrackType::Audio).value();
    SCHECK(ed.addMediaClip(*seq, a1->id, path, Rational(0)).ok());
    Renderer r(*project);
    auto rep = measureLoudness(r, *seq, Rational(1, 2), Rational(7, 2));
    SCHECK(rep.ok() && std::fabs(rep.value().integrated + 23) < 0.3 && rep.value().range < 1.0);
    SCHECK(rep.ok() && std::fabs(rep.value().seconds - 3) < 1e-6);

    // Live: the meter follows what the device pulls.
    PlaybackEngine::Options o;
    o.backend = RenderBackend::Cpu;
    PlaybackEngine pe(project, seq, o);
    pe.seek(Rational(1, 2));
    pe.play();
    std::vector<float> buf(1024 * 2);
    size_t pulled = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (pulled < size_t(48000 * 2.5) && std::chrono::steady_clock::now() < deadline) {
        if (pe.stats().bufferedAudioSec < 0.05) { std::this_thread::sleep_for(std::chrono::milliseconds(5)); continue; }
        pe.pullAudio(buf.data(), 1024);
        pulled += 1024;
    }
    pe.pause();
    const auto lv = pe.loudness();
    SCHECK(lv.seconds > 2.0);
    SCHECK(std::fabs(lv.momentary + 23) < 0.5);
    SCHECK(lv.truePeak < -22 && lv.truePeak > -24); // sine peak = its dBFS level
    pe.resetLoudness();
    SCHECK(pe.loudness().seconds == 0);
}
