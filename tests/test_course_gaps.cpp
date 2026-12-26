// What the interface course showed and the program did not have: see-through GIF, APNG and ProRes, a sound file for each
// channel, tab stops and tsume, a layer pinned to another one, and Motion's own crop.
#include <cmath>
#include <filesystem>
#include <functional>
#include <set>
#include <string>

#include "qd/graph/NodeGraph.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "qd/media/Palette.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"
#include "qd/text/Text.h"
#include "test_must.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define CGTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define CGCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
std::string out(const char* name) {
    const fs::path d = fs::temp_directory_path() / "qd_course_gaps";
    std::error_code ec;
    fs::create_directories(d, ec);
    return (d / name).string();
}

// A square in the middle of a frame of 320 x 180 and nothing round it, for a second.
struct Square {
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    SequencePtr seq;
    ClipPtr clip;
    NodePtr shape;
    explicit Square(Color fill = Color(0.8f, 0.1f, 0.1f, 1)) {
        seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
        seq->background = Color(0, 0, 1, 1);
        auto v = ed.addTrack(*seq, TrackType::Video).value();
        auto g = std::make_shared<NodeGraph>();
        shape = NodeRegistry::instance().create("shape.draw");
        shape->setVec2("position", {160, 90});
        shape->setVec2("size", {100, 100});
        shape->setColor("fill", fill);
        g->setOutput(g->add(shape));
        clip = ed.addGeneratorClip(*seq, v->id, g, Rational(0), Rational(1), "Square").value();
    }
};
}  // namespace

CGTEST(a_file_keeps_what_is_see_through) {
    for (const auto& [codec, profile, container, name] : {std::tuple{"gif", "", "gif", "a.gif"}, std::tuple{"apng", "", "apng", "a.png"}, std::tuple{"prores_ks", "4444", "mov", "a.mov"}}) {
        for (const bool alpha : {true, false}) {
            Square s;
            Renderer r(*s.project);
            Renderer::ExportOptions o;
            o.encode.videoCodec = codec, o.encode.profile = profile, o.encode.container = container;
            o.encode.withAudio = false;
            o.encode.alpha = alpha;
            o.rangeEnd = Rational(4, 25);
            const std::string path = out(name);
            const auto done = r.exportSequence(*s.seq, path, o);
            if (!done) std::printf("  %s: %s\n", codec, done.error().message.c_str());
            CGCHECK(done.ok());
            auto reader = openMediaReader(path);
            CGCHECK(reader.ok());
            if (!reader) continue;
            auto frame = reader.value()->videoFrame(Rational(2, 25));
            CGCHECK(frame.ok());
            if (!frame) continue;
            const Color mid = frame.value()->pixel(160, 90), corner = frame.value()->pixel(10, 10);
            if (std::fabs(corner.a - (alpha ? 0 : 1)) > 0.02f || mid.a < 0.98f) std::printf("  %s alpha %d: middle %.2f %.2f %.2f %.2f corner %.2f %.2f %.2f %.2f\n", codec, alpha, mid.r, mid.g, mid.b, mid.a, corner.r, corner.g, corner.b, corner.a);
            CGCHECK(mid.a > 0.98f && mid.r > 0.6f && mid.b < 0.2f);
            CGCHECK(alpha ? corner.a < 0.02f : corner.a > 0.98f && corner.b > 0.9f);  // the background, as before
        }
    }
}

CGTEST(a_gif_has_colours_of_its_own) {
    // A slow ramp between two close colours: with the same 256 colours for every picture it came out in a handful of steps.
    constexpr int w = 256, h = 16;
    std::vector<uint8_t> px(std::size_t(w * h * 4));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = px.data() + (y * w + x) * 4;
            p[0] = uint8_t(x), p[1] = uint8_t(120), p[2] = uint8_t(255 - x), p[3] = x < 128 ? 255 : 0;
        }
    const Indexed whole = indexColours(px.data(), w, h, w * 4, false), half = indexColours(px.data(), w, h, w * 4, true);
    double off = 0;
    for (int i = 0; i < w * h; ++i) {
        const uint32_t c = whole.palette[whole.pixels[std::size_t(i)]];
        off += std::abs(int(c >> 16 & 255) - px[std::size_t(i) * 4]);
    }
    CGCHECK(off / (w * h) < 5);
    CGCHECK(whole.palette[kNothing] == 0 && std::ranges::count(whole.pixels, kNothing) == 0);
    CGCHECK(half.pixels[200] == kNothing && half.pixels[10] != kNothing);
}

CGTEST(each_channel_goes_into_a_file_of_its_own) {
    CGCHECK(channelPath("/a.b/song.wav", 0, 2) == "/a.b/song_L.wav" && channelPath("/a.b/song", 1, 2) == "/a.b/song_R" && channelPath("s.wav", 3, 6) == "s_LFE.wav");
    const std::string tone = out("two.wav");
    EncodeSettings es;
    es.audioOnly = true;
    es.audioCodec = "pcm_s16le";
    es.audioFormat = AudioFormat{48000, 2};
    {
        auto w = createMediaWriter(tone, es);
        CGCHECK(w.ok());
        if (!w) return;
        AudioBuffer a(48000, 2);
        for (std::size_t i = 0; i < a.frames(); ++i) a.data()[i * 2] = 0.5f, a.data()[i * 2 + 1] = -0.25f;
        MUST(w.value()->writeAudio(a));
        MUST(w.value()->finish());
    }
    ProjectPtr project = std::make_shared<Project>();
    Editor ed{project};
    auto seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
    auto t = ed.addTrack(*seq, TrackType::Audio).value();
    MUST(ed.addMediaClip(*seq, t->id, tone, Rational(0), Rational(0), Rational(1)).ok());
    Renderer r(*project);
    Renderer::ExportOptions o;
    o.encode = es;
    o.encode.separateChannels = true;
    CGCHECK(r.exportSequence(*seq, out("song.wav"), o).ok());
    for (const auto& [name, level] : {std::pair{"song_L.wav", 0.5f}, std::pair{"song_R.wav", -0.25f}}) {
        auto one = openMediaReader(out(name));
        CGCHECK(one.ok());
        if (!one) continue;
        CGCHECK(one.value()->info().channels == 1);
        auto a = one.value()->audio(Rational(1, 2), 100, AudioFormat{48000, 1});
        CGCHECK(a.ok() && std::fabs(a.value().data()[50] - level) < 0.01f);
    }
}

CGTEST(tabs_stand_under_one_another_and_letters_come_closer) {
    text::TextStyle st;
    st.family = "Noto Sans";
    st.size = 40;
    st.align = text::Align::Left;
    st.tab = 300;
    st.text = "a\tb\nwide\tb";
    const auto l = text::layout(st);
    CGCHECK(l.ok());
    if (!l) return;
    std::vector<float> second;  // where the letter after each tab stands
    for (const auto& g : l.value().glyphs)
        if ((g.paragraph == 0 && g.cluster == 2) || (g.paragraph == 1 && g.cluster == 5)) second.push_back(g.x);
    CGCHECK(second.size() == 2 && std::fabs(second[0] - second[1]) < 0.5f && second[0] >= 299);
    st.text = "HHHH";
    st.tab = 0;
    const float wide = text::layout(st).value().width;
    st.tsume = 1;
    const float close = text::layout(st).value().width;
    CGCHECK(close < wide * 0.95f && close > wide * 0.5f);
    st.text = "سلام";
    const float joined = text::layout(st).value().width;
    st.tsume = 0;
    CGCHECK(joined == text::layout(st).value().width);  // letters that join are not pulled over one another
}

CGTEST(a_layer_goes_along_with_the_one_it_is_pinned_to) {
    NodeGraph g;
    NodePtr box = NodeRegistry::instance().create("shape.draw"), plate = NodeRegistry::instance().create("shape.draw");
    box->setVec2("position", {500, 500}), box->setVec2("size", {200, 100});
    plate->setVec2("position", {500, 500}), plate->setVec2("size", {240, 140});
    g.add(box), g.add(plate);
    plate->param("pin_to").s = std::to_string(box->id());
    plate->setVec2("pin_from", {400, 450}), plate->setVec2("pin_upto", {600, 550});
    RenderContext ctx;
    const auto seen = [&] { return plate->drawnBox(g.contextOf(plate->id(), ctx)).value(); };
    const auto near = [](const std::array<float, 4>& a, std::array<float, 4> b) { for (int i = 0; i < 4; ++i) if (std::fabs(a[std::size_t(i)] - b[std::size_t(i)]) > 0.1f) return false; return true; };
    plate->setFloat("pin_edges", 15);
    CGCHECK(near(seen(), {380, 430, 620, 570}));
    box->setVec2("size", {400, 100});  // the words got longer: so does the plate behind them
    CGCHECK(near(seen(), {280, 430, 720, 570}));
    plate->setFloat("pin_edges", 4);  // the right edge alone: it moves and keeps its size
    CGCHECK(near(seen(), {480, 430, 720, 570}));
    ctx.quality = 0.5f;
    CGCHECK(near(seen(), {240, 215, 360, 285}));
    // One pinned to the other in a ring ends, and one whose layer is gone stays where it was put.
    box->param("pin_to").s = std::to_string(plate->id()), box->setFloat("pin_edges", 15);
    (void)seen();
    ctx.quality = 1;
    plate->param("pin_to").s = "12345";
    CGCHECK(near(seen(), {380, 430, 620, 570}));
}

CGTEST(motion_takes_a_side_off_the_clip) {
    Square s;
    s.shape->setVec2("size", {320, 180});
    MUST(s.ed.modifyClip(*s.seq, s.clip->id, "crop", [](Clip& c) {
        c.motion.cropSide("cropLeft")->set(25);
        c.motion.cropSide("cropBottom")->set(50);
    }).ok());
    CGCHECK(ClipMotion{}.cropSide("left") == nullptr);
    Renderer r(*s.project);
    for (const RenderBackend b : {RenderBackend::Cpu, RenderBackend::Auto}) {
        RenderSettings rs;
        rs.backend = b;
        const auto frame = r.renderFrame(*s.seq, Rational(0), rs);
        CGCHECK(frame.ok());
        if (!frame) continue;
        const auto red = [&](int x, int y) { return frame.value()->pixel(x, y).b < 0.5f; };
        CGCHECK(!red(70, 40) && red(90, 40) && red(310, 80) && !red(200, 100));
    }
    // Kept in the project, and a clip without it says nothing about it.
    const Json j = s.project->toJson();
    CGCHECK(j.dump(0).find("cropLeft") != std::string::npos && j.dump(0).find("cropRight") == std::string::npos);
    auto again = Project::fromJson(j);
    CGCHECK(again.ok() && again.value()->sequences[0]->videoTracks[0]->clips[0]->motion.crop[3].valueAt(Rational(0)) == 50);
}
