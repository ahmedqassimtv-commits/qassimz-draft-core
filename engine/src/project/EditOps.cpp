// Draft Core engine (Qassimz Draft) - Premiere-style editing: linked clips, trim tools, ripple, three-point edits.
//
// Every operation runs inside Editor::edit: it changes the live tracks, then the whole timeline is checked
// (sorted, no overlaps, nothing before 0, no clip past its media). Anything wrong refuses the whole edit and
// restores the tracks, so the tools never leave a half-done timeline. One edit = one undo step.
#include <algorithm>
#include <map>
#include <set>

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
            (void)setOut(*c, a);
            keep.push_back(c);
            add.push_back(right);
        } else if (c->start < a) {
            (void)setOut(*c, a);
            keep.push_back(c);
        } else {
            (void)setIn(*c, b);
            c->transitionIn.reset();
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
            if (info && !info.value().isStill && c->sourceIn + c->sourceSpan() > info.value().duration + Rational(1, 1000))
                return makeError("not enough media after the out point of " + c->name);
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
        if (auto r = shiftAfter(rippleTracks(seq, edited), point, edge == Edge::Out ? delta : Time{} - delta, skip, edited); !r)
            return r;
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
        for (auto it = merged.rbegin(); it != merged.rend(); ++it)
            if (auto r = shiftAfter(tracks, it->second, it->first - it->second, {}, edited); !r) return r;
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
        return checkTimeline(seq, m_project->media);
    });
}

// ---------------------------------------------------------------- three-point editing

Result<std::vector<ClipPtr>> Editor::placeSource(Sequence& seq, const EditSource& src, Time at, ObjectId videoTrack,
                                                 ObjectId audioTrack, bool insert) {
    auto info = m_project->media.probe(src.path);
    if (!info) return info.error();
    if (src.out <= src.in) return makeError("source out must be after in");
    if (at < Time{}) return makeError("cannot place before 0");
    TrackPtr vt = videoTrack && info.value().hasVideo ? seq.findTrack(videoTrack) : nullptr;
    TrackPtr at_ = audioTrack && info.value().hasAudio ? seq.findTrack(audioTrack) : nullptr;
    if (vt && vt->type != TrackType::Video) return makeError("video target is not a video track");
    if (at_ && at_->type != TrackType::Audio) return makeError("audio target is not an audio track");
    if (!vt && !at_) return makeError("no target track for this source");
    if ((vt && vt->locked) || (at_ && at_->locked)) return makeError("target track is locked");
    const Time len = src.out - src.in;
    const ObjectId group = vt && at_ ? generateId() : 0;
    const std::string name = src.path.substr(src.path.find_last_of("/\\") + 1);
    std::vector<ObjectId> made;
    auto r = edit(seq, insert ? "Insert" : "Overwrite", [&, this]() -> Result<void> {
        if (insert) {
            std::set<Track*> targets;
            if (vt) targets.insert(vt.get());
            if (at_) targets.insert(at_.get());
            if (auto r = shiftAfter(rippleTracks(seq, targets), at, len); !r) return r;
        } else {
            if (vt) clearRange(*vt, at, at + len);
            if (at_) clearRange(*at_, at, at + len);
        }
        for (const auto& [track, video] : {std::pair{vt, true}, std::pair{at_, false}}) {
            if (!track) continue;
            auto c = std::make_shared<Clip>();
            c->kind = Clip::Kind::Media;
            c->mediaPath = src.path;
            c->name = name;
            c->start = at;
            c->sourceIn = src.in;
            c->duration = len;
            c->useVideo = video;
            c->useAudio = !video;
            c->linkGroup = group;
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
        return checkTimeline(seq, m_project->media);
    });
}

} // namespace qd
