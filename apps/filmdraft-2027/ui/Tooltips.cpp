// FilmDraft Pro 2027 - tooltips (board Tooltips): after 600 ms over a control that has one (0 ms when moving from
// one shown tooltip to its neighbour), below the control with a 6 px gap, flipped above near the window's edge,
// at most 280 wide: a title, its keys in a chip, a line of description, or why it is disabled in amber. Clips in
// the timeline show their times, speed and effects. Off with Preferences › General › Show tool tips, except the
// reason a control is disabled.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
std::string tcText(double seconds, double fps) {
    const int f = std::max(1, int(std::lround(fps)));
    const long long frames = std::llround(std::max(0.0, seconds) * fps);
    char b[64];
    std::snprintf(b, sizeof b, "%02lld:%02lld:%02lld:%02lld", frames / (3600LL * f), frames / (60LL * f) % 60, frames / f % 60, frames % f);
    return b;
}
}  // namespace

void Editor::paintTooltip(float w, float h) {
    if (!m_tipShown || m_hover.empty() || m_drag || m_openBar >= 0) return m_flow.forget("tooltip");
    const Hit* hov = nullptr;
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it)
        if (it->id == m_hover && under(*it, m_mouse.x, m_mouse.y)) {
            hov = &*it;
            break;
        }
    if (!hov) return;
    std::string title = hov->tip, keys = hov->tipKeys, why = hov->tipWhy;
    std::vector<std::string> lines;
    if (!hov->tipBody.empty()) lines.push_back(hov->tipBody);
    Rect anchor = hov->r;
    // a clip under the pointer in the timeline: its name, times, speed and effects
    if (hov->id == "tl:clips") {
        const double at = xToTime(m_mouse.x);
        for (const auto& c : m_clips) {
            if (c.track >= m_tracks.size()) continue;  // a clip whose track outlived it
            const TrackView& t = m_tracks[c.track];
            const float ty = m_tlArea.y + t.y;
            if (m_mouse.y < ty || m_mouse.y >= ty + t.h || at < c.start || at >= c.start + c.duration) continue;
            title = c.name;
            lines.push_back("Start " + tcText(c.start, m_fps) + " · End " + tcText(c.start + c.duration, m_fps));
            const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" +
                                  std::to_string(c.id) + "\",\"time\":0}}";
            auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
            char sp[96];
            std::snprintf(sp, sizeof sp, "Duration %s · Speed %d %%", tcText(c.duration, m_fps).c_str(),
                          r && r.value().at("result").isObject() ? int(std::lround(r.value().at("result").at("speed").asNumber() * 100)) : 100);
            lines.push_back(sp);
            if (r && r.value().at("result").isObject()) {
                std::string fx;
                for (const auto& e : r.value().at("result").at("effects").asArray()) fx += (fx.empty() ? "" : ", ") + e.at("name").asString();
                if (!fx.empty()) lines.push_back(fx);
            }
            anchor = {xToTime(0) <= 0 ? m_mouse.x : m_mouse.x, ty, 1, t.h};
            break;
        }
    }
    if (title.empty()) return;
    if (why.empty() && !prefBool("General", "Show tool tips", true)) return;
    // size: title + keys chip on one line; description lines wrapped at 280
    const float maxW = 280, pad = kSmall.edge;
    const float titleW = measure(title, design::fontSize75, 600) + (keys.empty() ? 0 : measure(keys, design::fontSize50) + 18);
    float bw = titleW;
    for (const auto& l : lines) bw = std::max(bw, std::min(maxW - 2 * pad, measure(l, design::fontSize75) + 1));
    if (!why.empty()) bw = std::max(bw, measure(why, design::fontSize75));
    bw = std::min(maxW - 2 * pad, bw) + 2 * pad;
    float bh = kSmall.height;
    std::vector<float> lineH;
    for (const auto& l : lines) {
        const float lw = measure(l, design::fontSize75);
        const float n = std::max(1.f, std::ceil(lw / (bw - 2 * pad)));
        lineH.push_back(n * 15);
        bh += n * 15;
    }
    if (!why.empty()) bh += 18;
    if (!lines.empty() || !why.empty()) bh += 4;
    if (m_mirrored != hov->mirrored) anchor.x = m_w - anchor.x - anchor.w;  // the tooltip is drawn with the rest of the screen
    float x = std::clamp(anchor.x, 4.f, w - bw - 4);
    float y = anchor.bottom() + design::spacing75;
    if (y + bh > h - 4) y = anchor.y - design::spacing75 - bh;
    const Rect box{x, y, bw, bh};
    const float come = m_flow.in("tooltip", 0, 1, motion::overlayMs, design::easeInOut);  // away from what it is about
    struct Coming {
        Canvas* c;
        ~Coming() { if (c) c->popMoved(); }
    } coming{come < 1 ? m_c : nullptr};
    if (coming.c) m_c->pushMoved({.about = box, .dy = (1 - come) * (y < anchor.y ? motion::overlayRise : -motion::overlayRise), .opacity = come});
    m_c->fillRoundRect(box, design::cornerRadiusMediumDefault, T(ControlInk::ink));  // light on a dark screen, and the other way round
    text(title, {x + pad, y + 4, bw - 2 * pad, 16}, design::fontSize75, why.empty() ? ControlInk::field : ControlInk::off, lines.empty() && why.empty() ? 400 : 600);
    if (!keys.empty()) {
        const float kx = x + pad + measure(title, design::fontSize75, 600) + 8, kw = measure(keys, design::fontSize50) + 10;
        m_c->fillRoundRect({kx, y + 4, kw, 16}, 3, T(rgb(0xAFAFAF)));
        text(keys, {kx, y + 4, kw, 16}, design::fontSize50, ControlInk::field, 500, 1);
    }
    float ly = y + 23;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        TextStyle st;
        st.size = design::fontSize75;
        st.color = T(rgb(0x323232));
        st.wrap = true;
        st.lineHeight = 15;
        (void)m_c->text(lines[i], {x + pad, ly, bw - 2 * pad, lineH[i]}, st);
        ly += lineH[i];
    }
    if (!why.empty()) text(why, {x + pad, ly + 2, bw - 2 * pad, 14}, design::fontSize75, ControlInk::field, 600);
}

}  // namespace fd
