// Draft Core engine (EffectDraft Suite) - the colour space a media file is read in: what its tags and its camera say, what a
// person can set it to, and its codes turned into the working space.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "qd/color/ColorManagement.h"
#include "qd/core/JobSystem.h"

namespace qd::color {

const std::vector<MediaSpace>& mediaSpaces() {
    static const std::vector<MediaSpace> list = {
        {"rec709", "Rec. 709", Primaries::Rec709, Transfer::SRGB, false, false},
        {"rec601-ntsc", "Rec. 601 (NTSC)", Primaries::Rec601Ntsc, Transfer::SRGB, false, false},
        {"rec601-pal", "Rec. 601 (PAL)", Primaries::Rec601Pal, Transfer::SRGB, false, false},
        {"p3-d65", "P3 D65", Primaries::DisplayP3, Transfer::SRGB, false, false},
        {"rec2020", "Rec. 2020", Primaries::Rec2020, Transfer::SRGB, false, false},
        {"rec2100-hlg", "Rec. 2100 HLG", Primaries::Rec2020, Transfer::HLG, false, true},
        {"rec2100-pq", "Rec. 2100 PQ", Primaries::Rec2020, Transfer::PQ, false, true},
        {"p3-d65-pq", "P3 D65 PQ", Primaries::DisplayP3, Transfer::PQ, false, true},
        {"applelog", "Apple Log", Primaries::Rec2020, Transfer::AppleLog, false, true},
        {"logc3-awg3", "ARRI LogC3 / Wide Gamut 3", Primaries::ArriWG3, Transfer::LogC3, false, true},
        {"logc4-awg4", "ARRI LogC4 / Wide Gamut 4", Primaries::ArriWG4, Transfer::LogC4, false, true},
        {"clog2-cgamut", "Canon Log 2 / Cinema Gamut", Primaries::CinemaGamut, Transfer::CLog2, true, true},
        {"clog3-cgamut", "Canon Log 3 / Cinema Gamut", Primaries::CinemaGamut, Transfer::CLog3, true, true},
        {"dlog-dgamut", "DJI D-Log / D-Gamut", Primaries::DGamut, Transfer::DLog, true, true},
        {"flog-fgamut", "Fujifilm F-Log / F-Gamut", Primaries::Rec2020, Transfer::FLog, true, true},
        {"flog2-fgamut", "Fujifilm F-Log2 / F-Gamut", Primaries::Rec2020, Transfer::FLog2, true, true},
        {"flog2-fgamutc", "Fujifilm F-Log2 / F-Gamut C", Primaries::FGamutC, Transfer::FLog2, true, true},
        {"nlog-ngamut", "Nikon N-Log / N-Gamut", Primaries::Rec2020, Transfer::NLog, true, true},
        {"vlog-vgamut", "Panasonic V-Log / V-Gamut", Primaries::VGamut, Transfer::VLog, true, true},
        {"slog2-sgamut", "Sony S-Log2 / S-Gamut", Primaries::SGamut3, Transfer::SLog2, true, true},
        {"slog3-sgamut3", "Sony S-Log3 / S-Gamut3", Primaries::SGamut3, Transfer::SLog3, true, true},
        {"slog3-sgamut3cine", "Sony S-Log3 / S-Gamut3.Cine", Primaries::SGamut3Cine, Transfer::SLog3, true, true},
    };
    return list;
}

const MediaSpace* findMediaSpace(const std::string& id) {
    const auto& all = mediaSpaces();
    const auto it = std::ranges::find(all, id, &MediaSpace::id);
    return it == all.end() ? nullptr : &*it;
}

MediaSpace mediaSpaceOfTags(const std::string& primaries, const std::string& transfer, bool all) {
    const bool wide = primaries == "bt2020", p3 = primaries == "smpte432";
    if (transfer == "smpte2084" || transfer == "arib-std-b67") {
        MediaSpace s = *findMediaSpace(transfer == "arib-std-b67" ? "rec2100-hlg" : all && p3 ? "p3-d65-pq" : "rec2100-pq");
        if (all && p3) s.primaries = Primaries::DisplayP3;
        else if (!wide && (!all || primaries == "bt709")) s.primaries = Primaries::Rec709;
        return s;
    }
    if (wide) return *findMediaSpace("rec2020");
    if (all && p3) return *findMediaSpace("p3-d65");
    if (all && (primaries == "smpte170m" || primaries == "smpte240m")) return *findMediaSpace("rec601-ntsc");
    if (all && primaries == "bt470bg") return *findMediaSpace("rec601-pal");
    return *findMediaSpace("rec709");
}

// ---------------------------------------------------------------- what the camera wrote
std::string cameraSpaceOfXml(std::string_view xml) {
    // <Item name="CaptureGammaEquation" value="s-log3-cine"/> <Item name="CaptureColorPrimaries" value="s-gamut3-cine"/>
    const auto item = [&](std::string_view name) {
        const auto at = xml.find("\"" + std::string(name) + "\"");
        if (at == std::string_view::npos) return std::string();
        const auto end = xml.find('>', at), value = xml.find("value=\"", at);
        if (value == std::string_view::npos || value > end) return std::string();
        const auto from = value + 7, to = xml.find('"', from);
        if (to == std::string_view::npos || to - from > 64) return std::string();
        std::string out;
        for (const char c : xml.substr(from, to - from))  // "S-Gamut3.Cine" and "s-gamut3-cine" are one
            if (std::isalnum(static_cast<unsigned char>(c))) out += char(std::tolower(static_cast<unsigned char>(c)));
        return out;
    };
    const std::string gamma = item("CaptureGammaEquation"), gamut = item("CaptureColorPrimaries");
    if (gamma == "slog2") return "slog2-sgamut";
    if (gamma == "slog3cine" || (gamma == "slog3" && gamut == "sgamut3cine")) return "slog3-sgamut3cine";
    if (gamma == "slog3") return "slog3-sgamut3";
    return {};
}

std::string cameraSpaceOf(const std::string& path) {
    namespace fs = std::filesystem;
    constexpr std::uint64_t kMost = 1u << 20;
    const auto part = [](std::ifstream& f, std::uint64_t at, std::uint64_t bytes) {
        std::string s(std::size_t(bytes), '\0');
        f.clear();
        f.seekg(std::streamoff(at));
        f.read(s.data(), std::streamsize(bytes));
        s.resize(std::size_t(std::max<std::streamsize>(0, f.gcount())));
        return s;
    };
    std::error_code ec;
    const fs::path file = fs::u8path(path);
    std::string ext = file.extension().string();
    std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (ext != ".mp4" && ext != ".mov" && ext != ".mxf" && ext != ".m4v") return {};
    // In the file: a "meta" (or "uuid") box beside the film, at the top level of an MP4.
    if (ext != ".mxf")
        if (std::ifstream f(file, std::ios::binary); f) {
            const std::uint64_t whole = fs::file_size(file, ec);
            std::uint64_t at = 0;
            for (int boxes = 0; !ec && at + 8 <= whole && boxes < 4096; ++boxes) {
                const std::string head = part(f, at, 16);
                if (head.size() < 8) break;
                const auto number = [&](std::size_t from, int bytes) {
                    std::uint64_t v = 0;
                    for (int i = 0; i < bytes; ++i) v = v << 8 | static_cast<unsigned char>(head[from + std::size_t(i)]);
                    return v;
                };
                std::uint64_t size = number(0, 4);
                if (size == 1 && head.size() == 16) size = number(8, 8);
                if (size == 0) size = whole - at;
                if (size < 8 || size > whole - at) break;
                const std::string kind = head.substr(4, 4);
                if (kind == "meta" || kind == "uuid")
                    if (std::string found = cameraSpaceOfXml(part(f, at, std::min(size, kMost))); !found.empty()) return found;
                at += size;
            }
        }
    // Next to it: C0001.MP4 and C0001M01.XML.
    for (const char* tail : {"M01.XML", "M01.xml"}) {
        fs::path beside = file.parent_path() / file.stem();
        beside += tail;
        const auto size = fs::file_size(beside, ec);
        if (ec || size > kMost) continue;
        if (std::ifstream f(beside, std::ios::binary); f)
            if (std::string found = cameraSpaceOfXml(part(f, 0, size)); !found.empty()) return found;
    }
    return {};
}

// ---------------------------------------------------------------- codes to light
namespace {
constexpr int kCodes = 65536;
std::shared_ptr<const std::vector<float>> lightByCode(Transfer t) {
    static std::mutex m;
    static std::map<Transfer, std::shared_ptr<const std::vector<float>>> made;
    std::lock_guard lock(m);
    auto& one = made[t];
    if (!one) {
        auto table = std::make_shared<std::vector<float>>(kCodes);
        for (int i = 0; i < kCodes; ++i) (*table)[std::size_t(i)] = decode(t, float(i) / float(kCodes - 1));
        one = std::move(table);
    }
    return one;
}
} // namespace

MediaDecoder::MediaDecoder(const MediaSpace& space, ToneMap tone)
    : m_light(lightByCode(space.transfer)), m_matrix(primariesMatrix(space.primaries, Primaries::Rec709)), m_tone(space.brighter ? tone : ToneMap::None) {}

void MediaDecoder::row(const std::uint16_t* s, float* d, int pixels) const {
    const float* const light = m_light->data();
    const Mat3x3 m = m_matrix;
    for (int x = 0; x < pixels; ++x, s += 4, d += 4) {
        const float r = light[s[0]], g = light[s[1]], b = light[s[2]], a = float(s[3]) / float(kCodes - 1);
        float c[3] = {m[0] * r + m[1] * g + m[2] * b, m[3] * r + m[4] * g + m[5] * b, m[6] * r + m[7] * g + m[8] * b};
        toneMapRgb(m_tone, c);
        for (int i = 0; i < 3; ++i) d[i] = std::max(c[i], 0.0f) * a;  // a colour Rec.709 does not hold ends at its edge
        d[3] = a;
    }
}

void MediaDecoder::apply(Image& img) const {
    JobSystem::instance().parallelFor(0, std::size_t(img.height()), 4, [&](std::size_t from, std::size_t to) {
        std::vector<std::uint16_t> codes(std::size_t(img.width()) * 4);
        const auto code = [](float v) { return std::uint16_t(std::lround(std::clamp(v, 0.0f, 1.0f) * float(kCodes - 1))); };
        for (std::size_t y = from; y < to; ++y) {
            float* const p = img.row(int(y));
            for (int x = 0; x < img.width(); ++x) {
                const float a = p[x * 4 + 3];
                for (int i = 0; i < 3; ++i) codes[std::size_t(x * 4 + i)] = a > 0 ? code(linearToSrgb(p[x * 4 + i] / a)) : std::uint16_t(0);
                codes[std::size_t(x * 4 + 3)] = code(a);
            }
            row(codes.data(), p, img.width());
        }
    });
}

} // namespace qd::color
