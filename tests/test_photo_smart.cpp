// Smart objects: what they hold is never touched, so a layer goes small and large again without loss, its filters come off,
// and copies show the same contents. A saved document brings all of it back.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "qassimz/draft_photo.h"
#include "qd/core/Json.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Document.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define STEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define SCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd::photo;
using qd::Json;
namespace {
using Bytes = std::vector<uint8_t>;
bool did(Document& d, const char* command, const char* args = "{}") {
    auto r = run(d, command, *Json::parse(args));
    if (!r) std::fprintf(stderr, "  %s: %s\n", command, r.error().message.c_str());
    return static_cast<bool>(r);
}
Bytes speckled(int w, int h) {
    Bytes px;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) for (int c = 0; c < 4; ++c) px.push_back(static_cast<uint8_t>(c == 3 ? 255 : (x * (5 + c) + y * (9 - c) + (x / 5 + y / 4) % 2 * 90) % 256));
    return px;
}
Document page() {
    Document d(120, 90);
    d.addPixels("speckled", {30, 20, 48, 40}, speckled(48, 40).data());
    d.commit("speckled");
    return d;
}
Json info(const Document& d) { return describe(d).at("layers").asArray()[0]; }
double apart(const Bytes& a, const Bytes& b) { double s = 0; for (size_t i = 0; i < a.size(); ++i) s += std::abs(a[i] - b[i]); return s / static_cast<double>(a.size()); }
}  // namespace

STEST(photo_smart_goes_small_and_large_again_without_loss) {
    Document d = page(), pixels = page();
    const Bytes before = d.flat(d.area());
    SCHECK(did(d, "smart.convert") && d.flat(d.area()) == before);
    SCHECK(info(d).at("kind").asString() == "smart" && info(d).at("smart").at("width").asNumber() == 48 && info(d).at("name").asString() == "speckled");
    for (Document* k : {&d, &pixels}) SCHECK(did(*k, "layer.turn", R"({"scaleX":0.2,"scaleY":0.2,"degrees":30})") && did(*k, "layer.turn", R"({"degrees":-30})") && did(*k, "layer.turn", R"({"scaleX":5,"scaleY":5})"));
    const double kept = apart(d.flat(d.area()), before), lost = apart(pixels.flat(pixels.area()), before);
    SCHECK(kept < 6 && lost > 3 * kept);
    SCHECK(!run(d, "edit.fill", *Json::parse(R"({"colour":"#FF0000"})")));  // it is not painted on
    SCHECK(did(d, "layer.rasterize") && info(d).at("kind").asString() == "pixel" && did(d, "edit.fill", R"({"colour":"#FF0000"})"));
}
STEST(photo_smart_filters_stay_filters) {
    Document d = page(), plain = page();
    const Bytes before = d.flat(d.area());
    SCHECK(did(d, "smart.convert"));
    // The same picture as the filter makes on pixels, and it comes off again.
    SCHECK(did(d, "filter.run", R"({"type":"gaussian","radius":3})") && did(plain, "filter.run", R"({"type":"gaussian","radius":3})"));
    SCHECK(d.flat(d.area()) == plain.flat(plain.area()) && d.historyLabels().back() == "Gaussian Blur");
    SCHECK(did(d, "smart.filter", R"({"at":0,"on":false})") && d.flat(d.area()) == before);
    SCHECK(did(d, "smart.filter", R"({"at":0,"on":true})") && did(d, "smart.filters", R"({"on":false})") && d.flat(d.area()) == before && did(d, "smart.filters", R"({"on":true})"));
    // Its values change without the picture having lost anything to the first ones.
    SCHECK(did(d, "filter.run", R"({"type":"gaussian","radius":1,"smartAt":0})") && did(plain, "history.undo") && did(plain, "filter.run", R"({"type":"gaussian","radius":1})") && d.flat(d.area()) == plain.flat(plain.area()));
    SCHECK(info(d).at("smart").at("filters").size() == 1 && info(d).at("smart").at("filters").asArray()[0].at("args").at("radius").asNumber() == 1);
    // Two, in either order.
    SCHECK(did(d, "image.adjust", R"({"type":"invert"})") && did(plain, "image.adjust", R"({"type":"invert"})") && d.flat(d.area()) == plain.flat(plain.area()));
    SCHECK(did(d, "filter.run", R"({"type":"cutout"})"));
    const Bytes last = d.flat(d.area());
    SCHECK(did(d, "smart.filter", R"({"at":2,"to":0})") && d.flat(d.area()) != last && info(d).at("smart").at("filters").asArray()[0].at("label").asString() == "Cutout");
    SCHECK(did(d, "smart.filter", R"({"at":0,"to":2})") && d.flat(d.area()) == last);
    // Half of one is half way.
    SCHECK(did(d, "smart.filters", R"({"clear":true})") && d.flat(d.area()) == before && did(d, "image.adjust", R"({"type":"invert"})"));
    const Bytes all = d.flat(d.area());
    SCHECK(did(d, "smart.filter", R"({"at":0,"opacity":0.5})"));
    const Bytes half = d.flat(d.area());
    bool middle = true;
    for (size_t i = 0; i < half.size(); ++i) middle = middle && std::abs(half[i] - (before[i] + all[i]) / 2) <= 1;
    SCHECK(middle);
    SCHECK(did(d, "smart.filter", R"({"at":0,"opacity":1,"blend":"diff"})") && d.flat(d.area()) != all);
    // What cannot be done is not kept.
    SCHECK(!run(d, "filter.liquify", *Json::parse(R"({"strokes":[]})")) && info(d).at("smart").at("filters").size() == 1);
    SCHECK(did(d, "smart.filter", R"({"at":0,"delete":true})") && d.flat(d.area()) == before && !run(d, "smart.filter", *Json::parse(R"({"at":0})")));
}
STEST(photo_smart_filters_are_seen_through_their_mask) {
    Document d = page();
    const Bytes before = d.flat(d.area());
    SCHECK(did(d, "smart.convert") && did(d, "select.rectangle", R"({"x":30,"y":20,"w":24,"h":40})") && did(d, "image.adjust", R"({"type":"invert"})") && did(d, "select.none"));
    const auto same = [&](int x) { const Bytes now = d.flat(d.area()); const size_t i = (static_cast<size_t>(35) * 120 + x) * 4; return now[i] == before[i] && now[i + 1] == before[i + 1]; };
    SCHECK(!same(40) && same(65) && info(d).at("smart").at("masked").asBool());
    SCHECK(did(d, "smart.mask", R"({"from":"invert"})") && same(40) && !same(65));
    // It goes where the object goes.
    SCHECK(did(d, "layer.nudge", R"({"dx":10,"dy":0})") && did(d, "layer.nudge", R"({"dx":-10,"dy":0})") && same(40) && !same(65));
    SCHECK(did(d, "smart.mask", R"({"from":"delete"})") && !same(40) && !same(65));
}
STEST(photo_smart_filters_are_done_again_after_a_transform) {
    Document d = page();
    SCHECK(did(d, "smart.convert") && did(d, "filter.run", R"({"type":"mosaic","cell":8})"));
    SCHECK(did(d, "layer.turn", R"({"scaleX":2,"scaleY":2})"));
    // The squares are as large as they were: the filter went over the larger picture, it was not enlarged with it.
    Document same = page();
    SCHECK(did(same, "smart.convert") && did(same, "layer.turn", R"({"scaleX":2,"scaleY":2})") && did(same, "filter.run", R"({"type":"mosaic","cell":8})"));
    SCHECK(d.flat(d.area()) == same.flat(same.area()));
}
STEST(photo_smart_copies_share_and_part) {
    Document d = page();
    SCHECK(did(d, "smart.convert") && did(d, "layer.duplicate") && did(d, "layer.nudge", R"({"dx":20,"dy":10})"));
    const LayerId top = d.active()->id, low = d.state().layers[0].id;
    SCHECK(did(d, "smart.copy"));
    const LayerId own = d.active()->id;
    State red;
    red.width = 48;
    red.height = 40;
    {
        Document one(48, 40);
        SCHECK(did(one, "layer.new") && did(one, "edit.fill", R"({"colour":"#FF0000"})"));
        red = one.state();
    }
    SCHECK(static_cast<bool>(d.putInside(low, red)));
    const auto colour = [&](LayerId id) { const Raster& r = *d.find(id)->pixels; const Rect k = r.inked(); return r.read({k.x + 3, k.y + 3, 1, 1}); };
    SCHECK(colour(low) == (Bytes{255, 0, 0, 255}) && colour(top) == colour(low) && colour(own) != colour(low));
}
STEST(photo_smart_becomes_layers_again) {
    Document d = page();
    SCHECK(did(d, "layer.new") && did(d, "select.rectangle", R"({"x":60,"y":30,"w":40,"h":40})") && did(d, "edit.fill", R"({"colour":"#3060C0"})") && did(d, "select.none") && did(d, "effect.set", R"({"effect":"dropShadow","size":6,"distance":4})"));
    SCHECK(did(d, "layer.set", R"({"blend":"mul ","opacity":0.6})"));
    const Bytes before = d.flat(d.area());
    SCHECK(did(d, "layer.all"));
    SCHECK(did(d, "smart.convert") && d.state().layers.size() == 1);
    // Every pixel is where it was; the page inside holds the shadow too.
    SCHECK(apart(d.flat(d.area()), before) < 0.6);
    SCHECK(did(d, "smart.layers") && d.state().layers.size() == 1 && d.state().layers[0].children.size() == 2 && apart(d.flat(d.area()), before) < 0.6);
}
STEST(photo_smart_is_saved_and_opened) {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "photo-smart";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const std::string at = (folder / "a.ftd").string(), psd = (folder / "a.psd").string();
    const auto flat = [](qd_photo* d) { Bytes px(120 * 90 * 4); SCHECK(qd_photo_pixels(d, 0, 0, 120, 90, px.data())); return px; };
    qd_photo* d = qd_photo_new(120, 90, "#406080");
    SCHECK(d && qd_photo_do(d, "edit.gradient", R"({"x0":0,"y0":0,"x1":120,"y1":90,"from":"#201040","to":"#F0D080"})") && qd_photo_do(d, "smart.convert", "{}") && qd_photo_do(d, "layer.turn", R"({"scaleX":0.5,"scaleY":0.5,"degrees":10})"));
    SCHECK(qd_photo_do(d, "select.rectangle", R"({"x":40,"y":20,"w":30,"h":50})") && qd_photo_do(d, "filter.run", R"({"type":"mosaic","cell":5})") && qd_photo_do(d, "select.none", "{}") && qd_photo_do(d, "filter.gallery", R"({"effects":[{"type":"watercolour"}]})"));
    const Bytes was = flat(d);
    SCHECK(qd_photo_save(d, at.c_str(), 90) && qd_photo_save(d, psd.c_str(), 90));
    qd_photo* back = qd_photo_open(at.c_str());
    SCHECK(back && flat(back) == was);
    const auto j = [&](qd_photo* k) { return Json::parse(qd_photo_json(k))->at("layers").asArray()[0]; };
    SCHECK(j(back).at("kind").asString() == "smart" && j(back).at("smart").at("filters").size() == 2 && j(back).at("smart").at("masked").asBool());
    // Its contents are there, and what is changed in them comes through the turn and the filters.
    const auto id = static_cast<uint32_t>(j(back).at("id").asNumber());
    qd_photo* in = qd_photo_smart_open(back, id);
    SCHECK(in && qd_photo_do(in, "image.adjust", R"({"type":"invert"})") && qd_photo_smart_put(back, id, in) && flat(back) != was);
    SCHECK(qd_photo_do(back, "history.undo", "{}") && flat(back) == was && qd_photo_do(back, "smart.filters", R"({"clear":true})"));
    SCHECK(qd_photo_smart_replace(back, id, at.c_str()) && qd_photo_smart_place(back, at.c_str(), 60, 45) && !qd_photo_smart_replace(back, id, "nowhere.png") && !qd_photo_smart_open(back, 9999));
    // The window of a filter sees the object under it.
    int box[4] = {};
    SCHECK(qd_photo_do(d, "layer.select", ("{\"id\":" + std::to_string(static_cast<int>(j(d).at("id").asNumber())) + "}").c_str()) && qd_photo_gallery_area(d, box));
    Bytes over(120 * 90 * 4), under(over.size());
    SCHECK(qd_photo_gallery_draw(d, R"({"effects":[]})", 0, 0, 120, 90, over.data()));
    qd_photo_smart_stage(d, 0);
    SCHECK(qd_photo_gallery_draw(d, R"({"effects":[]})", 0, 0, 120, 90, under.data()) && over != under);
    qd_photo* flatOne = qd_photo_open(psd.c_str());  // in a .psd it is the picture it was
    SCHECK(flatOne != nullptr && apart(flat(flatOne), was) < 0.5);
    for (qd_photo* k : {d, back, in, flatOne}) qd_photo_free(k);
    std::filesystem::remove_all(folder);
}
