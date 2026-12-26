// What a file is dressed in on its way out, words and shapes of a graphic, transitions on their way, and a sequence copied.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <set>
#include <string>

#include "qassimz/draft.h"
#include "qd/effects/Mask.h"
#include "qd/graph/Node.h"
#include "qd/image/Image.h"
#include "qd/media/ExportQueue.h"
#include "qd/media/Media.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"
#include "qd/text/Text.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define CTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define CCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)
using namespace qd;

namespace {
NodePtr solid(Color c) {
    auto n = NodeRegistry::instance().create("source.solid");
    n->setColor("color", c);
    return n;
}
std::shared_ptr<NodeGraph> graphOf(NodePtr n) {
    auto g = std::make_shared<NodeGraph>();
    g->add(n);
    g->setOutput(n->id());
    return g;
}
RenderContext frame(int w, int h) {
    RenderContext ctx;
    ctx.width = w, ctx.height = h;
    return ctx;
}
double inked(const Image& i) {
    double all = 0;
    for (std::size_t k = 0; k < std::size_t(i.width()) * std::size_t(i.height()); ++k) all += i.data()[k * 4 + 3];
    return all;
}
}  // namespace

CTEST(a_transition_is_eased_and_goes_part_of_the_way) {
    Transition t;
    CCHECK(std::fabs(t.progressAt(0.3) - 0.3) < 1e-9);
    t.easeOut = t.easeIn = 100;
    CCHECK(t.progressAt(0) == 0 && t.progressAt(1) == 1 && std::fabs(t.progressAt(0.5) - 0.5) < 1e-3 && t.progressAt(0.2) < 0.1);
    t.from = 0.25f, t.to = 0.75f;
    CCHECK(std::fabs(t.progressAt(1) - 0.75) < 1e-6);
    t.reverse = true;
    CCHECK(std::fabs(t.progressAt(1) - 0.25) < 1e-6);
    const auto was = t.signature();
    t.settings = Json::object();
    t.settings["count"] = 3;
    CCHECK(t.signature() != was);
}

CTEST(a_copied_sequence_has_ids_of_its_own) {
    auto p = std::make_shared<Project>();
    Editor e(p);
    auto s = p->addSequence("One", 320, 180, FrameRate{Rational(25)});
    auto v = e.addTrack(*s, TrackType::Video);
    auto a = e.addGeneratorClip(*s, v.value()->id, graphOf(solid({1, 0, 0, 1})), Rational(0), Rational(2), "A");
    auto b = e.addGeneratorClip(*s, v.value()->id, graphOf(solid({0, 1, 0, 1})), Rational(2), Rational(2), "B");
    CCHECK(a && b);
    a.value()->linkGroup = b.value()->linkGroup = 77;
    const auto copy = e.duplicateSequence(*s);
    CCHECK(copy && copy.value()->name == "One Copy" && p->sequences.size() == 2);
    if (!copy) return;
    const auto& clips = copy.value()->videoTracks[0]->clips;
    CCHECK(clips.size() == 2 && clips[0]->id != a.value()->id && clips[0]->linkGroup != 77 && clips[0]->linkGroup == clips[1]->linkGroup);
    CCHECK(copy.value()->videoTracks[0]->id != v.value()->id);
    CCHECK(e.history().undo() && p->sequences.size() == 1);
}

CTEST(shapes_are_drawn_filled_and_cut) {
    auto n = NodeRegistry::instance().create("shape.draw");
    CCHECK(n != nullptr);
    if (!n) return;
    n->setVec2("position", {100, 50});
    n->setVec2("size", {80, 40});
    const RenderContext ctx = frame(200, 100);
    const ConstImagePtr none[1] = {};
    CCHECK(std::fabs(inked(*n->process(ctx, none)) - 3200) < 40);
    n->setFloat("kind", 1);
    CCHECK(std::fabs(inked(*n->process(ctx, none)) - 3.14159 * 40 * 20) < 60);
    n->setFloat("kind", 0);
    n->setFloat("stroke_width", 10);
    CCHECK(inked(*n->process(ctx, none)) > 5000);
    n->setFloat("stroke_width", 0);
    n->setFloat("mask", 1);
    auto full = std::make_shared<Image>(200, 100);
    for (std::size_t i = 0; i < 200 * 100 * 4; ++i) full->data()[i] = 1;
    const ConstImagePtr below[1] = {full};
    CCHECK(std::fabs(inked(*n->process(ctx, below)) - 3200) < 40);
    n->setFloat("invert", 1);
    CCHECK(std::fabs(inked(*n->process(ctx, below)) - (20000 - 3200)) < 40);
}

CTEST(letters_take_capitals_plates_and_more_lines) {
    text::TextStyle st;
    st.text = "film";
    st.size = 60;
    const auto plain = text::layout(st);
    if (!plain) return;  // no fonts here
    st.caps = text::TextStyle::Caps::All;
    const auto all = text::layout(st);
    st.caps = text::TextStyle::Caps::Small;
    const auto small = text::layout(st);
    CCHECK(all && small && all.value().width > small.value().width);
    st.caps = text::TextStyle::Caps::AsTyped;
    const double bare = inked(*std::make_shared<Image>(text::render(st, nullptr, nullptr).value()));
    st.bolder = true;
    CCHECK(inked(text::render(st, nullptr, nullptr).value()) > bare * 1.1);
    st.bolder = false;
    st.underline = true;
    CCHECK(inked(text::render(st, nullptr, nullptr).value()) > bare * 1.05);
    st.underline = false;
    st.behind = {0, 0, 0, 1};
    st.behindRoom = 10;
    const auto plate = text::render(st, nullptr, nullptr);
    CCHECK(plate && inked(plate.value()) > double(plain.value().width) * plain.value().height * 0.9);
    st.behind.a = 0;
    st.vertical = true;
    const auto tall = text::layout(st);
    CCHECK(tall && tall.value().height > tall.value().width * 2);
}

CTEST(credits_roll_over_the_whole_clip) {
    auto n = NodeRegistry::instance().create("fx.generate.text");
    n->setString("text", "Credits");
    n->setFloat("roll", 1);
    RenderContext ctx = frame(1920, 1080);
    ctx.clipLength = Rational(10);
    const auto at = [&](int s) {
        ctx.time = Rational(s);
        const auto box = n->drawnBox(ctx);
        return box ? double((*box)[1] + (*box)[3]) / 2 : -1e9;
    };
    if (at(5) < -1e8) return;
    CCHECK(at(0) > 1080 && at(10) < 0 && std::fabs(at(5) - 540) < 2);
}

CTEST(an_export_is_dressed_for_itself_alone) {
    auto p = std::make_shared<Project>();
    Editor e(p);
    auto s = p->addSequence("Wide", 320, 180, FrameRate{Rational(25)});
    auto v = e.addTrack(*s, TrackType::Video);
    (void)e.addTrack(*s, TrackType::Audio);
    CCHECK(e.addGeneratorClip(*s, v.value()->id, graphOf(solid({1, 0, 0, 1})), Rational(0), Rational(4), "A").ok());
    ExportJobRequest req;
    req.sequenceId = s->id;
    req.from = 1, req.to = 3;
    bool whole = true;
    auto same = dressForExport(*p, req, &whole);
    CCHECK(same && same.value() == s->id && !whole);
    req.extras = Json::parse(R"({"width":180,"height":320,"scaling":"fit","fps":[50,1],"tuner":{"seconds":3},"limiter":{"most":80},"timecode":{}})").value();
    auto made = dressForExport(*p, req, &whole);
    CCHECK(made && whole);
    if (!made) return;
    const auto out = p->findSequence(made.value());
    CCHECK(out->width == 180 && out->height == 320 && std::fabs(out->duration().toDouble() - 3) < 0.03);
    Renderer r(*p);
    const auto fit = r.renderFrame(*out, Rational(1), {1.0f, RenderBackend::Cpu});
    CCHECK(fit.ok());
    if (!fit) return;
    const auto red = [&](const Image& i, int x, int y) { return i.data()[(std::size_t(y) * std::size_t(i.width()) + std::size_t(x)) * 4]; };
    CCHECK(red(*fit.value(), 90, 160) > 0.2f && red(*fit.value(), 90, 20) < 0.01f);
    req.extras["scaling"] = "fill";
    made = dressForExport(*p, req, &whole);
    const auto fill = r.renderFrame(*p->findSequence(made.value()), Rational(1), {1.0f, RenderBackend::Cpu});
    CCHECK(fill && red(*fill.value(), 90, 20) > 0.2f);
    req.extras = Json::parse(R"({"tuner":{"seconds":90}})").value();
    CCHECK(!dressForExport(*p, req, &whole));
    // Words and times that follow the file that is seen.
    auto film = p->addSequence("Films", 320, 180, FrameRate{Rational(25)});
    auto row = e.addTrack(*film, TrackType::Video);
    for (int i = 0; i < 2; ++i) {
        auto c = std::make_shared<Clip>();
        c->kind = Clip::Kind::Media;
        c->mediaPath = i ? "/films/second.take.mov" : "/films/first.mp4";
        c->start = Rational(i * 2), c->duration = Rational(2), c->sourceIn = Rational(i * 3 + 1);
        row.value()->clips.push_back(c);
    }
    film->touch();
    req = {};
    req.sequenceId = film->id;
    req.from = 1, req.to = 4;
    req.path = "/out/final.mp4";
    const auto over = [&](const char* extras) {
        req.extras = Json::parse(extras).value();
        std::vector<ClipPtr> on;
        const auto one = dressForExport(*p, req, &whole);
        CCHECK(one.ok());
        if (one)
            for (const auto& t : p->findSequence(one.value())->videoTracks)
                for (const auto& c : t->clips)
                    if (c->kind != Clip::Kind::Nested) on.push_back(c);
        return on;
    };
    const auto said = [](const ClipPtr& c) { return c->generator->nodes().begin()->second->getString("text"); };
    auto on = over(R"({"text":{"text":"DRAFT -","suffix":"v2","format":2}})");
    CCHECK(on.size() == 2 && said(on[0]) == "DRAFT - first v2" && said(on[1]) == "DRAFT - second.take v2");
    CCHECK(on.size() == 2 && on[0]->duration == Rational(1) && on[1]->start == Rational(1) && on[1]->duration == Rational(2));
    on = over(R"({"text":{"text":"","format":3}})");
    CCHECK(on.size() == 1 && said(on[0]) == "final.mp4" && on[0]->duration == Rational(3));
    on = over(R"({"timecode":{"source":"media","offset":10}})");
    CCHECK(on.size() == 2 && on[0]->effects.size() == 1 && std::fabs(on[0]->effects[0]->getFloat("offset", Time{}) - (2 * 25 + 10)) < 0.5f && std::fabs(on[1]->effects[0]->getFloat("offset", Time{}) - (4 * 25 + 10)) < 0.5f);
}

// A mask on a clip's opacity keeps the picture inside it and leaves the rest clear.
CTEST(a_mask_on_the_opacity) {
    auto fx = NodeRegistry::instance().create(kOpacityMask);
    CCHECK(fx && !plays(*fx));  // no mask yet: nothing is taken away
    if (!fx) return;
    auto in = std::make_shared<Image>(64, 36);
    for (std::size_t k = 0; k < 64 * 36 * 4; ++k) in->data()[k] = 1;
    mask::Mask m;
    m.kind = mask::Kind::Rectangle;
    m.shape.set(mask::shapeFrom("16,9,0,0,0,0;48,9,0,0,0,0;48,27,0,0,0,0;16,27,0,0,0,0"));
    fx->masks().push_back(m);
    CCHECK(plays(*fx));
    const auto out = runMasked(*fx, frame(64, 36), in);
    const auto at = [&](int x, int y) { return out->data()[(std::size_t(y) * 64 + std::size_t(x)) * 4 + 3]; };
    CCHECK(out && at(32, 18) > 0.99f && at(3, 3) < 0.01f);
    // A soft edge made hard again: by contrast, and by where black and white lie.
    const auto middling = [&] {
        const auto got = runMasked(*fx, frame(64, 36), in);
        int n = 0;
        for (int y = 0; y < 36; ++y)
            for (int x = 0; x < 64; ++x)
                if (const float v = got->data()[(std::size_t(y) * 64 + std::size_t(x)) * 4 + 3]; v > 0.1f && v < 0.9f) ++n;
        return n;
    };
    mask::Mask& soft = fx->masks().front();
    soft.feather.set(12);
    const int smooth = middling();
    soft.edge = mask::Mask::Edge::SCurve, soft.edgeContrast = 100;
    const int curve = middling();
    soft.edge = mask::Mask::Edge::Levels, soft.edgeBlack = 45, soft.edgeWhite = 55;
    const int levels = middling();
    CCHECK(smooth > 100 && curve < smooth / 3 && levels < smooth / 3);
    const auto again = mask::Mask::fromJson(soft.toJson());
    CCHECK(again.edge == mask::Mask::Edge::Levels && again.edgeBlack == 45 && again.edgeWhite == 55);
}
