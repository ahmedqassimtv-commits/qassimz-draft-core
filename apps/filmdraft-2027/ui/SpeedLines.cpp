// FilmDraft Pro 2027 - the speed line of a clip (Time Remapping): pulled up and down it makes a stretch of the clip faster or
// slower, Ctrl-click puts a keyframe on it, and half a keyframe pulled aside makes a ramp of it. The frames a stretch plays stay
// the same, so the clip gets longer or shorter. How that is worked out is in SpeedRamp.h.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "Editor.h"
#include "SpeedRamp.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using speed::Ramp;
std::string timecode(double seconds, double fps);  // Panels.cpp

namespace {
constexpr float kStrip = 13;  // where the keyframes stand, over the line
float speedY(double v, const Rect& area) { return area.y + kStrip + 2 + float((1 - speed::heightOf(v)) * double(std::max(1.f, area.h - kStrip - 6))); }
double speedAtY(float y, const Rect& area) { return speed::speedOf(1 - double(y - area.y - kStrip - 2) / double(std::max(1.f, area.h - kStrip - 6))); }
std::string percent(double v) {
    char s[32];
    std::snprintf(s, sizeof s, "%.10g %%", std::round(v * 10000) / 100);
    return s;
}
}  // namespace

Ramp Editor::rampOf(const ClipView& c) const { return Ramp::of(c.speedKeys, c.reverse ? -c.speed : c.speed, c.duration); }

bool Editor::canRamp(const ClipView& c) const {
    return c.track < m_tracks.size() && m_tracks[c.track].video && (c.kind == "media" || c.kind == "nested" || c.kind == "linked") && !c.reverse && !c.adjusts;
}

bool Editor::hasSpeedLine(const ClipView& c) const {
    if (!canRamp(c) || m_tracks[c.track].h < S::trackHeight) return false;
    if (m_keyLines.count(c.id)) return false;
    const auto said = m_speedShown.find(c.id);
    return said == m_speedShown.end() ? c.remapped : said->second;
}

bool Editor::setRamp(qd_id clip, const Ramp& r) {
    std::vector<double> at, speeds, bend;
    std::vector<int> ramp;
    for (const speed::Key& k : r.keys()) at.push_back(k.at), speeds.push_back(k.speed * 100), ramp.push_back(k.ramp), bend.push_back(k.bend);
    if (qd_clip_set_speed_keys(m_project, m_seq, clip, at.data(), speeds.data(), ramp.data(), bend.data(), int(at.size()), std::max(r.length(), 1 / std::max(1.0, m_fps)), 0) == 1) return true;
    say(qd_last_error());
    return false;
}

std::optional<Editor::SpeedHit> Editor::speedAt(const Mouse& m) const {
    if ((m_tool != "select" && m_tool != "pen") || m_exporting) return std::nullopt;
    const ClipView* c = clipAt(m.x, m.y, m_tlTracks);
    if (!c || m_tracks[c->track].locked || !hasSpeedLine(*c)) return std::nullopt;
    SpeedHit hit{c, lineArea(*c)};
    const Ramp r = rampOf(*c);
    const auto xOf = [&](double t) { return float(timeToX(c->start + t)); };
    if (m.y >= hit.area.y && m.y < hit.area.y + kStrip) {
        float best = 9;
        for (std::size_t j = 0; j < r.joints.size(); ++j) {
            const float x0 = xOf(r.jointAt(j)), x1 = xOf(r.jointAt(j) + r.joints[j].length);
            const float left = std::fabs(m.x - (x0 - 3)), right = std::fabs(m.x - (x1 + 3));
            if (std::min(left, right) < best) best = std::min(left, right), hit.joint = int(j), hit.half = right <= left ? 1 : -1;
            if (hit.joint < 0 && m.x > x0 && m.x < x1) hit.joint = int(j), hit.half = 0;  // between them: both
        }
        if (hit.joint >= 0) return hit;
    }
    const float reach = pointer::edgeReach(hit.area.w);
    if (m_tool == "select" && (m.x < hit.area.x + reach || m.x > hit.area.right() - reach)) return std::nullopt;
    const double t = xToTime(m.x) - c->start;
    if (std::fabs(speedY(r.speedAt(t), hit.area) - m.y) < 5) {
        hit.part = int(r.partAt(t));
        return hit;
    }
    return std::nullopt;
}

void Editor::pressSpeed(const Mouse& m, const SpeedHit& hit) {
    const qd_id clip = hit.clip->id;
    const double start = hit.clip->start;
    const Rect area = hit.area;
    const Ramp from = rampOf(*hit.clip);
    if (!m_selected.count(clip)) {
        m_selected = {clip};
        refresh();
    }
    m_points = {};
    if (hit.joint < 0 && (m_tool == "pen" || (m.mods & ModCtrl))) {
        Ramp now = from;
        const int j = now.add(onFrame(xToTime(m.x)) - start);
        if (j >= 0 && setRamp(clip, now)) m_speedKey = {clip, j}, edited();
        return;
    }
    if (hit.joint >= 0) {
        m_speedKey = {clip, hit.joint};
        m_host.invalidate();
        const std::size_t j = std::size_t(hit.joint);
        const bool holds = m.mods & ModAlt, both = hit.half == 0 || (m.mods & ModShift);
        startDrag([this, clip, start, from, j, holds, both, half = hit.half, x0 = m.x](const Mouse& mm) {
            if (std::fabs(mm.x - x0) < 2) return;
            Ramp now = from;
            const double by = onFrame(xToTime(mm.x)) - onFrame(xToTime(x0));
            const double end = from.jointAt(j) + (half > 0 ? from.joints[j].length : 0);
            if (holds) {
                if (by <= 0) return;
                now.hold(j, by);
            } else if (both) now.slide(j, by);
            else now.pull(j, half > 0, end + by);
            if (!setRamp(clip, now)) return;
            m_speedNow = SpeedNow{holds ? 0 : now.speedAt(end + by), start + end + by};
            if (const auto c = std::ranges::find(m_clips, clip, &ClipView::id); c != m_clips.end() && j < now.joints.size() && now.joints[j].length > 0) {
                const auto played = [&now](double to) {  // of the file since the clip began
                    double sum = 0;
                    constexpr int kSteps = 400;
                    for (int i = 0; i < kSteps; ++i) sum += now.speedAt(to * (i + 0.5) / kSteps) * to / kSteps;
                    return sum;
                };
                const double at = now.jointAt(j);
                m_rampSeen = RampSeen{*c, c->sourceIn + played(at), c->sourceIn + played(at + now.joints[j].length)};
            }
            edited();
        }, [this](const Mouse&) { m_speedNow.reset(), m_rampSeen.reset(); }, Cursor::SizeWE);
        return;
    }
    m_speedKey = {};
    const std::size_t part = std::size_t(hit.part);
    if (from.parts[part].speed <= 0) return say(shownText("This part stands still"));
    m_speedNow = SpeedNow{from.parts[part].speed, -1};
    startDrag([this, clip, area, from, part, off = speedY(from.parts[part].speed, area) - m.y, y0 = m.y, last = m.y, at = m.y](const Mouse& mm) mutable {
        at += (mm.y - last) * (mm.mods & ModCtrl ? 0.2f : 1.f);
        last = mm.y;
        const double v = speedAtY(at + off, area);
        if (std::fabs(at - y0) < 1 || (m_speedNow && m_speedNow->speed == v)) return;
        Ramp now = from;
        now.setSpeed(part, v);
        if (!setRamp(clip, now)) return;
        m_speedNow = SpeedNow{v, -1};
        edited();
    }, [this](const Mouse&) { m_speedNow.reset(); }, Cursor::SizeNS);
}

bool Editor::deleteSpeedKey() {
    const auto [clip, joint] = m_speedKey;
    m_speedKey = {};
    const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
    if (!clip || c == m_clips.end() || m_exporting) return false;
    Ramp r = rampOf(*c);
    if (joint < 0 || std::size_t(joint) >= r.joints.size()) return false;
    r.remove(std::size_t(joint));
    if (setRamp(clip, r)) edited();
    return true;
}

void Editor::speedMenu(const SpeedHit& hit, float x, float y) {
    const ClipView c = *hit.clip;
    Ramp r = rampOf(c);
    std::vector<MenuItem> items;
    const auto row = [&](const char* label, const char* cmd, bool on = false) {
        MenuItem it;
        it.label = label, it.command = cmd, it.checked = on;
        items.push_back(it);
    };
    const std::size_t j = std::size_t(std::max(0, hit.joint));
    const double here = std::clamp(onFrame(xToTime(x)) - c.start, 0.0, c.duration);
    if (hit.joint >= 0) {
        if (r.joints[j].length > 0) row("Straight Ramp", "straight", r.joints[j].bend <= 0), row("Smooth Ramp", "smooth", r.joints[j].bend > 0);
        row("Delete Speed Keyframe", "delete");
    } else {
        row("Add Speed Keyframe", "add");
        for (const char* v : {"25 %", "50 %", "100 %", "200 %", "400 %"}) row(v, v, std::fabs(std::atof(v) / 100 - r.parts[std::size_t(hit.part)].speed) < 1e-6);
    }
    MenuItem line;
    line.separator = true;
    items.push_back(line);
    row("Remove Time Remapping", "none");
    row("Hide Speed Line", "hide");
    const std::string pick = menu(items, x, y);
    if (pick.empty()) return;
    if (pick == "hide") {
        m_speedShown[c.id] = false;
        return m_host.invalidate();
    }
    if (pick == "none") return removeRamp(c.id);
    if (pick == "straight" || pick == "smooth") r.joints[j].bend = pick == "smooth" ? 1 : 0;
    else if (pick == "delete") r.remove(j);
    else if (pick == "add") {
        if (r.add(here) < 0) return;
    } else r.setSpeed(std::size_t(hit.part), std::atof(pick.c_str()) / 100);
    if (setRamp(c.id, r)) edited();
}

// Back to one speed, as it was recorded: the frames it played, as long as they take.
void Editor::removeRamp(qd_id clip) {
    const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
    if (c == m_clips.end() || !c->remapped) return;
    const Ramp r = rampOf(*c);
    double frames = 0;
    for (std::size_t i = 0; i < r.parts.size(); ++i) frames += r.parts[i].speed * r.parts[i].length + (i < r.joints.size() ? r.mean(i) * r.joints[i].length : 0);
    m_speedKey = {};
    m_speedShown.erase(clip);
    if (qd_clip_set_speed_keys(m_project, m_seq, clip, nullptr, nullptr, nullptr, nullptr, 0, frames > 0 ? frames : c->duration, 0) != 1) return say(qd_last_error());
    edited();
}

void Editor::paintSpeed(const ClipView& c, const Rect& area) {
    const float x0 = std::max(area.x, m_tlArea.x), x1 = std::min(area.right(), m_tlArea.right());
    if (x1 <= x0) return;
    const Ramp r = rampOf(c);
    const auto xOf = [&](double t) { return float(timeToX(c.start + t)); };
    const Color ink = rgba(0xFFFFFFE6), under = rgba(0x00000066);
    // The strip the keyframes stand in, and the ramps as lighter stretches under the line.
    m_c->fillRect({x0, area.y, x1 - x0, kStrip}, rgba(0x00000059));
    for (std::size_t j = 0; j < r.joints.size(); ++j)
        if (r.joints[j].length > 0) {
            const float a = std::clamp(xOf(r.jointAt(j)), x0, x1), b = std::clamp(xOf(r.jointAt(j) + r.joints[j].length), x0, x1);
            m_c->fillRect({a, area.y, b - a, area.h}, rgba(0xFFFFFF1F));
        }
    const float plain = std::round(speedY(1, area));
    for (float x = x0; x < x1; x += 7) m_c->fillRect({x, plain, std::min(3.f, x1 - x), 1}, rgba(0xFFFFFF59));  // as recorded
    std::vector<Canvas::Point> path;
    double before = r.speedAt(xToTime(x0) - c.start);
    path.push_back({x0, speedY(before, area)});
    for (float x = x0; x < x1; x += 1.5f) {
        const double v = r.speedAt(xToTime(x) - c.start);
        if (std::fabs(speedY(v, area) - speedY(before, area)) > 3) path.push_back({x, speedY(before, area)});  // a step, not a slope
        path.push_back({x, speedY(v, area)});
        before = v;
    }
    path.push_back({x1, speedY(before, area)});
    m_c->polyline(path, (m_selected.count(c.id) ? 2.f : 1.5f) + 2, under);
    m_c->polyline(path, m_selected.count(c.id) ? 2.f : 1.5f, ink);
    for (std::size_t j = 0; j < r.joints.size(); ++j) {
        const float a = xOf(r.jointAt(j)), b = xOf(r.jointAt(j) + r.joints[j].length), y = area.y + 2, h = kStrip - 4;
        if (b < x0 - 8 || a > x1 + 8) continue;
        const bool on = m_speedKey.clip == c.id && m_speedKey.joint == int(j);
        const Color fill = on ? T(C::accent) : rgb(0xD6D6D6);
        m_c->fillPolygon({{a - 6, y + 2}, {a - 1, y}, {a - 1, y + h}, {a - 6, y + h - 2}}, fill);
        m_c->fillPolygon({{b + 6, y + 2}, {b + 1, y}, {b + 1, y + h}, {b + 6, y + h - 2}}, fill);
        if (b > a + 3) m_c->fillRect({a, y + h / 2 - 0.5f, b - a, 1}, fill);
    }
    // How fast each stretch is, where there is room to say it.
    for (std::size_t i = 0; i < r.parts.size(); ++i) {
        const float a = std::max(xOf(r.startOf(i)), x0), b = std::min(xOf(r.startOf(i) + r.parts[i].length), x1), y = speedY(r.parts[i].speed, area);
        const std::string s = percent(r.parts[i].speed);
        const float w = measure(s, 10, 600, true) + 8;
        if (b - a < w + 18 || area.h < 34) continue;
        const Rect tag{(a + b - w) / 2, y - 17 < area.y + kStrip ? y + 4 : y - 17, w, 13};
        m_c->fillRoundRect(tag, 3, rgba(0x000000A6));
        text(s, {tag.x, tag.y + 0.5f, tag.w, 12}, 10, rgb(0xF2F2F2), 600, 1, true);
    }
}

std::string Editor::speedSaid() const {
    if (!m_speedNow) return "";
    return percent(m_speedNow->speed) + (m_speedNow->time >= 0 ? "   " + timecode(m_speedNow->time, m_fps) : "");
}

// Effect Controls: the same curve across the clip's own timeline, with a handle on each ramp that makes it gentler.
void Editor::paintSpeedGraph(const Rect& r, qd_id clip, const std::function<float(double)>& xOf) {
    const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
    if (c == m_clips.end() || r.w < 40) return;
    const Ramp ramp = rampOf(*c);
    const auto yOf = [&](double v) { return r.y + 6 + float((1 - speed::heightOf(v)) * double(r.h - 12)); };
    m_c->pushClip(r);
    for (const double v : {0.1, 1.0, 10.0}) m_c->fillRect({r.x, std::round(yOf(v)), r.w, 1}, T(C::barBorder));
    std::vector<Canvas::Point> path;
    const float x0 = std::max(r.x, xOf(0)), x1 = std::min(r.right(), xOf(c->duration));
    if (x1 <= x0) return m_c->popClip();
    const double per = c->duration / std::max(1.0, double(xOf(c->duration) - xOf(0)));
    double before = ramp.speedAt(double(x0 - xOf(0)) * per);
    for (float x = x0; x <= x1; x += 1.5f) {
        const double v = ramp.speedAt(double(x - xOf(0)) * per);
        if (std::fabs(yOf(v) - yOf(before)) > 3) path.push_back({x, yOf(before)});
        path.push_back({x, yOf(v)});
        before = v;
    }
    m_c->polyline(path, 1.5f, T(C::accent));
    for (std::size_t j = 0; j < ramp.joints.size(); ++j) {
        if (ramp.joints[j].length <= 0) continue;
        const float a = xOf(ramp.jointAt(j)), b = xOf(ramp.jointAt(j) + ramp.joints[j].length), y0 = yOf(ramp.parts[j].speed), y1 = yOf(ramp.parts[j + 1].speed);
        const float mid = (a + b) / 2, half = std::max(12.f, (b - a) / 2), hx = mid - half * float(ramp.joints[j].bend), y = (y0 + y1) / 2;
        const Color blue = rgb(0x5AA9FF);
        m_c->polyline({{mid - half * float(ramp.joints[j].bend), y0}, {mid, y}}, 1, blue);
        m_c->polyline({{mid + half * float(ramp.joints[j].bend), y1}, {mid, y}}, 1, blue);
        const Rect knob{hx - 4, y0 - 4, 8, 8};
        m_c->fillRoundRect(knob, 4, blue);
        hit({knob.x - 4, knob.y - 4, 16, 16}, "ec:speed:bend:" + std::to_string(j), Cursor::SizeWE).down = [this, clip, ramp, j, half](const Mouse& m) {
            startDrag([this, clip, ramp, j, half, x = m.x](const Mouse& mm) {
                Ramp now = ramp;
                now.joints[j].bend = std::clamp(ramp.joints[j].bend + double((x - mm.x) / half), 0.0, 1.0);
                if (setRamp(clip, now)) edited();
            }, nullptr, Cursor::SizeWE);
        };
    }
    m_c->popClip();
}

}  // namespace fd
