// FilmDraft Pro 2027 - what the Program monitor shows while an edit is pulled in the timeline: the last frame before the cut
// and the first after it, or for a slip and a slide the four frames that change or stay. And whether a file has the frames a
// transition needs past its clip's ends.
#include <algorithm>
#include <cmath>
#include <string>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using E = pointer::Edit;

// The picture of a clip `local` seconds after its start, wherever its edges are being pulled to.
void Editor::paintClipFrame(const Rect& r, const ClipView* c, double local, const std::string& said, bool lit) {
    m_c->fillRect(r, C::black);
    if (c && !c->media.empty() && c->track < m_tracks.size() && m_tracks[c->track].video) {
        const double speed = std::fabs(c->speed) < 1e-9 ? 1 : std::fabs(c->speed);
        const double at = std::max(0.0, c->reverse ? c->sourceIn + (c->duration - local) * speed : c->sourceIn + local * speed);
        paintSourceFrame(r, c, at, said);
    } else if (c) {
        ownText(c->name, {r.x + 8, r.y + r.h / 2 - 7, r.w - 16, 14}, 12, C::textMuted, 400, 1);
    }
    if (lit) m_c->strokeRoundRect(r, 0, 1.5f, T(C::accent));
}

// The picture of a clip's file at `at` seconds of the file.
void Editor::paintSourceFrame(const Rect& r, const ClipView* c, double at, const std::string& said) {
    {
        if (!m_stills) m_stills.reset(qd_stills_new(256));
        const std::uint8_t* px = nullptr;
        int w = 0, h = 0;
        const int high = std::clamp(int(std::ceil(r.h * m_c->scale().factor() / 90)) * 90, 90, 720);
        const int got = qd_stills_get(m_stills.get(), c->media.c_str(), at, 2, high, &px, &w, &h);
        if (got == 0 || got == 2) lookAgain();
        if (got > 0 && px && w > 0 && h > 0) {
            const float k = std::min(r.w / float(w), r.h / float(h));
            m_c->drawImage(px, w, h, w * 4, {r.x + (r.w - float(w) * k) / 2, r.y + (r.h - float(h) * k) / 2, float(w) * k, float(h) * k}, "edit:" + said,
                           std::uint64_t(std::llround(at * 1e4)) * 31 + std::uint64_t(got) + std::hash<std::string>{}(c->media));
        }
    }
}

bool Editor::paintEditView(const Rect& pic) {
    if (m_rampSeen && !m_rampSeen->clip.media.empty()) {  // a ramp is pulled: the frame it begins with and the one it ends with
        const RampSeen& s = *m_rampSeen;
        m_c->fillRect(pic, T(C::pasteboard));
        const float gap = 8, w = std::min((pic.w - 3 * gap) / 2, (pic.h - 40) * 16 / 9), h = w * 9 / 16, x0 = pic.x + (pic.w - 2 * w - gap) / 2, y0 = pic.y + (pic.h - h - 24) / 2;
        for (const bool end : {false, true}) {
            const Rect r{end ? x0 + w + gap : x0, y0, w, h};
            m_c->fillRect(r, C::black);
            paintSourceFrame(r, &s.clip, std::max(0.0, end ? s.to : s.from), end ? "r" : "l");
            text(shownTime(std::max(0.0, end ? s.to : s.from), m_fps), {r.x, r.bottom() + 5, r.w, 14}, 11.5f, C::text, 400, 1, true);
        }
        return true;
    }
    const Gesture& g = m_gesture;
    if (!g.on || !g.moved || g.box || g.edit == E::Move || g.edit == E::None || g.edit == E::Cut || !prefBool("Trim", "Show trim view in Program monitor while trimming", true)) return false;
    const ClipView& c = g.clip;
    if (c.track >= m_tracks.size() || !m_tracks[c.track].video) return false;
    const ClipView *prev = touching(c, false), *next = touching(c, true);
    const double frame = 1 / std::max(1.0, m_fps), d = g.delta;
    m_c->fillRect(pic, T(C::pasteboard));
    const auto stamp = [&](const Rect& r, double t) { text(shownTime(std::max(0.0, t), m_fps), {r.x, r.bottom() + 5, r.w, 14}, 11.5f, C::text, 400, 1, true); };
    if (g.edit == E::Slip || g.edit == E::Slide) {
        const bool slip = g.edit == E::Slip;
        // Small, above: the frames that stay. Large, below: the ones that change.
        const float gap = 8, big = std::min((pic.w - 3 * gap) / 2, (pic.h - 64) * 0.68f * 16 / 9), bigH = big * 9 / 16, small = big * 0.42f, smallH = small * 9 / 16;
        const float x0 = pic.x + (pic.w - 2 * big - gap) / 2, y0 = pic.y + std::max(4.f, (pic.h - bigH - smallH - 46) / 2);
        const Rect a{x0, y0, small, smallH}, z{x0 + 2 * big + gap - small, y0, small, smallH}, l{x0, y0 + smallH + 10, big, bigH}, r{x0 + big + gap, l.y, big, bigH};
        const double shift = slip ? -d : 0;
        if (slip) {
            paintClipFrame(a, prev, prev ? prev->duration - frame : 0, "a", false);
            paintClipFrame(z, next, 0, "z", false);
            paintClipFrame(l, &c, shift, "l", true);
            paintClipFrame(r, &c, c.duration - frame + shift, "r", true);
            stamp(l, c.sourceIn + shift), stamp(r, c.sourceIn + c.duration - frame + shift);
        } else {
            paintClipFrame(a, &c, 0, "a", false);
            paintClipFrame(z, &c, c.duration - frame, "z", false);
            paintClipFrame(l, prev, prev ? prev->duration - frame + d : 0, "l", true);
            paintClipFrame(r, next, d, "r", true);
            stamp(l, c.start + d - frame), stamp(r, c.start + c.duration + d);
        }
        return true;
    }
    const bool atStart = g.edit == E::TrimIn || g.edit == E::RippleIn || g.edit == E::Roll;
    const ClipView *out = atStart ? prev : &c, *in = atStart ? &c : next;
    const bool movesOut = g.edit == E::TrimOut || g.edit == E::RippleOut || g.edit == E::Roll, movesIn = atStart;
    const float gap = 8, w = std::min((pic.w - 3 * gap) / 2, (pic.h - 40) * 16 / 9), h = w * 9 / 16, x0 = pic.x + (pic.w - 2 * w - gap) / 2, y0 = pic.y + (pic.h - h - 24) / 2;
    const Rect l{x0, y0, w, h}, r{x0 + w + gap, y0, w, h};
    paintClipFrame(l, out, out ? out->duration - frame + (movesOut ? d : 0) : 0, "l", movesOut);
    paintClipFrame(r, in, movesIn ? d : 0, "r", movesIn);
    if (out) stamp(l, out->sourceIn + out->duration - frame + (movesOut ? d : 0));
    if (in) stamp(r, in->sourceIn + (movesIn ? d : 0));
    return true;
}

// A transition over a cut shows frames past the end of the one clip and before the start of the other. Where a file has none
// left its last frame is repeated, and that is said once.
bool Editor::lacksFrames(qd_id clip, double length, double before) const {
    const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
    if (c == m_clips.end()) return false;
    const ClipView* prev = touching(*c, false);
    if (!prev) return false;
    const auto lengthOf = [this](const ClipView& v) {
        for (const MediaView& m : m_media)
            if (m.path == v.media && !m.sub) return m.still ? 1e9 : m.duration;
        return 1e9;
    };
    const double half = 0.5 / std::max(1.0, m_fps), tail = length - before;
    const bool first = !prev->media.empty() && !prev->remapped && !prev->reverse && lengthOf(*prev) - prev->sourceIn - prev->duration * std::fabs(prev->speed) < tail * std::fabs(prev->speed) - half;
    const bool second = !c->media.empty() && !c->remapped && !c->reverse && lengthOf(*c) < 1e8 && c->sourceIn < before * std::fabs(c->speed) - half;
    return first || second;
}

bool Editor::copyTransition() {
    const TransitionView* t = pickedTransition();
    if (!t) return false;
    qd::Json look = qd::Json::object(), values = qd::Json::object();
    if (const auto j = qd::Json::parse(qd_transition_json(m_project, m_seq, t->clip, t->out ? 1 : 0, nullptr)); j && j.value().isObject()) {
        for (const char* k : {"from", "to", "easeOut", "easeIn", "reverse"}) look[k] = j.value().at(k);
        for (const auto& p : j.value().at("params").asArray()) values[p.at("key").asString()] = p.at("value");
    }
    look["values"] = std::move(values);
    m_mixKept = {t->type, t->to - t->from, t->cut - t->from, look.dump(0)};
    m_clipboard.clear();
    return true;
}

// On the cuts at the start of the chosen clips; with none chosen, on the cut nearest the playhead.
bool Editor::pasteTransition() {
    if (m_mixKept.type.empty() || !m_clipboard.empty()) return false;
    std::vector<qd_id> to(m_selected.begin(), m_selected.end());
    if (to.empty()) {
        double best = 1e18;
        for (const ClipView& c : m_clips)
            if (c.track < m_tracks.size() && m_tracks[c.track].target && m_tracks[c.track].video == !m_mixKept.type.starts_with("atrans.") && touching(c, false) && std::fabs(c.start - m_position) < best)
                best = std::fabs(c.start - m_position), to = {c.id};
    }
    const Step step(*this);
    int n = 0;
    for (const qd_id id : to) {
        const auto c = std::ranges::find(m_clips, id, &ClipView::id);
        if (c == m_clips.end() || c->track >= m_tracks.size() || m_tracks[c->track].video == m_mixKept.type.starts_with("atrans.")) continue;
        const bool cut = touching(*c, false) != nullptr;
        if (mixAt(id, false, m_mixKept.type, std::min(m_mixKept.length, c->duration), cut ? m_mixKept.before : 0) != 1) continue;
        qd_transition_set(m_project, m_seq, id, 0, m_mixKept.look.c_str());
        ++n;
    }
    if (n) edited();
    return true;
}

}  // namespace fd
