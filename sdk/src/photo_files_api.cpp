// EffectDraft Suite - C API of photo documents: files (desktop only).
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
void setPlatformText(Document& doc) { doc.setTextPainter(engineText()); }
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
