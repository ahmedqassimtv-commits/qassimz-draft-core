// The colour of decoded video: a frame has to come out in the matrix and range it was coded with.
//
// swscale converts with BT.601 unless it is told otherwise, and nothing told it: HD footage (BT.709) was read with the
// wrong greens and reds, and exporting an untouched clip changed its colour, because the writer converts back with the
// matrix it declares. The sources here are written byte by byte (YUV4MPEG2, no encoder in the way), so what the pixels
// must be is arithmetic and not another conversion's opinion.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define DTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define DCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

#if defined(QD_HAS_FFMPEG)
namespace {

using Rgb = std::array<int, 3>;
struct Matrix { double kr, kb; };
constexpr Matrix k601{0.299, 0.114}, k709{0.2126, 0.0722};
constexpr std::array<Rgb, 5> kColours{{{200, 40, 60}, {40, 180, 50}, {30, 60, 200}, {220, 180, 150}, {128, 128, 128}}};

std::string dir() {
    const auto d = fs::temp_directory_path() / "qd_decode_colour";
    fs::create_directories(d);
    return d.string();
}

// 8-bit Y'CbCr of a display-encoded colour, from the definition of the matrix.
std::array<uint8_t, 3> encode(const Rgb& c, Matrix m, bool full) {
    const double r = c[0] / 255.0, g = c[1] / 255.0, b = c[2] / 255.0;
    const double y = m.kr * r + (1 - m.kr - m.kb) * g + m.kb * b;
    const double cb = (b - y) / (2 * (1 - m.kb)), cr = (r - y) / (2 * (1 - m.kr));
    const double ys = full ? 255 : 219, cs = full ? 255 : 224, y0 = full ? 0 : 16;
    auto q = [](double v) { return static_cast<uint8_t>(std::clamp(std::lround(v), 0l, 255l)); };
    return {q(y0 + ys * y), q(128 + cs * cb), q(128 + cs * cr)};
}

// One flat frame. YUV4MPEG2 carries no matrix, so the reader has only the frame's size to go by.
std::string writeY4m(const std::string& name, int w, int h, const Rgb& colour, Matrix m, bool full) {
    const std::string path = (fs::path(dir()) / name).string();
    const auto yuv = encode(colour, m, full);
    std::ofstream f(path, std::ios::binary);
    f << "YUV4MPEG2 W" << w << " H" << h << " F25:1 Ip A1:1 C444 XCOLORRANGE=" << (full ? "FULL" : "LIMITED") << "\n";
    for (int i = 0; i < 2; ++i) {
        f << "FRAME\n";
        for (const uint8_t v : yuv) f << std::string(static_cast<size_t>(w) * static_cast<size_t>(h), static_cast<char>(v));
    }
    return path;
}

// The colour in the middle of the first frame, display-encoded 8-bit.
Rgb readColour(const std::string& path) {
    auto reader = openMediaReader(path);
    if (!MUST(reader)) return {-1, -1, -1};
    auto frame = reader.value()->videoFrame(Time{});
    if (!MUST(frame)) return {-1, -1, -1};
    const Image& img = *frame.value();
    std::vector<uint8_t> px(static_cast<size_t>(img.width()) * static_cast<size_t>(img.height()) * 4);
    img.toRGBA8(px.data(), img.width() * 4);
    const size_t o = (static_cast<size_t>(img.height() / 2) * static_cast<size_t>(img.width()) + static_cast<size_t>(img.width() / 2)) * 4;
    return {px[o], px[o + 1], px[o + 2]};
}

int apart(const Rgb& a, const Rgb& b) {
    int d = 0;
    for (size_t i = 0; i < 3; ++i) d = std::max(d, std::abs(a[i] - b[i]));
    return d;
}

void checkSource(const char* what, int w, int h, Matrix m, bool full) {
    int worst = 0;
    for (size_t i = 0; i < kColours.size(); ++i) {
        const Rgb got = readColour(writeY4m("s" + std::to_string(i) + ".y4m", w, h, kColours[i], m, full));
        worst = std::max(worst, apart(got, kColours[i]));
    }
    std::printf("  %s: at most %d of 255 from the coded colour\n", what, worst);
    DCHECK(worst <= 3);  // 8-bit Y'CbCr itself rounds a colour by about this much
}

Rgb throughExport(const std::string& path, EncodeSettings es, const Rgb& colour) {
    es.frameRate = FrameRate{Rational(25)};
    es.withAudio = false;
    es.hardware = HardwareMode::Off;
    auto w = createMediaWriter(path, es);
    if (!MUST(w)) return {-1, -1, -1};
    std::vector<uint8_t> px(static_cast<size_t>(es.width) * static_cast<size_t>(es.height) * 4, 255);
    for (size_t i = 0; i < px.size(); i += 4)
        for (size_t c = 0; c < 3; ++c) px[i + c] = static_cast<uint8_t>(colour[c]);
    const Image img = Image::fromRGBA8(px.data(), es.width, es.height, es.width * 4);
    for (int i = 0; i < 3; ++i) MUST(w.value()->writeVideo(img));
    MUST(w.value()->finish());
    return readColour(path);
}

} // namespace

DTEST(decode_colour_untagged_video_is_read_by_its_size) {
    checkSource("1280x720, BT.709", 1280, 720, k709, false);
    checkSource("720x576, BT.601", 720, 576, k601, false);
    checkSource("720x480, BT.601", 720, 480, k601, false);
}

DTEST(decode_colour_full_range_video_keeps_its_blacks_and_whites) {
    checkSource("1280x720, full range", 1280, 720, k709, true);
    DCHECK(apart(readColour(writeY4m("black.y4m", 1280, 720, {0, 0, 0}, k709, true)), {0, 0, 0}) <= 1);
    DCHECK(apart(readColour(writeY4m("white.y4m", 1280, 720, {255, 255, 255}, k709, true)), {255, 255, 255}) <= 1);
}

// A small file that says BT.709 is BT.709, whatever its size: this is also every proxy and every export below 720p.
DTEST(decode_colour_an_export_read_back_has_the_colour_that_was_exported) {
    int worst = 0;
    for (const EncodeMatrix matrix : {EncodeMatrix::BT709, EncodeMatrix::BT2020NCL})
        for (const EncodeRange range : {EncodeRange::Limited, EncodeRange::Full}) {
            EncodeSettings es;
            es.width = 320;
            es.height = 180;
            es.matrix = matrix;
            es.range = range;
            const bool full = range == EncodeRange::Full;  // ProRes is video range by definition
            es.videoCodec = full ? "ffv1" : "prores_ks";
            es.profile = full ? "" : "hq";
            const std::string path = (fs::path(dir()) / (full ? "back.mkv" : "back.mov")).string();
            int apartHere = 0;
            for (const Rgb& c : kColours) apartHere = std::max(apartHere, apart(throughExport(path, es, c), c));
            std::printf("  %s, %s, exported and read back: at most %d of 255 apart\n", es.videoCodec.c_str(),
                        matrix == EncodeMatrix::BT709 ? "BT.709" : "BT.2020", apartHere);
            worst = std::max(worst, apartHere);
        }
    DCHECK(worst <= 4);
}
#endif
