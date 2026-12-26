// Music made to fit: the Remix tool, Essential Sound > Duration, and the seams of a remixed clip on the timeline.
#include <algorithm>
#include <cmath>
#include <set>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::string timecode(double seconds, double fps);  // Panels.cpp

bool Editor::canRemix(const ClipView& c) const {
    return c.track < m_tracks.size() && !m_tracks[c.track].video && !m_tracks[c.track].locked && c.kind == "media" && !c.media.empty() && !c.reverse && !c.remapped;
}

// `start` at 0 or later: the end stays, and the clip begins there or as near to it as the music allows.
void Editor::remixClip(qd_id clip, double seconds, double segments, double variations, double start) {
    if (m_rendering || m_exporting || !m_project) return;
    const auto was = std::ranges::find(m_clips, clip, &ClipView::id);
    if (was == m_clips.end() || !canRemix(*was)) return;
    const double end = was->start + was->duration;
    const auto make = [this, clip, seconds, segments, variations, start, end] {
        int ok = 0;
        {
            const Step one(*this);
            ok = qd_clip_remix(m_project, m_seq, clip, seconds, segments, variations);
            if (ok == 1 && start >= 0) {
                const Json now = clipJson(clip);
                double at = end - now.at("duration").asNumber();
                for (const auto& c : m_clips)  // a little longer than asked for: not over the clip before it
                    if (const auto here = std::ranges::find(m_clips, clip, &ClipView::id); here != m_clips.end() && c.track == here->track && c.id != clip && c.start < here->start) at = std::max(at, c.start + c.duration);
                qd_clip_move(m_project, m_seq, clip, std::max(0.0, at), 0);
            }
        }
        if (ok != 1) m_host.ask("Remix", qd_last_error(), 1);
        edited();
    };
    if (qd_remix_listen(m_project, m_seq, clip, 1, nullptr, nullptr) == 1) return make();
    runWork("Remix", was->name, [this, p = m_project, seq = m_seq, clip](const std::function<void(double)>& tell) {
        struct Told { Editor* ed; const std::function<void(double)>* tell; } told{this, &tell};
        const auto pass = [](double v, void* user) {
            const auto* t = static_cast<const Told*>(user);
            (*t->tell)(v);
            return t->ed->m_workCancel ? 0 : 1;
        };
        return qd_remix_listen(p, seq, clip, 0, pass, &told) == 1 ? std::string() : std::string(qd_last_error());
    }, [this, make](const std::string& why) {
        if (why.empty()) return make();
        if (!m_workCancel) (void)m_host.ask("Remix", why, 1);
        edited();
    });
}

float Editor::remixRows(const Rect& b, float y, float sliderX, float sliderW) {
    const auto it = std::ranges::find_if(m_clips, [this](const ClipView& c) { return m_selected.count(c.id) && canRemix(c); });
    if (it == m_clips.end()) return y;
    const ClipView& c = *it;
    const Json now = m_soundInfo.at("remix");
    const bool remixed = now.isObject(), stretch = !remixed && m_remixStretch, busy = m_rendering || m_exporting;
    const double segments = now.at("segments").asNumber(m_remixSegments), variations = now.at("variations").asNumber(m_remixVariations), rate = std::max(1.0, m_fps);
    const float x = b.x + 26;

    text("Method", {x, y + 5, sliderX - x - 6, 14}, 12, C::textMuted);
    int method = stretch ? 1 : 0;
    choiceField("es:remix:method", {sliderX, y, b.right() - 12 - sliderX, 24}, {"Remix", "Stretch"}, method, [this, id = c.id, remixed](int i) {
        m_remixStretch = i == 1;
        if (m_remixStretch && remixed) qd_clip_remix_revert(m_project, m_seq, id), edited();
    });
    y += 32;

    const double target = m_drag && m_remixWanted > 0 ? m_remixWanted : remixed ? now.at("wanted").asNumber(c.duration) : c.duration;
    text("Target Duration", {x, y + 3, sliderX - x - 6, 14}, 12, C::textMuted);
    timeCell("es:remix:target", sliderX, y + 10, 12, timecode(target, m_fps), target, 6 * 3600, rate, [this, id = c.id, stretch, segments, variations, whole = c.duration * std::fabs(c.speed)](double s) {
        if (s < 1 / std::max(1.0, m_fps)) return;
        if (m_drag) {  // still pulled: made when it is let go
            if (std::exchange(m_remixWanted, s) > 0) return;
            m_drag->up = [this, id, stretch, segments, variations, whole, was = std::move(m_drag->up)](const Mouse& m) {
                const double wanted = std::exchange(m_remixWanted, 0.0);
                if (wanted > 0) fitSound(id, wanted, stretch, segments, variations, whole);
                else if (was) was(m);
            };
            return;
        }
        fitSound(id, s, stretch, segments, variations, whole);
    });
    y += 26;
    if (stretch) return y + 6;

    if (remixed) {
        text("Remixed Length", {x, y + 1, sliderX - x - 6, 14}, 12, C::textMuted);
        ownText(timecode(now.at("seconds").asNumber() / std::max(1e-6, std::fabs(c.speed)), m_fps), {sliderX, y + 1, b.right() - 12 - sliderX, 14}, 12, C::text, 400, 0, true);
        y += 26;
    }
    struct Row { const char* label; const char* id; double value; bool first; };
    for (const Row& row : {Row{"Segments", "es:remix:segments", segments, true}, Row{"Variations", "es:remix:variations", variations, false}}) {
        const float cy = y + 8;
        const double shown = m_drag && m_remixPull.first == row.id ? m_remixPull.second : row.value;
        text(row.label, {x, y + 1, sliderX - x - 6, 14}, 12, C::textMuted);
        sliderMark(row.id, sliderX, sliderX + sliderW, cy, shown, !busy);
        char s[16];
        std::snprintf(s, sizeof s, "%.1f", shown * 10);
        text(s, {sliderX + sliderW + 8, y + 1, 58, 14}, 11.5f, C::accent, 400, 2, true);
        const auto put = [this, id = c.id, remixed, target, segments, variations, first = row.first](double v) {
            (first ? m_remixSegments : m_remixVariations) = float(v);
            if (remixed) remixClip(id, target, first ? v : segments, first ? variations : v);
            m_host.invalidate();
        };
        auto& h = hit({sliderX - 7, cy - 9, sliderW + 14, 18}, row.id, busy ? Cursor::Arrow : Cursor::Hand);
        if (!busy) {
            h.down = [this, put, id = std::string(row.id), sliderX, sliderW](const Mouse& m) {
                const auto set = [this, id, sliderX, sliderW](const Mouse& mm) { m_remixPull = {id, std::clamp(double(mm.x - sliderX) / sliderW, 0.0, 1.0)}, m_host.invalidate(); };
                startDrag(set, [this, put](const Mouse&) { put(std::exchange(m_remixPull, {}).second); }, Cursor::Hand);
                set(m);
            };
            h.dbl = [put](const Mouse&) { put(0.5); };
        }
        y += 26;
    }
    if (remixed) {
        dialogButton("es:remix:revert", {x, y + 2, 110, 24}, "Revert Remix", false, busy ? std::function<void()>() : [this] { command("Revert Remix"); });
        y += 34;
    }
    return y + 6;
}

// Made to last that long: other beats, or another speed.
void Editor::fitSound(qd_id clip, double seconds, bool stretch, double segments, double variations, double whole) {
    if (!stretch) return remixClip(clip, seconds, segments, variations);
    if (qd_clip_set_speed(m_project, m_seq, clip, 100 * whole / seconds, 0, 1, 0) != 1) m_host.ask("Stretch", qd_last_error(), 1);
    edited();
}

// Where one piece of a remix meets the next, a line with teeth.
void Editor::paintSeams(const ClipView& c, const Rect& r, Color ink) {
    const double speed = std::max(1e-6, std::fabs(c.speed));
    for (std::size_t i = 1; i < c.pieces.size(); ++i) {
        const double t = (c.pieces[i].first - c.sourceIn) / speed;
        if (t <= 0 || t >= c.duration) continue;
        const float x = r.x + float((c.reverse ? c.duration - t : t) * m_pxPerSec);
        if (x < m_tlArea.x - 4 || x > m_tlArea.right() + 4) continue;
        std::vector<Canvas::Point> teeth;
        float side = -2.5f;
        for (float y = r.y; y < r.bottom(); y += 5, side = -side) teeth.push_back({x + side, y});
        for (std::size_t k = teeth.size(); k-- > 0;) teeth.push_back({teeth[k].x + 1.5f, teeth[k].y});
        m_c->fillPolygon(teeth, ink);
    }
}

}  // namespace fd
