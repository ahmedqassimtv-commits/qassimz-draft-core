// What the interface course showed and the program did not have: see-through GIF, APNG and ProRes, a sound file for each
// channel, tab stops and tsume, a layer pinned to another one, and Motion's own crop.
#include <cmath>
#include <filesystem>
#include <functional>
#include <set>
#include <string>

#include "qassimz/draft.h"
#include "qd/graph/NodeGraph.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "qd/media/Palette.h"
#include "qd/project/Project.h"
#include "qd/project/Search.h"
#include "qd/render/Renderer.h"
#include "qd/text/Spans.h"
#include "qd/text/Text.h"
#include "test_must.h"
#include "../apps/filmdraft-2027/ui/SpeedRamp.h"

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
    explicit Square(Vec2 size = {100, 100}, Color fill = Color(0.8f, 0.1f, 0.1f, 1)) {
        seq = project->addSequence("S", 320, 180, FrameRate{Rational(25)});
        seq->background = Color(0, 0, 1, 1);
        auto v = ed.addTrack(*seq, TrackType::Video).value();
        auto g = std::make_shared<NodeGraph>();
        shape = NodeRegistry::instance().create("shape.draw");
        shape->setVec2("position", {160, 90});
        shape->setVec2("size", size);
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
    Square s({320, 180});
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

CGTEST(words_are_found_all_over_the_project) {
    CGCHECK(plainWords("\u0623\u0647\u0644\u0627\u064b Caf\u00c9") == "\u0627\u0647\u0644\u0627 caf\u00e9");
    Square s;
    auto title = NodeRegistry::instance().create("fx.generate.text");
    title->param("text").s = "Welcome to the \u0627\u0644\u0642\u0627\u0647\u0631\u0629";
    MUST(s.ed.modifyClip(*s.seq, s.clip->id, "words", [&](Clip& c) { c.generator->setOutput(c.generator->add(title)); }).ok());
    Marker m;
    m.time = Rational(1, 2), m.name = "Beat", m.comment = "welcome drop";
    s.seq->markers.push_back(m);
    s.project->panel.items.push_back({.id = 7, .path = "/none/Welcome home.mp4", .name = "Welcome home.mp4"});
    const auto all = searchProject(*s.project, "WELCOME");
    CGCHECK(all.size() == 3);
    if (all.size() != 3) return;
    CGCHECK(all[0].kind == Found::Kind::Text && all[0].clip == s.clip->id && all[1].kind == Found::Kind::Marker && all[1].time == 0.5 && all[1].where == "welcome drop" && all[2].item == 7);
    CGCHECK(searchProject(*s.project, "\u0642\u0627\u0647\u0631\u0647 welcome").size() == 1);  // any order, and either shape of the last letter
    CGCHECK(searchProject(*s.project, "  ").empty() && searchProject(*s.project, "square").size() == 1 && searchProject(*s.project, "welcome nowhere").empty());
}

// ---------------------------------------------------------------- the speed line
namespace {
double frames(const fd::speed::Ramp& r) {
    double all = 0;
    for (std::size_t i = 0; i < r.parts.size(); ++i) all += r.parts[i].speed * r.parts[i].length + (i < r.joints.size() ? r.mean(i) * r.joints[i].length : 0);
    return all;
}
TimeRemapCurve curveOf(const fd::speed::Ramp& r) {
    TimeRemapCurve c;
    const auto t = [](double v) { return Rational(std::llround(v * 1e6), 1000000); };
    for (const auto& k : r.keys()) c.keys.push_back({t(k.at), t(k.speed), k.ramp, float(k.bend)});
    c.normalize();
    return c;
}
}  // namespace

CGTEST(a_speed_line_plays_the_same_frames) {
    using fd::speed::Ramp;
    const auto close = [](double a, double b) { return std::fabs(a - b) < 1e-3; };
    Ramp r = Ramp::of({}, 1, 10);
    CGCHECK(r.add(4) == 0 && r.add(4) == -1 && r.parts.size() == 2);
    r.setSpeed(1, 0.5);  // the second part at half speed: 6 seconds take 12
    CGCHECK(close(r.length(), 16) && close(frames(r), 10));
    r.pull(0, true, 6);  // and a ramp of two seconds into it
    CGCHECK(close(r.jointAt(0), 4) && close(r.joints[0].length, 2) && close(frames(r), 10));
    CGCHECK(close(r.speedAt(5), 0.75) && r.partAt(4.5) == 0 && r.partAt(5.5) == 1);
    r.pull(0, false, 3);
    CGCHECK(close(r.jointAt(0), 3) && close(frames(r), 10));
    r.joints[0].bend = 1;
    // What the engine plays of it, and that it reads back as it was.
    for (const double bend : {0.0, 0.6, 1.0}) {
        r.joints[0].bend = bend;
        const TimeRemapCurve c = curveOf(r);
        CGCHECK(close(c.offsetSeconds(r.length()), 10) && close(c.offsetAt(Rational(std::llround(r.length() * 1e6), 1000000)).toDouble(), 10));
        CGCHECK(close(c.speedSeconds(3.5), r.speedAt(3.5)));
        const TimeRemapCurve half = c.slice(Rational(35, 10), Rational(9));  // cut inside the ramp
        CGCHECK(std::fabs(half.offsetSeconds(2) - (c.offsetSeconds(5.5) - c.offsetSeconds(3.5))) < 0.02);
        std::vector<fd::speed::Key> keys;
        for (const auto& k : r.keys()) keys.push_back(k);
        const Ramp again = Ramp::of(keys, 1, r.length());
        CGCHECK(again.parts.size() == 2 && close(again.joints[0].length, r.joints[0].length) && again.joints[0].bend == bend);
    }
    const double before = r.length();
    r.slide(0, 1);
    CGCHECK(close(frames(r), 10) && r.length() < before);
    r.hold(0, 2);
    CGCHECK(r.parts.size() == 3 && r.parts[1].speed == 0 && close(frames(r), 10));
    r.setSpeed(0, 2);
    CGCHECK(close(frames(r), 10));
    while (!r.joints.empty()) r.remove(0);
    CGCHECK(r.parts.size() == 1 && close(frames(r), 10));
    CGCHECK(fd::speed::speedOf(fd::speed::heightOf(1)) == 1 && close(fd::speed::speedOf(fd::speed::heightOf(0.3)), 0.3));
}

CGTEST(a_keyframe_is_moved_and_its_curve_shaped) {
    qd_project* p = qd_project_new("keys");
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1), track = qd_track_add(p, seq, 0);
    const qd_id clip = qd_clip_add_adjustment(p, seq, track, 0, 4, "a");
    CGCHECK(seq && track && clip);
    if (!clip) return;
    for (const auto& [t, v] : {std::pair{0.0, 0.0}, std::pair{1.0, 0.8}, std::pair{3.0, 1.0}}) CGCHECK(qd_clip_set_motion(p, seq, clip, "opacity", v, 0, t, 0) == 1);
    const auto keys = [&] { return Json::parse(qd_clip_curve_json(p, seq, clip, 0, "opacity")).value(); };
    CGCHECK(keys().size() == 3);
    CGCHECK(qd_keyframe_move(p, seq, clip, 0, "opacity", 1, 2) == 1 && keys().asArray()[1].at("time").asNumber() == 2);
    CGCHECK(qd_keyframe_move(p, seq, clip, 0, "opacity", 1, 2) == 0);  // nothing there any more
    CGCHECK(qd_keyframe_set_kind(p, seq, clip, 0, "opacity", 2, 2) == 1);
    // Through the middle one at one speed: (1 - 0) / 3 a second on both sides.
    const Json k = keys();
    const auto ease = [&](int i, int n) { return k.asArray()[std::size_t(i)].at("ease").asArray()[std::size_t(n)].asNumber(); };
    const double before = (1 - ease(0, 3)) * 0.8 / ((1 - ease(0, 2)) * 2), after = ease(1, 1) * 0.2 / (ease(1, 0) * 1);
    CGCHECK(std::fabs(before - 1.0 / 3) < 1e-4 && std::fabs(after - 1.0 / 3) < 1e-4);
    const double shape[4] = {0.9, 0, 1, 0.5};
    CGCHECK(qd_keyframe_ease(p, seq, clip, 0, "opacity", 0, shape) == 1 && std::fabs(keys().asArray()[0].at("ease").asArray()[0].asNumber() - 0.9) < 1e-6);
    CGCHECK(qd_keyframe_set_kind(p, seq, clip, 0, "opacity", 0, 3) == 0);
    qd_project_free(p);
}

CGTEST(the_transform_effect_smears_a_move_and_mirrors_its_edges) {
    Image picture(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) picture.setPixel(x, y, x < 32 ? Color(1, 0, 0, 1) : Color(0, 1, 0, 1));
    const ConstImagePtr in = std::make_shared<Image>(picture);
    NodePtr t = NodeRegistry::instance().create("filter.transform");
    t->setVec2("anchor", {32, 32});
    t->param("position").v2.setKeyframe(Rational(0), {32, 32});
    t->param("position").v2.setKeyframe(Rational(1), {32 + 25 * 20, 32});  // twenty pixels a frame
    RenderContext ctx;
    ctx.width = ctx.height = 64;
    ctx.rate = FrameRate{Rational(25)};
    ctx.time = Rational(0);
    const auto at = [&](int x) { return t->process(ctx, std::span(&in, 1))->pixel(x, 32); };
    CGCHECK(at(20).r > 0.99f && at(30).r > 0.99f);  // it stands where it is, and is sharp
    t->param("position").v2.clearKeyframes();
    t->setVec2("position", {52, 32});
    CGCHECK(at(5).a < 0.01f);
    t->setFloat("edges", 1);
    CGCHECK(at(5).a > 0.99f && at(5).r > 0.99f && at(19).a > 0.98f && at(20).a > 0.98f);
    t->param("position").v2.setKeyframe(Rational(0), {32 - 250, 32});
    t->param("position").v2.setKeyframe(Rational(1), {32 + 250, 32});
    ctx.time = Rational(1, 2);
    t->setFloat("shutter", 180);  // half a frame: ten pixels round the middle
    const Color edge = at(32), off = at(20);
    CGCHECK(edge.r > 0.3f && edge.g > 0.3f && edge.a > 0.99f && off.r > 0.99f);
}

// Kerning belongs to a pair of letters: it moves what follows, the caret's places tell where every letter stands, in either
// direction of reading, and it stays with its letters when the text changes.
CGTEST(text_kerning_is_between_two_letters) {
    text::TextStyle st;
    st.text = "AVA\nBo ";
    st.family = "Noto Sans";
    st.size = 100;
    st.align = text::Align::Left;
    const auto plain = text::layout(st);
    CGCHECK(plain.ok());
    if (!plain) return;
    CGCHECK(plain.value().spots.size() == 8);  // seven letters, the line break among them, and the end
    st.kern = {{0, -200.0f}};
    const auto tight = text::layout(st);
    CGCHECK(tight.ok() && std::fabs(plain.value().spots[1].first[0].x - tight.value().spots[1].first[0].x - 20) < 0.01f);
    CGCHECK(tight.ok() && std::fabs(plain.value().spots[2].first[0].x - tight.value().spots[2].first[0].x - 20) < 0.01f);
    CGCHECK(tight.ok() && std::fabs(plain.value().spots[4].first[0].x - tight.value().spots[4].first[0].x) < 0.01f);  // the other line
    const auto& s = plain.value().spots;
    CGCHECK(s[4].first[0].y > s[0].first[0].y && s[4].first[0].x < 1 && s[7].first[0].x > s[6].first[0].x);  // the space at the end has its room
    CGCHECK(s[3].first[0].x >= s[2].second[0].x - 0.01f);  // the break stands where its line ends
    text::TextStyle ar;
    ar.text = "دار";
    ar.size = 100;
    ar.kern = {{0, 300.0f}};
    const auto right = text::layout(ar);
    ar.kern.clear();
    const auto rest = text::layout(ar);
    CGCHECK(right.ok() && rest.ok() && right.value().spots.size() == 4);
    if (right && rest) {
        const auto &a = right.value().spots, &b = rest.value().spots;
        CGCHECK(a[0].first[0].x > a[1].first[0].x && a[2].first[0].x > a[3].first[0].x);
        CGCHECK(std::fabs((a[0].first[0].x - a[1].first[0].x) - (b[0].first[0].x - b[1].first[0].x) - 30) < 0.01f);
    }
    CGCHECK(text::kernMoved("0:-40;3:25", "AVon", "AVXon") == "0:-40;4:25");
    CGCHECK(text::kernMoved("0:-40;2:25", "AVon", "on") == "0:25");
    CGCHECK(text::kernText(text::kernFrom("2:-12.5;7:30")) == "2:-12.5;7:30");
}

// Words inside a text that look different: larger ones make room above their line, another colour stays with its letters, and
// the setting is kept, told apart and taken back.
CGTEST(text_has_words_of_another_look) {
    text::TextStyle st;
    st.text = "one two";
    st.family = "Noto Sans";
    st.size = 60;
    const auto plain = text::layout(st);
    st.spans = {{4, 7, {}, 0, -1, 2.0f, 0, Color(1, 0, 0, 1)}};
    const auto mixed = text::layout(st);
    CGCHECK(plain.ok() && mixed.ok());
    if (!plain || !mixed) return;
    const auto wide = [](const text::Layout& l, size_t i) { return l.spots[i].second[0].x - l.spots[i].first[0].x; };
    CGCHECK(std::fabs(wide(mixed.value(), 4) - 2 * wide(plain.value(), 4)) < 0.1f && std::fabs(wide(mixed.value(), 0) - wide(plain.value(), 0)) < 0.1f);
    CGCHECK(mixed.value().height > plain.value().height * 1.8f);
    const auto drawn = text::render(st);
    CGCHECK(drawn.ok());
    if (drawn) {
        size_t red = 0, white = 0;
        const Image& im = drawn.value();
        for (size_t i = 0; i < size_t(im.width()) * size_t(im.height()); ++i) {
            const float* px = im.data() + i * 4;
            if (px[3] < 0.99f) continue;
            red += px[0] > 0.99f && px[1] < 0.01f, white += px[1] > 0.99f;
        }
        CGCHECK(red > white && white > 100);
    }
    const std::string one = text::lookSet("", 2, 6, "size", Json(80.0));
    const std::string two = text::lookSet(one, 4, 9, "weight", Json(4.0));
    CGCHECK(text::looksFrom(two).size() == 3 && text::lookAt(two, 5, "size").asNumber() == 80 && text::lookAt(two, 5, "weight").asNumber() == 4 && text::lookAt(two, 7, "size").isNull());
    CGCHECK(text::lookSet(text::lookSet(two, 0, 99, "size", Json()), 0, 99, "weight", Json()).empty());
    CGCHECK(text::looksFrom(text::looksMoved(one, "ab1234cd", "Xab1234cd"))[0].from == 3);
    CGCHECK(text::looksFrom(text::looksMoved(one, "ab1234cd", "ab12345cd"))[0].to == 7);  // written at its end: like it
    CGCHECK(text::looksMoved(one, "ab1234cd", "abcd").empty());
}
