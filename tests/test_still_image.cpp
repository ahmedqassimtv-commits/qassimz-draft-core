// Still images through the qcore image readers (stage 4 of the qassimz-core merge): routing by content, 16-bit
// precision, EXIF orientation, layered design files, XMP metadata, and broken files refused rather than handed on.
// Every file is written by the test itself.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "qd/core/Json.h"
#include "qd/interop/Psd.h"
#include "qd/media/Media.h"
#include "qd/media/StillImage.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define ITEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define ICHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path freshDir(const std::string& name) {
    const fs::path d = fs::temp_directory_path() / ("qd_still_" + name);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d;
}

std::string u8(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::vector<std::uint8_t> readAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void writeAll(const fs::path& p, const std::vector<std::uint8_t>& b) {
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

// A JPEG APP1 segment: marker, big-endian length (payload + 2), payload.
std::vector<std::uint8_t> app1(const std::vector<std::uint8_t>& payload) {
    const std::size_t len = payload.size() + 2;
    std::vector<std::uint8_t> seg{0xFF, 0xE1, static_cast<std::uint8_t>(len >> 8), static_cast<std::uint8_t>(len & 0xFF)};
    seg.insert(seg.end(), payload.begin(), payload.end());
    return seg;
}

// "Exif\0\0" + a little-endian TIFF header + one IFD entry: Orientation (0x0112), SHORT, 1, value.
std::vector<std::uint8_t> exifOrientation(std::uint8_t orientation) {
    return {'E', 'x', 'i', 'f', 0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0,  // header, IFD0 at offset 8
            1, 0,                                                    // one entry
            0x12, 0x01, 3, 0, 1, 0, 0, 0, orientation, 0, 0, 0,      // Orientation = SHORT
            0, 0, 0, 0};                                             // no next IFD
}

const char* kXmp =
    "<?xpacket begin='' id='W5M0MpCehiHzreSzNTczkc9d'?>"
    "<x:xmpmeta xmlns:x='adobe:ns:meta/'><rdf:RDF xmlns:rdf='http://www.w3.org/1999/02/22-rdf-syntax-ns#'>"
    "<rdf:Description rdf:about='' xmlns:xmp='http://ns.adobe.com/xap/1.0/' xmlns:dc='http://purl.org/dc/elements/1.1/'"
    " xmp:Rating='4' xmp:Label='Green' xmp:CreatorTool='Foto Draft'>"
    "<dc:title><rdf:Alt><rdf:li xml:lang='x-default'>غروب على النيل</rdf:li></rdf:Alt></dc:title>"
    "<dc:creator><rdf:Seq><rdf:li>Ahmed Qassim</rdf:li></rdf:Seq></dc:creator>"
    "<dc:subject><rdf:Bag><rdf:li>nile</rdf:li><rdf:li>sunset</rdf:li></rdf:Bag></dc:subject>"
    "</rdf:Description></rdf:RDF></x:xmpmeta><?xpacket end='w'?>";

bool near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

} // namespace

ITEST(still_xmp_becomes_a_metadata_packet) {
    auto json = xmpToMetadataJson(kXmp);
    ICHECK(json.ok());
    if (!json) return;
    auto j = Json::parse(json.value());
    ICHECK(j.ok());
    if (!j) return;
    const Json& m = j.value();
    ICHECK(m.at("rating").asInt() == 4);
    ICHECK(m.at("label").asString() == "green");
    ICHECK(m.at("keywords").size() == 2 && m.at("keywords").asArray().front().asString() == "nile");
    ICHECK(m.at("properties").at("dc:title").asString() == "غروب على النيل");
    ICHECK(m.at("properties").at("dc:creator").asString() == "Ahmed Qassim");
    ICHECK(m.at("properties").at("xmp:CreatorTool").asString() == "Foto Draft");
    // Not XML at all: an error, never a half-read packet.
    ICHECK(!xmpToMetadataJson("<x:xmpmeta><rdf:RDF>").ok());
    ICHECK(!xmpToMetadataJson(std::string(2 << 20, ' ')).ok());
}

ITEST(still_formats_route_by_content_not_name) {
    if (!mediaBackendAvailable()) return;
    const fs::path dir = freshDir("route");
    Image img(8, 8, Color(0.2f, 0.4f, 0.6f, 1.0f));
    ICHECK(writeImage(img, u8(dir / "a.png")).ok());
    ICHECK(writeImage(img, u8(dir / "a.exr")).ok());
    ICHECK(stillRouteFor(u8(dir / "a.png")) == StillRoute::Qcore);
    // PNG bytes behind a video name are still a PNG; OpenEXR stays with FFmpeg; a missing file is not an image.
    fs::copy_file(dir / "a.png", dir / "disguised.mp4");
    ICHECK(stillRouteFor(u8(dir / "disguised.mp4")) == StillRoute::Qcore);
    ICHECK(stillRouteFor(u8(dir / "a.exr")) == StillRoute::Other);
    ICHECK(stillRouteFor(u8(dir / "missing.png")) == StillRoute::Other);
    auto exr = openMediaReader(u8(dir / "a.exr"));
    ICHECK(exr.ok() && exr.value()->info().imageFormat.empty());
}

ITEST(still_png_16bit_keeps_its_precision) {
    if (!mediaBackendAvailable()) return;
    const fs::path dir = freshDir("png16");
    Image ramp(512, 2);
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 512; ++x) {
            const float v = static_cast<float>(x) / 511.0f;
            ramp.setPixel(x, y, Color(v, v * 0.5f, 1.0f - v, 1.0f));
        }
    ImageWriteOptions o;
    o.bitDepth = 16;
    ICHECK(writeImage(ramp, u8(dir / "ramp.png"), o).ok());
    auto r = openMediaReader(u8(dir / "ramp.png"));
    ICHECK(r.ok());
    if (!r) return;
    const MediaInfo& info = r.value()->info();
    ICHECK(info.isStill && info.imageFormat == "png" && info.videoDecoder == "qcore-image");
    ICHECK(info.width == 512 && info.height == 2 && info.orientation == 1);
    auto f = r.value()->videoFrame(Time{});
    ICHECK(f.ok());
    if (!f) return;
    // 8 bits would step by up to ~1/50 in the darks; 16 bits stay within a few ten-thousandths everywhere.
    float worst = 0;
    for (int x = 0; x < 512; ++x) {
        const Color a = ramp.pixel(x, 1), b = f.value()->pixel(x, 1);
        worst = std::max({worst, std::fabs(a.r - b.r), std::fabs(a.g - b.g), std::fabs(a.b - b.b)});
    }
    if (worst > 5e-4f) std::printf("  16-bit ramp: worst difference %g\n", worst);
    ICHECK(worst <= 5e-4f);
}

ITEST(still_jpeg_orientation_and_xmp_are_applied) {
    if (!mediaBackendAvailable()) return;
    const fs::path dir = freshDir("jpeg");
    // Stored landscape 64x32: left half red, right half blue. Orientation 6 = shown rotated 90 degrees clockwise,
    // so the stored left column becomes the top row: upright it is 32x64, red on top, blue below.
    Image img(64, 32);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) img.setPixel(x, y, x < 32 ? Color(1, 0, 0, 1) : Color(0, 0, 1, 1));
    ICHECK(writeImage(img, u8(dir / "plain.jpg")).ok());
    auto bytes = readAll(dir / "plain.jpg");
    ICHECK(bytes.size() > 4 && bytes[0] == 0xFF && bytes[1] == 0xD8);
    if (bytes.size() < 4) return;
    std::vector<std::uint8_t> xmpPayload;
    const std::string ns = "http://ns.adobe.com/xap/1.0/";
    xmpPayload.assign(ns.begin(), ns.end());
    xmpPayload.push_back(0);
    xmpPayload.insert(xmpPayload.end(), kXmp, kXmp + std::char_traits<char>::length(kXmp));
    std::vector<std::uint8_t> tagged{0xFF, 0xD8};
    for (const auto& seg : {app1(exifOrientation(6)), app1(xmpPayload)}) tagged.insert(tagged.end(), seg.begin(), seg.end());
    tagged.insert(tagged.end(), bytes.begin() + 2, bytes.end());
    writeAll(dir / "portrait.jpg", tagged);

    auto r = openMediaReader(u8(dir / "portrait.jpg"));
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const MediaInfo& info = r.value()->info();
    ICHECK(info.imageFormat == "jpeg" && info.orientation == 6);
    ICHECK(info.width == 32 && info.height == 64);
    auto f = r.value()->videoFrame(Time{});
    ICHECK(f.ok());
    if (!f) return;
    const Color top = f.value()->pixel(16, 12), bottom = f.value()->pixel(16, 52);
    ICHECK(top.r > 0.8f && top.b < 0.2f);
    ICHECK(bottom.b > 0.8f && bottom.r < 0.2f);
    auto meta = Json::parse(info.metadataJson);
    ICHECK(meta.ok() && meta.value().at("rating").asInt() == 4);
}

ITEST(still_layered_psd_opens_as_its_composite) {
    const fs::path dir = freshDir("psd");
    psd::Document doc;
    doc.width = 16;
    doc.height = 16;
    psd::Layer base;
    base.name = "خلفية";
    base.pixels = Image(16, 16, Color(1, 0, 0, 1));
    psd::Layer top;
    top.name = "مربع";
    top.left = 8;
    top.top = 8;
    top.pixels = Image(8, 8, Color(0, 1, 0, 1));
    doc.layers.push_back(std::move(base));
    doc.layers.push_back(std::move(top));
    ICHECK(psd::save(u8(dir / "design.psd"), doc).ok());
    ICHECK(stillRouteFor(u8(dir / "design.psd")) == StillRoute::Qcore);
    auto r = openMediaReader(u8(dir / "design.psd"));
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    ICHECK(r.value()->info().imageFormat == "psd" && r.value()->info().width == 16);
    auto f = r.value()->videoFrame(Time{});
    ICHECK(f.ok());
    if (!f) return;
    const Color red = f.value()->pixel(2, 2), green = f.value()->pixel(12, 12);
    ICHECK(near(red.r, 1, 0.01f) && near(red.g, 0, 0.01f));
    ICHECK(near(green.g, 1, 0.01f) && near(green.r, 0, 0.01f));
}

ITEST(still_broken_files_are_refused_not_handed_on) {
    if (!mediaBackendAvailable()) return;
    const fs::path dir = freshDir("broken");
    Image img(256, 256, Color(0.5f, 0.5f, 0.5f, 1.0f));
    ICHECK(writeImage(img, u8(dir / "whole.png")).ok());
    auto bytes = readAll(dir / "whole.png");
    bytes.resize(bytes.size() / 2);
    writeAll(dir / "cut.png", bytes);
    // A PNG header that claims 300000 x 300000 pixels and nothing else.
    std::vector<std::uint8_t> liar = readAll(dir / "whole.png");
    liar.resize(33);
    const std::uint8_t big[4] = {0x00, 0x04, 0x93, 0xE0};  // 300000
    std::copy(big, big + 4, liar.begin() + 16);
    std::copy(big, big + 4, liar.begin() + 20);
    writeAll(dir / "liar.png", liar);
    for (const char* name : {"cut.png", "liar.png"}) {
        bool declined = true;
        auto direct = openQcoreStill(u8(dir / name), &declined);
        ICHECK(!direct.ok());
        auto r = openMediaReader(u8(dir / name));
        ICHECK(!r.ok());
        if (!r.ok() && r.error().message.find("image reader") == std::string::npos)
            std::printf("  %s: refused by another reader: %s\n", name, r.error().message.c_str());
    }
}
