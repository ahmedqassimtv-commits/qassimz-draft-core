// FilmDraft Pro 2027 - Effect Controls (board "EffectControls"): the selected clip's Motion, Opacity, Time
// Remapping, its effects and its Volume, each property with its stopwatch, value, keyframe navigator, and on the
// right the clip's own little timeline with its keyframes and the playhead.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
constexpr Color kRowSelected = rgba(0xF0A34A14), kHeaderOpen = rgba(0xF0A34A1F), kHeader = rgb(0x232323);
constexpr Color kLine = rgba(0xFFFFFF14), kTick = rgba(0xFFFFFF40);
}  // namespace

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
        text(lab, {xOf(t), b.y + 8, 40, 11}, 9.5f, C::textFaint, 400, 0, true);
        m_c->fillRect({xOf(t), b.y + 20, 1, 5}, T(kTick));
    }
    auto& rh = hit({right.x, b.y, right.w, 30}, "ec:ruler", Cursor::Hand);
    rh.down = [this, xOf, tx0, tx1, cStart, cDur](const Mouse& m) {
        auto go = [this, tx0, tx1, cStart, cDur](const Mouse& mm) { seek(cStart + std::clamp((mm.x - tx0) / (tx1 - tx0), 0.f, 1.f) * cDur); };
        go(m);
        startDrag(go, nullptr, Cursor::Hand);
        (void)xOf;
    };
    // Rows.
    float y = b.y + 36;
    m_c->pushClip({b.x, y, b.w, b.bottom() - y});
    auto sectionLabel = [&](const char* s) {
        text(s, {b.x + 10, y, 100, 13}, 11, C::textFaint, 600);
        y += 19;
    };
    auto stopwatchRow = [&](const std::string& id, const char* label, const std::string& value, const Json& keys, bool animated,
                            std::function<void(double)> scrub, double v0, double perPx, std::function<void()> toggle,
                            std::function<void()> addKey) {
        const Rect row{b.x, y, b.w, 24};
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
            for (double k : ks) {
                const float kx = xOf(k);
                m_c->fillPolygon({{kx, y + 7}, {kx + 5, y + 12}, {kx, y + 17}, {kx - 5, y + 12}}, T(C::accent));
                hit({kx - 6, y + 4, 12, 16}, "ec:key:" + id + std::to_string(k)).down = [this, cStart, k](const Mouse&) { seek(cStart + k); };
            }
        }
        hit(row, "ecrow:" + id);
        m_c->fillRect({split, y, 1, 24}, T(kLine));
        y += 24;
    };
    auto header = [&](const std::string& id, const std::string& name, bool open, bool selected) {
        const Rect row{b.x, y, b.w, 26};
        m_c->fillRect(row, T(selected ? kHeaderOpen : kHeader));
        icon(open ? "chevron-down" : "chevron-right", {b.x + 8, y + 8, 10, 10}, C::textMuted);
        text("fx", {b.x + 24, y + 6, 12, 13}, 10, C::accent, 600);
        text(name, {b.x + 44, y + 6, split - b.x - 130, 14}, 12, C::textStrong, 600);
        iconButton("ec:reset:" + id, "undo", {split - 24, y + 5, 16, 16}, 12, C::textMuted, nullptr);
        // the clip's span on the right
        m_c->fillRoundRect({xOf(0), y + 8, xOf(cDur) - xOf(0), 10}, 2, T(kLabels[0].clip));
        m_c->fillRect({split, y, 1, 26}, T(kLine));
        y += 26;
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
    auto toggle = [this, clip, local, refreshClip, &mo](const char* prop, bool on, double x, double yv) {
        if (on) qd_clip_clear_keyframes(m_project, m_seq, clip, 0, prop);
        else qd_clip_set_motion(m_project, m_seq, clip, prop, x, yv, local, 0);
        (void)mo;
        refreshClip();
        edited();
    };
    bool isVideo = true;
    for (const auto& c : m_clips)
        if (c.id == clip) isVideo = m_tracks[c.track].video;
    char v[64];
    if (isVideo) {
        sectionLabel("VIDEO");
        header("motion", "Motion", true, true);
        const auto& pos = mo.at("position").asArray();
        const double px = pos[0].asNumber(), py = pos[1].asNumber();
        std::snprintf(v, sizeof v, "%.1f %.1f", px + m_seqW / 2.0, py + m_seqH / 2.0);
        const bool pa = animated("position");
        stopwatchRow("position", "Position", v, keys.at("position"), pa, [=](double nx) { motion("position", nx, py, pa); }, px, 1,
                     [=] { toggle("position", pa, px, py); }, [=] { motion("position", px, py, true); });
        const double sc = mo.at("scale").asArray()[0].asNumber();
        std::snprintf(v, sizeof v, "%.1f", sc * 100);
        const bool sa = animated("scale");
        stopwatchRow("scale", "Scale", v, keys.at("scale"), sa, [=](double s) { motion("scale", std::max(0.0, s), std::max(0.0, s), sa); }, sc,
                     0.005, [=] { toggle("scale", sa, sc, sc); }, [=] { motion("scale", sc, sc, true); });
        const double rot = mo.at("rotation").asNumber();
        std::snprintf(v, sizeof v, "%.1f°", rot);
        const bool ra = animated("rotation");
        stopwatchRow("rotation", "Rotation", v, keys.at("rotation"), ra, [=](double r) { motion("rotation", r, 0, ra); }, rot, 0.5,
                     [=] { toggle("rotation", ra, rot, 0); }, [=] { motion("rotation", rot, 0, true); });
        const auto& an = mo.at("anchor").asArray();
        const double ax = an[0].asNumber(), ay = an[1].asNumber();
        std::snprintf(v, sizeof v, "%.1f %.1f", ax + m_seqW / 2.0, ay + m_seqH / 2.0);
        const bool aa = animated("anchor");
        stopwatchRow("anchor", "Anchor Point", v, keys.at("anchor"), aa, [=](double nx) { motion("anchor", nx, ay, aa); }, ax, 1,
                     [=] { toggle("anchor", aa, ax, ay); }, [=] { motion("anchor", ax, ay, true); });
        header("opacity", "Opacity", true, false);
        const double op = mo.at("opacity").asNumber();
        std::snprintf(v, sizeof v, "%.1f %%", op * 100);
        const bool oa = animated("opacity");
        stopwatchRow("opacity", "Opacity", v, keys.at("opacity"), oa, [=](double o) { motion("opacity", std::clamp(o, 0.0, 1.0), 0, oa); }, op,
                     0.005, [=] { toggle("opacity", oa, op, 0); }, [=] { motion("opacity", op, 0, true); });
        text("Blend Mode", {b.x + 40, y + 5, 110, 14}, 12, C::textMuted);
        std::string blend = mo.at("blend").asString();
        if (!blend.empty()) blend[0] = char(std::toupper(static_cast<unsigned char>(blend[0])));
        text(blend + " ▾", {b.x + 156, y + 5, 140, 13}, 11, C::accent, 400, 0, true);
        m_c->fillRect({split, y, 1, 24}, T(kLine));
        y += 24;
        header("timeremap", "Time Remapping", false, false);
        for (const auto& fx : ci.at("effects").asArray()) {
            const qd_id fid = std::strtoull(fx.at("id").asString().c_str(), nullptr, 10);
            header("fx" + fx.at("id").asString(), fx.at("name").asString(), true, false);
            for (const auto& pj : fx.at("params").asArray()) {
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
                    text(pj.at("value").asString(), {b.x + 156, y + 5, split - b.x - 170, 14}, 11, C::accent);
                    m_c->fillRect({split, y, 1, 24}, T(kLine));
                    y += 24;
                }
            }
        }
        y += 6;
    }
    sectionLabel("AUDIO");
    header("volume", "Volume", true, !isVideo);
    const double db = ci.at("volumeDb").asNumber();
    std::snprintf(v, sizeof v, "%.1f dB", db);
    const bool va = animated("volume");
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
    m_c->popClip();
    // The playhead through the right column.
    if (local >= 0 && local <= cDur) {
        const float px = xOf(local);
        m_c->fillRect({px, b.y + 30, 1, b.h - 30}, T(C::accent));
        icon("marker2", {px - 4.5f, b.y + 14, 9, 12}, C::accent);
    }
}

}  // namespace fd
