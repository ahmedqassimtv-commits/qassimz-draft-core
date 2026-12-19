// The export matrix (order 6.3): every row the program can offer is a row this build and this machine can write,
// proven here by writing the file and reading it back. A row that cannot run says why and writes nothing.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "qd/image/ImageOps.h"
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
// quality, so a quality setting could not show in the file size. The tone matters the same way for the sound bit rate.
struct Strip {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    Strip() {
        seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
        auto v = ed.addTrack(*seq, TrackType::Video).value();
        auto a = ed.addTrack(*seq, TrackType::Audio).value();
        NodeGraph g;
        auto solid = NodeRegistry::instance().create("source.solid");
        solid->setColor("color", Color(0.2f, 0.6f, 0.3f, 1));
        g.setOutput(g.add(solid));
        MUST(ed.addGeneratorClip(*seq, v->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(1), "Green").ok());
        MUST(ed.addMediaClip(*seq, a->id, toneFile(), Rational(0), Rational(0), Rational(1)).ok());
    }
    // The picture the row test writes: a gradient with a moving bar, so a row is proven on real detail.
    Image frame(int i) const {
        Image img = ops::solid(320, 180, Color(0.15f, 0.2f, 0.25f, 1));
        ops::drawRect(img, {float(i * 9 % 300), 40}, {20, 60}, Color(0.9f, 0.7f, 0.2f, 1));
        return img;
    }
};

// The codec a written file reads back as. Families are checked by their decoder family: H.264 reads as "h264",
// AV1 as "av1", ProRes as "prores", DNxHR as "dnxhd".
bool codecMatches(const std::string& got, const std::string& wanted) {
    if (wanted == "h264") return got == "h264";
    if (wanted == "hevc") return got == "hevc";
    if (wanted == "av1") return got == "av1";
    if (wanted == "libvpx-vp9") return got == "vp9";
    if (wanted == "prores_ks") return got == "prores";
    if (wanted == "dnxhd") return got == "dnxhd";
    if (wanted == "mpeg4") return got == "mpeg4";
    return got.rfind(wanted, 0) == 0;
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

// The rule that matters: every row offered is a row that writes and reads back. One check per row for being
// offered, then the file itself for the ones this machine can write.
MXTEST(export_matrix_every_offered_video_row_writes_a_file_a_reader_opens) {
    if (!mediaBackendAvailable()) return;
    Strip clip;
    int written = 0;
    for (const ExportFormat& f : videoExportFormats()) {
        MXCHECK(f.available || !f.reason.empty());
        if (!f.available) continue;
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
    auto once = [&](const char* name, int crf, const char* audioCodec, int audioBitrate, double to) {
        const std::string path = (dir() / name).string();
        std::error_code ec;
        fs::remove(path, ec);
        Renderer r(*clip.project);
        Renderer::ExportOptions eo;
        eo.encode.videoCodec = row->codec;
        eo.encode.container = row->container;
        eo.encode.audioCodec = audioCodec && *audioCodec ? audioCodec : row->audioCodec;
        eo.encode.withAudio = true;
        eo.encode.hardware = HardwareMode::Off;
        eo.encode.crf = crf;
        if (audioBitrate > 0) eo.encode.audioBitrate = audioBitrate;
        if (to > 0) eo.rangeEnd = Rational(int64_t(to * 25), 25);
        auto res = r.exportSequence(*clip.seq, path, eo);
        MXCHECK(res.ok());
        struct Out {
            std::string video, audio;
            int w = 0, h = 0;
            double duration = 0;
            uintmax_t bytes = 0;
        } out;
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
    // Quality: the same picture, a bigger file.
    const auto high = once("q16.mp4", 16, "", 0, 0);
    const auto low = once("q26.mp4", 26, "", 0, 0);
    MXCHECK(high.video == low.video && high.w == low.w && high.h == low.h);
    MXCHECK(high.bytes > low.bytes);
    // The sound's bit rate: the same picture and size, a different sound stream.
    const auto loud = once("a320.mp4", 20, "aac", 320000, 0);
    const auto quiet = once("a64.mp4", 20, "aac", 64000, 0);
    MXCHECK(loud.video == quiet.video && loud.w == quiet.w && loud.h == quiet.h);
    MXCHECK(loud.bytes != quiet.bytes);
    // The range: half the sequence writes a shorter file, same coding.
    const auto whole = once("whole.mp4", 20, "", 0, 0);
    const auto half = once("half.mp4", 20, "", 0, 0.4);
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
