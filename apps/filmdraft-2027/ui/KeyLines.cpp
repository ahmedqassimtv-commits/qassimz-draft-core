// FilmDraft Pro 2027 - any one setting of a clip as a line on it in the timeline: chosen from the clip's fx badge, pulled up
// and down, with its keyframes on it to be moved, added (Ctrl-click or the Pen) and taken away. Volume, Opacity and Speed
// have lines of their own (TimelineLines.cpp, SpeedLines.cpp); this is for the rest.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
qd_id idIn(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }
float lineAt01(double v, double lo, double hi, const Rect& a) { return a.y + 4 + float(1 - std::clamp((v - lo) / std::max(1e-9, hi - lo), 0.0, 1.0)) * (a.h - 8); }
}  // namespace

Json Editor::clipSays(qd_id clip) const {
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":" +
                          std::to_string(m_position) + "}}";
    const auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
    return r ? r.value().at("result") : Json();
}

// The line as it stands now; nothing when the clip or the effect is gone. Read again after every edit.
Editor::KeyLine* Editor::keyLineOf(const ClipView& c) {
    const auto at = m_keyLines.find(c.id);
    if (at == m_keyLines.end() || c.track >= m_tracks.size() || !m_tracks[c.track].video || m_tracks[c.track].h < S::trackHeight) return nullptr;
    KeyLine& l = at->second;
    if (l.stamp == m_editStamp && l.known) return &l;
    const Json info = clipSays(c.id);
    if (!info.isObject()) return nullptr;
    l.known = false;
    double lo = 0, hi = 1;
    if (!l.effect) {
        const Json& v = info.at("motion").at(l.prop);
        l.still = v.isArray() ? v.asArray()[0].asNumber() : v.asNumber();
        lo = l.prop == "rotation" ? -180 : 0, hi = l.prop == "rotation" ? 180 : 2;
        l.known = true;
    } else {
        for (const Json& e : info.at("effects").asArray())
            if (idIn(e.at("id")) == l.effect)
                for (const Json& p : e.at("params").asArray())
                    if (p.at("key").asString() == l.prop && p.at("value").isNumber()) l.still = p.at("value").asNumber(), lo = p.at("min").asNumber(), hi = p.at("max").asNumber(), l.known = true;
    }
    if (!l.known) {
        m_keyLines.erase(at);
        return nullptr;
    }
    l.points.clear();
    if (const auto r = Json::parse(qd_clip_curve_json(m_project, m_seq, c.id, l.effect, l.prop.c_str())); r && r.value().isArray())
        for (const Json& k : r.value().asArray()) {
            curve::Point p{};
            p.time = k.at("time").asNumber(), p.value = k.at("values").asArray()[0].asNumber(), p.kind = int(k.at("kind").asNumber());
            const auto& e = k.at("ease").asArray();
            p.x1 = e[0].asNumber(), p.y1 = e[1].asNumber(), p.x2 = e[2].asNumber(), p.y2 = e[3].asNumber();
            l.points.push_back(p);
        }
    // What the setting can be from end to end, unless that is so much that nothing would be seen to move.
    double low = l.still, high = l.still;
    for (const auto& p : l.points) low = std::min(low, p.value), high = std::max(high, p.value);
    if (hi - lo > 2000) lo = std::min(0.0, low - 50), hi = std::max(100.0, high * 1.5 + 50);
    if (!m_drag) l.lo = std::min(lo, low - (low < lo ? (hi - lo) * 0.1 : 0)), l.hi = std::max(hi, high + (high > hi ? (hi - lo) * 0.1 : 0));  // under the hand the scale stays
    l.stamp = m_editStamp;
    return &l;
}

std::optional<Editor::KeyLineHit> Editor::keyLineAt(const Mouse& m) {
    if ((m_tool != "select" && m_tool != "pen") || m_exporting || m_keyLines.empty()) return std::nullopt;
    const ClipView* c = clipAt(m.x, m.y, m_tlTracks);
    if (!c || m_tracks[c->track].locked) return std::nullopt;
    const KeyLine* l = keyLineOf(*c);
    if (!l) return std::nullopt;
    KeyLineHit hit{c->id, c->start, lineArea(*c), -1, false};
    float best = 7;
    for (std::size_t i = 0; i < l->points.size(); ++i) {
        const float d = std::hypot(float(timeToX(c->start + l->points[i].time)) - m.x, lineAt01(l->points[i].value, l->lo, l->hi, hit.area) - m.y);
        if (d < best) best = d, hit.point = int(i);
    }
    if (hit.point >= 0) return hit;
    const float reach = pointer::edgeReach(hit.area.w);
    if (m_tool == "select" && (m.x < hit.area.x + reach || m.x > hit.area.right() - reach)) return std::nullopt;
    hit.onLine = std::fabs(lineAt01(curve::valueAt(l->points, xToTime(m.x) - c->start, l->still), l->lo, l->hi, hit.area) - m.y) < 5;
    if (hit.onLine || (m_tool == "pen" && m.y >= hit.area.y)) return hit;
    return std::nullopt;
}

// At `time` of the clip, or for all of it (-1).
bool Editor::setKeyLine(qd_id clip, const KeyLine& l, double value, double time) {
    if (!l.effect) return qd_clip_set_motion(m_project, m_seq, clip, l.prop.c_str(), value, l.prop == "scale" ? value : 0, time, 0) == 1;
    return qd_effect_set(m_project, m_seq, clip, l.effect, l.prop.c_str(), &value, 1, time) == 1;
}

void Editor::pressKeyLine(const Mouse& m, const KeyLineHit& hit) {
    const auto c = std::ranges::find(m_clips, hit.clip, &ClipView::id);
    if (c == m_clips.end()) return;
    const double length = c->duration, start = c->start, frame = 1 / std::max(1.0, m_fps);
    KeyLine* now = keyLineOf(*c);
    if (!now) return;
    KeyLine l = *now;
    if (!m_selected.count(hit.clip)) {
        m_selected = {hit.clip};
        refresh();
    }
    m_points = {};
    int held = hit.point;
    const Rect area = hit.area;
    const auto valueAtY = [l, area](float y) { return l.hi - std::clamp(double(y - area.y - 4) / std::max(1.0, double(area.h - 8)), 0.0, 1.0) * (l.hi - l.lo); };
    if (held < 0 && (m_tool == "pen" || (m.mods & ModCtrl))) {
        const double t = std::clamp(onFrame(xToTime(m.x)) - start, 0.0, length);
        beginStep();
        if (!setKeyLine(hit.clip, l, hit.onLine ? curve::valueAt(l.points, t, l.still) : valueAtY(m.y), t)) return endStep();
        edited();
        const auto again = std::ranges::find(m_clips, hit.clip, &ClipView::id);
        now = again == m_clips.end() ? nullptr : keyLineOf(*again);
        if (!now) return;
        l = *now;
        for (std::size_t i = 0; i < l.points.size(); ++i)
            if (std::fabs(l.points[i].time - t) < frame / 2) held = int(i);
    }
    // A point goes where the hand goes; a stretch between two of them goes up and down with both; without any the value does.
    std::vector<std::size_t> which;
    if (held >= 0) which = {std::size_t(held)};
    else if (!l.points.empty()) {
        const double t = xToTime(m.x) - start;
        std::size_t next = 0;
        while (next < l.points.size() && l.points[next].time <= t) ++next;
        if (next > 0) which.push_back(next - 1);
        if (next < l.points.size()) which.push_back(next);
    }
    const double was = held >= 0 ? l.points[std::size_t(held)].value : curve::valueAt(l.points, xToTime(m.x) - start, l.still);
    if (held >= 0) m_chosenKeys = {{hit.clip, l.effect, l.prop, l.points[std::size_t(held)].time}};
    const double least = held > 0 ? l.points[std::size_t(held) - 1].time + frame : 0, most = held >= 0 && std::size_t(held) + 1 < l.points.size() ? l.points[std::size_t(held) + 1].time - frame : length;
    m_keyLineNow = keyLineFigure(l, was);
    startDrag([=, this, x0 = m.x, y0 = m.y, last = m.y, at = m.y, moved = false, time = held >= 0 ? l.points[std::size_t(held)].time : 0.0](const Mouse& mm) mutable {
        at += (mm.y - last) * (mm.mods & ModCtrl ? 0.2f : 1.f);
        last = mm.y;
        if (!moved && std::hypot(mm.x - x0, mm.y - y0) < 2) return;
        moved = true;
        const double to = std::clamp(was - double(at - y0) / std::max(1.0, double(area.h - 8)) * (l.hi - l.lo), l.lo, l.hi);
        bool any = false;
        if (held >= 0) {
            const double t = std::clamp(onFrame(start + l.points[std::size_t(held)].time + double(mm.x - x0) / m_pxPerSec) - start, std::min(least, time), std::max(most, time));
            if (std::fabs(t - time) > 1e-6 && qd_keyframe_move(m_project, m_seq, hit.clip, l.effect, l.prop.c_str(), time, t) == 1) time = t, any = true, m_chosenKeys = {{hit.clip, l.effect, l.prop, t}};
            any |= setKeyLine(hit.clip, l, to, time);
        } else if (!which.empty()) {
            for (const std::size_t i : which) any |= setKeyLine(hit.clip, l, std::clamp(l.points[i].value + to - was, l.lo, l.hi), l.points[i].time);
        } else {
            any = setKeyLine(hit.clip, l, to, -1);
        }
        if (!any) return;
        m_keyLineNow = keyLineFigure(l, to);
        edited();
    }, [this](const Mouse&) { m_keyLineNow.clear(); m_host.invalidate(); }, held >= 0 ? Cursor::Move : Cursor::SizeNS);
}

std::string Editor::keyLineFigure(const KeyLine& l, double v) const {
    char s[64];
    if (!l.effect && l.prop == "scale") std::snprintf(s, sizeof s, "%.1f %%", v * 100);
    else if (!l.effect) std::snprintf(s, sizeof s, "%.1f\xC2\xB0", v);
    else std::snprintf(s, sizeof s, l.hi - l.lo <= 20 ? "%.2f" : "%.1f", v);
    return shownText(l.label) + "  " + s;
}

void Editor::paintKeyLine(const ClipView& c, const Rect& area) {
    const KeyLine* l = keyLineOf(c);
    const float x0 = std::max(area.x, m_tlArea.x), x1 = std::min(area.right(), m_tlArea.right());
    if (!l || x1 <= x0) return;
    std::vector<Canvas::Point> path;
    for (float x = x0; x <= x1; x += 1.5f) path.push_back({x, lineAt01(curve::valueAt(l->points, xToTime(x) - c.start, l->still), l->lo, l->hi, area)});
    m_c->polyline(path, m_selected.count(c.id) ? 4.f : 3.5f, rgba(0x00000066));
    m_c->polyline(path, m_selected.count(c.id) ? 2.f : 1.5f, rgba(0xFFFFFFE6));
    if (area.w > 90) text(l->label, {area.x + 6, area.bottom() - 15, area.w - 12, 12}, 9.5f, rgba(0xFFFFFFB0));
    for (const auto& p : l->points) {
        if (p.time < -1e-6 || p.time > c.duration + 1e-6) continue;
        const float x = float(timeToX(c.start + p.time)), y = lineAt01(p.value, l->lo, l->hi, area);
        if (x < x0 - 6 || x > x1 + 6) continue;
        const Color ink = keyChosen({c.id, l->effect, l->prop, p.time}) ? T(C::accent) : rgb(0xC4C4C4);
        const auto mark = [&](float r, Color col) {
            if (p.kind == curve::Linear) m_c->fillPolygon({{x, y - r - 1.5f}, {x + r, y - r / 2 - 0.5f}, {x + r, y + r / 2 + 0.5f}, {x, y + r + 1.5f}, {x - r, y + r / 2 + 0.5f}, {x - r, y - r / 2 - 0.5f}}, col);
            else m_c->fillRoundRect({x - r, y - r, 2 * r, 2 * r}, p.kind == curve::Hold ? 0 : r, col);
        };
        mark(5, rgba(0x000000CC));
        mark(4, ink);
    }
}

// The fx badge of a clip: which of its settings the line on it is of.
void Editor::keyLineMenu(qd_id clip, float x, float y) {
    const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
    if (c == m_clips.end() || c->track >= m_tracks.size()) return;
    const bool picture = m_tracks[c->track].video;
    const auto now = m_keyLines.find(clip);
    const auto item = [](const std::string& label, const std::string& cmd, bool on) {
        MenuItem it;
        it.label = label, it.command = cmd, it.checked = on;
        return it;
    };
    const auto group = [](const std::string& label, std::vector<MenuItem> rows) {
        MenuItem it;
        it.label = label, it.submenu = true, it.items = std::move(rows);
        return it;
    };
    const auto is = [&](qd_id fx, const std::string& prop) { return now != m_keyLines.end() && now->second.effect == fx && now->second.prop == prop; };
    std::vector<MenuItem> items;
    struct Way { qd_id effect; std::string prop, label; };
    std::vector<Way> ways;
    if (picture) {
        std::vector<MenuItem> rows;
        for (const auto& [prop, label] : {std::pair{"scale", "Scale"}, std::pair{"rotation", "Rotation"}}) rows.push_back(item(label, "way:" + std::to_string(ways.size()), is(0, prop))), ways.push_back({0, prop, label});
        items.push_back(group("Motion", std::move(rows)));
        const bool other = now != m_keyLines.end() || hasSpeedLine(*c);
        items.push_back(group("Opacity", {item("Opacity", "opacity", !other && shows("Show Opacity Line", false))}));
        if (canRamp(*c)) items.push_back(group("Time Remapping", {item("Speed", "speed", now == m_keyLines.end() && hasSpeedLine(*c))}));
        const Json info = clipSays(clip);
        if (info.at("effects").isArray())
            for (const Json& e : info.at("effects").asArray()) {
                std::vector<MenuItem> own;
                for (const Json& p : e.at("params").asArray())
                    if (p.at("type").asString() == "float") own.push_back(item(p.at("label").asString(), "way:" + std::to_string(ways.size()), is(idIn(e.at("id")), p.at("key").asString()))), ways.push_back({idIn(e.at("id")), p.at("key").asString(), p.at("label").asString()});
                if (!own.empty()) items.push_back(group(e.at("name").isString() ? e.at("name").asString() : e.at("type").asString(), std::move(own)));
            }
    } else {
        items.push_back(group("Volume", {item("Level", "volume", shows("Show Volume Line"))}));
    }
    const std::string pick = menu(items, x, y);
    if (pick.empty()) return;
    const auto show = [this](const char* what, bool on) {
        m_prefs[prefKey("Timeline view", what)] = on;
        savePrefs();
        m_host.invalidate();
    };
    if (pick == "volume") return show("Show Volume Line", !shows("Show Volume Line"));
    if (pick.starts_with("way:")) {
        const Way& w = ways[std::size_t(std::atoi(pick.c_str() + 4))];
        if (is(w.effect, w.prop)) m_keyLines.erase(clip);  // chosen again: put away
        else {
            KeyLine l;
            l.effect = w.effect, l.prop = w.prop, l.label = w.label;
            m_keyLines[clip] = std::move(l);
        }
    } else {
        m_keyLines.erase(clip);
        m_speedShown[clip] = pick == "speed" && !hasSpeedLine(*c);
        if (pick == "opacity") show("Show Opacity Line", true);
    }
    if (m_tracks[c->track].h < S::trackHeight) say(shownText("Make the track taller to see the line"));
    m_host.invalidate();
}

}  // namespace fd
