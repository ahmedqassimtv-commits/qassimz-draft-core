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
#include <set>
#include <string>
#include <vector>

#include "../../shared/ClipLook.h"
#include "AudioFxRows.h"
#include "Editor.h"
#include "Style.h"
#include "qd/audio/DynamicsCurve.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::string timecode(double seconds, double fps);  // Panels.cpp

namespace {
constexpr Color kRowSelected = rgba(0xFFFFFF0A), kHeaderOpen = rgb(0x2C2C2C), kHeader = rgb(0x262626);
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
            // A title and a sentence are drawn as they are. A value without a value is a state the board was drawn in
            // ("Tracked 412 of 412 frames"): nothing of this clip, so it is not shown.
            const std::string kind = row.at("kind").isString() ? row.at("kind").asString() : std::string();
            if (kind == "value" && row.at("value").isString() && row.at("value").asString().empty()) continue;
            plan.push_back((kind == "heading" ? "head:" : kind == "note" ? "note:" : "board:") + label);
        }
    }
    for (std::size_t i = 0; i < engineLabels.size(); ++i)
        if (!used[i]) plan.push_back("live:" + std::to_string(i));
    return plan;
}

void Editor::paintEffectControls(const Rect& b) {
    if (const TransitionView* mix = pickedTransition()) {
        paintTransitionControls(b, *mix);
        return;
    }
    if (m_clipInfo.isNull() || !m_clipInfo.isObject()) {
        text(m_project ? "Select a clip in the Timeline to see its effects" : "", {b.x + 10, b.y + b.h / 2 - 8, b.w - 20, 16}, 12,
             C::textOff, 400, 1);
        return;
    }
    const Json& ci = m_clipInfo;
    const qd_id clip = std::strtoull(ci.at("id").asString().c_str(), nullptr, 10);
    const double cStart = ci.at("start").asNumber(), cDur = std::max(1e-6, ci.at("duration").asNumber());
    const double local = m_position - cStart;
    const bool file = onFile();
    std::size_t trackAt = 0;
    Color labelled = kLabels[0].clip;
    for (const ClipView& c : m_clips)
        if (c.id == clip) trackAt = c.track, labelled = clipLabel(c);
    // Columns: properties on the left (513 of 952 on the board), the clip's timeline on the right, which can be put away.
    const bool timed = prefBool("Effect Controls", "Show Timeline View", true) && b.w >= 480;
    const float split = timed ? std::round(b.x + std::max(320.f, std::min(b.w - 160, b.w * 0.539f))) : b.right();
    const Rect right{split + 1, b.y, std::max(0.f, b.right() - split - 1), b.h};
    const float foot = b.bottom() - 26;
    // The clip's file on one tab, the clip in its sequence on the other; the arrow chooses another clip at the playhead.
    m_c->fillRect({b.x, b.y + 30, b.w, 1}, T(kLine));
    const std::string clipName = ci.at("name").asString(), media = ci.at("media").asString();
    {
        const float room = (split - b.x - 48) / 2;
        const auto tab = [&](const std::string& id, float x, const std::string& what, bool on, bool list) {
            const std::string label = what + " \u00b7 " + clipName;
            const float w = std::min(room, measure(label, 11.5f, on ? 600 : 400) + (list ? 30 : 18));
            const Rect r{x, b.y + 4, w, 22};
            m_c->fillRoundRect(r, 4, T(on ? C::controlRaised : lit(id, C::control, C::pill)));
            ownText(label, {r.x + 9, r.y + 4, r.w - (list ? 28 : 16), 14}, 11.5f, on ? C::textStrong : C::textMuted, on ? 600 : 400);
            if (list) icon("chevron-down", {r.right() - 16, r.y + 7, 9, 9}, C::textMuted);
            return r;
        };
        int item = -1;
        for (std::size_t i = 0; i < m_media.size(); ++i)
            if (m_media[i].path == media) item = int(i);
        const auto ownTrack = std::ranges::find_if(m_clips, [this](const ClipView& c) { return !m_selected.empty() && c.id == *m_selected.begin(); });
        const bool can = item >= 0 && ownTrack != m_clips.end() && ownTrack->kind == "media" && ownTrack->track < m_tracks.size() && m_tracks[ownTrack->track].video;
        const Rect one = tab("ec:tab:source", b.x + 8, shownText("Source"), file, false);
        auto& sh = hit(one, "ec:tab:source", can ? Cursor::Hand : Cursor::Arrow);
        if (can) {  // what is put on here is seen wherever the file is used; pressed twice, the file itself opens
            sh.down = [this](const Mouse&) {
                m_fileOf = *m_selected.begin();
                m_effectChosen.clear();
                reloadClip();
            };
            sh.dbl = [this, item](const Mouse&) { openInSource(item); };
        } else sh.tipWhy = shownText("This clip has no file of its own.");
        const Rect two = tab("ec:tab:clip", one.right() + 4, m_seqName, !file, true);
        hit(two, "ec:tab:clip", Cursor::Hand).down = [this, file, clip, x = two.x, y = two.bottom() + 2](const Mouse&) {
            if (file) {
                m_fileOf = 0;
                m_effectChosen.clear();
                reloadClip();
                return;
            }
            std::vector<MenuItem> items;
            for (const ClipView& c : m_clips)
                if (c.track < m_tracks.size() && (c.id == clip || (m_position >= c.start && m_position < c.start + c.duration))) {
                    MenuItem it;
                    it.label = m_tracks[c.track].label + "  " + c.name;
                    it.command = std::to_string(c.id);
                    it.checked = c.id == clip;
                    items.push_back(std::move(it));
                }
            if (const std::string pick = menu(items, x, y); !pick.empty()) {
                m_selected = {std::strtoull(pick.c_str(), nullptr, 10)};
                refresh();
            }
        };
        iconButton("ec:timed", timed ? "chevron-right" : "chevron-left", {split - 24, b.y + 6, 18, 18}, 10, C::textMuted, [this, timed] {
            m_prefs[prefKey("Effect Controls", "Show Timeline View")] = !timed;
            savePrefs();
        });
        m_nextHits.back().tip = shownText("Show/Hide Timeline View");
    }
    // The clip's timeline: the stretch of it in view across the right column, with marks along it.
    if (m_effectSpanOf != clip) m_effectSpanOf = clip, m_effectSpan = {0, 1};
    // Pinned to the clip it goes no further than the clip does; else the whole sequence is there to go through.
    const bool pinned = option("Pin to Clip");
    const double lowest = pinned ? 0 : -cStart, whole = pinned ? cDur : std::max(cDur, std::max(m_duration, cStart + cDur));
    const double seenFrom = lowest + m_effectSpan[0] * whole, seenLong = std::max(1e-6, (m_effectSpan[1] - m_effectSpan[0]) * whole);
    const float tx0 = right.x + 12, tx1 = std::max(right.x + 13, right.right() - 14);
    auto xOf = [&](double t) { return tx0 + float((t - seenFrom) / seenLong) * (tx1 - tx0); };
    const auto inView = [&](float x) { return timed && x >= tx0 - 7 && x <= tx1 + 7; };
    m_keySpots.clear();
    if (timed) {
        m_c->fillRect({split, b.y, 1, 30}, T(kLine));
        double step = 1;
        for (double s : {0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 30.0, 60.0, 300.0, 600.0})
            if ((step = s) / seenLong * (tx1 - tx0) >= 90) break;
        for (double t = std::ceil(seenFrom / step - 1e-9) * step; t <= seenFrom + seenLong + 1e-9; t += step) {
            const double said = std::max(0.0, pinned ? t : t + cStart);
            char lab[24];
            if (step < 1) std::snprintf(lab, sizeof lab, "%02d:%04.1f", int(said) / 60, std::fmod(said, 60));
            else std::snprintf(lab, sizeof lab, "%02d:%02d", int(said + 1e-6) / 60, int(said + 1e-6) % 60);
            const bool last = xOf(t) + 34 > b.right();  // the last mark has no room on its right
            text(lab, {last ? xOf(t) - 42 : xOf(t), b.y + 8, 40, 11}, 9.5f, C::textFaint, 400, last ? 2 : 0, true);
            m_c->fillRect({xOf(t), b.y + 20, 1, 5}, T(kTick));
        }
        auto& rh = hit({right.x, b.y, right.w, 30}, "ec:ruler", Cursor::Hand);
        rh.down = [this, tx0, tx1, cStart, seenFrom, seenLong](const Mouse& m) {
            auto go = [this, tx0, tx1, cStart, seenFrom, seenLong](const Mouse& mm) { seek(cStart + seenFrom + std::clamp((mm.x - tx0) / (tx1 - tx0), 0.f, 1.f) * seenLong); };
            go(m);
            startDrag(go, nullptr, Cursor::Hand);
        };
        // The clip itself, in its label's colour, over the keyframes.
        const float c0 = std::max(tx0, xOf(0)), c1 = std::min(tx1, xOf(cDur));
        if (c1 > c0) {
            const auto look = cliplook::picture(labelled);
            m_c->fillRoundRect({c0, b.y + 35, c1 - c0, 17}, 2, T(look.fill));
            ownText(clipName, {c0 + 6, b.y + 37, c1 - c0 - 12, 13}, 11, T(look.name));
        }
    }
    // Rows, from where the list is scrolled to. A row out of sight is counted and neither drawn nor pressed: a press on
    // the panel below, or on the path above, must never reach a value scrolled under it.
    const float top = b.y + 31;
    m_effectScroll = std::clamp(m_effectScroll, 0.f, std::max(0.f, m_effectLength - (foot - top)));
    hit({b.x, top, b.w, foot - top}, "ec:list").wheel = [this](float notches, unsigned) { m_effectScroll -= notches * 48; };
    float y = b.y + 32 - m_effectScroll;
    const auto seen = [&](float h) { return y >= top - 2 && y + h <= foot + h * 0.7f; };
    m_effectRows.clear();
    m_effectClip = clip;
    const std::size_t firstRow = m_nextHits.size();
    m_c->pushClip({b.x, top, b.w, foot - top});
    const std::string only = prefString("Effect Controls", "Show", "All Properties");
    // A section - what is seen, what is heard - opens and closes with its triangle.
    const auto section = [&](const char* name) {
        const std::string id = std::string("section:") + name;
        const bool open = !m_effectsClosed.count(id);
        if (seen(22)) {
            const Rect r{b.x, y, split - b.x, 22};
            hoverGround("ec:" + id, r, 0, kHeader);
            chevron("ec:" + id, open, {r.x + 8, y + 6, 10, 10}, C::textMuted);
            text(name, {r.x + 24, y + 4, 200, 14}, 12, C::text, 600);
            hit(r, "ec:" + id, Cursor::Hand).down = [this, id](const Mouse&) {
                if (!m_effectsClosed.erase(id)) m_effectsClosed.insert(id);
            };
        }
        y += 24;
        return open;
    };
    // The keyframes' property for the row being drawn (board Keyframes: shapes and the right-click menu).
    qd_id kfEffect = 0;
    std::string kfProp;
    const Json* kfKinds = nullptr;
    // A number of a row: pulled, or typed after a double click (valueCell). A place has two of them, side by side.
    struct Number {
        double value, lo, hi, perPx;
        std::function<void(double)> set;
    };
    struct Row {
        std::string id, label;
        std::vector<Number> numbers;
        const char* unit = "";
        std::function<void(const Rect&)> draw;  // what is not a number: a list, a tick, a colour
        const Json* keys = nullptr;
        std::function<void()> toggle, addKey;   // the stopwatch, and the key between the two arrows
        std::function<void()> reset;            // back to what it was at first; empty: it is that already
        std::optional<std::array<double, 2>> slide;  // the slider's ends, where a typed number may go further
        std::function<double(double)> along, atPlace;  // the slider's own scale (0..1), where it is not an even one
    };
    const float labelW = std::clamp((split - b.x) * 0.4f, 110.f, 230.f), valueX = b.x + 40 + labelW + 8;
    auto stopwatchRow = [&](const Row& r) {
        const std::string& id = r.id;
        const bool animated = r.keys && r.keys->isArray() && r.keys->size() > 0;
        const bool slides = r.numbers.size() == 1 && r.numbers[0].hi - r.numbers[0].lo < 1e5, open = (slides || animated) && m_effectSliders.count(id);
        const float high = !open ? 24.f : animated && timed ? 142.f : slides ? 46.f : 24.f;
        if ((only == "Only Keyframed" && !animated) || (only == "Only Edited" && !animated && !r.reset)) return;
        const Rect row{b.x, y, b.w, 24};
        if (!seen(high)) { y += high; return; }
        hoverGround("ecrow:" + id, row, 0, kRowSelected);
        auto& ground = hit(row, "ecrow:" + id);
        if (timed) ground.down = [this, right](const Mouse& m) { if (m.x >= right.x) markKeys(m); };  // a frame drawn around keyframes
        if (slides || animated) {
            chevron("ec:slide:" + id, open, {b.x + 7, y + 7, 10, 10}, C::textFaint);
            hit({b.x + 3, y, 15, 24}, "ec:slide:" + id, Cursor::Hand).down = [this, id](const Mouse&) {
                if (!m_effectSliders.erase(id)) m_effectSliders.insert(id);
            };
        }
        iconButton("ec:watch:" + id, "stopwatch", {b.x + 19, y + 3, 18, 18}, 12, animated ? C::accent : r.toggle ? C::textMuted : C::textOff, r.toggle);
        text(r.label, {b.x + 40, y + 5, labelW, 14}, 12, C::textMuted);
        if (r.draw) r.draw({valueX, y, split - 72 - valueX, 24});
        // Each number has a place of its own: one that grows longer does not push the next.
        const float place = std::min(72.f, (split - 72 - valueX) / float(std::max<std::size_t>(1, r.numbers.size())));
        for (std::size_t i = 0; i < r.numbers.size(); ++i) {
            const Number& n = r.numbers[i];
            m_fineValue = n.hi - n.lo <= 20;
            valueCell("ec:val:" + id + (i ? ":" + std::to_string(i) : ""), valueX + place * float(i), y + 12, n.value, i + 1 == r.numbers.size() ? r.unit : "", n.lo, n.hi, n.perPx, true, n.set);
        }
        m_fineValue = false;
        if (r.reset) {
            auto& back = hit({split - 68, y + 4, 16, 16}, "ec:back:" + id, Cursor::Hand);
            icon("undo", {split - 66, y + 6, 12, 12}, lit("ec:back:" + id, C::text, C::textFaint));
            back.tip = "Reset Parameter";
            back.down = [go = r.reset](const Mouse&) { go(); };
        } else {  // nothing to put back: the arrow is there and rests, so that the column is one column
            icon("undo", {split - 66, y + 6, 12, 12}, ControlInk::off);
        }
        if (open && animated && timed) paintKeyGraph({right.x, y + 26, right.w, high - 28}, clip, kfEffect, kfProp, xOf);
        if (open && slides) {  // the slider: the whole of what the setting can be, end to end
            Number n = r.numbers[0];
            if (r.slide) n.lo = (*r.slide)[0], n.hi = (*r.slide)[1];
            const float sx = b.x + 40, sw = std::max(60.f, split - 76 - sx), sy = y + 30;
            const auto figure = [](double q) {
                char t[24];
                std::snprintf(t, sizeof t, std::fabs(q - std::round(q)) < 1e-4 ? "%.0f" : "%.2f", q);
                return std::string(t);
            };
            const auto along = [&r, &n](double q) { return r.along ? r.along(q) : (q - n.lo) / std::max(1e-9, n.hi - n.lo); };
            sliderMark("ec:slider:" + id, sx, sx + sw, sy, along(n.value));
            text(figure(n.lo), {sx, sy + 5, 70, 11}, 9.5f, C::textFaint, 400, 0, true);
            text(figure(n.hi), {sx + sw - 70, sy + 5, 70, 11}, 9.5f, C::textFaint, 400, 2, true);
            hit({sx - 6, sy - 9, sw + 12, 18}, "ec:slider:" + id, Cursor::Hand).down = [this, n, sx, sw, atPlace = r.atPlace](const Mouse& m) {
                const auto go = [n, sx, sw, atPlace](const Mouse& mm) {
                    const double t = std::clamp((mm.x - sx) / sw, 0.f, 1.f);
                    n.set(atPlace ? atPlace(t) : n.lo + t * (n.hi - n.lo));
                };
                startDrag(go, [this](const Mouse&) { edited(); }, Cursor::Hand);
                go(m);
            };
        }
        // Keyframe navigator: previous, add / remove at the playhead, next.
        if (animated) {
            std::vector<double> ks;
            for (const auto& k : r.keys->asArray()) ks.push_back(k.asNumber());
            const float nx = split - 46;
            iconButton("ec:prev:" + id, "chevron-left", {nx - 2, y + 5, 14, 14}, 10, C::textMuted, [this, ks, cStart, local] {
                double best = -1;
                for (double k : ks)
                    if (k < local - 1e-6) best = k;
                if (best >= 0) seek(cStart + best);
            });
            const bool here = std::ranges::any_of(ks, [local](double k) { return std::fabs(k - local) < 0.02; });
            iconButton("ec:add:" + id, "key-f", {nx + 10, y + 5, 14, 14}, 10, here ? C::accent : C::textMuted, r.addKey);
            iconButton("ec:next:" + id, "chevron-right", {nx + 22, y + 5, 14, 14}, 10, C::textMuted, [this, ks, cStart, local] {
                for (double k : ks)
                    if (k > local + 1e-6) { seek(cStart + k); return; }
            });
            for (std::size_t ki = 0; ki < ks.size(); ++ki) {
                const double k = ks[ki];
                const float kx = xOf(k), cy = y + 12;
                if (!inView(kx)) continue;
                const int kind = kfKinds && kfKinds->isArray() && ki < kfKinds->size() ? int(kfKinds->asArray()[ki].asNumber()) : 0;
                const KeyAt own{clip, kfEffect, kfProp, k};
                const Color kc = keyChosen(own) ? T(C::accent) : rgb(0xDBDBDB);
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
                if (kfKinds) m_keySpots.push_back({own, kx, cy});
                // Pressed it is chosen and the playhead goes to it; pulled, it goes to another moment, and every other
                // chosen one with it. Shift and Ctrl choose several.
                kh.down = [this, own, cStart, cDur, per = seenLong / double(tx1 - tx0)](const Mouse& m) { pressKey(own, m, cStart, cDur, per); };
                kh.right = [this, own, cStart, kind](const Mouse& m) {
                    if (!keyChosen(own)) m_chosenKeys = {own};
                    m_focus = "effect_controls";
                    keyframeMenu(own, cStart, kind, m.x, m.y);
                };
            }
        }
        m_c->fillRect({split, y, 1, high}, T(kLine));
        y += high;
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
        if (file && !bar.fx) return false;  // a file has no place in the frame: only what is put on it
        const bool open = !m_effectsClosed.count(id), chosen = m_effectChosen == id;
        const Rect row{b.x, y, b.w, 26};
        if (bar.fx) m_effectRows.push_back({id, bar.fx, bar.audio, bar.place, y});
        if (!seen(26)) { y += 26; return open; }
        if (chosen) m_c->fillRect(row, T(kHeaderOpen));
        else hoverGround("ec:bar:" + id, row, 0, kHeader);
        chevron("ec:open:" + id, open, {b.x + 8, y + 8, 10, 10}, C::textMuted);
        text(name, {b.x + 44, y + 6, split - b.x - 130, 14}, 12, bar.on ? C::text : C::textOff);
        m_c->fillRect({split, y, 1, 26}, T(kLine));
        auto& hh = hit({b.x, y, split - b.x, 26}, "ec:bar:" + id);
        hh.down = [this, id, bar](const Mouse& m) {
            m_effectChosen = id;
            m_chosenKeys.clear();
            m_focus = "effect_controls";
            if (!bar.fx) return;
            const float y0 = m.y;
            startDrag([this, y0](const Mouse& mm) { if (m_effectDropAt >= 0 || std::fabs(mm.y - y0) > 5) m_effectDropAt = mm.y; },
                      [this, bar](const Mouse&) { dropEffect(bar.fx, bar.audio, bar.place); }, Cursor::Arrow);
        };
        hh.dbl = [this, id](const Mouse&) { if (!m_effectsClosed.erase(id)) m_effectsClosed.insert(id); };
        hh.right = [this, id, bar, clip, name](const Mouse& m) {
            m_effectChosen = id;
            m_chosenKeys.clear();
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
            const std::string pick = menu({item("Enabled", "on", bar.fx != 0, bar.on), item("Edit…", "edit", bar.audio), item("Reset", "reset", bool(bar.reset)), sep,
                                           item("Move Up", "up", bar.fx != 0 && bar.place > 0), item("Move Down", "down", bar.fx != 0), sep,
                                           item("Save Preset…", "preset", bar.fx != 0), item("Clear", "clear", bar.fx != 0)}, m.x, m.y);
            if (pick == "reset") bar.reset();
            else if (pick == "edit") openSoundWindow(clip, bar.fx);
            else if (pick == "on") editEffect(bar.fx, "enable", bar.on ? 0 : 1);
            else if (pick == "up") editEffect(bar.fx, "move", bar.place - 1);
            else if (pick == "down") editEffect(bar.fx, "move", bar.place + 1);
            else if (pick == "clear") editEffect(bar.fx, "remove", 0);
            else if (pick == "preset") askEffectPreset(clip, bar.fx, name);
        };
        hit({b.x + 2, y, 20, 26}, "ec:open:" + id, Cursor::Hand).down = [this, id](const Mouse&) {
            if (!m_effectsClosed.erase(id)) m_effectsClosed.insert(id);
        };
        const Rect fx{b.x + 21, y + 4, 18, 18};
        hoverGround("ec:fx:" + id, fx, 3, C::hoverFill, bar.fx);
        icon("fx-clip", {fx.x + 2, y + 6, 14, 14}, bar.on ? C::text : C::textOff);
        if (!bar.on) m_c->fillRect({fx.x + 3, y + 12.5f, 12, 1}, T(C::textOff));
        auto& fh = hit(fx, "ec:fx:" + id, bar.fx ? Cursor::Hand : Cursor::Arrow);
        fh.tip = bar.on ? "Turn this effect off" : "Turn this effect on";
        if (bar.fx) fh.down = [this, bar](const Mouse&) { editEffect(bar.fx, "enable", bar.on ? 0 : 1); };
        else fh.tipWhy = "It is part of the clip and cannot be turned off yet.";
        if (bar.audio) {
            iconButton("ec:window:" + id, "sliders", {split - 46, y + 5, 16, 16}, 12, C::textMuted, [this, clip, fx = bar.fx] { openSoundWindow(clip, fx); });
            m_nextHits.back().tip = "Open the effect in its own window";
        }
        iconButton("ec:reset:" + id, "undo", {split - 24, y + 5, 16, 16}, 12, bar.reset ? C::textMuted : C::textOff, bar.reset);
        y += 26;
        return open;
    };
    const Json& mo = ci.at("motion");
    const Json& keys = ci.at("keyframes");
    auto animated = [&](const char* p) { return keys.at(p).isArray() && keys.at(p).size() > 0; };
    auto refreshClip = [this] {
        m_clipInfo = readClipInfo();
        if (m_pb) qd_playback_refresh(m_pb);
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
    // Where in the picture an effect works: the buttons that make a mask, and the masks it has.
    const auto maskRows = [&](const Json* e, qd_id fx) {
        if (only != "All Properties" && !(e && e->contains("masks"))) return;
        if (seen(24)) {
            paintMaskTools(fx, b.x + 36, y + 12);
            m_c->fillRect({split, y, 1, 24}, T(kLine));
        }
        y += 24;
        if (e && e->contains("masks")) {
            const float from = y;
            y = paintMaskList(*e, fx, b.x + 40, split - 14, y);
            m_c->fillRect({split, from, 1, y - from}, T(kLine));
        }
    };
    if (isVideo && section("Video")) {
        const auto still = [this, clip](std::initializer_list<std::pair<const char*, std::array<double, 2>>> values) {
            for (const auto& [prop, v2] : values) {
                qd_clip_clear_keyframes(m_project, m_seq, clip, 0, prop);
                qd_clip_set_motion(m_project, m_seq, clip, prop, v2[0], v2[1], -1, 0);
            }
            edited();
        };
        if (header("motion", "Motion", {[still] { still({{"position", {0, 0}}, {"scale", {1, 1}}, {"rotation", {0, 0}}, {"anchor", {0, 0}}, {"antiFlicker", {0, 0}}, {"cropLeft", {0, 0}}, {"cropTop", {0, 0}}, {"cropRight", {0, 0}}, {"cropBottom", {0, 0}}}); }})) {
        const double W2 = m_seqW / 2.0, H2 = m_seqH / 2.0;
        const auto pair = [&](const char* prop) { const auto& a = mo.at(prop).asArray(); return std::array<double, 2>{a[0].asNumber(), a[1].asNumber()}; };
        const auto place = [&](const char* prop, const char* label) {
            const auto [px, py] = pair(prop);
            const bool on = animated(prop);
            kfEffect = 0;
            kfProp = prop;
            kfKinds = &ci.at("keyframeKinds").at(prop);
            Row r{prop, label, {{px + W2, -32000, 32000, 1, [=](double x) { motion(prop, x - W2, py, on); }}, {py + H2, -32000, 32000, 1, [=](double x) { motion(prop, px, x - H2, on); }}}};
            r.keys = &keys.at(prop);
            r.toggle = [=] { toggle(prop, on, px, py); };
            r.addKey = [=] { motion(prop, px, py, true); };
            if (on || px != 0 || py != 0) r.reset = [still, prop] { still({{prop, {0, 0}}}); };
            stopwatchRow(r);
        };
        place("position", "Position");
        {
            const auto [sx, sy] = pair("scale");
            const bool on = animated("scale"), apart = std::fabs(sx - sy) > 1e-6 || m_scaleApart.count(clip);
            kfEffect = 0;
            kfProp = "scale";
            kfKinds = &ci.at("keyframeKinds").at("scale");
            const auto part = [&](const char* id, const char* label, double now, std::function<void(double)> set, bool first) {
                Row r{id, label, {{now * 100, 0, 10000, 0.5, std::move(set)}}};
                r.unit = "%";
                r.slide = {0, 200};
                if (first) {
                    r.keys = &keys.at("scale");
                    r.toggle = [=] { toggle("scale", on, sx, sy); };
                    r.addKey = [=] { motion("scale", sx, sy, true); };
                    if (on || sx != 1 || sy != 1) r.reset = [still] { still({{"scale", {1, 1}}}); };
                }
                stopwatchRow(r);
            };
            if (apart) {
                part("scale", "Scale Height", sy, [=](double x) { motion("scale", sx, x / 100, on); }, true);
                part("scale:w", "Scale Width", sx, [=](double x) { motion("scale", x / 100, sy, on); }, false);
            } else {
                part("scale", "Scale", sx, [=](double x) { motion("scale", x / 100, x / 100, on); }, true);
                if (only == "All Properties") {  // the same as the height until Uniform Scale is off
                    if (seen(24)) {
                        text("Scale Width", {b.x + 40, y + 5, labelW, 14}, 12, C::textOff);
                        char same[24];
                        std::snprintf(same, sizeof same, "%.10g", std::round(sx * 1000) / 10);
                        text(same, {valueX, y + 5, 80, 14}, 12, C::textOff);
                        text("%", {valueX + measure(same, 12) + 4, y + 5, 20, 14}, 12, C::textOff);
                        auto& off = hit({valueX - 4, y + 2, 70, 20}, "ec:scale:off");
                        off.tip = shownText("Scale Width");
                        off.tipWhy = shownText("Turn Uniform Scale off to set the width by itself.");
                        m_c->fillRect({split, y, 1, 24}, T(kLine));
                    }
                    y += 24;
                }
            }
            if (seen(24)) {
                bool same = !apart;
                checkBox("ec:uniform", valueX, y + 5, same, "Uniform Scale", true, [this, clip, sx, on, motion](bool now) {
                    if (!now) { m_scaleApart.insert(clip); return; }
                    m_scaleApart.erase(clip);
                    motion("scale", sx, sx, on);
                    edited();
                });
                m_c->fillRect({split, y, 1, 24}, T(kLine));
            }
            y += 24;
        }
        {
            const double rot = mo.at("rotation").asNumber();
            const bool on = animated("rotation");
            kfEffect = 0;
            kfProp = "rotation";
            kfKinds = &ci.at("keyframeKinds").at("rotation");
            Row r{"rotation", "Rotation", {{rot, -36000, 36000, 0.5, [=](double x) { motion("rotation", x, 0, on); }}}};
            r.unit = "°";
            r.slide = {-180, 180};
            r.keys = &keys.at("rotation");
            r.toggle = [=] { toggle("rotation", on, rot, 0); };
            r.addKey = [=] { motion("rotation", rot, 0, true); };
            if (on || rot != 0) r.reset = [still] { still({{"rotation", {0, 0}}}); };
            stopwatchRow(r);
        }
        place("anchor", "Anchor Point");
        {
            const double soft = mo.at("antiFlicker").asNumber(0);
            const bool on = animated("antiFlicker");
            kfEffect = 0;
            kfProp = "antiFlicker";
            kfKinds = &ci.at("keyframeKinds").at("antiFlicker");
            m_fineValue = true;
            Row r{"antiFlicker", "Anti-flicker Filter", {{soft, 0, 1, 0.005, [=](double x) { motion("antiFlicker", x, 0, on); }}}};
            r.keys = &keys.at("antiFlicker");
            r.toggle = [=] { toggle("antiFlicker", on, soft, 0); };
            r.addKey = [=] { motion("antiFlicker", soft, 0, true); };
            if (on || soft != 0) r.reset = [still] { still({{"antiFlicker", {0, 0}}}); };
            stopwatchRow(r);
            m_fineValue = false;
        }
        for (const auto& [prop, label] : {std::pair{"cropLeft", "Crop Left"}, std::pair{"cropTop", "Crop Top"}, std::pair{"cropRight", "Crop Right"}, std::pair{"cropBottom", "Crop Bottom"}}) {
            const double off = mo.at(prop).asNumber();
            const bool on = animated(prop);
            kfEffect = 0;
            kfProp = prop;
            kfKinds = &ci.at("keyframeKinds").at(prop);
            Row r{prop, label, {{off, 0, 100, 0.25, [=, name = prop](double x) { motion(name, x, 0, on); }}}};
            r.unit = "%";
            r.keys = &keys.at(prop);
            r.toggle = [=, name = prop] { toggle(name, on, off, 0); };
            r.addKey = [=, name = prop] { motion(name, off, 0, true); };
            if (on || off != 0) r.reset = [still, name = prop] { still({{name, {0, 0}}}); };
            stopwatchRow(r);
        }
        }
        if (header("opacity", "Opacity", {[this, still, clip] {
                qd_clip_set_blend(m_project, m_seq, clip, "normal");
                still({{"opacity", {1, 0}}});
            }})) {
        const Json* held = nullptr;
        for (const auto& e : ci.at("effects").asArray())
            if (e.at("type").asString() == "fx.opacity.mask") held = &e;
        maskRows(held, held ? std::strtoull(held->at("id").asString().c_str(), nullptr, 10) : 0);
        const double op = mo.at("opacity").asNumber();
        const bool oa = animated("opacity");
        kfEffect = 0;
        kfProp = "opacity";
        kfKinds = &ci.at("keyframeKinds").at("opacity");
        Row r{"opacity", "Opacity", {{op * 100, 0, 100, 0.5, [=](double o) { motion("opacity", o / 100, 0, oa); }}}};
        r.unit = "%";
        r.keys = &keys.at("opacity");
        r.toggle = [=] { toggle("opacity", oa, op, 0); };
        r.addKey = [=] { motion("opacity", op, 0, true); };
        if (oa || op != 1) r.reset = [still] { still({{"opacity", {1, 0}}}); };
        stopwatchRow(r);
        if (seen(24)) {
            text("Blend Mode", {b.x + 40, y + 5, 110, 14}, 12, C::textMuted);
            const std::string blend = mo.at("blend").asString();
            const Rect field{valueX, y + 1, std::min(150.f, S::fit(split - 14 - valueX)), 22};
            std::string shown = "Normal";
            for (const auto& [k, n] : blendModes())
                if (blend == k) shown = n;
            picker("ec:blend", field, shown).down = [this, field, blend, clip](const Mouse&) {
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
            const auto at = std::ranges::find(m_clips, clip, &ClipView::id);
            const bool ramps = at != m_clips.end() && canRamp(*at), on = ramps && at->remapped;
            if (seen(24)) {
                const double now = at == m_clips.end() ? 1 : on ? rampOf(*at).speedAt(std::clamp(local, 0.0, cDur)) : at->reverse ? -at->speed : at->speed;
                std::snprintf(v, sizeof v, "%.1f %%", now * 100);
                iconButton("ec:speed:clock", "stopwatch", {b.x + 18, y + 3, 18, 18}, 13, on ? C::accent : C::textMuted, [this, clip, on, ramps, local, cDur] {
                    if (on) return removeRamp(clip);
                    const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
                    if (!ramps || c == m_clips.end()) return say(shownText("Time Remapping works on clips of a file or a sequence, not run backwards"));
                    speed::Ramp r = rampOf(*c);
                    if (r.add(local) < 0) (void)r.add(cDur / 2);
                    if (setRamp(clip, r)) edited();
                });
                text("Speed", {b.x + 40, y + 5, 110, 14}, 12, C::textMuted);
                text(v, {valueX, y + 5, 120, 14}, 12, C::accent);
                hit({valueX - 4, y, 120, 24}, "ec:speed", Cursor::Hand).down = [this, clip, on, local, cDur, now](const Mouse&) {
                    if (!on) {
                        if (enabled("Speed/Duration…")) command("Speed/Duration…");
                        return;
                    }
                    char s[24];
                    std::snprintf(s, sizeof s, "%.10g", std::round(now * 10000) / 100);
                    askText("Speed", s, [this, clip, t = std::clamp(local, 0.0, cDur)](const std::string& said) {
                        const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
                        const double to = std::atof(said.c_str()) / 100;
                        if (c == m_clips.end() || to < speed::Ramp::kLeast || to > speed::Ramp::kMost) return;
                        speed::Ramp r = rampOf(*c);
                        r.setSpeed(r.partAt(t), to);
                        if (setRamp(clip, r)) edited();
                    });
                };
                m_c->fillRect({split, y, 1, 24}, T(kLine));
            }
            y += 24;
            if (ramps) {
                constexpr float kGraph = 84;
                if (timed && seen(kGraph)) paintSpeedGraph({right.x, y, right.w, kGraph}, clip, xOf);
                if (seen(kGraph)) m_c->fillRect({split, y, 1, kGraph}, T(kLine));
                y += timed ? kGraph : 0;
            }
        }
        int place = -1;
        for (const auto& fx : ci.at("effects").asArray()) {
            const qd_id fid = std::strtoull(fx.at("id").asString().c_str(), nullptr, 10);
            ++place;
            if (fx.at("type").asString() == "fx.opacity.mask") continue;  // its masks stand under Opacity
            if (!header("fx" + fx.at("id").asString(), fx.at("name").asString(),
                        {[this, fid] { editEffect(fid, "reset", 0); }, fid, fx.at("enabled").asBool(true), false, place}))
                continue;
            struct RowRef {
                const Json* param = nullptr;
                std::string label, value;
                const Json* second = nullptr;  // the other half of a place: "Center X" and "Center Y" are one row
                char way = 'b';                // of a row without a setting: h a title, n a sentence, b the board's own row
            };
            maskRows(&fx, fid);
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
                        } else if (step.rfind("board:", 0) != 0) {
                            r.way = step[0];
                            r.label = step.substr(5);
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
            for (std::size_t i = 0; i + 1 < rows.size(); ++i) {
                const Json *one = rows[i].param, *two = rows[i + 1].param;
                if (!one || !two) continue;
                const std::string k1 = one->at("key").asString(), k2 = two->at("key").asString(), name = one->at("label").asString();
                if (k1.size() < 3 || !k1.ends_with("_x") || k2 != k1.substr(0, k1.size() - 1) + "y" || !name.ends_with(" X")) continue;
                rows[i].second = two;
                rows[i].label = name.substr(0, name.size() - 2);
                rows.erase(rows.begin() + std::ptrdiff_t(i) + 1);
            }
            if (fx.at("type").asString() == "fx.distort.warp_stabilizer") {  // looked at first: how the camera shook
                if (seen(34)) {
                    const auto params = fx.at("params").asArray();
                    const auto done = std::ranges::find_if(params, [](const Json& p) { return p.at("key").asString() == "analysis" && !p.at("value").asString().empty(); }) != params.end();
                    const bool busy = m_rendering && m_stabilizing == fid;
                    dialogButton("ec:analyze", {b.x + 40, y + 5, 84, 24}, "Analyze", false, busy ? std::function<void()>() : [this, clip, fid] { analyzeShake(clip, fid); });
                    dialogButton("ec:analyze:cancel", {b.x + 130, y + 5, 84, 24}, "Cancel", false, busy ? std::function<void()>([this] { cancelWork(); }) : nullptr);
                    if (busy) text(std::to_string(int(std::lround(m_renderProgress * 100))) + " %", {valueX, y + 10, S::fit(split - 14 - valueX), 14}, 12, C::textMuted);
                    else if (!done) text("Not analyzed yet", {valueX, y + 10, S::fit(split - 14 - valueX), 14}, 12, C::textMuted);
                    m_c->fillRect({split, y, 1, 34}, T(kLine));
                }
                y += 34;
            }
            for (const auto& rowRef : rows) {
                if (rowRef.param && (rowRef.param->at("key").asString() == "analysis" || rowRef.param->at("key").asString() == "looks" || rowRef.param->at("key").asString() == "kerning")) continue;  // not for reading
                if (!rowRef.param && rowRef.way != 'b') {
                    if (seen(24)) {
                        const bool title = rowRef.way == 'h';
                        text(rowRef.label, {b.x + 40, y + 5, split - b.x - 50, 14}, title ? 12.f : 11.f, title ? C::text : C::textMuted, title ? 600 : 400);
                        m_c->fillRect({split, y, 1, 24}, T(kLine));
                    }
                    y += 24;
                    continue;
                }
                if (!rowRef.param) {
                    if (!seen(24)) { y += 24; continue; }
                    // The board draws this row and the engine has no parameter for it yet: shown, disabled, with why.
                    text(rowRef.label, {b.x + 40, y + 5, labelW, 14}, 12, C::textOff);
                    text(rowRef.value.empty() ? std::string("-") : rowRef.value, {valueX, y + 5, S::fit(split - 14 - valueX), 14}, 11,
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
                const double when = fa ? local : -1;
                const std::string id = "fx" + fx.at("id").asString() + key;
                kfEffect = fid;
                kfProp = key;
                kfKinds = &pj.at("kinds");
                // Every value of the setting together: a place is two numbers, a colour four.
                std::vector<double> now, first;
                for (const auto& [from, to] : {std::pair{&pj.at("value"), &now}, std::pair{&pj.at("default"), &first}}) {
                    if (from->isArray()) for (const auto& e : from->asArray()) to->push_back(e.asNumber());
                    else if (from->isNumber()) to->push_back(from->asNumber());
                }
                const auto put = [this, clip, fid, refreshClip](const std::string& what, const std::vector<double>& values, double at) {
                    if (qd_effect_set(m_project, m_seq, clip, fid, what.c_str(), values.data(), int(values.size()), at) != 1) say(std::string(qd_last_error()));
                    refreshClip();
                };
                Row r;
                r.id = id;
                r.label = rowRef.second ? rowRef.label : pj.at("label").asString();
                r.keys = &pj.at("keyframes");
                std::vector<std::pair<std::string, std::vector<double>>> all{{key, now}}, atFirst{{key, first}};
                if (rowRef.second) {
                    const std::string k2 = rowRef.second->at("key").asString();
                    all.push_back({k2, {rowRef.second->at("value").asNumber()}});
                    atFirst.push_back({k2, {rowRef.second->at("default").isArray() ? rowRef.second->at("default").asArray().at(0).asNumber() : 0}});
                }
                if (type != "string") {
                    r.toggle = [this, clip, fid, fa, local, all, put, refreshClip] {
                        const Step oneStep(*this);
                        for (const auto& [k, values] : all) {
                            if (fa) qd_clip_clear_keyframes(m_project, m_seq, clip, fid, k.c_str());
                            else put(k, values, local);
                        }
                        refreshClip();
                        edited();
                    };
                    r.addKey = [this, all, put, local] {
                        const Step oneStep(*this);
                        for (const auto& [k, values] : all) put(k, values, local);
                        edited();
                    };
                    const auto same = [](const auto& a, const auto& c) { return std::ranges::equal(a.second, c.second, [](double p, double q) { return std::fabs(p - q) < 1e-5; }); };
                    if (!first.empty() && (fa || !std::ranges::equal(all, atFirst, same)))
                        r.reset = [this, clip, fid, fa, atFirst, put] {
                            const Step oneStep(*this);
                            for (const auto& [k, values] : atFirst) {
                                if (fa) qd_clip_clear_keyframes(m_project, m_seq, clip, fid, k.c_str());
                                put(k, values, -1);
                            }
                            edited();
                        };
                }
                if (type == "float") {
                    const auto number = [&](const Json& p) {
                        const double lo = p.at("min").asNumber(), hi = p.at("max").asNumber();
                        const double at = p.at("keyframes").size() > 0 ? local : -1;
                        return Number{p.at("value").asNumber(), lo, hi, std::min(1.0, (hi - lo) / 300), [put, k = p.at("key").asString(), at](double x) { put(k, {x}, at); }};
                    };
                    r.numbers.push_back(number(pj));
                    if (rowRef.second) r.numbers.push_back(number(*rowRef.second));
                    r.unit = pj.at("unit").isString() && pj.at("unit").asString() == "%" ? "%" : pj.at("min").asNumber() == -360 && pj.at("max").asNumber() == 360 ? "°" : "";
                } else if (type == "vec2" && now.size() == 2) {
                    // A place in the clip's picture, in its pixels; or a measure of 1 (a scale), which moves finely.
                    const double per = first.size() == 2 && std::fabs(first[0]) <= 2 && std::fabs(first[1]) <= 2 && key.find("scale") != std::string::npos ? 0.005 : 1;
                    r.numbers = {{now[0], -32000, 32000, per, [put, key, now, when](double x) { put(key, {x, now[1]}, when); }},
                                 {now[1], -32000, 32000, per, [put, key, now, when](double x) { put(key, {now[0], x}, when); }}};
                } else if (type == "choice" && !now.empty()) {
                    std::vector<std::string> options;
                    for (const auto& c : pj.at("choices").asArray()) options.push_back(c.asString());
                    r.draw = [this, options, id, chosen = int(now[0]), put, key, when](const Rect& at) {
                        int value = chosen;
                        const Rect field{at.x, at.y + 1, std::min(190.f, at.w), 22};
                        picker("ec:val:" + id, field, value >= 0 && value < int(options.size()) ? options[std::size_t(value)] : std::string()).down = [this, options, field, value, put, key, when](const Mouse&) {
                            std::vector<MenuItem> items;
                            for (std::size_t i = 0; i < options.size(); ++i) {
                                MenuItem it;
                                it.label = options[i];
                                it.command = std::to_string(i);
                                it.checked = int(i) == value;
                                items.push_back(std::move(it));
                            }
                            const std::string c = menu(items, field.x, field.bottom() + 2);
                            if (c.empty()) return;
                            put(key, {std::stod(c)}, when);
                            edited();
                        };
                    };
                } else if (type == "bool" && !now.empty()) {
                    r.draw = [this, id, on = now[0] != 0, put, key, when](const Rect& at) {
                        bool value = on;
                        checkBox("ec:val:" + id, at.x, at.y + 5, value, on ? "On" : "Off", true, [this, put, key, when](bool x) {
                            put(key, {x ? 1.0 : 0.0}, when);
                            edited();
                        });
                    };
                } else if (type == "color" && now.size() == 4) {
                    // The card and the dropper speak of colours as a picture stores them; most effects keep them as light.
                    const bool coded = pj.at("coded").isBool() && pj.at("coded").asBool();
                    for (std::size_t i = 0; i < 3 && !coded; ++i) now[i] = codeOf(now[i]);
                    const auto paint = [put, key, when, coded, alpha = now[3]](const std::array<double, 3>& c) {
                        const auto kept = [coded](double v) { return coded ? v : lightOf(v); };
                        put(key, {kept(c[0]), kept(c[1]), kept(c[2]), alpha}, when);
                    };
                    r.draw = [this, id, fid, clip, now, paint](const Rect& at) {
                        const auto part = [&](std::size_t i) { return std::uint32_t(std::lround(std::clamp(now[i], 0.0, 1.0) * 255)); };
                        const Rect swatch{at.x, at.y + 4, 36, 16};
                        m_c->fillRoundRect(swatch, 3, rgb(part(0) << 16 | part(1) << 8 | part(2)));
                        m_c->strokeRoundRect(swatch, 3, 1, T(lit("ec:val:" + id, C::text, C::pillRing)));
                        auto& sh = hit(swatch, "ec:val:" + id, Cursor::Hand);
                        sh.tip = "Set color";
                        sh.down = [this, now, paint](const Mouse&) { pickFrom({now[0], now[1], now[2]}, paint); };
                        const std::string pick = "ec-colour:" + id;
                        auto& dh = hit({at.x + 42, at.y + 2, 20, 20}, "ec:pick:" + id, Cursor::Hand);
                        if (m_pick == pick || hot("ec:pick:" + id)) m_c->fillRoundRect({at.x + 42, at.y + 2, 20, 20}, 3, T(m_pick == pick ? C::accentSoft : C::hoverFill));
                        icon("dropper", {at.x + 45, at.y + 5, 14, 14}, m_pick == pick ? C::accent : C::textMuted);
                        dh.tip = "Pick the colour";
                        dh.down = [this, pick, fid, clip, paint](const Mouse&) {
                            m_colourTaker = {clip, fid, [this, paint](const std::array<double, 3>& c) {
                                paint(c);
                                edited();
                            }};
                            pickColour(pick);
                        };
                    };
                } else if (type == "string") {
                    r.draw = [this, value = pj.at("value").asString()](const Rect& at) { ownText(value, {at.x, at.y + 5, at.w, 14}, 11, C::textMuted); };
                }
                stopwatchRow(r);
            }
        }
        y += 6;
    }
    if (section("Audio")) {
    if (header("volume", "Volume", {[this, clip] {
            qd_clip_clear_keyframes(m_project, m_seq, clip, 0, "volume");
            qd_clip_set_volume(m_project, m_seq, clip, 0, -1);
            edited();
        }})) {
    const double db = ci.at("volumeDb").asNumber();
    const bool va = animated("volume");
    kfEffect = 0;
    kfProp = "volume";
    kfKinds = &ci.at("keyframeKinds").at("volume");
    const auto level = [this, clip, refreshClip](double d, double at) {
        qd_clip_set_volume(m_project, m_seq, clip, d, at);
        refreshClip();
    };
    Row r{"volume", "Level", {{db, -96, 15, 0.1, [=](double d) { level(d, va ? local : -1); }}}};
    r.unit = "dB";
    r.keys = &keys.at("volume");
    r.toggle = [this, clip, va, db, local, level] {
        if (va) qd_clip_clear_keyframes(m_project, m_seq, clip, 0, "volume");
        else level(db, local);
        edited();
    };
    r.addKey = [=] { level(db, local); };
    if (va || db != 0)
        r.reset = [this, clip, level] {
            const Step oneStep(*this);
            qd_clip_clear_keyframes(m_project, m_seq, clip, 0, "volume");
            level(0, -1);
            edited();
        };
    stopwatchRow(r);
    }
    if (header("panner", "Panner", {[this, clip] {
            qd_clip_set_pan(m_project, m_seq, clip, 0);
            edited();
        }})) {
        const double pan = ci.at("pan").asNumber() * 100;
        kfKinds = nullptr;
        Row r{"pan", "Balance", {{pan, -100, 100, 0.5, [this, clip, refreshClip](double p) {
            qd_clip_set_pan(m_project, m_seq, clip, p / 100);
            refreshClip();
        }}}};
        if (pan != 0) r.reset = [this, clip] { qd_clip_set_pan(m_project, m_seq, clip, 0); edited(); };
        stopwatchRow(r);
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
            const Json* info = nullptr;  // its keyframes, and what it was at first
        };
        std::map<std::string, Param> params;
        std::vector<std::pair<std::string, audiofx::Limits>> has;
        if (!fx.at("info").isArray()) continue;
        std::set<std::string> keyed;
        for (const auto& pj : fx.at("info").asArray()) {  // the clip's own list, not a copy: its parts are kept hold of below
            if (pj.at("keyframes").size() > 0) keyed.insert(pj.at("key").asString());
            const audiofx::Limits limits{pj.at("min").asNumber(), pj.at("max").asNumber(), pj.at("unit").asString()};
            has.emplace_back(pj.at("key").asString(), limits);
            params[has.back().first] = {pj.at("label").asString(), pj.at("value").asNumber(), limits, &pj};
        }
        const auto send = [this, clip, fid, keyed, local](const std::string& key, double x) {
            qd_audio_effect_set(m_project, m_seq, 0, clip, fid, key.c_str(), x, keyed.count(key) ? local : -1);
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
                    const std::size_t used = std::clamp<std::size_t>(std::size_t(std::lround(params["points"].value)), 2, points.size());
                    const qd::DynamicsCurve curve(points, params["spline"].value > 0.5, used);
                    std::vector<Canvas::Point> line;
                    for (int i = 0; i <= 100; ++i) line.push_back({px(i - 100), py(curve.out(float(i - 100)))});
                    m_c->pushClip(in);
                    m_c->line({px(-100), py(-100)}, {px(0), py(0)}, 1, T(C::textOff));  // where nothing is changed
                    m_c->polyline(line, 2, T(C::accent));
                    m_c->popClip();
                    for (std::size_t i = 0; i < used; ++i) {
                        const float cx = px(points[i].in), cy = py(points[i].out);
                        const std::string hid = "ec:curve:" + fxId + ":" + std::to_string(i + 1), n = "p" + std::to_string(i + 1);
                        m_c->fillRoundRect({cx - 4.5f, cy - 4.5f, 9, 9}, 4.5f, T(lit(hid, C::accent, C::knobFill)));
                        m_c->strokeRoundRect({cx - 4.5f, cy - 4.5f, 9, 9}, 4.5f, 1.5f, T(C::text));
                        // A point stays between its neighbours, so what is held is always the same point of the curve.
                        const double left = i ? points[i - 1].in : -100.0, rightmost = i + 1 < used ? points[i + 1].in : 0.0;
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
                        m_c->fillRect({x - 1, in.y, 2, in.h}, T(lit(hid, C::accent, C::text)));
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
                        m_c->strokeRoundRect({x - 6, ky - 6, 12, 12}, 6, 2, T(lit(hid, C::accent, C::text)));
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
            const double value = param.value, first = param.info->at("default").isArray() ? param.info->at("default").asArray().at(0).asNumber() : value;
            const bool on = param.info->at("keyframes").size() > 0;
            kfEffect = fid;
            kfProp = key;
            kfKinds = &param.info->at("kinds");
            const auto put = [this, clip, fid, key, on, local, refreshClip](double x) {
                qd_audio_effect_set(m_project, m_seq, 0, clip, fid, key.c_str(), x, on ? local : -1);
                refreshClip();
            };
            Row r;
            r.id = rid;
            r.label = label;
            r.keys = &param.info->at("keyframes");
            const auto keyHere = [this, clip, fid, key, value, local, refreshClip] {
                qd_audio_effect_set(m_project, m_seq, 0, clip, fid, key.c_str(), value, local);
                refreshClip();
                edited();
            };
            r.toggle = [this, clip, fid, key, on, keyHere, refreshClip] {
                if (!on) return keyHere();
                qd_clip_clear_keyframes(m_project, m_seq, clip, fid, key.c_str());
                refreshClip();
                edited();
            };
            r.addKey = keyHere;
            if (on || std::fabs(value - first) > 1e-5)
                r.reset = [this, clip, fid, key, on, first, refreshClip] {
                    const Step oneStep(*this);
                    if (on) qd_clip_clear_keyframes(m_project, m_seq, clip, fid, key.c_str());
                    qd_audio_effect_set(m_project, m_seq, 0, clip, fid, key.c_str(), first, -1);
                    refreshClip();
                    edited();
                };
            if (row.kind == audiofx::Kind::Switch) {
                r.draw = [this, rid, put, now = value > 0.5](const Rect& at) {
                    bool ticked = now;
                    checkBox("ec:switch:" + rid, at.x, at.y + 5, ticked, "", true, [this, put](bool x) { put(x ? 1 : 0); edited(); });
                };
            } else if (row.kind == audiofx::Kind::Choice) {
                r.draw = [this, rid, put, words = row.choices, now = std::clamp(int(std::lround(value)), 0, int(row.choices.size()) - 1)](const Rect& at) {
                    const Rect box{at.x, at.y + 2, std::min(150.f, at.w), 20};
                    dropdown("ec:choice:" + rid, box, words[std::size_t(now)], [this, put, box, now, words] {
                        std::vector<MenuItem> items;
                        for (std::size_t i = 0; i < words.size(); ++i) {
                            MenuItem it;
                            it.label = words[i];
                            it.command = std::to_string(i);
                            it.checked = int(i) == now;
                            items.push_back(std::move(it));
                        }
                        const std::string pick = menu(items, box.x, box.bottom() + 2);
                        if (pick.empty()) return;
                        put(std::atoi(pick.c_str()));
                        edited();
                    });
                };
            } else {
                const audiofx::Limits limits = param.limits;
                // What is heard by ratio is pulled by ratio: a hundredth of itself for a pixel.
                const double perPx = audiofx::logarithmic(limits) ? std::max(0.1, value / 100) : std::min(1.0, (limits.hi - limits.lo) / 300);
                r.numbers = {{value, limits.lo, limits.hi, perPx, put}};
                r.unit = param.limits.unit.c_str();
                r.along = [limits](double x) { return audiofx::toSlider(x, limits); };
                r.atPlace = [limits](double t) { return audiofx::fromSlider(t, limits); };
            }
            stopwatchRow(r);
        }
    }
    }  // of the section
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
    clipHits(firstRow, {b.x, top, b.w, foot - top});
    if (m_keyFrame) {
        const Rect& f = *m_keyFrame;
        const Color c = T(C::accent);
        m_c->fillRect(f, Color{(c.rgba & 0xFFFFFF00u) | 0x26u});
        m_c->strokeRoundRect(f, 0, 1, c);
    }
    // The playhead through the right column.
    if (local >= 0 && local <= cDur && inView(xOf(local))) {
        const float px = m_c->onPixel(xOf(local));
        m_c->fillRect({px, b.y + 30, 1, foot - b.y - 30}, T(C::accent));
        icon("marker2", {px - 4.5f, b.y + 14, 9, 12}, C::accent);
    }
    // The foot: the time, which settings are listed, the stretch of the clip in view, and hearing or keeping what is there.
    m_c->fillRect({b.x, foot, b.w, 1}, T(kLine));
    text(timecode(m_position, m_fps), {b.x + 10, foot + 6, 100, 14}, 11.5f, C::accent, 400, 0, true);
    const bool all = only == "All Properties";
    iconButton("ec:only", "filter", {b.x + 112, foot + 4, 20, 18}, 12, all ? C::textMuted : C::accent, [this, only, x = b.x + 112, y0 = foot] {
        std::vector<MenuItem> items;
        for (const char* what : {"All Properties", "Only Keyframed", "Only Edited"}) {
            MenuItem it;
            it.label = what;
            it.checked = only == what;
            items.push_back(std::move(it));
        }
        if (const std::string pick = menu(items, x, y0); !pick.empty()) {
            m_prefs[prefKey("Effect Controls", "Show")] = pick;
            savePrefs();
        }
    });
    m_nextHits.back().tip = shownText("Filter Properties");
    float ex = b.right() - 26;
    const auto last = [&](const char* id, const char* glyph, const char* tip, std::function<void()> act) {
        iconButton(id, glyph, {ex, foot + 4, 20, 18}, 13, C::textMuted, std::move(act));
        m_nextHits.back().tip = shownText(tip);
        ex -= 24;
    };
    last("ec:frame", "camera", "Export Frame", [this] { command("export-frame"); });
    last("ec:hear", "wave-audio", "Play the audio of this clip", [this, cStart, cDur] {
        if (!m_pb || m_exporting) return;
        if (playing()) return qd_playback_pause(m_pb);
        m_sourceActive = false;
        m_hearUntil = cStart + cDur;
        seek(cStart);
        qd_playback_play(m_pb, 1.0);
    });
    if (timed) {
        const Rect way{tx0, foot + 10, std::max(20.f, ex + 14 - tx0), 6};
        const float a = way.x + float(m_effectSpan[0]) * way.w, z = way.x + float(m_effectSpan[1]) * way.w;
        m_c->fillRoundRect(way, 3, T(C::field));
        m_c->fillRoundRect({a, way.y, std::max(8.f, z - a), 6}, 3, T(lit("ec:span", C::textMuted, C::controlRaised)));
        const auto pull = [&](const char* id, const Rect& r, int part, Cursor cursor) {  // 0: all of it, 1: its start, 2: its end
            hit(r, id, cursor).down = [this, part, w = way.w, cursor](const Mouse& m) {
                startDrag([this, part, w, x0 = m.x, was = m_effectSpan](const Mouse& mm) {
                    double by = (mm.x - x0) / w;
                    if (part == 0) by = std::clamp(by, -was[0], 1 - was[1]);
                    m_effectSpan = {part == 2 ? was[0] : std::clamp(was[0] + by, 0.0, was[1] - 0.01), part == 1 ? was[1] : std::clamp(was[1] + by, was[0] + 0.01, 1.0)};
                }, nullptr, cursor);
            };
        };
        pull("ec:span", {a, foot + 4, z - a, 18}, 0, Cursor::Hand);
        pull("ec:span:from", {a - 4, foot + 4, 9, 18}, 1, Cursor::SizeWE);
        pull("ec:span:to", {z - 5, foot + 4, 9, 18}, 2, Cursor::SizeWE);
        for (const float x : {a, z}) m_c->strokeRoundRect({x - 4, way.y - 1, 8, 8}, 4, 1.5f, T(C::textMuted));
    }
}

// The places the chosen effect's settings name - a centre, a corner, the ends of a bolt - are on the picture as crosses.
void Editor::paintEffectPoints() {
    if (playing() || m_picture.w < 40 || !m_clipInfo.isObject() || !m_effectChosen.starts_with("fx") || !m_clipInfo.at("effects").isArray()) return;
    const qd_id clip = std::strtoull(m_clipInfo.at("id").asString().c_str(), nullptr, 10);
    if (clip != m_effectClip) return;
    const double local = m_position - m_clipInfo.at("start").asNumber();
    if (local < 0 || local > m_clipInfo.at("duration").asNumber()) return;
    const double pw = std::max(1.0, m_clipInfo.at("pictureWidth").asNumber()), ph = std::max(1.0, m_clipInfo.at("pictureHeight").asNumber());
    struct Spot {
        std::string id, label;
        double x, y;                               // in the clip's picture
        std::function<void(double, double)> put;
    };
    std::vector<Spot> spots;
    for (const auto& fx : m_clipInfo.at("effects").asArray()) {
        if ("fx" + fx.at("id").asString() != m_effectChosen || !fx.at("enabled").asBool(true)) continue;
        const qd_id fid = std::strtoull(fx.at("id").asString().c_str(), nullptr, 10);
        const auto set = [this, clip, fid](const std::string& key, std::vector<double> v, double at) { qd_effect_set(m_project, m_seq, clip, fid, key.c_str(), v.data(), int(v.size()), at); };
        const auto& params = fx.at("params").asArray();
        for (const auto& p : params) {
            const std::string key = p.at("key").asString(), label = p.at("label").asString();
            const double at = p.at("keyframes").size() > 0 ? local : -1;
            if (p.at("type").asString() == "vec2") {
                if (key.find("scale") != std::string::npos || key.find("size") != std::string::npos || key.find("offset") != std::string::npos) continue;
                const auto& v = p.at("value").asArray();
                spots.push_back({key, label, v[0].asNumber(), v[1].asNumber(), [set, key, at](double x, double y) { set(key, {x, y}, at); }});
            } else if (key.ends_with("_x") && label.ends_with(" X")) {
                const std::string other = key.substr(0, key.size() - 1) + "y";
                const auto two = std::ranges::find_if(params, [&](const Json& q) { return q.at("key").asString() == other; });
                if (two == params.end() || key.starts_with("offset")) continue;
                const double at2 = two->at("keyframes").size() > 0 ? local : -1;
                spots.push_back({key, label.substr(0, label.size() - 2), p.at("value").asNumber() / 100 * pw, two->at("value").asNumber() / 100 * ph,
                                 [set, key, other, at, at2, pw, ph](double x, double y) { set(key, {x / pw * 100}, at); set(other, {y / ph * 100}, at2); }});
            }
        }
    }
    m_c->pushClip(m_pictureSeen);
    for (const Spot& s : spots) {
        float x = 0, y = 0;
        if (!screenPoint(s.x, s.y, x, y)) continue;
        if (x < m_pictureSeen.x || x > m_pictureSeen.right() || y < m_pictureSeen.y || y > m_pictureSeen.bottom()) continue;
        const std::string id = "pgm:point:" + s.id;
        const float arm = hot(id) ? 11.f : 9.f;
        for (const auto& [wide, colour] : {std::pair{3.f, rgb(0x000000)}, std::pair{1.f, hot(id) ? T(C::accent) : rgb(0xFFFFFF)}}) {
            m_c->fillRect({x - arm, y - wide / 2, arm * 2, wide}, colour);
            m_c->fillRect({x - wide / 2, y - arm, wide, arm * 2}, colour);
            m_c->strokeRoundRect({x - 5 - wide / 2, y - 5 - wide / 2, 10 + wide, 10 + wide}, 5 + wide / 2, wide, colour);
        }
        auto& h = hit({x - 11, y - 11, 22, 22}, id, Cursor::Move);
        h.tip = shownText(s.label);
        h.down = [this, x, y, put = s.put](const Mouse& m) {
            startDrag([this, put, dx = x - m.x, dy = y - m.y](const Mouse& mm) {
                double px = 0, py = 0;
                if (!clipPoint(mm.x + dx, mm.y + dy, px, py)) return;
                put(px, py);
                reloadClip();
                if (m_pb) qd_playback_refresh(m_pb);
            }, [this](const Mouse&) { edited(); }, Cursor::Move);
        };
    }
    m_c->popClip();
}

void Editor::analyzeShake(qd_id clip, qd_id fx) {
    if (m_rendering || m_exporting || !m_project) return;
    m_stabilizing = fx;
    bool closer = false;
    const Json info = clipJson(clip);
    if (info.isObject() && info.at("effects").isArray())
        for (const Json& e : info.at("effects").asArray())
            if (std::strtoull(e.at("id").asString().c_str(), nullptr, 10) == fx)
                for (const Json& p : e.at("params").asArray())
                    if (p.at("key").asString() == "detailed_analysis") closer = p.at("value").asNumber(0) > 0.5;
    const auto found = std::make_shared<std::string>();
    runWork("Warp Stabilizer", info.isObject() ? info.at("name").asString() : "", [this, p = m_project, seq = m_seq, clip, closer, found](const std::function<void(double)>& tell) {
        struct Told { Editor* ed; const std::function<void(double)>* tell; } told{this, &tell};
        const auto pass = [](double v, void* user) {
            const auto* t = static_cast<const Told*>(user);
            (*t->tell)(v);
            return t->ed->m_workCancel ? 0 : 1;
        };
        *found = qd_stabilize_analyze(p, seq, clip, closer ? 1 : 0, pass, &told);
        return found->empty() ? std::string(qd_last_error()) : std::string();
    }, [this, clip, fx, found](const std::string& why) {
        m_stabilizing = 0;
        if (!why.empty()) return (void)m_host.ask("Warp Stabilizer", why, 1);
        qd_effect_set_string(m_project, m_seq, clip, fx, "analysis", found->c_str());
        edited();
    });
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

// Right-click on a keyframe (board Keyframes): what is chosen gets the way it goes on to the next, is taken away or copied.
void Editor::keyframeMenu(const KeyAt& at, double clipStart, int kind, float x, float y) {
    const auto item = [](const char* label, const std::string& cmd, bool checked, bool enabled = true) {
        MenuItem it;
        it.label = label;
        it.command = cmd;
        it.checked = checked;
        it.enabled = enabled;
        return it;
    };
    MenuItem sep;
    sep.separator = true;
    const std::vector<MenuItem> kinds = {item("Linear", "kind:0", kind == 0), item("Bezier", "kind:1", kind == 1), item("Auto Bezier", "kind:2", false),
                                         item("Hold", "kind:4", kind == 4), item("Ease In", "kind:5", kind == 5), item("Ease Out", "kind:6", kind == 6)};
    std::vector<MenuItem> items{item("Cut", "cut", false), item("Copy", "copy", false), item("Paste", "paste", false, !m_keyCopies.empty()), item("Clear", "clear", false), sep,
                                item("Select All", "all", false), sep};
    const Json curve = Json::parse(qd_clip_curve_json(m_project, m_seq, at.clip, at.effect, at.prop.c_str())).value();
    if (curve.isArray() && curve.size() > 0 && curve.asArray()[0].at("values").size() == 2 && at.prop != "scale") {  // a place: how it goes in time, and through the picture
        bool bent = false;
        for (const Json& k : curve.asArray())
            if (std::fabs(k.at("time").asNumber() - at.time) < 1e-4) bent = k.contains("pathIn");
        MenuItem time = item("Temporal Interpolation", "", false), space = item("Spatial Interpolation", "", false);
        time.submenu = space.submenu = true;
        time.items = kinds;
        space.items = {item("Linear", "way:0", !bent), item("Bezier", "way:1", false), item("Auto Bezier", "way:2", false), item("Continuous Bezier", "way:3", bent)};
        items.push_back(std::move(time)), items.push_back(std::move(space));
    } else items.insert(items.end(), kinds.begin(), kinds.end());
    const std::string c = menu(items, x, y);
    if (c == "copy") return copyKeys();
    if (c == "all") return chooseAllKeys();
    if (c.empty()) return;
    const Step one(*this);
    if (c.starts_with("way:")) setWayKind(std::stoi(c.substr(4))), edited();
    else if (c.starts_with("kind:")) {
        bool any = false;
        for (const KeyAt& k : m_chosenKeys) any |= qd_keyframe_set_kind(m_project, m_seq, k.clip, k.effect, k.prop.c_str(), k.time, std::stoi(c.substr(5))) == 1;
        if (any) edited();
    } else if (c == "clear") (void)deleteKeyframe();
    else if (c == "cut") copyKeys(), (void)deleteKeyframe();
    else if (c == "paste") pasteKeys(at.clip, m_position - clipStart);
    reloadClip();
}

}  // namespace fd
