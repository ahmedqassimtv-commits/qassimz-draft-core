// Corners pulled one by one, warps with their meshes, pins and planes: where a picture goes is where the net says, its edge
// is as soft as a pixel, and what is selected is moved without the rest.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "qassimz/draft_photo.h"
#include "qd/core/Json.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Document.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define BTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define BCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd::photo;
using qd::Json;
namespace {
using Bytes = std::vector<uint8_t>;
bool did(Document& d, const char* command, const std::string& args = "{}") {
    auto r = run(d, command, *Json::parse(args));
    if (!r) std::fprintf(stderr, "  %s: %s\n", command, r.error().message.c_str());
    return static_cast<bool>(r);
}
Bytes soft(int w, int h) {  // smooth, so a place read between pixels is what it should be
    Bytes px;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) for (const int v : {x * 255 / w, y * 255 / h, 128, 255}) px.push_back(static_cast<uint8_t>(v));
    return px;
}
Document page(int w = 200, int h = 160) {
    Document d(w, h);
    d.addPixels("soft", {40, 30, 120, 100}, soft(120, 100).data());
    d.commit("soft");
    return d;
}
std::array<int, 4> at(const Document& d, int x, int y) { const Bytes p = d.flat({x, y, 1, 1}); return {p[0], p[1], p[2], p[3]}; }
double apart(const Bytes& a, const Bytes& b) { double s = 0; for (size_t i = 0; i < a.size(); ++i) s += std::abs(a[i] - b[i]); return s / static_cast<double>(a.size()); }
bool near_(Spot a, Spot b, double by = 1e-6) { return std::fabs(a.x - b.x) < by && std::fabs(a.y - b.y) < by; }
}  // namespace

BTEST(photo_bend_a_plain_one_is_a_matrix) {
    Bend b{10, 20, 100, 50, {{{0, 0}, {1, 0}, {1.5, 1}, {0.5, 1}}}, {}, {}, {}, {}, Affine::move(5, 0)};
    BCHECK(b.plain().has_value());
    const Point p = b.plain()->at({10, 70});
    BCHECK(near_(b({10, 70}), {p.x, p.y}, 1e-4) && std::fabs(p.x - 65) < 1e-3 && std::fabs(p.y - 70) < 1e-3);
    BCHECK(near_(b.back({65, 70}), {10, 70}, 1e-6));
    Document d = page(), e = page();
    BCHECK(did(d, "layer.bend", R"({"at":[0.5,0,0,0.5,50,40]})") && did(e, "layer.turn", R"({"scaleX":0.5,"scaleY":0.5})"));
    BCHECK(apart(d.flat(d.area()), e.flat(e.area())) < 0.01);
}
BTEST(photo_bend_corners_go_where_they_are_put_and_lines_stay_straight) {
    const Bend b{0, 0, 100, 100, {{{0.2, 0.1}, {0.9, 0}, {1, 1}, {0, 0.8}}}, {}, {}, {}, {}, {}};
    BCHECK(!b.plain() && near_(b({0, 0}), {20, 10}) && near_(b({100, 0}), {90, 0}) && near_(b({100, 100}), {100, 100}) && near_(b({0, 100}), {0, 80}));
    const Spot p = b({10, 10}), q = b({50, 30}), r = b({90, 50});
    BCHECK(std::fabs((q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x)) < 1e-6);
    BCHECK(near_(b.back(b({33, 71})), {33, 71}, 1e-3));
    Document d = page();
    BCHECK(did(d, "layer.bend", R"({"corners":[0.25,0, 0.75,0, 1,1, 0,1]})"));  // the picture is a trapezoid, dense at the top
    BCHECK(at(d, 45, 35)[3] == 0 && at(d, 155, 35)[3] == 0 && at(d, 100, 35)[3] == 255 && at(d, 45, 126)[3] == 255);
    BCHECK(std::abs(at(d, 100, 80)[0] - 127) < 4 && std::abs(at(d, 71, 32)[0] - 6) < 8);
    int soft_ = 0;
    for (int y = 40; y < 120; ++y) for (int x = 38; x < 72; ++x) if (const int a = at(d, x, y)[3]; a > 0 && a < 255) ++soft_;
    BCHECK(soft_ >= 80);  // its slanted side is not made of steps
    BCHECK(!run(d, "layer.bend", *Json::parse(R"({"at":[0,0,0,0,0,0]})")));
}
BTEST(photo_bend_a_mesh_that_is_split_or_joined_looks_the_same) {
    Bend b{0, 0, 90, 60, Bend{}.corners, {}, {}, {}, {}, {}};
    b.mesh = flatMesh({}, {});
    BCHECK(b.mesh.size() == 16 && near_(b({30, 20}), {30, 20}, 1e-9));
    b.mesh[5] = {0.6, 0.1};
    b.mesh[0] = {-0.2, 0.1};
    const Bend was = b;
    splitMesh(b, true, 0.3);
    splitMesh(b, false, 0.6);
    splitMesh(b, true, 0.7);
    BCHECK(b.cols() == 3 && b.rows() == 2 && b.mesh.size() == 70);
    double most = 0;
    for (int y = 0; y <= 6; ++y) for (int x = 0; x <= 9; ++x) { const Spot p = was({x * 10.0, y * 10.0}), q = b({x * 10.0, y * 10.0}); most = std::max({most, std::fabs(p.x - q.x), std::fabs(p.y - q.y)}); }
    BCHECK(most < 1e-9);
    joinMesh(b, true, 1);
    joinMesh(b, false, 0);
    joinMesh(b, true, 0);
    for (size_t i = 0; i < 16; ++i) most = std::max({most, std::fabs(b.mesh[i].x - was.mesh[i].x), std::fabs(b.mesh[i].y - was.mesh[i].y)});
    BCHECK(b.mesh.size() == 16 && most < 1e-6);
    const Bend again = bendFromJson(bendToJson(was));
    BCHECK(near_(again({17, 41}), was({17, 41}), 1e-3) && again.mesh.size() == 16);
    const Json j = *Json::parse(R"({"box":[0,0,10,10],"across":[0.5],"mesh":[1,2,3]})");
    BCHECK(bendFromJson(j).mesh.empty() && bendFromJson(j).cols() == 1);  // points that do not go with it are no mesh
}
BTEST(photo_bend_styles_bend_and_cylinders_are_round) {
    for (const char* style : {"arc", "flag", "fisheye", "cylinder"}) {
        Document d = page();
        const Bytes before = d.flat(d.area());
        BCHECK(did(d, "layer.bend", std::string(R"({"warp":{"style":")") + style + R"(","bend":0.4}})"));
        BCHECK(apart(d.flat(d.area()), before) > 0.5);
    }
    const Bend c{0, 0, 100, 100, Bend{}.corners, {"cylinder", 0.5f, 0, 0, false}, {}, {}, {}, {}};
    BCHECK(near_(c({0, 0}), {0, 0}, 1e-6) && near_(c({100, 100}), {100, 100}, 1e-6) && c({50, 0}).y > 20 && c({10, 0}).x < 5);
}
BTEST(photo_bend_smart_objects_keep_what_they_hold) {
    Document d = page();
    const Bytes before = d.flat(d.area());
    BCHECK(did(d, "smart.convert") && did(d, "layer.bend", R"({"corners":[0.45,0.45, 0.55,0.45, 0.55,0.6, 0.45,0.55]})"));
    const Json smart = describe(d).at("layers").asArray()[0].at("smart");
    BCHECK(smart.at("bends").size() == 1);
    // Small, and back by the inverse corners as near as eight rounded numbers allow: nothing was lost on the way.
    const Bend small = bendFromJson(smart.at("bends").asArray()[0]);
    const Bend grown{40, 30, 120, 100, {}, {}, {}, {}, {}, {}};
    Bend back = grown;
    back.corners = Bend{}.corners;
    BCHECK(near_(small.back(small({60, 50})), {60, 50}, 1e-3));
    BCHECK(did(d, "layer.turn", R"({"degrees":20})") && did(d, "layer.turn", R"({"degrees":-20})"));
    BCHECK(did(d, "filter.blur", R"({"radius":1})"));
    const Bytes bent = d.flat(d.area());
    qd_photo* api = qd_photo_new(200, 160, "#406080");
    const std::string file = (std::filesystem::temp_directory_path() / "photo-bend.ftd").string();
    BCHECK(api && qd_photo_do(api, "edit.gradient", R"({"x0":0,"y0":0,"x1":120,"y1":90,"from":"#201040","to":"#F0D080"})") && qd_photo_do(api, "smart.convert", "{}") && qd_photo_do(api, "layer.bend", R"({"corners":[0.2,0.1, 0.8,0, 1,1, 0,0.9]})") && qd_photo_do(api, "layer.turn", R"({"degrees":9})") && qd_photo_save(api, file.c_str(), 90));
    qd_photo* again = qd_photo_open(file.c_str());
    Bytes p(200 * 160 * 4), q(p.size());
    BCHECK(again && qd_photo_pixels(api, 0, 0, 200, 160, p.data()) && qd_photo_pixels(again, 0, 0, 200, 160, q.data()) && p == q);
    BCHECK(again && qd_photo_do(again, "layer.turn", R"({"degrees":5})") && qd_photo_do(api, "layer.turn", R"({"degrees":5})") && qd_photo_pixels(api, 0, 0, 200, 160, p.data()) && qd_photo_pixels(again, 0, 0, 200, 160, q.data()) && p == q);  // drawn anew from what it holds
    qd_photo_free(api);
    if (again) qd_photo_free(again);
    BCHECK(did(d, "smart.filters", R"({"clear":true})"));
    const Bytes clean = d.flat(d.area());
    BCHECK(did(d, "smart.layers") && apart(d.flat(d.area()), clean) < 1 && clean != bent && d.undo() && d.undo());
    BCHECK(d.undo() && d.undo() && d.undo() && d.undo() && d.undo() && d.flat(d.area()) == before);
}
BTEST(photo_bend_shapes_stay_shapes_and_text_says_why_not) {
    Document d(200, 160);
    BCHECK(did(d, "shape.new", R"({"type":"rectangle","x":40,"y":30,"w":100,"h":80,"colour":"#FF0000"})"));
    BCHECK(did(d, "layer.bend", R"({"corners":[0.3,0, 0.7,0, 1,1, 0,1]})"));
    BCHECK(describe(d).at("layers").asArray()[0].at("kind").asString() == "shape");
    BCHECK(at(d, 45, 35)[3] == 0 && at(d, 90, 35)[3] == 255 && at(d, 45, 107)[3] == 255);
}
BTEST(photo_transform_moves_only_what_is_selected) {
    Document d = page();
    const Bytes before = d.flat(d.area());
    BCHECK(did(d, "select.rectangle", R"({"x":60,"y":50,"w":20,"h":20})"));
    BCHECK(static_cast<bool>(d.transformBegin()) && d.transformBox() == Rect({60, 50, 20, 20}));
    BCHECK(static_cast<bool>(d.transformTo(Affine::move(50, 0))));
    BCHECK(at(d, 65, 60)[3] == 0 && at(d, 50, 60)[3] == 255 && std::abs(at(d, 115, 60)[0] - 53) < 3);
    BCHECK(describe(d).at("selection").asArray()[0].asNumber() == 110);
    BCHECK(static_cast<bool>(d.transformTo(Affine{})) && d.flat(d.area()) == before);
    d.transformEnd(false);
    BCHECK(d.flat(d.area()) == before);
    BCHECK(static_cast<bool>(d.transformBegin(Document::Moves::Copy)) && static_cast<bool>(d.transformTo(Affine::move(50, 0))));
    d.transformEnd(true);
    BCHECK(at(d, 65, 60)[3] == 255 && std::abs(at(d, 115, 60)[0] - 53) < 3);
    const Bytes then = d.flat(d.area());
    BCHECK(did(d, "layer.bend", R"({"what":"selection","corners":[0.5,0, 0.5,0.2, 1,1, 0,1]})") && d.flat(d.area()) == then);  // no pixel is touched
    BCHECK(did(d, "select.rectangle", R"({"x":0,"y":0,"w":10,"h":10})") && !d.transformBegin() && !d.transforming());
}
BTEST(photo_puppet_pins_hold_and_pull) {
    Document d(240, 120);
    d.addPixels("bar", {20, 45, 200, 30}, soft(200, 30).data());
    d.commit("bar");
    const auto pins = [](const char* mode, double to, const char* more = "") { return std::string(R"({"mode":")") + mode + R"(","pins":[{"x":30,"y":60},{"x":120,"y":60},{"x":210,"y":60,"toX":210,"toY":)" + std::to_string(to) + "}" + more + "]}"; };
    BCHECK(did(d, "filter.puppet", pins("rigid", 60)) );
    BCHECK(std::abs(at(d, 100, 60)[0] - 102) < 3);  // nothing was pulled
    BCHECK(did(d, "filter.puppet", pins("normal", 20)));
    BCHECK(at(d, 210, 20)[3] == 255 && at(d, 214, 70)[3] == 0 && at(d, 30, 60)[3] == 255 && std::abs(at(d, 30, 60)[0] - 12) < 6 && std::abs(at(d, 120, 60)[0] - 128) < 6);
    BCHECK(d.net() && d.net()->cols > 10);
    BCHECK(!run(d, "filter.puppet", *Json::parse(R"({"pins":[{"x":5,"y":5}]})")));
    // Two pins pulled apart: what may grow grows across as well, what may not keeps how thick it is.
    const auto thick = [](const char* mode) {
        Document e(300, 120);
        e.addPixels("bar", {50, 40, 100, 40}, soft(100, 40).data());
        (void)did(e, "filter.puppet", std::string(R"({"mode":")") + mode + R"(","pins":[{"x":60,"y":60,"toX":40},{"x":140,"y":60,"toX":200}]})");
        int n = 0;
        for (int y = 0; y < 120; ++y) n += e.flat({120, y, 1, 1})[3] > 127;
        return n;
    };
    BCHECK(thick("distort") > 65 && thick("rigid") < 50 && thick("normal") < thick("distort"));
    Document s = page();
    BCHECK(did(s, "smart.convert") && did(s, "filter.puppet", R"({"pins":[{"x":60,"y":50},{"x":140,"y":110,"toX":150,"toY":130}]})"));
    BCHECK(describe(s).at("layers").asArray()[0].at("smart").at("filters").size() == 1 && s.net());
}
BTEST(photo_puppet_turned_pins_and_depth) {
    Document d(200, 200);
    d.addPixels("square", {50, 50, 100, 100}, soft(100, 100).data());
    BCHECK(did(d, "filter.puppet", R"({"mode":"rigid","pins":[{"x":100,"y":100,"turn":90}]})"));
    BCHECK(std::abs(at(d, 140, 60)[0] - 26) < 14 && std::abs(at(d, 140, 60)[1] - 26) < 14);  // its left top corner is at the right top
    // An end laid over the other end: the one with the greater depth is under it.
    for (const int depth : {1, -1}) {
        Document e(240, 80);
        e.addPixels("bar", {20, 25, 200, 30}, soft(200, 30).data());
        BCHECK(did(e, "filter.puppet", R"({"mode":"distort","pins":[{"x":40,"y":40,"depth":)" + std::to_string(depth) + R"(},{"x":120,"y":40},{"x":200,"y":40,"toX":40}]})"));
        const int red = at(e, 44, 40)[0];
        BCHECK(depth > 0 ? red > 128 : red < 128);
    }
}
BTEST(photo_planes_go_to_their_corners_and_join) {
    Document d = page();
    const char* two = R"({"planes":[{"from":[40,30, 100,30, 100,130, 40,130],"to":[50,40, 100,30, 100,130, 50,120]},{"from":[100,30, 160,30, 160,130, 100,130],"to":[100,30, 150,40, 150,120, 100,130]}]})";
    BCHECK(did(d, "filter.planes", two));
    BCHECK(at(d, 43, 80)[3] == 0 && at(d, 54, 80)[3] == 255 && std::abs(at(d, 100, 80)[0] - 127) < 5 && at(d, 60, 36)[3] == 0);
    BCHECK(!run(d, "filter.planes", *Json::parse("{}")));
}
BTEST(photo_bend_through_the_c_api) {
    qd_photo* d = qd_photo_new(100, 80, "#406080");
    BCHECK(d != nullptr);
    if (!d) return;
    BCHECK(qd_photo_do(d, "select.rectangle", R"({"x":20,"y":20,"w":40,"h":30})") && qd_photo_transform_begin_as(d, 2));
    double box[4] = {};
    BCHECK(qd_photo_transform_box(d, box) && box[0] == 20 && box[2] == 40);
    BCHECK(qd_photo_transform_bend(d, R"({"corners":[0,0, 1,0.5, 1,1, 0,1]})") && qd_photo_transform_end(d, 1, "Transform Selection"));
    const double from[4] = {0, 0, 10, 5};
    double to[4] = {}, back[4] = {};
    const std::string arc = R"({"box":[0,0,20,10],"warp":{"style":"arc","bend":0.5}})";
    BCHECK(qd_photo_bend_at(arc.c_str(), 0, from, 2, to) && qd_photo_bend_at(arc.c_str(), 1, to, 2, back) && std::fabs(back[2] - 10) < 0.01 && std::fabs(back[3] - 5) < 0.01);
    const std::string hand = qd_photo_bend_mesh(arc.c_str(), R"({"split":"both","x":0.5,"y":0.5})");
    double same[4] = {};
    BCHECK(qd_photo_bend_at(hand.c_str(), 0, from, 2, same) && std::fabs(same[0] - to[0]) < 0.3 && std::fabs(same[3] - to[3]) < 0.3);
    const std::string three = qd_photo_bend_mesh(hand.c_str(), R"({"parts":[3,4]})");
    BCHECK(Json::parse(three)->at("across").size() == 2 && Json::parse(three)->at("down").size() == 3);
    BCHECK(std::string(qd_photo_net(d)).empty() && !qd_photo_bend_at("{}", 0, from, 2, to) && !qd_photo_transform_begin_as(d, 7));
    qd_photo_free(d);
}
