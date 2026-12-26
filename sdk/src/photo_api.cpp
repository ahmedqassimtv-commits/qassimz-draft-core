// EffectDraft Suite - C API of photo documents, the part shared by the desktop library and the web module.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>

#include "photo_api.hpp"
#include "qd/photo/Pattern.h"
#include "qd/photo/Commands.h"

using namespace qd;
using namespace qd::photo;
using namespace qd::photo::api;

namespace {
#if defined(__wasm__)
std::string g_photoError, g_photoText;  // the module has one thread
#else
thread_local std::string g_photoError, g_photoText;
#endif

const char* text(const char* s) { return s ? s : ""; }
int answer(const Result<void>& r) { return r ? 1 : failed(r.error().message); }
constexpr const char* kNoDocument = "no document";

bool parseColour(const char* s, Colour& out) {
    unsigned v = 0;
    const std::string h = text(s);
    if (h.size() != 7 || h[0] != '#') return false;
    for (size_t i = 1; i < 7; ++i) {
        const char c = h[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        v = v * 16 + static_cast<unsigned>(d);
    }
    out = {static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v), 255};
    return true;
}
bool finite(std::initializer_list<double> v) { return std::ranges::all_of(v, [](double d) { return std::isfinite(d) && std::fabs(d) < 1e7; }); }

int drawn(qd_photo* doc, const qd_photo_view* v, uint8_t* rgba, bool again, int* at) {
    if (!doc) return failed(kNoDocument);
    if (!v || !rgba || v->width < 1 || v->height < 1 || !(v->zoom > 0.0005 && v->zoom <= 256) || !finite({v->x, v->y})) return failed("not a view");
    return guarded([&] {
        const Rect r = doc->doc.draw({v->zoom, v->x, v->y, v->width, v->height, v->ants, v->ants_scale}, rgba, again);
        if (at) { at[0] = r.x; at[1] = r.y; at[2] = r.w; at[3] = r.h; }
        return 1;
    }, 0);
}
} // namespace

namespace qd::photo::api {
int failed(std::string why) { g_photoError = std::move(why); return 0; }
#if defined(__wasm__) || defined(QD_PHOTO_NO_TEXT)
void setPlatformText(Document&) {}  // the page draws text and gives its pixels
#endif
const char* keep(std::string t) { g_photoText = std::move(t); return g_photoText.c_str(); }
} // namespace qd::photo::api

extern "C" {

const char* qd_photo_last_error(void) { return g_photoError.c_str(); }

qd_photo* qd_photo_new(int width, int height, const char* background) {
    return guarded([&]() -> qd_photo* {
        if (width < 1 || height < 1 || width > 300000 || height > 300000) { failed("the size must be 1 to 300000 pixels"); return nullptr; }
        State s;
        s.width = width;
        s.height = height;
        Layer l;
        auto px = std::make_shared<Raster>(4);
        Colour c;
        const bool filled = parseColour(background, c);
        if (filled) px->fill({0, 0, width, height}, c);
        l.name = filled ? "Background" : "Layer 1";
        l.pixels = std::move(px);
        s.layers.push_back(std::move(l));
        auto doc = std::make_unique<qd_photo>(Document(std::move(s), "New"));
        setPlatformText(doc->doc);
        return doc.release();
    }, nullptr);
}
void qd_photo_free(qd_photo* doc) { std::unique_ptr<qd_photo>{doc}; }

int qd_photo_do(qd_photo* doc, const char* command, const char* args) {
    if (!doc) return failed(kNoDocument);
    return guarded([&] {
        Json j = Json::object();
        if (args && *args) {
            auto parsed = Json::parse(args);
            if (!parsed) return failed("the command's values are not JSON: " + parsed.error().message);
            j = std::move(*parsed);
        }
        return answer(run(doc->doc, text(command), j));
    }, 0);
}
const char* qd_photo_commands_json(void) {
    return guarded([] {
        Json a = Json::array();
        for (const CommandInfo& c : commands()) {
            Json j = Json::object();
            j["name"] = Json(std::string(c.name));
            j["label"] = Json(std::string(c.label));
            a.push(std::move(j));
        }
        return keep(a.dump(0));
    }, "[]");
}
const char* qd_photo_patterns_json(void) {
    return guarded([] {
        Json all = Json::array();
        for (const PatternPtr& p : knownPatterns()) {
            Json j = Json::object();
            j["id"] = Json(p->id); j["name"] = Json(p->name); j["width"] = Json(p->width); j["height"] = Json(p->height);
            all.push(std::move(j));
        }
        return keep(all.dump(0));
    }, "[]");
}
const char* qd_photo_effects_json(void) { return guarded([] { return keep(describeEffects().dump(0)); }, "[]"); }
const char* qd_photo_adjustments_json(void) { return guarded([] { return keep(describeAdjustments().dump(0)); }, "[]"); }
const char* qd_photo_filters_json(void) { return guarded([] { return keep(describeFilters().dump(0)); }, "[]"); }
const char* qd_photo_json(qd_photo* doc) {
    if (!doc) return "{}";
    return guarded([&] { return keep(describe(doc->doc).dump(0)); }, "{}");
}
int qd_photo_mark_saved(qd_photo* doc) {
    if (!doc) return failed(kNoDocument);
    doc->doc.markSaved();
    return 1;
}

qd_photo* qd_photo_snapshot(qd_photo* doc) {
    if (!doc) { failed(kNoDocument); return nullptr; }
    return guarded([&]() -> qd_photo* {
        auto copy = std::make_unique<qd_photo>(Document(doc->doc.state(), "Copy"));
        setPlatformText(copy->doc);
        return copy.release();
    }, nullptr);
}
qd_photo* qd_photo_opened(qd_photo* doc) {
    if (!doc) { failed(kNoDocument); return nullptr; }
    return guarded([&]() -> qd_photo* {
        auto copy = std::make_unique<qd_photo>(Document(doc->doc.opened(), "Copy"));
        setPlatformText(copy->doc);
        return copy.release();
    }, nullptr);
}
int qd_photo_layer_bounds(qd_photo* doc, uint32_t layer, int bounds[4]) {
    if (!doc) return failed(kNoDocument);
    if (!bounds) return failed("there is nowhere to put the answer");
    if (!doc->doc.find(layer)) return failed("no such layer");
    const Rect r = doc->doc.bounds(layer);
    bounds[0] = r.x; bounds[1] = r.y; bounds[2] = r.w; bounds[3] = r.h;
    return 1;
}
int qd_photo_mark_saved_at(qd_photo* doc, int index) {
    if (!doc) return failed(kNoDocument);
    if (index >= 0) doc->doc.markSavedAt(static_cast<size_t>(index));
    return 1;
}
int qd_photo_history_limit(qd_photo* doc, int steps) {
    if (!doc) return failed(kNoDocument);
    doc->doc.setHistoryLimit(static_cast<size_t>(std::max(1, steps)));
    return 1;
}
int qd_photo_start_resolution(qd_photo* doc, float ppi) {
    if (!doc) return failed(kNoDocument);
    doc->doc.setResolution(ppi);
    doc->doc.restart();
    return 1;
}

int qd_photo_add_pixels(qd_photo* doc, const char* name, const uint8_t* rgba, int x, int y, int width, int height) {
    if (!doc) return failed(kNoDocument);
    if (!rgba || width < 1 || height < 1 || width > 300000 || height > 300000) return failed("there is no picture to add");
    return guarded([&] {
        doc->doc.addPixels(text(name), {x, y, width, height}, rgba);
        doc->doc.commit("Place");
        return 1;
    }, 0);
}

uint32_t qd_photo_place(qd_photo* doc, uint32_t onto, const char* name, const uint8_t* rgba, int x, int y, int width, int height) {
    if (!doc) return static_cast<uint32_t>(failed(kNoDocument));
    if (!rgba || width < 1 || height < 1 || width > 300000 || height > 300000) return static_cast<uint32_t>(failed("there is no picture to add"));
    return guarded([&]() -> uint32_t {
        const Rect r{x, y, width, height};
        const LayerId id = onto ? doc->doc.addOnto(onto, text(name), r, rgba) : doc->doc.addPixels(text(name), r, rgba);
        return id ? id : static_cast<uint32_t>(failed("no such layer"));
    }, 0u);
}

int qd_photo_stroke_begin(qd_photo* doc, int ink, const qd_photo_brush* b, const char* colour, float x, float y, float pressure, float dx, float dy) {
    if (!doc) return failed(kNoDocument);
    if (!b || ink < 0 || ink >= static_cast<int>(Ink::Count) || !finite({x, y, pressure, dx, dy, b->size, b->hardness, b->opacity, b->flow, b->spacing})) return failed("not a brush");
    return guarded([&] {
        Colour c{0, 0, 0, 255};
        (void)parseColour(colour, c);
        const Brush brush{b->size, b->hardness, b->opacity, b->flow, std::clamp(b->spacing, 0.0f, 10.0f), b->pressure_size != 0, b->pressure_flow != 0};
        return answer(doc->doc.strokeBegin(static_cast<Ink>(ink), brush, c, {x, y}, std::clamp(pressure, 0.0f, 1.0f), {dx, dy}));
    }, 0);
}
namespace {
bool penOf(const qd_photo_pen* p, Pen& out) {
    if (!p) return true;
    if (!finite({p->pressure, p->tilt, p->leaning, p->turn, p->wheel})) return false;
    out.pressure = std::clamp(p->pressure, 0.0f, 1.0f);
    out.tilt = std::clamp(p->tilt, 0.0f, 1.0f);
    out.leaning = std::remainder(p->leaning, 360.0f);
    out.turn = std::remainder(p->turn, 360.0f);
    out.wheel = std::clamp(p->wheel, 0.0f, 1.0f);
    return true;
}
Brush brushOf(const char* json) {
    if (!json || !*json) return {};
    auto j = Json::parse(json);
    return j ? brushFromJson(*j) : Brush{};
}
}  // namespace
int qd_photo_stroke_start(qd_photo* doc, int ink, const char* brush, const char* colour, float x, float y, const qd_photo_pen* pen, float dx, float dy) {
    if (!doc) return failed(kNoDocument);
    Pen held;
    if (ink < 0 || ink >= static_cast<int>(Ink::Count) || !finite({x, y, dx, dy}) || !penOf(pen, held)) return failed("not a brush");
    return guarded([&] {
        Colour c{0, 0, 0, 255};
        (void)parseColour(colour, c);
        return answer(doc->doc.strokeBegin(static_cast<Ink>(ink), brushOf(brush), c, {x, y}, held, {dx, dy}));
    }, 0);
}
int qd_photo_stroke_pen(qd_photo* doc, float x, float y, const qd_photo_pen* pen) {
    if (!doc || !doc->doc.stroking()) return failed("no stroke is being made");
    Pen held;
    if (!finite({x, y}) || !penOf(pen, held)) return failed("not a point");
    return guarded([&] { doc->doc.strokeTo({x, y}, held); return 1; }, 0);
}
int qd_photo_stroke_hold(qd_photo* doc) {
    if (!doc || !doc->doc.stroking()) return failed("no stroke is being made");
    return guarded([&] { doc->doc.strokeHold(); return 1; }, 0);
}
const char* qd_photo_brushes_json(void) {
    return guarded([] {
        Json list = Json::array();
        for (const BrushPreset& p : ownBrushes()) { Json j = Json::object(); j["name"] = Json(p.name); j["group"] = Json(p.group); j["brush"] = brushToJson(p.brush); list.push(std::move(j)); }
        return keep(list.dump(0));
    }, "[]");
}
const char* qd_photo_tips_json(void) {
    return guarded([] {
        Json list = Json::array();
        for (const BrushTipPtr& t : knownTips()) { Json j = Json::object(); j["id"] = Json(t->id); j["name"] = Json(t->name); j["width"] = Json(t->width); j["height"] = Json(t->height); list.push(std::move(j)); }
        return keep(list.dump(0));
    }, "[]");
}
int qd_photo_brush_preview(const char* brush, int w, int h, uint8_t* cover) {
    if (!cover || w < 1 || h < 1 || w > 4096 || h > 4096) return failed("not a size");
    return guarded([&] { std::ranges::copy(strokePreview(brushOf(brush), w, h), cover); return 1; }, 0);
}
int qd_photo_brush_mark(const char* brush, int w, int h, uint8_t* cover) {
    if (!cover || w < 1 || h < 1 || w > 4096 || h > 4096) return failed("not a size");
    return guarded([&] {
        const Brush b = brushOf(brush);
        const BrushTipPtr tip = b.tip.empty() ? nullptr : tipOf(b.tip);
        const Mark m{static_cast<float>(w) / 2, static_cast<float>(h) / 2, std::min(b.size, static_cast<float>(std::min(w, h) - 2)), b.angle, b.roundness, b.flipX, b.flipY};
        std::vector<float> out(static_cast<size_t>(w) * h);
        coverOf(m, tip.get(), b.hardness, b.pencil, {0, 0, w, h}, out);
        std::ranges::transform(out, cover, [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); });
        return 1;
    }, 0);
}
const char* qd_photo_brush_define(qd_photo* doc, const char* name) {
    if (!doc) { failed(kNoDocument); return ""; }
    return guarded([&]() -> const char* {
        auto tip = tipFrom(doc->doc, name ? name : "");
        if (!tip) { failed(tip.error().message); return ""; }
        Json j = Json::object();
        j["id"] = Json((*tip)->id);
        j["width"] = Json((*tip)->width);
        j["height"] = Json((*tip)->height);
        return keep(j.dump(0));
    }, "");
}
int qd_photo_stroke_to(qd_photo* doc, float x, float y, float pressure) {
    if (!doc || !doc->doc.stroking()) return failed("no stroke is being made");
    if (!finite({x, y, pressure})) return failed("not a point");
    return guarded([&] { doc->doc.strokeTo({x, y}, std::clamp(pressure, 0.0f, 1.0f)); return 1; }, 0);
}
int qd_photo_stroke_end(qd_photo* doc, const char* label) {
    if (!doc) return failed(kNoDocument);
    return guarded([&] {
        if (!doc->doc.strokeEnd()) return failed("no stroke is being made");
        doc->doc.commit(*text(label) ? label : "Brush");
        return 1;
    }, 0);
}

int qd_photo_transform_begin(qd_photo* doc) {
    if (!doc) return failed(kNoDocument);
    return guarded([&] { return answer(doc->doc.transformBegin()); }, 0);
}
int qd_photo_transform_begin_as(qd_photo* doc, int how) {
    if (!doc) return failed(kNoDocument);
    if (how < 0 || how > 2) return failed("no such way to move");
    return guarded([&] { return answer(doc->doc.transformBegin(static_cast<Document::Moves>(how))); }, 0);
}
int qd_photo_transform_box(const qd_photo* doc, double box[4]) {
    if (!doc || !box || !doc->doc.transforming()) return failed("no transform is open");
    const Rect& r = doc->doc.transformBox();
    box[0] = r.x; box[1] = r.y; box[2] = r.w; box[3] = r.h;
    return 1;
}
int qd_photo_transform_bend(qd_photo* doc, const char* bend) {
    if (!doc) return failed(kNoDocument);
    return guarded([&] { return answer(doc->doc.transformBend(bendFromJson(parsed(bend)))); }, 0);
}
int qd_photo_bend_at(const char* bend, int back, const double* from, int count, double* to) {
    if (!from || !to || count < 0) return failed("no places");
    return guarded([&] {
        const Bend b = bendFromJson(parsed(bend));
        if (!(b.w > 0) || !(b.h > 0)) return failed("the box is empty");
        for (int i = 0; i < count; ++i) {
            const Spot p{from[i * 2], from[i * 2 + 1]}, q = back ? b.back(p) : b(p);
            to[i * 2] = q.x;
            to[i * 2 + 1] = q.y;
        }
        return 1;
    }, 0);
}
const char* qd_photo_bend_mesh(const char* bend, const char* how) {
    return guarded([&]() -> const char* {
        Bend b = bendFromJson(parsed(bend));
        const Json h = parsed(how);
        const auto had = [&](std::string_view style) {  // a style becomes points of its own when it is taken by hand
            const Bend was = b;
            b.warp = {};
            b.mesh = flatMesh(b.across, b.down);
            if (style == "none" || !(was.w > 0)) return;
            Bend only = was;
            only.corners = Bend{}.corners;
            only.at = {};
            // Points of the curves so that they pass where the style goes at every third of a part.
            const size_t cols = static_cast<size_t>(b.cols()) * 3 + 1, rows = static_cast<size_t>(b.rows()) * 3 + 1;
            for (Spot& p : b.mesh) { const Spot q = only({was.x + p.x * was.w, was.y + p.y * was.h}); p = {(q.x - was.x) / was.w, (q.y - was.y) / was.h}; }
            const auto pull = [&](size_t a, size_t step) {
                const Spot p0 = b.mesh[a], f = b.mesh[a + step], g = b.mesh[a + 2 * step], p3 = b.mesh[a + 3 * step];
                b.mesh[a + step] = {(-5 * p0.x + 18 * f.x - 9 * g.x + 2 * p3.x) / 6, (-5 * p0.y + 18 * f.y - 9 * g.y + 2 * p3.y) / 6};
                b.mesh[a + 2 * step] = {(2 * p0.x - 9 * f.x + 18 * g.x - 5 * p3.x) / 6, (2 * p0.y - 9 * f.y + 18 * g.y - 5 * p3.y) / 6};
            };
            for (size_t r = 0; r < rows; ++r) for (size_t c = 0; c + 3 < cols; c += 3) pull(r * cols + c, 1);
            for (size_t c = 0; c < cols; ++c) for (size_t r = 0; r + 3 < rows; r += 3) pull(r * cols + c, cols);
        };
        if (b.mesh.empty() || b.warp.style != "none") had(b.warp.style);
        if (h.contains("split")) {
            const std::string way = h.at("split").asString();
            if (way != "level") splitMesh(b, true, h.at("x").asNumber());
            if (way != "upright") splitMesh(b, false, h.at("y").asNumber());
        } else if (h.contains("join")) joinMesh(b, h.at("join").asString() != "level", static_cast<size_t>(std::clamp(h.at("which").asNumber(), 0.0, 1000.0)));
        else if (h.at("parts").isArray() && h.at("parts").asArray().size() == 2) {
            const Json::Array n = h.at("parts").asArray();
            for (const bool upright : {true, false}) {
                auto& splits = upright ? b.across : b.down;
                while (!splits.empty()) joinMesh(b, upright, splits.size() - 1);
                const int parts = static_cast<int>(std::clamp(n[upright ? 0 : 1].asNumber(1), 1.0, double(kMeshParts)));
                for (int i = 1; i < parts; ++i) splitMesh(b, upright, static_cast<double>(i) / parts);
            }
        }
        return keep(bendToJson(b).dump(0));
    }, "");
}
const char* qd_photo_net(const qd_photo* doc) {
    if (!doc || !doc->doc.net()) return "";
    return guarded([&]() -> const char* {
        const Net& n = *doc->doc.net();
        Json j = Json::object(), to = Json::array(), cells = Json::array(), from = Json::array();
        for (const double v : {n.x, n.y, n.across, n.down}) from.push(Json(v));
        j["from"] = std::move(from);
        j["cols"] = Json(n.cols);
        j["rows"] = Json(n.rows);
        for (const Spot& p : n.to) { to.push(Json(p.x)); to.push(Json(p.y)); }
        for (int y = 0; y < n.rows; ++y) for (int x = 0; x < n.cols; ++x) cells.push(Json(n.there(x, y) ? 1 : 0));
        j["to"] = std::move(to);
        j["cells"] = std::move(cells);
        return keep(j.dump(0));
    }, "");
}
int qd_photo_transform_to(qd_photo* doc, double a, double b, double c, double d, double e, double f) {
    if (!doc) return failed(kNoDocument);
    if (!finite({a, b, c, d, e, f})) return failed("not a matrix");
    return guarded([&] { return answer(doc->doc.transformTo({a, b, c, d, e, f})); }, 0);
}
int qd_photo_transform_end(qd_photo* doc, int keepIt, const char* label) {
    if (!doc || !doc->doc.transforming()) return failed("no transform is open");
    return guarded([&] {
        doc->doc.transformEnd(keepIt != 0);
        if (keepIt) doc->doc.commit(*text(label) ? label : "Free Transform");
        return 1;
    }, 0);
}

int qd_photo_draw(qd_photo* doc, const qd_photo_view* v, uint8_t* rgba) { return drawn(doc, v, rgba, false, nullptr); }
int qd_photo_redraw(qd_photo* doc, const qd_photo_view* v, uint8_t* rgba, int at[4]) { return drawn(doc, v, rgba, true, at); }
int qd_photo_thumbnail(qd_photo* doc, uint32_t layer, int mask, int width, int height, uint8_t* rgba) {
    if (!doc) return failed(kNoDocument);
    if (!rgba || width < 1 || height < 1 || width > 4096 || height > 4096) return failed("not a thumbnail size");
    if (!doc->doc.find(layer)) return failed("no such layer");
    return guarded([&] { doc->doc.thumbnail(layer, mask, width, height, rgba); return 1; }, 0);
}
int qd_photo_pixels(qd_photo* doc, int x, int y, int width, int height, uint8_t* rgba) {
    if (!doc) return failed(kNoDocument);
    if (!rgba || width < 1 || height < 1) return failed("there is nothing to read");
    return guarded([&] {
        flatten(nodesOf(doc->doc.state().layers), {x, y, width, height}, rgba);
        return 1;
    }, 0);
}
int qd_photo_copy(qd_photo* doc, int merged, int at[4], uint8_t* rgba) {
    if (!doc) return failed(kNoDocument);
    if (!at) return failed("nowhere to put the size");
    return guarded([&] {
        Rect r;
        auto px = doc->doc.copyPixels(merged != 0, r);
        if (!px) return failed(px.error().message);
        at[0] = r.x; at[1] = r.y; at[2] = r.w; at[3] = r.h;
        if (rgba) std::ranges::copy(*px, rgba);
        return 1;
    }, 0);
}
uint32_t qd_photo_layer_at(qd_photo* doc, float x, float y) {
    if (!doc || !finite({x, y})) return 0;
    return guarded([&]() -> uint32_t { return doc->doc.layerAt({x, y}); }, 0u);
}

}
