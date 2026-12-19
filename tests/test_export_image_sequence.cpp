// Image sequences (order 6.2): the sequence written as numbered stills, one per frame, in the folder and with the
// numbering the program asked for. Every format offered is written here and read back.
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "qd/graph/NodeGraph.h"
#include "qd/media/ImageSequence.h"
#include "qd/media/Media.h"
#include "qd/render/Renderer.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define SQTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define SQCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path dir(const char* name) {
    const fs::path d = fs::temp_directory_path() / "qd_export_sequence" / name;
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d, ec);
    return d;
}

// A three-frame sequence built from a generator: no media file needed.
struct Strip {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    Strip() {
        seq = project->addSequence("S", 96, 54, FrameRate{Rational(25)});
        auto v = ed.addTrack(*seq, TrackType::Video).value();
        NodeGraph g;
        auto solid = NodeRegistry::instance().create("source.solid");
        solid->setColor("color", Color(0.8f, 0.2f, 0.1f, 1));
        g.setOutput(g.add(solid));
        MUST(ed.addGeneratorClip(*seq, v->id, std::make_shared<NodeGraph>(g), Rational(0), Rational(3, 25), "Red").ok());
    }
};

} // namespace

SQTEST(image_sequence_names_frames_the_way_the_program_asks) {
    ImageSequenceSettings s;
    s.directory = "/tmp/frames";
    s.baseName = "Sequence 01";
    s.extension = "png";
    // Compared as paths, built the same way the program builds them: on Windows the join puts a backslash between
    // the folder and the name, so comparing against a hand-written "/tmp/frames/..." string fails there and passes
    // on Linux. What is being tested is the numbering, not the separator.
    const fs::path folder = "/tmp/frames";
    SQCHECK(fs::path(imageSequencePath(s, 0)) == folder / "Sequence 01_0001.png");
    SQCHECK(fs::path(imageSequencePath(s, 2)) == folder / "Sequence 01_0003.png");
    s.startNumber = 10;
    s.digits = 2;
    SQCHECK(fs::path(imageSequencePath(s, 0)) == folder / "Sequence 01_10.png");
    SQCHECK(fs::path(imageSequencePath(s, 5)) == folder / "Sequence 01_15.png");
    s.digits = 4;  // a number wider than the padding is not cut
    SQCHECK(fs::path(imageSequencePath(s, 9999)) == folder / "Sequence 01_10009.png");
    s.baseName.clear();
    SQCHECK(imageSequencePath(s, 0).find("frame_0010") != std::string::npos);
}

SQTEST(export_image_sequence_writes_one_still_per_frame) {
    if (!mediaBackendAvailable()) return;
    const fs::path out = dir("png");
    Strip strip;
    Renderer r(*strip.project);
    ImageSequenceSettings s;
    s.directory = out.string();
    s.baseName = "Shot";
    s.extension = ".png";
    auto res = r.exportImageSequence(*strip.seq, s, {});
    if (!res) std::printf("  %s\n", res.error().message.c_str());
    SQCHECK(res.ok());
    SQCHECK(r.lastExportStats().frames == 3);
    for (int i = 1; i <= 3; ++i) {
        char name[64];
        std::snprintf(name, sizeof name, "Shot_%04d.png", i);
        SQCHECK(fs::exists(out / name));
    }
    SQCHECK(!fs::exists(out / "Shot_0004.png"));  // three frames, not four
    {
        auto reader = openMediaReader((out / "Shot_0002.png").string());
        SQCHECK(reader.ok());
        if (reader) {
            const MediaInfo& i = reader.value()->info();
            SQCHECK(i.isStill);
            SQCHECK(i.width == 96 && i.height == 54);
        }
    }
}

SQTEST(export_image_sequence_every_offered_format_writes_a_still_a_reader_opens) {
    if (!mediaBackendAvailable()) return;
    int written = 0;
    for (const ExportFormat& f : sequenceExportFormats()) {
        if (!f.available) {
            SQCHECK(!f.reason.empty());
            continue;
        }
        const fs::path out = dir(f.id.c_str());
        Strip strip;
        Renderer r(*strip.project);
        ImageSequenceSettings s;
        s.directory = out.string();
        s.baseName = "f";
        s.extension = "." + f.extension;
        auto res = r.exportImageSequence(*strip.seq, s, {});
        if (!res) std::printf("  %s: %s\n", f.id.c_str(), res.error().message.c_str());
        SQCHECK(res.ok());
        if (!res) continue;
        ++written;
        const std::string first = imageSequencePath(s, 0);
        SQCHECK(fs::exists(first));
        {
            auto reader = openMediaReader(first);
            SQCHECK(reader.ok());
            if (reader) SQCHECK(reader.value()->info().width == 96 && reader.value()->info().height == 54);
        }
    }
    SQCHECK(written > 0);
}

SQTEST(export_image_sequence_refuses_a_format_it_does_not_have) {
    SQCHECK(findSequenceExportFormat("gif") == nullptr);
    const ExportFormat* png = findSequenceExportFormat("png");
    SQCHECK(png != nullptr && png->extension == "png" && png->group == "sequence");
    if (!mediaBackendAvailable()) return;
    Image frame(8, 8, Color(1, 0, 0, 1));
    ImageSequenceSettings s;
    s.directory = dir("bad").string();
    s.baseName = "x";
    s.extension = ".gif";  // a still writer this engine does not have
    SQCHECK(!writeImageSequenceFrame(frame, s, 0).ok());
}
