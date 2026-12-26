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
constexpr const char* kVignette = "fx.color.lumetri_vignette";
constexpr const char* kCreative = "fx.color.lumetri_creative";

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

// A colour wheel with its balance at dx, dy (-1..1, up is positive): the panel's, and the first-run screen's. Red is at the
// top and the hues go round to the left through yellow, green, cyan, blue and magenta. The ring is drawn once for its size,
// every point of its own colour, and kept.
void Editor::drawColourWheel(const Rect& w, double dx, double dy, const std::function<Color(Color)>& tone) {
    const float r = w.w / 2, cx = w.x + r, cy = w.y + r, ring = r * 0.42f, reach = r - ring - 4;
    const float dots = std::max(1.f, float(m_c->scale().factor()));
    const int n = std::max(8, int(std::lround(w.w * dots)));
    const Color ground = tone(C::panel);
    auto& px = m_wheels[n];
    const std::uint64_t stamp = (std::uint64_t(ground.rgba) << 16) ^ std::uint64_t(n);
    const std::string slot = "wheel:" + std::to_string(n);
    if (!m_c->drawKept(w, slot, stamp)) {
        if (m_wheels.size() > 12) m_wheels.erase(m_wheels.begin()->first == n ? std::prev(m_wheels.end()) : m_wheels.begin());
        px.assign(std::size_t(n) * std::size_t(n) * 4, 255);
        const double mid = n / 2.0, outer = mid - 0.5, inner = outer * 0.58;
        const auto back = [&](int c) { return double(c == 0 ? ground.r() : c == 1 ? ground.g() : ground.b()); };
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const double ax = x + 0.5 - mid, ay = mid - y - 0.5, d = std::hypot(ax, ay);
                const double cover = std::clamp(outer - d + 0.5, 0.0, 1.0) * std::clamp(d - inner + 0.5, 0.0, 1.0);
                const Color hue = hueColour(std::atan2(ay, ax) / 6.283185307 - 0.25);
                for (int c = 0; c < 3; ++c)
                    px[(std::size_t(y) * std::size_t(n) + std::size_t(x)) * 4 + std::size_t(c)] =
                        std::uint8_t(std::lround(back(c) + (double(c == 0 ? hue.r() : c == 1 ? hue.g() : hue.b()) - back(c)) * cover));
            }
        m_c->drawImage(px.data(), n, n, n * 4, w, slot, stamp);
    }
    m_c->fillRect({cx - 4, cy - 0.5f, 9, 1}, tone(C::sliderTrack));
    m_c->fillRect({cx, cy - 4.5f, 1, 9}, tone(C::sliderTrack));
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
    if (m_pick.empty() || pictureBytes(true).empty() || m_frameW < 1 || m_frameH < 1 || r.w < 1) return;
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
        if (what == "key-add" || what == "key-less") {  // the edges go out to take the colour in, or come in to leave it
            const bool add = what == "key-add";
            const auto edge = [&](const char* low, const char* high, double v, double least, double most) {
                double a = effectParam(kKey, low, least), z = effectParam(kKey, high, most);
                if (add) a = std::min(a, v - 2), z = std::max(z, v + 2);
                else if (v > a && v < z) (v - a < z - v ? a : z) = v + (v - a < z - v ? 2 : -2);
                setEffectNumber(kKey, low, std::clamp(a, least, most));
                setEffectNumber(kKey, high, std::clamp(z, least, most));
            };
            if (d >= 0.02) {
                const double at = effectParam(kKey, "hue", 0), half = effectParam(kKey, "hueRange", 180);
                double by = h * 60 - at;
                by -= 360 * std::round(by / 360);
                double low = -half, high = half;
                if (add) low = std::min(low, by - 4), high = std::max(high, by + 4);
                else if (std::fabs(by) < half) (by < 0 ? low : high) = by + (by < 0 ? 4 : -4);
                if (high - low >= 1 && high - low <= 360) {
                    const double mid = at + (low + high) / 2;
                    setEffectNumber(kKey, "hue", mid - 360 * std::floor(mid / 360));
                    setEffectNumber(kKey, "hueRange", std::min(180.0, (high - low) / 2));
                }
            }
            if (add) edge("satLow", "satHigh", sat, 0, 100), edge("lumaLow", "lumaHigh", luma * 100, 0, 100);
            endStep();
            return edited();
        }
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

    // The page: what is set, and how the panel itself behaves.
    for (int i = 0; i < 2; ++i) {
        const char* name = i ? "Settings" : "Edit";
        const float tw = measure(shownText(name), 12), tx = i ? left + measure(shownText("Edit"), 12) + 24 : left + 4;
        const bool on = m_lumSettings == (i == 1);
        text(name, {tx, b.y + 9, tw + 4, 14}, 12, on ? C::textStrong : lit(i ? "lum:tab:settings" : "lum:tab:edit", C::text, C::textMuted), on ? 600 : 400);
        if (on) m_c->fillRect(chosenPlace("lum:line", b, {tx, b.y + 27, tw, 2}), T(C::textStrong));
        hit({tx - 8, b.y + 2, tw + 16, 28}, i ? "lum:tab:settings" : "lum:tab:edit", Cursor::Hand).down = [this, i](const Mouse&) { m_lumSettings = i == 1; m_lumScroll = 0; };
    }
    if (m_lumSettings) return paintLumetriSettings({b.x, b.y + 38, b.w, b.h - 38});

    // Whose picture it is, and which cut of it: the file behind the clip, and the clip on the timeline, which is what is graded.
    const std::string name = m_clipInfo.at("name").asString(), file = m_clipInfo.at("media").isString() ? m_clipInfo.at("media").asString() : std::string();
    const Rect head{b.x, b.y, b.w, 112};
    const float wide = b.w - 2 * S::stripInset, first = std::floor(wide * 0.42f);
    for (int i = 0; i < 2; ++i) {
        const Rect chip{i ? left + first + 5 : left, b.y + 40, i ? wide - first - 5 : first, S::control};
        const std::string id = i ? "lum:clip" : "lum:source";
        m_c->fillRoundRect(chip, 4, T(i ? C::controlRaised : hot(id) && !file.empty() ? C::control : C::field));
        if (!i) m_c->strokeRoundRect(chip, 4, 1, T(C::fieldRing));
        icon(i ? "sequence" : "film", {chip.x + 7, chip.y + 5, 14, 14}, i ? C::text : C::textMuted);
        const float own = i ? 0 : measure(shownText("Source"), 12) + 5;
        if (!i) text("Source", {chip.x + 27, chip.y + 5, own, 14}, 12, C::textMuted);
        ownText(name, {chip.x + 27 + own, chip.y + 5, chip.w - 33 - own, 14}, 12, i ? C::textStrong : C::textMuted);
        auto& h = hit(chip, id, i || file.empty() ? Cursor::Arrow : Cursor::Hand);
        h.tip = i ? "The clip on the timeline: what is graded here" : "Open the clip's file in the Source monitor";
        if (!i && !file.empty()) h.down = [this, file](const Mouse&) {
            for (std::size_t k = 0; k < m_media.size(); ++k)
                if (m_media[k].path == file) return openInSource(int(k));
        };
    }
    const std::array<const char*, 6> parts{kBasic, kCreative, kCurves, kWheels, kKey, kVignette};
    bool any = false, on = false;
    for (const auto& fx : m_clipInfo.at("effects").asArray())
        if (std::find_if(parts.begin(), parts.end(), [&](const char* t) { return fx.at("type").asString() == t; }) != parts.end()) any = true, on = on || fx.at("enabled").asBool();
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
        const Rect r{x, b.y + 76, S::control, S::control};
        hoverGround(id, r, 4, C::control, can);
        icon(glyph, {r.x + 4, r.y + 4, 16, 16}, can ? C::textMuted : C::textOff);
        auto& h = hit(r, id, can ? Cursor::Hand : Cursor::Arrow);
        h.tip = tip;
        if (can) h.down = [act = std::move(act)](const Mouse&) { act(); };
        else h.tipWhy = shownText("Nothing is graded on this clip yet.");
    };
    {   // The grade by its name, and what can be done with the whole of it.
        const Rect f{left, b.y + 75, b.w - S::stripInset - 2 * S::control - 32, 26};
        picker("lum:effect", f, "Draft Color").down = [this, f, any, on, each](const Mouse&) {
            const auto item = [](const char* label, const char* cmd, bool can, bool tick = false) {
                MenuItem it;
                it.label = label, it.command = cmd, it.enabled = can, it.checked = tick;
                if (!can) it.reason = "Nothing is graded on this clip yet.";
                return it;
            };
            MenuItem line;
            line.separator = true;
            const std::string c = menu({item("Draft Color", "", true, true), line, item(on || !any ? "Turn the grade off" : "Turn the grade on", "enable", any), item("Clear the grade", "remove", any)}, f.x, f.bottom() + 2);
            if (c == "enable") each("enable", on ? 0 : 1);
            else if (c == "remove") each("remove", 0);
        };
    }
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
    struct Tenths { bool& on; ~Tenths() { on = false; } } tenths{m_tenths = true};

    const auto section = [&](const char* title, const char* type) {
        const std::string key = prefKey("Lumetri", std::string("open ") + title);
        const bool open = prefBool("Lumetri", std::string("open ") + title, std::string_view(title) == "Basic Correction");
        const Rect r{b.x, y, b.w, 41};
        chevron(key, open, {left, r.y + 15, 11, 11}, C::text);
        text(title, {left + 18, r.y + 14, right - left - 60, 14}, 12, C::textStrong, 600);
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
            const std::string id = std::string("lum:sw:") + title;
            const Rect sw{right - kSmall.switchWidth, r.y + std::round((r.h - kSmall.switchHeight) / 2), kSmall.switchWidth, kSmall.switchHeight};
            switchMark(id, sw, lit, clip != 0);
            auto& h = hit({sw.x - 4, sw.y - 5, sw.w + 8, sw.h + 10}, id, Cursor::Hand);
            h.gives = true;
            h.tip = lit ? "Turn this part off" : "Turn this part on";
            // It works whether the part is open or closed, and before anything was changed in it.
            if (clip) h.down = [this, clip, fx, lit, type](const Mouse&) {
                beginStep();
                const qd_id e = fx ? fx : clipEffect(type, true);
                if (e) qd_clip_effect_edit(m_project, m_seq, clip, e, "enable", lit ? 0 : 1);
                endStep();
                reloadClip();
                edited();
            };
            else h.tipWhy = shownText("Select a clip first.");
        }
        y += 41;
        return open;
    };
    const auto close = [&] { m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder)); };
    const auto sub = [&](const char* title) {
        const bool open = prefBool("Lumetri", std::string("sub ") + title, true);
        chevron(std::string("lum:sub:") + title, open, {left + 17, y + 9, 11, 11}, C::text);
        text(title, {left + 34, y + 8, right - left - 40, 14}, 12, C::text);
        hit({left + 12, y + 2, right - left - 12, 26}, std::string("lum:sub:") + title, Cursor::Hand).down = [this, title, open](const Mouse&) {
            m_prefs[prefKey("Lumetri", std::string("sub ") + title)] = !open;
            savePrefs();
        };
        y += 31;
        return open;
    };
    const float labelX = left + 34, trackX = std::round(left + std::clamp(b.w * 0.27f, 114.f, 150.f)), valueX = right - 34;
    // A slider the way a colourist reads it: the line shows where the setting leads, the ring where it stands.
    const auto track = [&](const std::string& id, float x0, float x1, float cy, double v, double lo, double hi, double rest, const std::function<Color(double)>& paint, bool can,
                           const std::function<void(double)>& set) {
        const double k = std::clamp((v - lo) / (hi - lo), 0.0, 1.0);
        const float kx = x0 + float(k) * (x1 - x0);
        sliderMark(id, x0, x1, cy, k, can, paint);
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
        text(label, {labelX, y + 7, trackX - labelX - 4, 14}, 12, can ? C::textMuted : C::textOff);
        track(id, trackX + 6, valueX - 16, y + 14, v, lo, hi, rest, paint, can, set);
        valueCell(id + ":n", valueX, y + 14, std::round(v * 10) / 10, "", lo, hi, (hi - lo) / 400, can, set);
        if (why) m_nextHits.back().tipWhy = shownText(why);
        y += 28;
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
        icon("dropper", {r.x + 4, r.y + 4, 16, 16}, m_pick == what ? C::accent : C::text);
        const std::string_view kind(what);
        if (kind == "key-add" || kind == "key-less") {  // which of the three it is, at its foot
            m_c->fillRect({r.x + 15, r.y + 17, 6, 1.5f}, T(C::text));
            if (kind == "key-add") m_c->fillRect({r.x + 17.25f, r.y + 14.75f, 1.5f, 6}, T(C::text));
        }
        auto& h = hit(r, id, Cursor::Hand);
        h.tip = kind == "wb" ? "Pick something white or grey" : kind == "key-add" ? "Add a colour to the choice" : kind == "key-less" ? "Take a colour out of the choice" : "Pick the colour";
        h.down = [this, w = std::string(what)](const Mouse&) { pickColour(w); };
    };
    const auto mixed = [](Color a, Color z, double t) {
        const auto one = [t](int p, int q) { return std::uint32_t(std::lround(p + (q - p) * t)); };
        return Color{one(a.r(), z.r()) << 24 | one(a.g(), z.g()) << 16 | one(a.b(), z.b()) << 8 | 0xFF};
    };

    // A wheel that is pulled: from where it stands and finer than the hand; Shift is quicker, Ctrl finer still.
    const auto wheel = [&](const std::string& id, const Rect& w, double dx, double dy, const std::function<void(double, double)>& put) {
        drawColourWheel(w, dx, dy, [this](Color c) { return T(c); });
        auto& h = hit(w, id, Cursor::Hand);
        h.tip = "Drag towards a colour; double-click puts it back";
        const auto set = [put](double x, double up) {
            const double far = std::hypot(x, up);
            put(far > 1 ? x / far : x, far > 1 ? up / far : up);
        };
        h.down = [this, set, dx, dy, reach = w.w * 0.29 - 4](const Mouse& m) {
            startDrag([set, x = dx, up = dy, last = Mouse(m), reach](const Mouse& mm) mutable {
                const double k = (mm.mods & ModCtrl ? 0.1 : mm.mods & ModShift ? 1.0 : 0.4) / std::max(reach, 8.0);
                x += double(mm.x - last.x) * k;
                up -= double(mm.y - last.y) * k;
                last = mm;
                set(x, up);
            }, [this](const Mouse&) { edited(); }, Cursor::Hand);
        };
        h.dbl = [this, set](const Mouse&) { beginStep(); set(0, 0); endStep(); edited(); };
    };
    // How light a wheel's tones are: a black slot beside it with a pointed handle, the middle at rest.
    const auto light = [&](const std::string& id, float x, float top0, float height, double v, const std::function<void(double)>& set) {
        m_c->fillRect({x, top0, 6, height}, T(C::black));
        const float ky = top0 + float(0.5 - v / 200) * height;
        const Color ink = T(lit(id, C::textStrong, C::textMuted));
        m_c->fillPolygon({{x, ky - 4}, {x + 6, ky - 4}, {x + 10, ky}, {x + 6, ky + 4}, {x, ky + 4}}, ink);
        auto& h = hit({x - 5, top0 - 5, 17, height + 10}, id, Cursor::SizeNS);
        h.tip = "Lighter or darker; double-click puts it back";
        h.down = [this, v, height, set](const Mouse& m) {
            startDrag([set, height, at = v, last = m.y](const Mouse& mm) mutable {
                at = std::clamp(at - double(mm.y - last) / height * 200 * (mm.mods & ModCtrl ? 0.1 : 1), -100.0, 100.0);
                last = mm.y;
                set(at);
            }, [this](const Mouse&) { edited(); }, Cursor::SizeNS);
        };
        h.dbl = [this, set](const Mouse&) { set(0); edited(); };
    };
    // One of the three ranges of a wheel effect, as a place on its wheel; "" is all three at once.
    const auto rangeWheel = [&](const std::string& id, const char* type, const std::string& range, const Rect& w, float slotX) {
        const std::string from = range.empty() ? "midtone" : range;
        const double red = effectParam(type, from + "Red", 0), green = effectParam(type, from + "Green", 0), blue = effectParam(type, from + "Blue", 0);
        const std::vector<std::string> ranges = range.empty() ? std::vector<std::string>{"shadow", "midtone", "highlight"} : std::vector<std::string>{range};
        wheel(id, w, 0.8660254 * (blue - green) / 100, (red - 0.5 * (green + blue)) / 100, [this, clip, type, ranges](double x, double up) {
            const qd_id e = clipEffect(type, true);
            if (!e) return;
            const double keep = 1;  // a wheel tints; it does not make the shot lighter or darker
            if (std::string_view(type) == kWheels) qd_effect_set(m_project, m_seq, clip, e, "preserveLuminosity", &keep, 1, -1);
            const std::array<const char*, 3> channels{"Red", "Green", "Blue"};
            const std::array<double, 3> values{up * 200 / 3, (-up / 3 - x / 1.7320508) * 100, (-up / 3 + x / 1.7320508) * 100};
            for (const std::string& k : ranges)
                for (std::size_t i = 0; i < 3; ++i) qd_effect_set(m_project, m_seq, clip, e, (k + channels[i]).c_str(), &values[i], 1, -1);
            reloadClip();
        });
        light(id + ":luma", slotX, w.y, w.h, effectParam(type, from + "Luma", 0), [this, type, ranges](double v) {
            for (const auto& k : ranges) setEffectNumber(type, k + "Luma", v);
        });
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
        text("Intensity", {left + 18, y + 7, trackX - left - 24, 14}, 12, tuned ? C::textMuted : C::textOff);
        track("lum:intensity", trackX + 6, valueX - 16, y + 14, tuned ? m_auto->intensity : 50, 0, 100, 50, {}, tuned, [this](double v) { applyAuto(v); });
        valueCell("lum:intensity:n", valueX, y + 14, tuned ? std::round(m_auto->intensity) : 50, "", 0, 100, 0.25, tuned, [this](double v) { applyAuto(v); });
        if (!tuned) m_nextHits.back().tipWhy = shownText("Press Auto first: this is how much of it is used.");
        y += 30;
        if (sub("Color")) {
            text("White Balance", {labelX, y + 5, 100, 14}, 12, C::textMuted);
            dropper("lum:wb", "wb", labelX + std::max(90.f, measure(shownText("White Balance"), 12) + 10));
            y += 28;
            const Color grey = T(C::sliderTrack);
            param("Temperature", kBasic, "temperature", -100, 100, 0, [=](double t) { return t < 0.5 ? mixed(rgb(0x2E80F0), grey, t * 2) : mixed(grey, rgb(0xE8842A), t * 2 - 1); });
            param("Tint", kBasic, "tint", -100, 100, 0, [=](double t) { return t < 0.5 ? mixed(rgb(0x35E03A), grey, t * 2) : mixed(grey, rgb(0xC400C8), t * 2 - 1); });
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
    if (section("Creative", kCreative)) {
        paintLook(left + 18, right, y);
        param("Intensity", kCreative, "intensity", 0, 200, 100);
        if (sub("Adjustments")) {
            param("Faded Film", kCreative, "faded", 0, 100, 0);
            param("Sharpen", kCreative, "sharpen", -100, 100, 0);
            param("Vibrance", kCreative, "vibrance", -100, 100, 0);
            param("Saturation", kCreative, "saturation", 0, 200, 100);
            const float ww = 94, mid = (left + 18 + right) / 2;
            for (int i = 0; i < 2; ++i) {
                const std::string k = i ? "highlight" : "shadow";
                const Rect w{std::round(mid + (i ? 27 : -27 - ww)), y + 8, ww, ww};
                wheel("lum:tint:" + k, w, effectParam(kCreative, k + "X", 0), effectParam(kCreative, k + "Y", 0), [this, k](double x, double up) {
                    setEffectNumber(kCreative, k + "X", x);
                    setEffectNumber(kCreative, k + "Y", up);
                });
                text(i ? "Highlight Tint" : "Shadow Tint", {w.x - 20, w.bottom() + 5, ww + 40, 14}, 12, C::textMuted, 400, 1);
            }
            y += ww + 36;
            param("Tint Balance", kCreative, "balance", -100, 100, 0);
        }
        y += 6;
    }
    close();

    // ---------------------------------------------------------------- curves
    if (section("Curves", kCurves)) {
        const auto graph = [&](const std::string& key, float height, bool wrap, bool flat, const std::function<Color(double)>& ink) {
            const Rect g{left + 16, y, right - left - 16, height};
            m_c->fillRect(g, T(C::black));
            const int across = flat ? 12 : 4, down = flat ? 8 : 4;
            for (int i = 1; i < across; ++i) m_c->fillRect({std::round(g.x + g.w * float(i) / float(across)), g.y, 1, g.h}, rgba(flat && i % 2 ? 0xFFFFFF14 : 0xFFFFFF30));
            for (int i = 1; i < down; ++i) m_c->fillRect({g.x, std::round(g.y + g.h * float(i) / float(down)), g.w, 1}, rgba(flat ? 0xFFFFFF14 : 0xFFFFFF26));
            m_c->strokeRect(g, 1, rgba(0xFFFFFF26));
            const std::string kept = effectText(kCurves, key);
            std::vector<P> points = parse(kept);
            if (points.empty() && !flat) points = {{0, 0}, {1, 1}};
            // A curve over the hues is shown from cyan round to cyan, with red, where the most is done, in its middle.
            const auto turned = [wrap](std::vector<P> p) {
                if (!wrap) return p;
                for (P& q : p) q.x = q.x < 0.5 ? q.x + 0.5 : q.x - 0.5;
                std::sort(p.begin(), p.end(), [](const P& a, const P& z) { return a.x < z.x; });
                return p;
            };
            points = turned(std::move(points));
            const int n = std::max(2, int(g.w / 2));
            std::vector<float> line(static_cast<std::size_t>(n));
            qd_curve_samples(kept.empty() && !flat ? "0,0;1,1" : kept.c_str(), wrap, flat, n, line.data());
            if (wrap) std::rotate(line.begin(), line.begin() + n / 2, line.end());
            const auto px = [&](double v) { return g.x + float(v) * g.w; };
            const auto py = [&](double v) { return g.y + float(1 - v) * g.h; };
            m_c->pushClip(g);
            const int piece = ink ? 2 : n;  // coloured by hue, a few pixels at a time
            for (int i = 0; i + 1 < n; i += piece) {
                std::vector<Canvas::Point> part;
                for (int k = i; k <= std::min(n - 1, i + piece); ++k) part.push_back({px(double(k) / (n - 1)), py(line[std::size_t(k)])});
                m_c->polyline(part, 2, ink ? ink((i + piece / 2.0) / n) : T(C::text));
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
            const auto put = [this, key, turned](const std::vector<P>& p) {
                if (const qd_id e = clipEffect(kCurves, true)) qd_effect_set_string(m_project, m_seq, idOf(m_clipInfo.at("id")), e, key.c_str(), format(turned(p)).c_str());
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
            static const std::array<std::pair<const char*, std::uint32_t>, 4> channels{{{"master", 0xF0F0F0}, {"red", 0xE02020}, {"green", 0x18B818}, {"blue", 0x2A50F0}}};
            for (int i = 0; i < 4; ++i) {
                const Rect r{std::round((left + right) / 2) - 56 + float(i) * 32, y, 26, S::control};
                if (m_curveChannel == i) m_c->strokeRoundRect({r.x + 3, r.y + 2, 20, 20}, 10, 1.5f, T(C::accent));
                m_c->fillRoundRect({r.x + 6, r.y + 5, 14, 14}, 7, rgb(channels[std::size_t(i)].second));
                hit(r, std::string("lum:channel:") + channels[std::size_t(i)].first, Cursor::Hand).down = [this, i](const Mouse&) { m_curveChannel = i; };
            }
            y += 30;
            const Color own = rgb(channels[std::size_t(m_curveChannel)].second);
            graph(channels[std::size_t(m_curveChannel)].first, std::min(246.f, right - left - 16), false, false, m_curveChannel ? std::function<Color(double)>([own](double) { return own; }) : nullptr);
        }
        if (sub("Hue Saturation Curves")) {
            const auto byHue = [](double t) { return hueColour(t + 0.5, 0.95, 1); };
            for (const auto& [label, key, hue] : {std::tuple{"Hue vs Sat", "hueSat", true}, std::tuple{"Hue vs Hue", "hueHue", true}, std::tuple{"Hue vs Luma", "hueLuma", true},
                                                  std::tuple{"Luma vs Sat", "lumaSat", false}, std::tuple{"Sat vs Sat", "satSat", false}}) {
                text(label, {left + 16, y + 8, 140, 14}, 12, C::textMuted);
                y += 26;
                graph(key, 148, hue, true, hue ? std::function<Color(double)>(byHue) : nullptr);
            }
        }
        y += 4;
    }
    close();

    // ---------------------------------------------------------------- wheels
    if (section("Color Wheels & Match", kWheels)) {
        text("Color Match", {left + 18, y + 5, 120, 14}, 12, C::textMuted);
        button("lum:compare", "Reference Monitor", right, [this] {
            if (!checked("Reference Monitor")) command("Reference Monitor");
            say(shownText("Show the shot to match on the Reference Monitor, then press Apply Match"));
        });
        y += 34;
        const bool referred = checked("Reference Monitor") && m_ref.gang == 0;
        button("lum:match", "Apply Match", right, [this, clip] {
            double m[13];
            if (qd_clip_match(m_project, m_seq, clip, m_position, m_ref.time, m) != 1) return say(std::string(qd_last_error()));
            beginStep();
            if (const qd_id e = clipEffect(kWheels, true)) {
                const double keep = 1;
                qd_effect_set(m_project, m_seq, clip, e, "preserveLuminosity", &keep, 1, -1);
                int at = 0;
                for (const char* k : {"shadow", "midtone", "highlight"})
                    for (const char* c : {"Red", "Green", "Blue"}) qd_effect_set(m_project, m_seq, clip, e, (std::string(k) + c).c_str(), &m[at++], 1, -1);
                for (const char* k : {"shadow", "midtone", "highlight"}) qd_effect_set(m_project, m_seq, clip, e, (std::string(k) + "Luma").c_str(), &m[at++], 1, -1);
            }
            setEffectNumber(kCreative, "saturation", std::clamp(effectParam(kCreative, "saturation", 100) * m[12] / 100, 0.0, 200.0));
            endStep();
            edited();
        }, referred ? nullptr : "Open the Reference Monitor on the shot to match first.");
        y += 40;
        // The midtones above, the shadows and the highlights below them, each with its slot at its left.
        const float room = right - left, ww = std::floor(std::clamp((room - 3 * 19 - 8) / 3, 48.f, 106.f)), step = (room - ww - 16) / 2, drop = std::round(ww * 0.9f);
        const std::array<std::pair<const char*, const char*>, 3> ranges{{{"shadow", "Shadows"}, {"midtone", "Midtones"}, {"highlight", "Highlights"}}};
        for (std::size_t i = 0; i < 3; ++i) {
            const Rect w{std::round(left + 16 + float(i) * step), y + (i == 1 ? 0 : drop), ww, ww};
            rangeWheel(std::string("lum:wheel:") + ranges[i].first, kWheels, ranges[i].first, w, w.x - 16);
            text(ranges[i].second, {w.x - 10, w.bottom() + 5, ww + 20, 14}, 12, C::textMuted, 400, 1);
        }
        y += drop + ww + 34;
    }
    close();

    // ---------------------------------------------------------------- one colour of the picture
    if (section("HSL Secondary", kKey)) {
        const auto set = [this](const char* key, double v) { setEffectNumber(kKey, key, v); };
        if (sub("Key")) {
            text("Set color", {labelX, y + 5, 80, 14}, 12, C::textMuted);
            dropper("lum:key", "key", trackX);
            dropper("lum:key-add", "key-add", trackX + 28);
            dropper("lum:key-less", "key-less", trackX + 56);
            y += 34;
            for (int i = 0; i < 7; ++i) {  // the six hues, and what has none
                const float stepX = (right - 40 - trackX + 18) / 6;
                const Rect r{trackX - 26 + float(i) * stepX, y, 26, S::control};
                m_c->fillRoundRect({r.x + 6, r.y + 5, 14, 14}, 7, i < 6 ? hueColour(i / 6.0, 1, i == 4 ? 0.95 : 0.6) : rgb(0xB8B8B8));
                hit(r, "lum:key:" + std::to_string(i), Cursor::Hand).down = [this, i, set](const Mouse&) {
                    beginStep();
                    for (const char* k : {"hueOff", "satOff", "lumaOff"}) if (effectParam(kKey, k, 0) > 0.5) set(k, 0);
                    for (const auto& [key, v] : {std::pair{"hue", (i % 6) * 60.0}, std::pair{"hueRange", i < 6 ? 22.0 : 180.0}, std::pair{"hueSoft", 12.0}, std::pair{"satLow", i < 6 ? 12.0 : 0.0},
                                                 std::pair{"satHigh", i < 6 ? 100.0 : 8.0}, std::pair{"lumaLow", 0.0}, std::pair{"lumaHigh", 100.0}}) set(key, v);
                    endStep();
                    edited();
                };
            }
            y += 34;
            // A range on a strip: the upper marks hold the edges, the lower ones where it has faded out, the middle carries it.
            const auto range = [&](const char* label, const char* id, double lo, double hi, double soft, const std::function<Color(double)>& paint, const std::function<void(double, double, double)>& put) {
                const float x0 = trackX - 12, x1 = right - 34, cy = y + 18;
                const std::string offKey = std::string(id) + "Off";
                bool counted = effectParam(kKey, offKey, 0) < 0.5;
                text(label, {labelX + 18, cy - 7, 20, 14}, 12, counted ? C::textMuted : C::textOff);
                for (float x = x0; x < x1; x += 1) m_c->fillRect({x, cy, std::min(1.f, x1 - x), 3}, paint((x - x0) / (x1 - x0)));
                const auto at = [&](double v) { return x0 + float(std::clamp(v, 0.0, 1.0)) * (x1 - x0); };
                const Color ink = T(C::text), dim = T(C::textMuted);
                m_c->fillRect({at(lo), cy - 12, std::max(1.f, at(hi) - at(lo)), 2}, ink);
                for (const double v : {lo, hi}) m_c->fillPolygon({{at(v) - 7, cy - 14}, {at(v) + 7, cy - 14}, {at(v), cy - 5}}, ink);
                for (const double v : {lo - soft, hi + soft}) m_c->fillPolygon({{at(v) - 7, cy + 11}, {at(v) + 7, cy + 11}, {at(v), cy + 3}}, dim);
                checkBox(std::string("lum:count:") + id, right - 14, cy - 8, counted, "", true, [set, offKey, this](bool v) { set(offKey.c_str(), v ? 0 : 1); edited(); });
                hit({x0 - 6, cy - 15, x1 - x0 + 12, 28}, std::string("lum:range:") + id, Cursor::SizeWE).down = [=, this](const Mouse& m) {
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
                y += 42;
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
            y += 6;
            bool mask = show > 0;
            checkBox("lum:mask", labelX, y + 5, mask, "", true, [set, this](bool v) { set("show", v ? 1 : 0); edited(); });
            m_nextHits.back().tip = "Show what is chosen";
            int kind = std::max(0, show - 1);
            choiceField("lum:mask-kind", {labelX + 20, y, 140, S::control}, {"Color/Gray", "Color/Black", "White/Black"}, kind, [set, this](int i) { set("show", i + 1); edited(); });
            const bool inverted = effectParam(kKey, "invert", 0) > 0.5;
            const Rect inv{labelX + 168, y, S::control, S::control};
            if (inverted || hot("lum:invert")) m_c->fillRoundRect(inv, 4, T(inverted ? C::accentSoft : C::control));
            icon("mask", {inv.x + 4, inv.y + 4, 16, 16}, inverted ? C::accent : C::text);
            auto& ih = hit(inv, "lum:invert", Cursor::Hand);
            ih.tip = "Invert mask";
            ih.down = [set, inverted, this](const Mouse&) { set("invert", inverted ? 0 : 1); edited(); };
            button("lum:key-reset", "Reset", right, [reset] { reset(kKey); });
            y += 36;
        }
        if (sub("Refine")) {
            param("Denoise", kKey, "denoise", 0, 100, 0);
            param("Blur", kKey, "blur", 0, 100, 0);
        }
        if (sub("Correction")) {
            for (int i = 0; i < 2; ++i) {  // one wheel for all the tones, or one for each
                const Rect r{labelX + 14 + float(i) * 30, y, S::control, S::control};
                const bool on = m_lumThree == (i == 1);
                const Color ink = T(on ? C::accent : C::textMuted);
                if (!i) m_c->fillRoundRect({r.x + 7.5f, r.y + 7.5f, 9, 9}, 4.5f, ink);
                else for (const auto& [px, py] : {std::pair{8.5f, 5.f}, std::pair{4.5f, 11.f}, std::pair{12.5f, 11.f}}) m_c->fillRoundRect({r.x + px, r.y + py, 7, 7}, 3.5f, ink);
                auto& h = hit(r, i ? "lum:three" : "lum:one", Cursor::Hand);
                h.tip = i ? "Three wheels: shadows, midtones, highlights" : "One wheel for all the tones";
                h.down = [this, i](const Mouse&) { m_lumThree = i == 1; };
            }
            y += 30;
            if (!m_lumThree) {
                const float ww = std::floor(std::clamp(right - left - 60, 80.f, 214.f));
                const Rect w{std::round((left + 16 + right - ww) / 2), y, ww, ww};
                rangeWheel("lum:key-wheel", kKey, "", w, w.x - 16);
                y += ww + 14;
            } else {
                const float room = right - left, ww = std::floor(std::clamp((room - 3 * 19 - 8) / 3, 48.f, 106.f)), step = (room - ww - 16) / 2, drop = std::round(ww * 0.9f);
                const std::array<std::pair<const char*, const char*>, 3> ranges{{{"shadow", "Shadows"}, {"midtone", "Midtones"}, {"highlight", "Highlights"}}};
                for (std::size_t i = 0; i < 3; ++i) {
                    const Rect w{std::round(left + 16 + float(i) * step), y + (i == 1 ? 0 : drop), ww, ww};
                    rangeWheel(std::string("lum:key-wheel:") + ranges[i].first, kKey, ranges[i].first, w, w.x - 16);
                    text(ranges[i].second, {w.x - 10, w.bottom() + 5, ww + 20, 14}, 12, C::textMuted, 400, 1);
                }
                y += drop + ww + 30;
            }
            const Color grey = T(C::sliderTrack);
            param("Temperature", kKey, "temperature", -100, 100, 0, [=](double t) { return t < 0.5 ? mixed(rgb(0x2E80F0), grey, t * 2) : mixed(grey, rgb(0xE8842A), t * 2 - 1); });
            param("Tint", kKey, "tint", -100, 100, 0, [=](double t) { return t < 0.5 ? mixed(rgb(0x35E03A), grey, t * 2) : mixed(grey, rgb(0xC400C8), t * 2 - 1); });
            param("Contrast", kKey, "contrast", -100, 100, 0);
            param("Sharpen", kKey, "sharpen", -100, 100, 0);
            param("Saturation", kKey, "saturation", 0, 200, 100);
        }
        y += 8;
    }
    close();

    // ---------------------------------------------------------------- vignette
    if (section("Vignette", kVignette)) {
        param("Amount", kVignette, "amount", -5, 5, 0);
        param("Midpoint", kVignette, "midpoint", 0, 100, 50);
        param("Roundness", kVignette, "roundness", -100, 100, 0);
        param("Feather", kVignette, "feather", 0, 100, 50);
        y += 8;
    }
    m_c->popClip();
    m_lumLength = y - top + 8;
    lumetriBar(body, firstHit);
}

void Editor::lumetriBar(const Rect& body, std::size_t firstHit) {
    clipHits(firstHit, body);
    if (m_lumLength > body.h) {
        const float h = std::max(24.f, body.h * body.h / m_lumLength), room = body.h - h;
        const Rect knob{body.right() - 11, body.y + m_lumScroll / (m_lumLength - body.h) * room, 6, h};
        m_c->fillRoundRect(knob, 3, T(lit("lum:scroll", C::textMuted, C::controlRaised)));
        hit({knob.x - 4, body.y, 14, body.h}, "lum:scroll").down = [this, room, all = m_lumLength - body.h](const Mouse& m) {
            startDrag([this, room, all, y0 = m.y, s0 = m_lumScroll](const Mouse& mm) { m_lumScroll = s0 + (mm.y - y0) / std::max(1.f, room) * all; }, nullptr, Cursor::Arrow);
        };
    }
    for (std::size_t i = firstHit; i < m_nextHits.size(); ++i)
        if (!m_nextHits[i].wheel) m_nextHits[i].wheel = [this](float notches, unsigned) { m_lumScroll = std::max(0.f, m_lumScroll - notches * 48); };
}

// The look, a picture of the clip through it, and an arrow to the one before and the one after.
void Editor::paintLook(float x0, float x1, float& y) {
    static const std::vector<std::pair<std::string, std::string>> own = [] {
        std::vector<std::pair<std::string, std::string>> v{{"", "None"}};
        const auto list = Json::parse(qd_looks_json());
        if (list && list.value().isArray())
            for (const Json& l : list.value().asArray()) v.emplace_back(l.at("id").asString(), l.at("name").asString());
        return v;
    }();
    const qd_id clip = idOf(m_clipInfo.at("id"));
    std::string now;
    for (const auto& fx : m_clipInfo.at("effects").asArray())
        if (fx.at("type").asString() == kCreative && fx.at("given").isString()) now = fx.at("given").asString();
    const auto wear = [this, clip](const std::string& look) {
        beginStep();
        if (const qd_id e = clipEffect(kCreative, true)) qd_effect_set_name(m_project, m_seq, clip, e, look.c_str());
        endStep();
        reloadClip();
        edited();
    };
    int at = -1;
    std::vector<std::string> names;
    for (std::size_t i = 0; i < own.size(); ++i) {
        names.push_back(own[i].second);
        if (own[i].first == now) at = int(i);
    }
    if (at < 0) {  // a file: by its own name
        const std::size_t cut = now.find_last_of("/\\");
        names.push_back(cut == std::string::npos ? now : now.substr(cut + 1));
        at = int(names.size()) - 1;
    }
    const int file = int(names.size());
    names.push_back("Browse…");
    text("Look", {x0, y + 5, 60, 14}, 12, C::textMuted);
    choiceField("lum:look", {x0 + 72, y, std::min(230.f, x1 - x0 - 72), S::control}, names, at, [this, wear, file](int i) {
        if (i == file) {
            const auto files = m_host.openFiles("Choose a look", {{"Cube LUT", "*.cube"}}, false);
            if (!files.empty()) wear(files.front());
        } else if (i < int(own.size())) wear(own[std::size_t(i)].first);
    });
    y += 36;
    const float w = std::floor(std::min(340.f, x1 - x0)), h = std::round(w * float(std::max(m_seqH, 1)) / float(std::max(m_seqW, 1)));
    const Rect pic{std::round((x0 + x1 - w) / 2), y, w, std::min(h, 300.f)};
    m_c->fillRect(pic, T(C::black));
    const float dots = std::max(1.f, float(m_c->scale().factor()));
    const int pw = int(std::lround(pic.w * dots)), ph = int(std::lround(pic.h * dots));
    const double strength = effectParam(kCreative, "intensity", 100);
    // Under it: the frame, and everything set before the look.
    const std::string key = std::to_string(clip) + "|" + now + "|" + std::to_string(int(strength)) + "|" + std::to_string(pw) + "x" + std::to_string(ph) + "|" +
                            std::to_string(playing() ? -1 : std::llround(m_position * m_fps)) + "|" + std::to_string(m_changesSinceSave);
    if (!m_look1.rgba.empty()) m_c->drawImage(m_look1.rgba.data(), m_look1.w, m_look1.h, m_look1.w * 4, pic, "look", m_lookStamp);
    if (m_look1.key != key && !m_lookWork && !m_drag) {
        m_lookWork = std::make_unique<LookWork>();
        m_lookWork->picture = {{}, pw, ph, key};
        m_lookWork->thread = std::thread([w = m_lookWork.get(), p = m_project, seq = m_seq, clip, look = now, strength, t = m_position] {
            auto& to = w->picture;
            to.rgba.assign(std::size_t(to.w) * std::size_t(to.h) * 4, 0);
            if (qd_clip_look_preview(p, seq, clip, t, look.c_str(), strength, to.rgba.data(), to.w, to.h) != 1) to.rgba.clear();
            w->done = true;
        });
    }
    for (const bool next : {false, true}) {
        const int to = at + (next ? 1 : -1);
        const bool can = to >= 0 && to < int(own.size());
        const std::string id = next ? "lum:look-next" : "lum:look-back";
        const Rect r{next ? pic.right() - 30 : pic.x, pic.y, 30, pic.h};
        icon(next ? "chevron-right" : "chevron-left", {r.x + 5, r.y + r.h / 2 - 10, 20, 20}, can ? lit(id, C::textStrong, C::text) : C::textOff);
        auto& hh = hit(r, id, can ? Cursor::Hand : Cursor::Arrow);
        hh.tip = next ? "The next look" : "The look before";
        if (can) hh.down = [wear, to](const Mouse&) { wear(own[std::size_t(to)].first); };
    }
    y += pic.h + 8;
}

void Editor::lookMade(bool wait) {
    if (!m_lookWork || (!wait && !m_lookWork->done)) return;
    const auto w = std::move(m_lookWork);
    w->thread.join();
    if (w->picture.rgba.empty()) m_look1.key = w->picture.key;  // it could not be made: the last one stays, and it is not tried for ever
    else m_look1 = std::move(w->picture), ++m_lookStamp;
    m_host.invalidate();
}

// How the panel behaves, and the colour of what comes in and of what it is cut in.
void Editor::paintLumetriSettings(const Rect& b) {
    const float left = b.x + S::stripInset, wide = b.w - S::stripInset - 18, half = std::floor(wide * 0.46f);
    const std::size_t firstHit = m_nextHits.size();
    hit(b, "lum:list");
    m_c->pushClip(b);
    m_lumScroll = std::clamp(m_lumScroll, 0.f, std::max(0.f, m_lumLength - b.h));
    const float top = b.y - m_lumScroll;
    float y = top + 12;
    const auto part = [&](const char* title) {
        text(title, {left, y, wide, 14}, 12, C::textStrong, 600);
        y += 26;
    };
    const auto rule = [&] {
        m_c->fillRect({b.x, y, b.w, 1}, T(C::barBorder));
        y += 14;
    };
    const auto label = [&](const char* name, bool can = true) { text(name, {left, y + 5, half - 8, 14}, 12, can ? C::textMuted : C::textOff); };
    const Rect side{left + half, 0, wide - half, 24};
    const auto field = [&] { return Rect{side.x, y, side.w, side.h}; };
    const auto button = [&](const char* name, bool can, const std::string& why, std::function<void()> go) {
        const std::string id = std::string("lum:go:") + name;
        const Rect r{left, y, std::min(wide, measure(shownText(name), 12) + 24), S::control};
        m_c->fillRoundRect(r, 4, T(can && hot(id) ? C::controlRaised : C::field));
        m_c->strokeRoundRect(r, 4, 1, T(C::fieldRing));
        text(name, {r.x, r.y + 5, r.w, 14}, 12, can ? C::text : C::textOff, 400, 1);
        auto& h = hit(r, id, can ? Cursor::Hand : Cursor::Arrow);
        if (can) h.down = [go = std::move(go)](const Mouse&) { go(); };
        else h.tipWhy = why;
        y += r.h + 14;
    };
    const auto shownAgain = [this] {  // the same frame in other colours
        closeSource();
        edited();
        if (m_pb) qd_playback_refresh(m_pb);
    };

    part("Panel");
    bool solo = prefBool("Lumetri", "Solo Mode", true);
    checkBox("lum:solo", left, y, solo, "Solo Mode: one part open at a time", true, [this](bool v) { m_prefs[prefKey("Lumetri", "Solo Mode")] = v; savePrefs(); });
    y += 28;

    rule();
    part("Project");
    bool follows = qd_project_detects_color(m_project) == 1;
    checkBox("lum:detect", left, y, follows, "Auto Detect Log Video Color Space", true, [this, shownAgain](bool v) {
        if (qd_project_set_detect_color(m_project, v)) shownAgain();
    });
    y += 28;

    rule();
    part("Source clip");
    const std::string file = m_clipInfo.at("media").isString() ? m_clipInfo.at("media").asString() : std::string();
    const auto of = std::ranges::find_if(m_media, [&](const MediaView& m) { return !file.empty() && m.path == file; });
    const bool own = of != m_media.end(), picture = own && of->online && of->hasVideo;
    label("Media Color Space", picture);
    if (picture && !of->linearLight) {
        int at = colorSpacePlace(of->colorOverride);
        choiceField("lum:space", field(), colorSpaceChoices(*of), at, [this, file, shownAgain](int to) {
            const char* const one = file.c_str();
            if (qd_media_set_color_space(m_project, &one, 1, colorSpaceAt(to).c_str()) != 1) m_host.ask("Media Color Space", std::string(qd_last_error()), 1);
            else shownAgain();
        });
    } else {
        picker("lum:space", field(), picture ? "Linear" : "", false);
    }
    y += 34;
    const qd_id item = own ? of->id : 0;
    button("Interpret Footage…", own, shownText("This clip has no file of its own."), [this, item] {
        m_picked = {item};
        command("Interpret Footage…");
    });

    rule();
    part("Sequence");
    label("Working Color Space");
    picker("lum:working", field(), "Rec. 709", false);
    y += 34;
    const char* method = nullptr;
    bool tone = qd_sequence_tone_map(m_project, m_seq, &method) == 1;
    int how = toneMethodPlace(method ? method : "");
    const auto set = [this, shownAgain](bool on, int by) {
        if (qd_sequence_set_tone_map(m_project, m_seq, on, toneMethodId(by).c_str()) == 1) shownAgain();
    };
    checkBox("lum:tone", left, y + 4, tone, "Auto Tone Map Media", true, [set, how](bool on) { set(on, how); });
    y += 32;
    label("Tone Mapping Method", tone);
    if (tone) choiceField("lum:method", field(), toneMethods(), how, [set](int by) { set(true, by); });
    else picker("lum:method", field(), toneMethods()[std::size_t(how)], false);
    y += 34;
    button("Sequence Settings…", enabled("Sequence Settings…"), shownText(disabledReason("Sequence Settings…")), [this] { command("Sequence Settings…"); });
    m_c->popClip();
    m_lumLength = y - top;
    lumetriBar(b, firstHit);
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
