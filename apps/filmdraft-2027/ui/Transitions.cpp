// Transitions on the timeline: an item on the cut, as long as it lasts, that is chosen, pulled longer or shorter, moved
// over the cut and taken off; where one lands when it is dropped; and its settings in Effect Controls.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
std::string timecode(double seconds, double fps);
using namespace draftui;
using qd::Json;

namespace {
bool soundType(const std::string& type) { return type.rfind("atrans.", 0) == 0; }
}  // namespace

const Editor::ClipView* Editor::touching(const ClipView& c, bool after) const {
    const double close = 0.25 / std::max(1.0, m_fps), at = after ? c.start + c.duration : c.start;
    for (const ClipView& o : m_clips)
        if (o.track == c.track && o.id != c.id && std::fabs((after ? o.start : o.start + o.duration) - at) < close) return &o;
    return nullptr;
}

std::string Editor::transitionName(const std::string& type) {
    static const std::map<std::string, std::string> names = [] {
        std::map<std::string, std::string> out;
        const auto all = Json::parse(qd_bridge_call(nullptr, "{\"id\":1,\"method\":\"effects.list\",\"params\":{}}", "project.read"));
        for (const char* list : {"video", "audio"})
            if (all && all.value().at("result").at(list).isArray())
                for (const Json& e : all.value().at("result").at(list).asArray()) out[e.at("type").asString()] = e.at("name").asString();
        return out;
    }();
    const auto it = names.find(type);
    return it == names.end() ? "Transition" : it->second;
}

void Editor::collectTransitions() {
    m_transitions.clear();
    for (const ClipView& c : m_clips) {
        if (!c.transIn.type.empty()) {
            const ClipView* prev = touching(c, false);
            const double before = prev ? c.transIn.before : 0;
            m_transitions.push_back({c.id, prev ? prev->id : 0, false, c.track, c.transIn.type, transitionName(c.transIn.type), c.start, c.start - before, c.start - before + c.transIn.duration});
        }
        if (const ClipView* next = c.transOut.type.empty() ? nullptr : touching(c, true); !c.transOut.type.empty() && (!next || next->transIn.type.empty())) {
            const double end = c.start + c.duration;
            m_transitions.push_back({c.id, 0, true, c.track, c.transOut.type, transitionName(c.transOut.type), end, end - std::min(c.duration, c.transOut.duration), end});
        }
    }
}

const Editor::TransitionView* Editor::pickedTransition() const {
    if (!m_selected.empty()) return nullptr;
    for (const TransitionView& t : m_transitions)
        if (t.clip == m_pickedTransition.first && t.out == m_pickedTransition.second) return &t;
    return nullptr;
}

Rect Editor::transitionBox(const TransitionView& t) const {
    const TrackView& track = m_tracks[t.track];
    const float x0 = float(timeToX(t.from)), x1 = float(timeToX(t.to)), top = track.h >= S::trackHeight ? 15.f : 1.f;
    return {x0, m_tlTracks.y + track.y + top, std::max(3.f, x1 - x0), std::max(6.f, track.h - top - 1)};
}

void Editor::paintTransitionBox(const Rect& r, const std::string& name, bool picked, bool ghost) {
    m_c->fillRect(r, rgba(ghost ? 0xFFFFFF2E : 0x1A1A1FA6));
    m_c->fillRect(r, rgba(0xFFFFFF1F));
    if (r.w >= 8) {  // what goes falls, what comes rises
        const Color line = rgba(0xFFFFFFB8);
        m_c->polyline({{r.x + 1, r.y + 1}, {r.right() - 1, r.bottom() - 1}}, 1, line);
        m_c->polyline({{r.x + 1, r.bottom() - 1}, {r.right() - 1, r.y + 1}}, 1, line);
    }
    if (r.h >= 24 && r.w >= 64) {
        const float wide = std::min(r.w - 8, measure(shownText(name), 10.5f, 500) + 8);
        const Rect tag{r.x + (r.w - wide) / 2, r.y + r.h / 2 - 7, wide, 14};
        m_c->fillRoundRect(tag, 2, rgba(0x1A1A1FCC));
        text(name, {tag.x + 4, tag.y, tag.w - 8, 14}, 10.5f, rgba(0xFFFFFFF0), 500, 1);
    }
    m_c->strokeRoundRect(r, 1, picked ? 2.f : 1.5f, picked ? rgb(0xFFFFFF) : rgb(0xB4B4BA));
}

void Editor::paintTransitions(bool pictures) {
    for (const TransitionView& t : m_transitions) {
        if (t.track >= m_tracks.size() || m_tracks[t.track].video != pictures) continue;
        const Rect r = transitionBox(t);
        if (r.right() < m_tlArea.x || r.x > m_tlArea.right()) continue;
        const bool held = m_gesture.on && m_gesture.moved && (m_gesture.clips.count(t.clip) || m_gesture.clips.count(t.other));
        if (held) continue;  // the cut it stands on is on the move
        paintTransitionBox(r, t.name, t.clip == m_pickedTransition.first && t.out == m_pickedTransition.second, false);
    }
}

std::optional<Editor::TransitionHit> Editor::transitionUnder(const Mouse& m) const {
    if (m_tool != "select" || m_exporting) return std::nullopt;
    for (const TransitionView& t : m_transitions) {
        if (t.track >= m_tracks.size() || m_tracks[t.track].locked) continue;
        const Rect r = transitionBox(t);
        if (m.y < r.y || m.y >= r.bottom() || m.x < r.x - 2 || m.x > r.right() + 2 || !onTrack(m_tracks[t.track], m.y)) continue;
        const float grip = std::clamp(r.w / 4, 2.f, 6.f);
        return TransitionHit{&t, m.x < r.x + grip ? -1 : m.x > r.right() - grip ? 1 : 0};
    }
    return std::nullopt;
}

bool Editor::setTransition(qd_id clip, bool out, const std::string& type, double duration, double before) {
    if (qd_clip_set_transition_at(m_project, m_seq, clip, out, type.c_str(), duration, before) != 1) return false;
    edited();
    return true;
}

void Editor::pressTransition(const Mouse& m, const TransitionHit& hit, bool dbl) {
    const TransitionView t = *hit.at;
    m_pickedTransition = {t.clip, t.out};
    m_selected.clear();
    m_gap = {};
    refresh();
    if (dbl) {
        showEffectControls();
        return;
    }
    double room = 1e9, left = 1e9;  // how far it may go into the clip that comes, and into the one that goes
    for (const ClipView& c : m_clips) {
        if (c.id == t.clip) (t.out ? left : room) = c.duration;
        if (c.id == t.other) left = c.duration;
    }
    startDrag([this, t, part = hit.part, x0 = m.x, room, left](const Mouse& mm) {
        if (std::fabs(mm.x - x0) < 2 && !m_transitionNow) return;
        const double frame = 1 / std::max(1.0, m_fps), by = std::round(double(mm.x - x0) / m_pxPerSec / frame) * frame;
        double before = t.cut - t.from, after = t.to - t.cut;
        const bool joined = t.other != 0, centred = joined && std::fabs(before - after) < frame * 1.01 && !(mm.mods & ModShift);
        if (t.out) {
            if (part > 0) return;
            before = std::clamp(before - by, frame, left);
        } else if (!joined) {
            if (part < 0) return;
            after = std::clamp(after + by, frame, room);
        } else if (part == 0) {  // the whole of it over the cut
            const double way = std::clamp(by, std::max(-after, before - left), std::min(before, room - after));
            before -= way;
            after += way;
        } else {
            const double more = part < 0 ? -by : by;
            if (centred) {
                before = after = std::clamp(before + more, frame / 2, std::min(left, room));
            } else if (part < 0) {
                before = std::clamp(before + more, after > 0 ? 0.0 : frame, left);
            } else {
                after = std::clamp(after + more, before > 0 ? 0.0 : frame, room);
            }
        }
        const double whole = std::max(frame, std::round((before + after) / frame) * frame);
        if (m_transitionNow && std::fabs(*m_transitionNow - whole) < 1e-9 && part != 0) return;
        m_transitionNow = whole;
        setTransition(t.clip, t.out, t.type, whole, t.out ? 0 : std::min(before, whole));
    },
              [this](const Mouse&) { m_transitionNow.reset(); }, hit.part == 0 ? Cursor::Move : Cursor::SizeWE);
}

bool Editor::removeTransition() {
    const TransitionView* t = pickedTransition();
    if (!t) return false;
    const auto [clip, out] = m_pickedTransition;
    m_pickedTransition = {};
    return setTransition(clip, out, "", 0, 0);
}

// How much of one goes before the cut when nobody said: half, or the side whose file has the pictures for it.
double Editor::beforeCut(const ClipView& prev, const ClipView& next, double duration) const {
    const auto length = [this](const ClipView& c) {
        for (const MediaView& m : m_media)
            if (m.path == c.media) return m.still ? 1e9 : m.duration;
        return 1e9;
    };
    const double after = length(prev) - prev.sourceIn - prev.duration * std::fabs(prev.speed), early = next.media.empty() ? 1e9 : next.sourceIn, need = duration / 2 - 1e-3;
    if (after < need && early >= duration - 1e-3) return duration;  // the clip that goes has nothing after its end
    if (early < need && after >= duration - 1e-3) return 0;         // the one that comes has nothing before its start
    return duration / 2;
}

double Editor::transitionLength(bool sound) const {
    return std::max(1 / std::max(1.0, m_fps), std::atof(prefString("Timeline", sound ? "Audio transition" : "Video transition", "1.00").c_str()));
}

std::optional<Editor::Landing> Editor::transitionLanding(const std::string& type, const Mouse& m) const {
    const ClipView* c = clipAt(m.x, m.y, m_tlTracks);
    if (!c || m_tracks[c->track].locked || m_tracks[c->track].video == soundType(type)) return std::nullopt;
    const double at = xToTime(m.x);
    const bool tail = at > c->start + c->duration / 2;
    const ClipView* side = touching(*c, tail);
    const ClipView* next = tail ? (side ? side : c) : c;
    const ClipView* prev = tail ? c : side;
    double length = transitionLength(soundType(type));
    Landing to{next->id, tail && !side, 0, 0, 0, c->track};
    if (side) {
        length = std::min(length, 2 * std::min(prev->duration, next->duration));
        const float off = m.x - float(timeToX(next->start));  // well to one side of the cut: on that side of it
        const float wide = float(length * m_pxPerSec);
        const double natural = beforeCut(*prev, *next, length);
        to.before = std::fabs(off) < std::max(8.f, wide / 4) ? natural : off < 0 ? length : 0;
        to.before = std::clamp(to.before, std::max(0.0, length - next->duration), std::min(length, prev->duration));
        to.from = next->start - to.before;
    } else {
        length = std::min(length, c->duration);
        to.from = tail ? c->start + c->duration - length : c->start;
    }
    to.length = length;
    return to;
}

void Editor::dropTransition(const std::string& type, const Mouse& m) {
    const auto to = transitionLanding(type, m);
    if (!to) return;
    m_selected.clear();
    m_pickedTransition = {to->clip, to->out};
    if (!setTransition(to->clip, to->out, type, to->length, to->before)) m_host.ask("Effects", std::string("The effect was not applied:\n") + qd_last_error(), 1);
}

// On a clip that was chosen and not a cut that was pointed at: at its start.
int Editor::putTransition(qd_id clip, const std::string& type) {
    for (const ClipView& c : m_clips) {
        if (c.id != clip || c.track >= m_tracks.size()) continue;
        const ClipView* prev = touching(c, false);
        const double length = std::min(transitionLength(soundType(type)), prev ? 2 * std::min(prev->duration, c.duration) : c.duration);
        return qd_clip_set_transition_at(m_project, m_seq, clip, 0, type.c_str(), length, prev ? beforeCut(*prev, c, length) : 0);
    }
    return 0;
}

// Clip > Apply Video/Audio Transition: the default one of that kind at both ends of every chosen clip, one on each cut.
void Editor::applyTransition(bool video) {
    if (!m_project || m_selected.empty()) return;
    const std::string type = video ? "transition.dissolve" : "atrans.constant_power";
    const std::vector<ClipView> all = m_clips;
    bool any = false;
    Step step(*this);
    for (const ClipView& c : all) {
        if (!m_selected.count(c.id) || c.track >= m_tracks.size() || m_tracks[c.track].video != video) continue;
        any = putTransition(c.id, type) == 1 || any;
        if (const ClipView* next = touching(c, true)) {
            if (!m_selected.count(next->id)) any = putTransition(next->id, type) == 1 || any;
        } else {
            any = qd_clip_set_transition_at(m_project, m_seq, c.id, 1, type.c_str(), std::min(transitionLength(!video), c.duration / 2), 0) == 1 || any;
        }
    }
    if (any) edited();
}

void Editor::showEffectControls() {
    for (const Group& g : m_groups)
        if (g.panels[std::size_t(std::clamp(g.active, 0, int(g.panels.size()) - 1))] == "effect_controls") return;  // in front already
    command("Effect Controls");
}

void Editor::transitionMenu(const TransitionHit& hit, float x, float y) {
    const TransitionView t = *hit.at;
    m_pickedTransition = {t.clip, t.out};
    m_selected.clear();
    refresh();
    std::vector<MenuItem> items;
    const auto row = [&](const std::string& label, const std::string& cmd, bool on = false) {
        MenuItem it;
        it.label = label;
        it.command = cmd;
        it.checked = on;
        items.push_back(it);
    };
    const double length = t.to - t.from, before = t.cut - t.from, close = 0.6 / std::max(1.0, m_fps);
    MenuItem line;
    line.separator = true;
    row("Set Transition Duration…", "length");
    if (t.other) {
        items.push_back(line);
        row("Center at Cut", "centre", std::fabs(before - length / 2) < close);
        row("Start at Cut", "start", before < close);
        row("End at Cut", "end", before > length - close);
    }
    items.push_back(line);
    row("Clear", "clear");
    const std::string pick = menu(items, x, y);
    if (pick == "length") showEffectControls();
    else if (pick == "clear") removeTransition();
    else if (!pick.empty()) setTransition(t.clip, t.out, t.type, length, pick == "centre" ? length / 2 : pick == "end" ? length : 0);
}

// Effect Controls while a transition is chosen: its name, how long it is and where it stands; and beside them the two
// clips with the transition between them.
void Editor::paintTransitionControls(const Rect& b, const TransitionView& t) {
    const float split = b.w >= 480 ? std::round(b.x + b.w * 0.5f) : b.right();
    const double length = t.to - t.from, before = t.cut - t.from, frame = 1 / std::max(1.0, m_fps), close = 0.6 * frame;
    float y = b.y + 10;
    icon("effects/fx-transition", {b.x + 12, y + 1, 14, 14}, C::accent);
    text(t.name, {b.x + 32, y, split - b.x - 44, 16}, 13, C::textStrong, 600);
    y += 32;
    const auto label = [&](const char* what) { text(what, {b.x + 14, y - 7, 90, 14}, 12, C::textMuted); };
    label("Duration");
    numberCell("tr:length", b.x + 112, y, length, " s", frame, 60, 0.02, [this, t, before, length, frame](double v) {
        const double whole = std::max(frame, std::round(v / frame) * frame);
        setTransition(t.clip, t.out, t.type, whole, t.out ? 0 : length > 0 ? before * whole / length : 0);
    });
    text(timecode(length, m_fps), {b.x + 190, y - 7, 90, 14}, 11, C::textFaint, 400, 0, true);
    y += 30;
    if (t.other) {
        label("Alignment");
        const char* now = std::fabs(before - length / 2) < close ? "Center at Cut" : before < close ? "Start at Cut" : before > length - close ? "End at Cut" : "Custom Start";
        const Rect r{b.x + 108, y - 11, std::min(150.f, split - b.x - 118), 22};
        m_c->fillRoundRect(r, 4, T(hot("tr:align") ? C::controlRaised : C::control));
        text(now, {r.x + 9, r.y + 4, r.w - 28, 14}, 12, C::text);
        icon("chevron-down", {r.right() - 17, r.y + 7, 9, 9}, C::textMuted);
        hit(r, "tr:align", Cursor::Hand).down = [this, t, length, r](const Mouse&) {
            std::vector<MenuItem> items;
            for (const auto& [name, cmd] : {std::pair{"Center at Cut", "centre"}, std::pair{"Start at Cut", "start"}, std::pair{"End at Cut", "end"}}) {
                MenuItem it;
                it.label = name;
                it.command = cmd;
                items.push_back(it);
            }
            const std::string pick = menu(items, r.x, r.bottom() + 2);
            if (!pick.empty()) setTransition(t.clip, t.out, t.type, length, pick == "centre" ? length / 2 : pick == "end" ? length : 0);
        };
        y += 34;
    }
    const Rect off{b.x + 14, y - 8, 70, 24};
    m_c->fillRoundRect(off, 12, T(hot("tr:clear") ? C::controlRaised : C::control));
    text("Remove", {off.x, off.y + 5, off.w, 14}, 12, C::text, 500, 1);
    hit(off, "tr:clear", Cursor::Hand).down = [this](const Mouse&) { removeTransition(); };
    if (split >= b.right()) return;
    // A over B, and the transition where they meet.
    const Rect side{split + 12, b.y + 12, b.right() - split - 24, 90};
    const double span = std::max(length * 2, 2 * frame), from = t.cut - span / 2;
    const auto xOf = [&](double at) { return std::clamp(side.x + float((at - from) / span) * side.w, side.x, side.right()); };
    std::string goes, comes;
    for (const ClipView& c : m_clips) {
        if (c.id == (t.out ? t.clip : t.other)) goes = c.name;
        if (c.id == t.clip && !t.out) comes = c.name;
    }
    const auto bar = [&](float top, double a, double z, const std::string& name) {
        if (name.empty()) return;
        const Rect r{xOf(a), top, xOf(z) - xOf(a), 24};
        m_c->fillRoundRect(r, 3, kLabels[0].clip);
        ownText(name, {r.x + 6, r.y + 5, r.w - 10, 14}, 11, rgb(0xFFFFFF));
    };
    bar(side.y, from, std::max(t.cut, t.to), goes);
    bar(side.y + 62, std::min(t.cut, t.from), from + span, comes);
    paintTransitionBox({xOf(t.from), side.y + 28, std::max(4.f, xOf(t.to) - xOf(t.from)), 30}, t.name, true, false);
    m_c->fillRect({xOf(t.cut), side.y - 4, 1, 98}, T(C::textStrong));
}

}  // namespace fd
