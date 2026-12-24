// The colour panel: the selected clip's grade in the order it is applied - basic correction, creative, curves, wheels,
// one colour of the picture, vignette. Each part is an effect of its own on the clip with a switch in its header, and
// the parts fold; with Solo Mode one is open at a time. What does not fit scrolls.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>

#include "Editor.h"
#include "Style.h"
#include "../../shared/Curve.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }
constexpr const char* kBasic = "fx.color.lumetri_basic";
constexpr const char* kCurves = "fx.color.lumetri_curves";
constexpr const char* kWheels = "fx.color.color_balance";
constexpr const char* kKey = "fx.color.hsl_secondary";
constexpr const char* kVignette = "filter.vignette";

struct P { double x, y; };
std::vector<P> parse(const std::string& s) {
    std::vector<P> out;
    const char* at = s.c_str();
    while (*at) {
        char* end = nullptr;
        P p{std::strtod(at, &end), 0};
        if (end == at || *end != ',') return {};
        at = end + 1;
        p.y = std::strtod(at, &end);
        if (end == at) return {};
        out.push_back(p);
        at = *end == ';' ? end + 1 : end;
        if (*end && *end != ';') return {};
    }
    return out;
}
std::string format(const std::vector<P>& points) {
    std::string out;
    for (const P& p : points) {
        char one[48];
        std::snprintf(one, sizeof one, "%s%.4f,%.4f", out.empty() ? "" : ";", p.x, p.y);
        for (char* c = one; *c; ++c)  // a comma for the decimals in some languages would end the number
            if (*c == ',' && c > one && c[1] && std::count(one, c, ',') + std::count(c + 1, one + std::char_traits<char>::length(one), ',') > 1) *c = '.';
        out += one;
    }
    return out;
}
Color hueColour(double turn, double sat = 1, double value = 1) {
    turn -= std::floor(turn);
    const auto part = [&](double n) {
        const double k = std::fmod(n + turn * 6, 6.0);
        return std::uint32_t(std::lround(255 * (value - value * sat * std::max(0.0, std::min({k, 4 - k, 1.0})))));
    };
    return Color{part(5) << 24 | part(3) << 16 | part(1) << 8 | 0xFF};
}
}  // namespace

// A colour wheel with its balance at dx, dy (-1..1, up is positive): the panel's, and the first-run screen's.
void Editor::drawColourWheel(const Rect& w, double dx, double dy, const std::function<Color(Color)>& tone) {
    const float r = w.w / 2, cx = w.x + r, cy = w.y + r, ring = std::min(9.f, r * 0.2f), reach = r - ring - 3;
    for (int a = 0; a < 72; ++a) {  // the ring: red to the right, going round the way the hues do
        const double t0 = a * 5 * 3.14159265 / 180, t1 = (a + 1.15) * 5 * 3.14159265 / 180;
        const auto at = [&](double t, float q) { return Canvas::Point{cx + float(std::cos(t)) * q, cy - float(std::sin(t)) * q}; };
        const Color hue = hueColour(a / 72.0, 0.85, 0.92), faint = tone(rgb(0xFFFFFF));
        m_c->fillPolygon({at(t0, r), at(t1, r), at(t1, r - ring), at(t0, r - ring)}, Color{(hue.rgba & 0xFFFFFF00u) | faint.a()});
    }
    m_c->fillRoundRect({cx - r + ring + 1, cy - r + ring + 1, 2 * (r - ring - 1), 2 * (r - ring - 1)}, r - ring - 1, tone(C::field));
    m_c->fillRect({cx - 4, cy, 9, 1}, tone(C::sliderTrack));
    m_c->fillRect({cx, cy - 4, 1, 9}, tone(C::sliderTrack));
    m_c->strokeRoundRect({cx + float(dx) * reach - 4.5f, cy - float(dy) * reach - 4.5f, 9, 9}, 4.5f, 2, tone(C::textStrong));
}

std::string Editor::effectText(const std::string& type, const std::string& key) const {
    if (m_clipInfo.isObject())
        for (const auto& fx : m_clipInfo.at("effects").asArray())
            if (fx.at("type").asString() == type)
                for (const auto& p : fx.at("params").asArray())
                    if (p.at("key").asString() == key && p.at("value").isString()) return p.at("value").asString();
    return {};
}

void Editor::setEffectNumber(const std::string& type, const std::string& key, double v) {
    if (const qd_id e = clipEffect(type, true)) qd_effect_set(m_project, m_seq, idOf(m_clipInfo.at("id")), e, key.c_str(), &v, 1, -1);
    reloadClip();
}

// The clip's own colour under the pointer on the Program monitor goes to whoever asked for it.
void Editor::pickColour(const std::string& what) {
    m_pick = m_pick == what ? std::string() : what;
    if (!m_pick.empty()) say(shownText(what == "wb" || what == "cm-white" ? "Click something in the picture that should be white or grey" : "Click the colour in the picture"));
    m_host.invalidate();
}

void Editor::colourPicked(float x, float y) {
    const Rect& r = m_picture;
    if (m_pick.empty() || m_frame.empty() || m_frameW < 1 || m_frameH < 1 || r.w < 1) return;
    const int cx = std::clamp(int((x - r.x) / r.w * float(m_frameW)), 0, m_frameW - 1), cy = std::clamp(int((y - r.y) / r.h * float(m_frameH)), 0, m_frameH - 1);
    std::array<double, 3> sum{};
    double n = 0;
    for (int py = std::max(0, cy - 2); py <= std::min(m_frameH - 1, cy + 2); ++py)
        for (int px = std::max(0, cx - 2); px <= std::min(m_frameW - 1, cx + 2); ++px, ++n)
            for (int c = 0; c < 3; ++c) {
                const double v = m_frame[(std::size_t(py) * std::size_t(m_frameW) + std::size_t(px)) * 4 + std::size_t(c)] / 255.0;
                sum[std::size_t(c)] += v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
            }
    for (double& c : sum) c /= n;
    const std::string what = m_pick;
    m_pick.clear();
    if (what.rfind("cm-", 0) == 0) return pickedForMask(what, x, y);
    if (what.rfind("ec-colour:", 0) == 0) {
        std::array<double, 3> c{};
        double px = 0, py = 0;
        if (!m_colourTaker.take || !clipPoint(x, y, px, py)) return;
        if (qd_effect_input_color(m_project, m_seq, m_colourTaker.clip, m_colourTaker.effect, m_position, px, py, &c[0], &c[1], &c[2]) != 1) return say(std::string(qd_last_error()));
        return m_colourTaker.take(c);
    }
    beginStep();
    if (what == "wb") {
        double t = 0, i = 0;
        qd_white_balance_for(sum[0], sum[1], sum[2], &t, &i);
        setEffectNumber(kBasic, "temperature", std::clamp(effectParam(kBasic, "temperature", 0) + t, -100.0, 100.0));
        setEffectNumber(kBasic, "tint", std::clamp(effectParam(kBasic, "tint", 0) + i, -100.0, 100.0));
    } else {
        const auto code = [](double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; };
        const double red = code(sum[0]), green = code(sum[1]), blue = code(sum[2]);
        const double hi = std::max({red, green, blue}), lo = std::min({red, green, blue}), d = hi - lo, luma = 0.2126 * red + 0.7152 * green + 0.0722 * blue;
        double h = d < 1e-6 ? 0 : hi == red ? (green - blue) / d : hi == green ? 2 + (blue - red) / d : 4 + (red - green) / d;
        if (h < 0) h += 6;
        const double sat = hi > 0 ? d / hi * 100 : 0;
        for (const auto& [key, v] : {std::pair{"hue", h * 60}, std::pair{"hueRange", d < 0.02 ? 180.0 : 14.0}, std::pair{"hueSoft", 10.0}, std::pair{"satLow", std::max(0.0, sat - 25)},
                                     std::pair{"satHigh", std::min(100.0, sat + 25)}, std::pair{"lumaLow", std::max(0.0, luma * 100 - 25)}, std::pair{"lumaHigh", std::min(100.0, luma * 100 + 25)}})
            setEffectNumber(kKey, key, v);
    }
    endStep();
    edited();
}

void Editor::paintLumetri(const Rect& b) {
    if (!m_clipInfo.isObject()) {
        text("Select a clip to grade it", {b.x, b.y + 80, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    const qd_id clip = idOf(m_clipInfo.at("id"));
    const float left = b.x + S::stripInset;

    // What is graded, and the grade as a whole: its switch and its reset.
    const std::string name = m_clipInfo.at("name").asString();
    const Rect head{b.x, b.y, b.w, 74};
    const float nameW = std::min(measure(name, 12) + 36, b.w - 2 * S::stripInset);
    const Rect chip{left, b.y + 8, nameW, S::control};
    m_c->fillRoundRect(chip, 4, T(C::control));
    icon("film", {chip.x + 7, chip.y + 5, 14, 14}, C::textMuted);
    text(name, {chip.x + 27, chip.y + 5, chip.w - 33, 14}, 12, C::textStrong);
    const std::array<const char*, 5> parts{kBasic, kCurves, kWheels, kKey, kVignette};
    bool any = false, on = false;
    for (const auto& fx : m_clipInfo.at("effects").asArray())
        if (std::find_if(parts.begin(), parts.end(), [&](const char* t) { return fx.at("type").asString() == t; }) != parts.end()) any = true, on = on || fx.at("enabled").asBool();
    text("Draft Color", {left, b.y + 45, b.w - 90, 14}, 12, C::textMuted);
    const auto each = [this, clip, parts](const char* what, int v) {
        beginStep();
        std::vector<qd_id> ids;
        for (const auto& fx : m_clipInfo.at("effects").asArray())
            for (const char* t : parts)
                if (fx.at("type").asString() == t) ids.push_back(idOf(fx.at("id")));
        for (const qd_id id : ids) qd_clip_effect_edit(m_project, m_seq, clip, id, what, v);
        endStep();
        reloadClip();
        edited();
    };
    const auto tool = [&](const char* id, const char* glyph, float x, const char* tip, bool can, std::function<void()> act) {
        const Rect r{x, b.y + 40, S::control, S::control};
        if (can && hot(id)) m_c->fillRoundRect(r, 4, T(C::control));
        icon(glyph, {r.x + 4, r.y + 4, 16, 16}, can ? C::textMuted : C::textOff);
        auto& h = hit(r, id, can ? Cursor::Hand : Cursor::Arrow);
        h.tip = tip;
        if (can) h.down = [act = std::move(act)](const Mouse&) { act(); };
        else h.tipWhy = shownText("Nothing is graded on this clip yet.");
    };
    tool("lum:bypass", on || !any ? "fx" : "fx-mute", b.right() - 2 * S::control - 16, "Show the clip without its grade", any, [each, on] { each("enable", on ? 0 : 1); });
    tool("lum:reset", "reset", b.right() - S::control - 12, "Reset the whole grade", any, [each] { each("remove", 0); });
    m_c->fillRect({b.x, head.bottom() - 1, b.w, 1}, T(C::barBorder));

    const Rect body{b.x, head.bottom(), b.w, std::max(0.f, b.h - head.h)};
    const std::size_t firstHit = m_nextHits.size();
    hit(body, "lum:list");
    m_c->pushClip(body);
    m_lumScroll = std::clamp(m_lumScroll, 0.f, std::max(0.f, m_lumLength - body.h));
    const float top = body.y - m_lumScroll, right = b.right() - 18;
    float y = top;
    const bool solo = prefBool("Lumetri", "Solo Mode", true);

    const auto section = [&](const char* title, const char* type) {
        const std::string key = prefKey("Lumetri", std::string("open ") + title);
        const bool open = prefBool("Lumetri", std::string("open ") + title, std::string_view(title) == "Basic Correction");
        const Rect r{b.x, y, b.w, 36};
        icon(open ? "chevron-down" : "chevron-right", {left, r.y + 13, 10, 10}, C::textMuted);
        text(title, {left + 18, r.y + 11, right - left - 60, 14}, 12, C::textStrong, 600);
        hit({r.x, r.y, right - 40 - r.x, r.h}, std::string("lum:open:") + title, Cursor::Hand).down = [this, key, open, solo](const Mouse&) {
            if (solo && !open)
                for (const char* t : {"Basic Correction", "Creative", "Curves", "Color Wheels & Match", "HSL Secondary", "Vignette"}) m_prefs[prefKey("Lumetri", std::string("open ") + t)] = false;
            m_prefs[key] = !open;
            savePrefs();
        };
        if (type) {
            qd_id fx = 0;
            bool lit = true;  // a part nothing was changed in is on, and does nothing
            for (const auto& e : m_clipInfo.at("effects").asArray())
                if (e.at("type").asString() == type) fx = idOf(e.at("id")), lit = e.at("enabled").asBool();
            const Rect sw{right - 26, r.y + 11, 26, 14};
            m_c->fillRoundRect(sw, 7, T(lit && fx ? C::accent : C::sliderTrack));
            m_c->fillRoundRect({lit ? sw.right() - 12 : sw.x + 2, sw.y + 2, 10, 10}, 5, T(lit && fx ? C::onAccent : C::text));
            auto& h = hit({sw.x - 4, sw.y - 5, sw.w + 8, sw.h + 10}, std::string("lum:sw:") + title, Cursor::Hand);
            h.tip = lit ? "Turn this part off" : "Turn this part on";
            if (fx) h.down = [this, clip, fx, lit](const Mouse&) { qd_clip_effect_edit(m_project, m_seq, clip, fx, "enable", lit ? 0 : 1); reloadClip(); edited(); };
            else h.tipWhy = shownText("Nothing has been changed in this part.");
        }
        y += 36;
        return open;
    };
    const auto close = [&] { m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder)); };
    const auto sub = [&](const char* title) {
        const bool open = prefBool("Lumetri", std::string("sub ") + title, true);
        icon(open ? "chevron-down" : "chevron-right", {left + 16, y + 8, 10, 10}, C::textMuted);
        text(title, {left + 34, y + 6, right - left - 40, 14}, 12, C::text);
        hit({left + 12, y + 1, right - left - 12, 24}, std::string("lum:sub:") + title, Cursor::Hand).down = [this, title, open](const Mouse&) {
            m_prefs[prefKey("Lumetri", std::string("sub ") + title)] = !open;
            savePrefs();
        };
        y += 27;
        return open;
    };
    const float labelX = left + 34, trackX = std::round(left + std::clamp(b.w * 0.27f, 114.f, 150.f)), valueX = right - 34;
    // A slider the way a colourist reads it: the line shows where the setting leads, the ring where it stands.
    const auto track = [&](const std::string& id, float x0, float x1, float cy, double v, double lo, double hi, double rest, const std::function<Color(double)>& paint, bool can,
                           const std::function<void(double)>& set) {
        const double k = std::clamp((v - lo) / (hi - lo), 0.0, 1.0);
        const float kx = x0 + float(k) * (x1 - x0);
        const int pieces = paint ? std::max(1, int((x1 - x0) / 3)) : 1;
        for (int i = 0; i < pieces; ++i) {
            const float a = x0 + (x1 - x0) * float(i) / float(pieces), z = x0 + (x1 - x0) * float(i + 1) / float(pieces);
            const Color col = paint ? paint((i + 0.5) / pieces) : T(C::sliderTrack);
            for (const auto& [from, to] : {std::pair{a, std::min(z, kx - 7)}, std::pair{std::max(a, kx + 7), z}})  // open around the ring
                if (to > from) m_c->fillRect({from, cy - 1, to - from, 2}, can ? col : Color{(col.rgba & 0xFFFFFF00u) | 0x60u});
        }
        m_c->strokeRoundRect({kx - 4, cy - 4, 8, 8}, 4, 2, T(!can ? C::textOff : hot(id) ? C::textStrong : C::text));
        auto& h = hit({x0 - 8, cy - 11, x1 - x0 + 16, 22}, id, can ? Cursor::SizeWE : Cursor::Arrow);
        if (!can) return;
        h.down = [this, x0, x1, lo, hi, set, kx](const Mouse& m) {
            const auto at = [=](float x) { return lo + std::clamp(double(x - x0) / double(x1 - x0), 0.0, 1.0) * (hi - lo); };
            const float grab = std::fabs(m.x - kx) < 8 ? m.x - kx : 0;  // held by the ring, it does not jump
            beginStep();
            if (grab == 0 && m.x != kx) set(at(m.x));
            startDrag([this, at, set, grab, last = m.x, x = m.x](const Mouse& mm) mutable {
                x += (mm.x - last) * (mm.mods & ModCtrl ? 0.1f : 1.f);
                last = mm.x;
                set(at(x - grab));
            }, [this](const Mouse&) { edited(); }, Cursor::SizeWE);
        };
        h.dbl = [this, set, rest](const Mouse&) { set(rest); edited(); };
    };
    const auto row = [&](const char* label, const std::string& id, double v, double lo, double hi, double rest, const std::function<void(double)>& set, bool can = true,
                         const std::function<Color(double)>& paint = {}, const char* why = nullptr) {
        text(label, {labelX, y + 5, trackX - labelX - 8, 14}, 12, can ? C::textMuted : C::textOff);
        track(id, trackX + 6, valueX - 16, y + 12, v, lo, hi, rest, paint, can, set);
        valueCell(id + ":n", valueX, y + 12, std::round(v * 10) / 10, "", lo, hi, (hi - lo) / 400, can, set);
        if (why) m_nextHits.back().tipWhy = shownText(why);
        y += 25;
    };
    const auto param = [&](const char* label, const char* type, const char* key, double lo, double hi, double rest, const std::function<Color(double)>& paint = {}, double shown = 1) {
        row(label, std::string("lum:") + type + ":" + key, effectParam(type, key, rest / shown) * shown, lo, hi, rest,
            [this, type, key, shown](double x) { m_auto.reset(); setEffectNumber(type, key, x / shown); }, true, paint);
    };
    const auto button = [&](const char* id, const char* label, float rightEdge, std::function<void()> act, const char* why = nullptr) {
        const float w = measure(shownText(label), 12) + 22;
        const Rect r{rightEdge - w, y, w, S::control};
        m_c->fillRoundRect(r, 4, T(!why && hot(id) ? C::controlRaised : C::field));
        m_c->strokeRoundRect(r, 4, 1, T(C::fieldRing));
        text(label, {r.x, r.y + 5, r.w, 14}, 12, why ? C::textOff : C::text, 400, 1);
        auto& h = hit(r, id, why ? Cursor::Arrow : Cursor::Hand);
        if (why) h.tipWhy = shownText(why);
        else h.down = [act = std::move(act)](const Mouse&) { act(); };
        return r.x;
    };
    const auto reset = [this, clip](const char* type) {
        if (const qd_id e = clipEffect(type, false)) {
            qd_clip_effect_edit(m_project, m_seq, clip, e, "reset", 0);
            m_auto.reset();
            reloadClip();
            edited();
        }
    };
    const auto dropper = [&](const char* id, const char* what, float x) {
        const Rect r{x, y, S::control, S::control};
        if (m_pick == what || hot(id)) m_c->fillRoundRect(r, 4, T(m_pick == what ? C::accentSoft : C::control));
        icon("dropper", {r.x + 4, r.y + 4, 16, 16}, m_pick == what ? C::accent : C::textMuted);
        auto& h = hit(r, id, Cursor::Hand);
        h.tip = std::string_view(what) == "wb" ? "Pick something white or grey" : "Pick the colour";
        h.down = [this, w = std::string(what)](const Mouse&) { pickColour(w); };
    };
    const auto mixed = [](Color a, Color z, double t) {
        const auto one = [t](int p, int q) { return std::uint32_t(std::lround(p + (q - p) * t)); };
        return Color{one(a.r(), z.r()) << 24 | one(a.g(), z.g()) << 16 | one(a.b(), z.b()) << 8 | 0xFF};
    };

    // ---------------------------------------------------------------- basic correction
    if (section("Basic Correction", kBasic)) {
        text("Input LUT", {left + 18, y + 5, trackX - left - 24, 14}, 12, C::textMuted);
        qd_id lutId = 0;  // the Apply LUT effect on the clip; its name is the .cube file's path
        for (const auto& fx : m_clipInfo.at("effects").asArray())
            if (fx.at("type").asString() == "fx.color.lut") lutId = idOf(fx.at("id"));
        int lut = lutId ? 1 : 0;
        choiceField("lum:lut", {trackX, y, std::min(220.f, right - trackX), S::control}, {"None", lutId ? "Custom .cube (applied)" : "Custom .cube…"}, lut, [this, clip, lutId](int i) {
            if (i == 0) {
                if (lutId) qd_effect_remove(m_project, m_seq, clip, lutId);
            } else {
                const auto files = m_host.openFiles("Choose a LUT", {{"Cube LUT", "*.cube"}}, false);
                if (files.empty()) return;
                const qd_id e = lutId ? lutId : qd_effect_add(m_project, m_seq, clip, "fx.color.lut");
                if (e) qd_effect_set_name(m_project, m_seq, clip, e, files.front().c_str());
            }
            reloadClip();
            edited();
        });
        y += 36;
        const float x = button("lum:basic-reset", "Reset", right, [reset] { reset(kBasic); });
        button("lum:auto", "Auto", x - S::controlGap, [this, clip] {
            qd_tone t{};
            if (!qd_clip_auto_tone(m_project, m_seq, clip, m_position, &t)) return say(std::string(qd_last_error()));
            m_auto = AutoTone{clip, t, 50};
            applyAuto(50);
            edited();
        });
        y += 32;
        const bool tuned = m_auto && m_auto->clip == clip;
        text("Intensity", {left + 18, y + 5, trackX - left - 24, 14}, 12, tuned ? C::textMuted : C::textOff);
        track("lum:intensity", trackX + 6, valueX - 16, y + 12, tuned ? m_auto->intensity : 50, 0, 100, 50, {}, tuned, [this](double v) { applyAuto(v); });
        valueCell("lum:intensity:n", valueX, y + 12, tuned ? std::round(m_auto->intensity) : 50, "", 0, 100, 0.25, tuned, [this](double v) { applyAuto(v); });
        if (!tuned) m_nextHits.back().tipWhy = shownText("Press Auto first: this is how much of it is used.");
        y += 28;
        if (sub("Color")) {
            text("White Balance", {labelX, y + 5, 100, 14}, 12, C::textMuted);
            dropper("lum:wb", "wb", labelX + std::max(90.f, measure(shownText("White Balance"), 12) + 10));
            y += 28;
            const Color grey = T(C::sliderTrack);
            param("Temperature", kBasic, "temperature", -100, 100, 0, [=](double t) { return t < 0.5 ? mixed(rgb(0x2F7FD6), grey, t * 2) : mixed(grey, rgb(0xD9822B), t * 2 - 1); });
            param("Tint", kBasic, "tint", -100, 100, 0, [=](double t) { return t < 0.5 ? mixed(rgb(0x2FA84F), grey, t * 2) : mixed(grey, rgb(0xB445C8), t * 2 - 1); });
            param("Saturation", kBasic, "saturation", 0, 200, 100);
        }
        if (sub("Light")) {
            param("Exposure", kBasic, "exposure", -4, 4, 0);
            for (const auto& [label, key] : {std::pair{"Contrast", "contrast"}, std::pair{"Highlights", "highlights"}, std::pair{"Shadows", "shadows"}, std::pair{"Whites", "whites"}, std::pair{"Blacks", "blacks"}})
                param(label, kBasic, key, -100, 100, 0);
        }
        y += 8;
    }
    close();

    // ---------------------------------------------------------------- creative
    if (section("Creative", nullptr)) {
        param("Vibrance", kBasic, "vibrance", -100, 100, 0);
        y += 8;
    }
    close();

    // ---------------------------------------------------------------- curves
    if (section("Curves", kCurves)) {
        const auto graph = [&](const std::string& key, float height, bool wrap, bool flat, const std::function<Color(double)>& ink) {
            const Rect g{left + 16, y, right - left - 16, height};
            m_c->fillRect(g, T(C::pasteboard));
            for (int i = 1; i < 4; ++i) {
                m_c->fillRect({std::round(g.x + g.w * float(i) / 4), g.y, 1, g.h}, T(C::barBorder));
                m_c->fillRect({g.x, std::round(g.y + g.h * float(i) / 4), g.w, 1}, T(C::barBorder));
            }
            const std::string kept = effectText(kCurves, key);
            std::vector<P> points = parse(kept);
            if (points.empty() && !flat) points = {{0, 0}, {1, 1}};
            const int n = std::max(2, int(g.w / 2));
            std::vector<float> line(static_cast<std::size_t>(n));
            qd_curve_samples(kept.empty() && !flat ? "0,0;1,1" : kept.c_str(), wrap, flat, n, line.data());
            const auto px = [&](double v) { return g.x + float(v) * g.w; };
            const auto py = [&](double v) { return g.y + float(1 - v) * g.h; };
            m_c->pushClip(g);
            const int piece = ink ? 6 : n;  // coloured by hue, a few pixels at a time
            for (int i = 0; i + 1 < n; i += piece) {
                std::vector<Canvas::Point> part;
                for (int k = i; k <= std::min(n - 1, i + piece); ++k) part.push_back({px(double(k) / (n - 1)), py(line[std::size_t(k)])});
                m_c->polyline(part, 1.6f, ink ? ink((i + piece / 2.0) / n) : T(C::text));
            }
            m_c->popClip();
            const std::string id = "lum:curve:" + key;
            for (std::size_t i = 0; i < points.size(); ++i) {
                const bool held = m_curveHeld.first == key && m_curveHeld.second == int(i);
                m_c->fillRoundRect({px(points[i].x) - 4, py(points[i].y) - 4, 8, 8}, 4, T(held ? C::accent : C::text));
                m_c->strokeRoundRect({px(points[i].x) - 4, py(points[i].y) - 4, 8, 8}, 4, 1, T(C::pasteboard));
            }
            auto& h = hit({g.x - 5, g.y - 5, g.w + 10, g.h + 10}, id);
            h.tip = "Click to add a point, drag to move it";
            h.tipBody = "Ctrl-click takes a point away; Shift keeps it on its line; double-click straightens the curve.";
            const auto put = [this, key](const std::vector<P>& p) {
                if (const qd_id e = clipEffect(kCurves, true)) qd_effect_set_string(m_project, m_seq, idOf(m_clipInfo.at("id")), e, key.c_str(), format(p).c_str());
                reloadClip();
            };
            h.down = [this, g, points, put, key, wrap, flat, line](const Mouse& m) {
                auto p = points;
                const double x = std::clamp(double(m.x - g.x) / g.w, 0.0, 1.0), v = std::clamp(1 - double(m.y - g.y) / g.h, 0.0, 1.0);
                int at = -1;
                for (std::size_t i = 0; i < p.size(); ++i)
                    if (std::hypot((p[i].x - x) * g.w, (p[i].y - v) * g.h) < 9) at = int(i);
                if (m.mods & ModCtrl) {
                    if (at >= 0 && (flat || p.size() > 2)) p.erase(p.begin() + at), put(p), edited();
                    return;
                }
                beginStep();
                if (at < 0) {
                    const double on = line[std::size_t(std::lround(x * double(line.size() - 1)))];
                    if (flat && p.empty())  // the first one keeps the rest where it is
                        for (const double side : {x - 0.12, x + 0.12})
                            if (side >= 0 && side <= 1) p.push_back({side, on});
                            else if (wrap) p.push_back({side - std::floor(side), on});
                    p.push_back({x, std::fabs(v - on) * g.h < 10 ? on : v});
                    std::sort(p.begin(), p.end(), [](const P& a, const P& z) { return a.x < z.x; });
                    at = int(std::find_if(p.begin(), p.end(), [&](const P& q) { return q.x == x; }) - p.begin());
                    put(p);
                }
                m_curveHeld = {key, at};
                startDrag([this, p, at, g, put, x0 = m.x, y0 = m.y](const Mouse& mm) {
                    auto q = p;
                    P& moving = q[std::size_t(at)];
                    const double low = at > 0 ? p[std::size_t(at) - 1].x + 0.004 : 0, high = std::size_t(at) + 1 < p.size() ? p[std::size_t(at) + 1].x - 0.004 : 1;
                    if (!(mm.mods & ModShift)) moving.x = std::clamp(moving.x + double(mm.x - x0) / g.w, low, std::max(low, high));
                    moving.y = std::clamp(moving.y - double(mm.y - y0) / g.h, 0.0, 1.0);
                    put(q);
                }, [this](const Mouse&) { edited(); }, Cursor::Move);
            };
            h.dbl = [this, put, flat](const Mouse&) { put(flat ? std::vector<P>{} : std::vector<P>{{0, 0}, {1, 1}}); edited(); };
            y += height + 8;
        };
        if (sub("RGB Curves")) {
            static const std::array<std::pair<const char*, std::uint32_t>, 4> channels{{{"master", 0xE8E8E8}, {"red", 0xE0433C}, {"green", 0x3FB552}, {"blue", 0x3F7BE8}}};
            for (int i = 0; i < 4; ++i) {
                const Rect r{left + 16 + float(i) * 28, y, 24, S::control};
                if (m_curveChannel == i) m_c->strokeRoundRect({r.x + 3, r.y + 3, 18, 18}, 9, 1.5f, T(C::text));
                m_c->fillRoundRect({r.x + 7, r.y + 7, 10, 10}, 5, rgb(channels[std::size_t(i)].second));
                hit(r, std::string("lum:channel:") + channels[std::size_t(i)].first, Cursor::Hand).down = [this, i](const Mouse&) { m_curveChannel = i; };
            }
            y += 30;
            const Color own = rgb(channels[std::size_t(m_curveChannel)].second);
            graph(channels[std::size_t(m_curveChannel)].first, std::min(240.f, right - left - 16), false, false, m_curveChannel ? std::function<Color(double)>([own](double) { return own; }) : nullptr);
        }
        if (sub("Hue Saturation Curves")) {
            const auto byHue = [](double t) { return hueColour(t, 0.75, 0.95); };
            for (const auto& [label, key, hue] : {std::tuple{"Hue vs Sat", "hueSat", true}, std::tuple{"Hue vs Hue", "hueHue", true}, std::tuple{"Hue vs Luma", "hueLuma", true},
                                                  std::tuple{"Luma vs Sat", "lumaSat", false}, std::tuple{"Sat vs Sat", "satSat", false}}) {
                text(label, {left + 16, y + 3, 140, 14}, 12, C::textMuted);
                y += 22;
                graph(key, 88, hue, true, hue ? std::function<Color(double)>(byHue) : nullptr);
            }
        }
        y += 4;
    }
    close();

    // ---------------------------------------------------------------- wheels
    if (section("Color Wheels & Match", kWheels)) {
        const float ww = std::clamp((right - left - 40) / 3, 60.f, 104.f), step = (right - left - 3 * ww) / 2;
        const std::array<std::pair<const char*, const char*>, 3> ranges{{{"shadow", "Shadows"}, {"midtone", "Midtones"}, {"highlight", "Highlights"}}};
        for (std::size_t i = 0; i < 3; ++i) {
            const std::string range = ranges[i].first;
            const Rect w{left + float(i) * (ww + step), y + 4, ww, ww};
            const double red = effectParam(kWheels, range + "Red", 0), green = effectParam(kWheels, range + "Green", 0), blue = effectParam(kWheels, range + "Blue", 0);
            // Where the balance pushes: red right, green up to the left, blue down to the left.
            const double dx = (red - 0.5 * (green + blue)) / 100, dy = 0.8660254 * (green - blue) / 100;
            const float reach = w.w / 2 - 12;
            drawColourWheel(w, dx, dy, [this](Color c) { return T(c); });
            text(ranges[i].second, {w.x - 10, w.bottom() + 6, ww + 20, 14}, 11.5f, C::textMuted, 400, 1);
            auto& h = hit(w, "lum:wheel:" + range, Cursor::Hand);
            h.tip = "Drag towards a colour; double-click puts it back";
            const auto set = [this, clip, range](double x, double up) {
                const double far = std::hypot(x, up);
                if (far > 1) x /= far, up /= far;
                const qd_id e = clipEffect(kWheels, true);
                if (!e) return;
                const double keep = 1;  // a wheel tints; it does not make the shot lighter or darker
                qd_effect_set(m_project, m_seq, clip, e, "preserveLuminosity", &keep, 1, -1);
                for (const auto& [c, v] : {std::pair{"Red", x * 200 / 3}, std::pair{"Green", (-x / 3 + up / 1.7320508) * 100}, std::pair{"Blue", (-x / 3 - up / 1.7320508) * 100}}) {
                    const double one = v;
                    qd_effect_set(m_project, m_seq, clip, e, (range + c).c_str(), &one, 1, -1);
                }
                reloadClip();
            };
            h.down = [this, set, dx, dy, reach](const Mouse& m) {  // from where it stands, finer than the hand
                startDrag([set, x = dx, up = dy, last = Mouse(m), reach](const Mouse& mm) mutable {
                    const double k = (mm.mods & ModCtrl ? 0.1 : mm.mods & ModShift ? 1.0 : 0.4) / reach;
                    x += double(mm.x - last.x) * k;
                    up -= double(mm.y - last.y) * k;
                    last = mm;
                    set(x, up);
                }, [this](const Mouse&) { edited(); }, Cursor::Hand);
            };
            h.dbl = [this, set](const Mouse&) { beginStep(); set(0, 0); endStep(); edited(); };
        }
        y += ww + 34;
    }
    close();

    // ---------------------------------------------------------------- one colour of the picture
    if (section("HSL Secondary", kKey)) {
        const auto set = [this](const char* key, double v) { setEffectNumber(kKey, key, v); };
        if (sub("Key")) {
            text("Set color", {labelX, y + 5, 80, 14}, 12, C::textMuted);
            dropper("lum:key", "key", trackX);
            for (int i = 0; i < 6; ++i) {
                const Rect r{trackX + 34 + float(i) * 24, y, 22, S::control};
                m_c->fillRoundRect({r.x + 6, r.y + 7, 10, 10}, 5, hueColour(i / 6.0, 0.8, 0.85));
                hit(r, "lum:key:" + std::to_string(i), Cursor::Hand).down = [this, i, set](const Mouse&) {
                    beginStep();
                    for (const auto& [key, v] : {std::pair{"hue", i * 60.0}, std::pair{"hueRange", 22.0}, std::pair{"hueSoft", 12.0}, std::pair{"satLow", 12.0}, std::pair{"satHigh", 100.0}, std::pair{"lumaLow", 0.0}, std::pair{"lumaHigh", 100.0}}) set(key, v);
                    endStep();
                    edited();
                };
            }
            y += 34;
            // A range on a strip: the upper marks hold the edges, the lower ones where it has faded out, the middle carries it.
            const auto range = [&](const char* label, const char* id, double lo, double hi, double soft, const std::function<Color(double)>& paint, const std::function<void(double, double, double)>& put) {
                const float x0 = trackX, x1 = right, cy = y + 14;
                text(label, {labelX, cy - 7, 20, 14}, 12, C::textMuted);
                for (float x = x0; x < x1; x += 2) m_c->fillRect({x, cy - 1.5f, std::min(2.f, x1 - x), 3}, paint((x - x0) / (x1 - x0)));
                const auto at = [&](double v) { return x0 + float(std::clamp(v, 0.0, 1.0)) * (x1 - x0); };
                const Color ink = T(C::text), dim = T(C::textMuted);
                m_c->fillRect({at(lo), cy - 8, std::max(1.f, at(hi) - at(lo)), 2}, ink);
                for (const double v : {lo, hi}) m_c->fillPolygon({{at(v) - 5, cy - 10}, {at(v) + 5, cy - 10}, {at(v), cy - 3}}, ink);
                for (const double v : {lo - soft, hi + soft}) m_c->fillPolygon({{at(v) - 5, cy + 10}, {at(v) + 5, cy + 10}, {at(v), cy + 3}}, dim);
                hit({x0 - 6, cy - 13, x1 - x0 + 12, 26}, std::string("lum:range:") + id, Cursor::SizeWE).down = [=, this](const Mouse& m) {
                    const auto value = [=](float x) { return std::clamp(double(x - x0) / double(x1 - x0), 0.0, 1.0); };
                    const auto near = [&](double v) { return std::fabs(m.x - (x0 + float(std::clamp(v, 0.0, 1.0)) * (x1 - x0))); };
                    const bool below = m.y > cy;
                    int what = 0;  // 1 low edge, 2 high edge, 3 softness, 0 the whole
                    if (below) what = std::min(near(lo - soft), near(hi + soft)) < 12 ? 3 : 0;
                    else if (std::min(near(lo), near(hi)) < 9) what = near(lo) < near(hi) || (near(lo) == near(hi) && value(m.x) < lo) ? 1 : 2;
                    const bool lowSide = near(lo - soft) < near(hi + soft);
                    startDrag([=, from = value(m.x)](const Mouse& mm) {
                        const double v = value(mm.x), d = v - from;
                        if (what == 1) put(std::min(lo + d, hi), hi, soft);
                        else if (what == 2) put(lo, std::max(hi + d, lo), soft);
                        else if (what == 3) put(lo, hi, std::clamp(soft + (lowSide ? -d : d), 0.0, 0.5));
                        else {
                            const double go = std::clamp(d, -lo, 1 - hi);
                            put(lo + go, hi + go, soft);
                        }
                    }, [this](const Mouse&) { edited(); }, Cursor::SizeWE);
                };
                y += 32;
            };
            const double hue = effectParam(kKey, "hue", 0) / 360, half = effectParam(kKey, "hueRange", 180) / 360;
            const bool every = half >= 0.499;
            // The strip starts where the chosen hue is in the middle of it, so a range across red is still one piece.
            const double shift = every ? 0 : hue - 0.5;
            range("H", "hue", every ? 0 : 0.5 - half, every ? 1 : 0.5 + half, effectParam(kKey, "hueSoft", 10) / 360, [=](double t) { return hueColour(t + shift, 0.85, 0.9); }, [=](double lo, double hi, double soft) {
                double h = (lo + hi) / 2 + shift;
                h -= std::floor(h);
                set("hue", h * 360);
                set("hueRange", (hi - lo) * 180);
                set("hueSoft", std::min(soft, 0.25) * 360);
            });
            const auto plainRange = [&](const char* label, const char* id, const std::function<Color(double)>& paint) {
                const std::string k = id;
                range(label, id, effectParam(kKey, k + "Low", 0) / 100, effectParam(kKey, k + "High", 100) / 100, effectParam(kKey, k + "Soft", 10) / 100, paint, [=, this](double lo, double hi, double soft) {
                    setEffectNumber(kKey, k + "Low", lo * 100);
                    setEffectNumber(kKey, k + "High", hi * 100);
                    setEffectNumber(kKey, k + "Soft", soft * 100);
                });
            };
            plainRange("S", "sat", [=](double t) { return hueColour(every ? 0.5 : hue, t, 0.85); });
            plainRange("L", "luma", [](double t) { return hueColour(0, 0, t); });
            const int show = int(std::lround(effectParam(kKey, "show", 0)));
            bool mask = show > 0;
            checkBox("lum:mask", labelX, y + 5, mask, "Show mask", true, [set, this](bool v) { set("show", v ? 1 : 0); edited(); });
            int kind = std::max(0, show - 1);
            choiceField("lum:mask-kind", {trackX + 20, y, 126, S::control}, {"Color/Gray", "Color/Black", "White/Black"}, kind, [set, this](int i) { set("show", i + 1); edited(); });
            y += 30;
            bool inverted = effectParam(kKey, "invert", 0) > 0.5;
            checkBox("lum:invert", labelX, y + 5, inverted, "Invert mask", true, [set, this](bool v) { set("invert", v ? 1 : 0); edited(); });
            button("lum:key-reset", "Reset", right, [reset] { reset(kKey); });
            y += 34;
        }
        if (sub("Correction")) {
            const Color grey = T(C::sliderTrack);
            param("Temperature", kKey, "temperature", -100, 100, 0, [=](double t) { return t < 0.5 ? mixed(rgb(0x2F7FD6), grey, t * 2) : mixed(grey, rgb(0xD9822B), t * 2 - 1); });
            param("Tint", kKey, "tint", -100, 100, 0, [=](double t) { return t < 0.5 ? mixed(rgb(0x2FA84F), grey, t * 2) : mixed(grey, rgb(0xB445C8), t * 2 - 1); });
            param("Exposure", kKey, "exposure", -4, 4, 0);
            param("Contrast", kKey, "contrast", -100, 100, 0);
            param("Saturation", kKey, "saturation", 0, 200, 100);
        }
        y += 8;
    }
    close();

    // ---------------------------------------------------------------- vignette
    if (section("Vignette", kVignette)) {
        const bool there = clipEffect(kVignette, false) != 0;
        row("Amount", "lum:vig:amount", there ? effectParam(kVignette, "amount", 0) * 100 : 0, 0, 100, 0, [this](double v) { setEffectNumber(kVignette, "amount", v / 100); });
        row("Feather", "lum:vig:softness", there ? effectParam(kVignette, "softness", 0.5) * 100 : 50, 1, 100, 50, [this](double v) { setEffectNumber(kVignette, "softness", v / 100); }, there, {},
            there ? nullptr : "Give the vignette an amount first.");
        y += 8;
    }
    m_c->popClip();
    m_lumLength = y - top + 8;
    clipHits(firstHit, body);
    if (m_lumLength > body.h) {
        const float h = std::max(24.f, body.h * body.h / m_lumLength), room = body.h - h;
        const Rect knob{b.right() - 11, body.y + m_lumScroll / (m_lumLength - body.h) * room, 6, h};
        m_c->fillRoundRect(knob, 3, T(hot("lum:scroll") ? C::textMuted : C::controlRaised));
        hit({knob.x - 4, body.y, 14, body.h}, "lum:scroll").down = [this, room, all = m_lumLength - body.h](const Mouse& m) {
            startDrag([this, room, all, y0 = m.y, s0 = m_lumScroll](const Mouse& mm) { m_lumScroll = s0 + (mm.y - y0) / std::max(1.f, room) * all; }, nullptr, Cursor::Arrow);
        };
    }
    for (std::size_t i = firstHit; i < m_nextHits.size(); ++i)
        if (!m_nextHits[i].wheel) m_nextHits[i].wheel = [this](float notches, unsigned) { m_lumScroll = std::max(0.f, m_lumScroll - notches * 48); };
}

// What Auto measured, used by half as it comes, and by as much as the slider says.
void Editor::applyAuto(double intensity) {
    if (!m_auto) return;
    m_auto->intensity = intensity;
    const double k = intensity / 50;
    const qd_tone& t = m_auto->tone;
    beginStep();
    for (const auto& [key, v] : {std::pair{"temperature", t.temperature}, std::pair{"tint", t.tint}, std::pair{"exposure", t.exposure}, std::pair{"contrast", t.contrast}, std::pair{"highlights", t.highlights},
                                 std::pair{"shadows", t.shadows}, std::pair{"whites", t.whites}, std::pair{"blacks", t.blacks}}) {
        const double most = std::string_view(key) == "exposure" ? 4 : 100, x = std::clamp(v * k, -most, most);
        if (const qd_id e = clipEffect(kBasic, true)) qd_effect_set(m_project, m_seq, m_auto->clip, e, key, &x, 1, -1);
    }
    if (!m_drag) endStep();
    reloadClip();
}

}  // namespace fd
