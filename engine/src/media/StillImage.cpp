// Draft Core engine - still images through the qcore image readers (stage 4 of the qassimz-core merge).
#include "qd/media/StillImage.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "qcore/image/decode.hpp"
#include "qcore/image/errors.hpp"
#include "qcore/image/format_errors.hpp"
#include "qcore/image/identify.hpp"
#include "qcore/metadata/xmp_store.hpp"
#include "qd/core/Log.h"
#include "qd/interop/Xml.h"

namespace qd {
namespace {

namespace qi = qcore::image;

// Largest decoded picture kept in memory: 1 GiB of 16-bit RGBA, about 134 megapixels (a 100 MP medium-format
// frame fits). qcore's own default (256 MiB) is sized for its worker previews, not for editing originals.
constexpr std::uint64_t kMaxDecodedBytes = std::uint64_t{1} << 30;
constexpr std::size_t kSniffBytes = 64 * 1024;
constexpr std::size_t kMaxXmpBytes = 1 << 20;
constexpr std::size_t kMaxXmpProperties = 256;
constexpr std::size_t kMaxXmpValueBytes = 4096;

// XMP packets are found by scanning: the packet wrapper exists so readers can find one without parsing the
// container (XMP Specification Part 3, "Scanning files for XMP packets"). JPEG APP1, PNG iTXt and the PSD
// resource sit near the start; the scan stops at 4 MiB.
constexpr std::size_t kXmpScanBytes = 4 << 20;

std::vector<std::uint8_t> readHead(const std::string& path, std::size_t limit = kSniffBytes) {
    std::ifstream in(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    std::vector<std::uint8_t> head(limit);
    if (!in) return {};
    in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, in.gcount())));
    return head;
}

std::string scanXmpPacket(const std::vector<std::uint8_t>& bytes) {
    const std::string_view all(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    constexpr std::string_view open = "<x:xmpmeta", close = "</x:xmpmeta>";
    const auto b = all.find(open);
    if (b == std::string_view::npos) return {};
    const auto e = all.find(close, b);
    if (e == std::string_view::npos || e + close.size() - b > kMaxXmpBytes) return {};
    return std::string(all.substr(b, e + close.size() - b));
}

bool renderedByQcore(qi::format_id f) {
    switch (f) {
        case qi::format_id::png:
        case qi::format_id::jpeg:
        case qi::format_id::tiff:
        case qi::format_id::webp:
        case qi::format_id::psd:
        case qi::format_id::psb:
        case qi::format_id::ora:
        case qi::format_id::pdn:
        case qi::format_id::kra:
        case qi::format_id::xcf:
        case qi::format_id::svg:
        case qi::format_id::pdf:
            return true;
        default:
            return false;  // unknown, or recognised-and-preserved-only (EPS, AI, INDD, camera RAW)
    }
}

const char* formatName(qi::source_format f) {
    switch (f) {
        case qi::source_format::tiff: return "tiff";
        case qi::source_format::png: return "png";
        case qi::source_format::webp: return "webp";
        case qi::source_format::psd: return "psd";
        case qi::source_format::psb: return "psb";
        case qi::source_format::jpeg: return "jpeg";
        case qi::source_format::ora: return "ora";
        case qi::source_format::pdn: return "pdn";
        case qi::source_format::kra: return "kra";
        case qi::source_format::xcf: return "xcf";
        case qi::source_format::svg: return "svg";
        case qi::source_format::pdf: return "pdf";
    }
    return "image";
}

// Errors that say "not this file, by this reader" rather than "this file is broken".
bool isDecline(int code) {
    namespace e = qi::errors;
    switch (code) {
        case e::kImageUnsupportedFormat:
        case e::kImageDimensionTooLarge:
        case e::kImageDecodedTooLarge:
        case e::kImageDecodeTimeout:
        case e::kImageMultiFrameUnsupported:
        case e::kImageFileTooLarge:
        case e::kImageAllocationFailed:
        case e::kUnsupportedFeature:
        case e::kLimitExceeded:
        case e::kRecognisedNotRendered:
            return true;
        default:
            // A profile the colour engine cannot evaluate: the FFmpeg path applies it with Little CMS.
            return code >= e::kImageProfileTruncated && code <= e::kImageProfileInvalidTagData;
    }
}

std::uint16_t load16(const std::byte* p) {
    std::uint16_t v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

// qcore's canonical pixels (16-bit sRGB, premultiplied) -> the engine's working format (float, linear,
// premultiplied). Opaque pixels go through a 65536-entry table; the others are un-premultiplied first, since
// premultiplication was done on the encoded values.
Image toWorking(const qi::pixel_buffer& px) {
    static const std::vector<float> table = [] {
        std::vector<float> t(65536);
        for (std::size_t i = 0; i < t.size(); ++i) t[i] = srgbToLinear(static_cast<float>(i) / 65535.0f);
        return t;
    }();
    const int w = static_cast<int>(px.width()), h = static_cast<int>(px.height());
    Image out = Image::uninitialized(w, h);
    const auto bytes = px.bytes();
    for (int y = 0; y < h; ++y) {
        const std::byte* src = bytes.data() + static_cast<std::size_t>(y) * px.stride_bytes();
        float* dst = out.row(y);
        for (int x = 0; x < w; ++x, src += 8, dst += 4) {
            const std::uint16_t a16 = load16(src + 6);
            const float a = static_cast<float>(a16) / 65535.0f;
            dst[3] = a;
            for (int c = 0; c < 3; ++c) {
                const std::uint16_t v = load16(src + 2 * c);
                if (a16 == 65535) {
                    dst[c] = table[v];
                } else if (a16 == 0) {
                    dst[c] = 0.0f;
                } else {
                    const float straight = std::min(1.0f, static_cast<float>(v) / static_cast<float>(a16));
                    dst[c] = srgbToLinear(straight) * a;
                }
            }
        }
    }
    return out;
}

class QcoreStillReader final : public MediaReader {
public:
    QcoreStillReader(MediaInfo info, ConstImagePtr image) : m_info(std::move(info)), m_image(std::move(image)) {}
    const MediaInfo& info() const override { return m_info; }
    void setColor(const color::MediaColor& how) override {
        const color::MediaSpace* as = how.space.empty() ? nullptr : color::findMediaSpace(how.space);
        if (!as) return;
        m_info.colorSpace = as->id;
        m_info.brighter = as->brighter;
        if (as->brighter && how.tone != color::ToneMap::Filmic) m_info.interpretation = std::string("t") + color::toneMapName(how.tone);
        if (as->plain()) return;
        auto out = std::make_shared<Image>(*m_image);
        color::MediaDecoder(*as, how.tone).apply(*out);
        m_image = std::move(out);
    }
    Result<ConstImagePtr> videoFrame(Time) override { return m_image; }
    Result<AudioBuffer> audio(Time, size_t, AudioFormat) override { return makeError("a still image has no audio"); }

private:
    MediaInfo m_info;
    ConstImagePtr m_image;
};

// Values of an XMP property element: rdf:Bag / rdf:Seq / rdf:Alt items, or its own text.
std::vector<std::string> xmpValues(const xml::Element& e) {
    std::vector<std::string> out;
    for (const char* container : {"rdf:Bag", "rdf:Seq", "rdf:Alt"})
        if (const xml::Element* list = e.child(container))
            for (const xml::Element* li : list->childrenNamed("rdf:li"))
                if (!li->text.empty()) out.push_back(li->text);
    if (out.empty()) {
        if (const std::string* r = e.attr("rdf:resource")) out.push_back(*r);
        else if (!e.text.empty()) out.push_back(e.text);
    }
    return out;
}

std::string trimmed(std::string s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    s.erase(s.find_last_not_of(" \t\r\n") + 1);
    s.erase(0, b);
    return s;
}

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

void addXmpProperty(qcore::metadata::xmp_packet& packet, const std::string& key, std::vector<std::string> values) {
    std::ranges::transform(values, values.begin(), [](std::string v) { return trimmed(std::move(v)); });
    std::erase_if(values, [](const std::string& v) { return v.empty() || v.size() > kMaxXmpValueBytes; });
    if (values.empty() || !qcore::metadata::is_valid_xmp_key(key)) return;
    if (key == "dc:subject") {
        for (auto& k : values)
            if (packet.keywords().size() < kMaxXmpProperties) (void)packet.add_keyword(std::move(k));
        return;
    }
    if (key == "xmp:Rating") {
        // XMP ratings run -1 (rejected) .. 5; qcore keeps 0..5, so "rejected" reads as unrated.
        try {
            const int stars = std::stoi(values.front());
            (void)packet.set_rating(static_cast<std::uint8_t>(std::clamp(stars, 0, 5)));
        } catch (...) {
        }
        return;
    }
    if (key == "xmp:Label") {
        if (auto label = qcore::metadata::parse_color_label(lower(values.front())); label.has_value()) {
            packet.set_label(label.value());
            return;
        }
    }
    if (packet.properties().size() >= kMaxXmpProperties) return;
    std::string joined;
    for (const auto& v : values) joined += (joined.empty() ? "" : "; ") + v;
    if (joined.size() <= kMaxXmpValueBytes) (void)packet.set_property(key, std::move(joined));
}

void collectDescriptions(const xml::Element& e, std::vector<const xml::Element*>& out) {
    if (e.name == "rdf:Description") out.push_back(&e);
    for (const auto& c : e.children) collectDescriptions(*c, out);
}

} // namespace

StillRoute stillRouteFor(const std::string& path) {
    const auto head = readHead(path);
    if (head.empty()) return StillRoute::Other;
    return renderedByQcore(qi::identify_format(head)) ? StillRoute::Qcore : StillRoute::Other;
}

Result<std::string> xmpToMetadataJson(std::string_view xmp) {
    if (xmp.size() > kMaxXmpBytes) return makeError("XMP packet larger than 1 MiB");
    // Packets are padded with whitespace and may carry a trailing NUL.
    while (!xmp.empty() && (xmp.back() == '\0' || std::isspace(static_cast<unsigned char>(xmp.back())))) xmp.remove_suffix(1);
    auto doc = xml::parse(xmp);
    if (!doc) return makeError("XMP packet is not well-formed XML: " + doc.error().message);
    std::vector<const xml::Element*> descriptions;
    if (doc.value().root) collectDescriptions(*doc.value().root, descriptions);
    qcore::metadata::xmp_packet packet;
    for (const xml::Element* d : descriptions) {
        for (const auto& [key, value] : d->attrs)
            if (!key.starts_with("rdf:") && !key.starts_with("xmlns") && key.find(':') != std::string::npos)
                addXmpProperty(packet, key, {value});
        for (const auto& child : d->children) addXmpProperty(packet, child->name, xmpValues(*child));
    }
    return packet.to_json();
}

Result<std::unique_ptr<MediaReader>> openQcoreStill(const std::string& path, bool* declined) {
    if (declined) *declined = false;
    qi::decode_options options;
    options.max_decoded_bytes = kMaxDecodedBytes;
    options.apply_orientation = true;
    auto decoded = qi::decode(std::filesystem::path(std::u8string(path.begin(), path.end())), options);
    if (!decoded.has_value()) {
        const auto& e = decoded.error();
        if (declined) *declined = isDecline(e.code);
        return makeError("image reader: " + e.message + " (" + path + ")");
    }
    const qi::decoded_image& d = decoded.value();
    MediaInfo info;
    info.path = path;
    info.hasVideo = true;
    info.isStill = true;
    info.width = static_cast<int>(d.width());
    info.height = static_cast<int>(d.height());
    info.imageFormat = formatName(d.source());
    info.videoCodec = info.imageFormat;
    info.videoDecoder = "qcore-image";
    info.bitDepth = 16;  // decoded at 16 bits per channel, whatever the file stored
    info.orientation = static_cast<int>(d.orientation_reported());
    info.colorPrimaries = "bt709";  // pixels arrive in sRGB, the working primaries
    info.colorSpace = info.fileColorSpace = "rec709";
    for (const std::byte b : d.embedded_profile()) info.iccProfile.push_back(static_cast<std::uint8_t>(b));
    std::string xmp(reinterpret_cast<const char*>(d.xmp().data()), d.xmp().size());
    if (xmp.empty()) xmp = scanXmpPacket(readHead(path, kXmpScanBytes));
    if (!xmp.empty()) {
        if (auto json = xmpToMetadataJson(xmp)) info.metadataJson = std::move(json).value();
        else QD_WARN("{}: XMP metadata ignored: {}", path, json.error().message);
    }
    auto image = std::make_shared<const Image>(toWorking(d.pixels()));
    QD_INFO("opened {} ({} {}x{}, orientation {}, {})", path, info.imageFormat, info.width, info.height,
            info.orientation, d.assumed_srgb() ? "untagged: sRGB" : "ICC profile applied");
    return std::unique_ptr<MediaReader>(std::make_unique<QcoreStillReader>(std::move(info), std::move(image)));
}

} // namespace qd
