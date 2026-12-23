// A file says how it is to be shown, and the reader does it: a phone held upright records a sideways picture and a
// matrix that turns it, and DV, HDV and anamorphic video have pixels that are not square. The size the project sees,
// the frames, and what smart rendering may copy all have to agree on that.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "qd/media/Media.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define NTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define NCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

#if defined(QD_HAS_FFMPEG)
namespace {

constexpr int kW = 320, kH = 180;

std::string file(const std::string& name) {
    const auto d = fs::temp_directory_path() / "qd_presentation";
    fs::create_directories(d);
    return (d / name).string();
}

// Four corners that cannot be mistaken for each other: red, green, blue, white.
Image quadrants() {
    std::vector<uint8_t> px(static_cast<size_t>(kW) * kH * 4, 255);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            uint8_t* p = &px[(static_cast<size_t>(y) * kW + static_cast<size_t>(x)) * 4];
            const bool right = x >= kW / 2, low = y >= kH / 2;
            p[0] = !right || low ? 255 : 0;
            p[1] = right ? 255 : 0;
            p[2] = low ? 255 : 0;
            if (low && !right) p[0] = 0;
        }
    return Image::fromRGBA8(px.data(), kW, kH, kW * 4);
}

// Which coded corner is seen at (x, y) of the shown frame: 'R' top left, 'G' top right, 'B' bottom left, 'W'.
char cornerAt(const Image& img, int x, int y) {
    std::vector<uint8_t> px(static_cast<size_t>(img.width()) * static_cast<size_t>(img.height()) * 4);
    img.toRGBA8(px.data(), img.width() * 4);
    const uint8_t* p = &px[(static_cast<size_t>(y) * static_cast<size_t>(img.width()) + static_cast<size_t>(x)) * 4];
    const bool r = p[0] > 128, g = p[1] > 128, b = p[2] > 128;
    return r && g && b ? 'W' : r ? 'R' : g ? 'G' : b ? 'B' : '?';
}
std::string corners(const Image& img) {
    const int w = img.width(), h = img.height();
    return {cornerAt(img, w / 4, h / 4), cornerAt(img, w * 3 / 4, h / 4), cornerAt(img, w / 4, h * 3 / 4), cornerAt(img, w * 3 / 4, h * 3 / 4)};
}

std::vector<uint8_t> load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

// A clip whose track header carries this matrix (the a, b, c, d of ISO 14496-12), written over the identity one the
// writer put there - which is all a phone does differently.
std::string turnedClip(const std::string& name, const std::string& codec, std::array<int, 4> m) {
    const std::string path = file(name);
    EncodeSettings es;
    es.width = kW;
    es.height = kH;
    es.frameRate = FrameRate{Rational(25)};
    es.videoCodec = codec;
    es.hardware = HardwareMode::Off;
    es.withAudio = false;
    auto w = createMediaWriter(path, es);
    if (!MUST(w)) return path;
    for (int i = 0; i < 5; ++i) MUST(w.value()->writeVideo(quadrants()));
    MUST(w.value()->finish());
    auto bytes = load(path);
    constexpr std::string_view kTag = "tkhd";
    auto at = std::search(bytes.begin(), bytes.end(), kTag.begin(), kTag.end());
    NCHECK(at != bytes.end());
    if (at == bytes.end()) return path;
    // After the tag: version and flags, then 20 bytes of times and ids (32 in version 1), then 16 before the matrix.
    const size_t start = static_cast<size_t>(at - bytes.begin()) + 4 + 4 + (*(at + 4) == 1 ? 32 : 20) + 16;
    auto put = [&](size_t index, int v) {
        const auto u = static_cast<uint32_t>(v * 65536);
        for (size_t i = 0; i < 4; ++i) bytes[start + index * 4 + i] = static_cast<uint8_t>(u >> (24 - 8 * i));
    };
    NCHECK(bytes[start + 1] == 1 && bytes[start + 17] == 1);  // the identity matrix is where it is expected
    put(0, m[0]);
    put(1, m[1]);
    put(3, m[2]);
    put(4, m[3]);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return path;
}

struct Turn { int exif; std::array<int, 4> matrix; const char* shown; };
// What each of the eight looks like: the coded corner seen at the shown top left, top right, bottom left, bottom right.
constexpr std::array<Turn, 8> kTurns{{
    {1, {1, 0, 0, 1}, "RGBW"},    // as coded
    {2, {-1, 0, 0, 1}, "GRWB"},   // mirrored
    {3, {-1, 0, 0, -1}, "WBGR"},  // upside down
    {4, {1, 0, 0, -1}, "BWRG"},   // mirrored, upside down
    {5, {0, 1, 1, 0}, "RBGW"},    // mirrored, a quarter turn
    {6, {0, 1, -1, 0}, "BRWG"},   // a quarter turn clockwise: a phone held upright
    {7, {0, -1, -1, 0}, "WGBR"},  // mirrored, a quarter turn the other way
    {8, {0, -1, 1, 0}, "GWRB"},   // a quarter turn anticlockwise
}};

void checkTurns(const std::string& codec, const char* extension) {
    for (const Turn& t : kTurns) {
        const std::string path = turnedClip("turn" + std::to_string(t.exif) + extension, codec, t.matrix);
        auto reader = openMediaReader(path);
        if (!MUST(reader)) continue;
        const MediaInfo& info = reader.value()->info();
        const bool sideways = t.exif >= 5;
        NCHECK(info.width == (sideways ? kH : kW) && info.height == (sideways ? kW : kH));
        NCHECK(info.orientation == t.exif);
        auto frame = reader.value()->videoFrame(Rational(2, 25));
        if (!MUST(frame)) continue;
        NCHECK(frame.value()->width() == info.width && frame.value()->height() == info.height);
        const std::string seen = corners(*frame.value());
        if (seen != t.shown) std::printf("  orientation %d shows %s, expected %s\n", t.exif, seen.c_str(), t.shown);
        NCHECK(seen == t.shown);
    }
}

std::string shapedClip(const std::string& name, int w, int h, const std::string& aspect) {
    const std::string path = file(name);
    std::ofstream f(path, std::ios::binary);
    f << "YUV4MPEG2 W" << w << " H" << h << " F25:1 Ip A" << aspect << " C420\n";
    const auto luma = static_cast<size_t>(w) * static_cast<size_t>(h);
    for (int i = 0; i < 2; ++i) f << "FRAME\n" << std::string(luma, char(90)) << std::string(luma / 2, char(128));
    return path;
}

} // namespace

NTEST(presentation_video_comes_out_upright_in_all_eight_orientations) { checkTurns("mpeg4", ".mp4"); }

NTEST(presentation_ten_bit_video_comes_out_upright_too) { checkTurns("prores_ks", ".mov"); }

NTEST(presentation_pixels_come_out_square) {
    struct Shape { int w, h; const char* aspect; int shownW, shownH; };
    for (const Shape& s : {Shape{1440, 1080, "4:3", 1920, 1080},   // HDV
                           Shape{720, 576, "16:15", 768, 576},     // PAL DV, 4:3
                           Shape{720, 576, "64:45", 1024, 576},    // PAL DV, 16:9
                           Shape{720, 480, "8:9", 720, 540},       // NTSC DV, 4:3: stretched, never thrown away
                           Shape{1280, 720, "1:1", 1280, 720},
                           Shape{1280, 720, "0:0", 1280, 720},     // not said
                           Shape{1280, 720, "300:299", 1280, 720}, // rounding in the tag
                           Shape{1280, 720, "50:1", 1280, 720}}) { // broken
        auto reader = openMediaReader(shapedClip("shape.y4m", s.w, s.h, s.aspect));
        if (!MUST(reader)) continue;
        const MediaInfo& info = reader.value()->info();
        if (info.width != s.shownW || info.height != s.shownH)
            std::printf("  %dx%d at %s opens as %dx%d\n", s.w, s.h, s.aspect, info.width, info.height);
        NCHECK(info.width == s.shownW && info.height == s.shownH);
        auto frame = reader.value()->videoFrame(Time{});
        if (!MUST(frame)) continue;
        NCHECK(frame.value()->width() == s.shownW && frame.value()->height() == s.shownH);
    }
}

NTEST(presentation_a_turned_clip_is_never_copied_as_it_is_coded) {
    // Smart rendering copies compressed frames past the decoder. A turned clip's are still sideways in there.
    auto plain = openMediaReader(turnedClip("copy1.mov", "prores_ks", kTurns[0].matrix));
    auto turned = openMediaReader(turnedClip("copy3.mov", "prores_ks", kTurns[2].matrix));
    if (!MUST(plain) || !MUST(turned)) return;
    NCHECK(plain.value()->compressedFormat().ok());
    NCHECK(plain.value()->compressedVideo(Time{}).ok());
    NCHECK(!turned.value()->compressedFormat().ok());
    NCHECK(!turned.value()->compressedVideo(Time{}).ok());
}
#endif
