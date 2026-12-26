// EffectDraft Suite - C API of photo documents: files (desktop only).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "photo_api.hpp"
#include "qd/core/Json.h"
#include "qd/core/SafeFile.h"
#include "qd/gpu/Gpu.h"
#include "qd/photo/Brush.h"
#include "qd/photo/Card.h"
#include "qd/photo/Commands.h"
#include "qd/photo/Files.h"
#include "qd/photo/Plugins.h"
#include "qd/photo/RawFile.h"
#include "qd/photo/Type.h"
#include "qd/text/Text.h"

using namespace qd;
using namespace qd::photo;
using namespace qd::photo::api;

namespace {
Json parsed(const char* text) { auto j = Json::parse(text && *text ? text : "{}"); return j ? std::move(*j) : Json::object(); }
std::string listOf(const std::vector<std::string>& notes) {
    Json a = Json::array();
    for (const std::string& n : notes) a.push(Json(n));
    return a.dump(0);
}
} // namespace

namespace qd::photo::api {
void setPlatformText(Document& doc) { doc.setTextPainter(engineText(), [](const TextSpec& s, float scale, bool outlines) { return setText(s, scale, outlines); }); }
} // namespace qd::photo::api

extern "C" {

qd_photo* qd_photo_open(const char* path) {
    return guarded([&]() -> qd_photo* {
        auto r = openFile(path ? path : "");
        if (!r) { failed(r.error().message); return nullptr; }
        auto doc = std::make_unique<qd_photo>(Document(std::move(r->state), "Open"));
        setPlatformText(doc->doc);
        doc->notes = listOf(r->notes);
        return doc.release();
    }, nullptr);
}
int qd_photo_save(qd_photo* doc, const char* path, int quality) {
    if (!doc) return failed("no document");
    return guarded([&] {
        auto r = saveFile(doc->doc, path ? path : "", {quality});
        if (!r) return failed(r.error().message);
        doc->notes = listOf(*r);
        return 1;
    }, 0);
}
const char* qd_photo_brushes_read(const char* path) {
    return guarded([&]() -> const char* {
        std::ifstream f(pathFromUtf8(path ? path : ""), std::ios::binary);
        if (!f) { failed("the file cannot be opened"); return ""; }
        const std::vector<char> bytes{std::istreambuf_iterator<char>(f), {}};
        std::vector<std::string> notes;
        auto brushes = readAbr(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()), &notes);
        if (!brushes) { failed(brushes.error().message); return ""; }
        Json out = Json::object(), list = Json::array(), said = Json::array();
        for (const BrushPreset& p : *brushes) { Json j = Json::object(); j["name"] = Json(p.name); j["group"] = Json(p.group); j["brush"] = brushToJson(p.brush); list.push(std::move(j)); }
        for (const std::string& n : notes) said.push(Json(n));
        out["brushes"] = std::move(list);
        out["notes"] = std::move(said);
        return keep(out.dump(0));
    }, "");
}
int qd_photo_brushes_write(const char* path, const char* json) {
    return guarded([&] {
        auto list = Json::parse(json ? json : "");
        if (!list || !list->isArray()) return failed("not a list of brushes");
        std::vector<BrushPreset> brushes;
        for (const Json& j : list->asArray()) brushes.push_back({j.at("name").asString(), j.at("group").asString(), brushFromJson(j.at("brush"))});
        const std::vector<uint8_t> bytes = writeAbr(brushes);
        std::ofstream f(pathFromUtf8(path ? path : ""), std::ios::binary);
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        f.close();
        return f ? 1 : failed("the file could not be written");
    }, 0);
}
struct qd_photo_raw {
    RawSource from;
    RawFixed fixed;  // with its places mended
    std::string about = "{}";  // of the camera
};
const char* qd_photo_raw_values_json(void) {
    return guarded([&]() -> const char* {
        const auto list = [](std::span<const RawValue> values) {
            Json all = Json::array();
            for (const RawValue& v : values) { Json o = Json::object(); o["id"] = Json(std::string(v.id)); o["label"] = Json(std::string(v.label)); o["panel"] = Json(std::string(v.panel)); o["group"] = Json(std::string(v.group)); o["min"] = Json(v.min); o["max"] = Json(v.max); o["start"] = Json(v.start); o["unit"] = Json(std::string(v.unit)); o["digits"] = Json(v.digits); all.push(std::move(o)); }
            return all;
        };
        Json j = Json::object();
        j["whole"] = list(rawValues());
        j["mask"] = list(rawLocalValues());
        Json looks = Json::array();
        for (const RawProfile& p : rawLooks()) { Json o = Json::object(); o["group"] = Json(std::string(p.group)); o["name"] = Json(std::string(p.name)); looks.push(std::move(o)); }
        j["looks"] = std::move(looks);
        return keep(j.dump(0));
    }, "{}");
}
qd_photo_raw* qd_photo_raw_open(qd_photo* doc) {
    if (!doc) { failed("no document"); return nullptr; }
    return guarded([&]() -> qd_photo_raw* {
        auto from = doc->doc.rawSource();
        if (!from) { failed(from.error().message); return nullptr; }
        return new qd_photo_raw{std::move(*from), {}, "{}"};
    }, static_cast<qd_photo_raw*>(nullptr));
}
struct qd_photo_liquid {
    RawSource from;
    LiquidNet net;
    std::vector<LiquidStroke> done, undone;
    bool pin = true;
    void again() { net = LiquidNet(from.area()); for (const LiquidStroke& s : done) net.play(s); }
};
qd_photo_liquid* qd_photo_liquid_open(qd_photo* doc) {
    if (!doc) { failed("no document"); return nullptr; }
    return guarded([&]() -> qd_photo_liquid* {
        auto from = doc->doc.rawSource();
        if (!from) { failed(from.error().message); return nullptr; }
        auto out = std::make_unique<qd_photo_liquid>();
        out->from = std::move(*from);
        out->net = LiquidNet(out->from.area());
        return out.release();
    }, static_cast<qd_photo_liquid*>(nullptr));
}
void qd_photo_liquid_close(qd_photo_liquid* net) { delete net; }
void qd_photo_liquid_area(const qd_photo_liquid* net, int at[4]) { if (net && at) { const Rect r = net->from.area(); at[0] = r.x; at[1] = r.y; at[2] = r.w; at[3] = r.h; } }
int qd_photo_liquid_begin(qd_photo_liquid* net, const char* stroke) {
    if (!net) return failed("nothing is open");
    return guarded([&] {
        Json one = Json::array();
        one.push(parsed(stroke));
        auto s = liquidFromJson(one);
        if (s.empty()) return failed("there is no such tool");
        net->pin = s.front().pin;
        net->net.play(s.front());
        net->done.push_back(std::move(s.front()));
        net->undone.clear();
        return 1;
    }, 0);
}
int qd_photo_liquid_to(qd_photo_liquid* net, double x, double y, double seconds) {
    if (!net || net->done.empty() || !std::isfinite(x + y + seconds)) return failed("no stroke was begun");
    return guarded([&] {
        LiquidStroke& s = net->done.back();
        if (s.points.size() >= 20000) return failed("the stroke is too long");
        s.points.push_back({static_cast<float>(std::clamp(x, -1e6, 1e6)), static_cast<float>(std::clamp(y, -1e6, 1e6)), static_cast<float>(std::clamp(seconds, 0.0, 10.0))});
        net->net.to(s, s.points.size() - 1);
        return 1;
    }, 0);
}
int qd_photo_liquid_undo(qd_photo_liquid* net, int steps) {
    if (!net) return 0;
    return guarded([&] {
        int n = 0;
        for (; steps > 0 && !net->done.empty(); --steps, ++n) { net->undone.push_back(std::move(net->done.back())); net->done.pop_back(); }
        for (; steps < 0 && !net->undone.empty(); ++steps, ++n) { net->done.push_back(std::move(net->undone.back())); net->undone.pop_back(); }
        if (n) net->again();
        return n ? 1 : 0;
    }, 0);
}
const char* qd_photo_liquid_strokes(qd_photo_liquid* net) { return net ? guarded([&]() -> const char* { return keep(liquidToJson(net->done).dump(0)); }, "[]") : "[]"; }
int qd_photo_liquid_load(qd_photo_liquid* net, const char* strokes) {
    if (!net) return failed("nothing is open");
    return guarded([&] {
        auto j = Json::parse(strokes ? strokes : "");
        if (!j || !j->isArray()) return failed("this is not a net that was kept");
        net->done = liquidFromJson(*j);
        net->undone.clear();
        net->again();
        return 1;
    }, 0);
}
int qd_photo_liquid_draw(qd_photo_liquid* net, double x, double y, double scale, int w, int h, int show, int colour, uint8_t* rgba) {
    if (!net || !rgba || w < 1 || h < 1 || w > 16384 || h > 16384 || !(scale > 0) || !std::isfinite(x + y + scale)) return failed("not a picture");
    return guarded([&] {
        const LiquidNet none(net->from.area());
        const auto px = liquified(show & 2 ? none : net->net, net->from, {x, y, scale, w, h}, net->pin, show & 1, {static_cast<uint8_t>(colour >> 16), static_cast<uint8_t>(colour >> 8), static_cast<uint8_t>(colour)});
        std::ranges::copy(px, rgba);
        return 1;
    }, 0);
}
int qd_photo_liquid_net(qd_photo_liquid* net, double x, double y, double by[3]) { if (!net || !by) return 0; const auto m = net->net.moved(x, y); by[0] = m[0]; by[1] = m[1]; by[2] = net->net.held(x, y); return 1; }
qd_photo* qd_photo_smart_open(qd_photo* doc, uint32_t layer) {
    if (!doc) { failed("no document"); return nullptr; }
    return guarded([&]() -> qd_photo* {
        const Layer* l = doc->doc.find(layer);
        if (!l || !l->smart) { failed("the layer is not a smart object"); return nullptr; }
        auto out = std::make_unique<qd_photo>(Document(*l->smart->inside, "Open"));
        setPlatformText(out->doc);
        return out.release();
    }, nullptr);
}
int qd_photo_smart_put(qd_photo* doc, uint32_t layer, qd_photo* inside) {
    if (!doc || !inside) return failed("no document");
    return guarded([&] {
        if (auto r = doc->doc.putInside(layer, inside->doc.state()); !r) return failed(r.error().message);
        doc->doc.commit("Update Smart Object");
        return 1;
    }, 0);
}
int qd_photo_smart_replace(qd_photo* doc, uint32_t layer, const char* path) {
    if (!doc) return failed("no document");
    return guarded([&] {
        auto from = openFile(path ? path : "");
        if (!from) return failed(from.error().message);
        if (auto r = doc->doc.putInside(layer, std::move(from->state), [&] { const auto n = std::filesystem::path(reinterpret_cast<const char8_t*>(path)).filename().u8string(); return std::string(n.begin(), n.end()); }()); !r) return failed(r.error().message);
        doc->doc.commit("Replace Contents");
        return 1;
    }, 0);
}
int qd_photo_smart_place(qd_photo* doc, const char* path, double x, double y) {
    if (!doc) return failed("no document");
    return guarded([&] {
        auto from = openFile(path ? path : "");
        if (!from) return failed(from.error().message);
        const auto name = std::filesystem::path(reinterpret_cast<const char8_t*>(path)).stem().u8string();
        if (auto r = doc->doc.addSmart(std::move(from->state), std::string(name.begin(), name.end()), {static_cast<float>(x), static_cast<float>(y)}); !r) return failed(r.error().message);
        return 1;
    }, 0);
}
void qd_photo_smart_stage(qd_photo* doc, int below) { if (doc) doc->doc.smartStage(below); }
int qd_photo_gallery_area(qd_photo* doc, int at[4]) {
    if (!doc || !at) return failed("no document");
    return guarded([&] {
        auto r = doc->doc.galleryArea();
        if (!r) return failed(r.error().message);
        at[0] = r->x; at[1] = r->y; at[2] = r->w; at[3] = r->h;
        return 1;
    }, 0);
}
int qd_photo_gallery_draw(qd_photo* doc, const char* effects, int x, int y, int w, int h, uint8_t* rgba) {
    if (!doc || !rgba || w < 1 || h < 1 || w > 16384 || h > 16384) return failed("not a picture");
    return guarded([&] {
        auto j = Json::parse(effects ? effects : "");
        if (!j) return failed(j.error().message);
        auto px = doc->doc.galleryLook(filtersFromJson(*j), {x, y, w, h});
        if (!px) return failed(px.error().message);
        std::ranges::copy(*px, rgba);
        return 1;
    }, 0);
}
int qd_photo_is_raw(const char* path) { return path && isCameraFile(path) ? 1 : 0; }
qd_photo_raw* qd_photo_raw_open_file(const char* path) {
    return guarded([&]() -> qd_photo_raw* {
        SensorPicture p;
        auto from = openCamera(path ? path : "", &p);
        if (!from) { failed(from.error().message); return nullptr; }
        Json j = Json::object();
        j["maker"] = Json(p.maker); j["model"] = Json(p.model); j["lens"] = Json(p.lens); j["taken"] = Json(p.taken);
        j["iso"] = Json(p.iso); j["shutter"] = Json(p.shutter); j["aperture"] = Json(p.aperture); j["focal"] = Json(p.focal);
        const auto light = from->camera()->seen;
        j["kelvin"] = Json(std::round(light[0] / 50) * 50); j["tint"] = Json(std::round(light[1]));
        return new qd_photo_raw{std::move(*from), {}, j.dump(0)};
    }, static_cast<qd_photo_raw*>(nullptr));
}
const char* qd_photo_raw_camera_json(const qd_photo_raw* raw) { return raw ? raw->about.c_str() : "{}"; }
qd_photo* qd_photo_raw_make(qd_photo_raw* raw, const char* settings, const char* name) {
    if (!raw) { failed("nothing is open"); return nullptr; }
    return guarded([&]() -> qd_photo* {
        const Raw r = rawFromJson(parsed(settings));
        const Rect a = raw->from.area();
        const std::vector<uint8_t> px = develop(r, raw->fixed.of(r, raw->from), {static_cast<double>(a.x), static_cast<double>(a.y), 1, a.w, a.h});
        if (px.empty()) { failed("there is nothing to develop"); return nullptr; }
        State s;
        s.width = a.w;
        s.height = a.h;
        auto ink = std::make_shared<Raster>();
        ink->write({0, 0, a.w, a.h}, px.data());
        Layer l;
        l.name = name && *name ? name : "Background";
        l.pixels = std::move(ink);
        s.layers.push_back(std::move(l));
        auto doc = std::make_unique<qd_photo>(Document(std::move(s), "Open"));
        setPlatformText(doc->doc);
        return doc.release();
    }, static_cast<qd_photo*>(nullptr));
}
void qd_photo_raw_close(qd_photo_raw* raw) { delete raw; }
void qd_photo_raw_area(const qd_photo_raw* raw, int at[4]) {
    if (!raw || !at) return;
    const Rect r = raw->from.area();
    at[0] = r.x; at[1] = r.y; at[2] = r.w; at[3] = r.h;
}
struct qd_photo_plugin {
    std::unique_ptr<PluginRun> run;
    Rect may;
};
extern "C++" {  // it gives back a class, which a function of C cannot
namespace {
Result<PluginAsk> pluginAsk(qd_photo* doc, const char* options, Rect& may) {
    auto w = doc->doc.wholeLayer();
    if (!w) return w.error();
    const Json o = parsed(options);
    PluginAsk a;
    a.w = w->w; a.h = w->h; a.rgba = std::move(w->rgba); a.selection = std::move(w->selection); a.filter = may = w->may;
    a.ppi = doc->doc.state().ppi;
    a.title = o.at("title").asString();
    a.silent = o.at("silent").asBool();
    const auto list = [&](const char* k, auto& to) { const auto& l = o.at(k).asArray(); using T = std::decay_t<decltype(to[0])>; for (size_t i = 0; i < to.size() && i < l.size(); ++i) to[i] = static_cast<T>(std::clamp(l[i].asNumber(), sizeof(T) == 1 ? 0.0 : -1e6, sizeof(T) == 1 ? 255.0 : 1e6)); };
    list("fore", a.fore);
    list("back", a.back);
    list("window", a.window);
    return a;
}
}  // namespace
}
const char* qd_photo_plugins_json(const char* folders) {
    return guarded([&]() -> const char* {
        std::vector<std::string> all = pluginFolders();
        for (const Json& f : parsed(folders).asArray()) all.push_back(f.asString());
        Json out = Json::array();
        for (const FilterPlugin& p : findFilterPlugins(all)) {
            Json j = Json::object();
            j["path"] = Json(p.path); j["name"] = Json(p.name); j["category"] = Json(p.category); j["entry"] = Json(p.entry);
            if (!p.why.empty()) j["why"] = Json(p.why);
            if (p.told) { Json t = Json::array(); for (const std::uint8_t v : p.takes) t.push(Json(static_cast<int>(v))); j["takes"] = std::move(t); }
            out.push(std::move(j));
        }
        return keep(out.dump(0));
    }, "[]");
}
qd_photo_plugin* qd_photo_plugin_start(qd_photo* doc, const char* plugin, const char* options) {
    if (!doc) { failed("no document"); return nullptr; }
    return guarded([&]() -> qd_photo_plugin* {
        const Json j = parsed(plugin);
        FilterPlugin p{j.at("path").asString(), j.at("name").asString(), j.at("category").asString(), j.at("entry").asString(), j.at("why").asString(), j.contains("takes"), {}};
        const auto& takes = j.at("takes").asArray();
        for (size_t i = 0; i < p.takes.size() && i < takes.size(); ++i) p.takes[i] = static_cast<std::uint8_t>(std::clamp(takes[i].asNumber(), 0.0, 255.0));
        auto out = std::make_unique<qd_photo_plugin>();
        auto ask = pluginAsk(doc, options, out->may);
        if (!ask) { failed(ask.error().message); return nullptr; }
        auto run = PluginRun::start(p, std::move(*ask));
        if (!run) { failed(run.error().message); return nullptr; }
        out->run = std::move(*run);
        return out.release();
    }, static_cast<qd_photo_plugin*>(nullptr));
}
int qd_photo_plugin_again(qd_photo_plugin* run, qd_photo* doc, const char* options) {
    if (!run || !doc) return failed("no document");
    return guarded([&] {
        if (!run->run->alive()) return failed("the plug-in's process has ended");
        auto ask = pluginAsk(doc, options, run->may);
        if (!ask) return failed(ask.error().message);
        const auto r = run->run->again(std::move(*ask));
        return r ? 1 : failed(r.error().message);
    }, 0);
}
int qd_photo_plugin_state(qd_photo_plugin* run, int* percent) {
    if (!run) { failed("no plug-in"); return -1; }
    if (percent) *percent = run->run->progress();
    switch (run->run->state()) {
        case PluginRun::State::Running: return 0;
        case PluginRun::State::Done: return 1;
        case PluginRun::State::Cancelled: return 2;
        case PluginRun::State::Failed: break;
    }
    failed(run->run->why());
    return -1;
}
int qd_photo_plugin_apply(qd_photo_plugin* run, qd_photo* doc) {
    if (!run || !doc) return failed("no document");
    return guarded([&] {
        const std::vector<uint8_t> px = run->run->take();
        const auto r = doc->doc.applyWhole(px, run->may);
        if (!r) return failed(r.error().message);
        doc->doc.commit(run->run->plugin().name);
        return 1;
    }, 0);
}
void qd_photo_plugin_cancel(qd_photo_plugin* run) { if (run) run->run->cancel(); }
void qd_photo_plugin_close(qd_photo_plugin* run) { delete run; }

int qd_photo_raw_draw(qd_photo_raw* raw, const char* settings, double x, double y, double scale, int w, int h, int show, uint8_t* rgba, uint32_t* counts) {
    if (!raw || !rgba || w < 1 || h < 1 || w > 16384 || h > 16384 || !(scale > 0) || !std::isfinite(x + y + scale)) return failed("not a picture");
    return guarded([&] {
        RawSeen seen;
        const Raw r = rawFromJson(parsed(settings));
        const std::vector<uint8_t> px = develop(r, raw->fixed.of(r, raw->from), {x, y, scale, w, h}, counts ? &seen : nullptr, show);
        if (px.empty()) return failed("there is nothing to develop");
        std::ranges::copy(px, rgba);
        if (counts) for (size_t c = 0; c < 3; ++c) std::ranges::copy(seen.count[c], counts + c * 256);
        return 1;
    }, 0);
}
const char* qd_photo_raw_ask(qd_photo_raw* raw, const char* what, const char* settings, const char* args) {
    if (!raw || !what) { failed("nothing was asked"); return ""; }
    return guarded([&]() -> const char* {
        Raw r = rawFromJson(parsed(settings));
        const Json a = parsed(args);
        const std::string_view ask = what;
        const auto colour = [&](const Raw& of) {
            const std::vector<uint8_t> px = develop(of, raw->from, {a.at("x").asNumber() - 2.5, a.at("y").asNumber() - 2.5, 1, 5, 5});
            std::array<double, 4> s{};
            for (size_t i = 0; i < px.size(); i += 4) { for (size_t c = 0; c < 3; ++c) s[c] += px[i + c] * px[i + 3]; s[3] += px[i + 3]; }
            std::array<float, 3> v{};
            if (s[3] > 0) for (size_t c = 0; c < 3; ++c) v[c] = static_cast<float>(s[c] / s[3] / 255);
            return v;
        };
        if (ask == "auto") rawAuto(raw->from, r);
        else if (ask == "upright") { const std::string how = a.at("how").asString(); rawUpright(raw->from, how == "auto" ? Upright::Auto : how == "level" ? Upright::Level : how == "vertical" ? Upright::Vertical : how == "full" ? Upright::Full : how == "guided" ? Upright::Guided : Upright::Off, r); }
        else if (ask == "under" || ask == "over") {  // points of the result in the picture as it was, and back
            const RawMap map(r, raw->from.area());
            Json out = Json::array();
            const auto& p = a.at("points").asArray();
            for (size_t i = 0; i + 1 < p.size(); i += 2) { double px = p[i].asNumber(), py = p[i + 1].asNumber(); if (ask == "over") map.over(px, py); else if (map.moves()) (void)map.under(px, py); out.push(Json(px)); out.push(Json(py)); }
            return keep(out.dump(0));
        } else if (ask == "place") {  // where a mended place takes from
            const auto i = static_cast<size_t>(std::max(0.0, a.at("index").asNumber()));
            if (i >= r.fixes.size()) { failed("there is no such place"); return ""; }
            Raw before = r;
            before.fixes.resize(i);
            const auto by = rawPlace(r.fixes[i], raw->fixed.of(before, raw->from));
            return keep(Json(Json::Array{Json(by[0]), Json(by[1])}).dump(0));
        } else if (ask == "neutral" && raw->from.camera()) {
            std::array<float, 3> v{};
            RawMap map(r, raw->from.area());
            double px = a.at("x").asNumber(), py = a.at("y").asNumber();
            if (map.moves()) (void)map.under(px, py);
            for (int i = -2; i <= 2; ++i) for (int k = -2; k <= 2; ++k) { const auto s = raw->from.at(px + k, py + i, 1); for (size_t c = 0; c < 3; ++c) v[c] += s[c] / 25; }
            const auto light = rawNeutralLight(*raw->from.camera(), v);
            r.white = {std::round(light[0] / 10) * 10, std::round(light[1])};
        } else if (ask == "grey") {  // all of it together, most of the way to grey
            if (!raw->from.camera()) { failed("only for the file of a camera"); return ""; }
            const Rect at = raw->from.area();
            const double step = std::max(at.w, at.h) / 48.0;
            std::array<double, 3> s{};
            for (double y = at.y + step / 2; y < at.bottom(); y += step) for (double x = at.x + step / 2; x < at.right(); x += step) { const auto p = raw->from.at(x, y, step); const double hi = std::max({p[0], p[1], p[2]}), lo = std::min({p[0], p[1], p[2]}); if (hi < 0.05 || hi > 1.1) continue; const double k = std::pow(lo / hi, 2.0); for (size_t c = 0; c < 3; ++c) s[c] += p[c] * k; }
            const double most = std::max({s[0], s[1], s[2]});
            if (most <= 0) { failed("there is nothing to go by"); return ""; }
            const auto light = rawNeutralLight(*raw->from.camera(), {static_cast<float>(s[0] / most * 0.6), static_cast<float>(s[1] / most * 0.6), static_cast<float>(s[2] / most * 0.6)});
            const auto was = raw->from.camera()->seen;
            r.white = {static_cast<float>(std::round(std::exp(std::log(was[0]) + (std::log(light[0]) - std::log(was[0])) * 0.75) / 50) * 50), std::round(was[1] + (light[1] - was[1]) * 0.75f)};
        } else if (ask == "neutral") { const auto [temp, tint] = rawNeutral(colour(Raw{})); r.set("temp", temp); r.set("tint", tint); }
        else if (ask == "colour") {
            const auto v = colour(r);
            const float hi = std::max({v[0], v[1], v[2]}), lo = std::min({v[0], v[1], v[2]}), d = hi - lo, l = (hi + lo) / 2;
            const float h = d <= 0 ? 0 : hi == v[0] ? std::fmod((v[1] - v[2]) / d + 6, 6.0f) : hi == v[1] ? (v[2] - v[0]) / d + 2 : (v[0] - v[1]) / d + 4;
            Json j = Json::object();
            j["rgb"] = Json(Json::Array{Json(v[0]), Json(v[1]), Json(v[2])});
            j["hsl"] = Json(Json::Array{Json(h / 6), Json(d <= 0 ? 0.0f : d / std::max(1e-6f, 1 - std::fabs(2 * l - 1))), Json(l)});
            return keep(j.dump(0));
        } else { failed("nobody knows \"" + std::string(ask) + "\""); return ""; }
        return keep(rawToJson(r).dump(0));
    }, "");
}
const char* qd_photo_text_json(qd_photo* doc, uint32_t layer) {
    if (!doc) { failed("no document"); return ""; }
    return guarded([&]() -> const char* {
        auto set = doc->doc.textPlaces(layer);
        if (!set) { failed(set.error().message); return ""; }
        const Layer& l = *doc->doc.find(layer);
        const bool stands = l.text.vertical;
        const float bw = std::max(1.0f, set->right - set->left), bh = std::max(1.0f, set->bendBottom - set->bendTop);
        const auto put = [&](Json& to, float x, float y) {
            const Point p = l.at.at(bent(l.text.warp, {x, y}, set->left, set->bendTop, bw, bh));
            to.push(Json(std::round(p.x * 100) / 100));
            to.push(Json(std::round(p.y * 100) / 100));
        };
        Json j = Json::object(), frame = Json::array(), lines = Json::array();
        put(frame, set->left, set->top); put(frame, set->right, set->top); put(frame, set->right, set->bottom); put(frame, set->left, set->bottom);
        j["frame"] = std::move(frame);
        j["more"] = Json(set->more);
        j["vertical"] = Json(stands);
        for (const TextLine& t : set->lines) {
            Json one = Json::object(), carets = Json::array(), cells = Json::array(), base = Json::array();
            one["begin"] = Json(static_cast<double>(t.begin)); one["end"] = Json(static_cast<double>(t.end)); one["rtl"] = Json(t.rtl);
            if (stands) { put(base, t.right, t.top); put(base, t.right, t.bottom); } else { put(base, t.left, t.baseline); put(base, t.right, t.baseline); }
            for (const float p : t.places) if (stands) { put(carets, t.left, p); put(carets, t.right, p); } else { put(carets, p, t.top); put(carets, p, t.bottom); }
            for (const auto& [from, to] : t.cells)
                if (stands) { put(cells, t.left, from); put(cells, t.right, from); put(cells, t.right, to); put(cells, t.left, to); }
                else { put(cells, from, t.top); put(cells, to, t.top); put(cells, to, t.bottom); put(cells, from, t.bottom); }
            one["base"] = std::move(base);
            one["carets"] = std::move(carets);
            one["cells"] = std::move(cells);
            lines.push(std::move(one));
        }
        j["lines"] = std::move(lines);
        return keep(j.dump(0));
    }, "");
}
const char* qd_photo_font_styles_json(const char* family) {
    return guarded([&]() -> const char* {
        Json all = Json::array();
        for (const FontStyle& s : stylesOf(family ? family : "")) all.push(Json(Json::Array{Json(s.name), Json(s.weight), Json(s.italic ? 1 : 0)}));
        return keep(all.dump(0));
    }, "[]");
}
const char* qd_photo_font_json(const char* family, int weight, int italic) {
    return guarded([&]() -> const char* {
        const std::string name = family ? family : "";
        Json j = Json::object(), glyphs = Json::array(), features = Json::array();
        for (const GlyphInfo& g : glyphsOf(name, weight, italic != 0)) glyphs.push(Json(Json::Array{Json(static_cast<double>(g.glyph)), Json(static_cast<double>(g.letter)), Json(g.name)}));
        for (const std::string& f : text::fontFeatures(text::resolveFont(name, weight, italic != 0))) features.push(Json(f));
        j["glyphs"] = std::move(glyphs);
        j["features"] = std::move(features);
        return keep(j.dump(0));
    }, "{}");
}
const char* qd_photo_alternates_json(qd_photo* doc, uint32_t layer, unsigned letter) {
    if (!doc) { failed("no document"); return "[]"; }
    return guarded([&]() -> const char* {
        const Layer* l = doc->doc.find(layer);
        if (!l || l->kind != Kind::Text) { failed("the layer is not text"); return "[]"; }
        Json all = Json::array();
        for (const Alternate& a : alternatesOf(l->text, letter)) { Json one = Json::object(); one["feature"] = Json(a.feature); one["glyph"] = Json(static_cast<double>(a.glyph)); all.push(std::move(one)); }
        return keep(all.dump(0));
    }, "[]");
}
int qd_photo_glyph(const char* family, int weight, int italic, unsigned glyph, int w, int h, uint8_t* cover) {
    if (!cover || w < 1 || h < 1 || w > 2048 || h > 2048) return failed("not a size");
    return guarded([&] { std::ranges::copy(glyphPicture(family ? family : "", weight, italic != 0, glyph, w, h), cover); return 1; }, 0);
}
const char* qd_photo_notes_json(qd_photo* doc) { return doc ? doc->notes.c_str() : "[]"; }

void qd_photo_use_card(int on) { card::use(on != 0); }
const char* qd_photo_card_json(void) {
    return guarded([] {
        const card::Work w = card::done();
        Json j = Json::object();
        j["on"] = Json(helper() != nullptr);
        j["working"] = Json(card::inUse());
        if (const gpu::DevicePtr d = gpu::defaultDeviceIfReady()) {
            j["name"] = Json(d->info().name);
            j["memoryMB"] = Json(static_cast<double>(d->info().memoryBytes >> 20));
            j["software"] = Json(d->info().software);
        }
        j["flattened"] = Json(static_cast<double>(w.flattened));
        j["filtered"] = Json(static_cast<double>(w.filtered));
        j["refused"] = Json(static_cast<double>(w.refused));
        return keep(j.dump(0));
    }, "{}");
}

}
