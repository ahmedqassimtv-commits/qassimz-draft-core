// FotoDraft 2027 - the Filter Gallery: the picture at the left as the filters leave it, all of them in folders beside it, the
// values of the chosen one at the right, and under those the list of what lies on what.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Editor.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
constexpr float kSide = 290, kShelf = 316, kTop = 40, kFoot = 48, kRow = 34;
constexpr int kThumbW = 88, kThumbH = 64;
constexpr std::array<const char*, 6> kFolders{"Artistic", "Brush Strokes", "Distort", "Sketch", "Stylize", "Texture"};
std::string percent(double k) { return std::to_string(static_cast<int>(std::lround(k * 100))) + "%"; }
}  // namespace

void Editor::openGallery() {
    finishTool(true);
    if (!photo()) return;
    GalleryWork w;
    if (!qd_photo_gallery_area(photo(), w.area.data())) { fails(); return; }
    if (auto all = Json::parse(qd_photo_filters_json())) for (const Json& t : all->asArray()) if (t.contains("group")) w.types.push_back(t);
    const Json was = m_smartAt >= 0 ? m_smartArgs.at("effects") : m_galleryLast;
    if (was.isArray() && was.size()) for (const Json& e : was.asArray()) w.effects.push_back(e);  // as it was the last time
    else w.effects.push_back(object({{"type", Json("posterEdges")}, {"on", Json(true)}}));
    w.chosen = w.effects.size() - 1;
    for (const Json& t : w.types) if (t.at("id").asString() == w.effects[w.chosen].at("type").asString()) w.folder = t.at("group").asString();
    w.seed = m_smartAt >= 0 && m_smartArgs.contains("seed") ? m_smartArgs.at("seed").asNumber() : 1.0 + static_cast<double>(m_ticks % 100000);
    w.zoom = 1 / m_c->scale().factor();
    w.born = m_clock;
    m_gallery.emplace(std::move(w));
    closeMenus();
    m_flyout.clear();
    redraw();
}
Json Editor::galleryArgs() const {
    Json list = Json::array();
    for (const Json& e : m_gallery->effects) list.push(e);
    return object({{"effects", list}, {"front", Json(m_front)}, {"back", Json(m_back)}, {"seed", Json(m_gallery->seed)}});
}
void Editor::closeGallery(bool keep) {
    if (!m_gallery) return;
    const SmartDone done{*this};
    finishField(true);
    const Json args = galleryArgs();
    const bool some = std::ranges::any_of(m_gallery->effects, [](const Json& e) { return e.at("on").asBool(true); });
    m_gallery.reset();
    m_stale = true;
    redraw();
    if (!keep || !some || !run("filter.gallery", args)) return;
    m_galleryLast = args.at("effects");
    m_lastFilter = "filter.gallery";
    m_lastFilterArgs = args;
}
const Json* Editor::galleryType(const std::string& id) const {
    const auto it = std::ranges::find_if(m_gallery->types, [&](const Json& t) { return t.at("id").asString() == id; });
    return it == m_gallery->types.end() ? nullptr : &*it;
}
void Editor::galleryPick(const std::string& id) {  // the chosen layer of the list becomes this one, with its own values
    GalleryWork& w = *m_gallery;
    Json& e = w.effects[w.chosen];
    if (e.at("type").asString() == id) return;
    e = object({{"type", Json(id)}, {"on", e.at("on")}});
    if (const Json* t = galleryType(id)) w.folder = t->at("group").asString();
    redraw();
}

double Editor::galleryFit() const { const GalleryWork& w = *m_gallery; return std::max(1e-4, std::min({(w.view.w - 24.0) / w.area[2], (w.view.h - 24.0) / w.area[3], 4.0})); }
double Editor::galleryScale() const { return m_gallery->zoom > 0 ? m_gallery->zoom : galleryFit(); }
std::array<double, 2> Editor::galleryCorner() const {
    const GalleryWork& w = *m_gallery;
    const double k = galleryScale();
    const auto keep = [](double pan, double size, double room) { return size <= room ? (room - size) / 2 : std::clamp(pan, room - size, 0.0); };
    return {keep(w.panX, w.area[2] * k, w.view.w), keep(w.panY, w.area[3] * k, w.view.h)};
}
void Editor::galleryZoom(double to, float x, float y) {
    GalleryWork& w = *m_gallery;
    const double was = galleryScale();
    const auto [ox, oy] = galleryCorner();
    to = std::clamp(to, 0.02, 16.0);
    const double px = (x - ox) / was, py = (y - oy) / was;
    w.zoom = to;
    w.panX = x - px * to;
    w.panY = y - py * to;
    redraw();
}
bool Editor::galleryKey(int vk, unsigned mods) {
    GalleryWork& w = *m_gallery;
    if (vk == 27) { closeGallery(false); return true; }
    if (vk == 13) { closeGallery(true); return true; }
    if (vk == 0x2E && w.effects.size() > 1) { w.effects.erase(w.effects.begin() + static_cast<std::ptrdiff_t>(w.chosen)); w.chosen = std::min(w.chosen, w.effects.size() - 1); }
    if (vk == 0x26 && w.chosen + 1 < w.effects.size()) ++w.chosen;
    if (vk == 0x28 && w.chosen > 0) --w.chosen;
    if (mods & ModCtrl) {
        if (vk == '0') w.zoom = 0;
        else if (vk == '1') galleryZoom(1 / m_c->scale().factor(), w.view.w / 2, w.view.h / 2);
        else if (vk == 0xBB) galleryZoom(galleryScale() * 1.5, w.view.w / 2, w.view.h / 2);
        else if (vk == 0xBD) galleryZoom(galleryScale() / 1.5, w.view.w / 2, w.view.h / 2);
    }
    redraw();
    return true;
}

void Editor::galleryView(const Rect& r) {
    GalleryWork& w = *m_gallery;
    m_c->fillRect(r, C::pasteboard);
    w.view = r;
    const double k = galleryScale();
    const auto o = galleryCorner();
    // The pixels of the page that are seen, all of each. The filters go over those as large as they are, and not over a small
    // copy: their strokes are measured in pixels.
    const int x0 = std::max(0, static_cast<int>(std::floor(-o[0] / k))), y0 = std::max(0, static_cast<int>(std::floor(-o[1] / k))), x1 = std::min(w.area[2], static_cast<int>(std::ceil((r.w - o[0]) / k))), y1 = std::min(w.area[3], static_cast<int>(std::ceil((r.h - o[1]) / k)));
    const int pw = std::max(1, x1 - x0), ph = std::max(1, y1 - y0);
    Json args = galleryArgs();
    const std::string key = args.dump(0) + std::to_string(x0) + "," + std::to_string(y0) + "," + std::to_string(pw) + "x" + std::to_string(ph) + "/" + trimmed(k, 5);
    if (w.key != key && !(w.slow && m_held && !w.shot.rgba.empty())) {  // one that takes long waits until the slider is let go
        w.key = key;
        const auto began = Flow::Clock::now();
        std::vector<std::uint8_t> px(static_cast<std::size_t>(pw) * ph * 4);
        if (!qd_photo_gallery_draw(photo(), args.dump(0).c_str(), w.area[0] + x0, w.area[1] + y0, pw, ph, px.data())) fails();
        const int small = std::max(1, static_cast<int>(1 / (k * m_c->scale().factor())));  // so many of them in one of the screen
        w.shot = {(pw + small - 1) / small, (ph + small - 1) / small, {}};
        if (small == 1) w.shot.rgba = std::move(px);
        else {
            w.shot.rgba.resize(static_cast<std::size_t>(w.shot.width) * w.shot.height * 4);
            for (int y = 0; y < w.shot.height; ++y)
                for (int x = 0; x < w.shot.width; ++x) {
                    std::array<int, 4> sum{};
                    int n = 0;
                    for (int j = y * small; j < std::min(ph, (y + 1) * small); ++j) for (int i = x * small; i < std::min(pw, (x + 1) * small); ++i, ++n) for (std::size_t c = 0; c < 4; ++c) sum[c] += px[(static_cast<std::size_t>(j) * pw + i) * 4 + c];
                    for (std::size_t c = 0; c < 4; ++c) w.shot.rgba[(static_cast<std::size_t>(y) * w.shot.width + x) * 4 + c] = static_cast<std::uint8_t>(sum[c] / std::max(1, n));
                }
        }
        w.at = {static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(w.shot.width * small), static_cast<float>(w.shot.height * small)};
        w.slow = std::chrono::duration<double, std::milli>(Flow::Clock::now() - began).count() > 60;
    }
    m_c->pushClip(r);
    if (!w.shot.rgba.empty()) {
        const Rect to{static_cast<float>(r.x + o[0] + w.at.x * k), static_cast<float>(r.y + o[1] + w.at.y * k), static_cast<float>(w.at.w * k), static_cast<float>(w.at.h * k)};
        dotted({std::max(r.x, to.x), std::max(r.y, to.y), std::min(r.right(), to.right()) - std::max(r.x, to.x), std::min(r.bottom(), to.bottom()) - std::max(r.y, to.y)});
        m_c->drawImage(w.shot.rgba.data(), w.shot.width, w.shot.height, w.shot.width * 4, to);
    }
    m_c->popClip();
    Hit& h = hit(r, "gallery:view", Cursor::Hand);
    h.down = [this](const Mouse& m) { m_gallery->pressX = m.x; m_gallery->pressY = m.y; m_gallery->panFrom = galleryCorner(); };
    h.drag = [this](const Mouse& m) { GalleryWork& g = *m_gallery; if (g.zoom <= 0) g.zoom = galleryScale(); g.panX = g.panFrom[0] + m.x - g.pressX; g.panY = g.panFrom[1] + m.y - g.pressY; redraw(); };
    h.wheel = [this](float n) { galleryZoom(galleryScale() * std::pow(1.2, n), m_mouse.x - m_gallery->view.x, m_mouse.y - m_gallery->view.y); };
}

// Every filter on the middle of this very picture, at its own values: two of them a frame, so that the window is there at once.
void Editor::galleryShelf(const Rect& r) {
    GalleryWork& w = *m_gallery;
    m_c->fillRoundRect(r, S::panelRadius, C::panel);
    m_c->pushClip(r);
    const std::size_t firstHit = m_nextHits.size();
    float& at = w.shelf;
    float y = r.y + 6 - at;
    int budget = m_motion ? 2 : 1000;
    for (const char* f : kFolders) {
        const bool open = w.folder == f;
        const Rect head{r.x + 6, y, r.w - 12, 30};
        lit(head, 5, std::string("gallery:folder:") + f);
        icon(open ? "chevron-down" : "chevron-right", {head.x + 8, y + 10, 10, 10}, C::textMuted);
        icon("folder", {head.x + 26, y + 8, 14, 14}, C::textMuted);
        text(f, {head.x + 48, y, head.w - 56, 30}, 12.5f, C::text, open ? 600 : 400);
        hit(head, std::string("gallery:folder:") + f, Cursor::Hand).down = [this, f](const Mouse&) { m_gallery->folder = m_gallery->folder == f ? std::string() : std::string(f); redraw(); };
        y += 32;
        if (!open) continue;
        int n = 0;
        const float each = (r.w - 24) / 3;
        for (const Json& t : w.types) {
            if (t.at("group").asString() != f) continue;
            const std::string id = t.at("id").asString();
            const Rect c{r.x + 12 + static_cast<float>(n % 3) * each, y + static_cast<float>(n / 3) * 98, each - 4, 94}, pic{c.x + (c.w - kThumbW) / 2, c.y + 4, static_cast<float>(kThumbW), static_cast<float>(kThumbH)};
            ++n;
            const bool on = w.effects[w.chosen].at("type").asString() == id;
            if (on) m_c->fillRoundRect(c, 5, C::controlRaised); else lit(c, 5, "gallery:type:" + id);
            if (c.bottom() > r.y && c.y < r.bottom()) {
                Pixels& p = w.thumbs[id];
                if (p.rgba.empty() && budget > 0) {
                    --budget;
                    const int tw = std::min(kThumbW, w.area[2]), th = std::min(kThumbH, w.area[3]);
                    p = {tw, th, std::vector<std::uint8_t>(static_cast<std::size_t>(tw) * th * 4)};
                    const Json one = object({{"effects", Json(Json::Array{object({{"type", Json(id)}})})}, {"front", Json(m_front)}, {"back", Json(m_back)}});
                    (void)qd_photo_gallery_draw(photo(), one.dump(0).c_str(), w.area[0] + (w.area[2] - tw) / 2, w.area[1] + (w.area[3] - th) / 2, tw, th, p.rgba.data());
                }
                if (p.rgba.empty()) { m_c->fillRect(pic, C::field); redraw(); }
                else m_c->drawImage(p.rgba.data(), p.width, p.height, p.width * 4, pic);
                text(t.at("label").asString(), {c.x + 1, c.y + 70, c.w - 2, 20}, 10.5f, on ? C::textStrong : C::textMuted, 400, 1);
            }
            Hit& h = hit(c, "gallery:type:" + id, Cursor::Hand);
            h.down = [this, id](const Mouse&) { galleryPick(id); };
            h.tip = t.at("label").asString();
        }
        y += static_cast<float>((n + 2) / 3) * 98 + 6;
    }
    m_c->popClip();
    const float content = y + at - r.y + 6;
    if (m_motion || at > content - r.h) at = std::clamp(at, 0.0f, std::max(0.0f, content - r.h));
    for (std::size_t i = firstHit; i < m_nextHits.size(); ++i) {
        Hit& h = m_nextHits[i];
        const float a = std::max(h.r.y, r.y), b = std::min(h.r.bottom(), r.bottom());
        h.r = {h.r.x, a, h.r.w, std::max(0.0f, b - a)};
        h.wheel = [this](float n) { scroll(m_gallery->shelf, n, 70); };
    }
    Hit wheel;
    wheel.r = r;
    wheel.id = "gallery:shelf";
    wheel.wheel = [this](float n) { scroll(m_gallery->shelf, n, 70); };
    m_nextHits.insert(m_nextHits.begin() + static_cast<std::ptrdiff_t>(firstHit), std::move(wheel));
    scrollbar("gallery.shelf", r, content, at);
}

void Editor::galleryValues(const Rect& r) {
    GalleryWork& w = *m_gallery;
    m_c->fillRoundRect(r, S::panelRadius, C::panel);
    const float x = r.x + 14, pw = r.w - 28;
    float y = r.y + 12;
    Json& now = w.effects[w.chosen];
    const Json* type = galleryType(now.at("type").asString());
    if (!type) return;
    const Rect all{x, y, pw, 28};
    dropdown("gallery:all", type->at("label").asString(), all, [this, all] {
        std::vector<Row> rows;
        std::vector<const Json*> list;
        for (const Json& t : m_gallery->types) list.push_back(&t);
        std::ranges::sort(list, {}, [](const Json* t) { return t->at("label").asString(); });
        for (const Json* t : list) { Row q; q.label = t->at("label").asString(); q.ui = t->at("id").asString(); q.check = m_gallery->effects[m_gallery->chosen].at("type").asString() == q.ui ? "on" : ""; rows.push_back(std::move(q)); }
        openMenu(std::move(rows), all.x, all.bottom() + 4, [this](const Row& q) { galleryPick(q.ui); });
    });
    y += 42;
    for (const Json& v : type->at("values").asArray()) {
        const std::string name = v.at("name").asString(), id = "gallery:" + name;
        const Json mine = now.contains(name) ? now.at(name) : v.at("start");
        const auto set = [this, name](Json to) { m_gallery->effects[m_gallery->chosen][name] = std::move(to); redraw(); };
        const std::string unit = v.contains("unit") ? v.at("unit").asString() : std::string(), label = v.at("label").asString();
        if (v.contains("choices")) {
            const auto& list = v.at("choices").asArray();
            std::string id_ = mine.asString(), shown;
            if (id_.empty()) id_ = list.front().asArray()[0].asString();
            for (const Json& c : list) if (c.asArray()[0].asString() == id_) shown = c.asArray()[1].asString();
            text(label, {x, y, 104, 26}, 12, C::textMuted);
            const Rect b{x + 108, y, pw - 108, 26};
            dropdown(id, shown, b, [this, b, set, id_, choices = list] {
                std::vector<Row> rows;
                for (const Json& c : choices) { Row q; q.ui = c.asArray()[0].asString(); q.label = c.asArray()[1].asString(); q.check = q.ui == id_ ? "on" : ""; rows.push_back(std::move(q)); }
                openMenu(std::move(rows), b.x, b.bottom() + 4, [set](const Row& q) { set(Json(q.ui)); });
            });
            y += 36;
        } else if (unit == "on") {
            const bool on = mine.isBool() ? mine.asBool() : mine.asNumber() >= 0.5;
            checkbox(id, label, x, y, 24, on, [set, on] { set(Json(!on)); });
            y += 34;
        } else if (unit == "colour") {
            static constexpr char kHex[] = "0123456789ABCDEF";
            std::string c = mine.isString() ? mine.asString() : "#";
            if (c == "#") for (int i = 20; i >= 0; i -= 4) c += kHex[static_cast<int>(mine.asNumber()) >> i & 15];
            text(label, {x, y, 104, 26}, 12, C::textMuted);
            swatch({x + 108, y + 2, 34, 22}, c, 4);
            button(id, "Use foreground", {x + pw - 112, y, 112, 26}, [this, set] { set(Json(m_front)); });
            y += 36;
        } else {
            const double lo = v.at("min").asNumber(), hi = v.at("max").asNumber(), value = mine.asNumber();
            const auto to = [set](double n, bool) { set(Json(std::round(n))); };
            text(label, {x, y, pw - 74, 20}, 12, C::textMuted);
            number(id, "", {x + pw - 66, y, 66, 20}, value, lo, hi, 1, unit, to);
            slider(id + ".s", {x - 6, y + 20, pw + 12, 18}, value, lo, hi, to);
            y += 44;
        }
    }
    // What lies on what: the uppermost is the last to go over the picture.
    const Rect list{r.x + 8, std::max(y + 4, r.y + r.h - 40 - std::max(4.0f, static_cast<float>(w.effects.size())) * kRow), r.w - 16, 0};
    m_c->fillRect({r.x, list.y - 8, r.w, 1}, C::divider);
    const Rect box{list.x, list.y, list.w, r.bottom() - 40 - list.y};
    m_c->pushClip(box);
    for (std::size_t i = 0; i < w.effects.size(); ++i) {
        const std::string n = std::to_string(i);
        const Rect q{box.x, box.y + static_cast<float>(w.effects.size() - 1 - i) * kRow, box.w, kRow - 2};
        const bool on = w.effects[i].at("on").asBool(true), mine = i == w.chosen;
        if (mine) m_c->fillRoundRect(q, 5, C::controlRaised); else lit(q, 5, "gallery:layer:" + n);
        const Json* t = galleryType(w.effects[i].at("type").asString());
        text(t ? t->at("label").asString() : std::string(), {q.x + 36, q.y, q.w - 44, q.h}, 12.5f, on ? C::textStrong : C::textFaint);
        Hit& h = hit(q, "gallery:layer:" + n, Cursor::Hand);
        h.down = [this, i](const Mouse& m) { GalleryWork& g = *m_gallery; g.chosen = i; g.pressY = m.y; if (const Json* k = galleryType(g.effects[i].at("type").asString())) g.folder = k->at("group").asString(); redraw(); };
        h.drag = [this](const Mouse& m) {  // up or down the list, a place at a time
            GalleryWork& g = *m_gallery;
            const float by = m.y - g.pressY;
            if (by < -kRow * 0.6f && g.chosen + 1 < g.effects.size()) { std::swap(g.effects[g.chosen], g.effects[g.chosen + 1]); ++g.chosen; g.pressY -= kRow; }
            else if (by > kRow * 0.6f && g.chosen > 0) { std::swap(g.effects[g.chosen], g.effects[g.chosen - 1]); --g.chosen; g.pressY += kRow; }
            redraw();
        };
        iconButton("gallery:eye:" + n, on ? "eye" : "eye-off", {q.x + 4, q.y + 4, 26, 24}, on ? "Hide this one" : "Show this one", [this, i] { Json& e = m_gallery->effects[i]; e["on"] = Json(!e.at("on").asBool(true)); redraw(); }, false, "", 14);
    }
    m_c->popClip();
    iconButton("gallery:new", "new-layer", {r.right() - 72, r.bottom() - 36, 30, 28}, "New effect layer", [this] {
        GalleryWork& g = *m_gallery;
        const Json same = g.effects[g.chosen];
        g.effects.insert(g.effects.begin() + static_cast<std::ptrdiff_t>(g.chosen) + 1, same);
        ++g.chosen;
        redraw();
    }, false, w.effects.size() < 32 ? "" : "There is room for 32", 16);
    iconButton("gallery:delete", "trash", {r.right() - 40, r.bottom() - 36, 30, 28}, "Delete effect layer", [this] { galleryKey(0x2E, 0); }, false, w.effects.size() > 1 ? "" : "One of them stays", 16);
}

void Editor::drawGallery() {
    if (!m_gallery) return;
    GalleryWork& w = *m_gallery;
    m_painter.place(since(w.born, motion::overlayMs), 0);
    m_c->fillRect({0, 0, m_w, m_h}, C::gutter);
    hit({0, 0, m_w, m_h}, "gallery");
    const Rect top{2, 2, m_w - 4, kTop};
    m_c->fillRoundRect(top, S::panelRadius, C::bar);
    const Json* type = galleryType(w.effects[w.chosen].at("type").asString());
    text("Filter Gallery", {top.x + 14, top.y, 110, top.h}, 13, C::textStrong, 600);
    text((type ? type->at("label").asString() : std::string()) + "  \u2022  " + percent(galleryScale() * m_c->scale().factor()), {top.x + 126, top.y, m_w - 240, top.h}, 12, C::textFaint);
    const float body = kTop + 4, high = m_h - body - kFoot - 4, side = m_w - kSide - 2;
    const float shelf = w.shelved ? 0 : std::min(kShelf, std::max(0.0f, side - 260));
    galleryView({2, body, side - 4 - (shelf > 0 ? shelf + 2 : 0) - 2, high});
    if (shelf > 0) galleryShelf({side - shelf - 2, body, shelf, high});
    if (!m_gallery) return;
    galleryValues({side, body, kSide, high});
    const Rect foot{2, m_h - kFoot - 2, m_w - 4, kFoot};
    m_c->fillRoundRect(foot, S::panelRadius, C::bar);
    iconButton("gallery:minus", "minus", {foot.x + 10, foot.y + 11, 26, 26}, "Smaller  (Ctrl+-)", [this] { galleryZoom(galleryScale() / 1.5, m_gallery->view.w / 2, m_gallery->view.h / 2); }, false, "", 14);
    iconButton("gallery:plus", "plus", {foot.x + 38, foot.y + 11, 26, 26}, "Larger  (Ctrl++)", [this] { galleryZoom(galleryScale() * 1.5, m_gallery->view.w / 2, m_gallery->view.h / 2); }, false, "", 14);
    const Rect zb{foot.x + 72, foot.y + 11, 116, 26};
    dropdown("gallery:zoom", (w.zoom <= 0 ? "Fit  " : "") + percent(galleryScale() * m_c->scale().factor()), zb, [this, zb] {
        std::vector<Row> rows;
        for (const auto& [v, n] : std::initializer_list<std::pair<const char*, const char*>>{{"0", "Fit in View"}, {"0.25", "25%"}, {"0.5", "50%"}, {"1", "100%"}, {"2", "200%"}, {"4", "400%"}}) { Row q; q.label = n; q.ui = v; rows.push_back(std::move(q)); }
        openMenu(std::move(rows), zb.x, zb.y - 170, [this](const Row& q) { const double v = std::atof(q.ui.c_str()); if (v <= 0) m_gallery->zoom = 0; else galleryZoom(v / m_c->scale().factor(), m_gallery->view.w / 2, m_gallery->view.h / 2); redraw(); });
    });
    iconButton("gallery:shelve", w.shelved ? "chevron-left" : "chevron-right", {side - 32, foot.y + 11, 26, 26}, w.shelved ? "Show the filters" : "Hide the filters", [this] { m_gallery->shelved = !m_gallery->shelved; redraw(); }, false, "", 12);
    button("gallery:cancel", "Cancel", {foot.right() - 196, foot.y + 9, 86, 30}, [this] { closeGallery(false); });
    button("gallery:ok", "OK", {foot.right() - 100, foot.y + 9, 86, 30}, [this] { closeGallery(true); }, true);
    m_painter.place(1, 0);
}

}  // namespace foto
