// Color Mode: grading at the picture. Round controls stand in groups under the Program monitor; one is pressed and the
// pointer sets it - up and down for the control, sideways for its second value - while a scope beside the picture shows
// what it does. A press that is let go at once keeps the control in hand until the next press. A clip carries any
// number of adjustments in the order they are applied, and the sequence has its own over everything.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
constexpr const char* kMode = "fx.color.mode";
constexpr std::array<const char*, 4> kParts{"", "sh.", "hi.", "my."};
constexpr int kHues = 8;
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }

struct Knob {
    const char *id, *label, *icon, *up, *side;  // side: its second value, "" for none
    double rest, low, high, perPx;
    double sideRest, sideLow, sideHigh, sidePerPx;
    enum Scope { None, Levels, Colours } scope;
    bool plane;  // both values at once, as a place on the scope
};
constexpr std::array<Knob, 5> kTone{{
    {"contrast", "Contrast", "cm-contrast", "contrast", "pivot", 1, 0, 3, 0.006, 0, -0.4, 0.4, 0.001, Knob::Levels, false},
    {"exposure", "Exposure", "cm-exposure", "exposure", "black", 0, -5, 5, 0.01, 0, -1, 1, 0.004, Knob::Levels, false},
    {"temperature", "Temperature", "cm-temperature", "temperature", "tint", 0, -100, 100, 0.4, 0, -100, 100, 0.4, Knob::Colours, true},
    {"balance", "Balance", "cm-balance", "balanceY", "balanceX", 0, -1, 1, 0.0025, 0, -1, 1, 0.0025, Knob::Colours, true},
    {"saturation", "Saturation", "cm-saturation", "saturation", "", 1, 0, 3, 0.006, 0, 0, 0, 0, Knob::Colours, false},
}};
constexpr std::array<Knob, 3> kShift{{
    {"sat", "Sat Shift", "cm-shift-sat", "Sat", "", 0, -1, 1, 0.006, 0, 0, 0, 0, Knob::Colours, false},
    {"turn", "Hue Shift", "cm-shift-hue", "Turn", "", 0, -1, 1, 0.006, 0, 0, 0, 0, Knob::Colours, false},
    {"luma", "Luma Shift", "cm-shift-luma", "Luma", "", 0, -1, 1, 0.006, 0, 0, 0, 0, Knob::Levels, false},
}};
constexpr std::array<Knob, 2> kDetail{{
    {"texture", "Texture", "cm-texture", "texture", "textureSize", 0, -100, 100, 0.6, 8, 1, 60, 0.05, Knob::None, false},
    {"sharpness", "Sharpness", "cm-sharpness", "sharpness", "sharpnessSize", 0, -100, 100, 0.6, 1.2, 0.3, 10, 0.01, Knob::None, false},
}};

Color hueColour(double turn, double sat = 0.72, double value = 0.92) {
    turn -= std::floor(turn);
    const auto part = [&](double n) {
        const double k = std::fmod(n + turn * 6, 6.0);
        return std::uint32_t(std::lround(255 * (value - value * sat * std::max(0.0, std::min({k, 4 - k, 1.0})))));
    };
    return Color{part(5) << 24 | part(3) << 16 | part(1) << 8 | 0xFF};
}
Color faded(Color c, double a) { return Color{(c.rgba & 0xFFFFFF00u) | std::uint32_t(std::lround(a * double(c.a())))}; }

// Looks that come with the program: values for one adjustment, written for it.
struct Look { const char* name; std::array<std::pair<const char*, double>, 7> values; };
constexpr std::array<Look, 10> kLooks{{
    {"Clean Contrast", {{{"contrast", 1.18}, {"black", -0.08}, {"saturation", 1.06}}}},
    {"Warm Evening", {{{"temperature", 22}, {"contrast", 1.1}, {"hi.balanceY", 0.06}, {"hi.balanceX", -0.05}, {"saturation", 1.05}}}},
    {"Cool Morning", {{{"temperature", -18}, {"tint", -4}, {"exposure", 0.12}, {"sh.balanceX", 0.05}, {"saturation", 0.92}}}},
    {"Teal and Amber", {{{"sh.balanceX", 0.07}, {"sh.balanceY", -0.08}, {"hi.balanceX", -0.07}, {"hi.balanceY", 0.07}, {"contrast", 1.12}, {"saturation", 1.08}}}},
    {"Soft Film", {{{"contrast", 0.88}, {"black", 0.22}, {"saturation", 0.88}, {"hi.temperature", 8}, {"texture", -18}}}},
    {"Bleached", {{{"saturation", 0.45}, {"contrast", 1.45}, {"exposure", 0.1}}}},
    {"Night", {{{"exposure", -0.8}, {"temperature", -26}, {"saturation", 0.75}, {"contrast", 1.15}}}},
    {"Desert", {{{"temperature", 16}, {"tint", 6}, {"saturation", 1.12}, {"black", 0.08}, {"contrast", 1.08}}}},
    {"Black and White", {{{"saturation", 0}, {"contrast", 1.2}}}},
    {"Smooth Skin", {{{"texture", -55}, {"textureSize", 7}, {"sharpness", 12}}}},
}};
}  // namespace

// ---------------------------------------------------------------- what is graded
// The chosen clip; without one, the topmost picture under the playhead, so stepping through the cut grades each clip.
qd_id Editor::colourClip() const {
    if (!m_project || !m_seq) return 0;
    if (m_cm.sequence) return qd_sequence_grade(m_project, m_seq);
    for (const auto& c : m_clips)
        if (m_selected.count(c.id) && c.track < m_tracks.size() && m_tracks[c.track].video) return c.id;
    for (std::size_t t = m_tracks.size(); t-- > 0;)
        if (m_tracks[t].video)
            if (const ClipView* c = clipUnderPlayhead(t); c && c->enabled) return c->id;
    return 0;
}

void Editor::readColour(bool force) {
    const qd_id clip = colourClip();
    const long long frame = std::llround(m_position * std::max(1.0, m_fps));
    const auto key = std::make_tuple(m_seq, clip, m_editStamp, frame, m_cm.sequence);
    const bool needSuggested = clip != 0 && m_cm.suggested.empty() && !m_drag && !playing();
    if (!force && key == m_colourReadKey && !needSuggested) return;
    m_colourReadKey = key;
    if (clip != m_cm.clip) m_cm.effect = m_cm.mask = 0, m_cm.suggested.clear(), m_cm.clip = clip;
    m_cm.info = readClip(clip);
    if (!m_cm.info.isObject()) return;
    bool there = false;
    qd_id last = 0;
    for (const auto& e : m_cm.info.at("effects").asArray())
        if (e.at("type").asString() == kMode) last = idOf(e.at("id")), there = there || last == m_cm.effect;
    if (!there) m_cm.effect = last, m_cm.mask = 0;
    if (m_cm.mask && !colourMask()) m_cm.mask = 0;
    if (m_cm.suggested.empty() && !m_drag && !playing()) {
        std::array<double, 6> h{};
        const int n = qd_clip_main_hues(m_project, m_seq, clip, m_position, h.data(), int(h.size()));
        m_cm.suggested.assign(h.begin(), h.begin() + std::max(0, n));
        std::sort(m_cm.suggested.begin(), m_cm.suggested.end());
        if (m_cm.suggested.empty()) m_cm.suggested = {0, 60, 120, 180, 240, 300};
    }
}

Json Editor::readClip(qd_id clip) const {
    if (!clip) return {};
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(clip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
    return r && r.value().at("result").isObject() ? Json(r.value().at("result")) : Json();
}

const Json* Editor::colourEffect() const {
    if (m_cm.info.isObject())
        for (const auto& e : m_cm.info.at("effects").asArray())
            if (idOf(e.at("id")) == m_cm.effect) return &e;
    return nullptr;
}

const Json* Editor::colourMask() const {
    if (const Json* e = colourEffect(); e && e->contains("masks"))
        for (const auto& m : e->at("masks").asArray())
            if (idOf(m.at("id")) == m_cm.mask) return &m;
    return nullptr;
}

namespace {
const Json* paramOf(const Json* effect, const std::string& key) {
    if (effect)
        for (const auto& p : effect->at("params").asArray())
            if (p.at("key").asString() == key) return &p;
    return nullptr;
}
}  // namespace

double Editor::colourValue(const std::string& key, double rest) const {
    const Json* p = paramOf(colourEffect(), key);
    return p && p->at("value").isNumber() ? p->at("value").asNumber() : rest;
}

// The adjustment that is worked on; the first change makes one.
qd_id Editor::colourAdjust() {
    if (m_cm.effect || !m_cm.clip) return m_cm.effect;
    m_cm.effect = qd_effect_add(m_project, m_seq, m_cm.clip, kMode);
    if (m_cm.effect) qd_effect_set_name(m_project, m_seq, m_cm.clip, m_cm.effect, shownText("Adjust 1").c_str());
    readColour();
    return m_cm.effect;
}

void Editor::setColour(const std::string& key, double v) {
    const qd_id fx = colourAdjust();
    if (!fx) return;
    const Json* p = paramOf(colourEffect(), key);
    const bool keyed = p && p->at("keyframes").isArray() && !p->at("keyframes").asArray().empty();
    qd_effect_set(m_project, m_seq, m_cm.clip, fx, key.c_str(), &v, 1, keyed ? std::max(0.0, m_position - m_cm.info.at("start").asNumber()) : -1);
    colourChanged();
}

void Editor::colourChanged() {
    readColour();
    if (m_pb) qd_playback_seek(m_pb, m_position);
    m_scopeKey = -1;
    m_cm.hudKey.clear();
    m_dirty = true;
    m_host.invalidate();
}

// The colours that can be shifted: those the adjustment has, or what the picture is made of.
std::vector<double> Editor::colourHues() const {
    std::vector<double> out;
    for (int i = 1; i <= kHues; ++i)
        if (const double h = colourValue("hue" + std::to_string(i), -1); h >= 0) out.push_back(h);
    return out.empty() ? m_cm.suggested : out;
}
void Editor::keepHues(const std::vector<double>& hues) {
    for (int i = 0; i < kHues; ++i) setColour("hue" + std::to_string(i + 1), i < int(hues.size()) ? hues[std::size_t(i)] : -1);
}

void Editor::addAdjustment(const char* name) {
    int n = 1;
    for (const auto& e : m_cm.info.isObject() ? m_cm.info.at("effects").asArray() : std::vector<Json>{}) n += e.at("type").asString() == kMode;
    const qd_id e = m_cm.clip ? qd_effect_add(m_project, m_seq, m_cm.clip, kMode) : 0;
    if (!e) return;
    qd_effect_set_name(m_project, m_seq, m_cm.clip, e, name ? name : (shownText("Adjust") + " " + std::to_string(n)).c_str());
    m_cm.effect = e;
    m_cm.mask = 0;
    readColour();
}

// ---------------------------------------------------------------- the panel
void Editor::paintColorControls(const Rect& b) {
    if (!m_cm.info.isObject()) {
        text("Move the playhead over a clip to grade it", {b.x, b.y + b.h / 2 - 8, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    const auto small = [&](const std::string& id, const char* glyph, float x, float y, const char* tip, bool can, bool on, std::function<void()> act, const char* why = nullptr) {
        const Rect r{x, y, S::control, S::control};
        if (on || (can && hot(id))) m_c->fillRoundRect(r, 4, T(on ? C::accentSoft : C::control));
        icon(glyph, {r.x + 4, r.y + 4, 16, 16}, on ? C::accent : can ? C::textMuted : C::textOff);
        auto& h = hit(r, id, can ? Cursor::Hand : Cursor::Arrow);
        h.tip = shownText(tip);
        if (can) h.down = [act = std::move(act)](const Mouse&) { act(); };
        else if (why) h.tipWhy = shownText(why);
    };

    // ---- the tools, down the left edge
    const float toolW = 40;
    m_c->fillRect({b.x + toolW, b.y, 1, b.h}, T(C::barBorder));
    small("cm:select", "select", b.x + 8, b.y + 8, "Selection Tool", true, m_cm.tool == "select", [this] { m_cm.tool = "select"; });
    static const std::array<std::tuple<const char*, const char*, const char*>, 6> tools{{{"object", "Object Mask Tool", "obj-mask"}, {"ellipse", "Ellipse Mask Tool", "ellipse"}, {"rectangle", "Rectangle Mask Tool", "rect"},
                                                                                        {"pen", "Pen Mask Tool", "pen"}, {"hsl", "HSL Mask Tool", "mask-hsl"}, {"luma", "Luminance Mask Tool", "mask-luma"}}};
    {
        const auto chosen = std::find_if(tools.begin(), tools.end(), [&](const auto& t) { return m_cm.maskTool == std::get<0>(t); });
        const Rect r{b.x + 8, b.y + 36, S::control, S::control};
        const bool on = m_cm.tool != "select" && m_cm.tool != "hand";
        if (on || hot("cm:mask")) m_c->fillRoundRect(r, 4, T(on ? C::accentSoft : C::control));
        icon(std::get<2>(*chosen), {r.x + 4, r.y + 4, 16, 16}, on ? C::accent : C::textMuted);
        m_c->fillPolygon({{r.right() - 1, r.bottom() - 5}, {r.right() - 1, r.bottom() - 1}, {r.right() - 5, r.bottom() - 1}}, T(C::textMuted));
        auto& h = hit(r, "cm:mask", Cursor::Hand);
        h.tip = shownText(std::get<1>(*chosen));
        h.tipBody = shownText("Press again, or right-click, for the other masks");
        const auto open = [this, r](const Mouse&) {
            std::vector<MenuItem> items;
            for (const auto& [id, label, glyph] : tools) {
                MenuItem it;
                it.label = label;
                it.command = id;
                it.checked = m_cm.maskTool == id;
                items.push_back(std::move(it));
            }
            const std::string got = menu(items, r.x, r.bottom() + 2);
            for (const auto& t : tools)
                if (got == std::get<0>(t) || got == std::get<1>(t)) m_cm.tool = m_cm.maskTool = std::get<0>(t), m_cm.direct = true;
        };
        h.right = open;
        h.down = [this, on, open](const Mouse& m) {
            if (on) open(m);
            else m_cm.tool = m_cm.maskTool, m_cm.direct = true;
        };
    }

    small("cm:direct", "mask", b.x + 8, b.y + 64, "Show the mask on the picture", m_cm.mask != 0, m_cm.mask && m_cm.direct, [this] { m_cm.direct = !m_cm.direct; }, "Choose a mask first.");

    // ---- the adjustments: the clip's, then the sequence's
    const bool low = b.h < 212;  // a short panel gives up the names over the two rows, then some of the controls' size
    const float left = b.x + toolW + 12, right = b.right() - 44, chipY = low ? 6.f : 28.f;
    float x = left;
    const auto row = [&](bool sequence, float room) {
        const char* title = sequence ? "Sequence" : "Clip";
        if (!low) {
            icon(sequence ? "sequence" : "film", {x, b.y + 9, 12, 12}, C::textFaint);
            text(title, {x + 17, b.y + 8, 80, 14}, 11.5f, C::textMuted);
        } else {
            icon(sequence ? "sequence" : "film", {x, b.y + chipY + 7, 14, 14}, C::textFaint);
            x += 20;
        }
        struct Chip { qd_id id; std::string name; bool on, masked; };
        std::vector<Chip> chips;
        Json other;
        const Json* info = &m_cm.info;
        const qd_id clip = sequence ? qd_sequence_grade(m_project, m_seq) : m_cm.clip;
        if (sequence != m_cm.sequence) {
            if (!sequence) {  // the clip under the sequence's grade
                m_cm.sequence = false;
                const qd_id under = colourClip();
                m_cm.sequence = true;
                other = readClip(under);
            } else other = readClip(clip);
            info = &other;
        }
        if (info->isObject())
            for (const auto& e : info->at("effects").asArray())
                if (e.at("type").asString() == kMode)
                    chips.push_back({idOf(e.at("id")), e.contains("given") ? e.at("given").asString() : shownText("Adjust"), e.at("enabled").asBool(), e.contains("masks")});
        if (chips.empty() && !sequence) chips.push_back({0, shownText("Adjust 1"), true, false});  // made by the first change
        const float start = x, y = b.y + chipY;
        std::vector<Rect> at;
        float w = 4;
        for (const auto& c : chips) {
            const float cw = std::min(measure(c.name, 12), 110.f) + 32 + (c.masked ? 18 : 0);
            at.push_back({start + w, y + 3, cw, 22});
            w += cw + 3;
        }
        const Rect plus{start + w, y + 3, 22, 22};
        w += 26;
        const Rect box{start, y, std::min(w, room), 28};
        m_c->strokeRoundRect(box, 6, 1, T(C::fieldRing));
        m_c->pushClip(box);
        const std::size_t first = m_nextHits.size();
        for (std::size_t i = 0; i < chips.size(); ++i) {
            const Chip& c = chips[i];
            const Rect r = at[i];
            const std::string id = std::string("cm:chip:") + title + std::to_string(i);
            const bool here = sequence == m_cm.sequence && c.id == m_cm.effect;
            if (here || hot(id)) m_c->fillRoundRect(r, 4, T(here ? C::controlRaised : C::control));
            const Color ink = !c.on ? C::textOff : here ? C::textStrong : C::textMuted;
            icon("cm-contrast", {r.x + 6, r.y + 4, 14, 14}, ink);
            text(c.name, {r.x + 25, r.y + 4, std::min(measure(c.name, 12), 110.f) + 3, 14}, 12, ink);
            if (c.masked) icon("mask", {r.right() - 20, r.y + 4, 14, 14}, ink);
            auto& h = hit(r, id, Cursor::Hand);
            h.tip = c.name;
            h.tipBody = shownText("Double-click to rename; right-click for more");
            const auto choose = [this, sequence, e = c.id] {
                if (m_cm.sequence != sequence) m_cm.sequence = sequence, readColour();
                if (e) m_cm.effect = e;
                m_cm.mask = 0;
                readColour();
            };
            h.down = [choose](const Mouse&) { choose(); };
            h.dbl = [this, choose, name = c.name, e = c.id](const Mouse&) {
                choose();
                if (e) askText("Rename", name, [this, e](const std::string& t) { if (qd_effect_set_name(m_project, m_seq, m_cm.clip, e, t.c_str()) == 1) edited(); });
            };
            h.right = [this, choose, e = c.id, on = c.on](const Mouse& m) {
                choose();
                adjustmentMenu(e, on, m.x, m.y);
            };
        }
        const std::string pid = std::string("cm:add:") + title;
        if (hot(pid)) m_c->fillRoundRect(plus, 4, T(C::control));
        icon("plus", {plus.x + 5, plus.y + 5, 12, 12}, C::textMuted);
        auto& h = hit(plus, pid, Cursor::Hand);
        h.tip = shownText(sequence ? "Add to the sequence's grade" : "Add to the clip's grade");
        h.down = [this, sequence, plus](const Mouse&) {
            if (m_cm.sequence != sequence) m_cm.sequence = sequence, readColour();
            addMenu(plus.x, plus.bottom() + 4);
        };
        clipHits(first, box);
        m_c->popClip();
        x = box.right() + 20;
    };
    row(false, std::max(120.f, (right - left) * 0.62f));
    if (right - x > 110) row(true, right - x);

    // ---- the whole grade, down the right edge
    m_c->fillRect({b.right() - 40, b.y, 1, b.h}, T(C::barBorder));
    bool any = false, lit = false;
    std::vector<qd_id> all;
    for (const auto& e : m_cm.info.at("effects").asArray())
        if (e.at("type").asString() == kMode) all.push_back(idOf(e.at("id"))), any = true, lit = lit || e.at("enabled").asBool();
    const auto each = [this, all](const char* what, int v) {
        beginStep();
        for (const qd_id e : all) qd_clip_effect_edit(m_project, m_seq, m_cm.clip, e, what, v);
        endStep();
        colourChanged();
        edited();
    };
    small("cm:all", lit || !any ? "eye" : "eye-off", b.right() - 32, b.y + 8, "Show the picture without its grade", any, false, [each, lit] { each("enable", lit ? 0 : 1); }, "Nothing is graded here yet.");
    small("cm:all-reset", "reset", b.right() - 32, b.y + 36, "Take the whole grade away", any, false, [each] { each("remove", 0); }, "Nothing is graded here yet.");

    // ---- the controls
    const float top = b.y + (low ? 38.f : 66.f), space = right - left;
    const Rect field{b.x + toolW + 1, top, b.right() - 41 - (b.x + toolW + 1), b.bottom() - top};
    // Ten controls, three columns of small buttons, two gaps: closer together where there is less room, never touching.
    const float sideW = 30, step = std::clamp((space - 3 * sideW - 2 * 26) / 10, 48.f, 76.f), gap = std::max(14.f, std::min(44.f, (space - 3 * sideW - 10 * step) / 2));
    const float full = 3 * sideW + 10 * step + 2 * gap;
    m_cm.scroll = std::clamp(m_cm.scroll, 0.f, std::max(0.f, full - space));
    float gx = full < space ? std::round(left + (space - full) / 2) : left - m_cm.scroll;
    const float disc = low ? 32.f : 40.f, gy = std::round(top + std::max(0.f, (field.h - (disc + 74)) * 0.32f));
    m_c->pushClip(field);
    const std::size_t firstHit = m_nextHits.size();
    hit(field, "cm:field");
    const qd_id fx = m_cm.effect;
    const std::string part = kParts[std::size_t(m_cm.part)];
    const std::vector<double> hues = colourHues();
    m_cm.hue = std::clamp(m_cm.hue, 0, std::max(0, int(hues.size()) - 1));

    // Where the controls stand closest, the words that would touch their neighbours are shorter; the group's title says the rest.
    const auto narrow = [](std::string_view label) -> std::string_view {
        return label == "Temperature" ? "Temp" : label == "Sat Shift" ? "Sat" : label == "Hue Shift" ? "Hue" : label == "Luma Shift" ? "Luma" : label;
    };
    const auto group = [&](const char* title, const char* silent, auto&& knobs, const std::function<std::string(const Knob&)>& keyOf, const std::function<std::string(const Knob&)>& sideOf, bool wand) {
        const float x0 = gx + sideW;
        const bool off = colourValue(std::string(silent) + "Off", 0) > 0.5;
        text(title, {x0 + 6, gy, step * float(knobs.size()) - 6, 14}, 11.5f, C::textMuted);
        const float ky = gy + 22;
        bool used = false;
        for (const Knob& k : knobs) {
            for (const char* p : kParts) used = used || (std::string_view(silent) == "tone" && (colourValue(std::string(p) + k.up, k.rest) != k.rest || (*k.side && colourValue(std::string(p) + k.side, k.sideRest) != k.sideRest)));
            if (std::string_view(silent) != "tone") used = used || colourValue(keyOf(k), k.rest) != k.rest;
        }
        small(std::string("cm:eye:") + silent, off ? "eye-off" : "eye", gx, ky - 4, "Show or hide this group", fx != 0 && (used || off), false, [this, silent, off] { beginStep(); setColour(std::string(silent) + "Off", off ? 0 : 1); endStep(); edited(); }, "Nothing has been changed in this group.");
        small(std::string("cm:back:") + silent, "reset", gx, ky + 20, "Put this group back", used, false, [this, silent = std::string(silent)] {
            beginStep();
            if (silent == "tone") for (const char* p : kParts) for (const Knob& k : kTone) { setColour(std::string(p) + k.up, k.rest); if (*k.side) setColour(std::string(p) + k.side, k.sideRest); }
            if (silent == "shift") for (int i = 1; i <= kHues; ++i) for (const Knob& k : kShift) setColour("hue" + std::to_string(i) + k.up, 0);
            if (silent == "detail") for (const Knob& k : kDetail) setColour(k.up, k.rest), setColour(k.side, k.sideRest);
            endStep();
            edited();
        }, "Nothing has been changed in this group.");
        if (wand) small("cm:auto", "wand", gx, ky + 44, "Open the picture up: levels, white balance and contrast measured from it", !m_cm.sequence, false, [this] { autoColour(); }, "Auto measures a clip's own picture.");
        for (std::size_t i = 0; i < knobs.size(); ++i) {
            const Knob& k = knobs[i];
            const float cx = std::round(x0 + step * (float(i) + 0.5f)), cy = ky + disc / 2;
            const std::string id = std::string("cm:knob:") + k.id, key = keyOf(k), side = sideOf(k), hush = std::string(k.id) + "Off";
            const double v = colourValue(key, k.rest), s = side.empty() ? k.sideRest : colourValue(side, k.sideRest);
            const bool silentNow = off || colourValue(hush, 0) > 0.5, moved = std::fabs(v - k.rest) > 1e-4 || std::fabs(s - k.sideRest) > 1e-4, held = m_cm.knob == k.id, over = held || hot(id) || hot(id + ":eye") || hot(id + ":reset");
            const float r = disc / 2;
            // Colour controls wear the wheel; the others a plain ring. The arc is how far the value is from rest.
            m_c->fillRoundRect({cx - r, cy - r, disc, disc}, r, T(over ? C::controlRaised : C::field));
            const bool wheel = k.scope == Knob::Colours;
            const auto on = [&](double t, float q) { return Canvas::Point{cx + float(std::sin(t)) * q, cy - float(std::cos(t)) * q}; };
            if (wheel)
                for (int a = 0; a < 48; ++a) {
                    const double t0 = (a - 0.05) * 2 * 3.14159265 / 48, t1 = (a + 1.05) * 2 * 3.14159265 / 48;
                    m_c->fillPolygon({on(t0, r), on(t1, r), on(t1, r - 2), on(t0, r - 2)}, faded(hueColour(-a / 48.0 - 0.02), silentNow ? 0.2 : over ? 0.8 : 0.5));
                }
            else m_c->strokeRoundRect({cx - r + 0.75f, cy - r + 0.75f, disc - 1.5f, disc - 1.5f}, r - 0.75f, 1.5f, T(over ? C::textMuted : C::sliderTrack));
            if (k.plane) {
                const float px = float(std::clamp(s / k.sideHigh, -1.0, 1.0)) * (r - 6), py = float(std::clamp(v / k.high, -1.0, 1.0)) * (r - 6);
                if (moved) m_c->fillRoundRect({cx + px - 2.5f, cy - py - 2.5f, 5, 5}, 2.5f, T(silentNow ? C::textOff : C::accent));
            } else if (v != k.rest) {
                const double far = (v > k.rest ? (v - k.rest) / (k.high - k.rest) : (v - k.rest) / (k.rest - k.low)) * 2.6;
                std::vector<Canvas::Point> arc;
                for (int a = 0; a <= 24; ++a) arc.push_back(on(far * a / 24, r - 1));
                m_c->polyline(arc, 2.5f, T(silentNow ? C::textOff : C::accent));
            }
            const float ic = disc * 0.5f;
            if (!k.plane || !moved) icon(k.icon, {cx - ic / 2, cy - ic / 2, ic, ic}, silentNow ? C::textOff : over || moved ? C::textStrong : C::text);
            else icon(k.icon, {cx - ic / 2, cy - ic / 2, ic, ic}, C::textOff);
            // Its name; with the pointer near, its own switch and its reset in the same place.
            const float ly = cy + r + 7;
            if (over && !held && (moved || silentNow)) {
                for (const auto& [what, glyph, dx] : {std::tuple{"eye", silentNow ? "eye-off" : "eye", -21.f}, std::tuple{"reset", "reset", 1.f}}) {
                    const std::string sub = id + ":" + what;
                    const Rect q{cx + dx, ly - 3, 20, 20};
                    if (hot(sub)) m_c->fillRoundRect(q, 4, T(C::control));
                    icon(glyph, {q.x + 3, q.y + 3, 14, 14}, C::textMuted);
                    const bool reset = std::string_view(what) == "reset";
                    auto& h = hit(q, sub, Cursor::Hand);
                    h.tip = shownText(reset ? "Put it back" : "Show or hide what it does");
                    h.down = [this, reset, key, side, hush, k = &k, was = colourValue(hush, 0) > 0.5](const Mouse&) {
                        beginStep();
                        if (reset) { setColour(key, k->rest); if (!side.empty()) setColour(side, k->sideRest); }
                        else setColour(hush, was ? 0 : 1);
                        endStep();
                        edited();
                    };
                }
                hit({cx - step / 2 + 2, cy + r, step - 4, 10}, id);  // between the control and its buttons is still the control
            } else {
                text(step < 60 ? narrow(k.label) : k.label, {cx - step / 2 - 2, ly, step + 4, 14}, step < 60 ? 10.5f : 11.5f, silentNow ? C::textOff : moved || held ? C::textStrong : C::textMuted, moved ? 600 : 400, 1);
            }
            if (std::string_view(k.id) == "temperature") {  // from something in the picture that should be grey
                const Rect q{cx - r - 9, cy - r - 9, 20, 20};
                const bool on2 = m_pick == "cm-white";
                if (on2 || hot("cm:white")) m_c->fillRoundRect(q, 4, T(on2 ? C::accentSoft : C::control));
                icon("dropper", {q.x + 3, q.y + 3, 14, 14}, on2 ? C::accent : C::textMuted);
            }
            auto& h = hit({cx - r - 2, cy - r - 2, disc + 4, disc + 4}, id, Cursor::Hand);
            h.round = r + 2;
            h.tip = shownText(k.label);
            h.tipBody = shownText(k.plane ? "Press, then move towards a colour; press again to keep it" : side.empty() ? "Press, then move up or down; press again to keep it" : "Press, then move: up and down for it, sideways for its second value");
            h.dbl = nullptr;
            h.down = [this, k = &k, key, side, v, s](const Mouse& m) { holdKnob(k->id, key, side, v, s, m); };
            if (std::string_view(k.id) == "temperature") {
                auto& w = hit({cx - r - 9, cy - r - 9, 20, 20}, "cm:white", Cursor::Hand);
                w.tip = shownText("Pick something white or grey");
                w.down = [this](const Mouse&) { pickColour("cm-white"); };
            }
        }
        const float after = ky + disc + 27;
        gx = x0 + step * float(knobs.size()) + gap;
        return std::pair{x0, after};
    };

    // Colour and contrast, and which tones it works on
    {
        const auto [x0, y] = group("Color & Contrast", "tone", kTone, [&](const Knob& k) { return part + k.up; }, [&](const Knob& k) { return *k.side ? part + k.side : std::string(); }, true);
        static const std::array<std::pair<const char*, const char*>, 4> tones{{{"cm-whole", "The whole picture"}, {"cm-shadows", "Shadows only"}, {"cm-highlights", "Highlights only"}, {"cm-range", "A range of brightness of your own"}}};
        const float mid = x0 + step * 2.5f - 4 * 15;
        for (int i = 0; i < 4; ++i) {
            const Rect r{mid + float(i) * 30 + 2, y, 26, 24};
            const std::string id = "cm:tones:" + std::to_string(i);
            const bool here = m_cm.part == i;
            bool used = false;
            for (const Knob& k : kTone) used = used || colourValue(std::string(kParts[std::size_t(i)]) + k.up, k.rest) != k.rest;
            if (hot(id)) m_c->fillRoundRect(r, 4, T(C::control));
            icon(tones[std::size_t(i)].first, {r.x + 5, r.y + 3, 16, 16}, here ? C::textStrong : C::textMuted);
            if (here) m_c->fillRect({r.x + 5, r.bottom() - 2, 16, 2}, T(C::text));
            if (used && i > 0) m_c->fillRoundRect({r.right() - 6, r.y + 2, 4, 4}, 2, T(C::accent));
            auto& h = hit(r, id, Cursor::Hand);
            h.tip = shownText(tones[std::size_t(i)].second);
            h.down = [this, i](const Mouse&) { m_cm.part = i; };
        }
        if (m_cm.part == 3 && y + 48 < field.bottom()) {
            const float ty = y + 38;
            const double lo = colourValue("rangeLow", 0.35), hi = colourValue("rangeHigh", 0.65);
            valueCell("cm:range:lo", mid + 14, ty, std::round(lo * 100), "%", 0, hi * 100, 0.3, true, [this](double v) { setColour("rangeLow", v / 100); });
            text("to", {mid + 50, ty - 7, 24, 14}, 12, C::textMuted, 400, 1);
            valueCell("cm:range:hi", mid + 80, ty, std::round(hi * 100), "%", lo * 100, 100, 0.3, true, [this](double v) { setColour("rangeHigh", v / 100); });
        }
    }
    // Colours of the picture, each shifted on its own
    {
        const std::string slot = "hue" + std::to_string(m_cm.hue + 1);
        const auto [x0, y] = group("Color Shift", "shift", kShift, [&](const Knob& k) { return slot + k.up; }, [](const Knob&) { return std::string(); }, false);
        const float wide = 3 * step, one = std::min(20.f, (wide - 40) / float(std::max<std::size_t>(hues.size(), 1)));
        float hx = std::round(x0 + (wide - one * float(hues.size()) - 44) / 2);
        for (std::size_t i = 0; i < hues.size(); ++i, hx += one) {
            const std::string id = "cm:hue:" + std::to_string(i), n = "hue" + std::to_string(i + 1);
            const bool here = int(i) == m_cm.hue, used = colourValue(n + "Sat", 0) != 0 || colourValue(n + "Turn", 0) != 0 || colourValue(n + "Luma", 0) != 0;
            m_c->fillRoundRect({hx + one / 2 - 5, y + 6, 10, 10}, 5, hueColour(hues[i] / 360));
            if (used) m_c->strokeRoundRect({hx + one / 2 - 7, y + 4, 14, 14}, 7, 1, T(C::text));
            if (here) m_c->fillRect({hx + one / 2 - 5, y + 22, 10, 2}, T(C::text));
            auto& h = hit({hx, y, one, 24}, id, Cursor::Hand);
            h.tip = shownText("A colour of the picture");
            h.tipBody = shownText("Right-click takes it out");
            h.down = [this, i](const Mouse&) { m_cm.hue = int(i); };
            h.right = [this, i, hues](const Mouse&) { removeHue(i, hues); };
        }
        small("cm:hue-pick", "dropper", hx, y, "Pick the colour to shift in the picture", true, m_pick == "cm-hue", [this] { pickColour("cm-hue"); });
        small("cm:hue-add", "plus", hx + 22, y, "Add a colour", hues.size() < std::size_t(kHues), false, [this, hues] {
            // in the middle of the widest stretch without one
            std::vector<double> h = hues;
            std::sort(h.begin(), h.end());
            double at = 0, wide2 = h.empty() ? 0 : -1;
            for (std::size_t i = 0; i < h.size(); ++i) {
                const double next = i + 1 < h.size() ? h[i + 1] : h[0] + 360;
                if (next - h[i] > wide2) wide2 = next - h[i], at = std::fmod(h[i] + wide2 / 2, 360.0);
            }
            addHue(at);
        }, "Eight colours are the most one adjustment shifts.");
    }
    // Texture and sharpness, with the size each works at
    {
        const auto [x0, y] = group("Detail", "detail", kDetail, [](const Knob& k) { return std::string(k.up); }, [](const Knob& k) { return std::string(k.side); }, false);
        for (std::size_t i = 0; i < 2; ++i) {
            const Knob& k = kDetail[i];
            const double s = colourValue(k.side, k.sideRest);
            char n[24];
            std::snprintf(n, sizeof n, "%.1f", s);
            valueCell(std::string("cm:size:") + k.id, x0 + step * (float(i) + 0.5f) - (measure(n, 12) + 18) / 2, y + 11, s, "px", k.sideLow, k.sideHigh, k.sidePerPx * 2, true, [this, key = k.side](double v) { setColour(key, v); });
        }
    }
    clipHits(firstHit, field);
    m_c->popClip();
    if (full > space)
        for (std::size_t i = firstHit; i < m_nextHits.size(); ++i)
            if (!m_nextHits[i].wheel) m_nextHits[i].wheel = [this](float notches, unsigned) { m_cm.scroll = std::max(0.f, m_cm.scroll - notches * 60); };
}

// A control in hand. Held down it follows until it is let go; pressed and let go in one place it stays in hand, and the
// next press puts it down. Escape gives back what was there.
void Editor::holdKnob(const char* id, const std::string& key, const std::string& side, double v, double s, const Mouse& m) {
    const auto find = [&]() -> const Knob* {
        for (const auto& k : kTone) if (std::string_view(k.id) == id) return &k;
        for (const auto& k : kShift) if (std::string_view(k.id) == id) return &k;
        for (const auto& k : kDetail) if (std::string_view(k.id) == id) return &k;
        return nullptr;
    };
    const Knob* k = find();
    if (!k) return;
    if (colourHues().size() && key.rfind("hue", 0) == 0 && colourValue("hue1", -1) < 0) keepHues(colourHues());  // the colours offered become this adjustment's
    m_cm.knob = id;
    m_cm.knobKey = key;
    m_cm.knobSide = side;
    m_cm.hudKey.clear();
    startDrag([this, k, key, side, v, s, last = Mouse(m), dx = 0.0, dy = 0.0, sideways = false](const Mouse& mm) mutable {
        const double fine = mm.mods & ModCtrl ? 0.1 : mm.mods & ModShift ? 3 : 1;
        dx += double(mm.x - last.x) * fine, dy += double(last.y - mm.y) * fine;
        last = mm;
        // Sideways counts once it is meant: a hand that goes up never goes quite straight.
        if (!k->plane && !sideways) {
            if (std::fabs(dx) > 16 && std::fabs(dx) > 1.4 * std::fabs(dy)) sideways = true, dx = 0;
        }
        if (dy != 0 || k->plane) setColour(key, std::clamp(v + dy * k->perPx, k->low, k->high));
        if (!side.empty() && (k->plane || sideways)) setColour(side, std::clamp(s + dx * k->sidePerPx, k->sideLow, k->sideHigh));
    }, [this](const Mouse&) {
        m_cm.knob.clear();
        edited();
    }, Cursor::Move);
    m_drag->stays = true;
    m_drag->x0 = m.x, m_drag->y0 = m.y;
    m_drag->cancel = [this, key, side, v, s] {
        setColour(key, v);
        if (!side.empty()) setColour(side, s);
    };
}

void Editor::addHue(double hue) {
    std::vector<double> h = colourHues();
    if (h.size() >= std::size_t(kHues)) h.pop_back();
    beginStep();
    if (colourValue("hue1", -1) < 0) keepHues(h);
    h.push_back(hue);
    setColour("hue" + std::to_string(h.size()), hue);
    endStep();
    m_cm.hue = int(h.size()) - 1;
    edited();
}
void Editor::removeHue(std::size_t i, const std::vector<double>& hues) {
    if (hues.size() < 2) return;
    beginStep();
    if (colourValue("hue1", -1) < 0) keepHues(hues);
    for (std::size_t n = i; n < hues.size(); ++n) {  // the ones after it move up, with what was done to them
        const std::string to = "hue" + std::to_string(n + 1), from = "hue" + std::to_string(n + 2);
        const bool last = n + 1 == hues.size();
        setColour(to, last ? -1 : hues[n + 1]);
        for (const Knob& k : kShift) setColour(to + k.up, last ? 0 : colourValue(from + k.up, 0));
    }
    endStep();
    m_cm.hue = std::max(0, m_cm.hue - (int(i) <= m_cm.hue ? 1 : 0));
    edited();
}

void Editor::autoColour() {
    qd_tone t{};
    if (qd_clip_auto_tone(m_project, m_seq, m_cm.clip, m_position, &t) != 1) return say(std::string(qd_last_error()));
    beginStep();
    for (const auto& [k, v] : {std::pair{"temperature", t.temperature / 2}, std::pair{"tint", t.tint / 2}, std::pair{"exposure", t.exposure / 2}, std::pair{"contrast", 1 + t.contrast / 200}, std::pair{"black", t.blacks / 500},
                               std::pair{"saturation", 1 + (t.saturation - 100) / 200}, std::pair{"hi.exposure", t.highlights / 250}, std::pair{"sh.exposure", t.shadows / 150}})
        setColour(k, v);
    endStep();
    edited();
}

// ---------------------------------------------------------------- menus
void Editor::addMenu(float x, float y) {
    std::vector<MenuItem> items(3);
    items[0].label = m_cm.sequence ? "Add Sequence Adjustment" : "Add Clip Adjustment";
    items[1].label = m_cm.sequence ? "Add Sequence Style" : "Add Clip Style";
    items[2].label = "Paste Adjustment";
    items[2].enabled = !m_cm.copied.empty();
    for (const Look& l : kLooks) {
        MenuItem it;
        it.label = l.name;
        items[1].items.push_back(std::move(it));
    }
    const Json& own = m_prefs.contains("Color Styles") ? m_prefs.at("Color Styles") : Json();
    if (own.isObject() && !own.asObject().empty()) {
        MenuItem line;
        line.separator = true;
        items[1].items.push_back(line);
        for (const auto& [name, kept] : own.asObject()) {
            MenuItem it;
            it.label = name;
            it.command = "own:" + name;
            items[1].items.push_back(std::move(it));
        }
    }
    const std::string got = menu(items, x, y);
    if (got.empty()) return;
    beginStep();
    if (got == items[0].label) addAdjustment();
    else if (got == items[2].label) pasteAdjustment(m_cm.copied);
    else if (got.rfind("own:", 0) == 0) pasteAdjustment(own.at(got.substr(4)).asString());
    else
        for (const Look& l : kLooks)
            if (got == l.name) {
                addAdjustment(shownText(l.name).c_str());
                for (const auto& [k, v] : l.values) if (k) setColour(k, v);
            }
    endStep();
    colourChanged();
    edited();
}

void Editor::pasteAdjustment(const std::string& kept, int at) {
    if (const qd_id e = qd_effect_paste(m_project, m_seq, m_cm.clip, kept.c_str(), at)) m_cm.effect = e, m_cm.mask = 0;
    else say(std::string(qd_last_error()));
    readColour();
}

void Editor::adjustmentMenu(qd_id effect, bool on, float x, float y) {
    static constexpr const char* rows[] = {"Copy", "Cut", "Paste", "", "Rename…", "Duplicate", "Delete", "", "Reset", "Turn Off", "", "Move Earlier", "Move Later", "", "Save as Style…"};
    int place = -1, count = 0, n = 0;
    std::vector<int> slots;
    for (const auto& e : m_cm.info.at("effects").asArray()) {
        if (e.at("type").asString() == kMode) {
            if (idOf(e.at("id")) == effect) place = count;
            slots.push_back(n);
            ++count;
        }
        ++n;
    }
    std::vector<MenuItem> items;
    for (const char* r : rows) {
        MenuItem it;
        it.label = std::string_view(r) == "Turn Off" && !on ? "Turn On" : r;
        it.separator = !*r;
        it.command = r;
        const std::string_view s = r;
        it.enabled = s == "Paste" ? !m_cm.copied.empty() : effect && (s != "Move Earlier" || place > 0) && (s != "Move Later" || place + 1 < count);
        items.push_back(std::move(it));
    }
    std::string got = menu(items, x, y);
    if (got == "Turn On") got = "Turn Off";
    if (got.empty()) return;
    const auto edit = [&](const char* what, int v) { qd_clip_effect_edit(m_project, m_seq, m_cm.clip, effect, what, v); };
    const std::string kept = effect ? qd_effect_copy(m_project, m_seq, m_cm.clip, effect) : "";
    if (got == "Rename…") {
        const Json* e = colourEffect();
        askText("Rename", e && e->contains("given") ? e->at("given").asString() : "", [this, effect](const std::string& t) { if (qd_effect_set_name(m_project, m_seq, m_cm.clip, effect, t.c_str()) == 1) edited(); });
        return;
    }
    if (got == "Save as Style…") {
        askText("Save as Style", "", [this, kept](const std::string& t) {
            if (t.empty()) return;
            if (!m_prefs.contains("Color Styles")) m_prefs["Color Styles"] = Json::object();
            m_prefs["Color Styles"][t] = kept;
            savePrefs();
        });
        return;
    }
    beginStep();
    if (got == "Copy") m_cm.copied = kept;
    else if (got == "Cut") m_cm.copied = kept, edit("remove", 0);
    else if (got == "Paste") pasteAdjustment(m_cm.copied);
    else if (got == "Duplicate") {
        pasteAdjustment(kept, place >= 0 ? slots[std::size_t(place)] + 1 : -1);
        const Json* e = colourEffect();
        if (e && e->contains("given")) qd_effect_set_name(m_project, m_seq, m_cm.clip, m_cm.effect, (e->at("given").asString() + " " + shownText("copy")).c_str());
    } else if (got == "Delete") edit("remove", 0);
    else if (got == "Reset") edit("reset", 0);
    else if (got == "Turn Off") edit("enable", on ? 0 : 1);
    else if (got == "Move Earlier") edit("move", slots[std::size_t(place - 1)]);
    else if (got == "Move Later") edit("move", slots[std::size_t(place + 1)]);
    endStep();
    colourChanged();
    edited();
}

// ---------------------------------------------------------------- the scope beside the picture
void Editor::paintColourHud() {
    if (m_cm.knob.empty() || m_pictureSeen.w < 160 || m_pictureSeen.h < 120) return;
    const Knob* k = nullptr;
    for (const auto& n : kTone) if (m_cm.knob == n.id) k = &n;
    for (const auto& n : kShift) if (m_cm.knob == n.id) k = &n;
    for (const auto& n : kDetail) if (m_cm.knob == n.id) k = &n;
    if (!k) return;
    const double v = colourValue(m_cm.knobKey, k->rest), s = m_cm.knobSide.empty() ? 0 : colourValue(m_cm.knobSide, k->sideRest);
    char up[32], across[32] = "";
    std::snprintf(up, sizeof up, k->perPx < 0.05 ? "%.2f" : "%.0f", v);
    if (!m_cm.knobSide.empty()) std::snprintf(across, sizeof across, k->sidePerPx < 0.02 ? "%.2f" : "%.1f", s);
    const Rect& pic = m_pictureSeen;
    if (k->scope == Knob::None) {  // the picture is the thing to look at: only the number, in its corner
        const std::string line = std::string(up) + (across[0] ? "   " + std::string(across) + " px" : "");
        const float w = measure(line, 13, 600) + 46;
        const Rect r{pic.right() - w - 12, pic.y + 12, w, 28};
        m_c->fillRoundRect(r, 6, rgba(0x101010D8));
        icon(k->icon, {r.x + 9, r.y + 6, 16, 16}, C::accent);
        text(line, {r.x + 32, r.y + 6, w - 34, 16}, 13, rgb(0xF2F2F2), 600);
        return;
    }
    const bool disc = k->scope == Knob::Colours;
    const float h = std::round(std::clamp(pic.h * 0.42f, 124.f, 230.f)), w = disc ? h : std::round(std::min(h * 1.6f, pic.w * 0.5f));
    const Rect r{pic.x + 10, pic.bottom() - h - 10, w, h};
    m_c->fillRoundRect(r, 6, rgba(0x000000E6));
    m_c->strokeRoundRect(r, 6, 1, rgba(0xFFFFFF26));
    const float mark = disc ? 22.f : 10.f;
    const Rect in{r.x + mark, r.y + (disc ? mark : 26.f), r.w - 2 * mark, r.h - (disc ? 2 * mark : 36.f)};
    const int sw = std::max(32, int(in.w)), sh = std::max(32, int(in.h));
    const std::string key = std::string(disc ? "d" : "l") + std::to_string(sw) + "x" + std::to_string(sh) + "@" + std::to_string(m_frameIndex);
    if (m_cm.hudKey != key || m_cm.hudStamp != m_pictureStamp) {
        m_cm.hudKey = key, m_cm.hudStamp = m_pictureStamp;
        m_cm.hud.assign(std::size_t(sw) * std::size_t(sh) * 4, 0);
        if (qd_render_scope(m_project, m_seq, m_position, disc ? "trace:vector-yuv" : "trace:rgb", sw, sh, m_cm.hud.data(), sw * 4) != 1) m_cm.hud.clear();
    }
    const Color ink = rgb(0xF0F0F0), line = rgba(0xFFFFFF40);
    if (disc) {
        const float cx = in.x + in.w / 2, cy = in.y + in.h / 2, q = in.w / 2;
        for (int a = 0; a < 90; ++a) {  // where each colour lies on the scope: red up to the left, blue to the right
            const double t0 = (a - 0.05) * 4 * 3.14159265 / 180, t1 = (a + 1.05) * 4 * 3.14159265 / 180;
            const auto on = [&](double t, float d) { return Canvas::Point{cx + float(std::cos(t)) * d, cy - float(std::sin(t)) * d}; };
            const double cb = std::cos(t0) * 0.35, cr = std::sin(t0) * 0.35;
            const auto one = [](double c) { return std::uint32_t(std::lround(255 * std::clamp(0.55 + c, 0.0, 1.0))); };
            const Color c{one(1.5748 * cr) << 24 | one(-0.1873 * cb - 0.4681 * cr) << 16 | one(1.8556 * cb) << 8 | 0xFF};
            m_c->fillPolygon({on(t0, q + 4), on(t1, q + 4), on(t1, q + 1), on(t0, q + 1)}, c);
        }
        if (!m_cm.hud.empty()) m_c->drawImage(m_cm.hud.data(), sw, sh, sw * 4, in);
        m_c->fillRect({cx - q, cy, 2 * q, 1}, line);
        m_c->fillRect({cx, cy - q, 1, 2 * q}, line);
        if (k->plane) {
            const float px = cx + float(s / k->sideHigh) * q, py = cy - float(v / k->high) * q;
            m_c->polyline({{cx, cy}, {px, py}}, 1.5f, T(C::accent));
            m_c->strokeRoundRect({px - 5, py - 5, 10, 10}, 5, 2, T(C::accent));
        } else if (std::string_view(k->id) == "saturation") {
            const float d = float(std::clamp(v / 3, 0.02, 1.0)) * q;
            m_c->strokeRoundRect({cx - d, cy - d, 2 * d, 2 * d}, d, 1.5f, T(C::accent));
        }
    } else {
        if (!m_cm.hud.empty()) m_c->drawImage(m_cm.hud.data(), sw, sh, sw * 4, in);
        for (const float t : {0.f, 1.f}) m_c->fillRect({in.x, std::round(in.y + in.h * t), in.w, 1}, line);
        if (std::string_view(k->id) == "contrast") {  // the level it turns about
            const float py = std::round(in.y + in.h * float(1 - std::clamp(0.4613561 + s, 0.05, 0.95)));
            m_c->fillRect({in.x, py, in.w, 1}, T(C::accent));
        }
    }
    text(up, {r.x + 10, r.y + 7, 60, 14}, 12, ink, 600);
    if (across[0]) text(across, {r.right() - 70, r.y + 7, 60, 14}, 12, faded(ink, 0.75), 400, 2);
}

// ---------------------------------------------------------------- the clips beside the picture
void Editor::paintClipGrid(const Rect& b) {
    std::vector<const ClipView*> clips;
    for (const auto& c : m_clips)
        if (c.track < m_tracks.size() && m_tracks[c.track].video && c.kind != "adjustment") clips.push_back(&c);
    std::sort(clips.begin(), clips.end(), [](const ClipView* p, const ClipView* q) { return p->start != q->start ? p->start < q->start : p->track > q->track; });
    if (clips.empty()) {
        text("The clips of the sequence appear here", {b.x, b.y + b.h / 2 - 8, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    const float foot = 34, side = S::stripInset;
    const Rect body{b.x, b.y, b.w, std::max(0.f, b.h - foot)};
    const double size = std::clamp(m_prefs.contains(prefKey("Clip Grid", "Size")) ? m_prefs.at(prefKey("Clip Grid", "Size")).asNumber() : 0.35, 0.0, 1.0);
    const float want = 92 + float(size) * 200, gap = 10;
    const int cols = std::max(1, int((body.w - 2 * side + gap) / (want + gap)));
    const float cw = std::floor((body.w - 2 * side - gap * float(cols - 1)) / float(cols)), ph = std::round(cw * 9 / 16), ch = ph + 24;
    const int rows = (int(clips.size()) + cols - 1) / cols;
    const float all = float(rows) * (ch + gap) + 2 * side - gap;
    m_cm.gridScroll = std::clamp(m_cm.gridScroll, 0.f, std::max(0.f, all - body.h));
    m_c->pushClip(body);
    const std::size_t first = m_nextHits.size();
    hit(body, "grid:body");
    bool one = false;  // a picture is graded for the grid once a paint, so that a long sequence does not hold the window
    for (std::size_t i = 0; i < clips.size(); ++i) {
        const ClipView& c = *clips[i];
        const Rect r{body.x + side + float(int(i) % cols) * (cw + gap), body.y + side + float(int(i) / cols) * (ch + gap) - m_cm.gridScroll, cw, ph};
        if (r.y > body.bottom() || r.bottom() + 24 < body.y) continue;
        const std::string id = "grid:" + std::to_string(c.id);
        const bool here = c.id == m_cm.clip;
        m_c->fillRoundRect(r, 4, T(C::black));
        if (const GridPicture* g = gridPicture(c, int(std::lround(ph)), one); g && !g->px.empty()) {
            const float s = std::min(r.w / float(g->w), r.h / float(g->h));
            m_c->drawImage(g->px.data(), g->w, g->h, g->w * 4, {r.x + (r.w - float(g->w) * s) / 2, r.y + (r.h - float(g->h) * s) / 2, float(g->w) * s, float(g->h) * s});
        }
        if (c.fx) {
            m_c->fillRoundRect({r.right() - 22, r.y + 5, 17, 17}, 4, rgba(0x000000A0));
            icon("cm-contrast", {r.right() - 20, r.y + 7, 13, 13}, rgb(0xF0F0F0));
        }
        m_c->strokeRoundRect({r.x - 1, r.y - 1, r.w + 2, r.h + 2}, 5, here ? 2.f : 1.f, T(here ? C::accent : hot(id) ? C::textMuted : C::fieldRing));
        ownText(c.name, {r.x, r.bottom() + 5, r.w, 14}, 11, here ? C::textStrong : C::textMuted);
        auto& h = hit({r.x, r.y, r.w, ch}, id, Cursor::Hand);
        h.tip = c.name;
        h.down = [this, clip = c.id, start = c.start, end = c.start + c.duration](const Mouse&) {
            m_selected = {clip};
            m_cm.sequence = false;
            if (m_position < start || m_position >= end) seek(start);
            refresh();
            reloadClip();
        };
    }
    clipHits(first, body);
    m_c->popClip();
    for (std::size_t i = first; i < m_nextHits.size(); ++i) m_nextHits[i].wheel = [this](float notches, unsigned) { m_cm.gridScroll = std::max(0.f, m_cm.gridScroll - notches * 60); };
    // The size of the pictures
    m_c->fillRect({b.x, body.bottom(), b.w, 1}, T(C::barBorder));
    text(std::to_string(clips.size()) + " " + shownText(clips.size() == 1 ? "clip" : "clips"), {b.x + side, body.bottom() + 10, 100, 14}, 11.5f, C::textMuted);
    const float x1 = b.right() - side - 6, x0 = std::max(b.x + side + 90, x1 - 110), cy = body.bottom() + 17, kx = x0 + float(size) * (x1 - x0);
    m_c->fillRect({x0, cy - 1, x1 - x0, 2}, T(C::sliderTrack));
    m_c->fillRoundRect({kx - 5, cy - 5, 10, 10}, 5, T(hot("grid:size") ? C::textStrong : C::text));
    hit({x0 - 8, cy - 11, x1 - x0 + 16, 22}, "grid:size", Cursor::Hand).down = [this, x0, x1](const Mouse& m) {
        const auto set = [this, x0, x1](const Mouse& mm) { m_prefs[prefKey("Clip Grid", "Size")] = std::clamp(double(mm.x - x0) / double(x1 - x0), 0.0, 1.0); };
        set(m);
        startDrag(set, [this](const Mouse&) { savePrefs(); }, Cursor::Hand);
    };
}

// The clip's middle, as its grade shows it: the file's own small picture through the clip's effects.
const Editor::GridPicture* Editor::gridPicture(const ClipView& c, int high, bool& one) {
    GridPicture& g = m_cm.pictures[c.id];
    high = std::clamp((high + 15) / 16 * 16, 48, 240);
    if (g.high == high && g.edit == m_editStamp && g.file == c.media) return &g;
    if (one || (m_drag && !g.px.empty())) return &g;
    if (!m_stills) m_stills.reset(qd_stills_new(96));
    if (!m_stills || c.media.empty()) return &g;
    const double in = c.duration / 2, at = c.sourceIn + in * std::fabs(c.speed);
    const std::uint8_t* px = nullptr;
    int w = 0, h = 0;
    if (qd_stills_get(m_stills.get(), c.media.c_str(), at, 0.5, high, &px, &w, &h) < 1 || !px) return &g;
    g.px.assign(px, px + std::size_t(w) * std::size_t(h) * 4);
    g.w = w, g.h = h, g.high = high, g.edit = m_editStamp, g.file = c.media;
    if (c.fx) one = true, qd_clip_effects_on(m_project, m_seq, c.id, c.start + in, g.px.data(), w, h);
    return &g;
}

}  // namespace fd
