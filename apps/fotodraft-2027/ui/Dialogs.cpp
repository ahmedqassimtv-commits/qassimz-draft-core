// FotoDraft 2027 - dialogs: one form, filled in differently by each. The picture changes behind it while it is open.
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"
#include "Version.h"

namespace foto {
using namespace draftui;
using qd::Json;
using Item = FormKind;

double Editor::Form::number(const std::string& key) const { const FormItem* i = find(key); return i ? i->value : 0; }
const Editor::FormItem* Editor::Form::find(const std::string& key) const {
    const auto i = std::ranges::find(items, key, &FormItem::key);
    return i == items.end() ? nullptr : &*i;
}

void Editor::openForm(Form f) {
    m_field.reset();
    m_popups.clear();
    m_formLeaving.reset();
    m_form = std::move(f);
    m_form->born = m_clock;
    m_formDirty = m_form->changed != nullptr;
    redraw();
}
void Editor::closeForm(bool ok) {
    if (!m_form) return;
    if (ok && m_form->done && !m_form->done(*m_form)) { redraw(); return; }
    const auto cancelled = ok ? std::function<void()>() : m_form->cancelled;
    if (m_motion) { m_formLeaving = std::move(m_form); m_formLeft = m_clock; }
    m_form.reset();
    m_formDirty = false;
    m_field.reset();
    if (cancelled) cancelled();
    redraw();
}

void Editor::drawForm() {
    if (!m_form) {
        if (!m_formLeaving) return;
        std::swap(m_form, m_formLeaving);
        ghost(m_formLeft, motion::closeMs, [this] { drawForm(); });
        std::swap(m_form, m_formLeaving);
        return;
    }
    const float in = m_ghost ? 1.0f : since(m_form->born, motion::openMs);
    if (!m_ghost) m_painter.place(in, 0);
    hit({0, 0, m_w, m_h}, "form.behind").down = [](const Mouse&) {};
    const bool preview = m_form->changed != nullptr && m_form->cancelled != nullptr;
    if (!preview) m_c->fillRect({0, 0, m_w, m_h}, rgba(0x00000099));  // a preview keeps the picture as it is
    const float w = 360, pad = 20;
    const auto heightOf = [](const FormItem& i) { return i.kind == Item::Curve ? 216.0f : i.kind == Item::Check ? 32.0f : i.kind == Item::Text ? 26.0f : i.kind == Item::Number && i.max > i.min && i.max - i.min < 5000 ? 52.0f : 40.0f; };
    float h = 52 + 58;
    for (const FormItem& i : m_form->items) h += heightOf(i);
    const bool list = m_form->items.size() > 12;  // the shortcuts: two columns of text
    if (list) h = std::min(m_h - 60, 620.0f);
    const float wide = list ? std::min(m_w - 60, 760.0f) : w;
    if (m_form->x < 0) { m_form->x = preview && m_view.w > 0 ? std::max(12.0f, m_view.right() - wide - 24) : std::round((m_w - wide) / 2); m_form->y = preview && m_view.w > 0 ? m_view.y + 24 : std::round((m_h - h) / 2); }
    m_form->x = std::clamp(m_form->x, 6.0f, std::max(6.0f, m_w - wide - 6));
    m_form->y = std::clamp(m_form->y, 6.0f, std::max(6.0f, m_h - h - 6));
    const Rect r{m_form->x, m_form->y, wide, h};
    if (!m_ghost) m_painter.place(in, (1 - in) * motion::openRise);
    card(r, m_form->title);
    hit(r, "form");
    Hit& t = hit({r.x, r.y, r.w, 46}, "form.title", Cursor::Arrow);
    t.down = [this](const Mouse& m) { m_drag.sx = m.x - m_form->x; m_drag.sy = m.y - m_form->y; };
    t.drag = [this](const Mouse& m) { m_form->x = m.x - m_drag.sx; m_form->y = std::max(6.0f, m.y - m_drag.sy); };
    const auto touched = [this](const std::string& key) { if (m_form->changed) { m_form->changed(*m_form, key); m_formDirty = true; } };
    float y = r.y + 52;
    if (list) {
        const float col = (r.w - 2 * pad - 24) / 2, rowH = 22;
        const int per = static_cast<int>((r.h - 52 - 62) / rowH);
        const int first = static_cast<int>(m_propScroll) * 2 * per;
        const int pages = (static_cast<int>(m_form->items.size()) + 2 * per - 1) / (2 * per);
        for (int k = 0; k < 2 * per && first + k < static_cast<int>(m_form->items.size()); ++k) {
            const FormItem& i = m_form->items[static_cast<std::size_t>(first + k)];
            const float x = r.x + pad + static_cast<float>(k / per) * (col + 24), yy = y + static_cast<float>(k % per) * rowH;
            text(i.label, {x, yy, col - 130, rowH}, 12, i.text.empty() ? C::textStrong : C::text, i.text.empty() ? 600 : 400);
            text(i.text, {x + col - 130, yy, 130, rowH}, 11, C::textMuted, 400, 2, true);
        }
        if (pages > 1) {
            iconButton("form.back", "chevron-left", {r.x + pad, r.bottom() - 39, 28, 28}, "Earlier", [this] { m_propScroll = std::max(0.0f, m_propScroll - 1); });
            text(std::to_string(static_cast<int>(m_propScroll) + 1) + " / " + std::to_string(pages), {r.x + pad + 34, r.bottom() - 39, 50, 28}, 12, C::textMuted, 400, 1);
            iconButton("form.more", "chevron-right", {r.x + pad + 90, r.bottom() - 39, 28, 28}, "Later", [this, pages] { m_propScroll = std::min(static_cast<float>(pages - 1), m_propScroll + 1); });
        }
        button("form.ok", "Close", {r.right() - pad - 84, r.bottom() - 37, 84, S::control}, [this] { m_propScroll = 0; closeForm(true); }, true);
        if (!m_ghost) m_painter.place(1, 0);
        return;
    }
    for (std::size_t n = 0; n < m_form->items.size(); ++n) {
        const FormItem& i = m_form->items[n];
        const Rect q{r.x + pad, y, r.w - 2 * pad, 28};
        const std::string id = "form:" + i.key;
        switch (i.kind) {
        case Item::Number: {
            const bool slides = heightOf(i) > 50, fine = i.max - i.min <= 45 || i.unit == "fine";
            text(i.label, {q.x, q.y, q.w - 108, slides ? 24.0f : 28.0f}, 12.5f, C::text);
            const auto set = [this, n, touched, fine](double v, bool) { m_form->items[n].value = fine ? std::round(v * 100) / 100 : std::round(v); touched(m_form->items[n].key); };
            number(id, "", {q.right() - 100, q.y, 100, slides ? 24.0f : 28.0f}, i.value, i.min, i.max, fine ? 0.1 : 1, i.unit == "fine" ? "" : i.unit, set, fine ? 2 : 0);
            if (slides) slider(id + ".s", {q.x - 6, q.y + 26, q.w + 12, 18}, i.value, i.min, i.max, set);
            break;
        }
        case Item::Check: checkbox(id, i.label, q.x, q.y, 26, i.value >= 0.5, [this, n, touched] { m_form->items[n].value = m_form->items[n].value >= 0.5 ? 0 : 1; touched(m_form->items[n].key); }); break;
        case Item::Colour:
            text(i.label, {q.x, q.y, 110, q.h}, 12.5f, C::text);
            swatch({q.x + 112, q.y + 3, 36, 22}, i.text, 4);
            button(id, "Use foreground", {q.right() - 126, q.y, 126, 28}, [this, n, touched] { m_form->items[n].text = m_front; touched(m_form->items[n].key); });
            break;
        case Item::Choice: {
            text(i.label, {q.x, q.y, 110, q.h}, 12.5f, C::text);
            std::string shown = i.text;
            for (const auto& [v, name] : i.choices) if (v == i.text) shown = name;
            dropdown(id, shown, {q.x + 112, q.y, q.w - 112, 28}, [this, n, q, touched, choices = i.choices] {
                std::vector<Row> rows;
                for (const auto& [v, name] : choices) { Row k; k.label = name; k.ui = v; rows.push_back(k); }
                openMenu(rows, q.x + 112, q.y + 32, [this, n, touched](const Row& k) { if (m_form) { m_form->items[n].text = k.ui; touched(m_form->items[n].key); } });
            });
            break;
        }
        case Item::Curve:
            curveBox(id, {q.x + (q.w - 200) / 2, q.y, 200, 200}, i.points, [this, n, touched](std::vector<std::array<float, 2>> p, bool) { m_form->items[n].points = std::move(p); touched(m_form->items[n].key); });
            break;
        case Item::Text: text(i.label, {q.x, q.y - 4, q.w, 22}, 12, C::textMuted); break;
        }
        y += heightOf(i);
    }
    const float ow = std::max(84.0f, measure(m_form->ok, 12, 500) + 28);
    button("form.ok", m_form->ok, {r.right() - pad - ow, r.bottom() - 37, ow, S::control}, [this] { closeForm(true); }, true);
    button("form.cancel", "Cancel", {r.right() - pad - ow - 8 - 84, r.bottom() - 37, 84, S::control}, [this] { closeForm(false); });
    if (!m_ghost) m_painter.place(1, 0);
}

opening::Look openingLook(const Paths& paths) {
    opening::Look k;
    k.name = "FotoDraft";
    k.year = "2027";
    k.version = FOTODRAFT_VERSION;
    k.artwork = "Photo Cuts study";
    k.accent = rgb(0x39C9D6);
    k.light = rgb(0x9FEEF4);
    k.deep = rgb(0x23A3B0);
    k.back = rgb(0x090C0E);
    k.heart = rgb(0x124C54);
    k.mid = rgb(0x0B2025);
    k.mark = {{{0, 0}, {240, 0}, {240, 240}, {0, 240}}, {{240, 102}, {120, 120}, {240, 138}}, {{0, 102}, {120, 120}, {0, 138}}};
    k.markSvg = paths.mark;
    k.wordmarkSvg = paths.wordmark;
    return k;
}

// ---------------------------------------------------------------- the forms
void Editor::previewCommand(const std::string& command, const std::function<Json(const Form&)>& args, Form f) {
    // While it is open the layer is changed for show and put back before every new try; OK runs it once for real.
    f.changed = [this, command, args](Form& k, const std::string& key) {
        if (!key.empty()) return;  // the values settle first: tick() asks again with no key
        qd_photo_do(photo(), "history.revert", nullptr);
        Json j = args(k);
        j["live"] = Json(true);
        if (!qd_photo_do(photo(), command.c_str(), j.dump(0).c_str())) fails();
        refresh();
    };
    f.cancelled = [this] { run("history.revert"); };
    f.done = [this, command, args](Form& k) {
        qd_photo_do(photo(), "history.revert", nullptr);
        const Json j = args(k);
        if (!run(command, j)) return true;
        if (command.rfind("filter.", 0) == 0) { m_lastFilter = command; m_lastFilterArgs = j; }
        return true;
    };
    openForm(std::move(f));
}

void Editor::adjustForm(const std::string& type) {
    auto all = Json::parse(qd_photo_adjustments_json());
    if (!all) return;
    for (const Json& t : all->asArray()) {
        if (t.at("id").asString() != type) continue;
        Form f;
        f.title = t.at("label").asString();
        if (t.at("curve").asBool()) { FormItem i; i.kind = Item::Curve; i.key = "points"; i.points = {{0, 0}, {255, 255}}; f.items.push_back(i); }
        for (const Json& v : t.at("values").asArray()) {
            if (v.contains("channel")) continue;
            FormItem i;
            i.key = v.at("name").asString();
            i.label = v.at("label").asString();
            i.unit = v.at("unit").asString();
            i.kind = i.unit == "on" ? Item::Check : Item::Number;
            i.min = v.at("min").asNumber();
            i.max = v.at("max").asNumber();
            i.value = v.at("start").asNumber();
            f.items.push_back(i);
        }
        const int colours = static_cast<int>(t.at("colours").asNumber());
        for (int k = 0; k < colours; ++k) { FormItem i; i.kind = Item::Colour; i.key = colours == 2 && k == 0 ? "dark" : "light"; i.label = colours == 1 ? "Colour" : k ? "Highlights" : "Shadows"; i.text = colours == 1 ? "#EC8A00" : k ? "#FFFFFF" : "#000000"; f.items.push_back(i); }
        previewCommand("image.adjust", [type](const Form& k) {
            Json j = object({{"type", Json(type)}});
            for (const FormItem& i : k.items) {
                if (i.kind == Item::Colour) j[i.key] = Json(i.text);
                else if (i.kind == Item::Curve) { Json p = Json::array(); for (const auto& [x, y] : i.points) p.push(Json(Json::Array{Json(x), Json(y)})); j[i.key] = std::move(p); }
                else j[i.key] = Json(i.value);
            }
            return j;
        }, std::move(f));
        return;
    }
}

void Editor::sharpenForm() {
    Form f;
    f.title = "Unsharp Mask";
    FormItem i;
    i.key = "amount"; i.label = "Amount"; i.unit = "%"; i.min = 1; i.max = 500; i.value = 100; f.items.push_back(i);
    i.key = "radius"; i.label = "Radius"; i.unit = "px"; i.min = 0.1; i.max = 40; i.value = 1.5; f.items.push_back(i);
    previewCommand("filter.sharpen", [](const Form& k) { return object({{"radius", Json(k.number("radius"))}, {"amount", Json(k.number("amount") / 100)}}); }, std::move(f));
}

void Editor::filterForm(const std::string& type) {
    auto all = Json::parse(qd_photo_filters_json());
    if (!all) return;
    const auto& list = all->asArray();
    const auto t = std::ranges::find_if(list, [&](const Json& k) { return k.at("id").asString() == type; });
    if (t == list.end()) return;
    // The same chances while its values are tried, and others the next time it is chosen.
    const Json fixed = object({{"type", Json(type)}, {"front", Json(m_front)}, {"back", Json(m_back)}, {"seed", Json(1.0 + m_ticks % 100000)}});
    Form f;
    f.title = t->at("label").asString();
    for (const Json& v : t->at("values").asArray()) {
        FormItem i;
        i.key = v.at("name").asString();
        i.label = v.at("label").asString();
        if (v.contains("choices")) {
            i.kind = Item::Choice;
            for (const Json& c : v.at("choices").asArray()) i.choices.emplace_back(c.asArray()[0].asString(), c.asArray()[1].asString());
            i.text = i.choices.front().first;
        } else {
            i.unit = v.at("unit").asString();
            i.kind = i.unit == "on" ? Item::Check : Item::Number;
            i.min = v.at("min").asNumber();
            i.max = v.at("max").asNumber();
            i.value = v.at("start").asNumber();
        }
        f.items.push_back(std::move(i));
    }
    if (f.items.empty()) {  // nothing to ask
        if (run("filter.run", fixed)) { m_lastFilter = "filter.run"; m_lastFilterArgs = fixed; }
        return;
    }
    previewCommand("filter.run", [fixed](const Form& k) {
        Json j = fixed;
        for (const FormItem& i : k.items) j[i.key] = i.kind == Item::Choice ? Json(i.text) : i.kind == Item::Check ? Json(i.value >= 0.5) : Json(i.value);
        return j;
    }, std::move(f));
}

void Editor::newForm() {
    Form f;
    f.title = "New document";
    f.ok = "Create";
    FormItem i;
    i.kind = Item::Choice; i.key = "preset"; i.label = "Size"; i.text = "1920x1080";
    i.choices = {{"1920x1080", "Screen 1920 \u00D7 1080"}, {"1080x1080", "Square post 1080 \u00D7 1080"}, {"1080x1350", "Portrait post 1080 \u00D7 1350"}, {"1080x1920", "Story 1080 \u00D7 1920"}, {"3840x2160", "4K 3840 \u00D7 2160"}, {"2480x3508", "A4 at 300 ppi"}, {"custom", "Custom"}};
    f.items.push_back(i);
    i = {}; i.key = "w"; i.label = "Width"; i.unit = "px"; i.min = 1; i.max = 30000; i.value = 1920; f.items.push_back(i);
    i.key = "h"; i.label = "Height"; i.value = 1080; f.items.push_back(i);
    i = {}; i.kind = Item::Choice; i.key = "back"; i.label = "Background"; i.text = "#FFFFFF"; i.choices = {{"#FFFFFF", "White"}, {"#000000", "Black"}, {"front", "Foreground colour"}, {"", "Transparent"}};
    f.items.push_back(i);
    f.changed = [](Form& k, const std::string& key) {
        if (key == "preset") {
            const std::string v = k.find("preset")->text;
            if (const std::size_t x = v.find('x'); x != std::string::npos && v != "custom") { k.items[1].value = std::stoi(v.substr(0, x)); k.items[2].value = std::stoi(v.substr(x + 1)); }
        } else if (key == "w" || key == "h") k.items[0].text = "custom";
    };
    f.done = [this](Form& k) {
        const std::string b = k.find("back")->text;
        return newDocument(static_cast<int>(k.number("w")), static_cast<int>(k.number("h")), b == "front" ? m_front : b, "");
    };
    openForm(std::move(f));
}

void Editor::sizeForm(bool canvas) {
    Form f;
    f.title = canvas ? "Canvas Size" : "Image Size";
    const double w = m_info.at("width").asNumber(), h = m_info.at("height").asNumber();
    FormItem i;
    i.kind = Item::Text; i.key = "now"; i.label = "Now " + trimmed(w, 0) + " \u00D7 " + trimmed(h, 0) + " px";
    f.items.push_back(i);
    i = {}; i.key = "w"; i.label = "Width"; i.unit = "px"; i.min = 1; i.max = 30000; i.value = w; f.items.push_back(i);
    i.key = "h"; i.label = "Height"; i.value = h; f.items.push_back(i);
    i = {};
    if (canvas) { i.kind = Item::Choice; i.key = "anchor"; i.label = "Keep"; i.text = "0.5,0.5"; i.choices = {{"0.5,0.5", "The middle"}, {"0,0", "Top left"}, {"0.5,0", "Top"}, {"1,0", "Top right"}, {"0,0.5", "Left"}, {"1,0.5", "Right"}, {"0,1", "Bottom left"}, {"0.5,1", "Bottom"}, {"1,1", "Bottom right"}}; }
    else { i.kind = Item::Check; i.key = "same"; i.label = "Keep the proportions"; i.value = 1; }
    f.items.push_back(i);
    f.changed = [w, h, canvas](Form& k, const std::string& key) {
        if (canvas || k.number("same") < 0.5) return;
        if (key == "w") k.items[2].value = std::max(1.0, std::round(k.items[1].value * h / w));
        if (key == "h") k.items[1].value = std::max(1.0, std::round(k.items[2].value * w / h));
    };
    f.done = [this, canvas](Form& k) {
        Json j = object({{"w", Json(k.number("w"))}, {"h", Json(k.number("h"))}});
        if (canvas) { const std::string a = k.find("anchor")->text; j["anchorX"] = Json(std::stod(a)); j["anchorY"] = Json(std::stod(a.substr(a.find(',') + 1))); }
        return run(canvas ? "image.canvas" : "image.size", j);
    };
    openForm(std::move(f));
}

void Editor::selectionForm(const std::string& how) {
    Form f;
    f.title = how == "border" ? "Border Selection" : how == "smooth" ? "Smooth Selection" : how == "expand" ? "Expand Selection" : how == "contract" ? "Contract Selection" : "Feather Selection";
    FormItem i;
    i.key = "amount"; i.label = how == "border" ? "Width" : how == "feather" || how == "smooth" ? "Radius" : "By"; i.unit = "px"; i.min = 1; i.max = 250; i.value = 5;
    f.items.push_back(i);
    f.done = [this, how](Form& k) { return run("select.modify", object({{"how", Json(how)}, {"amount", Json(k.number("amount"))}})); };
    openForm(std::move(f));
}

void Editor::fillForm() {
    Form f;
    f.title = "Fill";
    FormItem i;
    i.kind = Item::Choice; i.key = "with"; i.label = "Contents"; i.text = "front";
    i.choices = {{"front", "Foreground colour"}, {"back", "Background colour"}, {"#000000", "Black"}, {"#808080", "50% grey"}, {"#FFFFFF", "White"}};
    f.items.push_back(i);
    i = {}; i.key = "opacity"; i.label = "Opacity"; i.unit = "%"; i.min = 1; i.max = 100; i.value = 100; f.items.push_back(i);
    i = {}; i.kind = Item::Check; i.key = "keep"; i.label = "Keep what is transparent"; f.items.push_back(i);
    previewCommand("edit.fill", [this](const Form& k) {
        const std::string& w = k.find("with")->text;
        return object({{"colour", Json(w == "front" ? m_front : w == "back" ? m_back : w)}, {"opacity", Json(k.number("opacity") / 100)}, {"keepClear", Json(k.number("keep") >= 0.5)}});
    }, std::move(f));
}

void Editor::strokeForm() {
    Form f;
    f.title = "Stroke";
    FormItem i;
    i.key = "width"; i.label = "Width"; i.unit = "px"; i.min = 1; i.max = 250; i.value = 3; f.items.push_back(i);
    i = {}; i.kind = Item::Colour; i.key = "colour"; i.label = "Colour"; i.text = m_front; f.items.push_back(i);
    i = {}; i.kind = Item::Choice; i.key = "side"; i.label = "Location"; i.text = "center"; i.choices = {{"inside", "Inside"}, {"center", "Center"}, {"outside", "Outside"}}; f.items.push_back(i);
    i = {}; i.key = "opacity"; i.label = "Opacity"; i.unit = "%"; i.min = 1; i.max = 100; i.value = 100; f.items.push_back(i);
    previewCommand("edit.stroke", [](const Form& k) { return object({{"width", Json(k.number("width"))}, {"colour", Json(k.find("colour")->text)}, {"side", Json(k.find("side")->text)}, {"opacity", Json(k.number("opacity") / 100)}}); }, std::move(f));
}

void Editor::trimForm() {
    Form f;
    f.title = "Trim";
    FormItem i;
    i.kind = Item::Choice; i.key = "by"; i.label = "Based on"; i.text = "transparent";
    i.choices = {{"transparent", "Transparent pixels"}, {"topLeft", "Top left pixel colour"}, {"bottomRight", "Bottom right pixel colour"}};
    f.items.push_back(i);
    for (const auto& [key, label] : {std::pair{"top", "Top"}, {"bottom", "Bottom"}, {"left", "Left"}, {"right", "Right"}}) { i = {}; i.kind = Item::Check; i.key = key; i.label = label; i.value = 1; f.items.push_back(i); }
    f.done = [this](Form& k) {
        Json j = object({{"by", Json(k.find("by")->text)}});
        for (const char* side : {"top", "bottom", "left", "right"}) j[side] = Json(k.number(side) >= 0.5);
        return run("image.trim", j);
    };
    openForm(std::move(f));
}

void Editor::turnForm() {
    Form f;
    f.title = "Rotate Canvas";
    FormItem i;
    i.key = "angle"; i.label = "Angle"; i.unit = "\u00B0"; i.min = 0; i.max = 359.99; i.value = 10; f.items.push_back(i);
    i = {}; i.kind = Item::Choice; i.key = "way"; i.label = "Direction"; i.text = "cw"; i.choices = {{"cw", "Clockwise"}, {"ccw", "Counter clockwise"}}; f.items.push_back(i);
    f.done = [this](Form& k) { return run("image.turn", object({{"degrees", Json(k.number("angle") * (k.find("way")->text == "ccw" ? -1 : 1))}})); };
    openForm(std::move(f));
}

void Editor::fitForm() {
    Form f;
    f.title = "Fit Image";
    const double w = m_info.at("width").asNumber(), h = m_info.at("height").asNumber();
    FormItem i;
    i.key = "w"; i.label = "At most wide"; i.unit = "px"; i.min = 1; i.max = 30000; i.value = w; f.items.push_back(i);
    i.key = "h"; i.label = "At most high"; i.value = h; f.items.push_back(i);
    i = {}; i.kind = Item::Check; i.key = "small"; i.label = "Don't enlarge"; i.value = 1; f.items.push_back(i);
    f.done = [this, w, h](Form& k) {
        double by = std::min(k.number("w") / w, k.number("h") / h);
        if (k.number("small") >= 0.5) by = std::min(by, 1.0);
        if (by == 1) { say("The picture already fits"); return true; }
        return run("image.size", object({{"w", Json(std::max(1.0, std::round(w * by)))}, {"h", Json(std::max(1.0, std::round(h * by)))}, {"label", Json("Fit Image")}}));
    };
    openForm(std::move(f));
}

void Editor::defringeForm() {
    Form f;
    f.title = "Defringe";
    FormItem i;
    i.key = "width"; i.label = "Width"; i.unit = "px"; i.min = 1; i.max = 200; i.value = 1; f.items.push_back(i);
    previewCommand("layer.defringe", [](const Form& k) { return object({{"width", Json(k.number("width"))}}); }, std::move(f));
}

void Editor::keysForm() {
    Form f;
    f.title = "Keyboard shortcuts";
    m_propScroll = 0;
    const auto line = [&](std::string name, std::string key) { FormItem i; i.kind = Item::Text; i.label = std::move(name); i.text = std::move(key); f.items.push_back(std::move(i)); };
    line("Tools", "");
    for (const auto& g : m_spec.tools)
        for (const Tool& t : g)
            if (!t.key.empty()) line(t.label, t.key);
    for (const Menu& m : m_spec.menus) {
        bool named = false;
        const auto look = [&](const auto& self, const std::vector<Row>& rows) -> void {
            for (const Row& r : rows) {
                if (!r.key.empty()) { if (!std::exchange(named, true)) line(m.title, ""); line(r.label, r.key); }
                self(self, r.items);
            }
        };
        look(look, m.items);
    }
    openForm(std::move(f));
}

}  // namespace foto
