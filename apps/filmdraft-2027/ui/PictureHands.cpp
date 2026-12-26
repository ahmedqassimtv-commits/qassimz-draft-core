// FilmDraft Pro 2027 - what the hand does on the program's picture: a clip or a layer of a graphic is taken there, moved,
// sized and turned, and words are written where they stand.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"
#include "qd/text/Kerning.h"
#include "qd/text/Spans.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
using P = std::array<double, 2>;
P operator+(P a, P b) { return {a[0] + b[0], a[1] + b[1]}; }
P operator-(P a, P b) { return {a[0] - b[0], a[1] - b[1]}; }
P operator*(P a, double k) { return {a[0] * k, a[1] * k}; }
double length(P a) { return std::hypot(a[0], a[1]); }
P turned(P a, double degrees) {
    const double t = degrees * 3.14159265358979 / 180, c = std::cos(t), s = std::sin(t);
    return {a[0] * c - a[1] * s, a[0] * s + a[1] * c};
}
// From a clip's own picture to the window, and back.
struct Way {
    std::array<double, 6> m;
    P to(P p) const { return {m[0] * p[0] + m[2] * p[1] + m[4], m[1] * p[0] + m[3] * p[1] + m[5]}; }
    P from(P p) const {
        const double det = m[0] * m[3] - m[1] * m[2], x = p[0] - m[4], y = p[1] - m[5];
        return {(m[3] * x - m[2] * y) / det, (m[0] * y - m[1] * x) / det};
    }
    bool flat() const { return std::fabs(m[0] * m[3] - m[1] * m[2]) < 1e-12; }
};
bool within(const std::array<P, 4>& q, P at) {
    int left = 0, right = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const P a = q[i], b = q[(i + 1) % 4];
        const double side = (b[0] - a[0]) * (at[1] - a[1]) - (b[1] - a[1]) * (at[0] - a[0]);
        left += side >= 0, right += side <= 0;
    }
    return left == 4 || right == 4;
}
qd_id idOf(const Json& id) { return id.isString() ? std::strtoull(id.asString().c_str(), nullptr, 10) : id.asU64(0); }
const Json* paramOf(const Json& node, const char* key) {
    if (node.isObject() && node.at("params").isArray())
        for (const auto& p : node.at("params").asArray())
            if (p.at("key").asString() == key) return &p;
    return nullptr;
}
double numOf(const Json& node, const char* key, double rest) {
    const Json* p = paramOf(node, key);
    return p && p->at("value").isNumber() ? p->at("value").asNumber() : rest;
}
P pairOf(const Json& node, const char* key, P rest) {
    const Json* p = paramOf(node, key);
    return p && p->at("value").isArray() && p->at("value").size() > 1 ? P{p->at("value").asArray()[0].asNumber(), p->at("value").asArray()[1].asNumber()} : rest;
}
bool moves(const Json& node, const char* key) {
    const Json* p = paramOf(node, key);
    return p && p->at("keyframes").isArray() && p->at("keyframes").size() > 0;
}
bool isWords(const Json& node) { return node.at("type").asString() == "fx.generate.text"; }
bool isShape(const Json& node) { return node.at("type").asString() == "shape.draw"; }
std::size_t letterAfter(const std::string& s, std::size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
    return i;
}
// Letters are counted by the engine, bytes by a field.
std::size_t letterOf(const std::string& s, std::size_t byte) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < byte && i < s.size(); i = letterAfter(s, i)) ++n;
    return n;
}
std::size_t byteOf(const std::string& s, std::size_t letter) {
    std::size_t i = 0;
    while (letter-- > 0 && i < s.size()) i = letterAfter(s, i);
    return i;
}
constexpr const char* kWordsId = "pgm:words";
constexpr float kNear = 6;  // screen pixels within which a side is drawn to a line
}  // namespace

Json Editor::clipJson(qd_id clip) const {
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    const auto got = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
    return got && got.value().at("result").isObject() ? got.value().at("result") : Json();
}

// The corners of a layer in its graphic's picture, from its top left one round, and the place it turns about.
std::optional<std::array<std::array<double, 2>, 5>> Editor::layerCorners(qd_id clip, const Json& node) const {
    const qd_id id = idOf(node.at("id"));
    const double turn = numOf(node, "rotation", 0);
    if (isWords(node)) {
        const P at = pairOf(node, "position", {0, 0});
        const int n = qd_effect_letters(m_project, m_seq, clip, id, m_position, nullptr, 0);
        if (n < 1) return std::nullopt;
        std::vector<double> v(std::size_t(n) * 8);
        (void)qd_effect_letters(m_project, m_seq, clip, id, m_position, v.data(), n);
        double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
        for (std::size_t i = 0; i + 1 < v.size(); i += 2) {
            const P q = turned(P{v[i], v[i + 1]} - at, -turn);
            x0 = std::min(x0, q[0]), x1 = std::max(x1, q[0]), y0 = std::min(y0, q[1]), y1 = std::max(y1, q[1]);
        }
        const auto put = [&](double x, double y) { return at + turned({x, y}, turn); };
        return std::array<P, 5>{put(x0, y0), put(x1, y0), put(x1, y1), put(x0, y1), at};
    }
    if (!isShape(node)) return std::nullopt;
    double box[4];
    const P half = pairOf(node, "size", {0, 0}) * 0.5;
    P at = pairOf(node, "position", {0, 0});
    if (qd_effect_box(m_project, m_seq, clip, id, m_position, box) == 1) at = {(box[0] + box[2]) / 2, (box[1] + box[3]) / 2};  // carried along when it is pinned
    const auto put = [&](double x, double y) { return at + turned({x, y}, turn); };
    return std::array<P, 5>{put(-half[0], -half[1]), put(half[0], -half[1]), put(half[0], half[1]), put(-half[0], half[1]), at};
}

// The clip whose picture the hand works on: the only one chosen on a video track, seen at the playhead.
qd_id Editor::clipInHand() const {
    qd_id one = 0;
    for (const ClipView& c : m_clips) {
        if (!m_selected.count(c.id) || c.track >= m_tracks.size() || !m_tracks[c.track].video) continue;
        if (one) return 0;
        one = m_position >= c.start - 1e-6 && m_position < c.start + c.duration - 1e-6 ? c.id : 0;
        if (!one) return 0;
    }
    return one;
}

// What lies under a place on the picture: the highest clip there and, in a graphic, its layer. A graphic is only where its
// layers are; an adjustment layer is taken when nothing else is.
std::pair<qd_id, qd_id> Editor::seenAt(float x, float y) const {
    std::vector<const ClipView*> here;
    for (const ClipView& c : m_clips)
        if (c.track < m_tracks.size() && m_tracks[c.track].video && !m_tracks[c.track].locked && plays(c) && m_position >= c.start - 1e-6 && m_position < c.start + c.duration - 1e-6) here.push_back(&c);
    std::ranges::stable_sort(here, std::ranges::greater{}, [](const ClipView* c) { return c->track; });
    std::pair<qd_id, qd_id> adjusts{0, 0};
    for (const ClipView* c : here) {
        const Json info = clipJson(c->id);
        if (!info.isObject()) continue;
        const Way way{placeOnPicture(info)};
        if (way.flat()) continue;
        const P at = way.from({x, y});
        if (info.at("generator").isArray()) {
            const auto& nodes = info.at("generator").asArray();
            bool layered = false;
            for (std::size_t i = nodes.size(); i-- > 0;) {
                if (!nodes[i].at("enabled").asBool(true)) continue;
                if (const auto q = layerCorners(c->id, nodes[i])) {
                    layered = true;
                    if (within({(*q)[0], (*q)[1], (*q)[2], (*q)[3]}, at)) return {c->id, idOf(nodes[i].at("id"))};
                }
            }
            if (layered) continue;
        }
        const double w = std::max(1.0, info.at("pictureWidth").asNumber()), h = std::max(1.0, info.at("pictureHeight").asNumber());
        if (at[0] < 0 || at[1] < 0 || at[0] > w || at[1] > h) continue;
        if (c->kind == "adjustment" || c->adjusts) {
            if (!adjusts.first) adjusts.first = c->id;
            continue;
        }
        return {c->id, 0};
    }
    return adjusts;
}

std::optional<Editor::PictureHold> Editor::pictureHold() const {
    const qd_id clip = clipInHand();
    if (!clip) return std::nullopt;
    PictureHold h;
    h.clip = clip;
    h.info = clipJson(clip);
    if (!h.info.isObject() || !h.info.at("motion").isObject()) return std::nullopt;
    h.way = placeOnPicture(h.info);
    const Way way{h.way};
    if (way.flat()) return std::nullopt;
    if (h.info.at("generator").isArray())
        for (const Json& n : h.info.at("generator").asArray())
            if (idOf(n.at("id")) == m_layer && m_layerInHand)
                if (const auto q = layerCorners(clip, n)) {
                    h.node = n;
                    for (std::size_t i = 0; i < 4; ++i) h.corner[i] = way.to((*q)[i]);
                    h.pivot = way.to((*q)[4]);
                    return h;
                }
    if (h.info.at("generator").isArray() && m_effectChosen != "motion" && std::ranges::any_of(h.info.at("generator").asArray(), [](const Json& n) { return isWords(n) || isShape(n); })) return std::nullopt;  // a graphic is taken by its layers
    const double w = std::max(1.0, h.info.at("pictureWidth").asNumber()), t = std::max(1.0, h.info.at("pictureHeight").asNumber());
    h.corner = {way.to({0, 0}), way.to({w, 0}), way.to({w, t}), way.to({0, t})};
    const auto& a = h.info.at("motion").at("anchor").asArray();
    h.pivot = way.to({w / 2 + a[0].asNumber(), t / 2 + a[1].asNumber()});
    return h;
}

// The setting `key` of what is held, at the playhead when it moves.
void Editor::putHeld(const PictureHold& h, const char* key, double x, double y) {
    const double local = std::max(0.0, m_position - h.info.at("start").asNumber());
    if (h.node.isObject()) {
        const double v[2] = {x, y};
        const Json* p = paramOf(h.node, key);
        qd_effect_set(m_project, m_seq, h.clip, idOf(h.node.at("id")), key, v, p && p->at("type").asString() == "vec2" ? 2 : 1, moves(h.node, key) ? local : -1);
        return;
    }
    const Json& keys = h.info.at("keyframes").at(key);
    qd_clip_set_motion(m_project, m_seq, h.clip, key, x, y, keys.isArray() && keys.size() > 0 ? local : -1, 0);
}

// The held layer by so many pixels of the frame, whatever its graphic was turned or scaled by.
void Editor::moveHeldLayer(const PictureHold& held, double right, double down) {
    const Way way{held.way};
    const double shown = m_picture.w / std::max(1.0, double(m_seqW));
    const P was = pairOf(held.node, "position", {0, 0}), by = way.from(P{right * shown, down * shown}) - way.from(P{0, 0});
    putHeld(held, "position", was[0] + by[0], was[1] + by[1]);
}

void Editor::heldChanged() {
    reloadClip();
    if (m_pb) qd_playback_refresh(m_pb);
    m_host.invalidate();
}

// How far what is pulled goes on to lie on a line of the frame; the lines it lies on are drawn while it is held.
std::array<double, 2> Editor::snapHeld(const std::array<std::array<double, 2>, 4>& corner, std::array<double, 2> by, unsigned mods) {
    m_heldLines = {std::nullopt, std::nullopt};
    if (shows("Snap in Program Monitor") == ((mods & ModCtrl) != 0)) return by;
    for (std::size_t axis = 0; axis < 2; ++axis) {
        const double from = axis ? m_picture.y : m_picture.x, size = axis ? m_picture.h : m_picture.w;
        double lo = 1e30, hi = -1e30;
        for (const P& c : corner) lo = std::min(lo, c[axis] + by[axis]), hi = std::max(hi, c[axis] + by[axis]);
        std::vector<double> lines{from, from + size / 2, from + size};
        for (const Guide& g : guides())
            if (guidesShown() && g.vertical == (axis == 0)) lines.push_back(from + g.at * size);
        double best = kNear, add = 0;
        for (const double line : lines)
            for (const double mine : {lo, (lo + hi) / 2, hi})
                if (std::fabs(line - mine) < best) best = std::fabs(line - mine), add = line - mine, m_heldLines[axis] = float(line);
        by[axis] += add;
    }
    return by;
}

void Editor::pressPicture(const Mouse& m) {
    m_sourceActive = false;
    m_focus = "program";
    const auto now = pictureHold();
    const auto [clip, layer] = seenAt(m.x, m.y);
    if (!clip) {  // the empty part of the frame
        if (!(m.mods & ModShift)) m_selected.clear(), m_layerInHand = false;
        refresh();
        return;
    }
    if (m.mods & ModShift) {
        if (!m_selected.erase(clip)) m_selected.insert(clip);
        refresh();
        return;
    }
    if (!now || now->clip != clip || (layer ? layer : 0) != (now->node.isObject() ? idOf(now->node.at("id")) : 0)) {
        m_selected = {clip};
        if (const auto c = std::ranges::find(m_clips, clip, &ClipView::id); c != m_clips.end())
            for (const qd_id other : partnersOf(*c)) m_selected.insert(other);
        m_layerInHand = layer != 0;
        if (layer) m_layer = layer;
        if (m_effectChosen.starts_with("fx") || layer) m_effectChosen.clear();
        reloadClip();
        refresh();
    }
    const auto held = pictureHold();
    if (!held) return;
    const P start{m.x, m.y};
    const P was = held->node.isObject() ? pairOf(held->node, "position", {0, 0})
                                        : P{held->info.at("motion").at("position").asArray()[0].asNumber(), held->info.at("motion").at("position").asArray()[1].asNumber()};
    startDrag([this, held = *held, start, was, begun = false](const Mouse& mm) mutable {
        P by = P{mm.x, mm.y} - start;
        if (!begun && length(by) < 3) return;  // a press is not a move
        begun = true;
        if (mm.mods & ModShift) by[std::fabs(by[0]) > std::fabs(by[1]) ? 1 : 0] = 0;
        by = snapHeld(held.corner, by, mm.mods);
        P to;
        if (held.node.isObject()) {
            const Way way{held.way};
            to = was + (way.from(start + by) - way.from(start));
        } else to = was + by * (m_seqW / std::max(1.0, double(m_picture.w)));
        putHeld(held, "position", to[0], to[1]);
        heldChanged();
    }, [this](const Mouse&) {
        m_heldLines = {std::nullopt, std::nullopt};
        edited();
    }, Cursor::Move);
}

// One of the eight squares: 0..3 the corners from the top left one round, 4..7 the sides from the top one round.
void Editor::pullPictureSide(int which, const Mouse& m) {
    const auto held = pictureHold();
    if (!held) return;
    const P start{m.x, m.y};
    const bool shape = held->node.isObject() && isShape(held->node), layer = held->node.isObject();
    const P scale = layer ? P{numOf(held->node, "scale", 1), numOf(held->node, "scale", 1)}
                          : P{held->info.at("motion").at("scale").asArray()[0].asNumber(), held->info.at("motion").at("scale").asArray()[1].asNumber()};
    startDrag([this, held = *held, start, which, shape, layer, scale](const Mouse& mm) {
        const P at{mm.x, mm.y};
        const auto unit = [](P v) { return v * (1 / std::max(1e-9, length(v))); };
        const P along = unit(held.corner[1] - held.corner[0]), down = unit(held.corner[3] - held.corner[0]);
        const auto dot = [](P a, P b) { return a[0] * b[0] + a[1] * b[1]; };
        const bool across = which < 4 || which == 5 || which == 7, upright = which < 4 || which == 4 || which == 6;
        if (shape) {  // the side across from it stays where it is
            const double wide = length(held.corner[1] - held.corner[0]), high = length(held.corner[3] - held.corner[0]);
            const double sx = which == 0 || which == 3 || which == 7 ? -1 : 1, sy = which == 0 || which == 1 || which == 4 ? -1 : 1;
            P by{across ? dot(at - start, along) * sx : 0, upright ? dot(at - start, down) * sy : 0};
            if (mm.mods & ModShift && which < 4) {  // in proportion
                const double k = std::max((wide + by[0]) / std::max(1.0, wide), (high + by[1]) / std::max(1.0, high));
                by = {wide * (k - 1), high * (k - 1)};
            }
            const double w = std::max(2.0, wide + by[0]), h = std::max(2.0, high + by[1]);
            const P shift = along * ((w - wide) / 2 * sx) + down * ((h - high) / 2 * sy);
            const Way way{held.way};
            const P size = pairOf(held.node, "size", {1, 1}), place = pairOf(held.node, "position", {0, 0});
            const P moved = way.from(held.pivot + shift) - way.from(held.pivot);
            putHeld(held, "size", size[0] * w / std::max(1e-6, wide), size[1] * h / std::max(1e-6, high));
            putHeld(held, "position", place[0] + moved[0], place[1] + moved[1]);
            return heldChanged();
        }
        // It grows about its anchor.
        const auto part = [&](P axis) {
            const double had = dot(start - held.pivot, axis), has = dot(at - held.pivot, axis);
            return std::fabs(had) < 1 ? 1.0 : has / had;
        };
        P k{1, 1};
        const bool same = layer || std::fabs(scale[0] - scale[1]) < 1e-6;
        if (which < 4) {
            const double all = length(at - held.pivot) / std::max(1.0, length(start - held.pivot));
            k = same || (mm.mods & ModShift) ? P{all, all} : P{part(along), part(down)};
        } else {
            const double one = part(which == 5 || which == 7 ? along : down);
            k = same ? P{one, one} : which == 5 || which == 7 ? P{one, 1} : P{1, one};
        }
        for (std::size_t i = 0; i < 2; ++i) k[i] = std::clamp(scale[i] * k[i], 0.001, 100.0);
        putHeld(held, "scale", k[0], k[1]);
        heldChanged();
    }, [this](const Mouse&) { edited(); }, which < 4 ? Cursor::Move : which % 2 ? Cursor::SizeWE : Cursor::SizeNS);
}

void Editor::turnPicture(const Mouse& m) {
    const auto held = pictureHold();
    if (!held) return;
    const double was = held->node.isObject() ? numOf(held->node, "rotation", 0) : held->info.at("motion").at("rotation").asNumber();
    const auto angle = [pivot = held->pivot](const Mouse& q) { return std::atan2(q.y - pivot[1], q.x - pivot[0]) * 180 / 3.14159265358979; };
    startDrag([this, held = *held, was, angle, last = angle(m), sum = 0.0](const Mouse& mm) mutable {
        const double now = angle(mm);
        sum += std::remainder(now - last, 360.0);  // past the half turn it goes on
        last = now;
        double to = was + sum;
        if (mm.mods & ModShift) to = std::round(to / 45) * 45;
        putHeld(held, "rotation", std::round(to * 10) / 10, 0);
        heldChanged();
    }, [this](const Mouse&) { edited(); }, Cursor::Rotate);
}

void Editor::paintPictureHands() {
    if (m_writing) return paintWords();
    if (!m_seq || m_picture.w < 40 || m_exporting || m_tool != "select" || colourMode() || m_cm.tool != "select" || !m_pick.empty() || m_gesture.on) return;
    std::function<void(const Mouse&)> carry;  // the Hand tool, taken by its key a moment ago
    if (const auto pic = std::ranges::find(m_nextHits, "pgm:pic", &Hit::id); pic != m_nextHits.end()) carry = pic->down;
    auto& all = hit(m_pictureSeen, "pgm:hand");
    all.down = [this, carry](const Mouse& m) { m_tool == "hand" && carry ? carry(m) : pressPicture(m); };
    all.dbl = [this](const Mouse& m) {  // words are written where they stand
        const auto [clip, layer] = seenAt(m.x, m.y);
        const Json info = clip ? clipJson(clip) : Json();
        if (layer && info.at("generator").isArray())
            for (const Json& n : info.at("generator").asArray())
                if (idOf(n.at("id")) == layer && isWords(n)) {
                    m_selected = {clip}, m_layer = layer, m_layerInHand = true;
                    reloadClip();
                    refresh();
                    beginWords(clip, layer);
                    placeInWords(m);
                    return;
                }
        if (!clip) return togglePlay();
        pressPicture(m);
    };
    if (m_effectChosen.starts_with("fx") || (m_cm.any && m_cm.direct)) return;  // that effect has its own handles there
    const auto held = pictureHold();
    if (!held) return;
    const Color line = T(C::accent), under = rgba(0x000000A0);
    std::vector<Canvas::Point> round;
    for (std::size_t i = 0; i <= 4; ++i) round.push_back({float(held->corner[i % 4][0]), float(held->corner[i % 4][1])});
    m_c->pushClip(m_pictureSeen);
    m_c->polyline(round, 2.5f, under), m_c->polyline(round, 1.25f, line);
    for (std::size_t axis = 0; axis < 2; ++axis)
        if (m_heldLines[axis]) {
            const float at = std::round(*m_heldLines[axis]);
            m_c->fillRect(axis ? Rect{m_picture.x, at, m_picture.w, 1} : Rect{at, m_picture.y, 1, m_picture.h}, rgb(0xFF5A8A));
        }
    const auto mid = [&](std::size_t a, std::size_t b) { return (held->corner[a] + held->corner[b]) * 0.5; };
    const std::array<P, 8> squares{held->corner[0], held->corner[1], held->corner[2], held->corner[3], mid(0, 1), mid(1, 2), mid(2, 3), mid(3, 0)};
    const double wide = length(held->corner[1] - held->corner[0]), high = length(held->corner[3] - held->corner[0]);
    const auto put = [this](P at, float half, const std::string& id, Cursor cursor, std::function<void(const Mouse&)> down) {
        const Rect r{float(at[0]) - half, float(at[1]) - half, half * 2, half * 2};
        if (r.right() < m_pictureSeen.x || r.x > m_pictureSeen.right() || r.bottom() < m_pictureSeen.y || r.y > m_pictureSeen.bottom()) return;
        hit(r, id, cursor).down = std::move(down);
    };
    for (int i = 0; i < 4; ++i)  // round a corner it is turned, on the corner it is sized
        put(squares[std::size_t(i)], 20, "pgm:turn" + std::to_string(i), Cursor::Rotate, [this](const Mouse& m) {
            const auto h = pictureHold();
            h && within(h->corner, {m.x, m.y}) ? pressPicture(m) : turnPicture(m);
        });
    const bool turnedOver = std::fabs(held->corner[1][1] - held->corner[0][1]) > std::fabs(held->corner[1][0] - held->corner[0][0]);
    for (int i = 7; i >= 0; --i) {
        if (i >= 4 && ((i % 2 ? high : wide) < 44 || std::min(wide, high) < 26)) continue;
        const P at = squares[std::size_t(i)];
        const std::string id = "pgm:side" + std::to_string(i);
        const float half = hot(id) ? 5.f : 4.f;
        m_c->fillRect({float(at[0]) - half - 1, float(at[1]) - half - 1, half * 2 + 2, half * 2 + 2}, under);
        m_c->fillRect({float(at[0]) - half, float(at[1]) - half, half * 2, half * 2}, hot(id) ? line : C::white);
        put(at, 8, id, i < 4 ? Cursor::Move : (i % 2 == 1) != turnedOver ? Cursor::SizeWE : Cursor::SizeNS, [this, i](const Mouse& m) { pullPictureSide(i, m); });
    }
    paintWay(*held);
    paintKnots(*held);
    {  // the place it turns and grows about
        const float x = float(held->pivot[0]), y = float(held->pivot[1]);
        for (const auto& [w, c] : {std::pair{3.f, under}, std::pair{1.f, hot("pgm:anchor") ? line : Color(C::white)}}) {
            m_c->strokeRoundRect({x - 5, y - 5, 10, 10}, 5, w, c);
            m_c->fillRect({x - 8, y - w / 2, 16, w}, c);
            m_c->fillRect({x - w / 2, y - 8, w, 16}, c);
        }
        if (!held->node.isObject() && m_effectChosen == "motion")  // else a clip pressed in its middle would lose its anchor for a move
            put(held->pivot, 7, "pgm:anchor", Cursor::Move, [this](const Mouse& m) {
                const auto h = pictureHold();
                if (!h) return;
                const Json& motion = h->info.at("motion");
                const auto two = [&](const char* k) { return P{motion.at(k).asArray()[0].asNumber(), motion.at(k).asArray()[1].asNumber()}; };
                startDrag([this, held = *h, start = P{m.x, m.y}, anchor = two("anchor"), place = two("position")](const Mouse& mm) {
                    const Way way{held.way};
                    const P by = P{mm.x, mm.y} - start, in = way.from(start + by) - way.from(start), out = by * (m_seqW / std::max(1.0, double(m_picture.w)));
                    putHeld(held, "anchor", anchor[0] + in[0], anchor[1] + in[1]);  // the picture stays: both go together
                    putHeld(held, "position", place[0] + out[0], place[1] + out[1]);
                    heldChanged();
                }, [this](const Mouse&) { edited(); }, Cursor::Move);
            });
    }
    m_c->popClip();
}

// ---------------------------------------------------------------- the way of what moves
// The position of what is held, where it has keyframes: a dot for every frame - close together where it is slow -, a square for
// every keyframe, and the handles of the one that was pressed last. All of it can be pulled.
void Editor::paintWay(const PictureHold& h) {
    const qd_id node = h.node.isObject() ? idOf(h.node.at("id")) : 0;
    const auto parsed = Json::parse(qd_clip_curve_json(m_project, m_seq, h.clip, node, "position"));
    if (!parsed || !parsed.value().isArray() || parsed.value().size() < 2) return;
    const Way way{h.way};
    const double view = double(m_picture.w) / std::max(1, m_seqW);
    const auto seen = [this, way, view, node](P at) { return node ? way.to(at) : P{m_picture.x + (m_seqW / 2.0 + at[0]) * view, m_picture.y + (m_seqH / 2.0 + at[1]) * view}; };
    const Color line = T(C::accent), under = rgba(0x000000A0);
    std::vector<double> xy(2 * 4096);
    const int n = std::min(4096, qd_clip_way(m_project, m_seq, h.clip, node, "position", 1 / std::max(1.0, m_fps), xy.data(), 4096));
    std::vector<Canvas::Point> run;
    for (int i = 0; i < n; ++i) {
        const P at = seen({xy[std::size_t(i) * 2], xy[std::size_t(i) * 2 + 1]});
        run.push_back({float(at[0]), float(at[1])});
    }
    if (run.size() > 1) m_c->polyline(run, 1, Color{(line.rgba & 0xFFFFFF00u) | 0x70u});
    P last{-1e9, -1e9};
    for (const auto& q : run) {
        if (std::hypot(q.x - last[0], q.y - last[1]) < 2.5) continue;  // nearer they would only be a line
        last = {q.x, q.y};
        m_c->fillRoundRect({q.x - 1.5f, q.y - 1.5f, 3, 3}, 1.5f, line);
    }
    struct Stop { double time; P at, in, out; };
    std::vector<Stop> stops;
    for (const Json& k : parsed.value().asArray()) {
        const auto two = [&](const char* key) { return k.contains(key) ? P{k.at(key).asArray()[0].asNumber(), k.at(key).asArray()[1].asNumber()} : P{0, 0}; };
        stops.push_back({k.at("time").asNumber(), {k.at("values").asArray()[0].asNumber(), k.at("values").asArray()[1].asNumber()}, two("pathIn"), two("pathOut")});
    }
    const double start = h.info.at("start").asNumber();
    const auto grip = [&](P at, const std::string& id, bool round, float size) {
        const float half = hot(id) ? size + 1 : size, x = float(at[0]), y = float(at[1]);
        m_c->fillRoundRect({x - half - 1, y - half - 1, half * 2 + 2, half * 2 + 2}, round ? half + 1 : 1, under);
        m_c->fillRoundRect({x - half, y - half, half * 2, half * 2}, round ? half : 1, hot(id) ? Color(C::white) : line);
    };
    // A pull in the window, in the units of the position.
    const auto units = [way, view, node](P by) { return node ? way.from(by) - way.from({0, 0}) : by * (1 / std::max(1e-9, view)); };
    for (std::size_t i = 0; i < stops.size(); ++i) {
        const Stop& s = stops[i];
        const P at = seen(s.at);
        if (i == m_wayStop)
            for (const bool in : {true, false}) {
                const P to = in ? s.in : s.out;
                if (length(to) < 0.5) continue;
                const P end = seen(s.at + to);
                const std::string id = in ? "pgm:way-in" : "pgm:way-out";
                m_c->polyline({{float(at[0]), float(at[1])}, {float(end[0]), float(end[1])}}, 1, line);
                grip(end, id, true, 3);
                hit({float(end[0]) - 7, float(end[1]) - 7, 14, 14}, id, Cursor::Cross).down = [this, h, node, s, in, units](const Mouse& m) {
                    startDrag([this, h, node, s, in, units, from = P{m.x, m.y}](const Mouse& mm) {
                        P a = s.in, b = s.out;
                        P& mine = in ? a : b;
                        P& other = in ? b : a;
                        mine = mine + units(P{mm.x, mm.y} - from);
                        if (!(mm.mods & ModAlt)) other = mine * (-(length(other) > 0.5 ? length(other) : length(mine)) / std::max(1e-9, length(mine)));  // one line through it; Alt: a corner
                        qd_keyframe_path(m_project, m_seq, h.clip, node, "position", s.time, a.data(), b.data());
                        heldChanged();
                    }, [this](const Mouse&) { edited(); }, Cursor::Cross);
                };
            }
        const std::string id = "pgm:way" + std::to_string(i);
        grip(at, id, false, 3.5f);
        auto& hh = hit({float(at[0]) - 8, float(at[1]) - 8, 16, 16}, id, Cursor::Move);
        hh.down = [this, h, node, s, i, units](const Mouse& m) {
            m_wayStop = i;
            startDrag([this, h, node, s, units, from = P{m.x, m.y}](const Mouse& mm) {
                P by = P{mm.x, mm.y} - from;
                if (mm.mods & ModShift) by[std::fabs(by[0]) > std::fabs(by[1]) ? 1 : 0] = 0;
                const P to = s.at + units(by);
                if (node) qd_effect_set(m_project, m_seq, h.clip, node, "position", to.data(), 2, s.time);
                else qd_clip_set_motion(m_project, m_seq, h.clip, "position", to[0], to[1], s.time, 0);
                heldChanged();
            }, [this](const Mouse&) { edited(); }, Cursor::Move);
        };
        hh.dbl = [this, start, s](const Mouse&) { seek(start + s.time); };  // to its time
        hh.right = [this, h, node, s, start, i](const Mouse& m) {
            m_wayStop = i;
            m_chosenKeys = {{h.clip, node, "position", s.time}};
            keyframeMenu(m_chosenKeys.front(), start, 0, m.x, m.y);
        };
    }
}

// Spatial Interpolation of the chosen keyframes of a place. 0 straight; 1 a corner whose two handles are apart; 2 smooth, by its
// neighbours; 3 smooth, by hand.
void Editor::setWayKind(int kind) {
    for (const KeyAt& k : m_chosenKeys) {
        const auto parsed = Json::parse(qd_clip_curve_json(m_project, m_seq, k.clip, k.effect, k.prop.c_str()));
        if (!parsed || !parsed.value().isArray()) continue;
        const auto& all = parsed.value().asArray();
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (std::fabs(all[i].at("time").asNumber() - k.time) > 0.25 / std::max(1.0, m_fps) || all[i].at("values").size() != 2) continue;
            const auto at = [&](std::size_t j) { return P{all[j].at("values").asArray()[0].asNumber(), all[j].at("values").asArray()[1].asNumber()}; };
            const P here = at(i), a = i ? at(i - 1) : here, b = i + 1 < all.size() ? at(i + 1) : here;
            P in{0, 0}, out{0, 0};
            if (kind) {
                const P along = b - a;
                const double whole = std::max(1e-9, length(along));
                in = along * (-length(here - a) / whole / 3), out = along * (length(b - here) / whole / 3);
            }
            if (qd_keyframe_path(m_project, m_seq, k.clip, k.effect, k.prop.c_str(), k.time, in.data(), out.data()) == 1) m_wayStop = i;
        }
    }
}

// ---------------------------------------------------------------- the points of a drawn outline
// One outline as the pen left it: each point and what leads into it and out of it, in the frame's pixels from its middle.
std::vector<std::array<double, 6>> Editor::knotsOf(const PictureHold& h) const {
    std::vector<std::array<double, 6>> out;
    if (!h.node.isObject() || !isShape(h.node) || std::lround(numOf(h.node, "kind", 0)) != 4) return out;
    const Json* p = paramOf(h.node, "path");
    const std::string path = p && p->at("value").isString() ? p->at("value").asString() : "";
    if (path.find('|') != std::string::npos) return out;  // several outlines in one: made elsewhere
    for (const char* at = path.c_str(); *at;) {
        std::array<double, 6> k{};
        for (std::size_t i = 0; i < 6; ++i) {
            char* end = nullptr;
            k[i] = std::strtod(at, &end);
            if (end == at) return {};
            at = *end == ',' ? end + 1 : end;
        }
        out.push_back(k);
        if (*at == ';') ++at;
        else if (*at) return {};
    }
    double w = 0, t = 0;
    for (const auto& k : out) w = std::max(w, std::fabs(k[0])), t = std::max(t, std::fabs(k[1]));
    const P size = pairOf(h.node, "size", {0, 0});
    const double sx = w > 0 ? size[0] / 2 / w : 1, sy = t > 0 ? size[1] / 2 / t : 1;  // as large as it is drawn
    for (auto& k : out)
        for (std::size_t i = 0; i < 6; ++i) k[i] *= i % 2 ? sy : sx;
    return out;
}

void Editor::putKnots(const PictureHold& h, const std::vector<std::array<double, 6>>& knots) {
    double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
    for (const auto& k : knots) x0 = std::min(x0, k[0]), x1 = std::max(x1, k[0]), y0 = std::min(y0, k[1]), y1 = std::max(y1, k[1]);
    const P mid{(x0 + x1) / 2, (y0 + y1) / 2}, was = pairOf(h.node, "position", {0, 0}), by = turned(mid, numOf(h.node, "rotation", 0));
    std::string path;
    for (const auto& k : knots) {
        char s[200];
        std::snprintf(s, sizeof s, "%s%.2f,%.2f,%.2f,%.2f,%.2f,%.2f", path.empty() ? "" : ";", k[0] - mid[0], k[1] - mid[1], k[2], k[3], k[4], k[5]);
        path += s;
    }
    qd_effect_set_string(m_project, m_seq, h.clip, idOf(h.node.at("id")), "path", path.c_str());
    putHeld(h, "size", std::max(2.0, x1 - x0), std::max(2.0, y1 - y0));
    putHeld(h, "position", was[0] + by[0], was[1] + by[1]);
    heldChanged();
}

void Editor::paintKnots(const PictureHold& h) {
    const auto knots = knotsOf(h);
    if (knots.empty()) return;
    const Way way{h.way};
    const double turn = numOf(h.node, "rotation", 0);
    const P mid = way.from(h.pivot);
    const auto seen = [&](double x, double y) { return way.to(mid + turned({x, y}, turn)); };
    const auto dot = [&](P at, const std::string& id, bool round, std::function<void(const Mouse&)> down) {
        const float half = hot(id) ? 4.5f : 3.5f, x = float(at[0]), y = float(at[1]);
        m_c->fillRoundRect({x - half - 1, y - half - 1, half * 2 + 2, half * 2 + 2}, round ? half + 1 : 1, rgba(0x000000A0));
        m_c->fillRoundRect({x - half, y - half, half * 2, half * 2}, round ? half : 1, hot(id) ? Color(C::white) : T(C::accent));
        hit({x - 7, y - 7, 14, 14}, id, Cursor::Cross).down = std::move(down);
    };
    // `part`: 0 the point, 2 what leads into it, 4 what leads out of it
    const auto pull = [this, h, knots, turn](std::size_t i, std::size_t part) {
        return [this, h, knots, turn, i, part](const Mouse& m) {
            m_knot = i;
            startDrag([this, h, knots, turn, i, part, start = P{m.x, m.y}](const Mouse& mm) {
                const Way to{h.way};
                P by = turned(to.from({mm.x, mm.y}) - to.from(start), -turn);
                if (mm.mods & ModShift) by[std::fabs(by[0]) > std::fabs(by[1]) ? 1 : 0] = 0;
                auto now = knots;
                now[i][part] += by[0], now[i][part + 1] += by[1];
                if (part && !(mm.mods & ModAlt)) now[i][6 - part] = -now[i][part], now[i][7 - part] = -now[i][part + 1];  // a smooth point; Alt: a corner
                putKnots(h, now);
            }, [this](const Mouse&) { edited(); }, Cursor::Cross);
        };
    };
    for (std::size_t i = 0; i < knots.size(); ++i) {
        const auto& k = knots[i];
        const P at = seen(k[0], k[1]);
        if (i == m_knot)
            for (const std::size_t part : {std::size_t(2), std::size_t(4)}) {
                if (std::hypot(k[part], k[part + 1]) < 0.5) continue;
                const P end = seen(k[0] + k[part], k[1] + k[part + 1]);
                m_c->polyline({{float(at[0]), float(at[1])}, {float(end[0]), float(end[1])}}, 1, T(C::accent));
                dot(end, "pgm:lead" + std::to_string(part), true, pull(i, part));
            }
        dot(at, "pgm:knot" + std::to_string(i), false, pull(i, 0));
        m_nextHits.back().dbl = [this, h, knots, i](const Mouse&) {  // a corner becomes a curve, and a curve a corner
            auto now = knots;
            auto& k2 = now[i];
            if (std::hypot(k2[2], k2[3]) + std::hypot(k2[4], k2[5]) > 0.5) k2[2] = k2[3] = k2[4] = k2[5] = 0;
            else {
                const auto &a = knots[(i + knots.size() - 1) % knots.size()], &b = knots[(i + 1) % knots.size()];
                k2[4] = (b[0] - a[0]) / 6, k2[5] = (b[1] - a[1]) / 6, k2[2] = -k2[4], k2[3] = -k2[5];
            }
            m_knot = i;
            const Step one(*this);
            putKnots(h, now);
            edited();
        };
    }
}

// ---------------------------------------------------------------- words, written on the picture
void Editor::beginWords(qd_id clip, qd_id layer, bool made) {
    endWords();
    const Json info = clipJson(clip);
    if (!info.isObject() || !info.at("generator").isArray()) return;
    for (const Json& n : info.at("generator").asArray())
        if (idOf(n.at("id")) == layer && isWords(n)) {
            m_writing.emplace();
            m_writing->clip = clip, m_writing->layer = layer, m_writing->made = made;
            m_writing->text = m_writing->sent = paramOf(n, "text")->at("value").asString();
            std::erase(m_writing->text, '\r');
            qd_history_group(m_project, 1, made ? "Text" : "Edit Text");  // all of the writing is one step
            m_writing->project = m_project;
            if (m_pb) qd_playback_pause(m_pb);
            typeInto(kWordsId, m_writing->text);
            m_focus = "program";
            return;
        }
}

void Editor::endWords() {
    if (!m_writing) return;
    const Words w = std::move(*m_writing);
    m_writing.reset();
    if (m_editId == kWordsId) m_editId.clear(), m_editText = nullptr;
    if (w.project != m_project) return;
    const bool nothing = w.made && w.text.empty();
    if (nothing) qd_history_drop(m_project), m_selected.clear(), m_layerInHand = false;
    else if (w.made && w.alone) {  // the clip is called by what it says
        std::string name = w.text.substr(0, w.text.find('\n'));
        name = name.substr(0, byteOf(name, 40));
        if (!name.empty()) qd_clip_rename(m_project, m_seq, w.clip, name.c_str());
    }
    qd_history_group(m_project, 0, nullptr);
    edited();
}

// What was written goes to the picture at once.
void Editor::wordsChanged() {
    if (!m_writing || m_editId != kWordsId || m_writing->text == m_writing->sent) return;
    m_writing->steps.push_back({m_writing->sent, m_writing->caret});
    if (m_writing->steps.size() > 400) m_writing->steps.erase(m_writing->steps.begin());
    sendWords();
}

void Editor::sendWords() {
    qd_effect_set_string(m_project, m_seq, m_writing->clip, m_writing->layer, "text", m_writing->text.c_str());
    m_writing->sent = m_writing->text;
    m_writing->caret = m_caret;
    heldChanged();
}

std::vector<std::array<double, 8>> Editor::wordPlaces() const {
    std::vector<std::array<double, 8>> out;
    const Json info = clipJson(m_writing->clip);
    if (!info.isObject()) return out;
    const Way way{placeOnPicture(info)};
    const int n = qd_effect_letters(m_project, m_seq, m_writing->clip, m_writing->layer, m_position, nullptr, 0);
    if (n < 1) return out;
    out.resize(std::size_t(n));
    (void)qd_effect_letters(m_project, m_seq, m_writing->clip, m_writing->layer, m_position, out[0].data(), n);
    for (auto& o : out)
        for (std::size_t i = 0; i < 8; i += 2) {
            const P at = way.to({o[i], o[i + 1]});
            o[i] = at[0], o[i + 1] = at[1];
        }
    return out;
}

// The letter before which a place on the picture is; nothing when it lies well outside the words.
std::optional<std::size_t> Editor::letterNear(float x, float y) const {
    const auto places = wordPlaces();
    double best = 1e30, tall = 0;
    std::size_t at = 0;
    const auto far = [&](const std::array<double, 8>& o, std::size_t side) {
        const P a{o[side], o[side + 1]}, b{o[side + 2], o[side + 3]}, d = b - a, m = P{x, y} - a;
        const double t = std::clamp((m[0] * d[0] + m[1] * d[1]) / std::max(1e-9, d[0] * d[0] + d[1] * d[1]), 0.0, 1.0);
        return length(m - d * t);
    };
    for (std::size_t i = 0; i < places.size(); ++i) {
        tall = std::max(tall, length(P{places[i][2], places[i][3]} - P{places[i][0], places[i][1]}));
        if (const double d = far(places[i], 0); d < best) best = d, at = i;
        const bool breaks = i < m_writing->text.size() && m_writing->text[byteOf(m_writing->text, i)] == '\n';
        if (const double d = far(places[i], 4); i + 1 < places.size() && !breaks && d < best - 1e-6) best = d, at = i + 1;
    }
    if (places.empty() || best > std::max(24.0, tall * 0.75)) return std::nullopt;
    return at;
}

void Editor::placeInWords(const Mouse& m) {
    if (!m_writing) return;
    if (const auto at = letterNear(m.x, m.y)) moveCaret(byteOf(m_writing->text, *at), false);
}

void Editor::paintWords() {
    // A figure of the panel is typed, or a colour or a font chosen: back to the words after it, and to what was chosen of them.
    if (m_dialog || m_editId.starts_with("gl:")) m_writing->aside = true;
    else if (m_editId.empty() && std::exchange(m_writing->aside, false)) {
        m_editId = kWordsId;
        m_editText = &m_writing->text;
        moveCaret(std::min(m_writing->anchor, m_writing->text.size()), false);
        moveCaret(std::min(m_writing->caret, m_writing->text.size()), true);
    }
    if ((m_editId != kWordsId && !m_writing->aside) || m_writing->project != m_project || playing()) return endWords();
    if (!m_writing->aside) {
        m_editText = &m_writing->text;
        const auto [a, b] = selected();
        m_writing->caret = m_caret;
        m_writing->anchor = m_caret == a ? b : a;
    }
    auto& h = hit(m_pictureSeen, kWordsId, Cursor::IBeam);
    h.down = [this](const Mouse& m) {
        const auto at = letterNear(m.x, m.y);
        if (!at) return endWords();
        moveCaret(byteOf(m_writing->text, *at), (m.mods & ModShift) != 0);
        startDrag([this](const Mouse& mm) {
            if (!m_writing) return;
            if (const auto to = letterNear(mm.x, mm.y)) moveCaret(byteOf(m_writing->text, *to), true);
        }, nullptr, Cursor::IBeam);
    };
    h.dbl = [this](const Mouse& m) {  // the word
        const auto at = letterNear(m.x, m.y);
        if (!at) return endWords();
        const std::string& t = m_writing->text;
        std::size_t a = byteOf(t, *at), b = a;
        const auto part = [&](std::size_t i) { return t[i] != ' ' && t[i] != '\n'; };
        while (a > 0 && part(a - 1)) --a;
        while (b < t.size() && part(b)) ++b;
        moveCaret(a, false), moveCaret(b, true);
    };
    const auto places = wordPlaces();
    if (places.empty()) return;
    const auto [a, b] = m_writing->aside ? std::pair{std::min(m_writing->anchor, m_writing->caret), std::max(m_writing->anchor, m_writing->caret)} : selected();
    const std::size_t from = letterOf(m_writing->text, a), to = letterOf(m_writing->text, b), caret = std::min(letterOf(m_writing->text, m_writing->caret), places.size() - 1);
    m_c->pushClip(m_pictureSeen);
    const Json info = clipJson(m_writing->clip);
    if (info.isObject() && info.at("generator").isArray())
        for (const Json& n : info.at("generator").asArray())
            if (idOf(n.at("id")) == m_writing->layer)
                if (const auto q = layerCorners(m_writing->clip, n)) {
                    const Way way{placeOnPicture(info)};
                    std::vector<Canvas::Point> round;
                    for (std::size_t i = 0; i <= 4; ++i) {
                        const P at = way.to((*q)[i % 4]);
                        round.push_back({float(at[0]), float(at[1])});
                    }
                    m_c->polyline(round, 2.5f, rgba(0x000000A0)), m_c->polyline(round, 1.25f, T(C::accent));
                }
    const auto bar = [this](const std::array<double, 8>& o, std::size_t side, float w, Color c) {
        m_c->polyline({{float(o[side]), float(o[side + 1])}, {float(o[side + 2]), float(o[side + 3])}}, w, c);
    };
    const Color a1 = T(C::accent), chosen{(a1.rgba & 0xFFFFFF00u) | 0x66u};
    for (std::size_t i = from; i < to && i < places.size();) {  // letters side by side are one piece
        std::size_t last = i;
        const auto joined = [&](std::size_t k) { return length(P{places[k][4], places[k][5]} - P{places[k + 1][0], places[k + 1][1]}) < 0.75 && length(P{places[k][6], places[k][7]} - P{places[k + 1][2], places[k + 1][3]}) < 0.75; };
        while (last + 1 < to && last + 1 < places.size() && joined(last)) ++last;
        const auto &o = places[i], &z = places[last];
        if (length(P{z[4], z[5]} - P{o[0], o[1]}) > 0.2)
            m_c->fillPolygon({{float(o[0]), float(o[1])}, {float(z[4]), float(z[5])}, {float(z[6]), float(z[7])}, {float(o[2]), float(o[3])}}, chosen);
        i = last + 1;
    }
    bar(places[caret], 0, 3.5f, rgba(0x000000A0)), bar(places[caret], 0, 1.75f, C::white);
    m_c->popClip();
}

// The keys while words are written on the picture. False: not theirs.
bool Editor::wordsKey(int vk, unsigned mods) {
    if (!m_writing || m_editId != kWordsId || m_dialog) return false;
    const bool ctrl = mods & ModCtrl, shift = mods & ModShift, alt = mods & ModAlt;
    m_editText = &m_writing->text;
    if (vk == KeyEscape || (vk == KeyEnter && ctrl)) return endWords(), true;
    if (alt && (vk == KeyLeft || vk == KeyRight)) {  // nearer and further, by 20 thousandths of the size; with Ctrl by 100
        kernBy((vk == KeyRight ? 1.0 : -1.0) * (ctrl ? 100 : 20));
        return true;
    }
    if (ctrl && vk == 'Z') {
        if (m_writing->steps.empty()) return true;
        const auto [text, caret] = m_writing->steps.back();
        m_writing->steps.pop_back();
        m_writing->text = text;
        moveCaret(std::min(caret, text.size()), false);
        sendWords();
        return true;
    }
    if (vk == KeyUp || vk == KeyDown || vk == KeyHome || vk == KeyEnd) {
        const auto places = wordPlaces();
        if (places.empty()) return true;
        const std::size_t now = std::min(letterOf(m_writing->text, m_caret), places.size() - 1);
        const P a{places[now][0], places[now][1]}, b{places[now][2], places[now][3]}, d = b - a;
        const double tall = std::max(1e-9, length(d));
        const P down = d * (1 / tall), along{down[1], -down[0]};
        std::size_t to = now;
        double best = 1e30;
        const auto off = [&](std::size_t i) { const P v = P{places[i][0], places[i][1]} - a; return P{v[0] * along[0] + v[1] * along[1], v[0] * down[0] + v[1] * down[1]}; };
        if (vk == KeyHome || vk == KeyEnd) {
            if (ctrl) to = vk == KeyHome ? 0 : places.size() - 1;
            else
                for (std::size_t i = now; i < places.size() && std::fabs(off(i)[1]) < tall * 0.3; vk == KeyHome ? --i : ++i) {
                    to = i;
                    if (vk == KeyHome && i == 0) break;
                }
        } else {
            const double way = vk == KeyDown ? 1 : -1;
            double next = 1e30;
            for (std::size_t i = 0; i < places.size(); ++i)
                if (const double y = off(i)[1] * way; y > tall * 0.3) next = std::min(next, y);
            for (std::size_t i = 0; i < places.size(); ++i)
                if (const P v = off(i); std::fabs(v[1] * way - next) < tall * 0.3 && std::fabs(v[0]) < best) best = std::fabs(v[0]), to = i;
        }
        moveCaret(byteOf(m_writing->text, to), shift);
        m_host.invalidate();
        return true;
    }
    if (vk == KeyEnter) {
        insertText("\n");
        return true;
    }
    if (ctrl && vk == 'V') {
        std::string s = m_host.clipboardText();
        std::erase(s, '\r');
        if (s.empty()) return true;
        const std::size_t at = letterOf(m_writing->text, selected().first);
        insertText(s);
        if (s == m_copiedWords.text) dressWords(at);
        return true;
    }
    if (ctrl && (vk == 'C' || vk == 'X')) takeWords();
    if (fieldKey(vk, mods)) {
        wordsChanged();
        return true;
    }
    if (ctrl || alt || vk >= 0x70) {  // a command: what was written stands, and the command runs
        endWords();
        return false;
    }
    return true;
}

namespace {
constexpr const char* kOfWords[] = {"font", "weight", "italic", "size", "fill", "baseline", "underline", "strikethrough"};  // what a word may have of its own
}  // namespace

// The chosen words go on the clipboard as text; how they look is kept beside it.
void Editor::takeWords() {
    const auto [a, b] = selected();
    const auto node = writtenLayer();
    if (a == b || !node) return;
    const std::size_t from = letterOf(m_writing->text, a), to = letterOf(m_writing->text, b);
    const Json* own = paramOf(*node, "looks");
    const std::string looks = own ? own->at("value").asString() : std::string();
    m_copiedWords.text = m_writing->text.substr(a, b - a);
    m_copiedWords.looks.clear();
    for (std::size_t i = from; i < to; ++i)
        for (const char* key : kOfWords) {
            Json is = qd::text::lookAt(looks, i, key);
            if (is.isNull())
                if (const Json* p = paramOf(*node, key)) is = p->at("value");
            if (!is.isNull()) m_copiedWords.looks = qd::text::lookSet(m_copiedWords.looks, i - from, i - from + 1, key, is.isBool() ? Json(is.asBool() ? 1.0 : 0.0) : is);
        }
}

// Words that were just pasted before letter `at` look as they did where they came from.
void Editor::dressWords(std::size_t at) {
    const auto node = writtenLayer();
    if (!node) return;
    const Json* own = paramOf(*node, "looks");
    const std::string was = own ? own->at("value").asString() : std::string();
    std::string now = was;
    for (const qd::text::Look& l : qd::text::looksFrom(m_copiedWords.looks))
        for (const auto& [key, value] : l.is.asObject()) {
            const Json* rest = paramOf(*node, key.c_str());
            const bool same = rest && (rest->at("value").isNumber() && value.isNumber() ? std::fabs(rest->at("value").asNumber() - value.asNumber()) < 1e-6 : rest->at("value").dump(0) == value.dump(0));
            now = qd::text::lookSet(now, at + l.from, at + l.to, key, same ? Json() : value);
        }
    if (now == was) return;
    qd_effect_set_string(m_project, m_seq, m_writing->clip, m_writing->layer, "looks", now.c_str());
    heldChanged();
}

std::optional<Json> Editor::writtenLayer() const {
    const Json info = clipJson(m_writing->clip);
    if (info.isObject() && info.at("generator").isArray())
        for (const Json& n : info.at("generator").asArray())
            if (idOf(n.at("id")) == m_writing->layer) return n;
    return std::nullopt;
}

// The letters chosen of the words that are written, for a panel that changes how they look.
std::optional<std::pair<std::size_t, std::size_t>> Editor::chosenLetters(qd_id layer) const {
    if (!m_writing || m_writing->layer != layer || (m_editId != kWordsId && !m_writing->aside)) return std::nullopt;
    const auto [a, b] = m_writing->aside ? std::pair{std::min(m_writing->anchor, m_writing->caret), std::max(m_writing->anchor, m_writing->caret)} : selected();
    if (a == b) return std::nullopt;
    return std::pair{letterOf(m_writing->text, a), letterOf(m_writing->text, b)};
}

// ---------------------------------------------------------------- kerning
// The letter whose room to the next one the caret stands in; nothing at the ends, or when several are chosen.
std::optional<std::size_t> Editor::kernPlace() const {
    if (!m_writing || (m_editId != kWordsId && !m_writing->aside)) return std::nullopt;
    const auto [a, b] = m_writing->aside ? std::pair{std::min(m_writing->anchor, m_writing->caret), std::max(m_writing->anchor, m_writing->caret)} : selected();
    const std::string& t = m_writing->text;
    if (a != b || a == 0 || a >= t.size() || t[a] == '\n' || t[a - 1] == '\n') return std::nullopt;
    return letterOf(t, a) - 1;
}

double Editor::kernNow() const {
    const auto at = kernPlace();
    if (!at) return 0;
    const Json info = clipJson(m_writing->clip);
    if (info.isObject() && info.at("generator").isArray())
        for (const Json& n : info.at("generator").asArray())
            if (idOf(n.at("id")) == m_writing->layer)
                if (const Json* p = paramOf(n, "kerning"))
                    for (const auto& [i, v] : qd::text::kernFrom(p->at("value").asString()))
                        if (i == *at) return v;
    return 0;
}

void Editor::setKern(double to) {
    const auto at = kernPlace();
    if (!at) return;
    const Json info = clipJson(m_writing->clip);
    for (const Json& n : info.at("generator").asArray()) {
        if (idOf(n.at("id")) != m_writing->layer) continue;
        const Json* p = paramOf(n, "kerning");
        if (!p) return;
        auto all = qd::text::kernFrom(p->at("value").asString());
        std::erase_if(all, [&](const auto& k) { return k.first == *at; });
        if (std::fabs(to) > 1e-6) all.emplace_back(*at, float(std::clamp(to, -1000.0, 10000.0)));
        std::ranges::sort(all);
        qd_effect_set_string(m_project, m_seq, m_writing->clip, m_writing->layer, "kerning", qd::text::kernText(all).c_str());
        return heldChanged();
    }
}

void Editor::kernBy(double step) { setKern(kernNow() + step); }
}  // namespace fd
