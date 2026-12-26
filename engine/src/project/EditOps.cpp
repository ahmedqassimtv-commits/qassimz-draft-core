// Draft Core engine (EffectDraft Suite) - Premiere-style editing: linked clips, trim tools, ripple, three-point edits.
//
// Every operation runs inside Editor::edit: it changes the live tracks, then the whole timeline is checked
// (sorted, no overlaps, nothing before 0, no clip past its media). Anything wrong refuses the whole edit and
// restores the tracks, so the tools never leave a half-done timeline. One edit = one undo step.
#include <algorithm>
#include <cmath>
#include <complex>
#include <iterator>
#include <numeric>
#include <map>
#include <optional>
#include <utility>
#include <ranges>
#include <set>

#include "qd/media/Media.h"
#include "qd/project/Project.h"

namespace qd {

namespace {

struct Loc {
    TrackPtr track;
    ClipPtr clip;
};

std::vector<TrackPtr> allTracks(const Sequence& seq) {
    std::vector<TrackPtr> v;
    for (const auto* list : {&seq.videoTracks, &seq.audioTracks})
        for (const auto& t : *list) v.push_back(t);
    return v;
}

// The clip and, with linked selection, every clip linked to it.
std::vector<Loc> membersOf(const Sequence& seq, ObjectId clipId, bool linked) {
    std::vector<Loc> out;
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return out;
    out.push_back({track, clip});
    if (!linked || !clip->linkGroup) return out;
    for (const auto& t : allTracks(seq))
        for (const auto& c : t->clips)
            if (c != clip && c->linkGroup == clip->linkGroup) out.push_back({t, c});
    return out;
}

// Move the in point to timeline time newStart (shorter or longer), keeping what the rest of the clip shows.
Result<void> setIn(Clip& c, Time newStart) {
    const Time l0 = newStart - c.start;
    if (l0 >= c.duration) return makeError("trim leaves no clip");
    if (!c.timeRemap.empty()) {
        if (l0 < Time{}) return makeError("a time-remapped clip cannot be extended");
        c.timeRemap = c.timeRemap.slice(l0, c.duration);
    }
    c.sourceIn = c.sourceInFor(l0, c.duration);
    c.duration = c.end() - newStart;
    c.start = newStart;
    c.shiftKeyframes(Time{} - l0);
    return {};
}

// Move the out point to timeline time newEnd.
Result<void> setOut(Clip& c, Time newEnd) {
    const Time l1 = newEnd - c.start;
    if (l1 <= Time{}) return makeError("trim leaves no clip");
    if (!c.timeRemap.empty()) {
        if (l1 > c.duration) return makeError("a time-remapped clip cannot be extended");
        c.timeRemap = c.timeRemap.slice(Time{}, l1);
    }
    c.sourceIn = c.sourceInFor(Time{}, l1);
    c.duration = l1;
    return {};
}

// Cut c at t: c keeps [start, t), the returned clip (new id, same link group for now) has [t, end).
ClipPtr cutAt(Track& track, const ClipPtr& c, Time t) {
    auto right = c->clone();
    right->linkGroup = c->linkGroup;
    (void)setIn(*right, t);
    right->transitionIn.reset();
    c->transitionOut.reset();
    right->fadeIn = c->fadeOut = Time{};  // a cut is not a fade: each half keeps its own end of them
    (void)setOut(*c, t);
    track.clips.push_back(right);
    return right;
}

// Tracks a ripple at the edited tracks also moves: the edited ones and every sync-locked, unlocked track.
std::set<Track*> rippleTracks(const Sequence& seq, const std::set<Track*>& edited) {
    std::set<Track*> out;
    for (const auto& t : allTracks(seq))
        if (!t->locked && (edited.count(t.get()) || t->syncLocked)) out.insert(t.get());
    return out;
}

// Shift every clip at or after `point` by delta on these tracks. Moving right (insert), a clip that spans the
// point is cut there first, like Premiere. Moving left closes [point + delta, point): on a track that only
// follows for sync (not in `edited`), a clip inside that range would stay behind while the rest moves, so the
// edit is refused rather than pulling the track out of sync. Clips in `skip` (already handled) stay put.
// Cut clips keep their links pairwise.
Result<void> shiftAfter(const std::set<Track*>& tracks, Time point, Time delta, const std::set<const Clip*>& skip = {},
                        const std::set<Track*>& edited = {}) {
    if (delta == Time{}) return {};
    if (delta < Time{}) {
        for (Track* t : tracks) {
            if (edited.count(t)) continue;
            for (const auto& c : t->clips)
                if (!skip.count(c.get()) && c->start < point && c->end() > point + delta)
                    return makeError("a clip on a sync-locked track is in the way (turn its sync lock off or move it)");
        }
    }
    std::map<ObjectId, ObjectId> newGroups;  // links of the right halves of cut clips
    for (Track* t : tracks) {
        std::vector<ClipPtr> spanning;
        for (const auto& c : t->clips)
            if (!skip.count(c.get()) && c->start < point && c->end() > point && delta > Time{}) spanning.push_back(c);
        for (const auto& c : spanning) {
            ClipPtr right = cutAt(*t, c, point);
            if (right->linkGroup) {
                auto [it, fresh] = newGroups.emplace(right->linkGroup, 0);
                if (fresh) it->second = generateId();
                right->linkGroup = it->second;
            }
        }
        for (const auto& c : t->clips)
            if (!skip.count(c.get()) && c->start >= point) c->start = c->start + delta;
        t->sortClips();
    }
    return {};
}

// Cut what lies across `point` on these tracks; the right halves of linked clips stay linked to each other.
void cutAcross(const std::set<Track*>& tracks, Time point) {
    std::map<ObjectId, ObjectId> newGroups;
    for (Track* t : tracks) {
        const auto across = std::ranges::find_if(t->clips, [&](const ClipPtr& c) { return c->start < point && c->end() > point; });
        if (across == t->clips.end()) continue;  // clips of a track never overlap: one at most
        const ClipPtr right = cutAt(*t, ClipPtr(*across), point);
        if (right->linkGroup) {
            auto [it, fresh] = newGroups.emplace(right->linkGroup, 0);
            if (fresh) it->second = generateId();
            right->linkGroup = it->second;
        }
        t->sortClips();
    }
}

// A ripple trim at `point` on the tracks that only follow it: what comes after moves by `delta`, and a clip that lies
// across the trim moves whole (Shift) or is cut and trimmed on the same side by as much (Cut).
Result<void> followTrim(const std::set<Track*>& tracks, Time point, Editor::Edge edge, Time delta, Editor::RippleOverlap how) {
    if (delta == Time{}) return {};
    if (how == Editor::RippleOverlap::Shift) {
        const Time from = std::min(point, point + delta);
        for (Track* t : tracks)
            for (const auto& c : t->clips)
                if (c->start >= point || c->end() > from) c->start = c->start + delta;
        return {};
    }
    if (delta < Time{}) {  // the same stretch that left the trimmed clip leaves these too
        const Time a = edge == Editor::Edge::Out ? point + delta : point, b = a - delta;
        cutAcross(tracks, a);
        cutAcross(tracks, b);
        for (Track* t : tracks) {
            std::erase_if(t->clips, [&](const ClipPtr& c) { return c->start >= a && c->end() <= b; });
            for (const auto& c : t->clips)
                if (c->start >= b) c->start = c->start + delta;
        }
        return {};
    }
    std::set<Track*> crossed;
    for (Track* t : tracks)
        if (std::ranges::any_of(t->clips, [&](const ClipPtr& c) { return c->start < point && c->end() > point; })) crossed.insert(t);
    cutAcross(crossed, point);  // all at once, so a picture's half stays with its sound's
    for (Track* t : tracks) {
        const bool across = crossed.contains(t);
        for (const auto& c : t->clips) {
            if (across && edge == Editor::Edge::Out && c->end() == point) {
                if (auto r = setOut(*c, point + delta); !r) return r;
            } else if (c->start >= point) {
                if (across && edge == Editor::Edge::In && c->start == point) {
                    if (auto r = setIn(*c, point - delta); !r) return r;
                }
                c->start = c->start + delta;
            }
        }
    }
    return {};
}

// The sequence markers under a ripple at `point`: those after it go along, those in a stretch taken out stand at the cut.
void shiftMarkers(Sequence& seq, bool on, Time point, Time delta) {
    if (!on || delta == Time{}) return;
    for (Marker& m : seq.markers) {
        if (m.time >= point) m.time = m.time + delta;
        else if (delta < Time{} && m.time > point + delta) m.time = point + delta;
    }
    std::ranges::stable_sort(seq.markers, {}, &Marker::time);
}

// Remove [a, b) from one track: clips inside go, clips across an edge are trimmed, a clip across both is cut.
void clearRange(Track& t, Time a, Time b) {
    std::vector<ClipPtr> keep;
    std::vector<ClipPtr> add;
    for (const auto& c : t.clips) {
        if (c->end() <= a || c->start >= b) { keep.push_back(c); continue; }
        if (c->start >= a && c->end() <= b) continue;  // inside: removed
        if (c->start < a && c->end() > b) {
            auto right = c->clone();
            right->linkGroup = 0;
            (void)setIn(*right, b);
            right->transitionIn.reset();
            c->transitionOut.reset();
            right->fadeIn = c->fadeOut = Time{};
            (void)setOut(*c, a);
            keep.push_back(c);
            add.push_back(right);
        } else if (c->start < a) {
            (void)setOut(*c, a);
            c->transitionOut.reset();
            c->fadeOut = Time{};
            keep.push_back(c);
        } else {
            (void)setIn(*c, b);
            c->transitionIn.reset();
            c->fadeIn = Time{};
            keep.push_back(c);
        }
    }
    t.clips = std::move(keep);
    for (auto& c : add) t.clips.push_back(c);
    t.sortClips();
}

std::string trackLabel(const Sequence& seq, const Track& t) {
    const auto& list = t.type == TrackType::Video ? seq.videoTracks : seq.audioTracks;
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].get() == &t) return (t.type == TrackType::Video ? "V" : "A") + std::to_string(i + 1);
    return t.name;
}

// The rules every edit must leave intact.
Result<void> checkTimeline(const Sequence& seq, MediaPool& media) {
    for (const auto& t : allTracks(seq)) {
        t->sortClips();
        Time prevEnd{};
        bool first = true;
        for (const auto& c : t->clips) {
            if (c->duration <= Time{}) return makeError("a clip on " + trackLabel(seq, *t) + " would have no length");
            if (c->start < Time{}) return makeError("a clip on " + trackLabel(seq, *t) + " would start before 0");
            if (!first && c->start < prevEnd)
                return makeError("clips would overlap on " + trackLabel(seq, *t));
            prevEnd = c->end();
            first = false;
            if (c->kind != Clip::Kind::Media || !c->timeRemap.empty()) continue;
            if (c->sourceIn < Time(Rational(-1, 1000))) return makeError("not enough media before the in point of " + c->name);
            auto info = media.probe(c->mediaPath);
            if (info && !info.value().isStill && !c->remix && c->sourceIn + c->sourceSpan() > info.value().duration + Rational(1, 1000))
                return makeError("not enough media after the out point of " + c->name);
            if (c->keepOut > Time{} && (c->sourceIn < c->keepIn - Rational(1, 1000) || c->sourceIn + c->sourceSpan() > c->keepOut + Rational(1, 1000)))
                return makeError(c->name + " stays inside its subclip");
        }
    }
    return {};
}

Clip* neighbourBefore(Track& t, const Clip& c) {
    for (auto it = t.clips.rbegin(); it != t.clips.rend(); ++it)
        if ((*it).get() != &c && (*it)->end() == c.start) return it->get();
    return nullptr;
}
Clip* neighbourAfter(Track& t, const Clip& c) {
    for (const auto& o : t.clips)
        if (o.get() != &c && o->start == c.end()) return o.get();
    return nullptr;
}

bool anyLocked(const std::vector<Loc>& m) {
    return std::any_of(m.begin(), m.end(), [](const Loc& l) { return l.track->locked; });
}

} // namespace

// ---------------------------------------------------------------- linked clips

Result<std::vector<ClipPtr>> Editor::addMediaClipLinked(Sequence& seq, ObjectId videoTrack, ObjectId audioTrack,
                                                        const std::string& path, Time start, Time sourceIn,
                                                        std::optional<Time> duration) {
    auto info = m_project->media.probe(path);
    if (!info) return info.error();
    const Time len = duration.value_or(info.value().isStill ? Time(Rational(5)) : info.value().duration - sourceIn);
    return placeSource(seq, EditSource{path, sourceIn, sourceIn + len}, start, videoTrack, audioTrack, false);
}

Result<void> Editor::linkClips(Sequence& seq, const std::vector<ObjectId>& ids) {
    if (ids.size() < 2) return makeError("link needs two clips or more");
    for (ObjectId id : ids)
        if (!seq.findClip(id).second) return makeError("clip not found");
    const ObjectId group = generateId();
    return edit(seq, "Link", [&seq, ids, group]() -> Result<void> {
        for (ObjectId id : ids) seq.findClip(id).second->linkGroup = group;
        return {};
    });
}

Result<void> Editor::unlinkClips(Sequence& seq, const std::vector<ObjectId>& ids) {
    return edit(seq, "Unlink", [&seq, ids]() -> Result<void> {
        std::set<ObjectId> groups;
        for (ObjectId id : ids)
            if (auto c = seq.findClip(id).second; c && c->linkGroup) groups.insert(c->linkGroup);
        for (const auto& t : allTracks(seq))
            for (const auto& c : t->clips)
                if (groups.count(c->linkGroup)) c->linkGroup = 0;
        return {};
    });
}

Result<void> Editor::moveLinked(Sequence& seq, ObjectId clipId, Time newStart, ObjectId newTrackId) {
    auto members = membersOf(seq, clipId, true);
    if (members.empty()) return makeError("clip not found");
    if (anyLocked(members)) return makeError("track is locked");
    TrackPtr dest = newTrackId ? seq.findTrack(newTrackId) : members[0].track;
    if (!dest || dest->type != members[0].track->type) return makeError("invalid destination track");
    if (dest->locked) return makeError("track is locked");
    const Time delta = newStart - members[0].clip->start;
    return edit(seq, "Move Clip", [this, &seq, clipId, delta, dest]() -> Result<void> {
        auto m = membersOf(seq, clipId, true);
        for (auto& l : m) l.clip->start = l.clip->start + delta;
        if (dest != m[0].track) {
            std::erase(m[0].track->clips, m[0].clip);
            dest->clips.push_back(m[0].clip);
        }
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::trimLinked(Sequence& seq, ObjectId clipId, Time newStart, Time newDuration) {
    auto members = membersOf(seq, clipId, true);
    if (members.empty()) return makeError("clip not found");
    if (anyLocked(members)) return makeError("track is locked");
    if (newDuration <= Time{}) return makeError("duration must be positive");
    const Clip& p = *members[0].clip;
    const Time dIn = newStart - p.start, dOut = newStart + newDuration - p.end();
    return edit(seq, "Trim Clip", [this, &seq, clipId, dIn, dOut]() -> Result<void> {
        for (auto& l : membersOf(seq, clipId, true)) {
            const Time end = l.clip->end();
            if (dIn != Time{}) if (auto r = setIn(*l.clip, l.clip->start + dIn); !r) return r;
            if (dOut != Time{}) if (auto r = setOut(*l.clip, end + dOut); !r) return r;
        }
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::removeLinked(Sequence& seq, ObjectId clipId) {
    auto members = membersOf(seq, clipId, true);
    if (anyLocked(members)) return makeError("track is locked");
    return edit(seq, "Delete Clip", [&seq, clipId]() -> Result<void> {
        for (auto& l : membersOf(seq, clipId, true)) std::erase(l.track->clips, l.clip);
        return {};
    });
}

Result<ClipPtr> Editor::splitLinked(Sequence& seq, ObjectId clipId, Time t) {
    auto members = membersOf(seq, clipId, true);
    if (members.empty()) return makeError("clip not found");
    if (!members[0].clip->contains(t) || t == members[0].clip->start) return makeError("split point outside clip");
    ObjectId rightOfPrimary = 0;
    const ObjectId group = generateId();
    auto r = edit(seq, "Razor", [this, &seq, clipId, t, group, &rightOfPrimary]() -> Result<void> {
        auto m = membersOf(seq, clipId, true);
        for (size_t i = 0; i < m.size(); ++i) {
            if (!m[i].clip->contains(t) || t == m[i].clip->start) continue;  // a linked clip not under the cut
            ClipPtr right = cutAt(*m[i].track, m[i].clip, t);
            right->linkGroup = group;
            if (i == 0) rightOfPrimary = right->id;
            m[i].track->sortClips();
        }
        return checkTimeline(seq, m_project->media);
    });
    if (!r) return r.error();
    return seq.findClip(rightOfPrimary).second;
}

// ---------------------------------------------------------------- trim tools

Result<void> Editor::rippleTrim(Sequence& seq, ObjectId clipId, Edge edge, Time delta) {
    auto members = membersOf(seq, clipId, m_linkedSelection);
    if (members.empty()) return makeError("clip not found");
    if (anyLocked(members)) return makeError("track is locked");
    return edit(seq, "Ripple Edit", [this, &seq, clipId, edge, delta]() -> Result<void> {
        auto m = membersOf(seq, clipId, m_linkedSelection);
        // Out: later clips follow from the old end. In: the head is cut, so everything after the old start moves.
        const Time point = edge == Edge::Out ? m[0].clip->end() : m[0].clip->start;
        std::set<Track*> edited;
        std::set<const Clip*> skip;
        for (auto& l : m) {
            edited.insert(l.track.get());
            skip.insert(l.clip.get());
            const Time start = l.clip->start, end = l.clip->end();
            if (edge == Edge::Out) {
                if (auto r = setOut(*l.clip, end + delta); !r) return r;
            } else {
                // The clip keeps its place; delta more (or less) of its head is cut away.
                if (auto r = setIn(*l.clip, start + delta); !r) return r;
                l.clip->start = start;
            }
        }
        const Time by = edge == Edge::Out ? delta : Time{} - delta;
        auto moving = rippleTracks(seq, edited);
        if (m_rippleOverlap != RippleOverlap::Keep) {
            std::set<Track*> following;
            std::ranges::set_difference(moving, edited, std::inserter(following, following.end()));
            if (auto r = followTrim(following, point, edge, by, m_rippleOverlap); !r) return r;
            moving = edited;
        }
        if (auto r = shiftAfter(moving, point, by, skip, edited); !r) return r;
        shiftMarkers(seq, m_rippleMarkers, point, edge == Edge::Out ? delta : Time{} - delta);
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::rollEdit(Sequence& seq, ObjectId clipId, Edge edge, Time delta) {
    auto members = membersOf(seq, clipId, m_linkedSelection);
    if (members.empty()) return makeError("clip not found");
    if (anyLocked(members)) return makeError("track is locked");
    return edit(seq, "Rolling Edit", [this, &seq, clipId, edge, delta]() -> Result<void> {
        for (auto& l : membersOf(seq, clipId, m_linkedSelection)) {
            Clip& c = *l.clip;
            if (edge == Edge::Out) {
                Clip* next = neighbourAfter(*l.track, c);
                const Time cut = c.end() + delta;
                if (auto r = setOut(c, cut); !r) return r;
                if (next) if (auto r = setIn(*next, cut); !r) return r;
            } else {
                Clip* prev = neighbourBefore(*l.track, c);
                const Time cut = c.start + delta;
                if (auto r = setIn(c, cut); !r) return r;
                if (prev) if (auto r = setOut(*prev, cut); !r) return r;
            }
            l.track->sortClips();
        }
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::slipClip(Sequence& seq, ObjectId clipId, Time delta) {
    auto members = membersOf(seq, clipId, m_linkedSelection);
    if (members.empty()) return makeError("clip not found");
    if (anyLocked(members)) return makeError("track is locked");
    return edit(seq, "Slip", [this, &seq, clipId, delta]() -> Result<void> {
        for (auto& l : membersOf(seq, clipId, m_linkedSelection)) {
            if (!l.clip->timeRemap.empty()) return makeError("a time-remapped clip cannot be slipped");
            l.clip->sourceIn = l.clip->sourceIn + delta * l.clip->speed;
        }
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::slideClip(Sequence& seq, ObjectId clipId, Time delta) {
    auto members = membersOf(seq, clipId, m_linkedSelection);
    if (members.empty()) return makeError("clip not found");
    if (anyLocked(members)) return makeError("track is locked");
    return edit(seq, "Slide", [this, &seq, clipId, delta]() -> Result<void> {
        for (auto& l : membersOf(seq, clipId, m_linkedSelection)) {
            Clip& c = *l.clip;
            Clip* prev = neighbourBefore(*l.track, c);
            Clip* next = neighbourAfter(*l.track, c);
            const Time newStart = c.start + delta, newEnd = c.end() + delta;
            c.start = newStart;
            if (prev) if (auto r = setOut(*prev, newStart); !r) return r;
            if (next) if (auto r = setIn(*next, newEnd); !r) return r;
            l.track->sortClips();
        }
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::rippleDelete(Sequence& seq, const std::vector<ObjectId>& ids) {
    for (ObjectId id : ids) {
        auto m = membersOf(seq, id, m_linkedSelection);
        if (m.empty()) return makeError("clip not found");
        if (anyLocked(m)) return makeError("track is locked");
    }
    return edit(seq, "Ripple Delete", [this, &seq, ids]() -> Result<void> {
        // Latest first, so earlier ranges are still where they were.
        std::vector<std::pair<Time, Time>> ranges;
        std::set<Track*> edited;
        std::set<ObjectId> seen;
        for (ObjectId id : ids) {
            if (seen.count(id)) continue;
            for (auto& l : membersOf(seq, id, m_linkedSelection)) {
                seen.insert(l.clip->id);
                edited.insert(l.track.get());
                ranges.push_back({l.clip->start, l.clip->end()});
                std::erase(l.track->clips, l.clip);
            }
        }
        std::sort(ranges.begin(), ranges.end());
        ranges.erase(std::unique(ranges.begin(), ranges.end()), ranges.end());
        // Merge overlapping ranges (linked clips share theirs), then close each, latest first.
        std::vector<std::pair<Time, Time>> merged;
        for (const auto& r : ranges) {
            if (!merged.empty() && r.first <= merged.back().second) merged.back().second = std::max(merged.back().second, r.second);
            else merged.push_back(r);
        }
        const auto tracks = rippleTracks(seq, edited);
        for (auto it = merged.rbegin(); it != merged.rend(); ++it) {
            if (auto r = shiftAfter(tracks, it->second, it->first - it->second, {}, edited); !r) return r;
            shiftMarkers(seq, m_rippleMarkers, it->second, it->first - it->second);
        }
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::closeGap(Sequence& seq, ObjectId trackId, Time at) {
    TrackPtr track = seq.findTrack(trackId);
    if (!track) return makeError("track not found");
    if (track->locked) return makeError("track is locked");
    Time gapStart{}, gapEnd{};
    bool found = false;
    Time prevEnd{};
    for (const auto& c : track->clips) {
        if (c->start > prevEnd && at >= prevEnd && at < c->start) {
            gapStart = prevEnd;
            gapEnd = c->start;
            found = true;
            break;
        }
        prevEnd = std::max(prevEnd, c->end());
    }
    if (!found) return makeError("no gap there");
    return edit(seq, "Ripple Delete Gap", [this, &seq, track, gapStart, gapEnd]() -> Result<void> {
        if (auto r = shiftAfter(rippleTracks(seq, {track.get()}), gapEnd, gapStart - gapEnd, {}, {track.get()}); !r) return r;
        shiftMarkers(seq, m_rippleMarkers, gapEnd, gapStart - gapEnd);
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::switchAngle(Sequence& seq, const std::vector<ObjectId>& angleTracks, ObjectId active, Time at, bool cut) {
    if (at < Time{}) return makeError("cannot switch before 0");
    if (std::find(angleTracks.begin(), angleTracks.end(), active) == angleTracks.end()) return makeError("the active angle is not one of the angles");
    std::vector<TrackPtr> tracks;
    for (ObjectId id : angleTracks) {
        TrackPtr t = seq.findTrack(id);
        if (!t || t->type != TrackType::Video) return makeError("an angle is not a video track");
        if (t->locked) return makeError("track is locked");
        tracks.push_back(std::move(t));
    }
    if (!cut) {  // from where the shot begins: the last edit on any angle track up to here
        Time from{};
        for (const auto& t : tracks)
            for (const auto& c : t->clips)
                for (const Time edge : {c->start, c->end()})
                    if (edge <= at) from = std::max(from, edge);
        at = from;
    }
    return edit(seq, "Switch Angle", [this, &seq, tracks, active, at]() -> Result<void> {
        // the next cut after `at` on any angle track ends the switch
        std::optional<Time> until;
        for (const auto& t : tracks)
            for (const auto& c : t->clips) {
                if (c->start > at && (!until || c->start < *until)) until = c->start;
                if (c->start < at && c->end() > at && (!until || c->end() < *until)) until = c->end();
            }
        for (const auto& t : tracks) {
            if (ClipPtr c = t->clipAt(at); c && c->start < at) cutAt(*t, c, at);
            if (until)
                if (ClipPtr c = t->clipAt(*until); c && c->start < *until) cutAt(*t, c, *until);
            t->sortClips();
            for (const auto& c : t->clips)
                if (c->start >= at && (!until || c->start < *until)) c->enabled = t->id == active;
        }
        return checkTimeline(seq, m_project->media);
    });
}


// ---------------------------------------------------------------- Synchronize, Frame Hold Options

namespace {

// In-place radix-2 FFT (size a power of two); inverse when `inverse`.
void fft(std::vector<std::complex<double>>& a, bool inverse) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double ang = 2 * 3.14159265358979323846 / double(len) * (inverse ? 1 : -1);
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<double> w(1);
            for (std::size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
    if (inverse)
        for (auto& x : a) x /= double(n);
}

constexpr int kEnvelopeRate = 1000;  // one envelope value per millisecond
constexpr double kMaxSyncSeconds = 600;

// The sound of a clip's part of its media as a loudness envelope: mean |sample| per millisecond, with its slow
// level taken off (so a quiet and a loud recording of the same sound still match) and scaled to unit energy.
Result<std::vector<double>> audioEnvelope(const Clip& c, const MediaPool& media) {
    if (c.kind != Clip::Kind::Media || c.mediaPath.empty()) return makeError("audio sync needs media clips");
    if (c.hasTimeRemap()) return makeError("audio sync needs clips at normal speed");
    auto reader = media.openOwn(c.mediaPath);
    if (!reader) return reader.error();
    if (!reader.value()->info().hasAudio) return makeError("\"" + c.name + "\" has no sound");
    const int rate = 8000, per = rate / kEnvelopeRate;
    const double seconds = std::min(c.duration.toDouble(), kMaxSyncSeconds);
    std::vector<double> env;
    env.reserve(std::size_t(seconds * kEnvelopeRate) + 1);
    for (double t = 0; t < seconds; t += 1.0) {
        auto block = reader.value()->audio(c.sourceIn + Time(Rational(int64_t(std::llround(t * 1000)), 1000)), std::size_t(rate), AudioFormat{rate, 1});
        if (!block) return block.error();
        const float* d = block.value().data();
        const std::size_t frames = block.value().frames();
        for (std::size_t i = 0; i + per <= frames && double(env.size()) < seconds * kEnvelopeRate; i += std::size_t(per)) {
            double sum = 0;
            for (int k = 0; k < per; ++k) sum += std::fabs(d[i + std::size_t(k)]);
            env.push_back(sum / per);
        }
    }
    if (env.size() < 50) return makeError("\"" + c.name + "\" is too short to sync by sound");
    // take off the level over the last 50 ms
    std::vector<double> out(env.size());
    double run = 0;
    constexpr std::size_t win = 50;
    for (std::size_t i = 0; i < env.size(); ++i) {
        run += env[i];
        if (i >= win) run -= env[i - win];
        out[i] = env[i] - run / double(std::min(i + 1, win));
    }
    const double energy = std::sqrt(std::inner_product(out.begin(), out.end(), out.begin(), 0.0));
    if (energy <= 1e-12) return makeError("\"" + c.name + "\" is silent");
    for (auto& v : out) v /= energy;
    return out;
}

// How many milliseconds `other`'s sound comes after the same sound in `ref` (negative: before).
long long soundLag(const std::vector<double>& ref, const std::vector<double>& other) {
    std::size_t n = 1;
    while (n < ref.size() + other.size()) n <<= 1;
    std::vector<std::complex<double>> a(n), b(n);
    std::copy(ref.begin(), ref.end(), a.begin());
    std::copy(other.begin(), other.end(), b.begin());
    fft(a, false);
    fft(b, false);
    for (std::size_t i = 0; i < n; ++i) a[i] = std::conj(a[i]) * b[i];
    fft(a, true);  // a[k] = sum ref[i] * other[i + k] (k wraps for negative lags)
    std::size_t best = 0;
    for (std::size_t k = 1; k < n; ++k)
        if (a[k].real() > a[best].real()) best = k;
    return best < n / 2 ? static_cast<long long>(best) : static_cast<long long>(best) - static_cast<long long>(n);
}

}  // namespace

Result<void> Editor::synchronize(Sequence& seq, const std::vector<ObjectId>& clipIds, SyncPoint by) {
    if (clipIds.size() < 2) return makeError("select two or more clips to synchronize");
    std::vector<ClipPtr> clips;
    for (ObjectId id : clipIds) {
        auto [track, clip] = seq.findClip(id);
        if (!clip) return makeError("clip not found");
        if (track->locked) return makeError("track is locked");
        clips.push_back(clip);
    }
    const ClipPtr& ref = clips.front();
    // Where each clip should start.
    std::vector<Time> starts(clips.size(), ref->start);
    if (by == SyncPoint::ClipEnd) {
        for (std::size_t i = 0; i < clips.size(); ++i) starts[i] = ref->end() - clips[i]->duration;
    } else if (by == SyncPoint::ClipMarker) {
        auto markerAt = [](const Clip& c) -> std::optional<Time> {  // the first clip marker, on the timeline
            if (c.markers.empty() || c.hasTimeRemap()) return std::nullopt;
            return c.start + (c.markers.front().time - c.sourceIn);
        };
        const auto r = markerAt(*ref);
        if (!r) return makeError("\"" + ref->name + "\" has no clip marker (or plays at another speed)");
        for (std::size_t i = 0; i < clips.size(); ++i) {
            const auto m = markerAt(*clips[i]);
            if (!m) return makeError("\"" + clips[i]->name + "\" has no clip marker (or plays at another speed)");
            starts[i] = clips[i]->start + (*r - *m);
        }
    } else if (by == SyncPoint::Audio) {
        auto r = audioEnvelope(*ref, m_project->media);
        if (!r) return r.error();
        for (std::size_t i = 1; i < clips.size(); ++i) {
            auto e = audioEnvelope(*clips[i], m_project->media);
            if (!e) return e.error();
            const long long lag = soundLag(r.value(), e.value());  // its sound comes `lag` ms later than ref's
            starts[i] = ref->start - Time(Rational(lag, kEnvelopeRate));
        }
    }
    // One that began before the others would start before the sequence does: then all of them come later by that much.
    if (const Time first = *std::ranges::min_element(starts); first < Time{})
        for (Time& s : starts) s -= first;
    return edit(seq, "Synchronize", [this, &seq, clips, starts]() -> Result<void> {
        std::set<ObjectId> moved;
        for (std::size_t i = 0; i < clips.size(); ++i) {
            const Time delta = starts[i] - clips[i]->start;
            for (auto& l : membersOf(seq, clips[i]->id, m_linkedSelection))
                if (moved.insert(l.clip->id).second) l.clip->start += delta;
        }
        for (const auto& t : allTracks(seq)) t->sortClips();
        return checkTimeline(seq, m_project->media);
    });
}

Result<std::vector<ObjectId>> Editor::mergeClips(Sequence& seq, const std::vector<ObjectId>& clipIds, SyncPoint by, bool dropOwnSound) {
    ClipPtr picture;
    std::vector<ClipPtr> sounds;
    for (ObjectId id : clipIds) {
        auto [track, clip] = seq.findClip(id);
        if (!clip) return makeError("clip not found");
        if (track->locked) return makeError("track is locked");
        if (track->type == TrackType::Audio) sounds.push_back(clip);
        else if (picture) return makeError("select one video clip and the sound that belongs to it");
        else picture = clip;
    }
    if (!picture && sounds.size() < 2) return makeError("select one video clip and the sound that belongs to it");
    if (sounds.empty()) return makeError("select one video clip and the sound that belongs to it");
    if (sounds.size() > 16) return makeError("one clip takes up to sixteen sounds");
    // The sound the picture came with is on its own link: it moves with the picture and is what is listened to.
    const ObjectId own = picture ? picture->linkGroup : 0;
    ClipPtr ownSound;
    if (own)
        for (const auto& t : seq.audioTracks)
            for (const auto& c : t->clips)
                if (c->linkGroup == own && !ownSound) ownSound = c;
    std::erase_if(sounds, [&](const ClipPtr& c) { return own && c->linkGroup == own; });
    if (picture && sounds.empty()) return makeError("this sound is the video's own already");
    std::vector<ObjectId> order{picture ? (by == SyncPoint::Audio && ownSound ? ownSound->id : picture->id) : sounds.front()->id};
    for (const auto& s : sounds)
        if (s->id != order.front()) order.push_back(s->id);
    m_history.openGroup();
    const auto stop = [this](const Error& e) {
        m_history.closeGroup("Merge Clips");
        return e;
    };
    if (auto r = synchronize(seq, order, by); !r) return stop(r.error());
    std::vector<ObjectId> all;
    if (picture) all.push_back(picture->id);
    if (ownSound && !dropOwnSound) all.push_back(ownSound->id);
    for (const auto& s : sounds) all.push_back(s->id);
    if (auto r = edit(seq, "Merge Clips", [&seq, all, drop = ownSound && dropOwnSound ? ownSound->id : ObjectId(0), group = generateId()]() -> Result<void> {
            if (drop)
                if (auto [track, clip] = seq.findClip(drop); clip) std::erase(track->clips, clip);
            for (ObjectId id : all)
                if (auto c = seq.findClip(id).second) c->linkGroup = group;
            return {};
        }); !r)
        return stop(r.error());
    m_history.closeGroup("Merge Clips");
    return all;
}

Result<size_t> Editor::cutClipAt(Sequence& seq, ObjectId clipId, std::vector<Time> times) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    std::ranges::sort(times);
    times.erase(std::ranges::unique(times).begin(), times.end());
    std::erase_if(times, [&](Time t) { return t <= clip->start || t >= clip->end(); });
    if (times.empty()) return size_t(0);
    m_history.openGroup();
    // Latest first, so the clip that keeps its id is always the one still to be cut.
    for (auto it = times.rbegin(); it != times.rend(); ++it)
        if (auto r = splitClip(seq, clipId, *it); !r) {
            m_history.closeGroup("Cut at Scenes");
            return r.error();
        }
    m_history.closeGroup("Cut at Scenes");
    return times.size();
}

Result<void> Editor::setFrameHold(Sequence& seq, ObjectId clipId, bool on, Time at, bool holdFilters) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (track->locked) return makeError("track is locked");
    if (on && !clip->contains(at)) return makeError("the frame to hold is not in the clip");
    const Time frame = seq.frameRate.frameDuration();
    return modifyClip(seq, clipId, on ? "Frame Hold" : "Remove Frame Hold", [on, at, holdFilters, frame](Clip& c) {
        if (!on) {
            c.frameHold.reset();
            c.holdFilters = false;
            return;
        }
        c.frameHold.reset();  // the frame it shows now, without an earlier hold
        c.frameHold = c.kind == Clip::Kind::Generator ? c.localTime(at) : c.sourceFrameTime(at, frame);
        c.frameHoldLocal = c.localTime(at);
        c.holdFilters = holdFilters;
    });
}

// ---------------------------------------------------------------- three-point editing

Result<std::vector<ClipPtr>> Editor::placeSource(Sequence& seq, const EditSource& from, Time at, ObjectId videoTrack,
                                                 ObjectId audioTrack, bool insert) {
    EditSource src = from;
    bool picture = false, sound = false;
    std::string name;
    if (src.nested) {
        const SequencePtr inner = m_project->findSequence(src.nested);
        if (!inner) return makeError("sequence not found");
        if (inner.get() == &seq || m_project->sequenceUses(*inner, seq.id)) return makeError("a sequence cannot contain itself");
        const auto any = [](const std::vector<TrackPtr>& tracks) { return std::ranges::any_of(tracks, [](const TrackPtr& t) { return !t->clips.empty(); }); };
        picture = any(inner->videoTracks);
        sound = any(inner->audioTracks);
        if (!picture && !sound) return makeError("this sequence is empty");
        if (src.out <= Time{} || src.out > inner->duration()) src.out = inner->duration();
        name = inner->name;
    } else {
        auto info = m_project->media.probe(src.path);
        if (!info) return info.error();
        picture = info.value().hasVideo;
        sound = info.value().hasAudio;
        name = src.path.substr(src.path.find_last_of("/\\") + 1);
    }
    if (src.out <= src.in) return makeError("source out must be after in");
    if (at < Time{}) return makeError("cannot place before 0");
    TrackPtr vt = videoTrack && picture ? seq.findTrack(videoTrack) : nullptr;
    TrackPtr at_ = audioTrack && sound ? seq.findTrack(audioTrack) : nullptr;
    if (vt && vt->type != TrackType::Video) return makeError("video target is not a video track");
    if (at_ && at_->type != TrackType::Audio) return makeError("audio target is not an audio track");
    if (!vt && !at_) return makeError("no target track for this source");
    if ((vt && vt->locked) || (at_ && at_->locked)) return makeError("target track is locked");
    const Time len = src.out - src.in;
    const ObjectId group = vt && at_ ? generateId() : 0;
    std::vector<ObjectId> made;
    auto r = edit(seq, insert ? "Insert" : "Overwrite", [&, this]() -> Result<void> {
        if (insert) {
            std::set<Track*> targets;
            if (vt) targets.insert(vt.get());
            if (at_) targets.insert(at_.get());
            if (auto r = shiftAfter(rippleTracks(seq, targets), at, len); !r) return r;
            shiftMarkers(seq, m_rippleMarkers, at, len);
        } else {
            if (vt) clearRange(*vt, at, at + len);
            if (at_) clearRange(*at_, at, at + len);
        }
        for (const auto& [track, video] : {std::pair{vt, true}, std::pair{at_, false}}) {
            if (!track) continue;
            auto c = std::make_shared<Clip>();
            c->kind = src.nested ? Clip::Kind::Nested : Clip::Kind::Media;
            c->nestedSequence = src.nested;
            c->mediaPath = src.path;
            c->name = name;
            c->start = at;
            c->sourceIn = src.in;
            c->duration = len;
            c->useVideo = video;
            c->useAudio = !video;
            c->linkGroup = group;
            sizeNew(seq, *c);
            track->clips.push_back(c);
            track->sortClips();
            made.push_back(c->id);
        }
        return checkTimeline(seq, m_project->media);
    });
    if (!r) return r.error();
    std::vector<ClipPtr> out;
    for (ObjectId id : made) out.push_back(seq.findClip(id).second);
    return out;
}

Result<std::vector<ClipPtr>> Editor::insertEdit(Sequence& seq, const EditSource& src, Time at, ObjectId videoTrack,
                                                ObjectId audioTrack) {
    return placeSource(seq, src, at, videoTrack, audioTrack, true);
}

Result<std::vector<ClipPtr>> Editor::overwriteEdit(Sequence& seq, const EditSource& src, Time at, ObjectId videoTrack,
                                                   ObjectId audioTrack) {
    return placeSource(seq, src, at, videoTrack, audioTrack, false);
}

Result<void> Editor::moveOverwrite(Sequence& seq, ObjectId clipId, Time newStart, ObjectId newTrackId) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    TrackPtr dest = newTrackId ? seq.findTrack(newTrackId) : track;
    if (!dest || dest->type != track->type) return makeError("invalid destination track");
    if (dest->locked || track->locked) return makeError("track is locked");
    if (newStart < Time{}) return makeError("cannot move before 0");
    const Time from = newStart;
    const Time to = newStart + clip->duration;
    return edit(seq, "Move Clip (Overwrite)", [this, &seq, src = track, dest, clipId, from, to]() -> Result<void> {
        ClipPtr c = src->findClip(clipId);
        if (!c) return makeError("clip vanished");
        // Out of the way first: a clip that overwrote its own new span would be trimmed by its own move.
        std::erase(src->clips, c);
        src->sortClips();
        clearRange(*dest, from, to);
        c->start = from;
        dest->clips.push_back(c);
        dest->sortClips();
        return checkTimeline(seq, m_project->media);
    });
}

Result<std::vector<ObjectId>> Editor::placeClips(Sequence& seq, std::vector<Placement> places, bool copy, PlaceHow how) {
    struct Move {
        TrackPtr from, to;
        ClipPtr clip;
        Time start;
    };
    std::vector<Move> moves;
    std::set<ObjectId> listed;
    for (const auto& p : places) listed.insert(p.clip);
    const std::size_t asked = places.size();
    for (std::size_t i = 0; i < asked; ++i) {
        const Placement p = places[i];
        const auto members = membersOf(seq, p.clip, m_linkedSelection);
        if (members.empty()) return makeError("clip not found");
        const Time by = p.start - members.front().clip->start;
        for (const auto& m : members)
            if (m.clip->id != p.clip && listed.insert(m.clip->id).second) places.push_back({m.clip->id, m.clip->start + by, 0});
    }
    for (const auto& p : places) {
        auto [track, clip] = seq.findClip(p.clip);
        TrackPtr to = p.track ? seq.findTrack(p.track) : track;
        if (!to || to->type != track->type) return makeError("invalid destination track");
        if (to->locked || (track->locked && !copy)) return makeError("track is locked");
        if (p.start < Time{}) return makeError("cannot move before 0");
        moves.push_back({track, to, clip, p.start});
    }
    std::vector<ObjectId> out;
    auto r = edit(seq, how.insert ? "Insert Clips" : copy ? "Copy Clips" : "Move Clips", [this, &seq, &moves, &out, copy, how]() -> Result<void> {
        std::map<ObjectId, ObjectId> groups;  // copies are linked among themselves, not to the clips they came from
        for (auto& m : moves) {
            m.clip = seq.findClip(m.clip->id).second;
            if (!m.clip) return makeError("clip vanished");
            if (copy) {
                m.clip = m.clip->clone();
                if (m.clip->linkGroup) {
                    auto [it, fresh] = groups.emplace(m.clip->linkGroup, 0);
                    if (fresh) it->second = generateId();
                    m.clip->linkGroup = it->second;
                }
            } else {
                std::erase(m.from->clips, m.clip);
            }
        }
        const auto empty = [](const Track& t, Time a, Time b) {
            return std::none_of(t.clips.begin(), t.clips.end(), [a, b](const ClipPtr& c) { return c->start < b && c->end() > a; });
        };
        if (how.close && !copy) {
            Time from = moves.front().clip->start, to = moves.front().clip->end(), first = moves.front().start;
            std::set<Track*> own;
            for (const auto& m : moves) {
                from = std::min(from, m.clip->start);
                to = std::max(to, m.clip->end());
                first = std::min(first, m.start);
                own.insert(m.from.get());
            }
            // A clip that stays between the ones that left keeps its place, and so does everything after it.
            if (std::all_of(own.begin(), own.end(), [&](Track* t) { return empty(*t, from, to); })) {
                std::set<Track*> tracks = own;
                if (!how.ownTracks)
                    for (Track* t : rippleTracks(seq, own))
                        if (empty(*t, from, to)) tracks.insert(t);
                if (auto r = shiftAfter(tracks, to, from - to, {}, tracks); !r) return r;
                shiftMarkers(seq, m_rippleMarkers && !how.ownTracks, to, from - to);
                const Time by = first >= to ? from - to : first > from ? from - first : Time{};
                for (auto& m : moves) m.start = m.start + by;
            }
        }
        if (how.insert) {
            Time from = moves.front().start, to = from;
            std::set<Track*> onto;
            for (const auto& m : moves) {
                from = std::min(from, m.start);
                to = std::max(to, m.start + m.clip->duration);
                onto.insert(m.to.get());
            }
            if (auto r = shiftAfter(how.ownTracks ? onto : rippleTracks(seq, onto), from, to - from); !r) return r;
            shiftMarkers(seq, m_rippleMarkers && !how.ownTracks, from, to - from);
        }
        for (const auto& m : moves) clearRange(*m.to, m.start, m.start + m.clip->duration);
        for (const auto& m : moves) {
            m.clip->start = m.start;
            m.to->clips.push_back(m.clip);
            m.to->sortClips();
            out.push_back(m.clip->id);
        }
        return checkTimeline(seq, m_project->media);
    });
    if (!r) return r.error();
    return out;
}

// ---------------------------------------------------------------- clipboard, groups, names

Result<void> Editor::removeClips(Sequence& seq, const std::vector<ObjectId>& clipIds) {
    std::set<ObjectId> gone;
    for (ObjectId id : clipIds)
        for (const auto& m : membersOf(seq, id, m_linkedSelection)) {
            if (m.track->locked) return makeError("track is locked");
            gone.insert(m.clip->id);
        }
    if (gone.empty()) return makeError("clip not found");
    return edit(seq, gone.size() > 1 ? "Delete Clips" : "Delete Clip", [&seq, gone]() -> Result<void> {
        for (const auto& t : allTracks(seq)) std::erase_if(t->clips, [&](const ClipPtr& c) { return gone.count(c->id) != 0; });
        return {};
    });
}

Json Editor::copyClips(const Sequence& seq, const std::vector<ObjectId>& clipIds) const {
    std::set<ObjectId> ids;
    for (ObjectId id : clipIds)
        for (const auto& m : membersOf(seq, id, m_linkedSelection)) ids.insert(m.clip->id);
    Json out = Json::object(), clips = Json::array();
    for (const auto* list : {&seq.videoTracks, &seq.audioTracks})
        for (std::size_t row = 0; row < list->size(); ++row)
            for (const auto& c : (*list)[row]->clips)
                if (ids.count(c->id)) {
                    Json j = Json::object();
                    j["video"] = list == &seq.videoTracks;
                    j["row"] = int(row);
                    j["clip"] = c->toJson();
                    clips.push(std::move(j));
                }
    out["format"] = "effectdraft-clips";
    out["clips"] = std::move(clips);
    return out;
}

Result<std::vector<ObjectId>> Editor::pasteClips(Sequence& seq, const Json& clips, Time at, ObjectId videoTrack, ObjectId audioTrack, bool insert) {
    if (clips.at("format").asString() != "effectdraft-clips" || !clips.at("clips").isArray() || clips.at("clips").size() == 0)
        return makeError("there are no clips to paste");
    if (at < Time{}) return makeError("cannot paste before 0");
    struct Item { bool video; std::size_t row; ClipPtr clip; };
    std::vector<Item> items;
    std::map<ObjectId, ObjectId> links, groups;  // the copies belong together, not to the clips they came from
    const auto renew = [](std::map<ObjectId, ObjectId>& known, ObjectId& id) {
        if (!id) return;
        auto [it, fresh] = known.emplace(id, 0);
        if (fresh) it->second = generateId();
        id = it->second;
    };
    std::size_t low[2] = {std::size_t(-1), std::size_t(-1)};
    for (const Json& j : clips.at("clips").asArray()) {
        auto r = Clip::fromJson(j.at("clip"));
        if (!r) return r.error();
        ClipPtr c = r.value()->clone();
        if (!c) return makeError("the clip cannot be read");
        if (c->kind == Clip::Kind::Nested) {
            const SequencePtr inner = m_project->findSequence(c->nestedSequence);
            if (!inner) return makeError("the sequence a clip shows is not in this project");
            if (inner.get() == &seq || m_project->sequenceUses(*inner, seq.id)) return makeError("a sequence cannot contain itself");
        }
        renew(links, c->linkGroup);
        renew(groups, c->group);
        const bool video = j.at("video").asBool();
        const auto row = std::size_t(std::clamp<std::int64_t>(j.at("row").asInt(), 0, 256));
        low[video] = std::min(low[video], row);
        items.push_back({video, row, std::move(c)});
    }
    Time first = items.front().clip->start, last = items.front().clip->end();
    for (const auto& i : items) {
        first = std::min(first, i.clip->start);
        last = std::max(last, i.clip->end());
    }
    const auto rowOf = [&seq](ObjectId track, bool video) -> std::optional<std::size_t> {
        const auto& list = video ? seq.videoTracks : seq.audioTracks;
        for (std::size_t i = 0; i < list.size(); ++i)
            if (list[i]->id == track) return i;
        return std::nullopt;
    };
    const std::size_t onto[2] = {rowOf(audioTrack, false).value_or(low[0]), rowOf(videoTrack, true).value_or(low[1])};
    for (auto& i : items) i.row = i.row - low[i.video] + onto[i.video];

    m_history.openGroup();
    const auto stop = [this](Error e) -> Result<std::vector<ObjectId>> {
        const std::size_t before = m_history.index();
        m_history.closeGroup("Paste");
        if (before > 0 && m_history.undoName() == "Paste") m_history.undo();  // tracks added for a paste that did not happen
        return e;
    };
    for (const auto& i : items)
        while ((i.video ? seq.videoTracks : seq.audioTracks).size() <= i.row)
            if (auto r = addTrack(seq, i.video ? TrackType::Video : TrackType::Audio); !r) return stop(r.error());
    std::vector<ObjectId> out;
    auto r = edit(seq, insert ? "Paste Insert" : "Paste", [this, &seq, &items, &out, at, first, last, insert]() -> Result<void> {
        std::set<Track*> tracks;
        for (const auto& i : items) {
            Track* t = (i.video ? seq.videoTracks : seq.audioTracks)[i.row].get();
            if (t->locked) return makeError("track is locked");
            tracks.insert(t);
        }
        if (insert) {
            if (auto s = shiftAfter(rippleTracks(seq, tracks), at, last - first); !s) return s;
            shiftMarkers(seq, m_rippleMarkers, at, last - first);
        }
        for (const auto& i : items) {
            Track& t = *(i.video ? seq.videoTracks : seq.audioTracks)[i.row];
            i.clip->start = at + (i.clip->start - first);
            clearRange(t, i.clip->start, i.clip->end());
        }
        for (const auto& i : items) {
            Track& t = *(i.video ? seq.videoTracks : seq.audioTracks)[i.row];
            t.clips.push_back(i.clip);
            t.sortClips();
            out.push_back(i.clip->id);
        }
        return checkTimeline(seq, m_project->media);
    });
    if (!r) return stop(r.error());
    m_history.closeGroup(insert ? "Paste Insert" : "Paste");
    return out;
}

Result<void> Editor::groupClips(Sequence& seq, const std::vector<ObjectId>& clipIds, bool on) {
    std::set<ObjectId> ids(clipIds.begin(), clipIds.end()), old;
    for (ObjectId id : ids) {
        const ClipPtr c = seq.findClip(id).second;
        if (!c) return makeError("clip not found");
        if (c->group) old.insert(c->group);
    }
    if (on && ids.size() < 2) return makeError("a group needs two clips or more");
    if (!on && old.empty()) return makeError("the clips are not in a group");
    const ObjectId group = on ? generateId() : 0;
    return edit(seq, on ? "Group" : "Ungroup", [&seq, ids, old, on, group]() -> Result<void> {
        for (const auto& t : allTracks(seq))
            for (const auto& c : t->clips)
                if (on ? ids.count(c->id) != 0 : old.count(c->group) != 0) c->group = group;
        return {};
    });
}

Result<void> Editor::labelClips(Sequence& seq, const std::vector<ObjectId>& clipIds, int label) {
    if (label < 0 || label > 16) return makeError("label: 0 to 16");
    for (ObjectId id : clipIds)
        if (!seq.findClip(id).second) return makeError("clip not found");
    return edit(seq, "Label", [&seq, clipIds, label]() -> Result<void> {
        for (ObjectId id : clipIds) seq.findClip(id).second->label = label;
        return {};
    });
}

Result<void> Editor::setClipsAdjust(Sequence& seq, const std::vector<ObjectId>& clipIds, bool on) {
    std::vector<ClipPtr> change;
    for (ObjectId id : clipIds) {
        const auto [track, clip] = seq.findClip(id);
        if (!clip) return makeError("clip not found");
        if (track->type != TrackType::Video) continue;  // the sound that came with it stays a sound
        if (track->locked) return makeError("track is locked");
        if (on ? clip->kind != Clip::Kind::Adjustment : clip->adjustsAs.has_value()) change.push_back(clip);
    }
    if (change.empty()) return makeError(on ? "no picture to use as an adjustment layer" : "this was made as an adjustment layer: there is no clip under it");
    return edit(seq, "Adjustment Layer", [change, on]() -> Result<void> {
        for (const ClipPtr& c : change) {
            if (on) c->adjustsAs = std::exchange(c->kind, Clip::Kind::Adjustment);
            else c->kind = *std::exchange(c->adjustsAs, std::nullopt);
        }
        return {};
    });
}

Result<void> Editor::labelTrack(Sequence& seq, ObjectId trackId, int label) {
    if (label < 0 || label > 16) return makeError("label: 0 to 16");
    if (!seq.findTrack(trackId)) return makeError("track not found");
    return edit(seq, "Track Label", [&seq, trackId, label]() -> Result<void> {
        seq.findTrack(trackId)->label = label;
        return {};
    });
}

Result<void> Editor::renameTrack(Sequence& seq, ObjectId trackId, const std::string& name) {
    if (!seq.findStrip(trackId)) return makeError("track not found");
    if (name.empty()) return makeError("a track needs a name");
    return editMixer(seq, "Rename Track", [&seq, trackId, name]() -> Result<void> {
        seq.findStrip(trackId)->name = name;
        return {};
    });
}

Result<void> Editor::renameClip(Sequence& seq, ObjectId clipId, const std::string& name) {
    if (!seq.findClip(clipId).second) return makeError("clip not found");
    if (name.empty()) return makeError("a clip needs a name");
    return edit(seq, "Rename Clip", [&seq, clipId, name]() -> Result<void> {
        seq.findClip(clipId).second->name = name;
        return {};
    });
}

Result<void> Editor::liftRange(Sequence& seq, Time in, Time out, const std::vector<ObjectId>& trackIds) {
    if (out <= in) return makeError("out must be after in");
    std::vector<TrackPtr> tracks;
    for (ObjectId id : trackIds) {
        TrackPtr t = seq.findTrack(id);
        if (!t) return makeError("track not found");
        if (!t->locked) tracks.push_back(t);
    }
    return edit(seq, "Lift", [this, &seq, tracks, in, out]() -> Result<void> {
        for (const auto& t : tracks) clearRange(*t, in, out);
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::extractRange(Sequence& seq, Time in, Time out, const std::vector<ObjectId>& trackIds) {
    if (out <= in) return makeError("out must be after in");
    std::vector<TrackPtr> tracks;
    for (ObjectId id : trackIds) {
        TrackPtr t = seq.findTrack(id);
        if (!t) return makeError("track not found");
        if (!t->locked) tracks.push_back(t);
    }
    return edit(seq, "Extract", [this, &seq, tracks, in, out]() -> Result<void> {
        std::set<Track*> edited;
        for (const auto& t : tracks) {
            clearRange(*t, in, out);
            edited.insert(t.get());
        }
        // Sync-locked tracks that were not targeted lose the same range too, or they would slide out of sync.
        const auto ripple = rippleTracks(seq, edited);
        for (Track* t : ripple)
            if (!edited.count(t)) clearRange(*t, in, out);
        if (auto r = shiftAfter(ripple, out, in - out); !r) return r;
        // The markers of what is taken out go with it, whether or not the others follow the clips.
        std::erase_if(seq.markers, [&](const Marker& m) { return m.time >= in && m.time < out; });
        shiftMarkers(seq, m_rippleMarkers, out, in - out);
        return checkTimeline(seq, m_project->media);
    });
}

} // namespace qd

// ---------------------------------------------------------------- markers, attributes, replace
namespace qd {

namespace {
std::vector<Marker>* markerList(Sequence& seq, ObjectId clipId) {
    if (!clipId) return &seq.markers;
    auto c = seq.findClip(clipId).second;
    return c ? &c->markers : nullptr;
}
Result<void> checkMarker(const Marker& m) {
    if (m.time < Time{}) return makeError("a marker cannot be before 0");
    if (m.duration < Time{}) return makeError("marker duration cannot be negative");
    if (!validMarkerColor(m.color)) return makeError("unknown marker colour: " + m.color);
    return {};
}
void sortMarkers(std::vector<Marker>& v) {
    std::stable_sort(v.begin(), v.end(), [](const Marker& a, const Marker& b) { return a.time < b.time; });
}
} // namespace

Result<ObjectId> Editor::addMarker(Sequence& seq, ObjectId clipId, Marker marker) {
    if (auto r = checkMarker(marker); !r) return r.error();
    if (!markerList(seq, clipId)) return makeError("clip not found");
    marker.id = generateId();
    const ObjectId id = marker.id;
    auto r = edit(seq, "Add Marker", [&seq, clipId, marker]() -> Result<void> {
        auto* list = markerList(seq, clipId);
        list->push_back(marker);
        sortMarkers(*list);
        return {};
    });
    if (!r) return r.error();
    return id;
}

Result<void> Editor::updateMarker(Sequence& seq, ObjectId clipId, const Marker& marker) {
    if (auto r = checkMarker(marker); !r) return r;
    auto* list = markerList(seq, clipId);
    if (!list) return makeError("clip not found");
    if (std::none_of(list->begin(), list->end(), [&](const Marker& m) { return m.id == marker.id; }))
        return makeError("marker not found");
    return edit(seq, "Edit Marker", [&seq, clipId, marker]() -> Result<void> {
        auto* l = markerList(seq, clipId);
        for (auto& m : *l)
            if (m.id == marker.id) m = marker;
        sortMarkers(*l);
        return {};
    });
}

Result<void> Editor::removeMarker(Sequence& seq, ObjectId clipId, ObjectId markerId) {
    auto* list = markerList(seq, clipId);
    if (!list) return makeError("clip not found");
    if (std::none_of(list->begin(), list->end(), [&](const Marker& m) { return m.id == markerId; }))
        return makeError("marker not found");
    return edit(seq, "Delete Marker", [&seq, clipId, markerId]() -> Result<void> {
        std::erase_if(*markerList(seq, clipId), [&](const Marker& m) { return m.id == markerId; });
        return {};
    });
}

Result<void> Editor::pasteAttributes(Sequence& seq, ObjectId fromClip, const std::vector<ObjectId>& toClips, unsigned what) {
    auto from = seq.findClip(fromClip).second;
    if (!from) return makeError("source clip not found");
    for (ObjectId id : toClips) {
        auto [t, c] = seq.findClip(id);
        if (!c) return makeError("clip not found");
        if (t->locked) return makeError("track is locked");
    }
    return applyLook(seq, from->toJson(), toClips, what);  // the attributes as they are now
}

Result<void> Editor::applyLook(Sequence& seq, const Json& src, const std::vector<ObjectId>& toClips, unsigned what) {
    if (auto readable = Clip::fromJson(src); !readable) return readable.error();
    for (ObjectId id : toClips) {
        auto [t, c] = seq.findClip(id);
        if (!c) return makeError("clip not found");
        if (t->locked) return makeError("track is locked");
    }
    return edit(seq, "Paste Attributes", [this, &seq, src, toClips, what]() -> Result<void> {
        for (ObjectId id : toClips) {
            auto copy = Clip::fromJson(src);  // fresh effect objects and keyframes for every target
            if (!copy) return copy.error();
            Clip& from = *copy.value();
            Clip& to = *seq.findClip(id).second;
            if ((what & AttrScaleTimes) && from.duration > Time{}) from.scaleKeyframes(to.duration.toDouble() / from.duration.toDouble());
            else if (what & AttrFromEnd) from.scaleKeyframes(1, to.duration.toDouble() - from.duration.toDouble());
            if (what & AttrMotion) {
                to.motion.position = from.motion.position;
                to.motion.scale = from.motion.scale;
                to.motion.rotation = from.motion.rotation;
                to.motion.anchor = from.motion.anchor;
                to.motion.crop = from.motion.crop;
            }
            if (what & AttrOpacity) {
                to.motion.opacity = from.motion.opacity;
                to.motion.blend = from.motion.blend;
            }
            if (what & AttrEffects)
                for (auto& fx : from.effects) {  // added after the clip's own, as Premiere does; ids of their own
                    fx->setId(generateId());
                    to.effects.insert(to.effects.end() - (!to.effects.empty() && to.effects.back()->typeName() == kOpacityMask ? 1 : 0), fx);
                }
            if (what & AttrTimeRemap) to.timeRemap = from.timeRemap;
            if (what & AttrVolume) {
                to.volumeDb = from.volumeDb;
                to.pan = from.pan;
            }
            if (what & AttrAudioEffects)
                for (auto& fx : from.audioEffects) {
                    fx->setId(generateId());
                    to.audioEffects.push_back(fx);
                }
        }
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::removeAttributes(Sequence& seq, const std::vector<ObjectId>& clips, unsigned what) {
    for (ObjectId id : clips) {
        auto [t, c] = seq.findClip(id);
        if (!c) return makeError("clip not found");
        if (t->locked) return makeError("track is locked");
    }
    return edit(seq, "Remove Attributes", [&seq, clips, what]() -> Result<void> {
        const Clip defaults;
        for (ObjectId id : clips) {
            Clip& c = *seq.findClip(id).second;
            if (what & AttrMotion) {
                c.motion.position = defaults.motion.position;
                c.motion.scale = defaults.motion.scale;
                c.motion.rotation = defaults.motion.rotation;
                c.motion.anchor = defaults.motion.anchor;
                c.motion.crop = defaults.motion.crop;
            }
            if (what & AttrOpacity) {
                c.motion.opacity = defaults.motion.opacity;
                c.motion.blend = defaults.motion.blend;
            }
            if (what & AttrEffects) c.effects.clear();
            if (what & AttrTimeRemap) c.timeRemap = TimeRemapCurve{};
            if (what & AttrVolume) {
                c.volumeDb = defaults.volumeDb;
                c.pan = defaults.pan;
            }
            if (what & AttrAudioEffects) c.audioEffects.clear();
        }
        return {};
    });
}

Result<void> Editor::replaceClipSource(Sequence& seq, ObjectId clipId, const std::string& path, Time sourceIn) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (track->locked) return makeError("track is locked");
    if (clip->kind != Clip::Kind::Media) return makeError("only media clips can be replaced");
    auto info = m_project->media.probe(path);
    if (!info) return info.error();
    if ((clip->useVideo && !info.value().hasVideo) || (!clip->useVideo && !info.value().hasAudio))
        return makeError("the new source has no " + std::string(clip->useVideo ? "video" : "audio"));
    const std::string name = path.substr(path.find_last_of("/\\") + 1);
    return edit(seq, "Replace With Clip", [this, &seq, clipId, path, sourceIn, name]() -> Result<void> {
        Clip& c = *seq.findClip(clipId).second;
        c.mediaPath = path;
        c.name = name;
        c.sourceIn = sourceIn;
        c.keepIn = c.keepOut = Time{};
        c.remix.reset();
        return checkTimeline(seq, m_project->media);  // refused if the new source is too short
    });
}

Result<void> Editor::setSpeedKeys(Sequence& seq, ObjectId clipId, TimeRemapCurve curve, Time duration, bool ripple) {
    auto [track, clip] = seq.findClip(clipId);
    if (!clip) return makeError("clip not found");
    if (clip->kind == Clip::Kind::Generator || clip->kind == Clip::Kind::Adjustment) return makeError("time remapping applies to media, linked and nested clips");
    if (duration <= Time{}) return makeError("the clip would have no length");
    curve.normalize();
    for (const auto& k : curve.keys)
        if (k.speed < Rational(-100) || k.speed > Rational(100)) return makeError("speed keys must be within -10000% .. 10000%");
    // Its sound, where it has one, goes along.
    std::vector<std::pair<TrackPtr, ObjectId>> all;
    for (const auto* kind : {&seq.videoTracks, &seq.audioTracks})
        for (const TrackPtr& t : *kind)
            for (const ClipPtr& c : t->clips) {
                const bool same = c->id == clipId || (clip->linkGroup && c->linkGroup == clip->linkGroup && c->kind == clip->kind && c->start == clip->start && c->duration == clip->duration && c->sourceIn == clip->sourceIn);
                if (!same) continue;
                if (t->locked) return makeError("track is locked");
                all.emplace_back(t, c->id);
            }
    const Time was = clip->duration, start = clip->start;
    if (!ripple)  // as far as the clip after it, on any of them
        for (const auto& [t, id] : all)
            for (const ClipPtr& c : t->clips)
                if (c->id != id && c->start >= start + was) duration = std::min(duration, c->start - start);
    return edit(seq, "Time Remapping", [this, all, curve, duration, was, start, ripple, &seq]() -> Result<void> {
        for (const auto& [t, id] : all) {
            const ClipPtr c = t->findClip(id);
            c->timeRemap = curve;
            if (!curve.empty()) c->speed = Rational(1), c->reverse = false;
            c->duration = duration;
            if (ripple)
                for (const ClipPtr& after : t->clips)
                    if (after->id != id && after->start >= start + was) after->start += duration - was;
        }
        seq.touch();
        return checkTimeline(seq, m_project->media);
    });
}

Result<void> Editor::interpretMedia(const std::string& path, const Interpretation& how) {
    if (how.fps < Rational(0) || (how.fps > Rational(0) && (how.fps < Rational(1) || how.fps > Rational(240)))) return makeError("a frame rate from 1 to 240");
    if (how.ignoreAlpha && how.invertAlpha) return makeError("the alpha is left out or turned round, not both");
    auto now = m_project->media.probe(path);
    if (!now) return now.error();
    const MediaInfo& info = now.value();
    if (!info.hasVideo) return makeError("this file has no picture");
    Interpretation before;
    if (const auto it = m_project->panel.interpret.find(path); it != m_project->panel.interpret.end()) before = it->second;
    if (before == how) return {};
    // Seconds as it will be shown in one second as it is shown now.
    Rational longer{1};
    if (!info.isStill && how.fps != before.fps) {
        const Rational own = info.fileRate > Rational(0) ? info.fileRate : info.frameRate.fps;  // from under the one it is read at
        if (own <= Rational(0)) return makeError("this file does not say its frame rate");
        longer = info.frameRate.fps / (how.fps > Rational(0) ? how.fps : own);
    }
    const auto mine = [&](const Clip& c) { return (c.kind == Clip::Kind::Media || c.adjustsAs == Clip::Kind::Media) && c.mediaPath == path; };
    if (longer != Rational(1))
        for (const auto& seq : m_project->sequences)
            for (const auto& t : allTracks(*seq))
                for (const auto& c : t->clips)
                    if (mine(*c) && c->timeRemap.empty() && !c->frameHold && c->sourceIn * longer + c->sourceSpan() > info.duration * longer + Rational(1, 1000))
                        return makeError("at this rate the file is " + std::to_string((info.duration * longer).toDouble()) + " s long, and " + c->name + " in " + seq->name +
                                         " needs " + std::to_string((c->sourceIn * longer + c->sourceSpan()).toDouble()) + " s of it; make the clip shorter first");
    m_history.openGroup();
    auto r = editPanel("Interpret Footage", [&](ProjectPanel& p) -> Result<void> {
        if (how.plain()) p.interpret.erase(path);
        else p.interpret[path] = how;
        for (auto& m : p.items)
            if (m.path == path && m.isSubclip()) m.in = m.in * longer, m.out = m.out * longer;
        return {};
    });
    if (longer != Rational(1))
        for (const auto& seqPtr : m_project->sequences) {
            Sequence& seq = *seqPtr;
            const auto tracks = allTracks(seq);
            if (!r || std::none_of(tracks.begin(), tracks.end(), [&](const auto& t) { return std::any_of(t->clips.begin(), t->clips.end(), [&](const ClipPtr& c) { return mine(*c); }); })) continue;
            r = edit(seq, "Interpret Footage", [this, &seq, mine, longer]() -> Result<void> {
                for (const auto& t : allTracks(seq))
                    for (const auto& c : t->clips)
                        if (mine(*c)) {
                            c->sourceIn = c->sourceIn * longer;
                            if (c->frameHold) c->frameHold = *c->frameHold * longer;
                            for (Marker& m : c->markers) m.time = m.time * longer, m.duration = m.duration * longer;  // on their frames
                        }
                return checkTimeline(seq, m_project->media);
            });
        }
    m_history.closeGroup("Interpret Footage");
    if (!r) m_history.undo();
    return r;
}

Result<size_t> Editor::relinkMedia(const std::string& oldPath, const std::string& newPath) {
    // Linking brings back what was made offline on purpose, also when it is linked to the very same file.
    if (m_project->media.isOffline(newPath) || m_project->media.isOffline(oldPath))
        if (auto r = setMediaOffline({oldPath, newPath}, false); !r) return r.error();
    auto info = m_project->media.probe(newPath);
    if (!info) return info.error();
    // The new file has to be able to stand in for the old one before anything is rebound: it must carry the stream the
    // track plays, and it must be long enough for the part of the clip the timeline uses. Refusing here keeps the
    // project exactly as it was, which is better than binding a file that will render black or fall short.
    const MediaInfo& ni = info.value();
    for (const auto& seqPtr : m_project->sequences) {
        const Sequence& seq = *seqPtr;
        for (const auto& t : allTracks(seq))
            for (const auto& c : t->clips) {
                if (c->kind != Clip::Kind::Media || c->mediaPath != oldPath) continue;
                const bool video = t->type == TrackType::Video;
                if (video && !ni.hasVideo) return makeError("the new file has no video, and " + c->name + " plays video");
                if (!video && !ni.hasAudio) return makeError("the new file has no sound, and " + c->name + " plays sound");
                if (ni.isStill || ni.duration <= Time{}) continue;  // a still has no length of its own
                const Time used = c->sourceIn + c->duration * c->speed;
                if (used > ni.duration)
                    return makeError("the new file is " + std::to_string(ni.duration.toDouble()) + " s long and " + c->name +
                                     " needs " + std::to_string(used.toDouble()) + " s of it");
            }
    }
    size_t changed = 0;
    for (const auto& seqPtr : m_project->sequences) {
        Sequence& seq = *seqPtr;
        size_t here = 0;
        for (const auto& t : allTracks(seq))
            for (const auto& c : t->clips)
                if (c->kind == Clip::Kind::Media && c->mediaPath == oldPath) ++here;
        if (!here) continue;
        auto r = edit(seq, "Replace Footage", [this, &seq, oldPath, newPath]() -> Result<void> {
            for (const auto& t : allTracks(seq))
                for (const auto& c : t->clips)
                    if (c->kind == Clip::Kind::Media && c->mediaPath == oldPath) c->mediaPath = newPath;
            return checkTimeline(seq, m_project->media);
        });
        if (!r) return makeError(seq.name + ": " + r.error().message);
        changed += here;
    }
    // The Project panel item for the old file now shows the new one (Premiere's Replace Footage).
    if (m_project->panel.findPath(oldPath) && !m_project->panel.findPath(newPath)) {
        auto r = editPanel("Replace Footage", [&](ProjectPanel& p) -> Result<void> {
            for (auto& m : p.items)
                if (m.path == oldPath) m.path = newPath;
            return {};
        });
        if (!r) return r.error();
    }
    return changed;
}

// ---------------------------------------------------------------- snapping and match frame
std::vector<Time> snapPoints(const Sequence& seq, const SnapOptions& opts) {
    std::vector<Time> pts;
    if (opts.clipEdges)
        for (const auto& t : allTracks(seq))
            for (const auto& c : t->clips)
                if (c->id != opts.exclude && !opts.moving.contains(c->id)) {
                    pts.push_back(c->start);
                    pts.push_back(c->end());
                }
    if (opts.markers)
        for (const auto& m : seq.markers) {
            pts.push_back(m.time);
            if (m.duration > Time{}) pts.push_back(m.time + m.duration);
        }
    if (opts.playhead) pts.push_back(*opts.playhead);
    pts.push_back(Time{});
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    return pts;
}

std::optional<Time> snapTime(const Sequence& seq, Time t, Time tolerance, const SnapOptions& opts) {
    std::optional<Time> best;
    Time bestDist = tolerance;
    for (Time p : snapPoints(seq, opts)) {
        const Time d = p > t ? p - t : t - p;
        if (d <= bestDist && (!best || d < bestDist)) {
            best = p;
            bestDist = d;
        }
    }
    return best;
}

std::optional<MatchedFrame> matchFrame(const Sequence& seq, Time t, const std::vector<ObjectId>& tracks) {
    for (auto it = seq.videoTracks.rbegin(); it != seq.videoTracks.rend(); ++it) {  // top track first
        const Track& tr = **it;
        if (tr.muted || (!tracks.empty() && std::ranges::find(tracks, tr.id) == tracks.end())) continue;
        ClipPtr c = tr.clipAt(t);
        if (!c || !c->enabled || !c->useVideo) continue;
        if (c->kind != Clip::Kind::Media) return std::nullopt;  // a title or nest on top: nothing to match
        return MatchedFrame{tr.id, c->id, c->mediaPath, c->sourceFrameTime(t, seq.frameRate.frameDuration())};
    }
    if (tracks.empty()) return std::nullopt;
    for (const auto& tr : seq.audioTracks) {  // sound that was asked for, where none of the pictures is
        if (std::ranges::find(tracks, tr->id) == tracks.end()) continue;
        if (const ClipPtr c = tr->clipAt(t); c && c->kind == Clip::Kind::Media && c->useAudio)
            return MatchedFrame{tr->id, c->id, c->mediaPath, c->sourceFrameTime(t, seq.frameRate.frameDuration())};
    }
    return std::nullopt;
}

std::vector<std::pair<ObjectId, Time>> reverseMatchFrame(const Sequence& seq, const std::string& path, Time sourceTime) {
    std::vector<std::pair<ObjectId, Time>> out;
    const Time fd = seq.frameRate.frameDuration();
    for (const auto& t : allTracks(seq))
        for (const auto& c : t->clips) {
            if (c->kind != Clip::Kind::Media || c->mediaPath != path || !c->timeRemap.empty()) continue;
            const Time span = c->sourceSpan();
            if (sourceTime < c->sourceIn || sourceTime >= c->sourceIn + span) continue;
            const Time local = c->reverse ? (c->sourceIn + span - sourceTime) / c->speed - fd : (sourceTime - c->sourceIn) / c->speed;
            const Time at = seq.frameRate.timeOfFrame(seq.frameRate.frameAt(c->start + (local < Time{} ? Time{} : local)));
            out.push_back({c->id, at});
        }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    return out;
}

Result<int> Editor::removeRanges(Sequence& seq, std::vector<std::pair<Time, Time>> ranges, bool close) {
    const FrameRate rate = seq.frameRate;
    const auto down = [&](Time t) { return rate.timeOfFrame(rate.frameAt(t)); };
    const auto up = [&](Time t) { return down(t) == t ? t : rate.timeOfFrame(rate.frameAt(t) + 1); };
    for (auto& [in, out] : ranges) in = up(std::max(in, Time{})), out = down(out);
    std::erase_if(ranges, [](const auto& r) { return r.second <= r.first; });
    std::ranges::sort(ranges);
    for (std::size_t i = 1; i < ranges.size(); ++i)
        if (ranges[i].first < ranges[i - 1].second) return makeError("the ranges lie over one another");
    if (ranges.empty()) return 0;
    std::set<Track*> open;
    for (const auto& t : allTracks(seq))
        if (!t->locked) open.insert(t.get());
    if (open.empty()) return makeError("every track is locked");
    auto r = edit(seq, "Remove Pauses", [&, this]() -> Result<void> {
        for (const auto& [in, out] : std::views::reverse(ranges)) {  // from the end, so the earlier ones stay where they are
            for (Track* t : open) clearRange(*t, in, out);
            if (!close) continue;
            if (auto moved = shiftAfter(open, out, in - out); !moved) return moved;
            shiftMarkers(seq, m_rippleMarkers, out, in - out);
        }
        return checkTimeline(seq, m_project->media);
    });
    if (!r) return r.error();
    return int(ranges.size());
}

} // namespace qd
