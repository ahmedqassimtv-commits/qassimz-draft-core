// FilmDraft Pro 2027 - the sequences of the project in its panel: a double-click opens one in the timeline, dragging it
// onto a track puts it into the open sequence, as one clip or as the clips it holds ("tl:nest"), and right-click has the rest.
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "Editor.h"
#include "Style.h"
#include "qd/core/Json.h"

namespace fd {
std::string timecode(double seconds, double fps);
using namespace draftui;
using qd::Json;

namespace {
bool inside(const Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); }
}  // namespace

void Editor::sequenceHits(Hit& h, qd_id seq) {
    h.down = [this, seq](const Mouse& m0) {
        m_selectedMedia = -1;
        m_picked.clear();
        m_pickedSequence = seq;
        m_focus = "project";
        takeHold("seq:" + std::to_string(seq), m0);
        startDrag(
            [this, m0, seq](const Mouse& mm) {
                if (std::hypot(mm.x - m0.x, mm.y - m0.y) > 4 && m_carried != Carried::Sequence) {
                    m_carried = Carried::Sequence;
                    m_carriedIcon = "sequence";
                    const auto s = std::ranges::find(m_sequences, seq, &SequenceView::id);
                    m_carriedName = s != m_sequences.end() ? s->name : std::string("Sequence");
                }
                if (m_carried == Carried::Sequence) (void)sequenceDrop(m_mouse);  // for the line where it snaps
            },
            [this](const Mouse&) {
                if (m_carried != Carried::Sequence) return;
                m_carried = Carried::None;
                m_carriedName.clear();
                m_carriedIcon.clear();
                const auto drop = sequenceDrop(m_mouse);  // the timeline is never mirrored
                m_snapLine.reset();
                if (drop) dropSequence(*drop, (m_mouse.mods & ModCtrl) != 0);
            },
            Cursor::Arrow);
    };
    h.dbl = [this, seq](const Mouse&) { openSequence(seq); };
    h.right = [this, seq](const Mouse& m) {
        m_selectedMedia = -1;
        m_picked.clear();
        m_pickedSequence = seq;
        sequenceMenu(seq, m.x, m.y);
    };
}

// The same tile as a file's: a plain field with the sequence mark, the name under it and the length at the end.
// The picture of a sequence: drawn beside the interface, one at a time, and again when something in the project has changed.
void Editor::askSequencePicture(qd_id sequence, double duration) {
    if (m_seqPictureWork || !m_project || m_exporting || m_rendering || (m_pb && qd_playback_is_playing(m_pb))) return;
    SequencePicture& have = m_seqPictures[sequence];
    if (have.asked == m_changes + 1) return;
    have.asked = m_changes + 1;
    m_seqPictureWork = std::make_unique<SequencePictureWork>();
    SequencePictureWork& w = *m_seqPictureWork;
    w.sequence = sequence;
    w.thread = std::thread([&w, p = m_project, at = std::min(1.0, duration / 3)] {
        int width = 0, height = 0;
        if (qd_render_frame(p, w.sequence, at, 0.125f, nullptr, 0, &width, &height) == 1 && width > 0 && height > 0) {
            w.px.resize(std::size_t(width) * std::size_t(height) * 4);
            const int stride = width * 4;
            if (qd_render_frame(p, w.sequence, at, 0.125f, w.px.data(), stride, &width, &height) != 1 || width * 4 != stride) w.px.clear();
        }
        w.w = width, w.h = height, w.done = true;
    });
}

void Editor::sequencePictureMade(bool wait) {
    if (!m_seqPictureWork || (!wait && !m_seqPictureWork->done)) return;
    const auto w = std::move(m_seqPictureWork);
    w->thread.join();
    SequencePicture& to = m_seqPictures[w->sequence];
    to.px = std::move(w->px), to.w = w->w, to.h = w->h, ++to.stamp;
    m_host.invalidate();
}

void Editor::paintSequenceTile(const Rect& area, const ProjectRow& r, float x, float y) {
    const float tw = S::tileW * m_tileZoom, th = S::tileH * m_tileZoom;
    const Rect tile{x, y, tw, th};
    const std::string id = "seq:" + std::to_string(r.id);
    m_c->fillRoundRect(tile, 3, T(C::control));
    const bool picked = r.id == m_pickedSequence;
    m_c->strokeRoundRect(tile, 3, picked ? 2.f : 1.f, T(picked ? C::accent : lit(id, C::textMuted, C::fieldRing)));
    const auto of = std::ranges::find(m_sequences, r.id, &SequenceView::id);
    if (of != m_sequences.end() && of->picture && of->duration > 0 && tile.bottom() > area.y && tile.y < area.bottom()) askSequencePicture(r.id, of->duration);
    if (const auto pic = m_seqPictures.find(r.id); pic != m_seqPictures.end() && !pic->second.px.empty() && of != m_sequences.end() && of->picture) {
        m_c->drawImage(pic->second.px.data(), pic->second.w, pic->second.h, pic->second.w * 4, {x + 1, y + 1, tw - 2, th - 2}, id, pic->second.stamp);
        const Rect badge{tile.right() - 24, tile.bottom() - 22, 18, 16};
        m_c->fillRoundRect(badge, 3, rgba(0x000000B0));
        icon("sequence", {badge.x + 3, badge.y + 2, 12, 12}, r.id == m_seq ? Ink(C::accent) : Ink(C::white));
    } else {
        const float side = std::min(28.f, th * 0.45f);
        icon("sequence", {x + (tw - side) / 2, y + (th - side) / 2, side, side}, r.id == m_seq ? C::accent : C::textMuted);
    }
    std::string d = r.duration;
    while (d.size() > 4 && (d[0] == '0' || d[0] == ':')) d.erase(0, 1);
    const float dw = std::ceil(measure(d, 11)) + 2;
    ownText(r.name, {x, y + th + 9, tw - dw - 8, 14}, 11.5f, C::text);
    text(d, {x + tw - dw, y + th + 9, dw, 14}, 11, C::textMuted, 400, 2);
    const float top = std::max(tile.y, area.y);
    sequenceHits(hit({tile.x, top, tile.w, std::max(0.f, std::min(tile.bottom() + 26, area.bottom()) - top)}, id), r.id);
}

std::optional<Editor::Drop> Editor::sequenceDrop(const Mouse& mm) {
    m_snapLine.reset();
    const auto s = std::ranges::find(m_sequences, m_pickedSequence, &SequenceView::id);
    if (s == m_sequences.end() || !m_seq || !here("timeline") || !inside(m_tlArea, mm.x, mm.y)) return std::nullopt;
    Drop d;
    for (const auto& t : m_tracks)
        if (onTrack(t, mm.y)) (t.video ? d.video : d.audio) = t.id;
    for (const auto& t : m_tracks) {  // the other half goes to the first track of its kind
        if (!d.video && t.video) d.video = t.id;
        if (!d.audio && !t.video) d.audio = t.id;
    }
    if (!s->picture) d.video = 0;
    if (!s->sound) d.audio = 0;
    d.at = std::max(0.0, xToTime(mm.x) - heldBefore(s->duration));
    d.length = s->duration;
    double at = 0;
    if (m_snap && qd_snap(m_project, m_seq, d.at, 8 / m_pxPerSec, m_position, 0, &at) == 1) m_snapLine = d.at = at;
    return d;
}

void Editor::dropSequence(const Drop& at, bool insert) {
    if (!m_project || m_exporting) return;
    const auto refused = [this](const std::string& why) { m_host.ask("Sequence", "The sequence was not placed:\n" + why, 1); };
    // As its clips, one that holds the open sequence is refused just the same: its nests would come along.
    if (m_nestDrops || m_pickedSequence == m_seq) {
        qd_id ids[2];
        if (qd_edit_nest(m_project, m_seq, m_pickedSequence, at.at, at.video, at.audio, insert ? 1 : 0, ids, 2) < 0) return refused(qd_last_error());
    } else {
        std::vector<qd_id> ids;
        const std::string req = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(m_pickedSequence) + "\"}}";
        const char* answer = qd_bridge_call(m_project, req.c_str(), "project.read");
        const auto read = Json::parse(answer ? answer : "");
        const Json tl = read ? read.value() : Json::object();
        for (const char* kind : {"videoTracks", "audioTracks"})
            if (const Json& tracks = tl.at("result").at(kind); tracks.isArray())
                for (const Json& t : tracks.asArray())
                    if (const Json& clips = t.at("clips"); clips.isArray())
                        for (const Json& c : clips.asArray()) ids.push_back(std::strtoull(c.at("id").asString().c_str(), nullptr, 10));
        if (ids.empty()) return refused("this sequence is empty");
        const char* copied = qd_clips_copy_json(m_project, m_pickedSequence, ids.data(), int(ids.size()));
        const std::string clips = copied ? copied : "";
        if (clips.empty() || qd_clips_paste(m_project, m_seq, clips.c_str(), at.at, at.video, at.audio, insert ? 1 : 0, nullptr, 0) < 1)
            return refused(qd_last_error());
    }
    edited();
}

void Editor::sequenceMenu(qd_id seq, float x, float y) {
    const auto s = std::ranges::find(m_sequences, seq, &SequenceView::id);
    if (s == m_sequences.end()) return;
    const bool open = seq == m_seq;
    std::vector<MenuItem> items;
    const auto add = [&](const char* label, bool on, const char* why = "") {
        MenuItem it;
        it.label = it.command = label;
        it.enabled = on;
        if (!on) it.reason = why;
        items.push_back(std::move(it));
    };
    const auto line = [&] {
        MenuItem it;
        it.separator = true;
        items.push_back(std::move(it));
    };
    add("Open in Timeline", !open, "this one is open in the timeline");
    add("Put into the Timeline", !open && s->duration > 0, open ? "this one is open in the timeline" : "this sequence is empty");
    line();
    add("Rename…", true);
    add("Delete", m_sequences.size() > 1, "a project keeps at least one sequence");
    const std::string c = menu(items, x, y);
    if (c == "Open in Timeline") openSequence(seq);
    else if (c == "Put into the Timeline") {
        Drop d;
        for (const auto& t : m_tracks)
            if (t.target && !t.locked && !(t.video ? d.video : d.audio)) (t.video ? d.video : d.audio) = t.id;
        d.at = m_position;
        dropSequence(d, false);
    } else if (c == "Rename…") renameProjectChoice();
    else if (c == "Delete") removeSequence(seq);
}

void Editor::clearProjectChoice() {
    if (!m_project || m_exporting) return;
    if (m_pickedSequence) return removeSequence(m_pickedSequence);
    std::vector<qd_id> ids;
    for (const int i : pickedMedia()) ids.push_back(m_media[std::size_t(i)].id);
    if (ids.empty() || qd_panel_remove(m_project, ids.data(), int(ids.size())) < 0) return;
    m_selectedMedia = -1;
    m_picked.clear();
    edited();
}

void Editor::renameProjectChoice() {
    const auto s = std::ranges::find(m_sequences, m_pickedSequence, &SequenceView::id);
    const bool sequence = s != m_sequences.end();
    if (!sequence && (m_selectedMedia < 0 || m_selectedMedia >= int(m_media.size()))) return;
    const std::string title = sequence ? "Rename Sequence" : "Rename";
    const qd_id id = sequence ? s->id : m_media[std::size_t(m_selectedMedia)].id;
    askText(title, sequence ? s->name : m_media[std::size_t(m_selectedMedia)].name, [this, sequence, id, title](const std::string& to) {
        if ((sequence ? qd_sequence_rename(m_project, id, to.c_str()) : qd_panel_rename(m_project, id, to.c_str())) == 1) edited();
        else m_host.ask(title, qd_last_error(), 1);
    });
}

void Editor::removeSequence(qd_id seq) {
    if (!m_project || m_exporting) return;
    if (seq == m_seq) {  // another one takes its place in the timeline first
        const auto other = std::ranges::find_if(m_sequences, [&](const SequenceView& s) { return s.id != seq; });
        if (other != m_sequences.end()) openSequence(other->id);
    }
    if (qd_sequence_remove(m_project, seq) != 1) {
        const std::string why = qd_last_error();
        openSequence(seq);
        m_host.ask("Delete Sequence", why, 1);
        return;
    }
    m_pickedSequence = 0;
    edited();
}

}  // namespace fd
