// FilmDraft Pro 2027 - Trim Mode in the Program monitor (board TrimMode): the edit nearest the playhead on the
// targeted video track, the outgoing clip's last frame on the left (amber) and the incoming clip's first frame on
// the right (teal), each with its timecode and how far it has moved; one frame or the large offset either way and Roll or Ripple.
// Dragging the left picture trims the outgoing clip, the right the incoming one, between them rolls the edit.
// The trims are the engine's ripple and roll edits (undoable). Esc or Trim Edit again leaves.
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <string>

#include "Editor.h"
#include "TimeCode.h"
#include "Style.h"

namespace fd {
using namespace draftui;

namespace {
std::string tcOfFrames(long long frames, double fps) { return timeCode(frames, fps, dropsFrames()); }
}  // namespace

// The edit nearest the playhead: two clips on one video track where one ends and the next starts.
bool Editor::findTrimEdit() {
    m_trim.out = m_trim.in = 0;
    double best = 1e18;
    for (const auto& a : m_clips) {
        if (a.track >= m_tracks.size() || !m_tracks[a.track].video || m_tracks[a.track].locked) continue;
        for (const auto& b : m_clips) {
            if (b.track != a.track || b.id == a.id || std::abs(a.start + a.duration - b.start) > 0.5 / std::max(1.0, m_fps)) continue;
            const double d = std::abs(b.start - m_position);
            if (d < best) {
                best = d;
                m_trim.out = a.id;
                m_trim.in = b.id;
                m_trim.edit = b.start;
            }
        }
    }
    return m_trim.out != 0;
}

// The seconds before the edit and after it, or before and after the playhead when Preferences > Trim says so.
std::pair<double, double> Editor::trimLoopRange() const {
    const double before = std::max(0.5, std::atof(prefString("Playback", "Preroll", "2").c_str())), after = std::max(0.5, std::atof(prefString("Playback", "Postroll", "2").c_str()));
    const double at = prefBool("Trim", kLoopAtPlayhead, false) ? (m_trim.loops ? m_trim.loopAt : m_position) : m_trim.edit;
    return {std::max(0.0, at - before), std::min(m_duration, at + after)};
}

// That stretch again and again, while the edit is trimmed.
void Editor::loopTrim(bool on) {
    if (!m_pb || m_trim.loops == on) return;
    if (on) m_trim.loopAt = m_position;
    m_trim.loops = on;
    if (on) {
        const auto [from, to] = trimLoopRange();
        qd_playback_set_range(m_pb, from, to);
        qd_playback_set_loop(m_pb, 1);
        seek(from);
        qd_playback_play(m_pb, 1.0);
    } else {
        qd_playback_pause(m_pb);
        qd_playback_set_range(m_pb, m_in, m_out);
        qd_playback_set_loop(m_pb, shows("Loop", false) ? 1 : 0);
        seek(m_trim.edit);
    }
    m_host.invalidate();
}

void Editor::toggleTrimMode() {
    if (m_trim.active) {
        loopTrim(false);
        m_trim.active = false;
        m_host.invalidate();
        return;
    }
    if (!m_project || !findTrimEdit()) {
        m_host.ask("Trim Edit", "There is no edit between two clips on a video track to trim.", 1);
        return;
    }
    m_trim.active = true;
    m_trim.shiftOut = m_trim.shiftIn = 0;
    seek(m_trim.edit);
    m_host.invalidate();
}

// A ripple trim, with what lies across it on the other sync-locked tracks as Preferences > Trim says.
int Editor::rippleClip(qd_id clip, int edge, double delta) {
    qd_set_ripple_overlap(m_project, prefBool("Trim", kRippleCuts, false) ? 2 : prefBool("Trim", kRippleShifts, false) ? 1 : 0);
    return qd_clip_ripple_trim(m_project, m_seq, clip, edge, delta);
}

// Moves the edit by `frames`: the side chosen (outgoing, incoming) rippled, or both rolled.
void Editor::trimBy(int frames, int side) {
    if (!m_trim.active || frames == 0) return;
    const double d = frames / std::max(1.0, m_fps);
    int ok = 0;
    if (m_trim.roll || side == 2) {
        ok = qd_clip_roll(m_project, m_seq, m_trim.out, 1, d);
        if (ok) { m_trim.shiftOut += frames; m_trim.shiftIn += frames; m_trim.edit += d; }
    } else if (side == 0) {
        ok = rippleClip(m_trim.out, 1, d);
        if (ok) { m_trim.shiftOut += frames; m_trim.edit += d; }
    } else {
        ok = rippleClip(m_trim.in, 0, d);
        if (ok) m_trim.shiftIn += frames;
    }
    if (!ok) return say(shownText("Trim media limit reached"));  // no media beyond the clip's end: the edit stays
    edited();
    if (m_trim.loops) {  // the edit is elsewhere now, and so is the stretch round it; one round the playhead stays
        const auto [from, to] = trimLoopRange();
        qd_playback_set_range(m_pb, from, to);
        seek(from);
        qd_playback_play(m_pb, 1.0);
    }
    else seek(m_trim.edit);
}

void Editor::paintTrimMode(const Rect& b) {
    // the edit may have moved (undo): find the two clips again
    bool still = false;
    for (const auto& c : m_clips)
        if (c.id == m_trim.in) { m_trim.edit = c.start; still = true; }
    if (!still && !findTrimEdit()) { m_trim.active = false; return; }
    const Rect pic{b.x, b.y, b.w, std::max(40.f, b.h - S::monitorFooter)};
    m_c->fillRect(pic, T(C::pasteboard));
    const float half = (pic.w - 18) / 2;
    const Rect left{pic.x + 6, pic.y + 30, half, pic.h - 76}, right{pic.x + 12 + half, pic.y + 30, half, pic.h - 76};
    const double frame = 1.0 / std::max(1.0, m_fps);
    auto picture = [&](const Rect& r, double time, std::vector<std::uint8_t>& px, int& pw, int& ph, double& at) {
        m_c->fillRect(r, C::black);
        if (std::abs(at - time) > 1e-9 || px.empty()) {
            at = time;
            int w = 0, h = 0;
            if (qd_render_frame(m_project, m_seq, time, 0.5f, nullptr, 0, &w, &h) == 1 && w > 0 && h > 0) {
                px.assign(std::size_t(w) * std::size_t(h) * 4, 0);
                pw = w;
                ph = h;
                if (qd_render_frame(m_project, m_seq, time, 0.5f, px.data(), w * 4, &w, &h) != 1) px.clear();
            } else {
                px.clear();
            }
        }
        if (px.empty()) return;
        const double aspect = double(pw) / std::max(1, ph);
        float w = r.w, h = float(w / aspect);
        if (h > r.h) { h = r.h; w = float(h * aspect); }
        m_c->drawImage(px.data(), pw, ph, pw * 4, {r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h});
    };
    if (m_trim.loops && playing()) {  // the edit as it plays, over the two pictures
        takePicture(true);
        const Rect whole = lookRect(LookProgram, {left.x, left.y, right.right() - left.x, left.h}, m_seqW, m_seqH);
        m_c->fillRect({left.x, left.y, right.right() - left.x, left.h}, C::black);
        drawPicture(true, whole);
    } else {
    if (m_dirty) m_trim.outAt = m_trim.inAt = -1;  // the sequence changed: the pictures again
    picture(left, std::max(0.0, m_trim.edit - frame), m_trim.outPx, m_trim.outW, m_trim.outH, m_trim.outAt);
    picture(right, m_trim.edit, m_trim.inPx, m_trim.inW, m_trim.inH, m_trim.inAt);
    }
    const Color teal = rgb(0x2EC4B0);
    text("Outgoing", {left.x + 20, pic.y + 9, 120, 13}, 11, C::accent);
    text("Incoming", {right.x + 10, pic.y + 9, 120, 13}, 11, teal);
    const long long editFrame = std::llround(m_trim.edit * m_fps);
    text(tcOfFrames(editFrame - 1, m_fps), {left.x + 6, left.bottom() + 10, 120, 14}, 12, C::accent, 400, 0, true);
    char s[32];
    std::snprintf(s, sizeof s, "Shift %s%d", m_trim.shiftOut > 0 ? "+" : m_trim.shiftOut < 0 ? "\xE2\x88\x92" : "+", std::abs(m_trim.shiftOut));
    text(s, {left.right() - 90, left.bottom() + 10, 84, 13}, 11, C::textMuted, 400, 2);
    text(tcOfFrames(editFrame, m_fps), {right.x, right.bottom() + 10, 120, 14}, 12, teal, 400, 0, true);
    std::snprintf(s, sizeof s, "Shift %s%d", m_trim.shiftIn > 0 ? "+" : m_trim.shiftIn < 0 ? "\xE2\x88\x92" : "+", std::abs(m_trim.shiftIn));
    text(s, {right.right() - 90, right.bottom() + 10, 84, 13}, 11, C::textMuted, 400, 2);
    // dragging: left trims the outgoing clip, right the incoming one, the seam between them rolls (4 px a frame)
    auto drag = [this](int side) {
        return [this, side](const Mouse& m) {
            const float x0 = m.x;
            startDrag([this, side, x0](const Mouse& mm) {
                const int want = int(std::lround((mm.x - x0) / 4));
                const int done = side == 1 ? m_trim.shiftIn - m_trim.dragBase : m_trim.shiftOut - m_trim.dragBase;
                if (want != done) trimBy(want - done, side);
            }, nullptr, Cursor::SizeWE);
            m_trim.dragBase = side == 1 ? m_trim.shiftIn : m_trim.shiftOut;
            if (side != 2) m_trim.side = side;  // the buttons trim the side last touched
        };
    };
    hit(left, "trim:out", Cursor::SizeWE).down = drag(0);
    hit(right, "trim:in", Cursor::SizeWE).down = drag(1);
    hit({left.right() - 4, left.y, right.x - left.right() + 8, left.h}, "trim:roll", Cursor::SizeWE).down = drag(2);
    // the buttons: a frame or many, back and forth, then Roll and Ripple (which edit the buttons make)
    const float by = pic.bottom() + 6;
    struct Btn {
        std::string label;
        int frames;
    };
    const int many = manyFrames("Trim", "Large trim offset");  // the outer two go by as many as Preferences > Trim says
    const Btn btns[] = {{"\xE2\x88\x92" + std::to_string(many), -many}, {"\xE2\x88\x92" "1", -1}, {"+1", 1}, {"+" + std::to_string(many), many}};
    float bx = b.x + b.w / 2 - 206;
    for (const auto& bt : btns) {
        const Rect r{bx, by, 40, 22};
        m_c->fillRoundRect(r, 4, T(lit(std::string("trim:") + bt.label, C::controlRaised, C::control)));
        text(bt.label, r, 11, C::text, 400, 1);
        const int f = bt.frames;
        hit(r, std::string("trim:") + bt.label).down = [this, f](const Mouse&) { trimBy(f, m_trim.side); };
        bx += 48;
    }
    // between them, as beside the picture: the usual transition on this edit, and the edit played round and round
    {
        const Rect mix{bx, by, 30, 22}, turn{bx + 36, by, 30, 22};
        iconButton("trim:transition", "transition", mix, 14, C::text, [this] {
            if (putTransition(m_trim.in, defaultTransition(false)) == 1) edited();
            else say(std::string(qd_last_error()));
        });
        m_nextHits.back().tip = shownText("Apply Default Transitions to Selection");
        iconButton("trim:loop", m_trim.loops ? "pause" : "play-around", turn, 14, C::text, [this] { loopTrim(!m_trim.loops); }, m_trim.loops, C::controlRaised);
        m_nextHits.back().tip = shownText(m_trim.loops ? "Stop" : "Play the edit in a loop");
        bx += 72;
    }
    bx += 10;
    for (int i = 0; i < 2; ++i) {
        const bool on = (i == 0) == m_trim.roll;
        const Rect r{bx, by, i == 0 ? 46.f : 56.f, 22};
        m_c->fillRoundRect(r, 4, T(on ? C::accent : C::control));
        text(i == 0 ? "Roll" : "Ripple", r, 11, on ? C::onAccent : C::text, on ? 600 : 400, 1);
        hit(r, i == 0 ? "trim:mode:roll" : "trim:mode:ripple").down = [this, i](const Mouse&) { m_trim.roll = i == 0; };
        bx += r.w + 8;
    }
    text("Drag the left image to trim the outgoing clip, the right image the incoming clip, the middle to roll. Esc leaves.",
         {b.x + 10, by + 33, b.w - 20, 14}, 11.5f, C::textMuted, 400, 1);
}

}  // namespace fd
