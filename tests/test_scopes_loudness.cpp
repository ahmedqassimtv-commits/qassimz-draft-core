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

namespace {
// How bright a trace is at a point, and the row where a column is brightest.
float lit(const Image& t, int x, int y) { const Color c = t.pixel(x, y); return std::max({c.r, c.g, c.b}); }
int brightestRow(const Image& t, int x) {
    int at = 0;
    for (int y = 1; y < t.height(); ++y) if (lit(t, x, y) > lit(t, x, at)) at = y;
    return at;
}
} // namespace

STEST(a_waveform_trace_puts_every_level_on_the_row_its_range_says) {
    using scopes::Trace;
    for (float v : {0.0f, 0.18f, 0.5f, 0.75f, 1.0f}) {
        const Image img(64, 36, display(v, v, v));
        // 0..100 % over 101 rows: one row to a percent, white on the first and black on the last.
        const Image rgb = scopes::drawTrace(img, Trace::Rgb, 90, 101);
        SCHECK(brightestRow(rgb, 45) == int(std::lround(100 - v * 100)));
        // The luma waveform runs -20..120, so the same level sits lower down the taller scale.
        const Image luma = scopes::drawTrace(img, Trace::Luma, 90, 141);
        SCHECK(brightestRow(luma, 45) == int(std::lround(120 - v * 100)));
    }
    const auto r = scopes::traceRange(Trace::Luma);
    SCHECK(r.low == -20 && r.high == 120 && scopes::traceRange(Trace::ParadeYuv).high == 100);
}

// Two levels that change with every pixel are two lines on the scope. Measured from a picture made smaller they were one,
// half way between, where the frame has nothing at all.
STEST(a_scope_measures_the_pixels_of_the_frame_and_not_their_average) {
    if (!mediaBackendAvailable()) return;
    Image img(640, 360, Color(0, 0, 0, 1));
    for (int y = 0; y < 360; ++y)
        for (int x = 0; x < 640; ++x) {
            const float v = (x + y) % 2 ? 0.25f : 0.75f;
            img.setPixel(x, y, display(v, v, v));
        }
    const std::string file = (fs::temp_directory_path() / "qd_scope_checks.png").string();
    MUST(writeImage(img, file));
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 640, 360, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    MUST(ed.addMediaClip(*seq, v1->id, file, Rational(0)));
    Renderer r(*project);
    ScopeKind k;
    SCHECK(scopeKindFromName("trace:rgb", k));
    const auto t = renderScope(r, *seq, Rational(1), k, 200, 101);
    SCHECK(t.ok());
    if (!t.ok()) return;
    for (int x : {20, 100, 180}) {
        SCHECK(lit(t.value(), x, 25) > 0.5f && lit(t.value(), x, 75) > 0.5f);
        SCHECK(lit(t.value(), x, 50) < 0.01f);
    }
}

// Every code the same number of times is an even surface, however tall the trace is: no row brighter or darker than the
// next. (278 rows is a panel of the program; 256 codes over it used to beat into dark lines.)
STEST(a_ramp_of_codes_is_an_even_surface) {
    Image img(256, 64, Color(0, 0, 0, 1));
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 256; ++x) {
            const float v = float((x * 97 + y * 4) % 256) / 255;
            img.setPixel(x, y, display(v, v, v));
        }
    for (int rows : {120, 200, 278, 300, 511, 700}) {
        const Image t = scopes::drawTrace(img, scopes::Trace::Rgb, 8, rows);
        float low = 1, high = 0;
        for (int y = 6; y < rows - 6; ++y) {
            float sum = 0;
            for (int x = 0; x < 8; ++x) sum += lit(t, x, y) / 8;
            low = std::min(low, sum), high = std::max(high, sum);
        }
        SCHECK(low > 0 && high / low < (rows < 256 ? 3.0f : 1.12f));
    }
}

STEST(a_trace_keeps_left_and_right_and_its_channels_apart) {
    using scopes::Trace;
    Image img(200, 50, display(0, 0, 0));
    for (int y = 0; y < 50; ++y) for (int x = 100; x < 200; ++x) img.setPixel(x, y, display(1, 0.5f, 0));
    const Image rgb = scopes::drawTrace(img, Trace::Rgb, 200, 101);
    SCHECK(brightestRow(rgb, 50) == 100);
    SCHECK(rgb.pixel(150, 0).r > 0.5f && rgb.pixel(150, 0).g < 0.01f);  // red is full on the right half only
    SCHECK(rgb.pixel(150, 50).g > 0.5f && rgb.pixel(150, 100).b > 0.5f && rgb.pixel(50, 0).r < 0.01f);
    // The parade gives each channel a third, each third the whole picture across.
    const Image parade = scopes::drawTrace(img, Trace::ParadeRgb, 300, 101);
    SCHECK(brightestRow(parade, 25) == 100 && brightestRow(parade, 75) == 0);
    SCHECK(brightestRow(parade, 175) == 50 && brightestRow(parade, 275) == 100);
    // Neutral colours put Cb and Cr on the middle row of a Y'CbCr parade.
    const Image grey = scopes::drawTrace(Image(60, 40, display(0.3f, 0.3f, 0.3f)), Trace::ParadeYuv, 300, 101);
    SCHECK(brightestRow(grey, 50) == 70 && brightestRow(grey, 150) == 50 && brightestRow(grey, 250) == 50);
    // The YC waveform's chroma is as far above the luma as below it.
    const Image yc = scopes::drawTrace(Image(60, 40, display(0.6f, 0.5f, 0.5f)), Trace::Yc, 60, 1001);
    const scopes::Signal s = scopes::signalOf(display(0.6f, 0.5f, 0.5f));
    const float c = std::sqrt(s.cb * s.cb + s.cr * s.cr);
    SCHECK(lit(yc, 30, int(std::lround(1000 - s.y * 1000))) > 0.5f);
    SCHECK(lit(yc, 30, int(std::lround(1000 - (s.y + c) * 1000))) > 0.3f && lit(yc, 30, int(std::lround(1000 - (s.y - c) * 1000))) > 0.3f);
    SCHECK(lit(scopes::drawTrace(Image(60, 40, display(0.6f, 0.5f, 0.5f)), Trace::YcNoChroma, 60, 1001), 30,
               int(std::lround(1000 - (s.y + c) * 1000))) < 0.01f);
}

STEST(clamping_counts_what_is_outside_at_the_edge_and_not_clamping_leaves_it_out) {
    using scopes::Trace;
    const Image over(64, 36, Color(2, 2, 2, 1));
    scopes::TraceOptions clamp;
    clamp.clamp = true;
    SCHECK(lit(scopes::drawTrace(over, Trace::Rgb, 64, 101, clamp), 30, 0) > 0.5f);
    const Image open = scopes::drawTrace(over, Trace::Rgb, 64, 101);
    SCHECK(lit(open, 30, brightestRow(open, 30)) < 0.01f);
    // The luma waveform has a place for it, above its 100 % line.
    const Image mild(64, 36, Color(1.2f, 1.2f, 1.2f, 1));
    SCHECK(brightestRow(scopes::drawTrace(mild, Trace::Luma, 64, 141), 30) < 20);
    SCHECK(brightestRow(scopes::drawTrace(mild, Trace::Luma, 64, 141, clamp), 30) == 20);
}

STEST(a_point_is_as_bright_whatever_else_is_in_the_picture) {
    // Dividing by the busiest point dimmed the whole trace when a black bar was added; the share of an even spread
    // does not.
    using scopes::Trace;
    auto ramp = [](bool bar) {
        Image img(256, 256, display(0, 0, 0));
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < 256; ++x) {
                const float v = bar && x < 32 ? 0.0f : float(y) / 255;
                img.setPixel(x, y, display(v, v, v));
            }
        return img;
    };
    const float plain = lit(scopes::drawTrace(ramp(false), Trace::Rgb, 256, 256), 200, 128);
    const float with = lit(scopes::drawTrace(ramp(true), Trace::Rgb, 256, 256), 200, 128);
    SCHECK(plain > 0.02f && std::fabs(plain - with) < 1e-5f);
}

STEST(a_vectorscope_trace_lands_on_the_targets_of_its_matrix) {
    using scopes::Trace;
    const int size = 400;
    auto brightest = [&](const Image& t) {
        // Compared with the same disc and nothing on it, so the disc's own tint does not count.
        const Image empty = scopes::drawTrace(Image(8, 8, Color(0, 0, 0, 1)), Trace::VectorYuv, size, size);
        // The middle of what is lit: a point is drawn softened, a few pixels across.
        double sx = 0, sy = 0, sum = 0;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const double d = t.pixel(x, y).g - empty.pixel(x, y).g;
                if (std::abs(x - size / 2) + std::abs(y - size / 2) <= 6 || d < 0.2) continue;
                sx += d * x; sy += d * y; sum += d;
            }
        const int bx = int(std::lround(sx / std::max(sum, 1e-9))), by = int(std::lround(sy / std::max(sum, 1e-9)));
        return std::pair{bx, by};
    };
    const float k = scopes::kVectorScale * size;
    struct Primary { float r, g, b; };
    for (const Primary p : {Primary{0.75f, 0, 0}, Primary{0, 0.75f, 0}, Primary{0, 0, 0.75f}, Primary{0.75f, 0.75f, 0}})
        for (auto m : {scopes::Matrix::Rec709, scopes::Matrix::Rec601}) {
            const float kr = m == scopes::Matrix::Rec709 ? 0.2126f : 0.299f, kb = m == scopes::Matrix::Rec709 ? 0.0722f : 0.114f;
            const float y = kr * p.r + (1 - kr - kb) * p.g + kb * p.b;
            scopes::TraceOptions opt;
            opt.matrix = m;
            const auto at = brightest(scopes::drawTrace(Image(32, 32, display(p.r, p.g, p.b)), Trace::VectorYuv, size, size, opt));
            SCHECK(std::abs(at.first - int(size / 2 + (p.b - y) / (2 * (1 - kb)) * k)) <= 1);
            SCHECK(std::abs(at.second - int(size / 2 - (p.r - y) / (2 * (1 - kr)) * k)) <= 1);
        }
    // HLS: full saturation at half of the scale from the centre, red straight up, whatever the lightness.
    auto up = [&](const Image& t, float sat) { return t.pixel(size / 2, int(size / 2 - 0.5f * sat * k) ).g; };
    SCHECK(up(scopes::drawTrace(Image(32, 32, display(1, 0, 0)), Trace::VectorHls, size, size), 1) > 0.5f);
    SCHECK(up(scopes::drawTrace(Image(32, 32, display(0.3f, 0, 0)), Trace::VectorHls, size, size), 1) > 0.5f);
    // By tonal range every pixel is in exactly one of the three.
    Image img(30, 10, display(0.2f, 0.1f, 0.1f));
    for (int y = 0; y < 10; ++y) for (int x = 10; x < 30; ++x) img.setPixel(x, y, x < 20 ? display(0.6f, 0.5f, 0.5f) : display(1, 0.9f, 0.9f));
    int shown = 0;
    for (auto t : {Trace::VectorShadows, Trace::VectorMidtones, Trace::VectorHighlights}) {
        const Image v = scopes::drawTrace(img, t, size, size);
        for (int y = 40; y < size - 40; ++y) for (int x = 40; x < size - 40; ++x) shown += v.pixel(x, y).g > 0.9f;
    }
    SCHECK(shown > 0 && shown < 120);
}

STEST(the_histogram_trace_reads_back_which_channels_are_where) {
    using scopes::Trace;
    Image img(100, 10, display(1, 0, 0));
    for (int y = 0; y < 10; ++y) for (int x = 50; x < 100; ++x) img.setPixel(x, y, display(0.5f, 0.5f, 0.5f));
    const Image h = scopes::drawTrace(img, Trace::Histogram, 80, 101);
    std::vector<uint8_t> px(80 * 101 * 4);
    h.toRGBA8(px.data(), 80 * 4);
    auto at = [&](int row, int c) { return px[size_t(row * 80 + 79) * 4 + size_t(c)] >= 150; };
    SCHECK(at(0, 0) && !at(0, 1) && !at(0, 2));      // only red reaches 100 %
    SCHECK(at(50, 0) && at(50, 1) && at(50, 2));     // all three at 50 %
    SCHECK(!at(100, 0) && at(100, 1) && at(100, 2)); // green and blue at 0
    SCHECK(!at(25, 0) && !at(25, 1) && !at(25, 2));
}

STEST(traces_have_names_and_a_wrong_one_is_refused) {
    ScopeKind a, b;
    SCHECK(scopeKindFromName("trace:luma", a) && scopeKindFromName("trace:luma;clamp;601", b) && a != b);
    for (const char* bad : {"trace:", "trace:lumen", "trace:luma;loud", "luma;clamp"}) {
        SCHECK(!scopeKindFromName(bad, a));
    }
    auto project = std::make_shared<Project>();
    Editor ed(project);
    auto seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
    auto v1 = ed.addTrack(*seq, TrackType::Video).value();
    NodeGraph g;
    g.setOutput(g.add(NodeRegistry::instance().create("source.gradient")));
    MUST(ed.addGeneratorClip(*seq, v1->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(2)));
    Renderer r(*project);
    for (const char* n : {"luma", "rgb", "yc", "yc-luma", "parade-rgb", "parade-yuv", "parade-rgb-white", "parade-yuv-white", "vector-yuv",
                          "vector-hls", "vector-shadows", "vector-midtones", "vector-highlights", "histogram"}) {
        ScopeKind k;
        SCHECK(scopeKindFromName(std::string("trace:") + n + ";clamp;2020", k));
        auto img = renderScope(r, *seq, Rational(1), k, 256, 160);
        SCHECK(img.ok() && img.value().height() == 160 && img.value().width() == (std::string(n).rfind("vector", 0) == 0 ? 160 : 256));
    }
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
