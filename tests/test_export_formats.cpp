// The export matrix (order 6.3): every row the program can offer is a row this build and this machine can write,
// proven here by writing the file and reading it back. A row that cannot run says why and writes nothing.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "qd/media/ExportFormats.h"
#include "qd/media/ExportPresets.h"
#include "qd/media/ExportQueue.h"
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
        // What the export page does: use the GPU encoder when one opens. Forcing it off made every row that is only
        // offered because a hardware encoder opened here - HEVC on a Radeon, for one - fail with "no encoder", which
        // tests a setting the user never chose and reads as a broken format.
        eo.encode.hardware = HardwareMode::Auto;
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
            MXCHECK(i.width == 320 && i.height == 180);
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
            // A row with only a GPU encoder here (HEVC on a Radeon) has no software one to fall back to: off refuses it.
            eo.encode.hardware = f.hardware ? HardwareMode::Auto : HardwareMode::Off;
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
    //
    // The pair is 10 against 51, not 16 against 26. The fixture is one second of a still gradient, and a still
    // picture costs the same at any moderate quality: measured with libvpx-vp9 on a 320x180 static gradient, CRF 10
    // wrote 1715 bytes and CRF 26 wrote 1713 - the setting was reaching the encoder the whole time and there was
    // nothing to spend the bits on. At CRF 51 the quantiser bites and the file drops to 1263. This is the pair that
    // proves the setting reaches the encoder; a quality check that needs motion belongs on a clip that moves.
    const ExportFormat* vp9 = findExportFormat("vp9-webm");
    MXCHECK(vp9 != nullptr && vp9->available);
    if (vp9 && vp9->available) {
        const auto vhigh = once(*vp9, "vq10.webm", 10, "", 0, 0);
        const auto vlow = once(*vp9, "vq51.webm", 51, "", 0, 0);
        MXCHECK(vhigh.video == vlow.video && vhigh.w == vlow.w && vhigh.h == vlow.h);
        if (!(vhigh.bytes > vlow.bytes))
            std::printf("  quality: VP9 CRF 10 wrote %ju bytes, CRF 51 wrote %ju\n", vhigh.bytes, vlow.bytes);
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

// Export presets (.fdpreset): the settings of one export kept under a name, read back, handed to another machine,
// and listed with the export matrix's own answer for this build and this machine - a preset that cannot run here is
// disabled with the reason, never dropped from the list and never offered and then failed at the muxer.
MXTEST(export_presets_round_trip_and_say_why_one_cannot_run_here) {
    const fs::path base = dir() / "presets";
    const fs::path other = dir() / "presets-other";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::remove_all(other, ec);
    fs::create_directories(base, ec);

    ExportJobRequest req;
    req.format = "h264-mp4";
    req.crf = 18;
    req.hardware = false;
    req.audioBitrate = 128000;
    auto saved = saveExportPreset(base.string(), exportPresetFromRequest("YouTube 1080p", req));
    MXCHECK(saved.ok());
    if (!saved) return;
    MXCHECK(fs::path(*saved).filename().string() == "youtube-1080p.fdpreset");
    MXCHECK(fs::exists(*saved));

    // Read back: the settings are the settings, and the answer is the matrix's own row for that format.
    auto read = readExportPreset(*saved);
    MXCHECK(read.ok());
    if (!read) return;
    MXCHECK(read->name == "YouTube 1080p");
    MXCHECK(read->format == "h264-mp4");
    MXCHECK(read->crf == 18);
    MXCHECK(!read->hardware);
    MXCHECK(read->audioBitrate == 128000);
    const ExportFormat* row = findExportFormat("h264-mp4");
    MXCHECK(row != nullptr);
    if (row) {
        MXCHECK(read->available == row->available);
        MXCHECK(read->reason == row->reason);
        MXCHECK(read->formatLabel == row->label);
    }

    ExportJobRequest applied;
    applied.format = "gif";
    exportPresetApply(*read, &applied);
    MXCHECK(applied.format == "h264-mp4");
    MXCHECK(applied.crf == 18);
    MXCHECK(!applied.hardware);

    // A preset naming a format this build does not have: still a preset, listed, and disabled with that reason.
    const std::string unknown = (base / "made-up.fdpreset").string();
    std::ofstream(unknown) << R"({"type":"fdpreset","version":1,"name":"Made up","format":"nope-mp4"})" << "\n";
    // A sound the container refuses: QuickTime takes AAC and PCM, never Opus.
    const std::string badSound = (base / "opus-in-mov.fdpreset").string();
    std::ofstream(badSound) << R"({"type":"fdpreset","version":1,"name":"Opus in MOV","format":"h264-mov","audioCodec":"libopus"})"
                            << "\n";
    // A file that is not a preset at all: refused when read, and still listed with its reason.
    const std::string notPreset = (base / "notes.fdpreset").string();
    std::ofstream(notPreset) << R"({"type":"something-else","version":1})" << "\n";

    auto refused = readExportPreset(notPreset);
    MXCHECK(!refused.ok());
    if (!refused) MXCHECK(refused.error().message.find("not an export preset") != std::string::npos);

    const auto list = listExportPresets(base.string());
    MXCHECK(list.size() == 4);
    const auto find = [&](const std::string& name) {
        for (const auto& p : list) {
            if (p.name == name) return p;
        }
        return ExportPreset{};
    };
    const ExportPreset madeUp = find("Made up");
    MXCHECK(madeUp.name == "Made up");
    MXCHECK(!madeUp.available);
    MXCHECK(madeUp.reason.find("nope-mp4") != std::string::npos);
    const ExportPreset broken = find("notes");
    MXCHECK(broken.name == "notes");
    MXCHECK(!broken.available);
    MXCHECK(broken.reason.find("not an export preset") != std::string::npos);
    const ExportPreset mov = find("Opus in MOV");
    MXCHECK(mov.name == "Opus in MOV");
    const ExportFormat* movRow = findExportFormat("h264-mov");
    if (movRow && movRow->available) {
        MXCHECK(!mov.available);
        MXCHECK(mov.reason.find("libopus") != std::string::npos);
    }
    // The list says the same thing the page would ask the matrix for the working preset.
    const ExportPreset working = find("YouTube 1080p");
    MXCHECK(working.name == "YouTube 1080p");
    MXCHECK(working.available == read->available);

    // The list as the program shows it carries the reason, not just the flag.
    const std::string json = exportPresetsJson(base.string());
    MXCHECK(json.find("\"presets\"") != std::string::npos);
    MXCHECK(json.find("nope-mp4") != std::string::npos);

    // Import copies the file in; importing it twice adds a numbered copy instead of replacing what is there.
    auto imported = importExportPreset(other.string(), *saved);
    MXCHECK(imported.ok());
    if (imported) MXCHECK(fs::exists(*imported));
    auto importedAgain = importExportPreset(other.string(), *saved);
    MXCHECK(importedAgain.ok());
    if (importedAgain) {
        MXCHECK(*importedAgain != *imported);
        MXCHECK(fs::exists(*importedAgain));
    }
    MXCHECK(listExportPresets(other.string()).size() == 2);
    // Export copies one out, and refuses a file that is not a preset.
    const std::string out = (dir() / "handed-over.fdpreset").string();
    auto handed = exportExportPreset(base.string(), "YouTube 1080p", out);
    MXCHECK(handed.ok());
    MXCHECK(fs::exists(out));
    auto handedRead = readExportPreset(out);
    MXCHECK(handedRead.ok());
    if (handedRead) MXCHECK(handedRead->crf == 18);
    MXCHECK(!importExportPreset(other.string(), notPreset).ok());

    fs::remove_all(base, ec);
    fs::remove_all(other, ec);
    fs::remove(out, ec);
}

// The bit rate a person sets is the bit rate of the file: CBR and VBR with twice the target write about twice the bytes,
// at a size below the sequence's when one is asked for, with the sound at the rate and channels asked for.
MXTEST(export_bitrate_size_and_sound_are_what_was_asked) {
    if (!mediaBackendAvailable()) return;
    const ExportFormat* f = findExportFormat("h264-mp4");
    if (!f || !f->available || !runsUnderThreadSanitizer(*f)) return;
    auto project = std::make_shared<Project>();
    Editor ed{project};
    auto seq = project->addSequence("Rate", 640, 360, FrameRate{Rational(25)});
    auto v = ed.addTrack(*seq, TrackType::Video).value();
    auto a = ed.addTrack(*seq, TrackType::Audio).value();
    auto g = std::make_shared<NodeGraph>();
    g->setOutput(g->add(NodeRegistry::instance().create("source.gradient")));
    auto clip = ed.addGeneratorClip(*seq, v->id, std::move(g), Time{}, Rational(3), "Noise");
    MXCHECK(clip.ok());
    if (!clip) return;
    MUST(ed.modifyClip(*seq, clip.value()->id, "Noise", [](Clip& c) {
        auto noise = NodeRegistry::instance().create("fx.noise.noise");
        noise->setFloat("amount", 20.0f);  // more grain than this no coding fits into 1 Mbps
        c.effects.push_back(noise);
    }));
    MUST(ed.addMediaClip(*seq, a->id, toneFile(), Time{}));
    const auto write = [&](EncodeSettings::RateControl how, int64_t target, int width) -> std::string {
        const std::string path = (dir() / ("rate_" + std::to_string(int(how)) + "_" + std::to_string(target) + "_" + std::to_string(width) + ".mp4")).string();
        Renderer r(*project);
        Renderer::ExportOptions eo;
        eo.encode.videoCodec = f->codec;
        eo.encode.container = f->container;
        eo.encode.rateControl = how;
        eo.encode.targetBitrate = target;
        eo.encode.maxBitrate = target * 5 / 4;
        eo.encode.audioSampleRate = 44100;
        eo.encode.audioChannels = 1;
        eo.width = width;
        auto res = r.exportSequence(*seq, path, eo);
        if (!res) std::printf("  %s\n", res.error().message.c_str());
        MXCHECK(res.ok());
        return path;
    };
    using Rate = EncodeSettings::RateControl;
    std::error_code ec;
    for (const Rate how : {Rate::Constant, Rate::Variable}) {
        const double low = double(fs::file_size(write(how, 1'000'000, 0), ec)), high = double(fs::file_size(write(how, 3'000'000, 0), ec));
        std::printf("  rate %d: %.2f and %.2f Mbps\n", int(how), low * 8 / 3e6, high * 8 / 3e6);
        MXCHECK(low * 8 / 3 > 0.6e6 && low * 8 / 3 < 1.7e6);
        MXCHECK(high > low * 1.8 && high * 8 / 3 < 4.5e6);
    }
    auto small = openMediaReader(write(Rate::Variable, 2'000'000, 320));
    MXCHECK(small.ok());
    if (!small) return;
    const MediaInfo& i = small.value()->info();
    MXCHECK(i.width == 320 && i.height == 180);
    MXCHECK(i.sampleRate == 44100 && i.channels == 1);
}
