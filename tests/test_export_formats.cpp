// The export matrix (order 6.3): every row the program can offer is a row this build and this machine can write,
// proven here by writing the file and reading it back. A row that cannot run says why and writes nothing.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "qd/media/ExportFit.h"
#include "qd/media/ExportFormats.h"
#include "qd/media/Media.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define MXTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define MXCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path dir() {
    const fs::path d = fs::temp_directory_path() / "qd_export_matrix";
    std::error_code ec;
    fs::create_directories(d, ec);
    return d;
}

// One second of a 440 Hz tone as a WAV: the sound the rows carry.
std::string toneFile() {
    const std::string path = (dir() / "tone.wav").string();
    if (fs::exists(path)) return path;
    EncodeSettings es;
    es.audioOnly = true;
    es.audioCodec = "pcm_s16le";
    es.audioFormat = AudioFormat{48000, 2};
    auto w = createMediaWriter(path, es);
    if (!w) return {};
    for (int block = 0; block < 10; ++block) {
        AudioBuffer a(4800, 2);
        for (size_t i = 0; i < a.frames(); ++i) {
            const double t = double(block * 4800 + int(i)) / 48000.0;
            const float v = float(0.4 * std::sin(2 * 3.14159265358979 * 440.0 * t));
            a.data()[i * 2] = a.data()[i * 2 + 1] = v;
        }
        MUST(w.value()->writeAudio(a));
    }
    MUST(w.value()->finish());
    return path;
}

// One second of moving picture and of tone. Detail matters: a flat colour compresses to the same few bytes at every
// quality (measured: a flat 320x180 frame is 2315 bytes at CRF 16 and 2285 at CRF 26, which is no difference at all),
// so a quality setting could not show in the file size. A ramp from a dark blue to a bright yellow costs real bits at
// high quality and few at low quality (7691 against 3438 in the same measurement), which is what the acceptance test
// needs to see. The tone matters the same way for the sound bit rate.
struct Strip {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    Strip() {
        seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
        auto v = ed.addTrack(*seq, TrackType::Video).value();
        auto a = ed.addTrack(*seq, TrackType::Audio).value();
        NodeGraph g;
        auto ramp = NodeRegistry::instance().create("source.gradient");
        ramp->setColor("from", Color(0.05f, 0.1f, 0.35f, 1));
        ramp->setColor("to", Color(0.95f, 0.75f, 0.15f, 1));
        g.setOutput(g.add(ramp));
        MUST(ed.addGeneratorClip(*seq, v->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(1), "Ramp").ok());
        MUST(ed.addMediaClip(*seq, a->id, toneFile(), Rational(0), Rational(0), Rational(1)).ok());
    }
};

// The codec a written file reads back as. The reader reports the name of the decoder that opened the stream, and a
// build may decode the same coding with a different decoder: this one decodes AV1 with libdav1d, so the file reads
// back as "libdav1d" and not "av1". Each family therefore accepts every decoder that carries it.
bool codecMatches(const std::string& got, const std::string& wanted) {
    const std::string name = got.substr(0, got.find(" (")); // "h264 (d3d11va)" is still H.264
    if (wanted == "h264") return name == "h264";
    if (wanted == "hevc") return name == "hevc";
    if (wanted == "av1") return name == "av1" || name == "libdav1d" || name == "libaom-av1";
    // APNG is PNG with an animation chunk: the encoder is "apng", but what a reader opens is the PNG decoder, and it
    // is right to call it png. The animation is proved by the file having more than one frame, not by its name.
    if (wanted == "apng") return name == "png" || name == "apng";
    if (wanted == "libvpx-vp9") return name == "vp9" || name == "libvpx-vp9";
    if (wanted == "prores_ks") return name == "prores" || name == "prores_ks";
    if (wanted == "dnxhd") return name == "dnxhd";
    if (wanted == "mpeg4") return name == "mpeg4";
    return name.rfind(wanted, 0) == 0;
}

} // namespace

MXTEST(export_matrix_rows_each_name_one_format) {
    std::vector<std::string> ids;
    for (const ExportFormat& f : exportFormats()) ids.push_back(f.id);
    std::sort(ids.begin(), ids.end());
    MXCHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end());  // no id twice
    MXCHECK(!ids.empty());
    for (const ExportFormat& f : exportFormats()) {
        MXCHECK(!f.label.empty() && !f.extension.empty());
        MXCHECK(f.available ? f.reason.empty() : !f.reason.empty());
        MXCHECK(findExportFormat(f.id) != nullptr);
    }
    MXCHECK(findExportFormat("no-such-format") == nullptr);
}

MXTEST(export_matrix_lists_four_groups_in_the_order_the_program_shows_them) {
    const std::string json = exportFormatsJson();
    MXCHECK(json.find("\"video\"") != std::string::npos);
    MXCHECK(json.find("\"audio\"") != std::string::npos);
    MXCHECK(json.find("\"sequence\"") != std::string::npos);
    MXCHECK(json.find("\"still\"") != std::string::npos);
    MXCHECK(json.find("\"default\":\"h264-mp4\"") != std::string::npos);
    // Every format in the list appears in the JSON, and a format that cannot run carries its reason.
    for (const ExportFormat& f : exportFormats()) {
        MXCHECK(json.find("\"id\":\"" + f.id + "\"") != std::string::npos);
        if (!f.available) MXCHECK(json.find(f.reason) != std::string::npos);
    }
    MXCHECK(json.find("\"available\":false") != std::string::npos || json.find("\"available\":true") != std::string::npos);
}

// x265 runs its own worker pool with its own synchronisation, which ThreadSanitizer cannot see: it reports a race
// inside the library and, because the job runs halt_on_error=1, the whole test binary dies and the run produces no
// summary at all - so every count gate after it fails too (run 50499492420). Suppressing it is not possible: the
// reported frame is ThreadSanitizer's own memset interceptor, not an x265 symbol. The H.265 rows are proven by the
// Linux, ASAN and Windows jobs; here they are skipped, with a line saying why, rather than taking the run down.
//
// One function on purpose: every test that walks the matrix calls it, so a new test cannot forget the guard and turn
// a library's own race into another lane's red run - which is what the sound test did when it was added without it.
bool runsUnderThreadSanitizer(const ExportFormat& f) {
#if defined(__SANITIZE_THREAD__)
    if (f.codec == "hevc") {
        std::printf("  %s: skipped under ThreadSanitizer (x265's own thread pool)\n", f.id.c_str());
        return false;
    }
#else
    (void)f;
#endif
    return true;
}

// The guard above is a decision, and a decision nobody checks drifts. This test is the check: it walks the matrix and
// asserts, row by row, that the guard skips exactly the H.265 rows and nothing else - so if someone removes the skip
// the TSan job goes red here rather than as an unexplained race in another lane's run, and if someone widens the skip
// to a coding it was never meant to cover, this fails too. It encodes nothing, so it is safe under every sanitizer.
MXTEST(export_matrix_the_guard_skips_the_h265_rows_and_nothing_else) {
    [[maybe_unused]] int skipped = 0;
    for (const ExportFormat& f : videoExportFormats()) {
        const bool runs = runsUnderThreadSanitizer(f);
        const bool shouldSkip = f.codec == "hevc";
#if defined(__SANITIZE_THREAD__)
        MXCHECK(runs == !shouldSkip);
        if (!runs) ++skipped;
#else
        MXCHECK(runs);  // no sanitizer: nothing is skipped, whatever the coding
        (void)shouldSkip;
#endif
    }
#if defined(__SANITIZE_THREAD__)
    // The matrix has two H.265 rows; if that ever changes, this says so instead of quietly moving a count.
    MXCHECK(skipped == 2);
#endif
}

// The rule that matters: every row offered is a row that writes and reads back. One check per row for being
// offered, then the file itself for the ones this machine can write.
MXTEST(export_matrix_every_offered_video_row_writes_a_file_a_reader_opens) {
    if (!mediaBackendAvailable()) return;
    Strip clip;
    int written = 0;
    for (const ExportFormat& f : videoExportFormats()) {
        MXCHECK(f.available || !f.reason.empty());
        if (!f.available) continue;
        if (!runsUnderThreadSanitizer(f)) continue;
        const std::string path = (dir() / ("row." + f.extension)).string();
        std::error_code ec;
        fs::remove(path, ec);
        Renderer r(*clip.project);
        Renderer::ExportOptions eo;
        eo.encode.videoCodec = f.codec;
        eo.encode.container = f.container;
        eo.encode.profile = f.profile;
        eo.encode.audioCodec = f.audioCodec;
        eo.encode.withAudio = !f.audioCodec.empty();
        eo.encode.hardware = HardwareMode::Off;
        // What qd_export_run passes for this row: a format that is also a shape (DV, XDCAM HD) writes its own frame
        // size, and the picture is fitted into it.
        eo.encode.requiredWidth = f.width;
        eo.encode.requiredHeight = f.height;
        eo.encode.pixelFormat = f.pixelFormat;
        auto res = r.exportSequence(*clip.seq, path, eo);
        if (!res) std::printf("  %s: %s\n", f.id.c_str(), res.error().message.c_str());
        MXCHECK(res.ok());
        if (!res) continue;
        ++written;
        {
            auto reader = openMediaReader(path);
            MXCHECK(reader.ok());
            if (!reader) continue;
            const MediaInfo& i = reader.value()->info();
            MXCHECK(i.hasVideo);
            if (!codecMatches(i.videoCodec, f.codec))
                std::printf("  %s: wrote %s, read back as %s\n", f.id.c_str(), f.codec.c_str(), i.videoCodec.c_str());
            MXCHECK(codecMatches(i.videoCodec, f.codec));
            // The row's size when it requires one, the sequence's own when it does not.
            MXCHECK(i.width == (f.width > 0 ? f.width : 320));
            MXCHECK(i.height == (f.height > 0 ? f.height : 180));
            MXCHECK(f.audioCodec.empty() ? !i.hasAudio : i.hasAudio);
            auto frame = reader.value()->videoFrame(Rational(0));
            if (!frame) std::printf("  %s: frame did not decode: %s\n", f.id.c_str(), frame.error().message.c_str());
            MXCHECK(frame.ok());
        }
        MXCHECK(fs::file_size(path, ec) > 1000);
        fs::remove(path, ec);
        // Every profile the row offers is written too: a profile in the list that has never been produced is the
        // same claim as a format that has never been produced.
        for (const std::string& profile : f.profiles) {
            const std::string ppath = (dir() / ("profile_" + profile + "." + f.extension)).string();
            fs::remove(ppath, ec);
            Renderer pr(*clip.project);
            Renderer::ExportOptions peo = eo;
            peo.encode.profile = profile;
            auto pres = pr.exportSequence(*clip.seq, ppath, peo);
            if (!pres) std::printf("  %s %s: %s\n", f.id.c_str(), profile.c_str(), pres.error().message.c_str());
            MXCHECK(pres.ok());
            if (!pres) continue;
            auto preader = openMediaReader(ppath);
            MXCHECK(preader.ok());
            if (preader) MXCHECK(codecMatches(preader.value()->info().videoCodec, f.codec));
            fs::remove(ppath, ec);
        }
    }
    MXCHECK(written > 0);
}

// Every sound a row offers is a sound this build can really write into that container. The row test above writes each
// row once, with its default sound; this one writes each row once per option, because an option in the page that no
// test has written is the same claim as a format that no test has written. It is what makes adding Opus to the MP4
// rows a fact rather than an intention.
MXTEST(export_matrix_every_sound_a_row_offers_is_written) {
    if (!mediaBackendAvailable()) return;
    Strip clip;
    int written = 0;
    for (const ExportFormat& f : videoExportFormats()) {
        if (!f.available || f.audioOptions.empty()) continue;
        if (!runsUnderThreadSanitizer(f)) continue;
        for (const ExportAudioOption& a : f.audioOptions) {
            const std::string path = (dir() / ("sound_" + f.id + "_" + a.codec + "." + f.extension)).string();
            std::error_code ec;
            fs::remove(path, ec);
            Renderer r(*clip.project);
            Renderer::ExportOptions eo;
            eo.encode.videoCodec = f.codec;
            eo.encode.container = f.container;
            eo.encode.profile = f.profile;
            eo.encode.audioCodec = a.codec;
            eo.encode.withAudio = true;
            eo.encode.hardware = HardwareMode::Off;
            eo.encode.requiredWidth = f.width;
            eo.encode.requiredHeight = f.height;
            eo.encode.pixelFormat = f.pixelFormat;
            eo.rangeEnd = Rational(1, 1);
            auto res = r.exportSequence(*clip.seq, path, eo);
            if (!res) std::printf("  %s with %s: %s\n", f.id.c_str(), a.codec.c_str(), res.error().message.c_str());
            MXCHECK(res.ok());
            if (!res) continue;
            ++written;
            auto reader = openMediaReader(path);
            MXCHECK(reader.ok());
            if (!reader) continue;
            const MediaInfo& i = reader.value()->info();
            MXCHECK(i.hasAudio);
            const std::string got = i.audioCodec.substr(0, i.audioCodec.find(" ("));
            // The reader names the decoder: an Opus stream reads back as "opus", PCM as its own sample format.
            const bool matches = a.codec == "aac"     ? got == "aac"
                                 : a.codec == "libopus" ? got == "opus" || got == "libopus"
                                 : a.codec == "pcm_s16le" ? got == "pcm_s16le" || got.rfind("pcm_", 0) == 0
                                                         : got == a.codec;
            if (!matches) std::printf("  %s with %s read back as %s\n", f.id.c_str(), a.codec.c_str(), got.c_str());
            MXCHECK(matches);
            fs::remove(path, ec);
        }
    }
    MXCHECK(written > 0);
}

// A row that is a shape as well as a coding (DV is 720x480 or 720x576, XDCAM HD is 1920x1080) has to fit a sequence
// of another size into it. The rule is scale to fit, keep the aspect, black where the picture does not reach, and
// never crop: cutting the edges off someone's picture to fill a frame is the failure this test exists to prevent.
// It is pure arithmetic, so it is checked exactly rather than through a file.
MXTEST(export_fit_plan_keeps_the_aspect_and_pads_and_never_crops) {
    // The case the parent asked for by name: a 320x180 sequence into a DV row. 720/320 = 2.25 and 480/180 = 2.667, so
    // the width decides: the picture becomes 720x405 and the bars are above and below it.
    const ExportFit small = planExportFit(320, 180, 720, 480);
    MXCHECK(small.scaled);
    MXCHECK(small.width == 720 && small.height == 480);
    MXCHECK(small.contentWidth == 720 && small.contentHeight == 405);
    MXCHECK(small.offsetX == 0);
    MXCHECK(small.offsetY == 37);
    // 1080p into DV: the height decides this time, and the bars are on the sides.
    const ExportFit big = planExportFit(1920, 1080, 720, 480);
    MXCHECK(big.scaled);
    MXCHECK(big.contentWidth == 720 && big.contentHeight == 405);
    MXCHECK(big.offsetY == 37 && big.offsetX == 0);
    // A portrait sequence into a landscape frame: bars on the sides, and still nothing cut off.
    const ExportFit portrait = planExportFit(1080, 1920, 720, 480);
    MXCHECK(portrait.scaled);
    MXCHECK(portrait.contentWidth == 270 && portrait.contentHeight == 480);
    MXCHECK(portrait.offsetX == 225 && portrait.offsetY == 0);
    // The sequence's own size is never scaled, and a row that requires no size never scales anything.
    const ExportFit same = planExportFit(720, 480, 720, 480);
    MXCHECK(!same.scaled && same.contentWidth == 720 && same.contentHeight == 480 && same.offsetX == 0 && same.offsetY == 0);
    const ExportFit free = planExportFit(320, 180, 0, 0);
    MXCHECK(!free.scaled && free.width == 320 && free.height == 180);
    // Whatever the shapes, the picture fits inside the frame and the bars are never negative - the arithmetic that
    // would mean a crop if it ever went the other way. One check for the whole sweep, with the first shape that broke
    // it printed, so a failure names the case instead of only a line number in a nested loop.
    int broken = 0;
    for (int sw : {320, 640, 1280, 1920, 3840, 1080, 720}) {
        for (int sh : {180, 240, 360, 480, 720, 1080, 1920, 576}) {
            for (int tw : {720, 1920}) {
                for (int th : {480, 576, 1080}) {
                    const ExportFit f = planExportFit(sw, sh, tw, th);
                    // The picture is the source scaled by one factor, rounded to whole pixels: each side within a
                    // pixel of the exact size. A ratio compared to two decimals would fail on extreme shapes - a
                    // 1920x180 source rounds 67.5 rows to 68, which is 0.7% of a 10.6:1 aspect and no error at all.
                    const double wantW = double(sw) * f.scale;
                    const double wantH = double(sh) * f.scale;
                    const bool ok = f.contentWidth <= f.width && f.contentHeight <= f.height && f.offsetX >= 0 &&
                                    f.offsetY >= 0 && f.contentWidth >= 1 && f.contentHeight >= 1 &&
                                    std::abs(double(f.contentWidth) - wantW) <= 1.0 &&
                                    std::abs(double(f.contentHeight) - wantH) <= 1.0;
                    if (!ok) {
                        if (broken == 0)
                            std::printf("  %dx%d into %dx%d gave %dx%d at %d,%d (wanted %.1fx%.1f)\n", sw, sh, tw, th,
                                        f.contentWidth, f.contentHeight, f.offsetX, f.offsetY, wantW, wantH);
                        ++broken;
                    }
                }
            }
        }
    }
    MXCHECK(broken == 0);
}

// The plan is arithmetic; this is the picture. A frame fitted into a bigger one keeps its own edges (the leftmost and
// rightmost columns of the source are still the leftmost and rightmost columns of the picture, which is what "not
// cropped" means) and the space around it is opaque black.
MXTEST(export_fit_frame_paints_black_bars_and_keeps_the_edges_uncut) {
    Image src(320, 180, Color(0.0f, 0.5f, 0.0f, 1.0f));  // green field
    for (int y = 0; y < 180; ++y) {
        src.setPixel(0, y, Color(1.0f, 0.0f, 0.0f, 1.0f));    // red left edge
        src.setPixel(319, y, Color(0.0f, 0.0f, 1.0f, 1.0f));  // blue right edge
    }
    const ExportFit fit = planExportFit(320, 180, 720, 480);
    const Image out = fitExportFrame(src, fit);
    MXCHECK(out.width() == 720 && out.height() == 480);
    // The bars: every row above and below the picture is black, and opaque.
    auto isBlack = [](const Color& c) { return c.r < 0.02f && c.g < 0.02f && c.b < 0.02f; };
    for (int x : {0, 360, 719}) {
        MXCHECK(isBlack(out.pixel(x, 0)));
        MXCHECK(isBlack(out.pixel(x, fit.offsetY - 1)));
        MXCHECK(isBlack(out.pixel(x, fit.offsetY + fit.contentHeight)));
        MXCHECK(isBlack(out.pixel(x, 479)));
    }
    MXCHECK(out.pixel(0, 0).a > 0.99f);  // a bar is black, not transparent
    // The picture itself: its own edges, at the frame's edges, at the middle row.
    const int mid = fit.offsetY + fit.contentHeight / 2;
    const Color left = out.pixel(0, mid);
    const Color right = out.pixel(719, mid);
    const Color middle = out.pixel(360, mid);
    if (!(left.r > 0.5f && left.b < 0.2f)) std::printf("  left edge: %.3f %.3f %.3f\n", left.r, left.g, left.b);
    if (!(right.b > 0.5f && right.r < 0.2f)) std::printf("  right edge: %.3f %.3f %.3f\n", right.r, right.g, right.b);
    MXCHECK(left.r > 0.5f && left.b < 0.2f);
    MXCHECK(right.b > 0.5f && right.r < 0.2f);
    MXCHECK(middle.g > 0.3f);
    // Nothing outside the picture, nothing cut off: the picture fills the frame's width exactly.
    MXCHECK(fit.contentWidth == 720);
}

// The test the sized rows were asked for by name: a 320x180 sequence exported through the DV row must produce a
// 720x480 file - not a 320x180 file called DV - with black bars above and below, and with the picture's own edges
// still at the frame's edges, which is the proof that it was padded rather than cropped.
MXTEST(export_matrix_a_dv_row_scales_a_small_sequence_and_pads_it_with_bars) {
    if (!mediaBackendAvailable()) return;
    const ExportFormat* dv = findVideoExportFormat("dv-avi");
    MXCHECK(dv != nullptr);
    if (!dv) return;
    if (!dv->available) {
        std::printf("  dv-avi is not available here: %s\n", dv->reason.c_str());
        return;
    }
    MXCHECK(dv->width == 720 && dv->height == 480);
    Strip clip;  // 320x180, a ramp from dark blue to bright yellow
    const std::string path = (dir() / "dv_fit.avi").string();
    std::error_code ec;
    fs::remove(path, ec);
    Renderer r(*clip.project);
    Renderer::ExportOptions eo;
    eo.encode.videoCodec = dv->codec;
    eo.encode.container = dv->container;
    eo.encode.audioCodec = dv->audioCodec;
    eo.encode.withAudio = true;
    eo.encode.hardware = HardwareMode::Off;
    eo.encode.requiredWidth = dv->width;
    eo.encode.requiredHeight = dv->height;
    eo.encode.pixelFormat = dv->pixelFormat;
    eo.rangeEnd = Rational(1, 1);
    auto res = r.exportSequence(*clip.seq, path, eo);
    if (!res) std::printf("  dv-avi: %s\n", res.error().message.c_str());
    MXCHECK(res.ok());
    if (!res) return;
    auto reader = openMediaReader(path);
    MXCHECK(reader.ok());
    if (!reader) return;
    const MediaInfo& i = reader.value()->info();
    // The file is the format's size, whatever the sequence was.
    if (i.width != 720 || i.height != 480)
        std::printf("  dv-avi wrote %dx%d for a 320x180 sequence\n", i.width, i.height);
    MXCHECK(i.width == 720 && i.height == 480);
    MXCHECK(codecMatches(i.videoCodec, "dvvideo"));
    MXCHECK(i.hasAudio);
    auto frame = reader.value()->videoFrame(Rational(0));
    MXCHECK(frame.ok());
    if (!frame) return;
    const Image& img = *frame.value();
    MXCHECK(img.width() == 720 && img.height() == 480);
    const ExportFit fit = planExportFit(320, 180, 720, 480);
    // The bars. DV is lossy, so "black" means what a lossy coder leaves of black, not an exact zero.
    auto dark = [](const Color& c) { return c.r < 0.08f && c.g < 0.08f && c.b < 0.08f; };
    for (int x : {8, 360, 711}) {
        const Color top = img.pixel(x, 2);
        const Color bottom = img.pixel(x, 477);
        if (!dark(top) || !dark(bottom))
            std::printf("  bar at x=%d: top %.3f %.3f %.3f, bottom %.3f %.3f %.3f\n", x, top.r, top.g, top.b,
                        bottom.r, bottom.g, bottom.b);
        MXCHECK(dark(top));
        MXCHECK(dark(bottom));
    }
    // Padded, not cropped. The bars are exactly where the plan put them and the picture spans the frame's full width:
    // had the picture been scaled up to fill the frame and cut to fit, there would be no bars at all, and had it been
    // squeezed into a column the width would be short. The strip's gradient runs vertically (the node's own default),
    // so the left and right edges carry the same colour - the proof has to come from the rows.
    const int mid = fit.offsetY + fit.contentHeight / 2;
    for (int x : {6, 360, 713}) {
        const Color inside = img.pixel(x, mid);
        const Color abovePicture = img.pixel(x, fit.offsetY - 2);
        const Color belowPicture = img.pixel(x, fit.offsetY + fit.contentHeight + 1);
        if (inside.r + inside.g + inside.b < 0.1f)
            std::printf("  row %d, x=%d is black: %.3f %.3f %.3f\n", mid, x, inside.r, inside.g, inside.b);
        MXCHECK(inside.r + inside.g + inside.b > 0.1f);  // the picture is there, edge to edge
        MXCHECK(dark(abovePicture) && dark(belowPicture));  // and the bar starts one row past it, on both sides
    }
    // The ramp's own ends survived: dark at the top of the picture, bright at the bottom, the whole source height
    // inside those 405 rows. A vertical crop would have lost one of them.
    auto luma = [](const Color& c) { return c.r * 0.2126f + c.g * 0.7152f + c.b * 0.0722f; };
    const Color top = img.pixel(360, fit.offsetY + 2);
    const Color bottom = img.pixel(360, fit.offsetY + fit.contentHeight - 3);
    // Which end is which does not matter here, only that both ends are inside the picture: the ramp spans seven to
    // one in brightness from one end to the other, and losing either end would flatten it.
    const float brighter = std::max(luma(top), luma(bottom));
    const float darker = std::min(luma(top), luma(bottom));
    if (!(brighter > darker * 2.0f))
        std::printf("  ramp ends: one %.3f, the other %.3f\n", luma(top), luma(bottom));
    MXCHECK(brighter > darker * 2.0f);
    fs::remove(path, ec);
}

MXTEST(export_matrix_a_still_row_writes_the_extension_it_names) {
    if (!mediaBackendAvailable()) return;
    Strip clip;
    int written = 0;
    for (const ExportFormat& f : stillExportFormats()) {
        MXCHECK(f.available || !f.reason.empty());
        if (!f.available) continue;
        const std::string path = (dir() / ("still." + f.extension)).string();
        std::error_code ec;
        fs::remove(path, ec);
        auto img = Renderer(*clip.project).renderFrame(*clip.seq, Rational(0), {});
        MXCHECK(img.ok());
        if (!img) continue;
        MXCHECK(writeImage(*img.value(), path).ok());
        ++written;
        MXCHECK(fs::exists(path));
        fs::remove(path, ec);
    }
    MXCHECK(written > 0);
}

// The acceptance test for the settings surface: change one setting, export again, and the two files must differ in
// exactly that property. A control that is drawn and reaches nothing fails here.
MXTEST(export_matrix_one_setting_changes_only_that_property) {
    if (!mediaBackendAvailable()) return;
    Strip clip;
    const ExportFormat* row = findExportFormat("h264-mp4");
    MXCHECK(row != nullptr && row->available);
    if (!row || !row->available) return;
    auto once = [&](const ExportFormat& f, const char* name, int crf, const char* audioCodec, int audioBitrate,
                    double to) {
        const std::string path = (dir() / name).string();
        std::error_code ec;
        fs::remove(path, ec);
        Renderer r(*clip.project);
        Renderer::ExportOptions eo;
        eo.encode.videoCodec = f.codec;
        eo.encode.container = f.container;
        eo.encode.audioCodec = audioCodec && *audioCodec ? audioCodec : f.audioCodec;
        eo.encode.withAudio = true;
        eo.encode.hardware = HardwareMode::Off;
        eo.encode.crf = crf;
        if (audioBitrate > 0) eo.encode.audioBitrate = audioBitrate;
        if (to > 0) eo.rangeEnd = Rational(int64_t(to * 25), 25);
        std::string used;
        eo.onEncoder = [&used](const std::string& e) { used = e; };
        auto res = r.exportSequence(*clip.seq, path, eo);
        MXCHECK(res.ok());
        struct Out {
            std::string video, audio, encoder;
            int w = 0, h = 0;
            double duration = 0;
            uintmax_t bytes = 0;
        } out;
        out.encoder = used;
        std::error_code ec2;
        out.bytes = fs::file_size(path, ec2);
        auto reader = openMediaReader(path);
        if (reader) {
            const MediaInfo& i = reader.value()->info();
            out.video = i.videoCodec;
            out.audio = i.audioCodec;
            out.w = i.width;
            out.h = i.height;
            out.duration = i.duration.toDouble();
        }
        return out;
    };
    // Quality on H.264: the setting has to reach the encoder and change the file. What is NOT asserted here is that
    // a better quality writes a bigger file: on an LGPL build the software H.264 encoder is libopenh264, which has no
    // quality parameter at all (its only control is a target rate), and at a 320x180 frame its rate control is coarse
    // enough to invert: measured on that encoder, a 12.7 Mbit/s target wrote 3709 bytes where 4 Mbit/s wrote 4021.
    // The ordering is asserted on the row below, whose encoder does take a quality number.
    const auto high = once(*row, "q16.mp4", 16, "", 0, 0);
    const auto low = once(*row, "q26.mp4", 26, "", 0, 0);
    MXCHECK(high.video == low.video && high.w == low.w && high.h == low.h);
    if (row->qualityControl) {
        if (high.bytes == low.bytes)
            std::printf("  quality: CRF 16 and CRF 26 both wrote %ju bytes with the %s encoder\n", high.bytes,
                        high.encoder.c_str());
        MXCHECK(high.bytes != low.bytes);
    } else {
        // The row says its encoder has no quality setting, so the page disables the control instead of drawing one
        // that does nothing. The claim itself is checked: the same setting either way has to write the same file.
        MXCHECK(!row->qualityReason.empty());
        MXCHECK(high.bytes == low.bytes);
    }
    // Quality on VP9: libvpx has a real quality parameter (0..63), so a better quality has to write more.
    const ExportFormat* vp9 = findExportFormat("vp9-webm");
    MXCHECK(vp9 != nullptr && vp9->available);
    if (vp9 && vp9->available) {
        const auto vhigh = once(*vp9, "vq16.webm", 16, "", 0, 0);
        const auto vlow = once(*vp9, "vq26.webm", 26, "", 0, 0);
        MXCHECK(vhigh.video == vlow.video && vhigh.w == vlow.w && vhigh.h == vlow.h);
        if (!(vhigh.bytes > vlow.bytes))
            std::printf("  quality: VP9 CRF 16 wrote %ju bytes, CRF 26 wrote %ju\n", vhigh.bytes, vlow.bytes);
        MXCHECK(vhigh.bytes > vlow.bytes);
    }
    // The sound's bit rate: the same picture and size, a different sound stream.
    const auto loud = once(*row, "a320.mp4", 20, "aac", 320000, 0);
    const auto quiet = once(*row, "a64.mp4", 20, "aac", 64000, 0);
    MXCHECK(loud.video == quiet.video && loud.w == quiet.w && loud.h == quiet.h);
    MXCHECK(loud.bytes != quiet.bytes);
    // The range: half the sequence writes a shorter file, same coding.
    const auto whole = once(*row, "whole.mp4", 20, "", 0, 0);
    const auto half = once(*row, "half.mp4", 20, "", 0, 0.4);
    MXCHECK(whole.video == half.video && whole.w == half.w);
    MXCHECK(whole.duration > half.duration);
}

// A frame the coding cannot take says which size it needs, instead of reading as a broken project.
MXTEST(export_matrix_a_frame_too_small_for_the_coding_says_so) {
    if (!mediaBackendAvailable()) return;
    const std::string path = (dir() / "small.mxf").string();
    EncodeSettings es;
    es.width = 96;
    es.height = 54;
    es.frameRate = FrameRate{Rational(25)};
    es.videoCodec = "dnxhd";
    es.profile = "dnxhr_hq";
    es.container = "mxf";
    es.hardware = HardwareMode::Off;
    es.withAudio = false;
    auto w = createMediaWriter(path, es);
    MXCHECK(!w.ok());
    if (!w) {
        const std::string why = w.error().message;
        MXCHECK(why.find("256x120") != std::string::npos);
        MXCHECK(why.find("96x54") != std::string::npos);
    }
    std::error_code ec;
    fs::remove(path, ec);
}
