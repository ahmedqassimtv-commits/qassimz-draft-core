// The Properties panel: the chosen clip's own numbers, in rows of one height. A name, one or two values, and a diamond
// that puts a keyframe at the playhead. A value is pulled sideways (Shift faster, Ctrl finer) or typed after a
// double-click. What does not fit is scrolled; the speed button stays at the foot.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "Editor.h"
#include "TimeCode.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
std::string timecode(double seconds, double fps);
using namespace draftui;
using qd::Json;

namespace {
// "640", "12.5": whole numbers without a point, others with one digit.
std::string plain(double v) {
    char s[32];
    const double r = std::round(v * 10) / 10;
    std::snprintf(s, sizeof s, std::fabs(r - std::round(r)) < 0.05 ? "%.0f" : "%.1f", r == 0 ? 0.0 : r);
    return s;
}
std::string fine(double v) {
    char s[32];
    std::snprintf(s, sizeof s, "%.2f", std::fabs(v) < 0.005 ? 0.0 : v);
    return s;
}
}  // namespace

void Editor::commitTyping() {
    if (!m_typing) return;
    const Typing t = std::move(*m_typing);
    m_typing.reset();
    m_editId.clear();
    m_editText = nullptr;
    if (t.rate > 0) {
        if (const auto at = readTime(t.text, t.rate, t.from)) t.set(std::clamp(*at, t.lo, t.hi));
        return;  // where one looks is not an edit
    }
    char* end = nullptr;
    const double v = std::strtod(t.text.c_str(), &end);
    if (end == t.text.c_str() || !std::isfinite(v)) return;  // not a number: the value stays what it was
    t.set(std::clamp(v, t.lo, t.hi));
    if (!m_dialog || m_dialog->kind != "preferences") edited();  // a preference is not the project's
}

// Read from the right: pictures, seconds, minutes, hours, two figures each, whatever stands between them or nothing at
// all; a sign goes on from where it is.
std::optional<double> Editor::typedTime(const std::string& typed, double rate, double from) {
    std::string s;
    for (const char c : typed)
        if (c != ' ') s += c;
    const int way = s.empty() ? 0 : s[0] == '+' ? 1 : s[0] == '-' ? -1 : 0;
    if (way) s.erase(0, 1);
    if (s.empty() || rate <= 0) return std::nullopt;
    std::vector<long long> parts{0};
    if (s.find_first_of(":;.,") == std::string::npos) {
        if (s.find_first_not_of("0123456789") != std::string::npos || s.size() > 12) return std::nullopt;
        parts.clear();
        for (std::size_t end = s.size(); end > 0;) {
            const std::size_t begin = parts.size() == 3 || end < 2 ? 0 : end - 2;
            parts.push_back(std::atoll(s.substr(begin, end - begin).c_str()));
            end = begin;
        }
        std::ranges::reverse(parts);
    } else {
        for (const char c : s) {
            if (c >= '0' && c <= '9') parts.back() = std::min(parts.back() * 10 + (c - '0'), 1000000LL);
            else if (std::string_view(":;.,").find(c) != std::string_view::npos) parts.push_back(0);
            else return std::nullopt;
        }
        if (parts.size() > 4) return std::nullopt;
    }
    long long at[4]{};
    for (std::size_t i = 0; i < parts.size(); ++i) at[4 - parts.size() + i] = parts[i];
    const double seconds = double(frameOfTimeCode(at[0], at[1], at[2], at[3], rate, !way && dropsFrames())) / rate;  // a length has no numbers left out
    return way ? from + way * seconds : seconds;
}

float Editor::timeCell(const std::string& id, float x, float cy, float size, const std::string& shown, double seconds, double most, double rate, std::function<void(double)> set) {
    const float w = measure(shown, size, 400, true), high = size + 7;
    if (m_typing && m_typing->id == id && m_editId == id) {
        const Rect f{x - 5, cy - high / 2 - 1, w + 14, high + 2};
        m_c->fillRoundRect(f, 3, T(C::field));
        m_c->strokeRoundRect(f, 3, 1.5f, T(C::accent));
        fieldLine(id, m_typing->text, {x, cy - size / 2 - 1.5f, f.w - 9, size + 3}, f, size, C::text);
        return f.right();
    }
    text(shown, {x, cy - size / 2 - 1.5f, w + 5, size + 3}, size, C::accent, 400, 0, true);
    auto& h = hit({x - 3, cy - high / 2 - 1, w + 6, high + 2}, id, Cursor::Number);
    h.tip = shownText("Drag to move, click to type a time");
    const auto type = [this, id, shown, seconds, most, rate, set] {
        m_typing = Typing{id, shown, 0, most, set, rate, seconds};
        typeInto(id, m_typing->text);
    };
    h.dbl = [type](const Mouse&) { type(); };
    h.down = [this, type, seconds, most, rate, set](const Mouse& m) {
        if (m.mods & ModCtrl) return nextTimeShown();
        struct Pull { double at; long long sent; float pressed, last; bool moved = false; };
        const auto p = std::make_shared<Pull>(Pull{seconds * rate, std::llround(seconds * rate), m.x, m.x});
        startDrag([p, set, most, rate](const Mouse& mm) {
            if (!p->moved && std::fabs(mm.x - p->pressed) < 3) return;
            p->moved = true;
            p->at = std::clamp(p->at + (mm.x - p->last) * (mm.mods & ModShift ? 10 : mm.mods & ModCtrl ? 0.1 : 1), 0.0, most * rate);
            p->last = mm.x;
            if (const long long to = std::llround(p->at); to != p->sent) set(double(p->sent = to) / rate);
        }, [p, type](const Mouse&) {
            if (!p->moved) type();
        }, Cursor::Number);
        m_drag->paced = m_drag->endless = true;
    };
    return x + w;
}

// A number that is pulled or typed, with its unit after it. Returns where it ends.
float Editor::valueCell(const std::string& id, float x, float cy, double value, const char* unit, double lo, double hi, double perPx, bool on,
                        std::function<void(double)> set) {
    std::string number = m_fineValue ? fine(value) : plain(value);
    if (m_tenths) {  // always one figure after the point, as a grade is read
        char one[32];
        std::snprintf(one, sizeof one, "%.1f", std::fabs(value) < 0.05 ? 0.0 : value);
        number = one;
    }
    const bool typing = m_typing && m_typing->id == id && m_editId == id;
    const float w = measure(number, 12, 400, true) + 1;  // figures of one width: the number does not tremble as it changes
    if (typing) {
        const Rect f{x - 6, cy - 11, std::max(56.f, measure(m_typing->text, 12) + 18), 22};
        m_c->fillRoundRect(f, 3, T(C::field));
        m_c->strokeRoundRect(f, 3, 1.5f, T(C::accent));
        fieldLine(id, m_typing->text, {x, cy - 7, f.w - 10, 14}, f, 12, C::text);
        return f.right();
    }
    const bool over = on && hot(id);
    // A number and its unit are read from the left in every language: in a mirrored panel the unit takes the first place.
    const float unitW = unit && *unit ? std::ceil(measure(unit, 12)) : 0;
    const float numberX = m_mirrored && unitW > 0 ? x + unitW + 3 : x, unitX = m_mirrored ? x : x + w + 3;
    text(number, {numberX, cy - 7, w + 4, 14}, 12, on ? C::accent : C::textOff, 400, 0, true);
    if (over) m_c->fillRect({numberX, cy + 7, w - 1, 1}, T(C::accent));
    if (unitW > 0) text(unit, {unitX, cy - 7, unitW + 4, 14}, 12, on ? C::textMuted : C::textOff);
    const float end = x + w + (unitW > 0 ? 3 + unitW : 0);
    auto& h = hit({x - 4, cy - 11, end - x + 8, 22}, id, on ? Cursor::Number : Cursor::Arrow);
    if (!on) return end;
    h.number = true;
    h.tip = shownText("Drag to change, click to type");
    const auto type = [this, id, number, lo, hi, set] {
        m_typing = Typing{id, number, lo, hi, set};
        typeInto(id, m_typing->text);
    };
    h.dbl = [type](const Mouse&) { type(); };
    h.down = [this, type, value, lo, hi, perPx, set](const Mouse& m) {
        // It moves once the hand does, and then by whole steps from where it stood; let go in one place, it is typed in.
        struct Pull { double from, at, sent; float pressed, last; double step; bool moved = false; };
        const auto p = std::make_shared<Pull>(Pull{value, value, value, m.x, m.x, 0});
        startDrag([p, set, lo, hi, perPx](const Mouse& mm) {
            if (!p->moved && std::fabs(mm.x - p->pressed) < 3) return;
            p->moved = true;
            const double step = perPx * (mm.mods & ModShift ? 10 : mm.mods & ModCtrl ? 0.1 : 1);
            if (step != p->step) p->step = step, p->from = p->at = p->sent;
            p->at += (mm.x - p->last) * step;
            p->last = mm.x;
            const double to = std::clamp(p->from + std::round((p->at - p->from) / step) * step, lo, hi);
            // Past an end the hand has not to come all the way back before the number follows it again.
            if (p->at < lo) p->at = lo;
            if (p->at > hi) p->at = hi;
            if (to != p->sent) set(p->sent = to);
        }, [this, p, type](const Mouse&) {
            if (!p->moved) return type();
            if (!m_dialog || m_dialog->kind != "preferences") edited();  // a preference is not the project's
        }, Cursor::Number);
        m_drag->endless = true;
    };
    return end;
}

void Editor::paintProperties(const Rect& all) {
    // Two pages where there is a grade to show: the clip's own numbers, and its colour.
    Rect b = all;
    const bool grade = colourMode() || (m_cm.info.isObject() && !m_selected.empty() && m_cm.clip == *m_selected.begin() && !m_cm.any && colourEffect());
    if (grade) {
        const float tab = std::min(110.f, (all.w - 2 * S::stripInset) / 2);
        for (int i = 0; i < 2; ++i) {
            const bool colour = i == 1, on = m_cm.colourTab == colour;
            const Rect r{all.x + S::stripInset + float(i) * tab, all.y + 8, tab - 4, S::control};
            const std::string id = colour ? "prop:tab:color" : "prop:tab:video";
            if (on || hot(id)) m_c->fillRoundRect(r, 4, T(on ? C::controlRaised : C::control));
            text(colour ? "Color" : "Video", {r.x, r.y + 5, r.w, 14}, 12, on ? C::textStrong : C::textMuted, on ? 600 : 400, 1);
            hit(r, id, Cursor::Hand).down = [this, colour](const Mouse&) { m_cm.colourTab = colour; };
        }
        m_c->fillRect({all.x, all.y + 39, all.w, 1}, T(C::barBorder));
        b = {all.x, all.y + 40, all.w, std::max(0.f, all.h - 40)};
        if (m_cm.colourTab) return paintColourProperties(b);
    }
    // A text layer's properties are its text (board Captions: the Properties tab shows the caption's style).
    if (m_clipInfo.isObject() && m_clipInfo.at("generator").isArray())
        for (const auto& n : m_clipInfo.at("generator").asArray())
            if (n.at("type").asString() == "fx.generate.text" || n.at("type").asString() == "shape.draw") {
                paintEssentialGraphics(b);
                return;
            }
    if (m_clipInfo.isNull() || !m_clipInfo.isObject()) {
        if (!m_project || !m_c) return;
        // The sentence gets the room its own font needs: at the narrowest window it is two lines, and it wraps rather
        // than ending in an ellipsis. It used to be one ellipsised line, which reached the owner as "Select a clip in
        // the Timeline to see its prop...".
        const EmptyState es = propertiesEmptyStyle();
        TextStyle st;
        st.family = m_arabic && m_arabicFont ? Fonts::arabic : Fonts::ui();
        st.size = es.size;
        st.color = T(C::textOff);
        st.weight = Weight::Regular;
        st.wrap = es.wrap;
        st.lineHeight = es.lineHeight;
        st.ellipsis = es.ellipsis;
        const float h = es.lineHeight * 2 + 2;  // room for the two lines the narrowest panel needs
        (void)m_c->text(shownText("Select a clip in the Timeline to see its properties"), {b.x + 10, b.y + b.h / 2 - h / 2, b.w - 20, h}, st);
        return;
    }
    // A copy, not a reference: everything below may read the clip again, which replaces m_clipInfo.
    const Json ci = onFile() ? clipJson(*m_selected.begin()) : m_clipInfo;
    const Json& mo = ci.at("motion");
    const qd_id clip = std::strtoull(ci.at("id").asString().c_str(), nullptr, 10);
    bool isVideo = true, isMedia = false;
    int mediaW = 0, mediaH = 0;
    for (const auto& c : m_clips) {
        if (c.id != clip || c.track >= m_tracks.size()) continue;
        isVideo = m_tracks[c.track].video;
        isMedia = c.kind != "generator";
        for (const auto& m : m_media)
            if (m.path == c.media) mediaW = m.width, mediaH = m.height;
    }
    const double length = ci.at("duration").asNumber(), local = m_position - ci.at("start").asNumber();
    const bool here = local >= -1e-6 && local <= length + 1e-6;  // the playhead is on the clip
    const double when = std::clamp(local, 0.0, length);

    // The foot: what changes the clip's speed.
    const float footH = S::control + S::stripInset + 8;
    const Rect body{b.x, b.y, b.w, std::max(0.f, b.h - footH)};
    m_c->fillRect({b.x, body.bottom(), b.w, 1}, T(C::barBorder));
    {
        const std::string label = shownText("Adjust speed…");
        const bool on = enabled("Speed/Duration…") && isMedia;
        const Rect r{b.x + S::stripInset + 1, body.bottom() + (footH - S::control) / 2, measure(label, 12) + 46, S::control};
        m_c->fillRoundRect(r, 4, T(on && hot("prop:speed") ? C::control : C::field));
        m_c->strokeRoundRect(r, 4, 1, T(C::fieldRing));
        icon("speed", {r.x + 8, r.y + 3, 18, 18}, on ? C::text : C::textOff);
        text(label, {r.x + 33, r.y + 5, r.w - 38, 14}, 12, on ? C::text : C::textOff);
        auto& h = hit(r, "prop:speed");
        if (on) h.down = [this](const Mouse&) { command("Speed/Duration…"); };
        else h.tipWhy = shownText("Titles and graphics have no speed of their own.");
    }

    const std::size_t firstHit = m_nextHits.size();
    hit(body, "prop:list");
    m_c->pushClip(body);
    const float bar = 16, right = b.right() - bar, left = b.x + S::stripInset;
    const float nameX = b.x + (b.w < 230 ? 18.f : 35.f), keyX = right - 27;                               // the names; the diamonds' middle
    const float v1 = b.x + std::round(std::clamp(b.w * 0.44f, b.w < 230 ? 84.f : 112.f, 157.f));      // the first value
    const float v2 = v1 + std::round(std::min(75.f, (keyX - 14 - v1) * 0.56f));    // the second
    constexpr float kRow = 32;
    m_propScroll = std::clamp(m_propScroll, 0.f, std::max(0.f, m_propLength - body.h));
    float y = b.y - m_propScroll;
    const float top = y;

    // What is chosen: its kind in its own colour, and its name.
    Color own = isVideo ? kLabels[0].clip : kLabels[2].clip;
    for (const auto& c : m_clips)
        if (c.id == clip) own = clipLabel(c);
    icon(isVideo ? "film" : "wave-audio", {left, y + 16, 18, 18}, own);
    text(ci.at("name").asString(), {left + 26, y + 18, right - left - 60, 15}, 12.5f, C::textStrong, 600);
    iconButton("prop:more", "more", {right - 27 - S::control / 2, y + 13, S::control, S::control}, 20, C::text,
               [this, clip, r = Rect{right - 27, y + 38, 0, 0}] { clipMenu(clip, r.x, r.y); });
    std::string where;
    for (const auto& c : m_clips)
        if (c.id == clip && c.track < m_tracks.size()) where = m_tracks[c.track].label;
    char info[96];
    if (isVideo && mediaW > 0) std::snprintf(info, sizeof info, "%s · %d × %d · %s", where.c_str(), mediaW, mediaH, timecode(length, m_fps).c_str());
    else std::snprintf(info, sizeof info, "%s · %s", where.c_str(), timecode(length, m_fps).c_str());
    text(info, {left + 26, y + 34, right - left - 60, 13}, 11, C::textFaint);
    y += 58;
    const auto rule = [&] { m_c->fillRect({left, y, right - left - 4, 1}, T(C::barBorder)); };
    rule();

    // A part of the panel: it opens and closes by its name, and its arrow puts everything in it back.
    const auto section = [&](const char* title, bool openAtFirst, std::function<void()> reset) {
        const std::string id = std::string("prop:part:") + title;
        const bool open = m_propFolded.count(title) ? !openAtFirst : openAtFirst;
        const float cy = y + 23;
        chevron(id, open, {left, cy - 6, 12, 12}, C::text);
        text(title, {nameX - 2, cy - 7, right - nameX - 50, 15}, 12.5f, C::textStrong, 600);
        hit({left - 4, cy - 14, right - left - 40, 28}, id).down = [this, t = std::string(title)](const Mouse&) {
            if (!m_propFolded.erase(t)) m_propFolded.insert(t);
            m_host.invalidate();
        };
        if (reset && open) {
            iconButton(std::string("prop:reset:") + title, "reset", {keyX - S::control / 2, cy - S::control / 2, S::control, S::control}, 18, C::text, reset);
            m_nextHits.back().tip = shownText("Reset");
        }
        y += 42;
        return open;
    };
    const auto done = [&](float space) {
        y += space;
        rule();
    };

    const auto again = [this] {
        m_dirty = true;
        reloadClip();
        if (m_pb) qd_playback_refresh(m_pb);
        m_host.invalidate();
    };
    const auto timesOf = [&ci](const char* prop) {
        std::vector<double> t;
        const Json& k = ci.at("keyframes").at(prop);
        if (k.isArray())
            for (const auto& e : k.asArray()) t.push_back(e.asNumber());
        return t;
    };
    // The diamond: empty where nothing moves, outlined in the accent where something does, full on a keyframe.
    const auto diamond = [&](const char* prop, float cy, std::function<void(double)> put) {
        const auto times = timesOf(prop);
        bool on = false;
        for (const double t : times) on = on || std::fabs(t - when) < 0.5 / std::max(1.0, m_fps);
        on = on && here;
        const std::string id = std::string("prop:key:") + prop;
        const Color c = T(!here ? C::textOff : !times.empty() || hot(id) ? C::accent : C::textMuted);
        const float x = keyX, r = 5;
        if (on) m_c->fillPolygon({{x, cy - r}, {x + r, cy}, {x, cy + r}, {x - r, cy}}, c);
        else m_c->polyline({{x, cy - r}, {x + r, cy}, {x, cy + r}, {x - r, cy}, {x, cy - r}}, 1.2f, c);
        auto& h = hit({x - 12, cy - 12, 24, 24}, id);
        h.tip = shownText(on ? "Remove the keyframe" : "Add a keyframe here");
        if (!here) { h.tipWhy = shownText("The playhead is not on this clip."); return; }
        h.down = [this, clip, p = std::string(prop), on, one = times.size() == 1, when, put](const Mouse&) {
            if (!on) put(when);
            else if (one) qd_clip_clear_keyframes(m_project, m_seq, clip, 0, p.c_str());  // the last one: its value stays
            else qd_keyframe_remove(m_project, m_seq, clip, 0, p.c_str(), when);
            edited();
        };
    };
    const auto name = [&](const char* label, float cy) { text(label, {nameX, cy - 7, v1 - nameX - 8, 14}, 12, C::textMuted); };
    // What a change is written as: a keyframe at the playhead where the property moves, one value where it does not.
    const auto at = [&](const char* prop) { return timesOf(prop).empty() ? -1.0 : when; };

    if (isVideo) {
        const auto pair = [&mo](const char* p) { return std::pair{mo.at(p).asArray()[0].asNumber(), mo.at(p).asArray()[1].asNumber()}; };
        const auto [px, py] = pair("position");
        const auto [sx, sy] = pair("scale");
        const auto [ax, ay] = pair("anchor");
        const double rot = mo.at("rotation").asNumber(), op = mo.at("opacity").asNumber();
        const auto move = [this, clip, again](const char* p, double x, double yv, double t) {
            qd_clip_set_motion(m_project, m_seq, clip, p, x, yv, t, 0);
            again();
        };
        const bool linked = m_scaleLinked && std::fabs(sx - sy) < 1e-6;
        const double halfW = m_seqW / 2.0, halfH = m_seqH / 2.0;
        if (section("Transform", true, [this, clip] {
                for (const char* p : {"position", "scale", "anchor", "rotation", "opacity"}) {
                    qd_clip_clear_keyframes(m_project, m_seq, clip, 0, p);
                    const double v = p[0] == 's' || p[0] == 'o' ? 1 : 0;
                    qd_clip_set_motion(m_project, m_seq, clip, p, v, v, -1, 0);
                }
                edited();
            })) {
            // Fill covers the frame and cuts what is outside it; Fit shows the whole picture.
            float x = nameX;
            const double wide = mediaW > 0 && mediaH > 0 ? (double(mediaW) / mediaH) / (double(m_seqW) / std::max(1, m_seqH)) : 1;
            for (const bool fill : {true, false}) {
                const std::string label = shownText(fill ? "Fill" : "Fit"), id = fill ? "prop:fill" : "prop:fit";
                const Rect r{x - 6, y - 2, measure(label, 12) + 42, S::control};
                hoverGround(id, r, 4, C::hoverFill);
                icon(fill ? "fill-frame" : "fit-frame", {x, y + 1, 18, 18}, C::text);
                text(label, {x + 26, y + 3, r.w - 30, 14}, 12, C::text);
                hit(r, id).down = [move, fill, wide, tp = at("position"), ts = at("scale")](const Mouse&) {
                    const double s = fill ? std::max(wide, 1 / wide) : 1;
                    move("position", 0, 0, tp);
                    move("scale", s, s, ts);
                };
                x += r.w + 12;
            }
            y += 40;
            name("Position", y);
            const double tp = at("position"), ta = at("anchor"), ts = at("scale"), tr = at("rotation"), to = at("opacity");
            valueCell("prop:Position", v1, y, px + halfW, "X", -100000, 100000, 1, true, [move, halfW, py = py, tp](double v) { move("position", v - halfW, py, tp); });
            valueCell("prop:PositionY", v2, y, py + halfH, "Y", -100000, 100000, 1, true, [move, halfH, px = px, tp](double v) { move("position", px, v - halfH, tp); });
            diamond("position", y, [move, px = px, py = py](double t) { move("position", px, py, t); });
            y += kRow;
            name("Anchor point", y);
            valueCell("prop:Anchor", v1, y, ax + halfW, "X", -100000, 100000, 1, true, [move, halfW, ay = ay, ta](double v) { move("anchor", v - halfW, ay, ta); });
            valueCell("prop:AnchorY", v2, y, ay + halfH, "Y", -100000, 100000, 1, true, [move, halfH, ax = ax, ta](double v) { move("anchor", ax, v - halfH, ta); });
            diamond("anchor", y, [move, ax = ax, ay = ay](double t) { move("anchor", ax, ay, t); });
            y += kRow;
            name("Scale", y);
            valueCell("prop:Scale", v1, y, sx * 100, "%", 0, 10000, 0.5, true, [move, linked, sy = sy, ts](double v) { move("scale", v / 100, linked ? v / 100 : sy, ts); });
            valueCell("prop:ScaleY", v2, y, sy * 100, "%", 0, 10000, 0.5, !linked, [move, sx = sx, ts](double v) { move("scale", sx, v / 100, ts); });
            if (v2 - v1 >= 56) {
                iconButton("prop:scale-link", "link", {v2 - 24, y - 10, 20, 20}, 14, linked ? C::text : C::textOff, [this, move, linked, sx = sx, ts] {
                    m_scaleLinked = !linked;
                    if (m_scaleLinked) move("scale", sx, sx, ts);  // together again: the height takes the width's
                    m_host.invalidate();
                });
                m_nextHits.back().tip = shownText(linked ? "Width and height change together" : "Width and height change on their own");
            }
            diamond("scale", y, [move, sx = sx, sy = sy](double t) { move("scale", sx, sy, t); });
            y += kRow;
            name("Rotation", y);
            valueCell("prop:Rotation", v1, y, rot, "\xC2\xB0", -36000, 36000, 0.5, true, [move, tr](double v) { move("rotation", v, 0, tr); });
            diamond("rotation", y, [move, rot](double t) { move("rotation", rot, 0, t); });
            y += kRow;
            name("Opacity", y);
            valueCell("prop:Opacity", v1, y, op * 100, "%", 0, 100, 0.5, true, [move, to](double v) { move("opacity", v / 100, 0, to); });
            diamond("opacity", y, [move, op](double t) { move("opacity", op, 0, t); });
            y += kRow;
            name("Blend mode", y);
            const std::string blend = mo.at("blend").asString();
            std::string shown = "Normal";
            for (const auto& [k, n] : blendModes())
                if (blend == k) shown = n;
            const Rect bf{v1 - 8, y - S::control / 2, keyX + 6 - v1 + 8, S::control};
            dropdown("prop:blend", bf, shown, [this, bf, blend, clip] {
                std::vector<MenuItem> items;
                for (const auto& [k, n] : blendModes()) {
                    MenuItem it;
                    it.label = n;
                    it.command = k;
                    it.checked = blend == k;
                    items.push_back(it);
                }
                const std::string c = menu(items, bf.x, bf.bottom() + 2);
                if (!c.empty() && qd_clip_set_blend(m_project, m_seq, clip, c.c_str()) == 1) edited();
            });
            done(26);
        } else {
            done(4);
        }
        // Crop is an effect on the clip; the first number changed here puts it on.
        qd_id crop = 0;
        double side[4] = {0, 0, 0, 0};
        const char* const keys[4] = {"left", "top", "right", "bottom"};
        const char* const names[4] = {"Left", "Top", "Right", "Bottom"};
        for (const auto& e : ci.at("effects").asArray()) {
            if (crop || e.at("type").asString() != "fx.transform.crop") continue;
            crop = std::strtoull(e.at("id").asString().c_str(), nullptr, 10);
            for (const auto& p : e.at("params").asArray())
                for (int i = 0; i < 4; ++i)
                    if (p.at("key").asString() == keys[i]) side[i] = p.at("value").asNumber();
        }
        if (section("Crop", false, crop ? std::function<void()>([this, clip, crop] {
                if (qd_effect_remove(m_project, m_seq, clip, crop) == 1) edited();
            }) : nullptr)) {
            y += 4;
            for (int i = 0; i < 4; ++i) {
                name(names[i], y);
                valueCell(std::string("prop:Crop") + names[i], v1, y, side[i], "%", 0, 100, 0.5, true, [this, clip, again, key = keys[i]](double v) {
                    qd_id fx = 0;  // looked for each time: the first change makes it
                    const Json now = onFile() ? clipJson(clip) : m_clipInfo;
                    for (const auto& e : now.at("effects").asArray())
                        if (!fx && e.at("type").asString() == "fx.transform.crop") fx = std::strtoull(e.at("id").asString().c_str(), nullptr, 10);
                    if (!fx) fx = qd_effect_add(m_project, m_seq, clip, "fx.transform.crop");
                    if (fx) qd_effect_set(m_project, m_seq, clip, fx, key, &v, 1, -1);
                    again();
                });
                y += kRow;
            }
            done(-6);
        } else {
            done(4);
        }
    }
    if (section("Audio", true, [this, clip] {
            qd_clip_clear_keyframes(m_project, m_seq, clip, 0, "volume");
            qd_clip_set_volume(m_project, m_seq, clip, 0, -1);
            edited();
        })) {
        const double db = ci.at("volumeDb").asNumber(), tv = at("volume");
        const auto put = [this, clip, again](double v, double t) {
            qd_clip_set_volume(m_project, m_seq, clip, v, t);
            again();
        };
        y += 4;
        name("Volume", y);
        valueCell("prop:Volume", v1, y, db, "dB", -96, 15, 0.1, true, [put, tv](double v) { put(v, tv); });
        diamond("volume", y, [put, db](double t) { put(db, t); });
        y += kRow - 7;
        text("Open more audio controls", {nameX, y, right - nameX, 14}, 12, C::accent);
        hit({nameX - 4, y - 4, measure("Open more audio controls", 12) + 8, 22}, "prop:audio-more").down = [this](const Mouse&) {
            workspaceCall("workspace.open", "\"panel\":\"essential_sound\",\"near\":\"properties\"");
            saveWorkspace();
        };
        y += 26;
    }
    if (isVideo && ci.at("kind").asString() == "generator") y = paintLayers({b.x, b.y, b.w - bar, b.h}, y, clip);
    m_c->popClip();
    m_propLength = y - top + 8;
    clipHits(firstHit, body);
    if (m_propLength > body.h) {
        const float h = std::max(24.f, body.h * body.h / m_propLength), room = body.h - h;
        const float at0 = m_propLength > body.h ? m_propScroll / (m_propLength - body.h) * room : 0;
        const Rect knob{b.right() - 11, body.y + at0, 6, h};
        m_c->fillRoundRect(knob, 3, T(lit("prop:scroll", C::textMuted, C::controlRaised)));
        hit({knob.x - 4, body.y, 14, body.h}, "prop:scroll").down = [this, room, all = m_propLength - body.h](const Mouse& m) {
            startDrag([this, room, all, y0 = m.y, s0 = m_propScroll](const Mouse& mm) { m_propScroll = s0 + (mm.y - y0) / std::max(1.f, room) * all; }, nullptr, Cursor::Arrow);
        };
    }
    for (std::size_t i = firstHit; i < m_nextHits.size(); ++i)
        if (!m_nextHits[i].wheel) m_nextHits[i].wheel = [this](float notches, unsigned) { m_propScroll = std::max(0.f, m_propScroll - notches * 48); };
}

}  // namespace fd
