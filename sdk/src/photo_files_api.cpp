// EffectDraft Suite - C API of photo documents: files (desktop only).
#include <algorithm>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "photo_api.hpp"
#include "qd/core/Json.h"
#include "qd/core/SafeFile.h"
#include "qd/gpu/Gpu.h"
#include "qd/photo/Brush.h"
#include "qd/photo/Card.h"
#include "qd/photo/Files.h"
#include "qd/photo/Type.h"
#include "qd/text/Text.h"

using namespace qd;
using namespace qd::photo;
using namespace qd::photo::api;

namespace {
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
const char* qd_photo_text_json(qd_photo* doc, uint32_t layer) {
    if (!doc) { failed("no document"); return ""; }
    return guarded([&]() -> const char* {
        auto set = doc->doc.textPlaces(layer);
        if (!set) { failed(set.error().message); return ""; }
        const Affine m = doc->doc.find(layer)->at;
        Json j = Json::object(), lines = Json::array();
        j["at"] = Json(Json::Array{Json(m.a), Json(m.b), Json(m.c), Json(m.d), Json(m.e), Json(m.f)});
        j["left"] = Json(set->left); j["top"] = Json(set->top); j["right"] = Json(set->right); j["bottom"] = Json(set->bottom); j["more"] = Json(set->more);
        for (const TextLine& l : set->lines) {
            Json one = Json::object(), places = Json::array();
            one["begin"] = Json(static_cast<double>(l.begin)); one["end"] = Json(static_cast<double>(l.end)); one["top"] = Json(l.top); one["bottom"] = Json(l.bottom); one["baseline"] = Json(l.baseline); one["left"] = Json(l.left); one["right"] = Json(l.right); one["rtl"] = Json(l.rtl);
            for (const float x : l.places) places.push(Json(x));
            one["places"] = std::move(places);
            lines.push(std::move(one));
        }
        j["lines"] = std::move(lines);
        return keep(j.dump(0));
    }, "");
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
