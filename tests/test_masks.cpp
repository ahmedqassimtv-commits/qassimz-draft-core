// Masks and Color Mode: a mask chooses what its outline or its colour says and the effect stays inside it; each control
// of the grade moves what its name says; the processor and the graphics card agree.
#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <vector>

#include "qassimz/draft.h"
#include "qd/color/Grade.h"
#include "qd/core/Json.h"
#include "qd/effects/Mask.h"
#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/timeline/Timeline.h"

using namespace qd;
using grade::Rgb;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define MTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define MCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
bool near(double a, double b, double by = 1e-3) { return std::fabs(a - b) <= by; }
double luma(Rgb c) { return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b; }
Rgb graded(const grade::ModePart& p, Rgb c, std::size_t where = 0) {
    grade::ModePart parts[grade::kModeParts];
    parts[where] = p;
    std::vector<float> t(grade::kModeParts * grade::kModeSize);
    grade::pack(parts, t.data());
    return grade::mode(t.data(), c);
}
RenderContext context(int w, int h, float quality = 1) {
    RenderContext c;
    c.width = w, c.height = h, c.quality = quality;
    return c;
}
ImagePtr noisy(int w, int h) {
    std::mt19937 r(7);
    std::uniform_real_distribution<float> u(0, 1);
    auto i = std::make_shared<Image>(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) i->setPixel(x, y, {u(r) * float(x) / float(w), u(r), u(r) * float(y) / float(h), 1});
    return i;
}
double apart(const Image& a, const Image& b) {
    double worst = 0;
    for (std::size_t i = 0; i < a.pixelCount() * 4; ++i) worst = std::max(worst, double(std::fabs(a.data()[i] - b.data()[i])));
    return worst;
}
mask::Mask drawn(mask::Kind k, mask::Shape s, float feather = 0, float expansion = 0) {
    mask::Mask m;
    m.kind = k;
    m.shape.set(std::move(s));
    m.feather.set(feather);
    m.expansion.set(expansion);
    return m;
}
}  // namespace

MTEST(mask_outline_covers_its_area) {
    const auto r = mask::coverage(mask::rectangle({50, 40}, {20, 10}), 100, 80, 1, 0, 0);
    double sum = 0;
    for (const float v : *r) sum += v;
    MCHECK(near(sum, 800, 1));
    MCHECK((*r)[40 * 100 + 50] == 1 && (*r)[0] == 0);
    const auto e = mask::coverage(mask::ellipse({50, 40}, {30, 20}), 100, 80, 1, 0, 0);
    sum = 0;
    for (const float v : *e) sum += v;
    MCHECK(near(sum, 3.14159265 * 600, 12));
    // at half size the same mask covers a quarter of the pixels
    const auto half = mask::coverage(mask::rectangle({50, 40}, {20, 10}), 50, 40, 0.5f, 0, 0);
    sum = 0;
    for (const float v : *half) sum += v;
    MCHECK(near(sum, 200, 1));
}

MTEST(mask_feather_and_expansion_are_in_pixels) {
    const auto at = [](const auto& p, int x) { return (*p)[std::size_t(60 * 200 + x)]; };
    const auto wide = mask::coverage(mask::rectangle({100, 60}, {40, 30}), 200, 120, 1, 0, 10);
    MCHECK(at(wide, 148) > 0.99 && at(wide, 152) < 0.01);  // the edge at 140 went out by ten
    const auto small = mask::coverage(mask::rectangle({100, 60}, {40, 30}), 200, 120, 1, 0, -10);
    MCHECK(at(small, 128) > 0.99 && at(small, 132) < 0.01);
    const auto soft = mask::coverage(mask::rectangle({100, 60}, {40, 30}), 200, 120, 1, 20, 0);
    MCHECK(near((at(soft, 139) + at(soft, 140)) / 2, 0.5, 0.02) && at(soft, 128) > 0.99 && at(soft, 152) < 0.01);
    for (int x = 101; x < 199; ++x) MCHECK(at(soft, x) <= at(soft, x - 1) + 1e-6);
    // a very soft edge is drawn smaller: the middle of it is still where the outline is
    const auto huge = mask::coverage(mask::rectangle({100, 60}, {60, 900}), 200, 120, 1, 60, 0);
    MCHECK(near((at(huge, 159) + at(huge, 160)) / 2, 0.5, 0.03) && at(huge, 120) > 0.97 && at(huge, 196) < 0.03);
    for (int x = 101; x < 200; ++x) MCHECK(at(huge, x) <= at(huge, x - 1) + 1e-4);
    // an outline that runs past the edge of the picture does not soften along it
    const auto over = mask::coverage(mask::rectangle({0, 60}, {80, 200}), 200, 120, 1, 20, 0);
    MCHECK(at(over, 0) > 0.999 && at(over, 40) > 0.999);
}

MTEST(mask_list_joins_in_order) {
    const Image picture(100, 100, {0.2f, 0.2f, 0.2f, 1});
    std::vector<mask::Mask> m{drawn(mask::Kind::Rectangle, mask::rectangle({30, 50}, {20, 20})), drawn(mask::Kind::Rectangle, mask::rectangle({50, 50}, {20, 20}))};
    const auto at = [&](int x) { return mask::choice(m, {}, 1, picture)[std::size_t(50 * 100 + x)]; };
    MCHECK(at(20) == 1 && at(40) == 1 && at(60) == 1 && at(80) == 0);
    m[1].blend = mask::Blend::Subtract;
    MCHECK(at(20) == 1 && at(40) == 0 && at(60) == 0);
    m[1].blend = mask::Blend::Intersect;
    MCHECK(at(20) == 0 && at(40) == 1 && at(60) == 0);
    m[0].inverted = true;
    MCHECK(at(40) == 0 && at(60) == 1);
    m[0].enabled = m[1].enabled = false;
    MCHECK(!mask::any(m) && at(5) == 1);
    m[1].enabled = true;
    m[1].blend = mask::Blend::Subtract;
    m[1].opacity.set(50);
    MCHECK(near(at(50), 0.5) && at(5) == 1);
}

MTEST(mask_by_colour_follows_the_colour) {
    Image picture(2, 1);
    picture.setPixel(0, 0, {0.5f, 0.22f, 0.15f, 1});  // skin
    picture.setPixel(1, 0, {0.05f, 0.1f, 0.5f, 1});
    mask::Mask m;
    m.kind = mask::Kind::Hsl;
    m.key = {.hue = 15, .hueRange = 20, .hueSoft = 10};
    auto k = mask::choice({&m, 1}, {}, 1, picture);
    MCHECK(k[0] > 0.99 && k[1] < 0.01);
    m.inverted = true;
    k = mask::choice({&m, 1}, {}, 1, picture);
    MCHECK(k[0] < 0.01 && k[1] > 0.99);
}

MTEST(mask_keeps_an_effect_inside_and_is_saved) {
    const auto picture = noisy(120, 80);
    const NodePtr fx = NodeRegistry::instance().create("fx.color.mode");
    fx->setFloat("saturation", 0);
    auto m = drawn(mask::Kind::Ellipse, mask::ellipse({60, 40}, {30, 20}));
    m.shape.setKeyframe(Time(0), mask::ellipse({60, 40}, {30, 20}));
    m.shape.setKeyframe(Time(1), mask::ellipse({90, 40}, {30, 20}));
    m.name = "Face";
    fx->masks().push_back(m);
    const auto out = runMasked(*fx, context(120, 80), picture);
    const Color in = out->pixel(60, 40), was = picture->pixel(5, 5), outside = out->pixel(5, 5);
    MCHECK(near(in.r, in.g, 1e-4) && near(in.g, in.b, 1e-4));
    MCHECK(near(outside.r, was.r, 1e-6) && near(outside.g, was.g, 1e-6));
    RenderContext later = context(120, 80);
    later.time = Time(1);
    const Color gone = runMasked(*fx, later, picture)->pixel(40, 40);
    MCHECK(near(gone.g, picture->pixel(40, 40).g, 1e-6));  // it moved away from here
    const NodePtr back = nodeFromJson(fx->toJson());
    MCHECK(back && back->masks().size() == 1 && back->masks()[0].name == "Face" && back->masks()[0].id == m.id);
    MCHECK(back && apart(*runMasked(*back, context(120, 80), picture), *out) < 1e-5);
    // Another number of points: the outline changes at the keyframe instead of turning into something odd
    MCHECK(lerpValue(mask::ellipse({0, 0}, {1, 1}), mask::Shape{{{{{0, 0}, {}, {}}, {{1, 0}, {}, {}}, {{1, 1}, {}, {}}}}}, 0.5f).outlines[0].size() == 4);
    MCHECK(mask::shapeFrom("1,2;3").outlines.empty() && mask::shapeFrom("nan,1;2,3").outlines.empty());
}

MTEST(mask_travels_with_a_trimmed_clip) {
    auto m = drawn(mask::Kind::Rectangle, mask::rectangle({0, 0}, {1, 1}));
    m.shape.setKeyframe(Time(2), mask::rectangle({5, 0}, {1, 1}));
    m.feather.setKeyframe(Time(2), 4);
    m.shiftKeyframes(Time(-1));
    MCHECK(m.shape.keyframes()[0].time == Time(1) && m.feather.keyframes()[0].time == Time(1));
}

MTEST(color_mode_at_rest_is_the_picture) {
    const auto picture = noisy(64, 48);
    const NodePtr fx = NodeRegistry::instance().create("fx.color.mode");
    MCHECK(apart(*runMasked(*fx, context(64, 48), picture), *picture) == 0);
}

MTEST(color_mode_controls_do_what_they_say) {
    const Rgb grey{0.18f, 0.18f, 0.18f}, dark{0.01f, 0.01f, 0.01f}, light{0.7f, 0.7f, 0.7f}, red{0.5f, 0.1f, 0.08f};
    MCHECK(near(graded({.exposure = 1}, grey).g, 0.36, 1e-4));
    MCHECK(near(graded({.contrast = 2}, grey).g, 0.18, 2e-3) && graded({.contrast = 2}, dark).g < dark.g && graded({.contrast = 2}, light).g > light.g);
    MCHECK(graded({.contrast = 0.5f}, dark).g > dark.g && graded({.contrast = 0.5f}, light).g < light.g);
    MCHECK(near(graded({.contrast = 3}, {1, 1, 1}).g, 1, 1e-4));  // white stays white
    MCHECK(graded({.contrast = 2, .pivot = 0.2f}, grey).g < grey.g);
    MCHECK(graded({.black = 0.5f}, dark).g > dark.g && near(graded({.black = 0.5f}, light).g, light.g, 1e-4));
    const Rgb none = graded({.saturation = 0}, red);
    MCHECK(near(none.r, none.b, 1e-5) && near(luma(none), luma(red), 1e-5));
    const Rgb warm = graded({.balanceX = -0.1f, .balanceY = 0.2f}, grey);
    MCHECK(warm.r > grey.r && warm.b < grey.b && near(luma(warm), luma(grey), 1e-5));
    // shadows leave the light parts, highlights leave the dark ones, a range leaves both
    MCHECK(graded({.exposure = 1}, dark, 1).g > 1.5f * dark.g && near(graded({.exposure = 1}, light, 1).g, light.g, 1e-5));
    MCHECK(graded({.exposure = -1}, light, 2).g < 0.8f * light.g && near(graded({.exposure = -1}, dark, 2).g, dark.g, 1e-5));
    const grade::ModePart mid{.exposure = 1, .low = 0.4f, .high = 0.5f, .soft = 0.05f};
    MCHECK(near(graded(mid, grey, 3).g, 0.36, 1e-3) && near(graded(mid, dark, 3).g, dark.g, 1e-5) && near(graded(mid, light, 3).g, light.g, 1e-5));
}

MTEST(color_mode_shifts_one_colour) {
    Image picture(3, 1);
    picture.setPixel(0, 0, {0.5f, 0.05f, 0.05f, 1});
    picture.setPixel(1, 0, {0.05f, 0.05f, 0.5f, 1});
    picture.setPixel(2, 0, {0.2f, 0.2f, 0.2f, 1});
    const NodePtr fx = NodeRegistry::instance().create("fx.color.mode");
    fx->setFloat("hue1", 0);
    fx->setFloat("hue1Sat", -1);
    ConstImagePtr in = std::make_shared<Image>(picture);
    auto out = runMasked(*fx, context(3, 1), in);
    MCHECK(near(out->pixel(0, 0).r, out->pixel(0, 0).g, 0.01));
    MCHECK(near(out->pixel(1, 0).b, 0.5, 1e-3) && near(out->pixel(2, 0).g, 0.2, 1e-3));
    fx->setFloat("hue1Sat", 0);
    fx->setFloat("hue1Turn", 1);
    out = runMasked(*fx, context(3, 1), in);
    MCHECK(out->pixel(0, 0).g > 0.1f && near(out->pixel(1, 0).b, 0.5, 1e-3));  // red went to yellow
    fx->setFloat("turnOff", 1);
    MCHECK(near(runMasked(*fx, context(3, 1), in)->pixel(0, 0).g, 0.05, 1e-3));
    const auto hues = grade::mainHues({{0.5f, 0.05f, 0.05f}, {0.5f, 0.06f, 0.05f}, {0.05f, 0.05f, 0.4f}});
    MCHECK(hues.size() == 2 && (hues[0] < 10 || hues[0] > 350) && near(hues[1], 240, 6));
}

MTEST(color_mode_texture_smooths_skin_and_keeps_edges) {
    // A step from dark to light, with fine grain on both sides
    std::mt19937 r(3);
    std::normal_distribution<float> n(0, 0.02f);
    auto picture = std::make_shared<Image>(160, 80);
    for (int y = 0; y < 80; ++y)
        for (int x = 0; x < 160; ++x) {
            const float v = srgbToLinear((x < 80 ? 0.3f : 0.7f) + n(r));
            picture->setPixel(x, y, {v, v, v, 1});
        }
    const auto rough = [](const Image& i, int x0, int x1) {
        double s = 0, q = 0;
        int c = 0;
        for (int y = 10; y < 70; ++y)
            for (int x = x0; x < x1; ++x, ++c) {
                const double v = linearToSrgb(i.pixel(x, y).g);
                s += v, q += v * v;
            }
        return std::sqrt(std::max(q / c - s / c * s / c, 0.0));
    };
    const NodePtr fx = NodeRegistry::instance().create("fx.color.mode");
    fx->setFloat("texture", -100);
    fx->setFloat("textureSize", 4);
    const auto out = runMasked(*fx, context(160, 80), picture);
    MCHECK(rough(*out, 10, 50) < 0.35 * rough(*picture, 10, 50));
    double left = 0, right = 0;
    for (int y = 0; y < 80; ++y) left += linearToSrgb(out->pixel(77, y).g) / 80, right += linearToSrgb(out->pixel(82, y).g) / 80;
    MCHECK(right - left > 0.35);  // the edge is where it was, as steep as it was
    fx->setFloat("texture", 60);
    MCHECK(rough(*runMasked(*fx, context(160, 80), picture), 10, 50) > 1.5 * rough(*picture, 10, 50));
    fx->setFloat("texture", 0);
    fx->setFloat("sharpness", 50);
    MCHECK(rough(*runMasked(*fx, context(160, 80), picture), 10, 50) > 1.2 * rough(*picture, 10, 50));
    fx->setFloat("detailOff", 1);
    MCHECK(apart(*runMasked(*fx, context(160, 80), picture), *picture) == 0);
}

MTEST(grade_mode_and_masks_same_on_the_card) {
    const auto dev = gpu::defaultDevice();
    if (!dev) return;
    const auto picture = noisy(150, 90);
    const NodePtr fx = NodeRegistry::instance().create("fx.color.mode");
    for (const auto& [k, v] : {std::pair{"contrast", 1.4f}, std::pair{"exposure", 0.4f}, std::pair{"temperature", 20.f}, std::pair{"balanceX", 0.05f}, std::pair{"sh.saturation", 1.6f}, std::pair{"hi.tint", -20.f},
                               std::pair{"my.black", 0.2f}, std::pair{"my.exposure", -0.5f}, std::pair{"hue1", 20.f}, std::pair{"hue1Turn", 0.5f}, std::pair{"hue2", 200.f}, std::pair{"hue2Luma", 0.4f},
                               std::pair{"texture", -70.f}, std::pair{"sharpness", 40.f}, std::pair{"sharpnessThreshold", 0.05f}})
        fx->setFloat(k, v);
    const auto both = [&] {
        const auto ctx = context(150, 90);
        const auto up = dev->upload(*picture);
        const auto card = runMaskedGpu(*dev, *fx, ctx, *up);
        return card ? apart(dev->download(*card), *runMasked(*fx, ctx, picture)) : 1e9;
    };
    MCHECK(both() < 6e-3);
    fx->masks().push_back(drawn(mask::Kind::Ellipse, mask::ellipse({70, 45}, {40, 25}), 12, 3));
    MCHECK(both() < 6e-3);
    mask::Mask k;
    k.kind = mask::Kind::Hsl;
    k.key = {.hue = 120, .hueRange = 40, .hueSoft = 20};
    k.blend = mask::Blend::Subtract;
    fx->masks().push_back(k);
    MCHECK(both() < 6e-3);
    fx->masks()[1].blur = 4;
    fx->masks()[1].cleanBlack = 10;
    fx->masks()[1].cleanWhite = 80;
    fx->masks()[1].inverted = true;
    MCHECK(both() < 6e-3);
}

MTEST(mask_through_the_public_api) {
    qd_project* p = qd_project_new("Masks");
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1), v = qd_track_add(p, seq, QD_TRACK_VIDEO);
    qd_id ids[4]{};
    qd_clip_add_media_linked(p, seq, v, 0, QD_SOURCE_DIR "/tests/media/acceptance/clip-a.mp4", 0, 0, 1, ids, 4);
    const qd_id clip = ids[0], fx = qd_effect_add(p, seq, clip, "fx.color.mode");
    MCHECK(clip && fx);
    const auto info = [&] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":0}}";
        return Json(Json::parse(qd_bridge_call(p, q.c_str(), "project.read")).value().at("result"));
    };
    const double w = info().at("pictureWidth").asNumber(), h = info().at("pictureHeight").asNumber();
    MCHECK(w > 0 && h > 0);
    mask::Mask m = drawn(mask::Kind::Rectangle, mask::rectangle({float(w / 4), float(h / 2)}, {float(w / 4), float(h / 2)}));  // the left half
    m.name = "Left";
    Json list = Json::array();
    list.push(m.toJson());
    MCHECK(qd_effect_set_masks(p, seq, clip, fx, list.dump(0).c_str()) == 1);
    const Json got = info().at("effects").asArray().front().at("masks").asArray().front();
    MCHECK(got.at("name").asString() == "Left" && got.at("shapeNow").asString() == mask::shapeText(m.shape.staticValue()));
    std::vector<unsigned char> view(320 * 180);
    MCHECK(qd_mask_view(p, seq, clip, fx, 0, 0.1, 320, 180, view.data()) == 1);
    MCHECK(view[90 * 320 + 80] == 255 && view[90 * 320 + 240] == 0);
    MCHECK(qd_effect_set_masks(p, seq, clip, fx, "{}") == 0 && qd_effect_set_masks(p, seq, clip, fx, "[{\"kind\":\"pen\"}]") == 0 && qd_effect_set_masks(p, seq, clip, 5, "[]") == 0);
    int calls = 0;
    const std::string track = qd_mask_track(p, seq, clip, fx, m.id, 0, 0.4, 0, 0, [](double, void* n) { return ++*static_cast<int*>(n), 1; }, &calls);
    MCHECK(!track.empty() && calls >= 10);
    MCHECK(!info().at("effects").asArray().front().at("masks").asArray().front().at("shape").contains("keys"));  // it only looked
    MCHECK(qd_mask_take_track(p, seq, clip, fx, m.id, track.c_str()) == 1 && qd_mask_take_track(p, seq, clip, fx, m.id, "{}") == 0);
    MCHECK(info().at("effects").asArray().front().at("masks").asArray().front().at("shape").at("keys").asArray().size() == 11);
    MCHECK(qd_undo(p) == 1);
    MCHECK(!info().at("effects").asArray().front().at("masks").asArray().front().at("shape").contains("keys"));
    MCHECK(qd_clip_move(p, seq, clip, 2, 0) == 1 && qd_mask_take_track(p, seq, clip, fx, m.id, track.c_str()) == 0);  // it is elsewhere now
    MCHECK(qd_undo(p) == 1);
    double hues[6];
    MCHECK(qd_clip_main_hues(p, seq, clip, 0, hues, 6) >= 1);
    const double box[] = {w * 0.2, h * 0.2, w * 0.8, h * 0.8};
    MCHECK(qd_object_find(p, seq, clip, 0, box, 2, 1, nullptr) != nullptr);
    qd_project_free(p);
}

MTEST(mask_and_grade_of_a_whole_sequence) {
    qd_project* p = qd_project_new("Whole");
    const qd_id seq = qd_sequence_add(p, "S", 320, 180, 25, 1), v = qd_track_add(p, seq, QD_TRACK_VIDEO);
    qd_id ids[4]{};
    qd_clip_add_media_linked(p, seq, v, 0, QD_SOURCE_DIR "/tests/media/acceptance/clip-a.mp4", 0, 0, 1, ids, 4);
    std::vector<unsigned char> was(320 * 180 * 4), now(was);
    MCHECK(qd_render_frame(p, seq, 0.2, 1, was.data(), 320 * 4, nullptr, nullptr) == 1);
    const qd_id grade = qd_sequence_grade(p, seq), fx = qd_effect_add(p, seq, grade, "fx.color.mode");
    MCHECK(grade && fx && grade == qd_sequence_grade(p, seq));
    const double none = 0;
    MCHECK(qd_effect_set(p, seq, grade, fx, "saturation", &none, 1, -1) == 1);
    MCHECK(qd_render_frame(p, seq, 0.2, 1, now.data(), 320 * 4, nullptr, nullptr) == 1);
    int off = 0, colour = 0;
    for (std::size_t i = 0; i < now.size(); i += 4) off = std::max(off, std::max(std::abs(now[i] - now[i + 1]), std::abs(now[i + 1] - now[i + 2]))), colour = std::max(colour, std::abs(was[i] - was[i + 2]));
    MCHECK(off <= 2 && colour > 20);
    MCHECK(qd_undo(p) == 1 && qd_undo(p) == 1);
    MCHECK(qd_render_frame(p, seq, 0.2, 1, now.data(), 320 * 4, nullptr, nullptr) == 1 && now == was);
    qd_project_free(p);
    Sequence s;
    const NodePtr n = NodeRegistry::instance().create("fx.color.mode");
    n->setFloat("exposure", 1);
    s.grade->clips.front()->effects.push_back(n);
    const auto back = Sequence::fromJson(s.toJson());
    MCHECK(back && back.value()->gradeClip().effects.size() == 1 && back.value()->gradeClip().effects[0]->getFloat("exposure", {}) == 1);
    MCHECK(!Sequence().toJson().contains("grade"));
}
