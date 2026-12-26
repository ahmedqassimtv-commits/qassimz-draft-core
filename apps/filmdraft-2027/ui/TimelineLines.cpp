// The line on a clip: the volume of a sound, the opacity of a picture, with the points it bends at. It is pulled, bent
// and cut into with the Selection tool and the Pen; every drag is one step to undo. What is drawn is the value played:
// the line is read from the engine's own points (apps/shared/Curve.h).
#include <algorithm>
#include <cmath>
#include <string>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;

namespace {
// The volume line's height is the ear's: the cube root of the gain, with +15 dB at the top and silence at the bottom.
// 0 dB lies a little above the middle, and a pixel is worth about the same loudness anywhere near it.
constexpr double kTopDb = 15, kFloorDb = -60;
double heightOf(double db) { return std::pow(10.0, (db - kTopDb) / 60.0); }
const std::vector<curve::Point>& pointsOf(const std::vector<curve::Point>& volume, const std::vector<curve::Point>& opacity, bool picture) { return picture ? opacity : volume; }
}  // namespace

float Editor::lineY(bool opacity, double value, const Rect& area) const {
    const double h = opacity ? std::clamp(value, 0.0, 1.0) : value <= kFloorDb ? 0 : std::clamp(heightOf(value), 0.0, 1.0);
    return area.y + 3 + float((1 - h) * double(area.h - 6));
}

double Editor::lineValue(bool opacity, float y, const Rect& area) const {
    const double h = 1 - std::clamp(double(y - area.y - 3) / std::max(1.0, double(area.h - 6)), 0.0, 1.0);
    if (opacity) return std::round(h * 1000) / 1000;
    if (h < heightOf(kFloorDb)) return -96;
    const double db = std::round((kTopDb + 60 * std::log10(h)) * 10) / 10;
    return std::fabs(db) < 0.35 ? 0 : db;  // it holds at 0
}

bool Editor::hasLine(const ClipView& c) const {
    if (c.track >= m_tracks.size() || m_tracks[c.track].h < S::trackHeight) return false;
    if (!m_tracks[c.track].video) return shows("Show Volume Line");
    if (hasSpeedLine(c) || m_keyLines.count(c.id)) return false;  // that one is shown instead
    return shows("Show Opacity Line", false) || m_tool == "pen" || !c.opacityCurve.empty();  // where it is wanted, it is there
}

Rect Editor::lineArea(const ClipView& c) const {
    const TrackView& t = m_tracks[c.track];
    const float x0 = float(timeToX(c.start)), x1 = float(timeToX(c.start + c.duration));
    return {x0, m_tlTracks.y + t.y + 14, x1 - x0, t.h - 15};
}

std::optional<Editor::LineHit> Editor::lineAt(const Mouse& m) const {
    if ((m_tool != "select" && m_tool != "pen") || m_exporting) return std::nullopt;
    const ClipView* c = clipAt(m.x, m.y, m_tlTracks);
    if (!c || m_tracks[c->track].locked || !hasLine(*c)) return std::nullopt;
    LineHit hit{c, lineArea(*c), m_tracks[c->track].video, false, -1};
    const auto& points = pointsOf(c->volumeCurve, c->opacityCurve, hit.opacity);
    float best = 7;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float d = std::hypot(float(timeToX(c->start + points[i].time)) - m.x, lineY(hit.opacity, points[i].value, hit.area) - m.y);
        if (d < best) best = d, hit.point = int(i);
    }
    if (hit.point >= 0) return hit;
    const float reach = pointer::edgeReach(hit.area.w);
    if (m_tool == "select" && (m.x < hit.area.x + reach || m.x > hit.area.right() - reach)) return std::nullopt;  // the ends are for trimming
    // Near the line: also where it is steep, so between its heights a little to either side.
    const double still = hit.opacity ? c->opacity : c->volumeDb;
    float low = 1e9f, high = -1e9f;
    for (const float dx : {-2.f, 0.f, 2.f}) {
        const float y = lineY(hit.opacity, curve::valueAt(points, xToTime(m.x + dx) - c->start, still), hit.area);
        low = std::min(low, y);
        high = std::max(high, y);
    }
    hit.onLine = m.y > low - 4 && m.y < high + 4;
    if (hit.onLine) return hit;
    // The Pen draws anywhere on a clip that has points already; the first one is put on the line, so a press never
    // makes the whole clip louder or fainter at once.
    if (m_tool == "pen" && m.y >= hit.area.y) return hit;
    return std::nullopt;
}

bool Editor::setCurve(qd_id clip, bool opacity, const std::vector<curve::Point>& points) {
    return qd_clip_set_curve(m_project, m_seq, clip, opacity ? "opacity" : "volume", points.data(), int(points.size())) == 1;
}

void Editor::addVolume(qd_id clip, double db) {
    for (const auto& c : m_clips) {
        if (c.id != clip) continue;
        if (c.volumeCurve.empty()) {
            qd_clip_set_volume(m_project, m_seq, clip, std::clamp(c.volumeDb + db, -96.0, 15.0), -1);
            return;
        }
        auto points = c.volumeCurve;
        for (auto& p : points) p.value = std::clamp(p.value + db, -96.0, 15.0);
        setCurve(clip, false, points);
        return;
    }
}

void Editor::setVolumeHere(qd_id clip, double db) {
    double at = -1;
    for (const auto& c : m_clips)
        if (c.id == clip && !c.volumeCurve.empty()) at = std::clamp(m_position - c.start, 0.0, c.duration);
    qd_clip_set_volume(m_project, m_seq, clip, std::clamp(db, -96.0, 15.0), at);
}

void Editor::pressLine(const Mouse& m, const LineHit& hit) {
    const ClipView c = *hit.clip;  // a copy: refresh() rebuilds the list
    const bool opacity = hit.opacity;
    std::vector<curve::Point> points = pointsOf(c.volumeCurve, c.opacityCurve, opacity);
    const double still = opacity ? c.opacity : c.volumeDb, frame = 1 / std::max(1.0, m_fps);
    if (m_points.clip != c.id || m_points.opacity != opacity) m_points = {c.id, opacity, {}};
    if (!m_selected.count(c.id)) {
        m_selected = {c.id};
        refresh();
    }
    const auto chosen = [&](double t) { return std::any_of(m_points.times.begin(), m_points.times.end(), [&](double x) { return std::fabs(x - t) < frame / 4; }); };
    int held = hit.point;
    if (held >= 0 && (m.mods & ModCtrl)) {  // straight becomes bent, bent becomes straight
        curve::Point& p = points[std::size_t(held)];
        p.kind = p.kind == curve::Linear ? curve::Bezier : curve::Linear;
        p.x1 = p.y1 = p.x2 = p.y2 = 0;
        m_points.times = {p.time};
        if (setCurve(c.id, opacity, points)) edited();
        return;
    }
    if (held >= 0 && (m.mods & ModShift)) {  // one more, or one fewer
        const double t = points[std::size_t(held)].time;
        if (chosen(t)) std::erase_if(m_points.times, [&](double x) { return std::fabs(x - t) < frame / 4; });
        else m_points.times.push_back(t);
        m_host.invalidate();
        return;
    }
    const bool adds = held < 0 && (m_tool == "pen" || (m.mods & ModCtrl));
    if (adds) {
        const double t = std::clamp(onFrame(xToTime(m.x)) - c.start, 0.0, c.duration);
        const double on = curve::valueAt(points, t, still);
        held = int(curve::put(points, t, hit.onLine || points.empty() ? on : lineValue(opacity, m.y, hit.area), frame / 4));
        if (held > 0 && points[std::size_t(held)].kind == 0) {  // a stretch cut in two keeps going the way it went, if it was held
            if (points[std::size_t(held) - 1].kind == curve::Hold) points[std::size_t(held)].kind = curve::Hold;
        }
        m_points.times = {points[std::size_t(held)].time};
        beginStep();
        if (!setCurve(c.id, opacity, points)) return endStep();
        edited();
    }
    if (held >= 0) {
        const double t = points[std::size_t(held)].time;
        if (!chosen(t)) m_points.times = {t};
        std::set<std::size_t> which;
        for (std::size_t i = 0; i < points.size(); ++i)
            if (chosen(points[i].time)) which.insert(i);
        dragPoints(m, c.id, hit.area, opacity, points, which, std::size_t(held), true);
        return;
    }
    // The line itself: the two points it runs between go up and down together; without points the one value does.
    m_points.times.clear();
    if (!points.empty()) {
        const double t = xToTime(m.x) - c.start;
        std::size_t next = 0;
        while (next < points.size() && points[next].time <= t) ++next;
        std::set<std::size_t> which;
        if (next > 0) which.insert(next - 1);
        if (next < points.size() && !(next > 0 && points[next - 1].kind == curve::Hold)) which.insert(next);
        dragPoints(m, c.id, hit.area, opacity, points, which, *which.begin(), false);
        return;
    }
    const float off = lineY(opacity, still, hit.area) - m.y;
    m_lineNow = Reading{opacity, still, -1};
    startDrag(
        [this, id = c.id, opacity, r = hit.area, off, y0 = m.y, last = m.y, at = m.y](const Mouse& mm) mutable {
            at += (mm.y - last) * (mm.mods & ModCtrl ? 0.2f : 1.f);  // Ctrl: five times finer
            last = mm.y;
            const double v = lineValue(opacity, at + off, r);
            if (std::fabs(at - y0) < 1 || (m_lineNow && m_lineNow->value == v)) return;
            const int ok = opacity ? qd_clip_set_motion(m_project, m_seq, id, "opacity", v, 0, -1, 0) : qd_clip_set_volume(m_project, m_seq, id, v, -1);
            if (ok != 1) return;
            m_lineNow = Reading{opacity, v, -1};
            edited();
        },
        [this](const Mouse&) { m_lineNow.reset(); }, Cursor::SizeNS);
}

void Editor::dragPoints(const Mouse& m, qd_id clip, const Rect& area, bool opacity, std::vector<curve::Point> from, std::set<std::size_t> which, std::size_t held, bool sideways) {
    double start = 0, length = 0;
    for (const auto& c : m_clips)
        if (c.id == clip) start = c.start, length = c.duration;
    // How far they may go in time: to the points beside them that stay, and to the clip's ends.
    const double frame = 1 / std::max(1.0, m_fps);
    double least = -1e18, most = 1e18;
    for (const std::size_t i : which) {
        least = std::max(least, -from[i].time);
        most = std::min(most, length - from[i].time);
        if (i > 0 && !which.count(i - 1)) least = std::max(least, from[i - 1].time + frame - from[i].time);
        if (i + 1 < from.size() && !which.count(i + 1)) most = std::min(most, from[i + 1].time - frame - from[i].time);
    }
    least = std::min(least, 0.0);
    most = std::max(most, 0.0);
    m_lineNow = Reading{opacity, from[held].value, sideways ? start + from[held].time : -1};
    startDrag(
        [=, this, x0 = m.x, y0 = m.y, last = Mouse(m), dx = 0.f, dy = 0.f, moved = false](const Mouse& mm) mutable {
            const float fine = mm.mods & ModCtrl ? 0.2f : 1.f;
            dx += (mm.x - last.x) * fine;
            dy += (mm.y - last.y) * fine;
            last = mm;
            if (!moved && std::hypot(mm.x - x0, mm.y - y0) < 2) return;
            moved = true;
            const bool across = sideways && !((mm.mods & ModShift) && std::fabs(dy) >= std::fabs(dx)), up = !((mm.mods & ModShift) && sideways && std::fabs(dx) > std::fabs(dy));
            const double dt = across ? std::clamp(onFrame(start + from[held].time + double(dx) / m_pxPerSec) - start - from[held].time, least, most) : 0;
            auto now = from;
            std::vector<double> times;
            for (const std::size_t i : which) {
                now[i].time += dt;
                if (up && dy != 0) now[i].value = lineValue(opacity, lineY(opacity, from[i].value, area) + dy, area);
                times.push_back(now[i].time);
            }
            if (!setCurve(clip, opacity, now)) return;
            if (sideways) m_points = {clip, opacity, times};
            m_lineNow = Reading{opacity, now[held].value, sideways ? start + now[held].time : -1};
            edited();
        },
        [this](const Mouse&) { m_lineNow.reset(); }, sideways ? Cursor::Move : Cursor::SizeNS);
}

bool Editor::deletePoints() {
    if (m_points.times.empty() || m_exporting) return false;
    for (const auto& c : m_clips) {
        if (c.id != m_points.clip) continue;
        auto points = pointsOf(c.volumeCurve, c.opacityCurve, m_points.opacity);
        const std::size_t before = points.size();
        std::erase_if(points, [&](const curve::Point& p) {
            return std::any_of(m_points.times.begin(), m_points.times.end(), [&](double t) { return std::fabs(t - p.time) < 0.25 / std::max(1.0, m_fps); });
        });
        const qd_id id = c.id;
        const bool opacity = m_points.opacity;
        m_points = {};
        if (points.size() == before) return false;
        if (setCurve(id, opacity, points)) edited();
        return true;
    }
    m_points = {};
    return false;
}

void Editor::lineMenu(const LineHit& hit, float x, float y) {
    const ClipView c = *hit.clip;
    auto points = pointsOf(c.volumeCurve, c.opacityCurve, hit.opacity);
    std::vector<MenuItem> items;
    const auto row = [&](const char* label, const std::string& cmd, bool on = false, bool can = true) {
        MenuItem it;
        it.label = label;
        it.command = cmd;
        it.checked = on;
        it.enabled = can;
        items.push_back(it);
    };
    MenuItem line;
    line.separator = true;
    if (hit.point >= 0) {
        const int kind = points[std::size_t(hit.point)].kind;
        for (const auto& [label, k] : {std::pair{"Linear", 0}, std::pair{"Bezier", 1}, std::pair{"Hold", 4}, std::pair{"Ease In", 5}, std::pair{"Ease Out", 6}})
            row(label, "kind:" + std::to_string(k), kind == k);
        items.push_back(line);
        row("Delete Point", "delete");
    } else {
        row("Add Point", "add");
    }
    row("Delete All Points", "all", false, !points.empty());
    const std::string pick = menu(items, x, y);
    if (pick.empty()) return;
    if (pick.rfind("kind:", 0) == 0) {
        curve::Point& p = points[std::size_t(hit.point)];
        p.kind = std::stoi(pick.substr(5));
        p.x1 = p.y1 = p.x2 = p.y2 = 0;
    } else if (pick == "delete") {
        points.erase(points.begin() + hit.point);
    } else if (pick == "all") {
        points.clear();
    } else {
        const double t = std::clamp(onFrame(xToTime(x)) - c.start, 0.0, c.duration);
        curve::put(points, t, curve::valueAt(points, t, hit.opacity ? c.opacity : c.volumeDb), 0.25 / std::max(1.0, m_fps));
    }
    m_points = {};
    if (setCurve(c.id, hit.opacity, points)) edited();
}

void Editor::paintLine(const ClipView& c, const Rect& area) {
    const bool opacity = m_tracks[c.track].video;
    const auto& points = pointsOf(c.volumeCurve, c.opacityCurve, opacity);
    const double still = opacity ? c.opacity : c.volumeDb;
    const float x0 = std::max(area.x, m_tlArea.x), x1 = std::min(area.right(), m_tlArea.right());
    if (x1 <= x0) return;
    const Color ink = rgba(0xFFFFFFE6), under = rgba(0x00000066);
    if (points.empty()) {
        const float y = std::round(lineY(opacity, still, area)), thick = m_selected.count(c.id) ? 2.f : 1.f;  // clearer where it is worked on
        m_c->fillRect({x0, y - 1, x1 - x0, thick + 2}, under);
        m_c->fillRect({x0, y, x1 - x0, thick}, ink);
        return;
    }
    // Every pixel across, plus the points themselves so a corner is a corner.
    std::vector<float> xs;
    for (float x = x0; x < x1; x += 1.5f) xs.push_back(x);
    xs.push_back(x1);
    for (const auto& p : points)
        if (const float x = float(timeToX(c.start + p.time)); x > x0 && x < x1) xs.push_back(x);
    std::sort(xs.begin(), xs.end());
    std::vector<Canvas::Point> path;
    for (const float x : xs) {
        const float y = lineY(opacity, curve::valueAt(points, xToTime(x) - c.start, still), area);
        for (std::size_t i = 0; i + 1 < points.size(); ++i)  // a held value ends in a step, not a slope
            if (points[i].kind == curve::Hold && std::fabs(float(timeToX(c.start + points[i + 1].time)) - x) < 0.01f) path.push_back({x, lineY(opacity, points[i].value, area)});
        path.push_back({x, y});
    }
    const float thick = m_selected.count(c.id) ? 2.f : 1.5f;
    m_c->polyline(path, thick + 2, under);
    m_c->polyline(path, thick, ink);
    if (area.w < 16) return;
    for (const auto& p : points) {
        if (p.time < -1e-6 || p.time > c.duration + 1e-6) continue;  // it is there, and comes back when the clip is pulled out
        const float x = float(timeToX(c.start + p.time)), y = lineY(opacity, p.value, area);
        if (x < x0 - 6 || x > x1 + 6) continue;
        const bool on = m_points.clip == c.id && m_points.opacity == opacity &&
                        std::any_of(m_points.times.begin(), m_points.times.end(), [&](double t) { return std::fabs(t - p.time) < 0.25 / std::max(1.0, m_fps); });
        const Color fill = on ? T(C::accent) : rgb(0xC4C4C4);
        const auto mark = [&](float r, Color col) {  // straight: a stone with six sides; bent: a disc; held: a square
            if (p.kind == curve::Linear) m_c->fillPolygon({{x, y - r - 1.5f}, {x + r, y - r / 2 - 0.5f}, {x + r, y + r / 2 + 0.5f}, {x, y + r + 1.5f}, {x - r, y + r / 2 + 0.5f}, {x - r, y - r / 2 - 0.5f}}, col);
            else m_c->fillRoundRect({x - r, y - r, 2 * r, 2 * r}, p.kind == curve::Hold ? 0 : r, col);
        };
        mark(5, rgba(0x000000CC));
        mark(4, fill);
    }
}

// ---------------------------------------------------------------- fades
Rect Editor::fadeHandle(const ClipView& c, bool out) const {
    const Rect a = lineArea(c);
    const float reach = float((out ? c.fadeOut : c.fadeIn) * m_pxPerSec), x = out ? a.right() - std::max(reach + (reach > 0 ? 6.f : 0.f), 9.f) : a.x + std::max(reach + (reach > 0 ? 6.f : 0.f), 9.f);  // just past the box
    return {x - 4.5f, a.y + 2, 9, 9};
}

std::optional<Editor::FadeHit> Editor::fadeAt(const Mouse& m) const {
    if (m_tool != "select" || m_exporting || (m.mods & (ModAlt | ModShift))) return std::nullopt;
    const ClipView* c = clipAt(m.x, m.y, m_tlTracks);
    if (!c || m_tracks[c->track].locked || m_tracks[c->track].h < S::trackHeight || lineArea(*c).w < 28) return std::nullopt;
    if (!shows(m_tracks[c->track].video ? "Show Video Fade Handles" : "Show Audio Fade Handles")) return std::nullopt;
    if (const auto line = lineAt(m); line && line->point >= 0) return std::nullopt;  // a point under the corner is the one that is held
    for (const bool out : {false, true}) {
        if (m_tracks[c->track].video && (endTaken(*c, out))) continue;
        const Rect r = fadeHandle(*c, out);
        if (m.x >= r.x - 2 && m.x < r.right() + 2 && m.y >= r.y - 2 && m.y < r.bottom() + 2) return FadeHit{c, out};
    }
    return std::nullopt;
}

void Editor::pressFade(const Mouse& m, const FadeHit& hit) {
    const ClipView c = *hit.clip;
    const bool out = hit.out;
    if (m_tracks[c.track].video && (out ? c.fadeOut : c.fadeIn) <= 0) return pressEnd(m, hit, false);  // a picture gets a transition
    if (!m_selected.count(c.id)) {
        m_selected = {c.id};
        refresh();
    }
    m_fadeNow = out ? c.fadeOut : c.fadeIn;
    startDrag(
        [this, c, out, x0 = m.x, was = m_fadeNow](const Mouse& mm) {
            if (std::fabs(mm.x - x0) < 2 && m_fadeNow == was) return;
            const double frame = 1 / std::max(1.0, m_fps), room = std::max(0.0, c.duration - (out ? c.fadeIn : c.fadeOut));
            const double v = std::clamp(std::round((was + double(out ? x0 - mm.x : mm.x - x0) / m_pxPerSec) / frame) * frame, 0.0, room);
            if (v == m_fadeNow) return;
            m_fadeNow = v;
            if (qd_clip_set_fades(m_project, m_seq, c.id, out ? -1 : v, out ? v : -1) == 1) edited();
        },
        [this](const Mouse&) { m_fadeNow = -1; }, Cursor::SizeWE);
}

// A fade is an item on the clip's end: a see-through box as long as the fade, its name, and a ramp that rises as the clip
// comes up and falls as it goes. The handle is beside it when the clip is pointed at.
void Editor::paintFades(const ClipView& c, const Rect& a) {
    if (a.w < 6) return;
    const auto box = [&](bool out, float w) { paintEndBox({out ? a.right() - w : a.x, a.y, w, a.h - 1}, out, "Fade", false, false); };
    if (c.fadeIn > 0) box(false, std::min(a.w, float(c.fadeIn * m_pxPerSec)));
    if (c.fadeOut > 0) box(true, std::min(a.w, float(c.fadeOut * m_pxPerSec)));
    if (a.w < 28 || m_tool != "select" || m_tracks[c.track].locked || !shows(m_tracks[c.track].video ? "Show Video Fade Handles" : "Show Audio Fade Handles")) return;
    const bool over = m_mouseIn && m_mouse.x >= a.x && m_mouse.x < a.right() && m_mouse.y >= a.y - 14 && m_mouse.y < a.bottom() && !m_drag;
    for (const bool out : {false, true}) {
        if (!over && !m_selected.count(c.id) && m_fadeNow < 0 && (out ? c.fadeOut : c.fadeIn) <= 0) continue;
        if (m_fadeNow >= 0 && !m_selected.count(c.id)) continue;
        if (m_tracks[c.track].video && endTaken(c, out)) continue;
        const Rect h = fadeHandle(c, out);
        m_c->fillRoundRect(h, 2, rgba(0x3A3A3AE6));
        m_c->strokeRoundRect(h, 2, 1, rgb(0xC8C8C8));
        m_c->fillPolygon(out ? std::vector<Canvas::Point>{{h.x + 2, h.y + 2}, {h.right() - 2, h.bottom() - 2}, {h.x + 2, h.bottom() - 2}} : std::vector<Canvas::Point>{{h.right() - 2, h.y + 2}, {h.right() - 2, h.bottom() - 2}, {h.x + 2, h.bottom() - 2}}, rgb(0xDCDCDC));
    }
}

}  // namespace fd
