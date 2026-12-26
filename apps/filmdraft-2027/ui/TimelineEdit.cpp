// FilmDraft Pro 2027 - editing on the timeline by hand. One rule (apps/shared/EditPointer.h) decides from the place, the
// tool and the modifiers what a press would do; the pointer shows it, the press starts it, the clips are drawn where the
// hand is taking them while it is made, and the engine makes the edit when the button is released.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "../../shared/Waveform.h"
#include "Editor.h"
#include "Style.h"

namespace fd {
std::string timecode(double seconds, double fps);
using namespace draftui;
using E = pointer::Edit;

namespace {
bool same(double a, double b) { return std::fabs(a - b) < 1e-6; }
bool startEdge(E e) { return e == E::TrimIn || e == E::RippleIn || e == E::StretchIn || e == E::RemixIn; }
}  // namespace

// ---------------------------------------------------------------- the view
void Editor::viewTo(double pxPerSec, double scroll) {
    m_view.go({1 / std::clamp(pxPerSec, 0.5, 4000.0), std::max(0.0, scroll)}, timeline::Travel::Clock::now());
    if (m_tlArea.w <= 0 || reducedMotion()) stepView();
    m_host.invalidateMoving();
}

void Editor::zoomAbout(double pxPerSec, double at) {
    pxPerSec = std::clamp(pxPerSec, 0.5, 4000.0);
    const double x = (at - scrollGoal()) * zoomGoal();
    viewTo(pxPerSec, at - x / pxPerSec);
}

// What a zoom from the keyboard keeps still: the playhead when it can be seen, the middle of the view when it cannot.
double Editor::zoomAnchor() const {
    const double width = double(m_tlArea.w) / zoomGoal(), from = scrollGoal();
    return m_position >= from && m_position <= from + width ? m_position : from + width / 2;
}

void Editor::stepView() {
    if (!m_view.on()) return;
    const timeline::View v = m_view.step({1 / m_pxPerSec, m_scrollSec}, timeline::Travel::Clock::now(), m_tlArea.w, m_tlArea.w <= 0 || reducedMotion());
    m_pxPerSec = 1 / v.perPixel;
    m_scrollSec = v.scroll;
}

// A drag held at the edge of the view brings more of the timeline in, for as long as it is held there.
bool Editor::edgeScroll(double seconds) {
    const bool carryingTimeline = m_carried == Carried::Media || m_carried == Carried::Sequence ||
                                  m_carried == Carried::SourceBoth || m_carried == Carried::SourceVideo || m_carried == Carried::SourceAudio;
    if (!m_drag || !m_tlArea.w || !((m_gesture.on && m_gesture.moved) || m_scrubbing || carryingTimeline)) return false;
    if (!here("timeline")) return false;
    if (carryingTimeline && (m_mouse.y < m_tlArea.y || m_mouse.y > m_tlArea.bottom() || m_mouse.x < m_tlArea.x || m_mouse.x > m_tlArea.right())) return false;
    const double by = timeline::edgeSpeed(m_mouse.x, m_tlArea.x, m_tlArea.right()) * seconds / m_pxPerSec;
    const double to = std::max(0.0, m_scrollSec + by);
    if (to == m_scrollSec) return false;
    m_view.stop();
    m_scrollSec = to;
    if (m_drag->move) m_drag->move(mouseIn(m_drag->mirrored));
    return true;
}

const Editor::ClipView* Editor::clipAt(float x, float y, const Rect& tracks) const {
    for (const auto& c : m_clips) {
        if (c.track >= m_tracks.size()) continue;  // a clip whose track outlived it cannot be under the pointer
        const TrackView& t = m_tracks[c.track];
        if (onTrack(t, y) && x >= float(timeToX(c.start)) && x < float(timeToX(c.start + c.duration))) return &c;
    }
    return nullptr;
}

// What is linked to a clip: while linked selection is on it is picked up, and drawn moving, with it.
std::vector<qd_id> Editor::partnersOf(const ClipView& c) const {
    std::vector<qd_id> out;
    if (!m_linked || !c.link) return out;
    for (const auto& o : m_clips)
        if (o.id != c.id && o.link == c.link) out.push_back(o.id);
    return out;
}

// Where the blade cuts for a pointer at x: on an edge, a marker or the playhead when it is near one, always on a frame.
double Editor::cutTime(float x) const {
    double at = xToTime(x), s = 0;
    if (m_snap && qd_snap(m_project, m_seq, at, 6 / m_pxPerSec, m_position, 0, &s) == 1) at = s;
    return onFrame(at);
}

E Editor::editAt(const Mouse& m) const {
    pointer::Place p;
    p.x = m.x;
    if (const ClipView* c = clipAt(m.x, m.y, m_tlTracks)) {
        p.overClip = !m_tracks[c->track].locked && !m_exporting;
        p.clipLeft = float(timeToX(c->start));
        p.clipRight = float(timeToX(c->start + c->duration));
        for (const auto& o : m_clips) {
            if (o.track != c->track || o.id == c->id) continue;
            p.touchesLeft = p.touchesLeft || same(o.start + o.duration, c->start);
            p.touchesRight = p.touchesRight || same(o.start, c->start + c->duration);
        }
    }
    unsigned mods = 0;
    if (m.mods & ModShift) mods |= pointer::Shift;
    if (m.mods & ModCtrl) mods |= pointer::Ctrl;
    if (m.mods & ModAlt) mods |= pointer::Alt;
    const ClipView* under = m_tool == "remix" ? clipAt(m.x, m.y, m_tlTracks) : nullptr;
    const E edit = pointer::pointerAt(under && !canRemix(*under) ? std::string("select") : m_tool, mods, p);
    // Preferences > Trim: the selection tool ripples and rolls by itself, and Ctrl gives the plain trim.
    const bool edge = edit == E::TrimIn || edit == E::TrimOut || edit == E::RippleIn || edit == E::RippleOut || edit == E::Roll;
    if (edge && m_tool == "select" && prefBool("Trim", "Allow selection tool to choose Roll and Ripple trims without modifier key", false))
        return pointer::pointerAt(m_tool, mods ^ unsigned(pointer::Ctrl), p);
    return edit;
}

void Editor::timelineDown(const Mouse& m, const Rect& tracks, bool dbl) {
    m_focus = "timeline";
    m_sourceActive = false;
    if (const auto mix = transitionUnder(m)) {
        pressTransition(m, *mix, dbl);
        return;
    }
    m_pickedTransition = {};
    const E edit = editAt(m);
    const ClipView* under = clipAt(m.x, m.y, tracks);
    if (edit == E::Pan) {
        m_view.stop();
        const double s0 = m_scrollSec;
        const float x0 = m.x;
        const bool video = m.y < m_audioLanes.y;
        float last = m.y;
        startDrag([this, s0, x0, video, last](const Mouse& mm) mutable {
            m_scrollSec = std::max(0.0, s0 - (mm.x - x0) / m_pxPerSec);
            scrollTracks(video, mm.y - last);
            last = mm.y;
        }, nullptr, Cursor::Move);
        return;
    }
    if (edit == E::Zoom || edit == E::ZoomOut) {  // the time under the pointer stays under it
        zoomAbout(zoomGoal() * (edit == E::Zoom ? 2.0 : 0.5), xToTime(m.x));
        return;
    }
    if (edit == E::SelectForward || edit == E::SelectForwardTrack || edit == E::SelectBack || edit == E::SelectBackTrack) {
        const bool forward = edit == E::SelectForward || edit == E::SelectForwardTrack;
        const bool oneTrack = edit == E::SelectForwardTrack || edit == E::SelectBackTrack;
        const double at = xToTime(m.x);
        std::size_t row = m_tracks.size();
        for (std::size_t i = 0; i < m_tracks.size(); ++i)
            if (onTrack(m_tracks[i], m.y)) row = i;
        m_selected.clear();
        m_gap = {};
        for (const auto& c : m_clips) {
            if (c.track >= m_tracks.size() || m_tracks[c.track].locked || (oneTrack && c.track != row)) continue;
            if (forward ? c.start + c.duration > at : c.start <= at) m_selected.insert(c.id);
        }
        const std::optional<ClipView> held = under && m_selected.count(under->id) ? std::optional<ClipView>(*under) : std::nullopt;
        refresh();
        if (held) beginGesture(m, tracks, *held, E::Move);
        return;
    }
    if (!under) {  // empty track: the gap that is there, or a rectangle that chooses clips
        if (!(m.mods & ModShift)) m_selected.clear();
        m_gap = {};
        qd_id track = 0;
        for (const TrackView& t : m_tracks) {
            const float ry = tracks.y + t.y;
            if (onTrack(t, m.y) && !t.locked) track = t.id;
        }
        if (track) selectGap(track, xToTime(m.x));
        refresh();
        if (m_tool != "select") return;
        const std::set<qd_id> had = m_selected;
        const Rect start{m.x, m.y, 0, 0};
        startDrag([this, start, had, tracks](const Mouse& mm) {
            if (!m_gesture.box && std::hypot(mm.x - start.x, mm.y - start.y) < 4) return;
            const Rect box{std::min(start.x, mm.x), std::min(start.y, mm.y), std::fabs(mm.x - start.x), std::fabs(mm.y - start.y)};
            m_gesture.box = box;
            m_gap = {};
            m_selected = had;
            for (const auto& c : m_clips) {
                if (c.track >= m_tracks.size() || m_tracks[c.track].locked) continue;
                const TrackView& t = m_tracks[c.track];
                const float ry = tracks.y + t.y;
                if (box.y < ry + t.h && box.bottom() > ry && box.x < float(timeToX(c.start + c.duration)) && box.right() > float(timeToX(c.start)))
                    m_selected.insert(c.id);
            }
        },
        [this](const Mouse&) {
            m_gesture = {};
            refresh();
        },
        Cursor::Arrow);
        return;
    }
    if (const auto fade = fadeAt(m)) {
        if (dbl && m_tracks[fade->clip->track].video && (fade->out ? fade->clip->fadeOut : fade->clip->fadeIn) <= 0) {
            pressEnd(m, *fade, true);
        } else if (dbl) {
            if (qd_clip_set_fades(m_project, m_seq, fade->clip->id, fade->out ? -1 : 0, fade->out ? 0 : -1) == 1) edited();
        } else {
            pressFade(m, *fade);
        }
        return;
    }
    if (const auto key = (m.mods & ModAlt) ? std::nullopt : keyLineAt(m)) {
        if (!dbl) pressKeyLine(m, *key);
        return;
    }
    m_chosenKeys.clear();
    if (const auto fast = speedAt(m); fast && (fast->joint >= 0 || !(m.mods & ModAlt))) {
        if (!dbl) pressSpeed(m, *fast);
        return;
    }
    if (const auto line = (m.mods & ModAlt) ? std::nullopt : lineAt(m); line && (line->point >= 0 || m_tool == "pen" || !(m.mods & ModShift))) {
        if (!dbl) pressLine(m, *line);
        return;
    }
    m_points = {};
    m_gap = {};
    const ClipView c = *under;  // a copy: refresh() below rebuilds the list it came from
    if (edit == E::Cut || edit == E::CutAll) {
        const double at = cutTime(m.x);
        bool any = false;
        const std::vector<ClipView> all = m_clips;
        for (const auto& o : all) {
            if ((edit == E::Cut && o.id != c.id) || o.track >= m_tracks.size() || m_tracks[o.track].locked) continue;
            if (at <= o.start + 1e-6 || at >= o.start + o.duration - 1e-6) continue;
            any = qd_clip_split(m_project, m_seq, o.id, at) != 0 || any;
        }
        if (any) edited();
        return;
    }
    const bool onEdge = edit == E::TrimIn || edit == E::TrimOut || edit == E::RippleIn || edit == E::RippleOut || edit == E::Roll;
    if (dbl) {
        if (onEdge) {  // an edit: Trim Edit on it
            const bool in = edit == E::TrimIn || edit == E::RippleIn || (edit == E::Roll && m.x - float(timeToX(c.start)) < float(timeToX(c.start + c.duration)) - m.x);
            seek(in ? c.start : c.start + c.duration);
            if (!m_trim.active) toggleTrimMode();
            return;
        }
        if (c.nested) return openSequence(c.nested);
        int item = -1;  // a clip: its source in the Source monitor, the whole file before a subclip of it
        for (std::size_t i = 0; i < m_media.size(); ++i)
            if (m_media[i].path == c.media && (item < 0 || !m_media[i].sub)) item = int(i);
        openInSource(item);
        return;
    }
    const std::vector<qd_id> with = edit == E::Copy ? std::vector<qd_id>{} : partnersOf(c);
    if (m.mods & ModShift) {
        const bool drop = m_selected.count(c.id) != 0;
        std::vector<qd_id> both = with;
        both.push_back(c.id);
        for (const qd_id id : both) {
            if (drop) m_selected.erase(id);
            else m_selected.insert(id);
        }
    } else if (!m_selected.count(c.id)) {
        m_selected = {c.id};
        m_selected.insert(with.begin(), with.end());
    }
    if (edit != E::Copy) withGroups(m_selected);
    refresh();
    // The track may be gone by now: refresh() rebuilt the lists from the project, so the index is checked again. A clip
    // whose track is gone is treated as locked, which is what it is in effect.
    if (c.track >= m_tracks.size() || m_tracks[c.track].locked || m_exporting) return;
    if (edit != E::None && edit != E::Pen && edit != E::Text) beginGesture(m, tracks, c, edit);
    m_gesture.only = edit == E::Move && !(m.mods & (ModShift | ModCtrl | ModAlt));
}

void Editor::beginGesture(const Mouse& m, const Rect&, const ClipView& c, E edit) {
    m_gesture = {};
    m_view.stop();
    m_gesture.on = true;
    m_gesture.close = edit == E::Move && m_tool == "select" && (m.mods & ModCtrl) != 0;
    m_gesture.edit = edit == E::Copy ? E::Move : edit;
    m_gesture.copy = edit == E::Copy;
    m_gesture.clip = c;
    m_gesture.grab = xToTime(m.x);
    const auto with = partnersOf(c);
    m_gesture.partners.insert(with.begin(), with.end());
    if (m_gesture.edit == E::Move) {
        m_gesture.clips = m_selected;
        m_gesture.clips.insert(c.id);
    }
    if (edit == E::Roll) m_gesture.copy = false;
    // which side of the clip a roll is on: the cut nearer the pointer
    if (edit == E::Roll && float(timeToX(c.start + c.duration)) - m.x < m.x - float(timeToX(c.start)))
        for (const auto& o : m_clips)
            if (o.track == c.track && same(o.start, c.start + c.duration)) m_gesture.clip = o;  // always held by its left edge
    startDrag([this](const Mouse& mm) { moveGesture(mm); }, [this](const Mouse&) { endGesture(); }, Cursor::SizeWE);
}

// `by` > 0: the hand goes down. Picture tracks scroll up from the line, sound tracks down from it.
void Editor::scrollTracks(bool video, float by) {
    if (video) m_videoScroll = std::clamp(m_videoScroll + by, 0.f, m_trackScrollMax);
    else m_audioScroll = std::clamp(m_audioScroll - by, 0.f, m_audioScrollMax);
}

void Editor::clipHits(std::size_t from, const Rect& to) {
    for (std::size_t i = from; i < m_nextHits.size(); ++i) {
        Rect& r = m_nextHits[i].r;
        const float x0 = std::max(r.x, to.x), y0 = std::max(r.y, to.y), x1 = std::min(r.right(), to.right()), y1 = std::min(r.bottom(), to.bottom());
        r = {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
    }
}

// How far this edit can go: to one frame of length, to the end of the material, and - when nothing moves out of the
// way - to the next clip.
double Editor::gestureLimit(double d) const {
    const ClipView& c = m_gesture.clip;
    const double frame = 1.0 / std::max(1.0, m_fps), speed = std::max(1e-6, std::fabs(c.speed));
    double material = -1;
    if (c.kind != "generator")
        for (const auto& md : m_media)
            if (md.path == c.media && !md.still && md.duration > 0 && (!md.sub || material < 0)) material = md.sub ? md.in + md.duration : md.duration;
    double least = 0;
    if (c.keepOut > 0) least = c.keepIn, material = material > 0 ? std::min(material, c.keepOut) : c.keepOut;  // Restrict Trims to Subclip
    double before = 0, after = -1;  // the neighbours' edges
    for (const auto& o : m_clips) {
        if (o.track != c.track || o.id == c.id) continue;
        if (o.start + o.duration <= c.start + 1e-6) before = std::max(before, o.start + o.duration);
        else if (o.start >= c.start + c.duration - 1e-6 && (after < 0 || o.start < after)) after = o.start;
    }
    switch (m_gesture.edit) {
    case E::Move: {
        double first = c.start;
        for (const auto& o : m_clips)
            if (m_gesture.clips.count(o.id)) first = std::min(first, o.start);
        return std::max(d, -first);
    }
    case E::TrimIn: d = std::max(d, before - c.start); [[fallthrough]];
    case E::RippleIn:
        if (material > 0 && !c.reverse && !c.remapped) d = std::max(d, (least - c.sourceIn) / speed);
        return std::min(d, c.duration - frame);
    case E::TrimOut: if (after >= 0) d = std::min(d, after - c.start - c.duration); [[fallthrough]];
    case E::RippleOut:
        if (material > 0 && !c.reverse && !c.remapped) d = std::min(d, (material - c.sourceIn) / speed - c.duration);
        return std::max(d, frame - c.duration);
    case E::StretchIn: case E::RemixIn: return std::clamp(d, before - c.start, c.duration - frame);
    case E::StretchOut: case E::RemixOut:
        if (after >= 0) d = std::min(d, after - c.start - c.duration);
        return std::max(d, frame - c.duration);
    default: return d;
    }
}

void Editor::moveGesture(const Mouse& m) {
    Gesture& g = m_gesture;
    const ClipView& c = g.clip;
    double d = xToTime(m.x) - g.grab;
    if (!g.moved && std::fabs(d) * m_pxPerSec < 3 && g.trackShift == 0 && (g.edit != E::Move || clipAt(m.x, m.y, m_tlTracks))) {
        // a press that slips by a pixel or two is a click
        const TrackView& t = m_tracks[std::min(c.track, m_tracks.size() - 1)];
        const float ry = m_tlTracks.y + t.y;
        if (onTrack(t, m.y)) return;
    }
    g.moved = true;
    if (g.edit == E::Move) {
        const bool ctrl = (m.mods & ModCtrl) != 0, alt = (m.mods & ModAlt) != 0;
        g.copy = alt && !ctrl;
        g.insert = ctrl;
        g.swap = ctrl && alt;
    }
    m_snapLine.reset();
    if (m_snap && g.edit != E::Slip) {
        const double tol = 8 / m_pxPerSec;
        double s = 0;
        const bool in = startEdge(g.edit) || g.edit == E::Roll;
        const double a = c.start + d, b = c.start + c.duration + d;
        const bool whole = g.edit == E::Move || g.edit == E::Slide;
        // Nothing that is moving holds what is moving, or a take would be caught by the place its own sound still has.
        std::vector<qd_id> ours{c.id};
        if (g.edit == E::Move) ours.assign(g.clips.begin(), g.clips.end());
        ours.insert(ours.end(), g.partners.begin(), g.partners.end());
        double best = d, off = tol * 2;
        for (const auto& [at, edge] : {std::pair{a, whole || in}, std::pair{b, whole || !in}})  // the nearer end wins
            if (edge && qd_snap_moving(m_project, m_seq, at, tol, m_position, ours.data(), int(ours.size()), &s) == 1 && std::fabs(s - at) < off)
                off = std::fabs(s - at), best = d + s - at, m_snapLine = s;
        d = best;
    }
    if (const double held = gestureLimit(d); held != d) {
        d = held;
        m_snapLine.reset();
    }
    g.delta = onFrame(d);
    if (g.edit == E::Move) {  // up and down: the tracks of the clip's own kind, or a new track past the outermost one
        g.trackShift = 0;
        g.newTrack = 0;
        bool matched = false;
        float topVideoY = 1e9f, bottomAudioY = -1e9f;
        for (std::size_t i = 0; i < m_tracks.size() && c.track < m_tracks.size(); ++i) {
            const TrackView& t = m_tracks[i];
            const float ry = m_tlTracks.y + t.y;
            if (t.video) topVideoY = std::min(topVideoY, ry);
            else bottomAudioY = std::max(bottomAudioY, ry + t.h);
            if (onTrack(t, m.y) && t.video == m_tracks[c.track].video && !t.locked) {
                g.trackShift = int(i) - int(c.track);
                matched = true;
            }
        }
        if (!matched && c.track < m_tracks.size()) {
            const bool isVid = m_tracks[c.track].video;
            if (isVid && topVideoY < 1e8f && m.y >= m_tlArea.y - 18.f && m.y < topVideoY)
                g.newTrack = 1;
            else if (!isVid && m.y >= m_audioLanes.y && m.y < m_audioLanes.bottom() && bottomAudioY > -1e8f && m.y >= bottomAudioY)
                g.newTrack = -1;
        }
    }
}

// A clip that is carried stays where it is until it is let go, and its shadow goes with the hand: what is being changed
// and what it will be are both on screen.
Editor::Placed Editor::targetOf(const ClipView& c) const {
    const Gesture& g = m_gesture;
    Placed p{std::max(0.0, c.start + g.delta), c.duration, c.track};
    const int to = int(c.track) + g.trackShift;
    if (g.trackShift && to >= 0 && to < int(m_tracks.size()) && g.clip.track < m_tracks.size() &&
        m_tracks[std::size_t(to)].video == m_tracks[c.track].video && m_tracks[c.track].video == m_tracks[g.clip.track].video)
        p.track = std::size_t(to);
    return p;
}

Editor::Placed Editor::placed(const ClipView& c) const {
    Placed p{c.start, c.duration, c.track};
    const Gesture& g = m_gesture;
    if (!g.on || !g.moved) return p;
    const bool held = c.id == g.clip.id || g.partners.count(c.id) != 0;
    const double d = g.delta;
    // the held clip's track, and the tracks its partners are on
    bool ours = c.track == g.clip.track;
    for (const auto& o : m_clips)
        if (g.partners.count(o.id) && o.track == c.track) ours = true;
    switch (g.edit) {
    case E::TrimIn: case E::StretchIn: case E::RemixIn: if (held) { p.start += d; p.duration -= d; } break;
    case E::TrimOut: case E::StretchOut: case E::RemixOut: if (held) p.duration += d; break;
    case E::RippleIn:
        if (held) p.duration -= d;
        else if (ours && c.start > g.clip.start) p.start -= d;
        break;
    case E::RippleOut:
        if (held) p.duration += d;
        else if (ours && c.start > g.clip.start) p.start += d;
        break;
    case E::Roll:
        if (held) { p.start += d; p.duration -= d; }
        else if (ours && same(c.start + c.duration, g.clip.start)) p.duration += d;
        break;
    case E::Slide:
        if (held) p.start += d;
        else if (ours && same(c.start + c.duration, g.clip.start)) p.duration += d;
        else if (ours && same(c.start, g.clip.start + g.clip.duration)) { p.start += d; p.duration -= d; }
        break;
    default: break;
    }
    p.duration = std::max(p.duration, 0.0);
    return p;
}

void Editor::endGesture() {
    const Gesture g = m_gesture;
    m_gesture = {};
    m_snapLine.reset();
    if (!g.moved && g.only) {  // one of several was pressed and let go where it was: now it is the one that is selected
        std::set<qd_id> one{g.partners.begin(), g.partners.end()};
        one.insert(g.clip.id);
        withGroups(one);
        if (one != m_selected) {
            m_selected = std::move(one);
            refresh();
        }
        return;
    }
    if (!g.moved || (std::fabs(g.delta) < 1e-9 && g.trackShift == 0 && g.newTrack == 0)) return;
    const qd_id id = g.clip.id;
    const double d = g.delta;
    int ok = 1;
    const char* what = "Trim";
    switch (g.edit) {
    case E::Move: {
        what = g.insert ? "Insert" : g.copy ? "Copy" : "Move";
        Step step(*this);
        qd_id createdTrack = 0;
        if (g.newTrack != 0) createdTrack = addTrack(m_seq, g.newTrack > 0);
        std::vector<qd_id> ids, tracks;
        std::vector<double> starts;
        for (const auto& c : m_clips) {
            if (!g.clips.count(c.id) || c.track >= m_tracks.size() || m_tracks[c.track].locked) continue;
            qd_id targetTrack = 0;
            if (createdTrack && g.clip.track < m_tracks.size() && m_tracks[c.track].video == m_tracks[g.clip.track].video) {
                targetTrack = createdTrack;
            } else {
                const int to = int(c.track) + g.trackShift;
                const bool shift = g.trackShift && to >= 0 && to < int(m_tracks.size()) && m_tracks[std::size_t(to)].video == m_tracks[c.track].video &&
                                   g.clip.track < m_tracks.size() && m_tracks[c.track].video == m_tracks[g.clip.track].video;
                if (shift) targetTrack = m_tracks[std::size_t(to)].id;
            }
            ids.push_back(c.id);
            tracks.push_back(targetTrack);
            starts.push_back(std::max(0.0, c.start + d));
        }
        if (ids.empty()) return;
        std::vector<qd_id> now(m_clips.size() + ids.size());
        const int n = qd_clips_place_how(m_project, m_seq, ids.data(), starts.data(), tracks.data(), int(ids.size()),
                                         (g.copy ? 1 : 0) | (g.insert ? 2 : 0) | (g.close && !g.copy ? 4 : 0) | (g.swap ? 8 : 0), now.data(), int(now.size()));
        ok = n > 0;
        if (n > 0) m_selected = {now.begin(), now.begin() + n};
        break;
    }
    case E::TrimIn: ok = qd_clip_trim(m_project, m_seq, id, g.clip.start + d, g.clip.duration - d); break;
    case E::TrimOut: ok = qd_clip_trim(m_project, m_seq, id, g.clip.start, g.clip.duration + d); break;
    case E::RippleIn: what = "Ripple"; ok = qd_clip_ripple_trim(m_project, m_seq, id, 0, d); break;
    case E::RippleOut: what = "Ripple"; ok = qd_clip_ripple_trim(m_project, m_seq, id, 1, d); break;
    case E::Roll: what = "Roll"; ok = qd_clip_roll(m_project, m_seq, id, 0, d); break;
    case E::Slide: what = "Slide"; ok = qd_clip_slide(m_project, m_seq, id, d); break;
    case E::Slip: what = "Slip"; ok = qd_clip_slip(m_project, m_seq, id, -d); break;
    case E::RemixIn: case E::RemixOut: {
        const qd::Json was = clipJson(id).at("remix");
        const bool back = g.edit == E::RemixIn;
        remixClip(id, g.clip.duration + (back ? -d : d), was.at("segments").asNumber(0.5), was.at("variations").asNumber(0.5), back ? g.clip.start + d : -1);
        return;
    }
    case E::StretchIn: case E::StretchOut: {
        what = "Speed";
        const double length = g.clip.duration + (g.edit == E::StretchOut ? d : -d);
        const double percent = std::fabs(g.clip.speed) * 100 * g.clip.duration / std::max(1e-6, length);
        ok = qd_clip_set_speed(m_project, m_seq, id, percent, g.clip.reverse ? 1 : 0, 1, 0);
        if (ok == 1 && g.edit == E::StretchIn) ok = qd_clip_move(m_project, m_seq, id, g.clip.start + d, 0);
        break;
    }
    default: return;
    }
    if (ok != 1) m_host.ask(what, qd_last_error(), 1);
    edited();
    const bool trimmed = ok == 1 && g.edit != E::Move && g.edit != E::Slip && g.edit != E::Slide && g.edit != E::StretchIn && g.edit != E::StretchOut;
    if (trimmed && prefBool("Trim", "Play around edit after trim", false)) {
        const bool in = g.edit == E::TrimIn || g.edit == E::RippleIn || g.edit == E::Roll;
        seek(in ? g.clip.start + (g.edit == E::RippleIn ? 0 : d) : g.clip.start + g.clip.duration + d);
        command("Play Around");
    }
}

// A picture and the sound that came with it that no longer stand as they did: each says by how much. Those that are
// linked always do; others that only share their file when Preferences > Timeline asks for it.
void Editor::markSync() {
    m_outOfSync.clear();
    const bool loose = prefBool("Timeline", "Display out of sync indicators for unlinked clips", false);
    const auto zero = [](const ClipView& c) { return c.start - c.sourceIn / (std::fabs(c.speed) > 1e-9 ? std::fabs(c.speed) : 1.0); };
    std::unordered_map<std::string_view, std::vector<const ClipView*>> pictures;
    const auto plain = [this](const ClipView& c) { return !c.media.empty() && !c.reverse && !c.remapped && c.track < m_tracks.size(); };
    for (const ClipView& c : m_clips)
        if (plain(c) && m_tracks[c.track].video && (c.link || loose)) pictures[c.media].push_back(&c);
    if (pictures.empty()) return;
    for (const ClipView& s : m_clips) {
        if (!plain(s) || m_tracks[s.track].video) continue;
        const auto same = pictures.find(s.media);
        if (same == pictures.end()) continue;
        const ClipView* with = nullptr;
        for (const ClipView* v : same->second) {
            if (std::fabs(v->speed - s.speed) > 1e-9) continue;
            if (s.link && v->link == s.link) { with = v; break; }
            const double both = std::min(v->start + v->duration, s.start + s.duration) - std::max(v->start, s.start);
            if (loose && !s.link && !v->link && !with && both > 0.5 * std::min(v->duration, s.duration)) with = v;
        }
        if (!with) continue;
        const double late = zero(s) - zero(*with);
        if (std::fabs(late) < 0.5 / std::max(1.0, m_fps)) continue;
        m_outOfSync[s.id] = late;
        m_outOfSync[with->id] = -late;
    }
}

void Editor::bringIntoSync(qd_id clip, bool slip) {
    const auto it = m_outOfSync.find(clip);
    const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
    if (it == m_outOfSync.end() || c == m_clips.end()) return;
    const double late = it->second;
    qd_set_linked_selection(m_project, 0);  // the other one stays where it is
    // Moved, it lies where it belongs; slipped, it stays there and shows what belongs there.
    const int ok = slip ? qd_clip_slip(m_project, m_seq, clip, late) : qd_clip_move(m_project, m_seq, clip, c->start - late, 0);
    qd_set_linked_selection(m_project, m_linked);
    if (ok != 1) m_host.ask(slip ? "Slip into Sync" : "Move into Sync", qd_last_error(), 1);
    edited();
}

Editor::Covered Editor::coveredBy(const std::vector<Covered::Part>& places, const std::set<qd_id>& moving) const {
    Covered out;
    const double seenFrom = m_scrollSec, seenTo = m_scrollSec + double(m_tlArea.w) / m_pxPerSec;
    for (const auto& c : m_clips) {
        if (moving.count(c.id) || c.track >= m_tracks.size()) continue;
        bool hit = false;
        for (const auto& p : places) {
            const double from = std::max(p.from, c.start), to = std::min(p.to, c.start + c.duration);
            if (p.track != c.track || to - from < 0.5 / std::max(1.0, m_fps)) continue;
            out.parts.push_back({c.track, from, to});
            hit = true;
        }
        if (!hit) continue;
        ++out.clips;
        const TrackView& t = m_tracks[c.track];
        const float y = m_tlTracks.y + t.y;
        const auto& last = out.parts.back();
        if (last.to <= seenFrom || last.from >= seenTo || y + t.h <= lanesOf(t).y || y >= lanesOf(t).bottom()) ++out.unseen;
    }
    return out;
}

void Editor::paintCovered(const Covered& c, const Rect& tracks) {
    for (const auto& p : c.parts) {
        const TrackView& t = m_tracks[p.track];
        const float x0 = float(timeToX(p.from)), x1 = float(timeToX(p.to));
        m_c->fillRoundRect({x0, tracks.y + t.y + 1, std::max(2.f, x1 - x0), t.h - 2}, 2, rgba(0xFF6B5773));
    }
}

std::string Editor::coveredText(const Covered& c) const {
    if (!c.clips) return {};
    std::string s = shownText("Covers clips:") + " " + std::to_string(c.clips);
    if (c.unseen) s += " · " + shownText("out of sight:") + " " + std::to_string(c.unseen);
    return s;
}

// What is drawn over the clips while an edit is made: the copies being carried, the choosing rectangle, and how far the
// edit has gone, beside the pointer.
void Editor::paintTimelineGesture(const Rect& tracks) {
    const Gesture& g = m_gesture;
    if (g.box) {
        const Color a = T(C::accent);
        m_c->fillRect(*g.box, Color{(a.rgba & 0xFFFFFF00u) | 0x26u});
        m_c->strokeRect(*g.box, 1, a);
    }
    // What the drop would push: a line where it goes in, and an arrow on every track that makes room.
    const auto makesRoom = [&](double at, const std::set<std::size_t>* only) {
        const float x = float(timeToX(at));
        const Color a = T(C::accent);
        m_c->fillRect({x - 1, tracks.y, 2, tracks.h}, a);
        for (std::size_t i = 0; i < m_tracks.size(); ++i) {
            if (m_tracks[i].locked || (only && !only->count(i))) continue;
            const float cy = tracks.y + m_tracks[i].y + m_tracks[i].h / 2;
            m_c->fillPolygon({{x + 1, cy - 6}, {x + 9, cy}, {x + 1, cy + 6}}, a);
        }
    };
    // Beside the pointer: how far the edit has gone, and under it what the drop would cover - with the clips that are out
    // of sight counted apart, because those are the ones an editor loses without noticing.
    const auto note = [&](const Covered& c, float under) {
        m_covered = {c.clips, c.unseen};
        const std::string s = coveredText(c);
        if (s.empty()) return;
        paintCovered(c, tracks);
        const float w = measure(s, 11, 600) + 16;
        Rect tip{m_mouse.x + 14, m_mouse.y + 18 + under, w, 20};
        tip.x = std::min(tip.x, m_tlArea.right() - w - 4);
        tip.y = std::min(tip.y, tracks.bottom() - 24 + under);
        m_c->fillRoundRect(tip, 4, c.unseen ? rgb(0xB3402F) : rgba(0x101010E6));
        text(s, tip, 11, rgb(0xFFFFFF), 600, 1);
    };
    m_covered = {0, 0};
    if (m_snapLine) {  // where it caught: a line through every track, with a point at each end
        const float x = float(timeToX(*m_snapLine));
        const Color ink = T(C::textStrong);
        m_c->fillRect({x - 0.5f, tracks.y, 1, tracks.h}, ink);
        m_c->fillPolygon({{x - 5, tracks.y}, {x + 5, tracks.y}, {x, tracks.y + 6}}, ink);
        m_c->fillPolygon({{x - 5, tracks.bottom()}, {x + 5, tracks.bottom()}, {x, tracks.bottom() - 6}}, ink);
    }
    // The blade shows its cut before it is made: a line through what it would cut, on the frame it would cut, caught by
    // the same edges and playhead the press is.
    if (!m_drag && m_hover == "tl:clips" && !m_exporting) {
        const E e = editAt(m_mouse);
        if (const ClipView* under = e == E::Cut || e == E::CutAll ? clipAt(m_mouse.x, m_mouse.y, tracks) : nullptr) {
            const double at = cutTime(m_mouse.x);
            const float x = std::round(float(timeToX(at)));
            for (const auto& c : m_clips) {
                if ((e == E::Cut && c.id != under->id) || c.track >= m_tracks.size() || m_tracks[c.track].locked) continue;
                if (at <= c.start + 1e-6 || at >= c.start + c.duration - 1e-6) continue;
                const TrackView& t = m_tracks[c.track];
                m_c->fillRect({x - 1, tracks.y + t.y, 3, t.h}, rgba(0x000000A6));
                m_c->fillRect({x, tracks.y + t.y, 1, t.h}, rgb(0xFFFFFF));
            }
        }
    }
    const bool carrySourceNow = m_carried == Carried::SourceBoth || m_carried == Carried::SourceVideo || m_carried == Carried::SourceAudio;
    if (m_carried == Carried::Media || m_carried == Carried::Sequence || carrySourceNow) {
        const auto line = m_snapLine;
        const int srcMode = m_carried == Carried::SourceVideo ? 1 : m_carried == Carried::SourceAudio ? 2 : 0;
        const auto d = m_carried == Carried::Sequence ? sequenceDrop(m_mouse)
                     : carrySourceNow ? sourceDrop(srcMode, m_mouse)
                     : mediaDrop(m_selectedMedia, m_mouse);
        if (d) {
            const Color a = T(C::accent);
            const auto drawGhost = [&](double from, double len, qd_id vid, qd_id aud, int newTrk) {
                const float x0 = float(timeToX(from)), x1 = float(timeToX(from + len));
                for (const TrackView& t : m_tracks) {
                    if ((newTrk > 0 && t.video) || (newTrk < 0 && !t.video)) continue;
                    if (t.id != vid && t.id != aud) continue;
                    const Rect r{x0, tracks.y + t.y + 1, std::max(2.f, x1 - x0), t.h - 2};
                    m_c->fillRoundRect(r, 2, Color{(a.rgba & 0xFFFFFF00u) | 0x40u});
                    m_c->strokeRoundRect(r, 2, 1.5f, a);
                }
                if (newTrk != 0) {
                    const float gh = std::min(30.f, S::trackHeight);
                    const float gy = newTrk > 0 ? m_videoLanes.y + 2 : std::max(m_audioLanes.y + 2, m_audioLanes.bottom() - gh - 2);
                    const Rect r{x0, gy, std::max(24.f, x1 - x0), gh - 2};
                    m_c->fillRoundRect(r, 2, Color{(a.rgba & 0xFFFFFF00u) | 0x33u});
                    m_c->strokeRoundRect(r, 2, 1.5f, a);
                    text(newTrk > 0 ? "+ New Video Track" : "+ New Audio Track", {r.x + 6, r.y + (r.h - 12) / 2, std::max(0.f, r.w - 12), 12}, 10, C::white, 600);
                }
            };
            std::vector<Covered::Part> places;
            if (m_carried == Carried::Media) {
                std::vector<int> items = pickedMedia();
                if (items.empty() && m_selectedMedia >= 0) items.push_back(m_selectedMedia);
                const double stillLen = std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str()));
                double at = d->at;
                for (int idx : items) {
                    if (idx < 0 || idx >= int(m_media.size())) continue;
                    const MediaView& md = m_media[std::size_t(idx)];
                    const double len = md.duration > 0 ? md.duration : stillLen;
                    const qd_id vid = md.hasVideo ? d->video : 0, aud = md.hasAudio ? d->audio : 0;
                    drawGhost(at, len, vid, aud, d->newTrack);
                    for (std::size_t i = 0; i < m_tracks.size(); ++i)
                        if (d->newTrack == 0 && (m_tracks[i].id == vid || m_tracks[i].id == aud)) places.push_back({i, at, at + len});
                    at += len;
                }
            } else {
                drawGhost(d->at, d->length, d->video, d->audio, d->newTrack);
                for (std::size_t i = 0; i < m_tracks.size(); ++i)
                    if (d->newTrack == 0 && (m_tracks[i].id == d->video || m_tracks[i].id == d->audio)) places.push_back({i, d->at, d->at + d->length});
            }
            if (m_mouse.mods & ModCtrl) makesRoom(d->at, nullptr);
            else note(coveredBy(places, {}), 0);
        }
        m_snapLine = line;
        return;
    }
    if (m_transitionNow) {
        const std::string s = shownText("Duration") + "  " + timecode(*m_transitionNow, m_fps);
        const float w = measure(s, 11, 600) + 14;
        const Rect tip{m_mouse.x + 12, m_mouse.y - 26, w, 20};
        m_c->fillRoundRect(tip, 4, rgba(0x000000D9));
        text(s, {tip.x, tip.y + 3, w, 14}, 11, rgb(0xF2F2F2), 600, 1, true);
    }
    if (m_fadeNow >= 0) {
        const std::string s = shownText("Fade") + "  " + timecode(m_fadeNow, m_fps);
        Rect tip{m_mouse.x + 14, m_mouse.y - 28, measure(s, 11, 600, true) + 16, 20};
        tip.x = std::min(tip.x, m_tlArea.right() - tip.w - 4);
        m_c->fillRoundRect(tip, 4, rgba(0x101010E6));
        text(s, tip, 11, rgb(0xF2F2F2), 600, 1, true);
    }
    if (!m_keyLineNow.empty()) {
        Rect tip{m_mouse.x + 14, m_mouse.y - 28, measure(m_keyLineNow, 11, 600, true) + 16, 20};
        tip.x = std::min(tip.x, m_tlArea.right() - tip.w - 4);
        m_c->fillRoundRect(tip, 4, rgba(0x101010E6));
        ownText(m_keyLineNow, tip, 11, rgb(0xF2F2F2), 600, 1, true);
    }
    if (m_speedNow) {
        const std::string s = speedSaid();
        Rect tip{m_mouse.x + 14, m_mouse.y - 28, measure(s, 11, 600, true) + 16, 20};
        tip.x = std::min(tip.x, m_tlArea.right() - tip.w - 4);
        m_c->fillRoundRect(tip, 4, rgba(0x101010E6));
        text(s, tip, 11, rgb(0xF2F2F2), 600, 1, true);
    }
    if (m_lineNow) {
        char n[48];
        if (m_lineNow->opacity) std::snprintf(n, sizeof n, "%.1f %%", m_lineNow->value * 100);
        else if (m_lineNow->value <= -60) std::snprintf(n, sizeof n, "-\xE2\x88\x9E dB");
        else std::snprintf(n, sizeof n, "%+.1f dB", m_lineNow->value);
        const std::string s = m_lineNow->time >= 0 ? std::string(n) + "   " + timecode(m_lineNow->time, m_fps) : std::string(n);
        Rect tip{m_mouse.x + 14, m_mouse.y - 28, measure(s, 11, 600, true) + 16, 20};
        tip.x = std::min(tip.x, m_tlArea.right() - tip.w - 4);
        m_c->fillRoundRect(tip, 4, rgba(0x101010E6));
        text(s, tip, 11, rgb(0xF2F2F2), 600, 1, true);
    }
    if (!g.on || !g.moved) return;
    if (g.edit == E::Move && g.newTrack != 0) {
        const Color a = T(C::accent);
        const float gh = std::min(30.f, S::trackHeight);
        const float gy = g.newTrack > 0 ? m_videoLanes.y + 2 : std::max(m_audioLanes.y + 2, m_audioLanes.bottom() - gh - 2);
        const float x0 = float(timeToX(std::max(0.0, g.clip.start + g.delta)));
        const float x1 = float(timeToX(std::max(0.0, g.clip.start + g.delta) + g.clip.duration));
        const Rect r{x0, gy, std::max(24.f, x1 - x0), gh - 2};
        m_c->fillRoundRect(r, 2, Color{(a.rgba & 0xFFFFFF00u) | 0x38u});
        m_c->strokeRoundRect(r, 2, 1.5f, a);
        text(g.newTrack > 0 ? "+ New Video Track" : "+ New Audio Track", {r.x + 6, r.y + (r.h - 12) / 2, std::max(0.f, r.w - 12), 12}, 10, C::white, 600);
    }
    if (g.insert && g.edit == E::Move) {
        double first = g.clip.start;
        std::set<std::size_t> onto;
        for (const auto& c : m_clips)
            if (g.clips.count(c.id)) {
                first = std::min(first, c.start);
                onto.insert(targetOf(c).track);
            }
        makesRoom(first + g.delta, g.swap ? &onto : nullptr);
    }
    if (g.edit == E::Move && !g.insert && g.newTrack == 0) {
        std::vector<Covered::Part> places;
        std::set<qd_id> moving = g.copy ? std::set<qd_id>{} : g.clips;
        for (const auto& c : m_clips) {
            if (!g.clips.count(c.id)) continue;
            const Placed p = targetOf(c);
            places.push_back({p.track, p.start, p.start + p.duration});
        }
        note(coveredBy(places, moving), -24);
    }
    const long long frames = std::llround(g.delta * m_fps);
    const int f = std::max(1, int(std::lround(m_fps)));
    const long long n = std::llabs(frames);
    char tc[48];
    std::snprintf(tc, sizeof tc, "%s%02lld:%02lld:%02lld:%02lld", frames < 0 ? "-" : "+", n / (3600LL * f), n / (60LL * f) % 60, n / f % 60, n % f);
    const float tw = measure(tc, 11, 600, true) + 14;
    Rect tip{m_mouse.x + 14, m_mouse.y + 18, tw, 20};
    tip.x = std::min(tip.x, m_tlArea.right() - tw - 4);
    tip.y = std::min(tip.y, tracks.bottom() - 24);
    m_c->fillRoundRect(tip, 4, rgba(0x101010E6));
    text(tc, tip, 11, rgb(0xF2F2F2), 600, 1, true);
}

// A clip's pictures, from the file and from the clip's own times: its first frame, its first and last, or one after the
// other along it. They stand under the name, at the picture's own shape.
void Editor::paintPictures(const ClipView& c, const Rect& area) {
    if (c.media.empty() || area.h < 12 || area.w < 3 || !shows("Show Video Thumbnails")) return;
    if (!m_stills) m_stills.reset(qd_stills_new(96));
    if (!m_stills) return;
    const float left = std::max(area.x, m_tlArea.x), right = std::min(area.right(), m_tlArea.right());
    if (right <= left) return;
    const double speed = std::fabs(c.speed) < 1e-9 ? 1 : std::fabs(c.speed), frame = 1 / std::max(1.0, m_fps);
    const auto source = [&](double t) { return c.sourceIn + std::max(0.0, c.reverse ? c.duration - t - frame : t) * speed; };
    // The size is a step of eight, so a track being pulled taller does not ask for a new size at every pixel.
    const int high = int(std::ceil(area.h * m_c->scale().factor() / 8)) * 8;
    float wide = area.h * 16 / 9;
    bool waiting = false;
    m_c->pushClip(area);
    const auto draw = [&](int, double t, double within, float x, bool fromRight) {
        const std::uint8_t* px = nullptr;
        int w = 0, h = 0;
        const double st = source(t);
        const int got = qd_stills_get(m_stills.get(), c.media.c_str(), st, within, high, &px, &w, &h);
        waiting = waiting || got == 0 || got == 2;
        if (got <= 0 || !px || w < 1 || h < 1) return;
        wide = area.h * float(w) / float(h);
        // One picture for each place in the file, however many clips show it.
        const std::string slot = "still:" + c.media + ":" + std::to_string(std::llround(st * 1000)) + ":" + std::to_string(high);
        m_c->drawImage(px, w, h, w * 4, {fromRight ? x - wide : x, area.y, wide, area.h}, slot, std::uint64_t(got) * 1000003u + std::uint64_t(w) * 4099u + std::uint64_t(h));
    };
    draw(0, 0, 0, area.x, false);
    const bool along = shows("Thumbnails Along the Clip", false) && !c.remapped;
    const double last = std::max(0.0, c.duration - frame);
    if (along) {
        // Times fall on a grid that halves as the view goes closer, so a zoom keeps half of what it has.
        const double span = wide / m_pxPerSec, step = std::exp2(std::floor(std::log2(std::max(span, frame))));
        for (int i = std::max(1, int(std::floor((left - area.x) / wide))); area.x + float(i) * wide < right; ++i)
            draw(i, std::min(last, std::ceil(i * span / step - 1e-6) * step), span * 2, area.x + float(i) * wide, false);
    } else if (shows("Thumbnails at Both Ends", false) && area.w >= wide * 2 && !c.remapped) {
        draw(-1, last, 0, area.right(), true);
    }
    if (!plays(c)) m_c->fillRect(area, rgba(0x1E1E1E99));  // switched off: as faint as the rest of the clip
    m_c->popClip();
    if (waiting) lookAgain();
}

// A clip's sound, from the file: the waveform is measured in the background, kept on disk, and drawn for exactly the
// pixels on screen, one lane for each channel.
void Editor::paintWaveform(const ClipView& c, const Rect& wave, Color colour) {
    if (c.media.empty() || c.remapped || wave.h < 6) return;
    if (!c.pieces.empty()) {  // each piece of a remix is a part of the file by itself
        const double speed = std::max(1e-6, std::fabs(c.speed)), until = c.sourceIn + c.duration * speed;
        for (std::size_t i = 0; i < c.pieces.size(); ++i) {
            const double a = std::max(c.sourceIn, c.pieces[i].first), z = i + 1 < c.pieces.size() ? std::min(until, c.pieces[i + 1].first) : until;
            if (z <= a) continue;
            ClipView one = c;
            one.pieces.clear();
            one.id = c.id ^ (qd_id(i + 1) << 44);
            one.pictureLate = (c.reverse ? until - z : a - c.sourceIn) / speed;
            one.start += one.pictureLate, one.duration = (z - a) / speed;
            one.sourceIn = c.pieces[i].second + a - c.pieces[i].first;
            paintWaveform(one, {wave.x + float(one.pictureLate * m_pxPerSec), wave.y, float(one.duration * m_pxPerSec), wave.h}, colour);
        }
        return;
    }
    auto& held = m_waves[c.media];
    if (!held) held.reset(qd_waveform_open(c.media.c_str(), (cacheDir() + "/Waveforms").c_str()));
    if (!held) return;
    int channels = 0;
    double ready = 0;
    const int state = qd_waveform_status(held.get(), nullptr, &ready, &channels, nullptr);
    if (state == 0) lookAgain();  // what has been measured so far is drawn, and more comes
    if (state < 0 || channels < 1) return;
    const float k = m_c->scale().factor(), x0 = std::max(wave.x, m_tlArea.x), x1 = std::min(wave.right(), m_tlArea.right());
    const int columns = int(std::floor((x1 - x0) * k)), lanes = std::min(channels, 2);
    const float lane = wave.h / float(lanes);
    const int rows = int(std::floor(lane * k));
    if (columns < 1 || rows < 4) return;
    const double speed = std::fabs(c.speed) < 1e-9 ? 1 : std::fabs(c.speed);
    double from = (x0 - wave.x) / m_pxPerSec * speed, to = (x1 - wave.x) / m_pxPerSec * speed;
    if (c.reverse) {  // the end of the stretch comes first
        const double whole = c.duration * speed;
        const double a = whole - to;
        to = whole - from;
        from = a;
    }
    // Standing on the floor, a few columns past each end are measured too: the drawing looks that far to either side.
    const bool standing = shows("Rectified Audio Waveforms");
    const double file = fileSeconds(c.media);  // the measuring is of the file as it is, not as it is interpreted
    from = (c.sourceIn + from) * file;
    to = (c.sourceIn + to) * file;
    const double each = (to - from) / columns;
    const int reach = standing ? waveform::reachOf(each) : 0, all = columns + 2 * reach;
    from -= reach * each;
    to += reach * each;
    const Color body = T(colour);
    // The drawing is kept until something in it changes: a timeline cut two hundred times had every wave worked out again,
    // and sent to the graphics card again, in every paint.
    std::uint64_t stamp = 1469598103934665603ull;
    const auto mix = [&stamp](std::uint64_t v) { stamp = (stamp ^ v) * 1099511628211ull; };
    for (const std::uint64_t v : {std::uint64_t(std::llround(from * 1e5)), std::uint64_t(std::llround(to * 1e5)), std::uint64_t(columns), std::uint64_t(rows), std::uint64_t(body.rgba),
                                  std::uint64_t(standing), std::uint64_t(shows("Logarithmic Waveform Scaling", false)), std::uint64_t(c.reverse), std::uint64_t(c.channels), std::uint64_t(std::hash<std::string>{}(c.media)),
                                  std::uint64_t(state == 0 ? std::chrono::steady_clock::now().time_since_epoch().count() / 250'000'000 : 0)})
        mix(v);
    // The drawing is as tall as the sound is loud here: the clip's volume and its keyframes are in it.
    const bool dynamic = shows("Dynamic Audio Waveforms");
    if (dynamic) {
        mix(std::uint64_t(std::llround(c.volumeDb * 100)));
        for (const auto& p : c.volumeCurve)
            for (const double v : {p.time, p.value, double(p.kind), double(p.x1), double(p.y1), double(p.x2), double(p.y2)}) mix(std::uint64_t(std::llround(v * 1000)));
        if (!c.volumeCurve.empty()) mix(std::uint64_t(std::llround((x0 - wave.x) * 10)));
    }
    const auto gainAt = [&](int column) {
        const double db = c.volumeCurve.empty() ? c.volumeDb : curve::valueAt(c.volumeCurve, c.pictureLate + (x0 - wave.x + double(column) / k) / m_pxPerSec, c.volumeDb);
        return float(std::pow(10.0, db / 20));
    };
    for (int ch = 0; ch < lanes; ++ch) {
        // Audio Channels: the lane is the side of the file that is heard there.
        const int heard = lanes < 2 ? ch : c.channels == 1 ? 0 : c.channels == 2 ? 1 : c.channels == 3 ? 1 - ch : ch;
        const Rect at{x0, wave.y + float(ch) * lane + (lane - float(rows) / k), float(columns) / k, float(rows) / k};
        const std::string slot = "wave:" + std::to_string(c.id) + ":" + std::to_string(ch);
        if (!m_c->drawKept(at, slot, stamp)) {
        m_waveColumns.assign(std::size_t(all), qd_peak{});
        qd_waveform_columns(held.get(), heard, from, to, all, m_waveColumns.data());
        if (c.reverse) std::reverse(m_waveColumns.begin(), m_waveColumns.end());
        if (dynamic && (c.volumeDb != 0 || !c.volumeCurve.empty())) {
            const float level = gainAt(0);
            for (int i = 0; i < all; ++i) {
                const float gain = c.volumeCurve.empty() ? level : gainAt(i - reach);
                qd_peak& p = m_waveColumns[std::size_t(i)];
                p = {p.low * gain, p.high * gain, p.rms * gain};
            }
        }
        if (standing)
            waveform::drawStanding(m_waveColumns, reach, rows, 1.f, body, shows("Logarithmic Waveform Scaling", false), m_wavePixels);
        else
            waveform::draw(m_waveColumns, rows, 1.f, {body, body, body}, m_wavePixels);
        m_c->drawImage(m_wavePixels.data(), columns, rows, columns * 4, at, slot, stamp);
        }
        if (lane > 22 && c.pictureLate == 0 && wave.w > 40 && shows("Show Audio Channel Labels")) {  // which side it is, at the lane's foot
            const char* side = lanes < 2 ? "Ch. 1" : heard ? "R" : "L";
            const Rect chip{x0 + 2, wave.y + float(ch + 1) * lane - 15, lanes < 2 ? 28.f : 11.f, 13};
            m_c->fillRoundRect(chip, 1, rgba(0x00000080));
            ownText(side, chip, 9.5f, T(rgb(0xFFFFFF)), 600, 1);  // white in both themes, on its dark ground
        }
    }
}

}  // namespace fd
