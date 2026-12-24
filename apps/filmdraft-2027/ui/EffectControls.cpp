// FilmDraft Pro 2027 - Effect Controls (board "EffectControls"): the selected clip's Motion, Opacity, Time
// Remapping, its effects and its Volume, each property with its stopwatch, value, keyframe navigator, and on the
// right the clip's own little timeline with its keyframes and the playhead.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "AudioFxRows.h"
#include "Editor.h"
#include "Style.h"
#include "qd/audio/DynamicsCurve.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
constexpr Color kRowSelected = rgba(0xF0A34A14), kHeaderOpen = rgba(0xF0A34A1F), kHeader = rgb(0x232323);
constexpr Color kLine = rgba(0xFFFFFF14), kTick = rgba(0xFFFFFF40);
}  // namespace

// The rows Effect Controls shows for one effect: the effect's board (fx_specs.json) supplies the rows and their
// order, the engine supplies the parameters. A board row whose label matches an engine parameter is live; a row the
// engine has no parameter for stays visible and disabled (the owner's rule: a control with nothing behind it says so,
// it is not hidden). Engine parameters the board does not name follow, so nothing the engine has disappears either.
// Returns "live:<index into engineLabels>" or "board:<the board's row label>", in drawing order.
std::vector<std::string> effectRowPlan(const Json& spec, const std::vector<std::string>& engineLabels) {
    auto norm = [](std::string s) {
        std::string o;
        for (unsigned char c : s)
            if (std::isalnum(c)) o += char(std::tolower(c));
        return o;
    };
    std::vector<bool> used(engineLabels.size(), false);
    std::vector<std::string> plan;
    const std::string type = spec.at("engine").isString() ? spec.at("engine").asString() : std::string();
    for (const auto& row : spec.at("rows").isArray() ? spec.at("rows").asArray() : Json::Array{}) {
        const std::string label = row.at("label").asString();
        // The table first: the two sides often name the same parameter differently ("Black Input Level" and "Input
        // Black"), and a pair there says which engine parameter this board row is. Without one, the exact match below
        // is the only thing that can decide, and a row that still does not match is drawn disabled with its reason.
        bool planned = false;
        if (const char* mapped = fxEngineName(type, label)) {
            for (std::size_t i = 0; i < engineLabels.size(); ++i)
                if (!used[i] && engineLabels[i] == mapped) {
                    used[i] = true;
                    plan.push_back("live:" + std::to_string(i));
                    planned = true;
                    break;
                }
        }
        if (planned) continue;
        const std::string want = norm(label);
        int match = -1;
        for (std::size_t i = 0; i < engineLabels.size(); ++i)
            if (!used[i] && norm(engineLabels[i]) == want) {
                match = int(i);
                break;
            }
        if (match >= 0) {
            used[std::size_t(match)] = true;
            plan.push_back("live:" + std::to_string(match));
        } else {
            plan.push_back("board:" + row.at("label").asString());
        }
    }
    for (std::size_t i = 0; i < engineLabels.size(); ++i)
        if (!used[i]) plan.push_back("live:" + std::to_string(i));
    return plan;
}

void Editor::paintEffectControls(const Rect& b) {
    if (m_clipInfo.isNull() || !m_clipInfo.isObject()) {
        text(m_project ? "Select a clip in the Timeline to see its effects" : "", {b.x + 10, b.y + b.h / 2 - 8, b.w - 20, 16}, 12,
             C::textOff, 400, 1);
        return;
    }
    const Json& ci = m_clipInfo;
    const qd_id clip = std::strtoull(ci.at("id").asString().c_str(), nullptr, 10);
    const double cStart = ci.at("start").asNumber(), cDur = std::max(1e-6, ci.at("duration").asNumber());
    const double local = m_position - cStart;
    // Columns: properties on the left (513 of 952 on the board), the clip's timeline on the right.
    const float split = std::round(b.x + std::max(320.f, std::min(b.w - 160, b.w * 0.539f)));
    const Rect right{split + 1, b.y, b.right() - split - 1, b.h};
    // Breadcrumb: Main > sequence > clip.
    m_c->fillRect({b.x, b.y + 30, b.w, 1}, T(kLine));
    float bx = b.x + 10;
    text("Main", {bx, b.y + 8, 40, 14}, 12, C::textMuted);
    bx += measure("Main", 12) + 6;
    icon("chevron-right", {bx, b.y + 10, 10, 10}, C::textFaint);
    bx += 16;
    text(m_seqName, {bx, b.y + 8, 160, 14}, 12, C::textStrong);
    bx += std::min(160.f, measure(m_seqName, 12)) + 6;
    icon("chevron-right", {bx, b.y + 10, 10, 10}, C::textFaint);
    bx += 16;
    text(ci.at("name").asString(), {bx, b.y + 8, split - bx - 8, 14}, 12, C::accent, 600);
    m_c->fillRect({split, b.y, 1, 30}, T(kLine));
    // The clip's timeline: its length across the right column, a mark every second-ish.
    const float tx0 = right.x + 18, tx1 = right.right() - 18;
    auto xOf = [&](double t) { return tx0 + float(std::clamp(t / cDur, 0.0, 1.0)) * (tx1 - tx0); };
    double step = 1;
    for (double s : {0.5, 1.0, 2.0, 5.0, 10.0, 30.0, 60.0})
        if ((step = s) / cDur * (tx1 - tx0) >= 90) break;
    for (double t = 0; t <= cDur + 1e-9; t += step) {
        char lab[16];
        std::snprintf(lab, sizeof lab, "%02d:%02d", int(t) / 60, int(t) % 60);
        const bool last = xOf(t) + 34 > b.right();  // the last mark has no room on its right
        text(lab, {last ? xOf(t) - 42 : xOf(t), b.y + 8, 40, 11}, 9.5f, C::textFaint, 400, last ? 2 : 0, true);
        m_c->fillRect({xOf(t), b.y + 20, 1, 5}, T(kTick));
    }
    auto& rh = hit({right.x, b.y, right.w, 30}, "ec:ruler", Cursor::Hand);
    rh.down = [this, xOf, tx0, tx1, cStart, cDur](const Mouse& m) {
        auto go = [this, tx0, tx1, cStart, cDur](const Mouse& mm) { seek(cStart + std::clamp((mm.x - tx0) / (tx1 - tx0), 0.f, 1.f) * cDur); };
        go(m);
        startDrag(go, nullptr, Cursor::Hand);
        (void)xOf;
    };
    // Rows, from where the list is scrolled to. A row out of sight is counted and neither drawn nor pressed: a press on
    // the panel below, or on the path above, must never reach a value scrolled under it.
    const float top = b.y + 31;
    m_effectScroll = std::clamp(m_effectScroll, 0.f, std::max(0.f, m_effectLength - (b.bottom() - top)));
    hit({b.x, top, b.w, b.bottom() - top}, "ec:list").wheel = [this](float notches, unsigned) { m_effectScroll -= notches * 48; };
    float y = b.y + 36 - m_effectScroll;
    const auto seen = [&](float h) { return y >= top - 2 && y + h <= b.bottom() + h * 0.7f; };
    m_effectRows.clear();
    m_effectClip = clip;
    m_c->pushClip({b.x, top, b.w, b.bottom() - top});
    auto sectionLabel = [&](const char* s) {
        if (seen(13)) text(s, {b.x + 10, y, 100, 13}, 11, C::textFaint, 600);
        y += 19;
    };
    // The keyframes' property for the row being drawn (board Keyframes: shapes and the right-click menu).
    qd_id kfEffect = 0;
    std::string kfProp;
    const Json* kfKinds = nullptr;
    auto stopwatchRow = [&](const std::string& id, const char* label, const std::string& value, const Json& keys, bool animated,
                            std::function<void(double)> scrub, double v0, double perPx, std::function<void()> toggle,
                            std::function<void()> addKey) {
        const Rect row{b.x, y, b.w, 24};
        if (!seen(24)) { y += 24; return; }
        if (hot("ecrow:" + id)) m_c->fillRect(row, T(kRowSelected));
        iconButton("ec:watch:" + id, "stopwatch", {b.x + 19, y + 3, 18, 18}, 12, animated ? C::accent : C::textMuted, toggle);
        text(label, {b.x + 40, y + 5, 110, 14}, 12, C::textMuted);
        const Rect val{b.x + 156, y + 5, split - b.x - 156 - 60, 14};
        text(value, val, 11, C::accent, 400, 0, true);
        if (scrub) {
            auto& vh = hit({val.x - 4, y, std::min(val.w, measure(value, 11, 400, true) + 8), 24}, "ec:val:" + id, Cursor::SizeWE);
            vh.down = [this, scrub, v0, perPx](const Mouse& m) {
                const float x0 = m.x;
                startDrag([scrub, v0, perPx, x0](const Mouse& mm) { scrub(v0 + (mm.x - x0) * perPx); }, [this](const Mouse&) { edited(); },
                          Cursor::SizeWE);
            };
        }
        // Keyframe navigator: previous, add / remove at the playhead, next.
        if (animated) {
            std::vector<double> ks;
            for (const auto& k : keys.asArray()) ks.push_back(k.asNumber());
            const float nx = split - 46;
            iconButton("ec:prev:" + id, "chevron-left", {nx - 2, y + 5, 14, 14}, 10, C::textMuted, [this, ks, cStart, local] {
                double best = -1;
                for (double k : ks)
                    if (k < local - 1e-6) best = k;
                if (best >= 0) seek(cStart + best);
            });
            iconButton("ec:add:" + id, "key-f", {nx + 10, y + 5, 14, 14}, 10, C::accent, addKey);
            iconButton("ec:next:" + id, "chevron-right", {nx + 22, y + 5, 14, 14}, 10, C::textMuted, [this, ks, cStart, local] {
                for (double k : ks)
                    if (k > local + 1e-6) { seek(cStart + k); return; }
            });
            for (std::size_t ki = 0; ki < ks.size(); ++ki) {
                const double k = ks[ki];
                const float kx = xOf(k), cy = y + 12;
                const int kind = kfKinds && kfKinds->isArray() && ki < kfKinds->size() ? int(kfKinds->asArray()[ki].asNumber()) : 0;
                const std::string kid = std::to_string(kfEffect) + "/" + kfProp + "/" + std::to_string(k);
                const Color kc = m_kfSelected == kid ? T(C::accent) : rgb(0xDBDBDB);
                // the shape shows the interpolation (board Keyframes): linear a diamond, bezier an hourglass,
                // hold a square, ease in / ease out half diamonds
                switch (kind) {
                case 1:
                    m_c->fillPolygon({{kx - 5, cy - 5}, {kx + 5, cy - 5}, {kx, cy}}, kc);
                    m_c->fillPolygon({{kx - 5, cy + 5}, {kx + 5, cy + 5}, {kx, cy}}, kc);
                    break;
                case 4: m_c->fillRect({kx - 4, cy - 5, 8, 10}, kc); break;
                case 5: m_c->fillPolygon({{kx + 1, cy - 5}, {kx + 1, cy + 5}, {kx - 4, cy}}, kc); break;
                case 6: m_c->fillPolygon({{kx - 1, cy - 5}, {kx - 1, cy + 5}, {kx + 4, cy}}, kc); break;
                default: m_c->fillPolygon({{kx, cy - 5}, {kx + 5, cy}, {kx, cy + 5}, {kx - 5, cy}}, kc); break;
                }
                auto& kh = hit({kx - 6, y + 4, 12, 16}, "ec:key:" + id + std::to_string(k));
                kh.down = [this, cStart, k, kid](const Mouse&) {
                    m_kfSelected = kid;
                    seek(cStart + k);
                };
                kh.right = [this, clip, cStart, k, kid, kind, fx = kfEffect, prop = kfProp](const Mouse& m) {
                    m_kfSelected = kid;
                    keyframeMenu(clip, fx, prop, cStart, k, kind, m.x, m.y);
                };
            }
        }
        hit(row, "ecrow:" + id);
        m_c->fillRect({split, y, 1, 24}, T(kLine));
        y += 24;
    };
    // An effect's bar: the triangle opens and closes it, fx turns it off and on, the arrow puts its values back. An added
    // effect can be picked up by its bar and put above or below the others, and Delete removes the one that is chosen.
    // Returns whether its rows are to be drawn.
    struct Bar {
        std::function<void()> reset;
        qd_id fx = 0;       // 0: Motion, Opacity, Time Remapping, Volume - always there, always in this order
        bool on = true;
        bool audio = false;
        int place = -1;     // its place among the added effects of its kind
    };
    auto header = [&](const std::string& id, const std::string& name, const Bar& bar) -> bool {
        const bool open = !m_effectsClosed.count(id), chosen = m_effectChosen == id;
        const Rect row{b.x, y, b.w, 26};
        if (bar.fx) m_effectRows.push_back({id, bar.fx, bar.audio, bar.place, y});
        if (!seen(26)) { y += 26; return open; }
        m_c->fillRect(row, T(chosen ? kHeaderOpen : kHeader));
        icon(open ? "chevron-down" : "chevron-right", {b.x + 8, y + 8, 10, 10}, C::textMuted);
        text(name, {b.x + 44, y + 6, split - b.x - 130, 14}, 12, bar.on ? C::textStrong : C::textOff, 600);
        // the clip's span on the right
        m_c->fillRoundRect({xOf(0), y + 8, xOf(cDur) - xOf(0), 10}, 2, T(kLabels[0].clip));
        m_c->fillRect({split, y, 1, 26}, T(kLine));
        auto& hh = hit({b.x, y, split - b.x, 26}, "ec:bar:" + id);
        hh.down = [this, id, bar](const Mouse& m) {
            m_effectChosen = id;
            m_focus = "effect_controls";
            if (!bar.fx) return;
            const float y0 = m.y;
            startDrag([this, y0](const Mouse& mm) { if (m_effectDropAt >= 0 || std::fabs(mm.y - y0) > 5) m_effectDropAt = mm.y; },
                      [this, bar](const Mouse&) { dropEffect(bar.fx, bar.audio, bar.place); }, Cursor::Arrow);
        };
        hh.dbl = [this, id](const Mouse&) { if (!m_effectsClosed.erase(id)) m_effectsClosed.insert(id); };
        hh.right = [this, id, bar](const Mouse& m) {
            m_effectChosen = id;
            m_focus = "effect_controls";
            auto item = [](const char* label, const char* cmd, bool enabled, bool checked = false) {
                MenuItem it;
                it.label = label;
                it.command = cmd;
                it.enabled = enabled;
                it.checked = checked;
                return it;
            };
            MenuItem sep;
            sep.separator = true;
            const std::string pick = menu({item("Enabled", "on", bar.fx != 0, bar.on), item("Reset", "reset", bool(bar.reset)), sep,
                                           item("Move Up", "up", bar.fx != 0 && bar.place > 0), item("Move Down", "down", bar.fx != 0), sep,
                                           item("Clear", "clear", bar.fx != 0)}, m.x, m.y);
            if (pick == "reset") bar.reset();
            else if (pick == "on") editEffect(bar.fx, "enable", bar.on ? 0 : 1);
            else if (pick == "up") editEffect(bar.fx, "move", bar.place - 1);
            else if (pick == "down") editEffect(bar.fx, "move", bar.place + 1);
            else if (pick == "clear") editEffect(bar.fx, "remove", 0);
        };
        hit({b.x + 2, y, 20, 26}, "ec:open:" + id, Cursor::Hand).down = [this, id](const Mouse&) {
            if (!m_effectsClosed.erase(id)) m_effectsClosed.insert(id);
        };
        const Rect fx{b.x + 21, y + 4, 18, 18};
        if (bar.fx && hot("ec:fx:" + id)) m_c->fillRoundRect(fx, 3, T(C::hoverFill));
        text("fx", {fx.x, y + 6, fx.w, 13}, 10, bar.on ? C::accent : C::textOff, 600, 1);
        if (!bar.on) m_c->fillRect({fx.x + 3, y + 12.5f, 12, 1}, T(C::textOff));
        auto& fh = hit(fx, "ec:fx:" + id, bar.fx ? Cursor::Hand : Cursor::Arrow);
        fh.tip = bar.on ? "Turn this effect off" : "Turn this effect on";
        if (bar.fx) fh.down = [this, bar](const Mouse&) { editEffect(bar.fx, "enable", bar.on ? 0 : 1); };
        else fh.tipWhy = "It is part of the clip and cannot be turned off yet.";
        iconButton("ec:reset:" + id, "undo", {split - 24, y + 5, 16, 16}, 12, bar.reset ? C::textMuted : C::textOff, bar.reset);
        y += 26;
        return open;
    };
    const Json& mo = ci.at("motion");
    const Json& keys = ci.at("keyframes");
    auto animated = [&](const char* p) { return keys.at(p).isArray() && keys.at(p).size() > 0; };
    auto refreshClip = [this, clip] {
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" +
                              std::to_string(clip) + "\",\"time\":" + std::to_string(m_position) + "}}";
        m_clipInfo = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read")).value().at("result");
        if (m_pb) qd_playback_seek(m_pb, m_position);
        m_dirty = true;
    };
    auto motion = [this, clip, local, refreshClip](const char* prop, double x, double yv, bool keyed) {
        qd_clip_set_motion(m_project, m_seq, clip, prop, x, yv, keyed ? local : -1, 0);
        refreshClip();
    };
    // No &mo: this handler is stored in the hit table and can be called after this frame's ci is gone.
    auto toggle = [this, clip, local, refreshClip](const char* prop, bool on, double x, double yv) {
        if (on) qd_clip_clear_keyframes(m_project, m_seq, clip, 0, prop);
        else qd_clip_set_motion(m_project, m_seq, clip, prop, x, yv, local, 0);
        refreshClip();
        edited();
    };
    bool isVideo = true;
    for (const auto& c : m_clips)
        if (c.id == clip) isVideo = m_tracks[c.track].video;
    char v[64];
    if (isVideo) {
        sectionLabel("VIDEO");
        const auto still = [this, clip](std::initializer_list<std::pair<const char*, std::array<double, 2>>> values) {
            for (const auto& [prop, v2] : values) {
                qd_clip_clear_keyframes(m_project, m_seq, clip, 0, prop);
                qd_clip_set_motion(m_project, m_seq, clip, prop, v2[0], v2[1], -1, 0);
            }
            edited();
        };
        if (header("motion", "Motion", {[still] { still({{"position", {0, 0}}, {"scale", {1, 1}}, {"rotation", {0, 0}}, {"anchor", {0, 0}}}); }})) {
        const auto& pos = mo.at("position").asArray();
        const double px = pos[0].asNumber(), py = pos[1].asNumber();
        std::snprintf(v, sizeof v, "%.1f %.1f", px + m_seqW / 2.0, py + m_seqH / 2.0);
        const bool pa = animated("position");
        kfEffect = 0;
        kfProp = "position";
        kfKinds = &ci.at("keyframeKinds").at("position");
        stopwatchRow("position", "Position", v, keys.at("position"), pa, [=](double nx) { motion("position", nx, py, pa); }, px, 1,
                     [=] { toggle("position", pa, px, py); }, [=] { motion("position", px, py, true); });
        const double sc = mo.at("scale").asArray()[0].asNumber();
        std::snprintf(v, sizeof v, "%.1f", sc * 100);
        const bool sa = animated("scale");
        kfEffect = 0;
        kfProp = "scale";
        kfKinds = &ci.at("keyframeKinds").at("scale");
        stopwatchRow("scale", "Scale", v, keys.at("scale"), sa, [=](double s) { motion("scale", std::max(0.0, s), std::max(0.0, s), sa); }, sc,
                     0.005, [=] { toggle("scale", sa, sc, sc); }, [=] { motion("scale", sc, sc, true); });
        const double rot = mo.at("rotation").asNumber();
        std::snprintf(v, sizeof v, "%.1f°", rot);
        const bool ra = animated("rotation");
        kfEffect = 0;
        kfProp = "rotation";
        kfKinds = &ci.at("keyframeKinds").at("rotation");
        stopwatchRow("rotation", "Rotation", v, keys.at("rotation"), ra, [=](double r) { motion("rotation", r, 0, ra); }, rot, 0.5,
                     [=] { toggle("rotation", ra, rot, 0); }, [=] { motion("rotation", rot, 0, true); });
        const auto& an = mo.at("anchor").asArray();
        const double ax = an[0].asNumber(), ay = an[1].asNumber();
        std::snprintf(v, sizeof v, "%.1f %.1f", ax + m_seqW / 2.0, ay + m_seqH / 2.0);
        const bool aa = animated("anchor");
        kfEffect = 0;
        kfProp = "anchor";
        kfKinds = &ci.at("keyframeKinds").at("anchor");
        stopwatchRow("anchor", "Anchor Point", v, keys.at("anchor"), aa, [=](double nx) { motion("anchor", nx, ay, aa); }, ax, 1,
                     [=] { toggle("anchor", aa, ax, ay); }, [=] { motion("anchor", ax, ay, true); });
        }
        if (header("opacity", "Opacity", {[this, still, clip] {
                qd_clip_set_blend(m_project, m_seq, clip, "normal");
                still({{"opacity", {1, 0}}});
            }})) {
        const double op = mo.at("opacity").asNumber();
        std::snprintf(v, sizeof v, "%.1f %%", op * 100);
        const bool oa = animated("opacity");
        kfEffect = 0;
        kfProp = "opacity";
        kfKinds = &ci.at("keyframeKinds").at("opacity");
        stopwatchRow("opacity", "Opacity", v, keys.at("opacity"), oa, [=](double o) { motion("opacity", std::clamp(o, 0.0, 1.0), 0, oa); }, op,
                     0.005, [=] { toggle("opacity", oa, op, 0); }, [=] { motion("opacity", op, 0, true); });
        if (seen(24)) {
            text("Blend Mode", {b.x + 40, y + 5, 110, 14}, 12, C::textMuted);
            const std::string blend = mo.at("blend").asString();
            const Rect field{b.x + 156, y + 1, std::min(150.f, S::fit(split - b.x - 170)), 22};
            m_c->fillRoundRect(field, 3, T(C::field));
            m_c->strokeRoundRect(field, 3, 1, T(hot("ec:blend") ? C::pillRing : C::fieldRing));
            std::string shown = "Normal";
            for (const auto& [k, n] : blendModes())
                if (blend == k) shown = n;
            text(shown, {field.x + 8, field.y + 4, field.w - 28, 14}, 11.5f, C::text);
            icon("chevron-down", {field.right() - 17, field.y + 6, 10, 10}, C::textMuted);
            hit(field, "ec:blend", Cursor::Hand).down = [this, field, blend, clip](const Mouse&) {
                std::vector<MenuItem> items;
                for (const auto& [k, n] : blendModes()) {
                    MenuItem it;
                    it.label = n;
                    it.command = k;
                    it.checked = blend == k;
                    items.push_back(it);
                }
                const std::string c = menu(items, field.x, field.bottom() + 2);
                if (!c.empty() && qd_clip_set_blend(m_project, m_seq, clip, c.c_str()) == 1) edited();
            };
            m_c->fillRect({split, y, 1, 24}, T(kLine));
        }
        y += 24;
        }
        if (header("timeremap", "Time Remapping", {})) {
            if (seen(24)) {
                double speed = 100;
                bool back = false;
                for (const auto& c : m_clips)
                    if (c.id == clip) { speed = c.speed * 100; back = c.reverse; }
                std::snprintf(v, sizeof v, "%s%.2f %%", back ? "-" : "", speed);
                text("Speed", {b.x + 40, y + 5, 110, 14}, 12, C::textMuted);
                text(v, {b.x + 156, y + 5, 120, 14}, 11, C::accent, 400, 0, true);
                hit({b.x + 152, y, 120, 24}, "ec:speed", Cursor::Hand).down = [this](const Mouse&) { if (enabled("Speed/Duration…")) command("Speed/Duration…"); };
                m_c->fillRect({split, y, 1, 24}, T(kLine));
            }
            y += 24;
        }
        int place = -1;
        for (const auto& fx : ci.at("effects").asArray()) {
            const qd_id fid = std::strtoull(fx.at("id").asString().c_str(), nullptr, 10);
            ++place;
            if (!header("fx" + fx.at("id").asString(), fx.at("name").asString(),
                        {[this, fid] { editEffect(fid, "reset", 0); }, fid, fx.at("enabled").asBool(true), false, place}))
                continue;
            struct RowRef {
                const Json* param = nullptr;
                std::string label, value;
            };
            std::vector<RowRef> rows;
            {
                const Json& params = fx.at("params");
                std::vector<std::string> labels;
                for (const auto& pj : params.asArray()) labels.push_back(pj.at("label").asString());
                const Json* spec = fxSpec(fx.at("type").asString());
                if (spec && spec->at("rows").isArray()) {
                    for (const auto& step : effectRowPlan(*spec, labels)) {
                        RowRef r;
                        if (step.rfind("live:", 0) == 0) {
                            r.param = &params.asArray()[std::size_t(std::stoi(step.substr(5)))];
                        } else {
                            r.label = step.substr(6);
                            for (const auto& br : spec->at("rows").asArray())
                                if (br.at("label").asString() == r.label) {
                                    r.value = br.at("value").isString() ? br.at("value").asString() : std::string();
                                    break;
                                }
                        }
                        rows.push_back(std::move(r));
                    }
                } else {
                    for (std::size_t i = 0; i < params.size(); ++i) rows.push_back(RowRef{&params.asArray()[i], {}, {}});
                }
            }
            for (const auto& rowRef : rows) {
                if (!seen(24)) { y += 24; continue; }
                if (!rowRef.param) {
                    // The board draws this row and the engine has no parameter for it yet: shown, disabled, with why.
                    text(rowRef.label, {b.x + 40, y + 5, 110, 14}, 12, C::textOff);
                    text(rowRef.value.empty() ? std::string("-") : rowRef.value, {b.x + 156, y + 5, S::fit(split - b.x - 170), 14}, 11,
                         C::textOff);
                    // The reason says what is true rather than what is convenient. "The engine does not implement this
                    // parameter" is wrong for most of these rows: the engine's effect of that name exists and carries
                    // different parameters, and the board's effect of that name carries these. The person reading it
                    // needs to know the two are not the same effect, not that the program is broken.
                    hit({b.x + 32, y, b.w - 32, 24}, "ec:missing:" + fx.at("id").asString() + rowRef.label).tipWhy =
                        "The engine's effect of this name carries different parameters, so this row has nothing behind it yet.";
                    m_c->fillRect({split, y, 1, 24}, T(kLine));
                    y += 24;
                    continue;
                }
                const Json& pj = *rowRef.param;
                const std::string key = pj.at("key").asString(), type = pj.at("type").asString();
                const bool fa = pj.at("keyframes").size() > 0;
                if (type == "float" || type == "choice" || type == "bool") {
                    const double fv = pj.at("value").asNumber();
                    if (type == "choice" && pj.at("choices").isArray() && size_t(fv) < pj.at("choices").size())
                        std::snprintf(v, sizeof v, "%s", pj.at("choices").asArray()[size_t(fv)].asString().c_str());
                    else if (type == "bool") std::snprintf(v, sizeof v, "%s", fv != 0 ? "On" : "Off");
                    else std::snprintf(v, sizeof v, "%.2f", fv);
                    const double range = std::max(1e-6, pj.at("max").asNumber() - pj.at("min").asNumber());
                    auto setF = [this, clip, fid, key, local, fa, refreshClip](double x) {
                        qd_effect_set(m_project, m_seq, clip, fid, key.c_str(), &x, 1, fa ? local : -1);
                        refreshClip();
                    };
                    kfEffect = fid;
                    kfProp = key;
                    kfKinds = &pj.at("kinds");
                    stopwatchRow("fx" + fx.at("id").asString() + key, pj.at("label").asString().c_str(), v, pj.at("keyframes"), fa,
                                 type == "float" ? std::function<void(double)>(setF) : nullptr, fv, range / 300,
                                 [this, clip, fid, key, fa, fv, local, refreshClip] {
                                     if (fa) qd_clip_clear_keyframes(m_project, m_seq, clip, fid, key.c_str());
                                     else qd_effect_set(m_project, m_seq, clip, fid, key.c_str(), &fv, 1, local);
                                     refreshClip();
                                     edited();
                                 },
                                 [this, clip, fid, key, fv, local, refreshClip] {
                                     qd_effect_set(m_project, m_seq, clip, fid, key.c_str(), &fv, 1, local);
                                     refreshClip();
                                 });
                } else if (type == "vec2") {
                    const auto& a = pj.at("value").asArray();
                    std::snprintf(v, sizeof v, "%.1f %.1f", a[0].asNumber(), a[1].asNumber());
                    kfEffect = fid;
                    kfProp = key;
                    kfKinds = &pj.at("kinds");
                    stopwatchRow("fx" + fx.at("id").asString() + key, pj.at("label").asString().c_str(), v, pj.at("keyframes"), fa, nullptr, 0, 0,
                                 nullptr, nullptr);
                } else if (type == "color") {
                    const auto& a = pj.at("value").asArray();
                    text(pj.at("label").asString(), {b.x + 40, y + 5, 110, 14}, 12, C::textMuted);
                    const Color sw = rgb((uint32_t(std::clamp(a[0].asNumber(), 0.0, 1.0) * 255) << 16) |
                                         (uint32_t(std::clamp(a[1].asNumber(), 0.0, 1.0) * 255) << 8) | uint32_t(std::clamp(a[2].asNumber(), 0.0, 1.0) * 255));
                    m_c->fillRoundRect({b.x + 156, y + 5, 28, 14}, 2, sw);
                    m_c->fillRect({split, y, 1, 24}, T(kLine));
                    y += 24;
                } else {
                    text(pj.at("label").asString(), {b.x + 40, y + 5, 110, 14}, 12, C::textMuted);
                    text(pj.at("value").asString(), {b.x + 156, y + 5, S::fit(split - b.x - 170), 14}, 11, C::accent);
                    m_c->fillRect({split, y, 1, 24}, T(kLine));
                    y += 24;
                }
            }
        }
        y += 6;
    }
    sectionLabel("AUDIO");
    if (header("volume", "Volume", {[this, clip] {
            qd_clip_clear_keyframes(m_project, m_seq, clip, 0, "volume");
            qd_clip_set_volume(m_project, m_seq, clip, 0, -1);
            edited();
        }})) {
    const double db = ci.at("volumeDb").asNumber();
    std::snprintf(v, sizeof v, "%.1f dB", db);
    const bool va = animated("volume");
    kfEffect = 0;
    kfProp = "volume";
    kfKinds = &ci.at("keyframeKinds").at("volume");
    stopwatchRow("volume", "Level", v, keys.at("volume"), va,
                 [this, clip, va, local, refreshClip](double d) {
                     qd_clip_set_volume(m_project, m_seq, clip, std::clamp(d, -96.0, 15.0), va ? local : -1);
                     refreshClip();
                 },
                 db, 0.1,
                 [this, clip, va, db, local, refreshClip] {
                     if (va) qd_clip_clear_keyframes(m_project, m_seq, clip, 0, "volume");
                     else qd_clip_set_volume(m_project, m_seq, clip, db, local);
                     refreshClip();
                     edited();
                 },
                 [this, clip, db, local, refreshClip] {
                     qd_clip_set_volume(m_project, m_seq, clip, db, local);
                     refreshClip();
                 });
    }
    if (header("panner", "Panner", {[this, clip] {
            qd_clip_set_pan(m_project, m_seq, clip, 0);
            edited();
        }})) {
        const double pan = ci.at("pan").asNumber() * 100;
        std::snprintf(v, sizeof v, "%.1f", pan);
        kfKinds = nullptr;
        stopwatchRow("pan", "Balance", v, Json::array(), false,
                     [this, clip, refreshClip](double p) {
                         qd_clip_set_pan(m_project, m_seq, clip, std::clamp(p, -100.0, 100.0) / 100);
                         refreshClip();
                     },
                     pan, 0.5, nullptr, nullptr);
    }
    int heard = -1;
    for (const auto& fx : ci.at("audioEffects").isArray() ? ci.at("audioEffects").asArray() : Json::Array{}) {
        const qd_id fid = std::strtoull(fx.at("id").asString().c_str(), nullptr, 10);
        ++heard;
        if (!header("afx" + fx.at("id").asString(), fx.at("name").asString(),
                    {[this, fid] { editEffect(fid, "reset", 0); }, fid, fx.at("enabled").asBool(true), true, heard}))
            continue;
        const std::string fxId = "afx" + fx.at("id").asString(), type = fx.at("type").asString();
        struct Param {
            std::string label;
            double value = 0;
            audiofx::Limits limits;
        };
        std::map<std::string, Param> params;
        std::vector<std::pair<std::string, audiofx::Limits>> has;
        for (const auto& pj : fx.at("info").isArray() ? fx.at("info").asArray() : Json::Array{}) {
            const audiofx::Limits limits{pj.at("min").asNumber(), pj.at("max").asNumber(), pj.at("unit").asString()};
            has.emplace_back(pj.at("key").asString(), limits);
            params[has.back().first] = {pj.at("label").asString(), pj.at("value").asNumber(), limits};
        }
        const auto send = [this, clip, fid](const std::string& key, double x) {
            qd_audio_effect_set(m_project, m_seq, 0, clip, fid, key.c_str(), x, -1);
        };
        // What the graphs are drawn in: the column of the properties, off its edges.
        const auto graphBox = [&](float h) { return Rect{b.x + 40, y + 6, std::min(split - b.x - 64, 460.f), h}; };
        const auto graphGround = [&](const Rect& g) {
            m_c->fillRoundRect(g, 4, T(C::field));
            m_c->strokeRoundRect(g, 4, 1, T(C::fieldRing));
        };
        std::string under;  // the heading the rows are under: "Band 1" is not said again on each of them
        for (const audiofx::Row& row : audiofx::rows(type, has)) {
            if (row.kind == audiofx::Kind::Heading) {
                under = row.key + " ";
                if (seen(24)) {
                    text(row.key, {b.x + 40, y + 6, split - b.x - 60, 14}, 11, C::textFaint, 600);
                    m_c->fillRect({split, y, 1, 24}, T(kLine));
                }
                y += 24;
                continue;
            }
            if (row.kind == audiofx::Kind::Graph) {
                const float tall = row.key == "curve" ? 196.f : row.key == "bands" ? 120.f : 156.f;
                const Rect g = graphBox(tall - 12);
                if (!seen(tall)) { y += tall; continue; }
                graphGround(g);
                if (row.key == "curve") {
                    // Level in along the bottom, level out up the side, both from -100 to 0 dB; the points are pulled.
                    const Rect in{g.x + 38, g.y + 10, g.w - 52, g.h - 30};
                    const auto px = [in](double d) { return in.x + float((d + 100) / 100) * in.w; };
                    const auto py = [in](double d) { return in.y + float(std::clamp(-d / 100, 0.0, 1.0)) * in.h; };
                    for (int d = -100; d <= 0; d += 20) {
                        m_c->fillRect({px(d), in.y, 1, in.h}, T(kLine));
                        m_c->fillRect({in.x, py(d), in.w, 1}, T(kLine));
                        text(std::to_string(d), {px(d) - 14, in.bottom() + 4, 28, 11}, 9, C::textFaint, 400, 1, true);
                        text(std::to_string(d), {g.x + 2, py(d) - 5, 24, 11}, 9, C::textFaint, 400, 2, true);
                    }
                    std::array<qd::DynamicsPoint, qd::DynamicsCurve::kPoints> points;
                    for (std::size_t i = 0; i < points.size(); ++i) {
                        const std::string n = "p" + std::to_string(i + 1);
                        points[i] = {float(params[n + "_in"].value), float(params[n + "_out"].value)};
                    }
                    const qd::DynamicsCurve curve(points, params["spline"].value > 0.5);
                    std::vector<Canvas::Point> line;
                    for (int i = 0; i <= 100; ++i) line.push_back({px(i - 100), py(curve.out(float(i - 100)))});
                    m_c->pushClip(in);
                    m_c->line({px(-100), py(-100)}, {px(0), py(0)}, 1, T(C::textOff));  // where nothing is changed
                    m_c->polyline(line, 2, T(C::accent));
                    m_c->popClip();
                    for (std::size_t i = 0; i < points.size(); ++i) {
                        const float cx = px(points[i].in), cy = py(points[i].out);
                        const std::string hid = "ec:curve:" + fxId + ":" + std::to_string(i + 1), n = "p" + std::to_string(i + 1);
                        m_c->fillRoundRect({cx - 4.5f, cy - 4.5f, 9, 9}, 4.5f, T(hot(hid) ? C::accent : C::knobFill));
                        m_c->strokeRoundRect({cx - 4.5f, cy - 4.5f, 9, 9}, 4.5f, 1.5f, T(C::text));
                        // A point stays between its neighbours, so what is held is always the same point of the curve.
                        const double left = i ? points[i - 1].in : -100.0, rightmost = i + 1 < points.size() ? points[i + 1].in : 0.0;
                        auto& ph = hit({cx - 9, cy - 9, 18, 18}, hid, Cursor::Hand);
                        ph.tip = audiofx::shown(points[i].in, {-100, 0, "dB"}) + " > " + audiofx::shown(points[i].out, {-100, 0, "dB"});
                        ph.down = [this, in, n, left, rightmost, send, refreshClip](const Mouse&) {
                            startDrag([in, n, left, rightmost, send, refreshClip](const Mouse& m) {
                                send(n + "_in", std::clamp(double((m.x - in.x) / in.w) * 100 - 100, left, rightmost));
                                send(n + "_out", std::clamp(-double((m.y - in.y) / in.h) * 100, -100.0, 0.0));
                                refreshClip();
                            }, [this](const Mouse&) { edited(); }, Cursor::Hand);
                        };
                    }
                } else if (row.key == "bands") {
                    // The four bands across the frequencies, as high as their gain; the lines between them are pulled.
                    const Rect in{g.x + 8, g.y + 8, g.w - 16, g.h - 26};
                    const audiofx::Limits hz{20, 20000, "Hz"};
                    const auto px = [in, hz](double f) { return in.x + float(audiofx::toSlider(f, hz)) * in.w; };
                    const std::array<double, 5> edge{20, params["x_low"].value, std::max(params["x_low"].value, params["x_mid"].value),
                                                     std::max({params["x_low"].value, params["x_mid"].value, params["x_high"].value}), 20000};
                    constexpr std::array<std::size_t, 4> colours{9, 5, 4, 12};  // Teal, Mango, Forest, Plum
                    bool solo = false;
                    for (int k = 1; k <= 4; ++k) solo = solo || params["b" + std::to_string(k) + "_solo"].value > 0.5;
                    for (std::size_t k = 0; k < 4; ++k) {
                        const std::string n = "b" + std::to_string(k + 1);
                        const bool heard = !solo || params[n + "_solo"].value > 0.5, worked = params[n + "_bypass"].value <= 0.5;
                        const float mid = in.y + in.h / 2, up = float(std::clamp((worked ? params[n + "_gain"].value : 0) / 30, -1.0, 1.0)) * in.h / 2;
                        const Rect band{px(edge[k]) + 1, mid - up, std::max(0.f, px(edge[k + 1]) - px(edge[k]) - 2), in.bottom() - mid + up};
                        const Color c = kLabels[colours[k]].clip;
                        m_c->fillRect(band, rgba((c.rgba & 0xFFFFFF00u) | (heard ? worked ? 0x73u : 0x38u : 0x14u)));
                        m_c->fillRect({band.x, band.y, band.w, 2}, heard ? c : T(C::textOff));
                        if (band.w > 14) text(std::to_string(k + 1), {band.x, in.y + 2, band.w, 12}, 10, heard ? C::text : C::textOff, 600, 1);
                    }
                    for (const auto& [f, name] : {std::pair{100.0, "100"}, std::pair{1000.0, "1k"}, std::pair{10000.0, "10k"}})
                        text(name, {px(f) - 16, in.bottom() + 4, 32, 11}, 9, C::textFaint, 400, 1, true);
                    constexpr std::array<const char*, 3> cuts{"x_low", "x_mid", "x_high"};
                    for (std::size_t i = 0; i < cuts.size(); ++i) {
                        const float x = px(edge[i + 1]);
                        const std::string hid = "ec:cut:" + fxId + cuts[i];
                        m_c->fillRect({x - 1, in.y, 2, in.h}, T(hot(hid) ? C::accent : C::text));
                        auto& ch = hit({x - 6, in.y, 12, in.h}, hid, Cursor::SizeWE);
                        ch.tip = audiofx::shown(edge[i + 1], hz);
                        ch.down = [this, in, hz, key = std::string(cuts[i]), lo = edge[i], hi = edge[i + 2], send, refreshClip](const Mouse&) {
                            startDrag([in, hz, key, lo, hi, send, refreshClip](const Mouse& m) {
                                send(key, std::clamp(audiofx::fromSlider((m.x - in.x) / in.w, hz), lo, hi));
                                refreshClip();
                            }, [this](const Mouse&) { edited(); }, Cursor::SizeWE);
                        };
                    }
                } else {
                    // Ten faders side by side: the row of them is the shape of the sound.
                    std::vector<std::string> bands;
                    for (const auto& [key, param] : params)
                        if (audiofx::drawnInGraph(type, key)) bands.push_back(key);
                    const float each = (g.w - 12) / float(std::max<std::size_t>(1, bands.size())), ft = g.y + 24, fh = g.h - 48;
                    m_c->fillRect({g.x + 6, ft + fh / 2, g.w - 12, 1}, T(kTick));
                    for (std::size_t i = 0; i < bands.size(); ++i) {
                        const Param& band = params[bands[i]];
                        const float x = g.x + 6 + each * (float(i) + 0.5f);
                        const float ky = ft + (1 - float(audiofx::toSlider(band.value, band.limits))) * fh;
                        const std::string hid = "ec:fader:" + fxId + bands[i];
                        m_c->fillRoundRect({x - 1, ft, 2, fh}, 1, T(C::sliderTrack));
                        m_c->fillRect({x - 1, std::min(ky, ft + fh / 2), 2, std::fabs(ky - ft - fh / 2)}, T(C::accent));
                        m_c->fillRoundRect({x - 6, ky - 6, 12, 12}, 6, T(C::knobFill));
                        m_c->strokeRoundRect({x - 6, ky - 6, 12, 12}, 6, 2, T(hot(hid) ? C::accent : C::text));
                        char gain[16];
                        std::snprintf(gain, sizeof gain, "%.1f", std::fabs(band.value) < 0.05 ? 0.0 : band.value);
                        text(gain, {x - each / 2, g.y + 5, each, 11}, 9, C::accent, 400, 1, true);
                        const std::string name = band.label.substr(0, band.label.find(' ')) + (band.label.find('k') != std::string::npos ? "k" : "");
                        text(name, {x - each / 2, g.bottom() - 15, each, 11}, 9, C::textFaint, 400, 1, true);
                        auto& bh = hit({x - each / 2, ft - 8, each, fh + 16}, hid, Cursor::SizeNS);
                        bh.down = [this, ft, fh, key = bands[i], limits = band.limits, send, refreshClip](const Mouse& m) {
                            beginStep();
                            const auto go = [ft, fh, key, limits, send, refreshClip](const Mouse& mm) {
                                send(key, audiofx::fromSlider(1 - (mm.y - ft) / fh, limits));
                                refreshClip();
                            };
                            go(m);
                            startDrag(go, [this](const Mouse&) { edited(); }, Cursor::SizeNS);
                        };
                        bh.dbl = [this, key = bands[i], send, refreshClip](const Mouse&) {
                            send(key, 0);
                            refreshClip();
                            edited();
                        };
                    }
                }
                m_c->fillRect({split, y, 1, tall}, T(kLine));
                y += tall;
                continue;
            }
            const std::string key = row.key, rid = fxId + key;
            const Param& param = params[key];
            const std::string label = !under.empty() && param.label.rfind(under, 0) == 0 ? param.label.substr(under.size()) : param.label;
            if (row.kind == audiofx::Kind::Switch || row.kind == audiofx::Kind::Choice) {
                if (seen(24)) {
                    if (hot("ecrow:" + rid)) m_c->fillRect({b.x, y, b.w, 24}, T(kRowSelected));
                    hit({b.x, y, b.w, 24}, "ecrow:" + rid);
                    text(label, {b.x + 40, y + 5, 112, 14}, 12, C::textMuted);
                    const auto put = [this, key, send, refreshClip](double x) {
                        send(key, x);
                        refreshClip();
                        edited();
                    };
                    if (row.kind == audiofx::Kind::Switch) {
                        bool on = param.value > 0.5;
                        checkBox("ec:switch:" + rid, b.x + 156, y + 5, on, "", true, [put](bool now) { put(now ? 1 : 0); });
                    } else {
                        const int now = std::clamp(int(std::lround(param.value)), 0, int(row.choices.size()) - 1);
                        const Rect box{b.x + 156, y + 2, 120, 20};
                        dropdown("ec:choice:" + rid, box, row.choices[std::size_t(now)], [this, put, box, now, words = row.choices] {
                            std::vector<MenuItem> items;
                            for (std::size_t i = 0; i < words.size(); ++i) {
                                MenuItem it;
                                it.label = words[i];
                                it.command = std::to_string(i);
                                it.checked = int(i) == now;
                                items.push_back(it);
                            }
                            const std::string pick = menu(items, box.x, box.bottom() + 2);
                            if (!pick.empty()) put(std::atoi(pick.c_str()));
                        });
                    }
                    m_c->fillRect({split, y, 1, 24}, T(kLine));
                }
                y += 24;
                continue;
            }
            const bool visible = seen(24);
            const float ry = y;
            const audiofx::Limits limits = param.limits;
            // A pull of the number goes along the same scale as the slider: 300 px from one end to the other.
            const double from = audiofx::toSlider(param.value, limits);
            kfEffect = fid;
            stopwatchRow(rid, label.c_str(), audiofx::shown(param.value, limits), Json::array(), false,
                         [key, limits, send, refreshClip](double t) {
                             send(key, audiofx::fromSlider(t, limits));
                             refreshClip();
                         },
                         from, 1.0 / 300, nullptr, nullptr);
            const Rect track{b.x + 244, ry + 11, split - b.x - 244 - 24, 2};
            if (!visible || track.w < 60) continue;
            const float knob = track.x + track.w * float(from);
            const std::string sid = "ec:slide:" + rid;
            m_c->fillRoundRect(track, 1, T(C::sliderTrack));
            // A value that can go both ways is filled from its zero.
            const float zero = limits.lo < 0 && limits.hi > 0 ? track.x + track.w * float(audiofx::toSlider(0, limits)) : track.x;
            m_c->fillRect({std::min(zero, knob), track.y, std::fabs(knob - zero), 2}, T(C::text));
            m_c->fillRoundRect({knob - 6, ry + 6, 12, 12}, 6, T(C::knobFill));
            m_c->strokeRoundRect({knob - 6, ry + 6, 12, 12}, 6, 2, T(hot(sid) ? C::accent : C::text));
            hit({track.x - 8, ry + 1, track.w + 16, 22}, sid, Cursor::SizeWE).down = [this, track, key, limits, send, refreshClip](const Mouse& m) {
                beginStep();
                const auto go = [track, key, limits, send, refreshClip](const Mouse& mm) {
                    send(key, audiofx::fromSlider((mm.x - track.x) / track.w, limits));
                    refreshClip();
                };
                go(m);
                startDrag(go, [this](const Mouse&) { edited(); }, Cursor::SizeWE);
            };
        }
    }
    m_effectLength = y + m_effectScroll - top + 12;
    // where an effect being carried would go: the line between two bars
    if (m_effectDropAt >= 0) {
        float line = -1;
        for (const auto& row : m_effectRows)
            if (line < 0 || std::fabs(row.y - m_effectDropAt) < std::fabs(line - m_effectDropAt)) line = row.y;
        if (std::fabs(y - m_effectDropAt) < std::fabs(line - m_effectDropAt)) line = y;
        if (line >= 0) m_c->fillRect({b.x, line - 1, split - b.x, 2}, T(C::accent));
    }
    m_c->popClip();
    // The playhead through the right column.
    if (local >= 0 && local <= cDur) {
        const float px = m_c->onPixel(xOf(local));
        m_c->fillRect({px, b.y + 30, 1, b.h - 30}, T(C::accent));
        icon("marker2", {px - 4.5f, b.y + 14, 9, 12}, C::accent);
    }
}

void Editor::editEffect(qd_id fx, const char* what, int value) {
    if (!m_project || !m_effectClip) return;
    if (qd_clip_effect_edit(m_project, m_seq, m_effectClip, fx, what, value) != 1) {
        logEvent("Effect Controls", qd_last_error());
        return;
    }
    if (std::string_view(what) == "remove") m_effectChosen.clear();
    edited();
}

// An effect put down: before the first bar of its own kind that is below the pointer, or after the last.
void Editor::dropEffect(qd_id fx, bool audio, int from) {
    const float at = m_effectDropAt;
    m_effectDropAt = -1;
    if (at < 0) return;
    int to = 0;
    for (const auto& row : m_effectRows)
        if (row.audio == audio && row.fx != fx && row.y + 13 < at) to = std::max(to, row.place + (row.place > from ? 0 : 1));
    if (to != from) editEffect(fx, "move", to);
}

bool Editor::removeChosenEffect() {
    for (const auto& row : m_effectRows)
        if (row.id == m_effectChosen) {
            editEffect(row.fx, "remove", 0);
            return true;
        }
    return false;
}

// Right-click on a keyframe (board Keyframes): its interpolation, clear, copy, paste at the playhead.
void Editor::keyframeMenu(qd_id clip, qd_id fx, const std::string& prop, double clipStart, double k, int kind, float x, float y) {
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
    // Auto and Continuous Bezier move the curve's handles on their own; the engine's keyframes have one ease curve,
    // so these two wait for handles in the engine.
    std::vector<MenuItem> kinds = {item("Linear", "kind:0", kind == 0), item("Bezier", "kind:1", kind == 1),
                                   item("Auto Bezier", "", false, false), item("Continuous Bezier", "", false, false),
                                   item("Hold", "kind:4", kind == 4), item("Ease In", "kind:5", kind == 5), item("Ease Out", "kind:6", kind == 6)};
    std::vector<MenuItem> items = kinds;
    items.push_back(sep);
    MenuItem temporal;
    temporal.label = "Temporal Interpolation";
    temporal.submenu = true;
    temporal.items = kinds;
    items.push_back(temporal);
    items.push_back(item("Spatial Interpolation", "", false, false));
    items.push_back(sep);
    items.push_back(item("Clear", "clear", false));
    items.push_back(item("Copy", "copy", false));
    items.push_back(item("Paste", "paste", false, m_kfCopy.valid && m_kfCopy.prop == prop && m_kfCopy.effect == fx));
    const std::string c = menu(items, x, y);
    if (c.rfind("kind:", 0) == 0) {
        if (qd_keyframe_set_kind(m_project, m_seq, clip, fx, prop.c_str(), k, std::stoi(c.substr(5))) == 1) edited();
    } else if (c == "clear") {
        if (qd_keyframe_remove(m_project, m_seq, clip, fx, prop.c_str(), k) == 1) edited();
    } else if (c == "copy") {
        // the value at the keyframe, read from the engine
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" +
                              std::to_string(clip) + "\",\"time\":" + std::to_string(clipStart + k) + "}}";
        auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
        if (!r) return;
        const Json& ci = r.value().at("result");
        m_kfCopy = {};
        m_kfCopy.effect = fx;
        m_kfCopy.prop = prop;
        m_kfCopy.kind = kind;
        if (fx == 0) {
            const Json& v = prop == "volume" ? ci.at("volumeDb") : ci.at("motion").at(prop);
            if (v.isArray()) for (const auto& e : v.asArray()) m_kfCopy.values.push_back(e.asNumber());
            else m_kfCopy.values.push_back(v.asNumber());
        } else {
            for (const auto& e : ci.at("effects").asArray())
                if (e.at("id").isString() ? std::strtoull(e.at("id").asString().c_str(), nullptr, 10) == fx : qd_id(e.at("id").asNumber()) == fx)
                    for (const auto& pj : e.at("params").asArray())
                        if (pj.at("key").asString() == prop) {
                            if (pj.at("value").isArray()) for (const auto& e2 : pj.at("value").asArray()) m_kfCopy.values.push_back(e2.asNumber());
                            else if (pj.at("value").isNumber()) m_kfCopy.values.push_back(pj.at("value").asNumber());
                        }
        }
        m_kfCopy.valid = !m_kfCopy.values.empty();
    } else if (c == "paste" && m_kfCopy.valid) {
        const double local = m_position - clipStart;
        int ok = 0;
        if (fx == 0 && prop == "volume") ok = qd_clip_set_volume(m_project, m_seq, clip, m_kfCopy.values[0], local);
        else if (fx == 0)
            ok = qd_clip_set_motion(m_project, m_seq, clip, prop.c_str(), m_kfCopy.values[0], m_kfCopy.values.size() > 1 ? m_kfCopy.values[1] : 0, local, 0);
        else ok = qd_effect_set(m_project, m_seq, clip, fx, prop.c_str(), m_kfCopy.values.data(), int(m_kfCopy.values.size()), local);
        if (ok == 1) {
            (void)qd_keyframe_set_kind(m_project, m_seq, clip, fx, prop.c_str(), local, m_kfCopy.kind);
            edited();
        }
    }
    reloadClip();
}

}  // namespace fd
