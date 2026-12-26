// FotoDraft 2027 - smart objects: opening what one holds beside the picture, its filters listed under it in the layers, and
// any of them opened again with the values it has.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
constexpr float kLine = 24;
}  // namespace

bool Editor::staysFilter(std::string_view command) { return command.starts_with("filter.") || command == "image.adjust"; }
// The values a filter is run with, and which one of the object's it takes the place of while that one is open.
Json Editor::asSmart(const std::string& command, Json args) const {
    if (m_smartAt >= 0 && staysFilter(command)) args["smartAt"] = Json(m_smartAt);
    return args;
}
void Editor::leaveSmart() {
    if (m_smartAt < 0) return;
    m_smartAt = -1;
    m_smartArgs = Json();
    if (photo()) qd_photo_smart_stage(photo(), -1);
}

void Editor::openSmartFilter(int at) {
    const Json* a = activeLayer();
    if (!a || !a->contains("smart") || at < 0 || at >= static_cast<int>(a->at("smart").at("filters").size())) return;
    const Json f = a->at("smart").at("filters").asArray()[static_cast<std::size_t>(at)];
    const std::string command = f.at("command").asString();
    finishTool(true);
    m_smartAt = at;
    m_smartArgs = f.at("args");
    qd_photo_smart_stage(photo(), at);  // a window shows the object as it is under this one
    if (command == "filter.gallery") openGallery();
    else if (command == "filter.raw") openRaw();
    else if (command == "filter.liquify") openLiquify();
    else if (command == "filter.puppet" || command == "filter.planes") openWarping(command == "filter.planes");
    else if (command == "filter.sharpen") { m_smartArgs["amount"] = Json(m_smartArgs.at("amount").asNumber(1) * 100); sharpenForm(); }
    else if (command == "filter.blur") filterForm("gaussian");
    else if (command == "image.adjust") adjustForm(m_smartArgs.at("type").asString());
    else filterForm(m_smartArgs.at("type").asString());
    if (!m_form && !m_gallery && !m_raw && !m_liquid && !m_warping) { leaveSmart(); say(f.at("label").asString() + " has nothing to set"); }
}
// What a form begins with when it is of a filter that is there already.
void Editor::takeSmart(Form& f) const {
    if (m_smartAt < 0 || !m_smartArgs.isObject()) return;
    for (FormItem& i : f.items) {
        if (!m_smartArgs.contains(i.key)) continue;
        const Json& v = m_smartArgs.at(i.key);
        if (v.isString()) i.text = v.asString();
        else if (v.isBool()) i.value = v.asBool() ? 1 : 0;
        else if (v.isNumber()) i.value = v.asNumber();
        else if (v.isArray() && i.kind == FormKind::Curve) { i.points.clear(); for (const Json& p : v.asArray()) i.points.push_back({static_cast<float>(p.asArray()[0].asNumber()), static_cast<float>(p.asArray()[1].asNumber())}); }
    }
}

void Editor::smartBlending(int at) {
    const Json* a = activeLayer();
    if (!a || !a->contains("smart")) return;
    const Json now = a->at("smart").at("filters").asArray()[static_cast<std::size_t>(at)];
    Form f;
    f.title = "Blending Options (" + now.at("label").asString() + ")";
    FormItem i;
    i.kind = FormKind::Choice; i.key = "blend"; i.label = "Mode"; i.text = now.at("blend").asString();
    for (const Row& r : blendRows({}, false)) if (!r.ui.empty()) i.choices.emplace_back(r.ui, r.label);
    f.items.push_back(i);
    i = {}; i.key = "opacity"; i.label = "Opacity"; i.unit = "%"; i.value = now.at("opacity").asNumber(1) * 100; f.items.push_back(i);
    const Json id = a->at("id");
    previewCommand("smart.filter", [id, at](const Form& k) { return object({{"id", id}, {"at", Json(at)}, {"blend", Json(k.find("blend")->text)}, {"opacity", Json(k.number("opacity") / 100)}}); }, std::move(f));
}

bool Editor::smartAct(const std::string& ui) {
    const Json* a = activeLayer();
    const bool smart = a && a->contains("smart");
    if (ui == "smart.ready") { if (smart) say("The layer is a smart object already: its filters stay filters"); else run("smart.convert"); return true; }
    if (!smart) { say("Select a smart object"); return false; }
    const auto id = static_cast<std::uint32_t>(a->at("id").asNumber());
    const std::string name = a->at("name").asString();
    if (ui == "smart.edit") {
        const std::uint64_t from = m_docs[m_at].key;
        for (std::size_t i = 0; i < m_docs.size(); ++i)
            if (m_docs[i].parent == from && m_docs[i].parentLayer == id) { land(); m_at = i; refresh(); return true; }  // it is open already
        qd_photo* p = qd_photo_smart_open(photo(), id);
        if (!p) return fails();
        addDoc(p, name, {});
        m_docs[m_at].parent = from;
        m_docs[m_at].parentLayer = id;
        qd_photo_mark_saved(photo());
        refresh();
        say("Save puts it back into the picture it came from");
    } else if (ui == "smart.replace") {
        const std::string path = m_host.openFile();
        if (path.empty()) return false;
        if (!qd_photo_smart_replace(photo(), id, path.c_str())) return fails();
        refresh();
    } else if (ui == "smart.export") {
        const std::string path = m_host.saveFile(name, "ftd");
        if (path.empty()) return false;
        const std::unique_ptr<qd_photo, Free> in(qd_photo_smart_open(photo(), id));
        if (!in || !qd_photo_save(in.get(), path.c_str(), 95)) return fails();
        say("The contents were written");
    } else return false;
    return true;
}
// Save, in a tab that holds what a smart object holds. False: the picture it came from is closed, so it is saved as a file.
bool Editor::saveInside() {
    Doc& d = m_docs[m_at];
    const auto it = std::ranges::find(m_docs, d.parent, &Doc::key);
    if (!d.parent || it == m_docs.end()) return false;
    if (!qd_photo_smart_put(it->photo.get(), d.parentLayer, d.photo.get())) { d.parent = 0; return false; }  // the layer is gone
    it->seen = {};
    qd_photo_mark_saved(d.photo.get());
    refresh();
    say("\"" + it->name + "\" shows the change");
    return true;
}

// The object's filters under its row: an eye for all, one for each, the last that is done on top.
float Editor::smartLines(const Json& layer) const {
    const std::size_t n = layer.contains("smart") ? layer.at("smart").at("filters").size() : 0;
    return n ? kLine * static_cast<float>(n + 1) + 2 : 0;
}
void Editor::drawSmartLines(const Json& layer, std::uint32_t id, float left, float top, float right) {
    const Json& s = layer.at("smart");
    const auto& list = s.at("filters").asArray();
    const Json who(static_cast<double>(id));
    const bool all = s.at("on").asBool(true);
    const std::string base = "layer:" + std::to_string(id);
    const auto choose_ = [this, id] { if (static_cast<std::uint32_t>(m_info.at("active").asNumber()) != id) run("layer.select", object({{"id", Json(static_cast<double>(id))}})); };
    const Rect head{left, top, right - left, kLine};
    hit(head, base + ".smart").down = [choose_](const Mouse&) { choose_(); };
    iconButton(base + ".smart.eye", all ? "eye" : "eye-off", {head.x + 2, head.y + 2, 20, 20}, all ? "Hide the filters" : "Show the filters", [this, who, all] { run("smart.filters", object({{"id", who}, {"on", Json(!all)}})); }, false, {}, 13);
    float x = head.x + 28;
    if (s.contains("masked")) {
        Thumb& t = m_smartThumbs[id];
        const int tw = static_cast<int>(20 * m_c->scale().factor());
        if (t.serial != m_serial || t.px.width != tw) { t = {m_serial, {tw, tw, std::vector<std::uint8_t>(static_cast<std::size_t>(tw) * tw * 4)}}; qd_photo_thumbnail(photo(), id, 2, tw, tw, t.px.rgba.data()); }
        const Rect b{x, head.y + 2, 20, 20};
        m_c->fillRect(b, ControlInk::field);
        m_c->drawImage(t.px.rgba.data(), tw, tw, tw * 4, b);
        m_c->strokeRect(b, 1, ControlInk::border);
        Hit& h = hit(b, base + ".smart.mask");
        h.tip = "Where the filters are seen";
        h.down = [this, who, choose_](const Mouse& m) {
            choose_();
            std::vector<Row> rows(2);
            rows[0].label = "Invert"; rows[0].ui = "invert"; rows[1].label = "Delete Filter Mask"; rows[1].ui = "delete";
            openMenu(std::move(rows), m.x, m.y + 8, [this, who](const Row& q) { run("smart.mask", object({{"id", who}, {"from", Json(q.ui)}})); });
        };
        x += 28;
    }
    text("Smart Filters", {x, head.y, right - x - 6, kLine}, 12, all ? C::text : C::textOff);
    for (std::size_t k = 0; k < list.size(); ++k) {
        const std::size_t i = list.size() - 1 - k;
        const Json& f = list[i];
        const bool on = f.at("on").asBool(true);
        const std::string key = base + ".smart" + std::to_string(i);
        const Rect r{left, top + kLine * static_cast<float>(k + 1), right - left, kLine};
        lit(r, 5, key);
        Hit& h = hit(r, key);
        h.tip = "Double click: its values; drag it over or under the others";
        const int at = static_cast<int>(i), last = static_cast<int>(list.size()) - 1;
        h.down = [this, choose_, at, who](const Mouse& m) {
            choose_();
            m_drag.sy = m.y;
            m_smartDrag = m.twice || m.button ? -1 : at;
            if (m.button == 1) {
                std::vector<Row> rows(3);
                rows[0].label = "Edit Smart Filter\u2026"; rows[0].ui = "edit"; rows[1].label = "Edit Blending Options\u2026"; rows[1].ui = "blend"; rows[2].label = "Delete Smart Filter"; rows[2].ui = "delete";
                openMenu(std::move(rows), m.x, m.y, [this, at, who](const Row& q) { if (q.ui == "edit") openSmartFilter(at); else if (q.ui == "blend") smartBlending(at); else run("smart.filter", object({{"id", who}, {"at", Json(at)}, {"delete", Json(true)}})); });
            } else if (m.twice) openSmartFilter(at);
        };
        h.up = [this, at, last, who](const Mouse& m) {
            const int to = std::clamp(at - static_cast<int>(std::lround((m.y - static_cast<float>(m_drag.sy)) / kLine)), 0, last);
            if (std::exchange(m_smartDrag, -1) == at && to != at && m.button == 0) run("smart.filter", object({{"id", who}, {"at", Json(at)}, {"to", Json(to)}, {"label", Json("Smart Filter Order")}}));
        };
        iconButton(key + ".eye", on ? "eye" : "eye-off", {r.x + 16, r.y + 2, 20, 20}, on ? "Hide" : "Show", [this, who, at, on] { run("smart.filter", object({{"id", who}, {"at", Json(at)}, {"on", Json(!on)}})); }, false, {}, 13);
        text(f.at("label").asString(), {r.x + 42, r.y, r.w - 42 - 30, r.h}, 12, all && on ? C::text : C::textOff);
        iconButton(key + ".blend", "properties", {r.right() - 28, r.y + 2, 22, 20}, "Its blending mode and opacity", [this, at, choose_] { choose_(); smartBlending(at); }, false, {}, 13);
    }
}

}  // namespace foto
