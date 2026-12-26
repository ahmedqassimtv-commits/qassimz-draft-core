// Colour management of media: the camera curves against their makers' numbers, what a file and its camera say, a space set by
// hand, tone mapping of a sequence, proxies, and an HDR file that keeps the light over white.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

#include "qassimz/draft.h"
#include "qd/color/ColorManagement.h"
#include "qd/gpu/Gpu.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "qd/media/ExportFormats.h"
#include "qd/media/ExportQueue.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define CMTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define CMCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
bool near(double a, double b, double within) {
    if (std::abs(a - b) <= within) return true;
    std::printf("    %.6f is not %.6f\n", a, b);
    return false;
}
} // namespace

CMTEST(color_camera_curves_are_the_published_ones) {
    using color::Transfer;
    // Reflectance 0, 1 %, 18 % grey, 90 % white and 4 (over white) as codes of 0..1, by the formulas of each maker's paper as
    // colour-science 0.4.7 works them out.
    struct Row { Transfer t; std::array<double, 5> codes; };
    const std::array<double, 5> light{0.0, 0.01, 0.18, 0.9, 4.0};
    const Row rows[] = {
        {Transfer::SLog2, {0.08825129, 0.11882385, 0.33953252, 0.56895036, 0.80256654}},
        {Transfer::SLog3, {0.09286413, 0.15908356, 0.41055718, 0.58445284, 0.74909891}},
        {Transfer::CLog2, {0.09286413, 0.16381804, 0.39825469, 0.56230426, 0.71773581}},
        {Transfer::CLog3, {0.12512219, 0.14707197, 0.34338937, 0.56447358, 0.79446870}},
        {Transfer::VLog, {0.125, 0.18099969, 0.42331145, 0.58816744, 0.74384059}},
        {Transfer::LogC3, {0.092809, 0.14648555, 0.39100683, 0.55943189, 0.71870163}},
        {Transfer::LogC4, {0.09286413, 0.12082943, 0.27839584, 0.41795936, 0.55513505}},
        {Transfer::DLog, {0.0929, 0.15228381, 0.39876456, 0.57294443, 0.73817496}},
        {Transfer::FLog, {0.092864, 0.16203036, 0.45931846, 0.68950335, 0.91061886}},
        {Transfer::FLog2, {0.092864, 0.15879748, 0.39100724, 0.55713236, 0.71496770}},
        {Transfer::NLog, {0.12437263, 0.16496193, 0.36366777, 0.58963433, 0.80835206}},
        {Transfer::AppleLog, {0.15047645, 0.20855532, 0.48827246, 0.68168680, 0.86467598}},
    };
    for (const Row& r : rows)
        for (std::size_t i = 0; i < light.size(); ++i) {
            CMCHECK(near(color::encode(r.t, float(light[i])), r.codes[i], 2e-5));
            CMCHECK(near(color::decode(r.t, float(r.codes[i])), light[i], 2e-5 + light[i] * 1e-4));
        }
    // The same grey as the makers print it, in codes of 10 bits.
    for (const auto& [t, code] : {std::pair{Transfer::SLog2, 347}, std::pair{Transfer::SLog3, 420}, std::pair{Transfer::VLog, 433}, std::pair{Transfer::FLog, 470}, std::pair{Transfer::FLog2, 400}, std::pair{Transfer::NLog, 372}})
        CMCHECK(near(color::encode(t, 0.18f) * 1023, code, 0.6));
    // Their colours: rows of the matrix to Rec.709.
    struct Gamut { color::Primaries p; std::array<double, 9> m; };
    const Gamut gamuts[] = {
        {color::Primaries::SGamut3Cine, {1.62695, -0.54014, -0.08681, -0.17852, 1.41794, -0.23943, -0.04444, -0.19592, 1.24036}},
        {color::Primaries::CinemaGamut, {1.92386, -0.79876, -0.1251, -0.20431, 1.4959, -0.29159, -0.02369, -0.42013, 1.44381}},
        {color::Primaries::ArriWG4, {1.89312, -0.78088, -0.11224, -0.2057, 1.34026, -0.13456, -0.01271, -0.15218, 1.16489}},
        {color::Primaries::DGamut, {1.67484, -0.57997, -0.09493, -0.09813, 1.33405, -0.23588, -0.04101, -0.24302, 1.28375}},
        {color::Primaries::FGamutC, {2.11985, -1.07571, -0.04415, -0.23034, 1.37244, -0.14211, -0.01423, -0.15022, 1.16445}},
    };
    for (const Gamut& g : gamuts) {
        const auto m = color::primariesMatrix(g.p, color::Primaries::Rec709);
        for (std::size_t i = 0; i < 9; ++i) CMCHECK(near(m[i], g.m[i], 4e-4));
    }
}

CMTEST(color_tone_mapping_methods) {
    using color::ToneMap;
    float by[3] = {4.0f, 1.0f, 0.25f}, hue[3] = {4.0f, 1.0f, 0.25f}, top[3] = {4.0f, 1.0f, 0.25f}, off[3] = {4.0f, 1.0f, 0.25f};
    color::toneMapRgb(ToneMap::Filmic, by);
    color::toneMapRgb(ToneMap::HuePreserving, hue);
    color::toneMapRgb(ToneMap::MaxRgb, top);
    color::toneMapRgb(ToneMap::None, off);
    CMCHECK(off[0] == 4.0f && off[2] == 0.25f);
    CMCHECK(by[0] < 1 && by[0] == hue[0] && near(top[0], by[0], 1e-6));                       // the brightest ends in one place
    CMCHECK(near(top[1] / top[0], 0.25, 1e-5) && near(top[2] / top[0], 0.0625, 1e-5));          // max: the ratios stay
    CMCHECK(hue[2] == by[2] && near((hue[1] - hue[2]) / (hue[0] - hue[2]), 0.75 / 3.75, 1e-5));  // hue: its place between them stays
    CMCHECK(by[1] / by[0] > hue[1] / hue[0]);                                                  // by channel: the bright colour pales
    for (const ToneMap t : {ToneMap::None, ToneMap::Reinhard, ToneMap::Filmic, ToneMap::HuePreserving, ToneMap::MaxRgb}) CMCHECK(color::toneMapNamed(color::toneMapName(t), ToneMap::None) == t);
}

CMTEST(color_hdr_video_looks_as_it_did) {
    // The table road against the sums it stands for, over codes a 10-bit and an 8-bit file can hold.
    for (const auto& [primaries, transfer, id] : {std::tuple{"bt2020", "arib-std-b67", "rec2100-hlg"}, std::tuple{"bt2020", "smpte2084", "rec2100-pq"}}) {
        Image a(64, 64);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) a.setPixel(x, y, Color(srgbToLinear(float(x) / 63), srgbToLinear(float(y) / 63), srgbToLinear(float((x * 7 + y * 3) % 64) / 63), 1));
        Image b = a;
        color::decodeVideoColor(a, primaries, transfer);
        color::transform(b, *color::findColorSpace(id), *color::findColorSpace("srgb"), color::ToneMap::Filmic);
        float worst = 0;
        for (int i = 0; i < 64 * 64 * 4; ++i) worst = std::max(worst, std::abs(a.data()[i] - b.data()[i]));
        CMCHECK(worst < 2e-3f);
        if (worst >= 2e-3f) std::printf("    %s: %.5f\n", id, worst);
    }
    CMCHECK(color::mediaSpaceOfTags("smpte432", "bt709", false).id == "rec709" && color::mediaSpaceOfTags("smpte432", "bt709", true).id == "p3-d65");
    CMCHECK(color::mediaSpaceOfTags("smpte170m", "smpte170m", false).plain() && color::mediaSpaceOfTags("bt470bg", "", true).id == "rec601-pal");
    CMCHECK(color::mediaSpaceOfTags("bt709", "iec61966-2-1", true).plain() && color::mediaSpaceOfTags("", "", true).id == "rec709");
}

CMTEST(color_the_camera_says_its_log) {
    const auto xml = [](const char* gamma, const char* gamut) {
        return "<?xml version=\"1.0\"?><NonRealTimeMeta><AcquisitionRecord><Group name=\"CameraUnitMetadataSet\"><Item name=\"CaptureGammaEquation\" value=\"" + std::string(gamma) +
               "\"/><Item name=\"CaptureColorPrimaries\" value=\"" + gamut + "\"/></Group></AcquisitionRecord></NonRealTimeMeta>";
    };
    CMCHECK(color::cameraSpaceOfXml(xml("s-log3-cine", "s-gamut3-cine")) == "slog3-sgamut3cine");
    CMCHECK(color::cameraSpaceOfXml(xml("s-log3", "s-gamut3")) == "slog3-sgamut3");
    CMCHECK(color::cameraSpaceOfXml(xml("s-log2", "s-gamut")) == "slog2-sgamut");
    CMCHECK(color::cameraSpaceOfXml(xml("rec709", "rec709")).empty() && color::cameraSpaceOfXml("<a").empty() && color::cameraSpaceOfXml("\"CaptureGammaEquation\" value=\"s-log3").empty());
    const fs::path dir = fs::temp_directory_path() / "qd_color_camera";
    fs::create_directories(dir);
    const auto box = [](const std::string& kind, const std::string& body) {
        const std::size_t n = body.size() + 8;
        return std::string{char(n >> 24), char(n >> 16), char(n >> 8), char(n)} + kind + body;
    };
    std::ofstream(dir / "in.mp4", std::ios::binary) << box("ftyp", "isom0000") << box("mdat", std::string(5000, 'x')) << box("meta", std::string(4, '\0') + box("xml ", xml("s-log3-cine", "s-gamut3-cine")));
    CMCHECK(color::cameraSpaceOf((dir / "in.mp4").string()) == "slog3-sgamut3cine");
    std::ofstream(dir / "C0001.MP4", std::ios::binary) << box("ftyp", "isom0000") << std::string("\0\0\0\7mdat", 8);  // a box that cannot be: read no further
    CMCHECK(color::cameraSpaceOf((dir / "C0001.MP4").string()).empty());
    std::ofstream(dir / "C0001M01.XML") << xml("s-log2", "s-gamut");
    CMCHECK(color::cameraSpaceOf((dir / "C0001.MP4").string()) == "slog2-sgamut");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

#if defined(QD_HAS_FFMPEG)
namespace {

fs::path folder() {
    const auto d = fs::temp_directory_path() / "qd_color_media";
    fs::create_directories(d);
    return d;
}

// Grey steps, as a file in video range that says it is Rec.709: what a camera that records log writes.
constexpr std::array<int, 4> kSteps{24, 104, 160, 224};  // 8-bit codes between black and white
std::string flatFile(const std::string& name, const std::string& codec = "prores_ks") {
    const std::string path = (folder() / name).string();
    EncodeSettings es;
    es.width = 256;
    es.height = 144;
    es.frameRate = FrameRate{Rational(25)};
    es.videoCodec = codec;
    es.hardware = HardwareMode::Off;
    es.withAudio = false;
    es.videoBitrate = 0;
    auto w = createMediaWriter(path, es);
    if (!w) return {};
    Image img(256, 144);
    for (int y = 0; y < 144; ++y)
        for (int x = 0; x < 256; ++x) {
            const float v = srgbToLinear(float(kSteps[std::size_t(x / 64)]) / 255.0f);
            img.setPixel(x, y, Color(v, v, v, 1));
        }
    for (int i = 0; i < 4; ++i)
        if (!w.value()->writeVideo(img)) return {};
    return w.value()->finish() ? path : std::string();
}

// The light of a step read as S-Log3: its code of 10 bits by Sony's curve.
double slog3Light(int step) { return color::decode(color::Transfer::SLog3, float((64.0 + 876.0 * kSteps[std::size_t(step)] / 255.0) / 1023.0)); }
float shown(const Image& img, int step, int channel = 0) { return img.pixel(step * 64 + 32, 72).r * float(channel == 0) + img.pixel(step * 64 + 32, 72).g * float(channel == 1) + img.pixel(step * 64 + 32, 72).b * float(channel == 2); }

struct Shot {
    std::shared_ptr<Project> project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    explicit Shot(const std::string& path) {
        seq = project->addSequence("S", 256, 144, FrameRate{Rational(25)});
        (void)ed.addTrack(*seq, TrackType::Video);
        CMCHECK(ed.importMedia({path}).ok());
        auto clip = std::make_shared<Clip>();
        clip->kind = Clip::Kind::Media;
        clip->mediaPath = project->panel.items.front().path;
        clip->name = "shot";
        clip->duration = Rational(4, 25);
        seq->videoTracks.front()->clips = {clip};
        seq->touch();
    }
    const std::string& path() const { return project->panel.items.front().path; }
    ConstImagePtr frame(RenderBackend b = RenderBackend::Cpu, bool proxies = false) {
        Renderer r(*project);
        r.setUseProxies(proxies);
        RenderSettings rs;
        rs.backend = b;
        auto f = r.renderFrame(*seq, Time{}, rs);
        CMCHECK(f.ok());
        return f ? f.value() : std::make_shared<Image>(256, 144);
    }
};
} // namespace

CMTEST(color_a_file_set_to_log_by_hand) {
    for (const char* codec : {"prores_ks", "mpeg4"}) {  // 10 bits and 8
        const std::string path = flatFile(std::string("flat-") + codec + ".mov", codec);
        CMCHECK(!path.empty());
        if (path.empty()) return;
        Shot s(path);
        const auto before = s.frame();
        CMCHECK(near(shown(*before, 1), srgbToLinear(104 / 255.0f), 0.004));
        CMCHECK(s.ed.setMediaColorSpace({s.path()}, "slog3-sgamut3cine").ok());
        const auto info = s.project->media.probe(s.path());
        CMCHECK(info.ok() && info.value().colorSpace == "slog3-sgamut3cine" && info.value().fileColorSpace == "rec709" && info.value().brighter);
        // Tone mapping off: the light the camera saw. Black comes to black, and the brightest step is far over white.
        CMCHECK(s.ed.setSequenceToneMap(*s.seq, false, color::ToneMap::Filmic).ok());
        const auto light = s.frame();
        for (int i = 0; i < 4; ++i)
            for (int c = 0; c < 3; ++c) CMCHECK(near(shown(*light, i, c), std::max(0.0, slog3Light(i)), 0.004 + slog3Light(i) * 0.03));
        CMCHECK(shown(*light, 3) > 4.0f && shown(*light, 0) < 0.03f);
        // On: once, by the curve of the method.
        CMCHECK(s.ed.setSequenceToneMap(*s.seq, true, color::ToneMap::MaxRgb).ok());
        const auto mapped = s.frame();
        float expect[3] = {shown(*light, 3, 0), shown(*light, 3, 1), shown(*light, 3, 2)};
        color::toneMapRgb(color::ToneMap::MaxRgb, expect);
        CMCHECK(near(shown(*mapped, 3), expect[0], 0.003) && shown(*mapped, 3) <= 1.0f);
        // Undo goes back through all of it.
        CMCHECK(s.ed.undo() && s.ed.undo() && s.ed.undo());
        CMCHECK(ops::meanAbsDiff(*s.frame(), *before) < 1e-6f && s.seq->toneMapMedia && s.project->panel.interpret.empty());
        CMCHECK(!s.ed.setMediaColorSpace({s.path()}, "no such space").ok());
    }
}

CMTEST(color_the_card_and_the_processor_agree) {
    const std::string path = flatFile("agree.mov");
    if (path.empty() || !gpu::defaultDevice()) return;
    Shot s(path);
    CMCHECK(s.ed.setMediaColorSpace({s.path()}, "vlog-vgamut").ok());
    for (const auto& [on, how] : {std::pair{true, color::ToneMap::Filmic}, std::pair{true, color::ToneMap::HuePreserving}, std::pair{true, color::ToneMap::MaxRgb}, std::pair{false, color::ToneMap::MaxRgb}}) {
        CMCHECK(s.ed.setSequenceToneMap(*s.seq, on, how).ok());
        const auto a = s.frame(RenderBackend::Cpu), b = s.frame(RenderBackend::Gpu);
        for (int i = 0; i < 4; ++i) CMCHECK(near(shown(*a, i), shown(*b, i), 0.001 + shown(*a, i) * 0.001));
    }
}

CMTEST(color_settings_are_kept_and_old_projects_stay_as_they_were) {
    const std::string path = flatFile("C0002.mov");
    if (path.empty()) return;
    std::ofstream(folder() / "C0002M01.XML") << "<Item name=\"CaptureGammaEquation\" value=\"s-log3-cine\"/>";
    Shot s(path);
    // A project from before: the camera's word is known and not followed.
    auto old = Project::fromJson(s.project->toJson());
    CMCHECK(old.ok() && !old.value()->panel.detectColor && old.value()->media.probe(s.path()).value().colorSpace == "rec709");
    CMCHECK(old.value()->media.probe(s.path()).value().fileColorSpace == "slog3-sgamut3cine");
    CMCHECK(s.project->toJson().dump(0).find("tone") == std::string::npos);
    const auto before = s.frame();
    CMCHECK(s.ed.setDetectColor(true).ok());
    CMCHECK(s.project->media.probe(s.path()).value().colorSpace == "slog3-sgamut3cine");
    CMCHECK(ops::meanAbsDiff(*s.frame(), *before) > 0.02f);
    CMCHECK(s.ed.setSequenceToneMap(*s.seq, false, color::ToneMap::HuePreserving).ok() && s.ed.setMediaColorSpace({s.path()}, "rec709").ok());
    CMCHECK(ops::meanAbsDiff(*s.frame(), *before) < 1e-6f);  // the hand goes before the camera
    auto again = Project::fromJson(s.project->toJson());
    CMCHECK(again.ok());
    if (!again) return;
    const Sequence& seq = *again.value()->sequences.front();
    CMCHECK(!seq.toneMapMedia && seq.toneMethod == color::ToneMap::HuePreserving && again.value()->panel.detectColor);
    CMCHECK(again.value()->media.probe(s.path()).value().colorSpace == "rec709" && again.value()->panel.interpret.at(s.path()).colorSpace == "rec709");
    // Its frames are not copied into an export as they are coded.
    CMCHECK(s.ed.setMediaColorSpace({s.path()}, "").ok());
    Renderer::ExportOptions eo;
    eo.encode.videoCodec = "prores_ks";
    eo.encode.withAudio = false;
    eo.encode.videoBitrate = 0;
    eo.encode.hardware = HardwareMode::Off;
    Renderer r(*s.project);
    CMCHECK(r.exportSequence(*s.seq, (folder() / "out.mov").string(), eo).ok() && r.lastExportStats().copied == 0);
    std::error_code ec;
    fs::remove(folder() / "C0002M01.XML", ec);
}

CMTEST(color_a_proxy_is_read_as_its_original) {
    const std::string path = flatFile("whole.mov"), small = flatFile("small.mp4", "mpeg4");
    if (path.empty() || small.empty()) return;
    Shot s(path);
    s.project->media.setProxy(s.path(), small);
    s.project->media.setUseProxies(true);
    CMCHECK(s.ed.setMediaColorSpace({s.path()}, "slog3-sgamut3cine").ok());
    CMCHECK(near(shown(*s.frame(RenderBackend::Cpu, true), 1), shown(*s.frame(), 1), 0.004));
    CMCHECK(near(shown(*s.frame(RenderBackend::Cpu, true), 2), shown(*s.frame(), 2), 0.01));
}

CMTEST(color_an_hdr_file_keeps_the_light_over_white) {
    const std::string path = flatFile("for-hdr.mov");
    if (path.empty()) return;
    Shot s(path);
    CMCHECK(s.ed.setMediaColorSpace({s.path()}, "slog3-sgamut3cine").ok() && s.ed.setSequenceToneMap(*s.seq, false, color::ToneMap::Filmic).ok());
    const auto light = s.frame();
    for (const char* kind : {"hlg", "pq"}) {
        Renderer::ExportOptions eo;
        eo.encode.videoCodec = "hevc";
        eo.encode.hardware = HardwareMode::Off;
        eo.encode.withAudio = false;
        eo.encode.crf = 8;
        ExportJobRequest req;
        req.extras = Json::object();
        req.extras["hdr"] = kind;
        ExportFormat f;
        f.codec = "hevc";
        CMCHECK(applyPageSettings(req, f, eo.encode).ok() && eo.encode.hdr() && eo.encode.bitDepth == 10);
        f.codec = "h264";
        EncodeSettings other;
        CMCHECK(!applyPageSettings(req, f, other).ok());
        const std::string out = (folder() / (std::string(kind) + ".mp4")).string();
        Renderer r(*s.project);
        auto made = r.exportSequence(*s.seq, out, eo);
        if (!made && !kGplEncodersByDefault) return;  // no encoder here
        CMCHECK(made.ok());
        if (!made) return;
        auto back = openMediaReader(out);
        CMCHECK(back.ok());
        if (!back) return;
        const MediaInfo& i = back.value()->info();
        CMCHECK(i.colorPrimaries == "bt2020" && i.colorTransfer == (std::string(kind) == "pq" ? "smpte2084" : "arib-std-b67") && i.bitDepth == 10);
        CMCHECK(i.colorSpace == std::string("rec2100-") + kind);
        back.value()->setColor({"", false, color::ToneMap::None});
        auto frame = back.value()->videoFrame(Time{});
        CMCHECK(frame.ok());
        if (!frame) return;
        const double most = std::string(kind) == "pq" ? 1e9 : 12.0 / (std::exp((0.75 - 0.55991073) / 0.17883277) + 0.28466892);  // the top of HLG
        for (int step = 1; step < 4; ++step) CMCHECK(near(shown(*frame.value(), step), std::min(most, double(shown(*light, step))), 0.005 + shown(*light, step) * 0.04));
    }
}

CMTEST(color_through_the_c_api) {
    const std::string path = flatFile("api.mov");
    if (path.empty()) return;
    qd_project* p = qd_project_new("colour");
    CMCHECK(qd_project_detects_color(p) == 1);  // a new project follows the camera
    const qd_id seq = qd_sequence_add(p, "S", 256, 144, 25, 1);
    const char* files[] = {path.c_str()};
    CMCHECK(qd_media_import(p, files, 1, 0) != nullptr);
    const std::string item = Json::parse(qd_panel_json(p)).value().at("items").asArray().at(0).at("path").asString();
    const char* of[] = {item.c_str()};
    CMCHECK(qd_media_set_color_space(p, of, 1, "nlog-ngamut") == 1);
    CMCHECK(qd_media_interpret(p, item.c_str(), 24, 1, 0, 0) == 1);  // another rate leaves the colour as it is
    const Json one = Json::parse(qd_panel_json(p)).value().at("items").asArray().at(0);
    CMCHECK(one.at("colorOverride").asString() == "nlog-ngamut" && one.at("colorSpace").asString() == "nlog-ngamut" && one.at("fileColorSpace").asString() == "rec709");
    const char* method = nullptr;
    CMCHECK(qd_sequence_tone_map(p, seq, &method) == 1 && std::string(method) == "channel");
    CMCHECK(qd_sequence_set_tone_map(p, seq, 0, "hue") == 1 && qd_sequence_tone_map(p, seq, &method) == 0 && std::string(method) == "hue");
    CMCHECK(qd_sequence_set_tone_map(p, seq, 1, "none") == 0);
    CMCHECK(qd_undo(p) == 1 && qd_sequence_tone_map(p, seq, &method) == 1);
    CMCHECK(Json::parse(qd_media_color_spaces_json()).value().asArray().size() == color::mediaSpaces().size());
    qd_project_free(p);
}
#endif
