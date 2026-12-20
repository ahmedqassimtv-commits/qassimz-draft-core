// FilmDraft Pro 2027 - the Reference Monitor (board ReferenceMonitor): a second view of the sequence with its own
// playhead, or ganged to the Program or Source monitor, showing the picture (composite or alpha) or the scopes
// (all, vectorscope YUV, waveform luma, RGB parade). Its menu (the settings button, or right-click on the picture)
// is the board's; the footer has its timecode, Fit, the playback resolution, the duration and a scrub bar.
#include <algorithm>
#include <cmath>
#include <cstdio>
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
    m_c->fillRect(pic, rgb(0x111111));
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
                px = m_src.frame;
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
    if (!m_ref.images.empty()) {
        const float each = (inner.w - 6 * float(m_ref.images.size() - 1)) / float(m_ref.images.size());
        for (std::size_t i = 0; i < m_ref.images.size(); ++i) {
            const auto& im = m_ref.images[i];
            const Rect cell{inner.x + float(i) * (each + 6), inner.y, each, inner.h};
            const double aspect = im.square ? 1.0 : m_ref.view <= 1 && !source ? double(m_seqW) / std::max(1, m_seqH) : double(im.w) / std::max(1, im.h);
            float w = cell.w, h = float(w / aspect);
            if (h > cell.h) { h = cell.h; w = float(h * aspect); }
            const Rect r{cell.x + (cell.w - w) / 2, cell.y + (cell.h - h) / 2, w, h};
            if (m_ref.view <= 1 || im.square) m_c->fillRect(r, C::black);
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
    // This is the one line in the interface that asks for trimming, and it asks because of where it is drawn: the pill
    // sits over the monitor's picture, which can be narrower than the label, and the panel clips what leaves it. A
    // dot-dot-dot at that edge says "there is more" where a hard cut looks like a broken letter. Trimming is safe here
    // now that the canvas lays a single line out in its font's line height: it used to trim vertically as well, which
    // is what took the frame number off this label in every build before this one.
    TextStyle labelStyle;
    labelStyle.size = 11;
    labelStyle.color = T(C::text);
    labelStyle.ellipsis = true;
    (void)m_c->text(label, {pic.x + 24, pic.bottom() - 35, lw - 16, 15}, labelStyle);
    auto& ph = hit(pic, "ref:pic");
    ph.right = [this](const Mouse& m) { referenceMenu(m.x, m.y); };
    // footer: timecode, Fit, resolution, settings, duration
    const float y1 = pic.bottom();
    text(tc(time), {b.x + 10, y1 + 7, 80, 14}, 12, C::accent, 400, 0, true);
    dropdown("ref:fit", {b.x + 91, y1 + 4, 43, 20}, "Fit", nullptr);
    const char* res = fd::qualityLabel(m_ref.quality);
    dropdown("ref:res", {b.right() - 167, y1 + 4, 46, 20}, res, [this, b, y1] { referenceMenu(b.right() - 167, y1 + 26); });
    text(tc(dur), {b.right() - 82, y1 + 7, 74, 14}, 12, C::text, 400, 2, true);
    // the scrub bar (its own playhead when not ganged)
    const Rect bar{b.x + 10, y1 + 30, b.w - 20, 12};
    m_c->fillRect({bar.x, bar.y + 4, bar.w, 2}, T(C::sliderTrack));
    const float px = bar.x + float(dur > 0 ? time / dur : 0) * bar.w;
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
