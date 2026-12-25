// FilmDraft Pro 2027 - Comparison View: the Program monitor shows two pictures at once. The current one is at the
// playhead; the reference is another moment of the sequence, chosen under it, or the same frame without its effects.
// Side by side, or one picture cut in two, upright or across. Nothing of the sequence or of an export changes.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

void Editor::closeComparison() {
    if (m_compare.pb) qd_playback_free(m_compare.pb);
    m_compare.pb = nullptr;
    m_compare.picture = 0;
    m_compare.px.clear();
}

// The reference is played from a playback of its own that never runs: it renders beside the interface, as the monitor's does.
bool Editor::takeComparison(int wide, int high) {
    Compare& c = m_compare;
    if (!c.pb) {
        c.pb = qd_playback_create(m_project, m_seq, 1.f);
        if (!c.pb) return false;
        qd_playback_set_paused_quality(c.pb, m_pausedQuality);
        c.stamp = m_editStamp, c.asked = -1, c.muted = false;
    }
    qd_playback_set_shown_size(c.pb, wide, high);
    if (std::exchange(c.muted, c.effects) != c.effects) qd_playback_mute_effects(c.pb, c.effects), c.asked = -1;
    const double want = c.effects ? m_position : std::clamp(c.time, 0.0, std::max(0.0, m_duration));
    if (std::fabs(want - c.asked) > 1e-6) qd_playback_seek(c.pb, c.asked = want);
    if (std::exchange(c.stamp, m_editStamp) != m_editStamp) qd_playback_refresh(c.pb);
    const unsigned long long now = qd_playback_picture(c.pb);
    int w = 0, h = 0;
    if (now != 0 && now != c.picture && qd_playback_frame(c.pb, nullptr, 0, &w, &h) >= 0 && w > 0 && h > 0) {
        c.px.resize(std::size_t(w) * std::size_t(h) * 4);
        if (qd_playback_frame(c.pb, c.px.data(), w * 4, &w, &h) >= 0) c.picture = now, c.w = w, c.h = h;
    }
    return !c.px.empty();
}

// To the cut before or after the reference, on any video track.
void Editor::compareAtCut(bool next) {
    double best = next ? m_duration : 0;
    const double close = 0.5 / std::max(1.0, m_fps);
    for (const ClipView& c : m_clips) {
        if (c.track >= m_tracks.size() || !m_tracks[c.track].video) continue;
        for (const double at : {c.start, c.start + c.duration})
            if (next ? at > m_compare.time + close && at < best : at < m_compare.time - close && at > best) best = at;
    }
    m_compare.time = std::max(0.0, best);
    m_host.invalidate();
}

void Editor::paintComparison(const Rect& pic, const Rect& row) {
    Compare& c = m_compare;
    m_c->fillRect(pic, T(C::panel));
    // The names over the pictures, and under the reference what chooses it; across, it is over the picture.
    const bool across = c.layout == 2, picks = !c.effects;
    const float names = 20, strip = picks ? 44.f : 0.f;
    const Rect room{pic.x, pic.y + names + (across ? strip : 0), pic.w, std::max(20.f, pic.h - names * (across ? 2 : 1) - strip)};
    const double aspect = m_seqH > 0 ? double(m_seqW) / m_seqH : 16.0 / 9;
    const float most = c.layout == 0 ? room.w / 2 : room.w;
    float w = most, h = float(w / aspect);
    if (h > room.h) h = room.h, w = float(h * aspect);
    w = std::floor(w), h = std::floor(h);
    const float total = c.layout == 0 ? 2 * w : w, x0 = std::round(room.x + (room.w - total) / 2), y0 = std::round(room.y + (room.h - h) / 2);
    const float dots = m_c->scale().factor();
    const bool have = takeComparison(int(std::ceil(w * dots)), int(std::ceil(h * dots)));
    const Rect all{x0, y0, total, h};
    c.at = std::clamp(c.at, 0.05f, 0.95f);
    Rect first = c.layout == 0 ? Rect{x0, y0, w, h} : across ? Rect{x0, y0, w, h * c.at} : Rect{x0, y0, w * c.at, h};
    Rect second = c.layout == 0 ? Rect{x0 + w, y0, w, h} : across ? Rect{x0, first.bottom(), w, h - first.h} : Rect{first.right(), y0, w - first.w, h};
    const Rect& refAt = c.swapped ? second : first;
    const Rect& nowAt = c.swapped ? first : second;
    m_c->fillRect(all, C::black);
    const auto whole = [&](const Rect& part) { return c.layout == 0 ? part : all; };  // a half of a cut picture is a part of the whole one
    m_c->pushClip(refAt);
    if (have) m_c->drawImage(c.px.data(), c.w, c.h, c.w * 4, whole(refAt), "compare", c.picture);
    m_c->popClip();
    m_c->pushClip(nowAt);
    drawPicture(true, whole(nowAt));
    m_c->popClip();
    const char* const refName = c.effects ? "Before" : "Reference";
    const char* const nowName = c.effects ? "After" : "Current";
    if (across) {
        text(c.swapped ? nowName : refName, {all.x, all.y - 17, 160, 14}, 12, C::textMuted);
        text(c.swapped ? refName : nowName, {all.x, std::min(all.bottom() + 3, pic.bottom() - 14), 160, 14}, 12, C::textMuted);
    } else {
        text(c.swapped ? nowName : refName, {all.x, all.y - 17, 160, 14}, 12, C::textMuted);
        text(c.swapped ? refName : nowName, {all.right() - 160, all.y - 17, 160, 14}, 12, C::textMuted, 400, 2);
    }
    if (c.layout != 0) {  // the cut between them is carried by the hand
        const Rect line = across ? Rect{all.x, first.bottom() - 0.5f, all.w, 1} : Rect{first.right() - 0.5f, all.y, 1, all.h};
        m_c->fillRect({line.x - (across ? 0 : 1), line.y - (across ? 1 : 0), line.w + (across ? 0 : 2), line.h + (across ? 2 : 0)}, rgba(0x00000066));
        m_c->fillRect(line, rgba(0xFFFFFFE6));
        hit(across ? Rect{line.x, line.y - 5, line.w, 11} : Rect{line.x - 5, line.y, 11, line.h}, "cmp:cut", across ? Cursor::SizeNS : Cursor::SizeWE).down = [this, all, across](const Mouse&) {
            startDrag([this, all, across](const Mouse& m) { m_compare.at = across ? (m.y - all.y) / all.h : (m.x - all.x) / all.w; }, nullptr, across ? Cursor::SizeNS : Cursor::SizeWE);
        };
        m_nextHits.back().dbl = [this](const Mouse&) { m_compare.at = 0.5f; };
    }
    if (picks) {
        const float sy = across ? pic.y + 2 : std::min(all.bottom() + 4, pic.bottom() - strip);
        const float from = across ? all.x : refAt.x, wide = across ? all.w : std::max(refAt.w, 150.f), cy = sy + 8, a = from + 8, z = from + wide - 8;
        sliderMark("cmp:time", a, z, cy, m_duration > 0 ? c.time / m_duration : 0);
        hit({a - 8, cy - 9, z - a + 16, 18}, "cmp:time", Cursor::Hand).down = [this, a, z](const Mouse& m) {
            const auto set = [this, a, z](const Mouse& mm) {
                const double frame = 1 / std::max(1.0, m_fps);
                m_compare.time = std::round(std::clamp(double(mm.x - a) / double(z - a), 0.0, 1.0) * m_duration / frame) * frame;
            };
            set(m);
            startDrag(set, nullptr, Cursor::Hand);
        };
        const std::string shown = shownTime(c.time);
        const float tw = measure(shown, 12, 400, true), mid = from + wide / 2, by = sy + 20;
        (void)timeCell("cmp:at", mid - tw / 2, by + 11, 12, shown, c.time, m_duration, m_fps, [this](double t) { m_compare.time = t; });
        iconButton("cmp:prev", "go-prev-edit", {mid - tw / 2 - 34, by, 22, 22}, S::smallIcon, C::text, [this] { compareAtCut(false); });
        m_nextHits.back().tip = shownText("Go to Previous Edit");
        iconButton("cmp:next", "go-next-edit", {mid + tw / 2 + 12, by, 22, 22}, S::smallIcon, C::text, [this] { compareAtCut(true); });
        m_nextHits.back().tip = shownText("Go to Next Edit");
    }
    // The row under it, where the monitor has its size and quality: what is compared, how, and which side.
    const float cy = row.y + (row.h - S::control) / 2;
    iconButton("cmp:what", "compare-shots", {row.x, cy, S::control, S::control}, S::smallIcon, C::text, [this] {
        m_compare.effects = !m_compare.effects;
        m_host.invalidate();
    }, c.effects, C::controlRaised);
    m_nextHits.back().tip = shownText(c.effects ? "Frame Comparison" : "Shot Comparison");
    m_nextHits.back().tipBody = shownText(c.effects ? "The frame at the playhead, without its effects and with them." : "Two moments of the sequence.");
    const std::pair<const char*, const char*> kinds[] = {{"compare-side", "Side by Side"}, {"compare-upright", "Vertical Split"}, {"compare-across", "Horizontal Split"}};
    const float step = S::control + S::controlGap;
    float x = std::max(row.x + step + 4, std::round(pic.x + pic.w / 2 - step * 1.5f));
    for (int i = 0; i < 3; ++i, x += step) {
        if (x + S::control > row.right() - step) break;
        iconButton("cmp:layout:" + std::to_string(i), kinds[i].first, {x, cy, S::control, S::control}, S::smallIcon, c.layout == i ? C::textStrong : C::text, [this, i] {
            m_compare.layout = i;
            m_host.invalidate();
        }, c.layout == i, C::controlRaised);
        m_nextHits.back().tip = shownText(kinds[i].second);
    }
    iconButton("cmp:swap", "compare-swap", {row.right() - S::control, cy, S::control, S::control}, S::smallIcon, C::text, [this] {
        m_compare.swapped = !m_compare.swapped;
        m_host.invalidate();
    });
    m_nextHits.back().tip = shownText("Swap Sides");
}

}  // namespace fd
