// FilmDraft Pro 2027 - the Reference Monitor (board ReferenceMonitor): a second view of the sequence with its own
// playhead, or ganged to the Program or Source monitor, showing the picture (composite or alpha) or the scopes
// (all, vectorscope YUV, waveform luma, RGB parade). Its menu (the settings button, or right-click on the picture)
// is the board's; the footer has its timecode, Fit, the playback resolution, the duration and a scrub bar.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

void Editor::referenceMenu(float x, float y) {
    auto item = [](const char* label, const std::string& cmd, bool checked, bool enabled = true) {
        MenuItem it;
        it.label = label;
        it.command = cmd;
        it.checked = checked;
        it.enabled = enabled;
        return it;
    };
    MenuItem sep;
    sep.separator = true;
    MenuItem res;
    res.label = "Playback Resolution";
    res.submenu = true;
    res.items = {item("Full", "res:1", m_ref.quality == 1.f),     item("1/2", "res:0.5", m_ref.quality == 0.5f),
                 item("1/4", "res:0.25", m_ref.quality == 0.25f),  item("1/8", "res:0.125", m_ref.quality == 0.125f),
                 item("1/16", "res:0.0625", m_ref.quality == 0.0625f)};
    const std::vector<MenuItem> items = {
        item("Gang to Program Monitor", "gang:1", m_ref.gang == 1), item("Gang to Source Monitor", "gang:2", m_ref.gang == 2), sep,
        item("Composite Video", "view:0", m_ref.view == 0), item("Alpha", "view:1", m_ref.view == 1), item("All Scopes", "view:2", m_ref.view == 2),
        item("Vectorscope YUV", "view:3", m_ref.view == 3), item("Waveform Luma", "view:4", m_ref.view == 4), item("RGB Parade", "view:5", m_ref.view == 5),
        sep, item("Show Transport Controls", "transport", m_ref.transport), res};
    const std::string c = menu(items, x, y);
    if (c.rfind("gang:", 0) == 0) {
        const int g = std::stoi(c.substr(5));
        m_ref.gang = m_ref.gang == g ? 0 : g;
    } else if (c.rfind("view:", 0) == 0) m_ref.view = std::stoi(c.substr(5));
    else if (c == "transport") m_ref.transport = !m_ref.transport;
    else if (c.rfind("res:", 0) == 0) m_ref.quality = std::stof(c.substr(4));
    m_ref.renderedAt = -1;
}

void Editor::paintReferenceMonitor(const Rect& b) {
    const bool source = m_ref.gang == 2;
    const double time = m_ref.gang == 1 ? m_position : source ? m_src.position : m_ref.time;
    const double fps = source ? m_src.fps : m_fps;
    const double dur = source ? m_src.duration : m_duration;
    if (m_ref.gang == 0) m_ref.time = std::clamp(m_ref.time, 0.0, std::max(0.0, m_duration));
    const float footer = m_ref.transport ? 76.f : 52.f;
    const Rect pic{b.x, b.y, b.w, std::max(40.f, b.h - footer)};
    // The same line the two monitors print, under its own name: the Reference Monitor is a tab beside Program, so a
    // check that wants the seam next to Source has to be able to find it when this tab is the one showing.
    if (std::getenv("FILMDRAFT_LOG_PANELS"))
        std::fprintf(stderr, "panel picture: ref %g,%g %gx%g panel=%g,%g %gx%g gap=%g gutter=%02X%02X%02X\n", double(pic.x),
                     double(pic.y), double(pic.w), double(pic.h), double(b.x), double(b.y), double(b.w), double(b.h),
                     double(S::panelGutter), int(gutter().r()), int(gutter().g()), int(gutter().b()));
    // The letterbox follows the theme, like every other monitor's: the Source and Program monitors fill their picture
    // with T(C::pasteboard), and this one filled it with a raw #111111. On the dark theme the two are the same
    // colour and the difference is invisible; on the light theme the theme map turns #111111 into #FFFFFF, so this
    // panel alone stayed a black rectangle beside two white ones.
    m_c->fillRect(pic, T(C::pasteboard));
    const Rect inner{pic.x + 6, pic.y + 6, pic.w - 12, pic.h - 12};
    // the picture or the scopes, rendered again when the time, the view or the size changes
    const long long key = std::llround(time * 1000) * 131 + m_ref.view * 7 + static_cast<long long>(inner.w) * 1000003 + static_cast<long long>(inner.h) +
                          static_cast<long long>(m_ref.quality * 100) + (source ? 17 : 0) + (m_dirty ? 1 : 0) + m_frameIndex * 3;
    if (m_project && key != m_ref.renderedAt) {
        m_ref.renderedAt = key;
        m_ref.images.clear();
        auto add = [this](std::vector<std::uint8_t>&& px, int w, int h, bool square) { m_ref.images.push_back({std::move(px), w, h, square}); };
        if (m_ref.view <= 1) {
            std::vector<std::uint8_t> px;
            int w = 0, h = 0;
            if (source) {
                px = pictureBytes(false);
                w = m_src.w;
                h = m_src.h;
            } else if (qd_render_frame(m_project, m_seq, time, m_ref.quality, nullptr, 0, &w, &h) == 1 && w > 0 && h > 0) {
                px.assign(std::size_t(w) * std::size_t(h) * 4, 0);
                if (qd_render_frame(m_project, m_seq, time, m_ref.quality, px.data(), w * 4, &w, &h) != 1) px.clear();
            }
            if (m_ref.view == 1)  // alpha: white where opaque
                for (std::size_t i = 0; i + 3 < px.size(); i += 4) px[i] = px[i + 1] = px[i + 2] = px[i + 3], px[i + 3] = 255;
            if (!px.empty()) add(std::move(px), w, h, false);
        } else {
            std::vector<const char*> kinds;
            if (m_ref.view == 2) kinds = {"vectorscope", "waveform", "parade"};
            else kinds = {m_ref.view == 3 ? "vectorscope" : m_ref.view == 4 ? "waveform" : "parade"};
            const int w = std::max(64, int(inner.w / float(kinds.size())) - 6), h = std::max(64, int(inner.h));
            for (const char* k : kinds) {
                std::vector<std::uint8_t> px(std::size_t(w) * std::size_t(h) * 4, 0);
                if (!source && qd_render_scope(m_project, m_seq, time, k, w, h, px.data(), w * 4) == 1)
                    add(std::move(px), w, h, std::string(k) == "vectorscope");
            }
        }
    }
    Rect near{0, 0, 0, 0};
    if (!m_ref.images.empty()) {
        const float each = (inner.w - 6 * float(m_ref.images.size() - 1)) / float(m_ref.images.size());
        for (std::size_t i = 0; i < m_ref.images.size(); ++i) {
            const auto& im = m_ref.images[i];
            const Rect cell{inner.x + float(i) * (each + 6), inner.y, each, inner.h};
            if (m_ref.view <= 1) {  // a picture, and not a scope: it is looked at as near as the chip says
                const Rect all = lookRect(LookReference, inner, source ? im.w / std::max(0.01f, m_ref.quality) : m_seqW, source ? im.h / std::max(0.01f, m_ref.quality) : m_seqH);
                m_c->pushClip(inner);
                m_c->fillRect(all, C::black);
                m_c->drawImage(im.px.data(), im.w, im.h, im.w * 4, all);
                m_c->popClip();
                near = all;
                continue;
            }
            const double aspect = im.square ? 1.0 : double(im.w) / std::max(1, im.h);
            float w = cell.w, h = float(w / aspect);
            if (h > cell.h) { h = cell.h; w = float(h * aspect); }
            const Rect r{cell.x + (cell.w - w) / 2, cell.y + (cell.h - h) / 2, w, h};
            if (im.square) m_c->fillRect(r, C::black);
            m_c->drawImage(im.px.data(), im.w, im.h, im.w * 4, m_ref.view >= 2 && !im.square ? cell : r);
        }
    }
    // what it shows, over the picture
    const int f = std::max(1, int(std::lround(fps)));
    auto tc = [f, fps](double t) {
        const long long fr = std::llround(std::max(0.0, t) * fps);
        char s[64];
        std::snprintf(s, sizeof s, "%02lld:%02lld:%02lld:%02lld", fr / (3600LL * f), fr / (60LL * f) % 60, fr / f % 60, fr % f);
        return std::string(s);
    };
    std::string shown = source ? m_src.name : m_seqName;
    for (const auto& c : m_clips)
        if (!source && c.track < m_tracks.size() && m_tracks[c.track].video && time >= c.start && time < c.start + c.duration) shown += " · " + c.name;
    // The name shortens first and the timecode keeps its place: in a narrow panel the frame number is the part that is
    // being read, so what is given up is the tail of a long file name, ended in an ellipsis rather than cut at the edge.
    const std::string head = shownText("Reference: ");
    const std::string tail = " · " + tc(time);
    const float room = pic.w - 32 - 32;
    // `shown` shortened to the longest whole characters that fit, with an ellipsis, so a long name is cut between
    // letters rather than at the box's edge: half a glyph is what the board never draws.
    std::string mid = shown;
    const float nameRoom = room - measure(head + tail, 11);
    if (measure(mid, 11) > nameRoom) {
        while (!mid.empty()) {
            std::size_t n = mid.size() - 1;
            while (n > 0 && (static_cast<unsigned char>(mid[n]) & 0xC0) == 0x80) --n;  // back over a whole character
            mid.erase(n);
            if (measure(mid + "\u2026", 11) <= nameRoom) break;
        }
        mid += "\u2026";
    }
    const std::string label = head + mid + tail;
    // The pill is 32 wider than the text (16 px each side). The label mixes Arabic and Latin, and the engine measures
    // the mixed string a little shorter than it lays it out - measured exactly, the last glyph was still cut and the
    // ellipsis took the timecode instead of the name. The slack is what makes the measurement and the layout agree.
    const float lw = std::min(pic.w - 32, std::ceil(measure(label, 11)) + 32);
    m_c->fillRoundRect({pic.x + 16, pic.bottom() - 39, lw, 23}, 3, rgba(0x000000B3));
    // No trimming sign on this line. The ellipsis flag installs one, and DirectWrite trims the line to the layout box
    // in both directions, so a 13 px slot for 11 px text ends in "…" however wide the pill is - which is what took the
    // frame number off the end of this label in every build since it was drawn. The slot is 15 px tall now, and a name
    // that does not fit is shortened by the code above rather than by the engine.
    TextStyle labelStyle;
    labelStyle.size = 11;
    labelStyle.color = T(C::text);
    (void)m_c->text(label, {pic.x + 24, pic.bottom() - 35, lw - 16, 15}, labelStyle);
    auto& ph = hit(pic, "ref:pic");
    ph.right = [this](const Mouse& m) { referenceMenu(m.x, m.y); };
    if (near.w > 0) {
        ph.down = [this](const Mouse& m) {
            if (m_tool != "hand") return;
            startDrag([this, from = m_look[LookReference], x = m.x, y = m.y](const Mouse& mm) {
                m_look[LookReference].dx = from.dx + mm.x - x, m_look[LookReference].dy = from.dy + mm.y - y;
            }, nullptr, Cursor::Move);
        };
        ph.wheel = [this, inner, near](float notches, unsigned mods) {
            if (mods & (ModCtrl | ModAlt)) lookNearer(LookReference, inner, near, notches);
        };
        lookBars(LookReference, inner, near);
    }
    const float y1 = pic.bottom();
    // footer (board C-MonitorFooter): the position timecode is bare text at the width of its own string, 10 px
    // inside the panel; 12 px after it the zoom chip; the resolution chip and the duration are grouped at the right
    // edge, the duration ending 10 px in and the chip 12 px before it. At a narrow panel the gap gives, not the
    // string.
    const char* res = fd::qualityLabel(m_ref.quality);
    const std::string tcPos = tc(time), tcDur = tc(dur);
    const float tcw = measure(tcPos, 12, 400, true), durw = measure(tcDur, 12, 400, true);
    const float durRight = b.right() - 10, chipW = std::max(46.f, std::ceil(measure(res, 11)) + 28), chipX = durRight - durw - 12 - chipW, fitW = std::max(43.f, std::ceil(measure(lookLabel(m_look[LookReference]), 11)) + 28);
    float fitX = b.x + 10 + tcw + 12;
    if (fitX + fitW > chipX - 8) fitX = std::max(b.x + 10 + tcw + 4, chipX - 8 - fitW);
    // Five pixels of slack on the position too: the same measured-box defect, and at the minimum width it showed
    // first - both monitors drew `00:00:00:...`. The text starts at the same place and the gap to Fit is measured
    // from the string, so nothing moves; the box only stops eliding its own content.
    text(tcPos, {b.x + 10, y1 + 7, tcw + 5, 14}, 12, C::accent, 400, 0, true);
    lookChip(LookReference, "ref:fit", {fitX, y1 + 4, fitW, 20});
    dropdown("ref:res", {chipX, y1 + 4, chipW, 20}, res, [this, chipX, y1] { referenceMenu(chipX, y1 + 26); });
    // Four pixels of slack, for the same reason as the program monitor's row: a box exactly as wide as the measured
    // string elides it. The right edge does not move.
    text(tcDur, {durRight - durw - 4, y1 + 7, durw + 4, 14}, 12, C::text, 400, 2, true);
    // the scrub bar (its own playhead when not ganged)
    const Rect bar{b.x + 10, y1 + 30, b.w - 20, 12};
    m_c->fillRect({bar.x, bar.y + 4, bar.w, 2}, T(C::sliderTrack));
    const float px = m_c->onPixel(bar.x + float(dur > 0 ? time / dur : 0) * bar.w);
    m_c->fillPolygon({{px - 4, bar.y}, {px + 4, bar.y}, {px + 4, bar.y + 6}, {px, bar.y + 10}, {px - 4, bar.y + 6}}, T(C::accent));
    if (m_ref.gang == 0) {
        auto& sh = hit({bar.x, bar.y - 4, bar.w, bar.h + 8}, "ref:scrub", Cursor::SizeWE);
        sh.down = [this, bar](const Mouse& m) {
            auto set = [this, bar](const Mouse& mm) {
                m_ref.time = std::clamp(double(mm.x - bar.x) / bar.w, 0.0, 1.0) * m_duration;
                m_host.invalidate();
            };
            set(m);
            startDrag(set, nullptr, Cursor::SizeWE);
        };
    }
    iconButton("ref:settings", "wrench", {b.right() - 30, y1 + 30, 22, 22}, 12, C::textMuted, [this, b, y1] { referenceMenu(b.right() - 230, y1 + 52); });
    if (m_ref.transport && m_ref.gang == 0) {  // step and jump with its own playhead
        const float ty = y1 + 50, cx = b.x + b.w / 2;
        const double frame = 1.0 / std::max(1.0, m_fps);
        iconButton("ref:start", "go-in", {cx - 52, ty, 20, 20}, 12, C::text, [this] { m_ref.time = 0; });
        iconButton("ref:back", "step-back", {cx - 26, ty, 20, 20}, 12, C::text, [this, frame] { m_ref.time = std::max(0.0, m_ref.time - frame); });
        iconButton("ref:fwd", "step-fwd", {cx + 6, ty, 20, 20}, 12, C::text, [this, frame] { m_ref.time = std::min(m_duration, m_ref.time + frame); });
        iconButton("ref:end", "go-out", {cx + 32, ty, 20, 20}, 12, C::text, [this] { m_ref.time = m_duration; });
    }
}

}  // namespace fd
