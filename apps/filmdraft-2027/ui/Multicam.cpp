// FilmDraft Pro 2027 - Multi-Camera View in the Program monitor (board Multicam). The angles are the sequence's
// video tracks that hold clips (V1 = angle 1): each is drawn alone on the left (qd_render_track_frame), the
// program on the right. Clicking an angle or pressing its number shows that angle for the whole shot
// under the playhead (qd_sequence_set_angle); with Ctrl it cuts there and shows it from the playhead on
// (qd_sequence_switch_angle), and so does every press while playing with Multi-Camera Record on, which the footer says. The angle on screen at the playhead has a white label.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

namespace {
std::string tcOf(double seconds, double fps) {
    const int f = std::max(1, int(std::lround(fps)));
    const long long fr = std::llround(std::max(0.0, seconds) * fps);
    char s[64];
    std::snprintf(s, sizeof s, "%02lld:%02lld:%02lld:%02lld", fr / (3600LL * f), fr / (60LL * f) % 60, fr / f % 60, fr % f);
    return s;
}
}  // namespace

std::vector<std::size_t> Editor::cameraAngles() const {
    std::vector<std::size_t> out;
    for (std::size_t t = 0; t < m_tracks.size() && out.size() < 9; ++t)
        if (m_tracks[t].video && std::any_of(m_clips.begin(), m_clips.end(), [t](const ClipView& c) { return c.track == t; }))
            out.push_back(t);
    return out;
}

int Editor::activeAngle() const {
    const auto angles = cameraAngles();
    int active = -1;  // the topmost angle whose clip at the playhead is enabled (what the program shows)
    for (std::size_t i = 0; i < angles.size(); ++i)
        for (const auto& c : m_clips)
            if (c.track == angles[i] && c.enabled && m_position >= c.start && m_position < c.start + c.duration) active = int(i);
    return active;
}

// Stopped, the whole shot under the playhead changes its angle; `cut` (Ctrl) or playing with the record button on, it changes
// from the playhead on.
bool Editor::switchCamera(int index, bool cut) {
    const auto angles = cameraAngles();
    if (!m_project || index < 0 || std::size_t(index) >= angles.size()) return false;
    std::vector<qd_id> ids;
    ids.reserve(angles.size());
    for (std::size_t t : angles) ids.push_back(m_tracks[t].id);
    const bool live = m_multicam.record && m_pb && qd_playback_is_playing(m_pb);
    if ((cut || live ? qd_sequence_switch_angle : qd_sequence_set_angle)(m_project, m_seq, ids.data(), int(ids.size()), ids[std::size_t(index)], m_position) != 1) return false;
    m_dirty = true;
    m_multicam.renderedAt = -1;
    refresh();
    return true;
}

void Editor::paintMulticam(const Rect& b) {
    const auto angles = cameraAngles();
    const int n = int(angles.size());
    const int cols = n <= 1 ? 1 : n <= 4 ? 2 : 3, rows = std::max(1, (n + cols - 1) / cols);
    const float footer = 30.f;
    m_c->fillRect({b.x, b.y, b.w, b.h - footer}, T(C::pasteboard));
    // left: the angles (board: 2 x 2 cells of 230 x 130 with 6 px between, from 14,46); right: the program
    const float gridW = std::min(b.w * 0.44f, (b.h - footer - 20) * 16.f / 9.f * float(cols) / float(rows));
    const Rect grid{b.x + 14, b.y + 14, gridW, b.h - footer - 28};
    const float cw = (grid.w - 6 * float(cols - 1)) / float(cols);
    const float ch = std::min(cw * float(m_seqH) / float(std::max(1, m_seqW)), (grid.h - 6 * float(rows - 1)) / float(rows));
    const long long key = std::llround(m_position * m_fps) * 31 + static_cast<long long>(cw) * 7919 + n + (m_dirty ? 1 : 0) +
                          static_cast<long long>(m_clips.size()) * 104729;
    if (key != m_multicam.renderedAt) {
        m_multicam.renderedAt = key;
        m_multicam.frames.assign(std::size_t(n), {});
        for (int i = 0; i < n; ++i) {
            int w = 0, h = 0;
            const float q = std::clamp(cw / float(std::max(1, m_seqW)), 0.05f, 1.f);
            const qd_id track = m_tracks[angles[std::size_t(i)]].id;
            if (qd_render_track_frame(m_project, m_seq, track, m_position, q, nullptr, 0, &w, &h) != 1 || w <= 0 || h <= 0) continue;
            auto& f = m_multicam.frames[std::size_t(i)];
            f.px.assign(std::size_t(w) * std::size_t(h) * 4, 0);
            if (qd_render_track_frame(m_project, m_seq, track, m_position, q, f.px.data(), w * 4, &w, &h) != 1) f.px.clear();
            f.w = w;
            f.h = h;
        }
    }
    const int active = activeAngle();
    for (int i = 0; i < n; ++i) {
        const Rect cell{grid.x + float(i % cols) * (cw + 6), grid.y + float(i / cols) * (ch + 6), cw, ch};
        m_c->fillRect(cell, T(C::black));
        const auto& f = m_multicam.frames[std::size_t(i)];
        if (!f.px.empty()) m_c->drawImage(f.px.data(), f.w, f.h, f.w * 4, cell);
        // the label: "1 · Wide" (the clip's name at the playhead), white on the angle the program shows
        std::string name = m_tracks[angles[std::size_t(i)]].label;
        for (const auto& c : m_clips)
            if (c.track == angles[std::size_t(i)] && m_position >= c.start && m_position < c.start + c.duration) name = c.name;
        const std::string label = std::to_string(i + 1) + " · " + name;
        const float lw = std::min(cell.w - 12, measure(label, 11) + 12);
        m_c->fillRoundRect({cell.x + 6, cell.bottom() - 24, lw, 18}, 3, rgba(0x000000B3));
        text(label, {cell.x + 12, cell.bottom() - 22, lw - 12, 13}, 11, i == active ? rgb(0xFFFFFF) : C::text);
        if (i == active) m_c->strokeRect(cell, 1.5f, T(C::accent));
        auto& h = hit(cell, "mc:" + std::to_string(i), Cursor::Hand);
        h.down = [this, i](const Mouse& m) { switchCamera(i, m.mods & ModCtrl); };
        h.tip = "Camera " + std::to_string(i + 1);
        h.tipKeys = std::to_string(i + 1);
        h.tipBody = shownText("Ctrl cuts here; while playing with the record button on, every press is a cut");
    }
    if (n == 0)
        text("Stack the camera angles on video tracks V1, V2, … to switch between them here",
             {grid.x, grid.y + grid.h / 2 - 8, grid.w, 16}, 12, C::textOff, 400, 1);
    // the program, as in the normal view
    const Rect prog{grid.right() + 14, b.y + 14, b.right() - grid.right() - 28, b.h - footer - 28};
    const double aspect = double(m_seqW) / std::max(1, m_seqH);
    float pw = prog.w, ph = float(pw / aspect);
    if (ph > prog.h) { ph = prog.h; pw = float(ph * aspect); }
    const Rect pr{prog.x, prog.y, pw, ph};
    m_c->fillRect(pr, T(C::black));
    if (m_pb) {
        int w = 0, h = 0;
        if (qd_playback_frame(m_pb, nullptr, 0, &w, &h) >= 0 && w > 0 && h > 0) {
            if (w != m_frameW || h != m_frameH || m_frame.empty()) m_frame.assign(std::size_t(w) * std::size_t(h) * 4, 0);
            m_frameW = w;
            m_frameH = h;
            m_frameIndex = qd_playback_frame(m_pb, m_frame.data(), w * 4, &w, &h);
        }
        if (!m_frame.empty() && m_frameIndex >= 0) m_c->drawImage(m_frame.data(), m_frameW, m_frameH, m_frameW * 4, pr);
    }
    auto& h = hit(pr, "mc:program");
    h.dbl = [this](const Mouse&) { togglePlay(); };
    // footer: timecode (amber), "Recording cuts" (red, while playing), duration
    const float fy = b.bottom() - footer + 8;
    text(tcOf(m_position, m_fps), {pr.x, fy, 90, 14}, 12, C::accent, 400, 0, true);
    if (m_multicam.record && m_pb && qd_playback_is_playing(m_pb) && n > 0) {
        const std::string rec = "Recording cuts · press 1–" + std::to_string(n);
        const float rw = measure(rec, 11.5f);
        const float rx = pr.x + pr.w / 2 - rw / 2;
        m_c->fillRoundRect({rx - 14, fy + 3, 8, 8}, 4, rgb(0xE5484D));
        text(rec, {rx, fy, rw + 2, 14}, 11.5f, rgb(0xE5484D));
    }
    text(tcOf(m_duration, m_fps), {pr.right() - 90, fy, 90, 14}, 12, C::text, 400, 2, true);
}

}  // namespace fd
