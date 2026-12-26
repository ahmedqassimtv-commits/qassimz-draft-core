// EffectDraft Suite - C API of photo documents: files (desktop only).
#include <exception>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "photo_api.hpp"
#include "qd/core/Json.h"
#include "qd/gpu/Gpu.h"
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
