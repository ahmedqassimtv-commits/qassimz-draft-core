// What an export is allowed to use (order 4.3, 4.4): a codec that this build cannot encode is an error, never
// a file in another coding under the requested name; GPL encoders (libx264/libx265) only when the caller allows
// them; and a writer whose encoder could not be opened fails cleanly.
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>

#include "qd/media/Media.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define EXTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define EXCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

#if defined(QD_HAS_FFMPEG)
namespace {
namespace fs = std::filesystem;
EncodeSettings small(const std::string& codec) {
    EncodeSettings s;
    s.width = 64;
    s.height = 36;
    s.frameRate = FrameRate{Rational(25)};
    s.videoCodec = codec;
    s.hardware = HardwareMode::Off;
    s.withAudio = false;
    s.allowGpl = false;
    return s;
}
} // namespace

EXTEST(export_gpl_encoders_are_off_unless_the_build_says_otherwise) {
#if defined(QD_DEVELOPMENT_GPL_ENCODERS)
    EXCHECK(EncodeSettings{}.allowGpl);  // development build: stated in the build log as not for release
#else
    EXCHECK(!EncodeSettings{}.allowGpl);
#endif
}

EXTEST(export_refuses_a_codec_it_cannot_encode_instead_of_substituting) {
    // No GPL and no hardware: no HEVC encoder is left on Linux (libx265 only) or Windows (hardware only).
    const std::string path = (fs::temp_directory_path() / "qd_export_hevc.mp4").string();
    std::error_code ec;  // a test never throws over a temporary file
    fs::remove(path, ec);
    auto w = createMediaWriter(path, small("hevc"));
    EXCHECK(!w.ok());
    // The refusal has to name the coding and say what was ruled out. It used to end at its own colon ("no video
    // encoder could be opened: ") when nothing had been tried, which is a message nobody can act on: this checks the
    // sentence carries the coding and the reason.
    if (!w) {
        const std::string why = w.error().message;
        EXCHECK(why.find("hevc") != std::string::npos);
        EXCHECK(why.find("encoder") != std::string::npos);
        EXCHECK(why.find(":") != std::string::npos && why.size() > why.find(":") + 20);
    }
    // Asking for libx264 by name without allowing GPL is refused the same way.
    auto x = createMediaWriter(path, small("libx264"));
    EXCHECK(!x.ok());
    fs::remove(path, ec);
}

EXTEST(export_refuses_a_colour_space_the_render_path_cannot_fill) {
    const std::string path = (fs::temp_directory_path() / "qd_export_colour.mp4").string();
    std::error_code ec;
    fs::remove(path, ec);
    auto hdr = small("mpeg4");
    hdr.transfer = EncodeTransfer::PQ;
    auto w = createMediaWriter(path, hdr);
    EXCHECK(!w.ok());
    if (!w) EXCHECK(w.error().message.find("HDR") != std::string::npos);
    auto wide = small("mpeg4");
    wide.primaries = EncodePrimaries::Rec2020;
    auto p = createMediaWriter(path, wide);
    EXCHECK(!p.ok());
    if (!p) EXCHECK(p.error().message.find("Rec.2020") != std::string::npos);
    fs::remove(path, ec);
}

EXTEST(export_refuses_a_bit_depth_the_encoder_does_not_have) {
    const std::string path = (fs::temp_directory_path() / "qd_export_12bit.mp4").string();
    std::error_code ec;
    fs::remove(path, ec);
    auto s = small("mpeg4");  // 4:2:0 8-bit only: a 12-bit request has no pixel format here
    s.bitDepth = 12;
    auto w = createMediaWriter(path, s);
    EXCHECK(!w.ok());
    if (!w) EXCHECK(w.error().message.find("no video encoder") != std::string::npos);
    fs::remove(path, ec);
}

EXTEST(export_writes_the_colour_tags_it_was_given) {
    const std::string path = (fs::temp_directory_path() / "qd_export_tags.mp4").string();
    std::error_code ec;
    fs::remove(path, ec);
    auto s = small("mpeg4");
    s.transfer = EncodeTransfer::SRGB;
    s.range = EncodeRange::Full;
    auto w = createMediaWriter(path, s);
    EXCHECK(w.ok());
    if (!w) return;
    Image frame(64, 36, Color(0.2f, 0.4f, 0.6f, 1.0f));
    EXCHECK(w.value()->writeVideo(frame).ok());
    EXCHECK(w.value()->finish().ok());
    w = makeError("closed");  // release the writer before the file is read back and removed
    {
        auto r = openMediaReader(path);
        EXCHECK(r.ok());
        if (r) {
            EXCHECK(r.value()->info().colorPrimaries == "bt709");
            EXCHECK(r.value()->info().colorTransfer == "iec61966-2-1");
        }
    }
    fs::remove(path, ec);
}

EXTEST(export_uses_mpeg4_only_when_asked_by_name) {
    const std::string path = (fs::temp_directory_path() / "qd_export_mpeg4.mp4").string();
    auto w = createMediaWriter(path, small("mpeg4"));
    EXCHECK(w.ok());
    if (!w) return;
    Image frame(64, 36, Color(0.2f, 0.4f, 0.6f, 1.0f));
    EXCHECK(w.value()->writeVideo(frame).ok());
    EXCHECK(w.value()->finish().ok());
    w = makeError("closed");  // releases the writer before the file is read back and removed
    {
        auto r = openMediaReader(path);
        EXCHECK(r.ok() && r.value()->info().videoCodec == "mpeg4");
    }  // the reader closes here: Windows cannot remove a file that is still open
    std::error_code ec;
    fs::remove(path, ec);
}
#endif
