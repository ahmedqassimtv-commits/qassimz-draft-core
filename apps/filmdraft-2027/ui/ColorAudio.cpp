// FilmDraft Pro 2027 - the Color and Audio workspaces' panels (boards Color and Audio): Lumetri Color (the
// selected clip's Lumetri Basic Correction, Creative look, colour wheels, vignette), Lumetri Scopes (the engine's
// scopes of the frame at the playhead), the Audio Track Mixer (each track's volume, pan, mute, solo) and Essential
// Sound (the clip's repair and clarity as real audio effects, loudness matched to a target).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }
}  // namespace

// A slider row as on the boards: label, 92 px track with its knob, the value right-aligned in amber, reset.
void Editor::sliderRow(const std::string& id, const Rect& row, const char* label, double value, double lo, double hi, const std::string& shown,
                       std::function<void(double)> set, std::function<void()> done, bool enabled, float trackX, float trackW) {
    text(label, {row.x, row.y, trackX - row.x - 6, 14}, 12, enabled ? C::textMuted : C::textOff);
    const Rect tr{trackX, row.y + 6, trackW, 2};
    const float k = float(std::clamp((value - lo) / (hi - lo), 0.0, 1.0));
    m_c->fillRoundRect(tr, 1, T(C::sliderTrack));
    if (enabled) m_c->fillRect({tr.x, tr.y, tr.w * k, 2}, T(C::text));
    m_c->fillRoundRect({tr.x + tr.w * k - 6, row.y + 1, 12, 12}, 6, T(C::knobFill));
    m_c->strokeRoundRect({tr.x + tr.w * k - 6, row.y + 1, 12, 12}, 6, 2, T(enabled ? C::text : C::textOff));
    text(shown, {tr.right() + 8, row.y, row.right() - tr.right() - 30, 13}, 11, enabled ? C::accent : C::textOff, 400, 2, true);
    if (!enabled || !set) return;
    auto& h = hit({tr.x - 8, row.y - 4, row.right() - tr.x - 14, 22}, id, Cursor::SizeWE);
    h.down = [this, tr, lo, hi, set, done, value](const Mouse& m) {
        auto at = [tr, lo, hi](float x) { return lo + std::clamp(double(x - tr.x) / tr.w, 0.0, 1.0) * (hi - lo); };
        const bool onTrack = m.x <= tr.right() + 6;
        if (onTrack) set(at(m.x));
        const float x0 = m.x;
        startDrag([=](const Mouse& mm) { set(onTrack ? at(mm.x) : std::clamp(value + (mm.x - x0) * (hi - lo) / 300.0, lo, hi)); },
                  [done](const Mouse&) { if (done) done(); }, Cursor::SizeWE);
    };
    h.dbl = [set, done, lo, hi](const Mouse&) {  // double-click: back to the middle / default
        set(lo < 0 && hi > 0 ? 0.0 : lo);
        if (done) done();
    };
}

qd_id Editor::clipEffect(const std::string& type, bool create) {
    if (m_clipInfo.isNull() || !m_clipInfo.isObject()) return 0;
    for (const auto& fx : m_clipInfo.at("effects").asArray())
        if (fx.at("type").asString() == type) return idOf(fx.at("id"));
    if (!create) return 0;
    const qd_id clip = idOf(m_clipInfo.at("id"));
    const qd_id e = qd_effect_add(m_project, m_seq, clip, type.c_str());
    reloadClip();
    return e;
}

void Editor::reloadClip() {
    if (m_selected.empty() || !m_project) return;
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" +
                          std::to_string(*m_selected.begin()) + "\",\"time\":" + std::to_string(m_position) + "}}";
    m_clipInfo = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read")).value().at("result");
    if (m_pb) qd_playback_seek(m_pb, m_position);
    m_scopeKey = -1;  // the scopes follow the control while it is dragged, not only when it is let go
    m_dirty = true;
}

double Editor::effectParam(const std::string& type, const std::string& key, double fallback) const {
    if (m_clipInfo.isNull() || !m_clipInfo.isObject()) return fallback;
    for (const auto& fx : m_clipInfo.at("effects").asArray())
        if (fx.at("type").asString() == type)
            for (const auto& p : fx.at("params").asArray())
                if (p.at("key").asString() == key && p.at("value").isNumber()) return p.at("value").asNumber();
    return fallback;
}

// ---------------------------------------------------------------- Lumetri Color (board Color, right column)
void Editor::paintLumetri(const Rect& b) {
    m_c->fillRect({b.x, b.y + 40, b.w, 1}, T(C::barBorder));
    if (m_clipInfo.isNull() || !m_clipInfo.isObject()) {
        text("Select a clip to grade it", {b.x, b.y + 80, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    const qd_id clip = idOf(m_clipInfo.at("id"));
    text("Main · " + m_clipInfo.at("name").asString(), {b.x + 10, b.y + 13, b.w - 150, 14}, 12, C::textStrong);
    int which = 0;
    choiceField("lum:instance", {b.right() - 130, b.y + 8, 120, 24}, {"Lumetri Color"}, which, [](int) {});
    float y = b.y + 41;
    const float lx = b.x + 10, tx = b.x + 114, tw = std::max(60.f, b.w - 238);
    auto section = [&](const char* title, const std::string& type, bool open) {
        const bool on = type.empty() ? false : clipEffect(type, false) != 0;
        icon(open ? "chevron-down" : "chevron-right", {lx, y + 13, 11, 11}, C::textMuted);
        text(title, {lx + 17, y + 11, b.w - 70, 14}, 12, C::textStrong, 600);
        // The section's switch: on when its effect is on the clip; turning it on adds it.
        bool v = on;
        const Rect sw{b.right() - 36, y + 11, 26, 14};
        m_c->fillRoundRect(sw, 7, T(v ? C::accent : C::sliderTrack));
        m_c->fillRoundRect({v ? sw.x + 14 : sw.x + 2, sw.y + 2, 10, 10}, 5, T(v ? C::onAccent : C::text));
        if (!type.empty())
            hit(sw, "lum:sw:" + type, Cursor::Hand).down = [this, type, clip, on](const Mouse&) {
                if (on) {
                    for (const auto& fx : m_clipInfo.at("effects").asArray())
                        if (fx.at("type").asString() == type) qd_effect_remove(m_project, m_seq, clip, idOf(fx.at("id")));
                } else {
                    qd_effect_add(m_project, m_seq, clip, type.c_str());
                }
                reloadClip();
                edited();
            };
    };
    auto param = [&](const char* label, const std::string& type, const char* key, double lo, double hi, double def, const char* fmt) {
        const double v = effectParam(type, key, def);
        char shown[32];
        std::snprintf(shown, sizeof shown, fmt, v);
        sliderRow("lum:" + type + key, {lx, y, b.w - 20, 22}, label, v, lo, hi, shown,
                  [this, type, key](double x) {
                      const qd_id e = clipEffect(type, true);
                      if (!e) return;
                      qd_effect_set(m_project, m_seq, idOf(m_clipInfo.at("id")), e, key, &x, 1, -1);
                      reloadClip();
                  },
                  [this] { edited(); }, true, tx, tw);
        y += 28;
    };
    const std::string basic = "fx.color.lumetri_basic";
    section("Basic Correction", basic, true);
    y += 39;
    text("Input LUT", {lx, y + 5, 100, 14}, 12, C::textMuted);
    // Input LUT: the Apply LUT effect on the clip, with the .cube file chosen here (its name is the path).
    qd_id lutId = 0;
    for (const auto& fx : m_clipInfo.at("effects").asArray())
        if (fx.at("type").asString() == "fx.color.lut") lutId = idOf(fx.at("id"));
    int lut = lutId ? 1 : 0;
    std::vector<std::string> lutOptions = {"None", lutId ? "Custom .cube (applied)" : "Custom .cube…"};
    choiceField("lum:lut", {tx, y, b.right() - 10 - tx, 24}, lutOptions, lut, [this, clip, lutId](int i) {
        if (i == 0) {
            if (lutId) qd_effect_remove(m_project, m_seq, clip, lutId);
        } else {
            const auto files = m_host.openFiles("Choose a LUT", {{"Cube LUT", "*.cube"}}, false);
            if (files.empty()) return;
            qd_id e = lutId ? lutId : qd_effect_add(m_project, m_seq, clip, "fx.color.lut");
            if (e) qd_effect_set_name(m_project, m_seq, clip, e, files.front().c_str());
        }
        reloadClip();
        edited();
    });
    y += 28;
    text("Auto", {lx, y + 5, 100, 14}, 12, C::textMuted);
    dialogButton("lum:auto", {tx, y, b.right() - 10 - tx, 24}, "Auto tone", false, nullptr);
    y += 33;
    text("WHITE BALANCE", {lx, y, 200, 13}, 11, C::textFaint, 600);
    y += 24;
    param("Temperature", basic, "temperature", -100, 100, 0, "%.1f");
    param("Tint", basic, "tint", -100, 100, 0, "%.1f");
    text("TONE", {lx, y, 200, 13}, 11, C::textFaint, 600);
    y += 24;
    param("Exposure", basic, "exposure", -4, 4, 0, "%.1f");
    param("Contrast", basic, "contrast", -100, 100, 0, "%.1f");
    param("Highlights", basic, "highlights", -100, 100, 0, "%.1f");
    param("Shadows", basic, "shadows", -100, 100, 0, "%.1f");
    param("Whites", basic, "whites", -100, 100, 0, "%.1f");
    param("Blacks", basic, "blacks", -100, 100, 0, "%.1f");
    param("Saturation", basic, "saturation", 0, 200, 100, "%.1f");
    m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    section("Creative", "", true);
    y += 39;
    text("Look", {lx, y + 5, 100, 14}, 12, C::textMuted);
    int look = 0;
    choiceField("lum:look", {tx, y, b.right() - 10 - tx, 24}, {"None"}, look, [](int) {});
    y += 28;
    param("Vibrance", basic, "vibrance", -100, 100, 0, "%.1f");
    m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    section("Curves", "", false);
    y += 39;
    m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    // Colour wheels: the Color Balance effect's shadows / midtones / highlights, dragged on the wheel.
    const std::string bal = "fx.color.color_balance";
    section("Color Wheels & Match", bal, true);
    y += 36;
    dialogButton("lum:compare", {lx, y, 116, 24}, "Comparison view", false, nullptr);
    y += 35;
    const float ww = std::min(78.f, (b.w - 40) / 3);
    const char* ranges[] = {"shadow", "midtone", "highlight"};
    const char* names[] = {"Shadows", "Midtones", "Highlights"};
    for (int i = 0; i < 3; ++i) {
        const float wx = lx + float(i) * (ww + (b.w - 20 - 3 * ww) / 2);
        text(names[i], {wx, y, ww, 14}, 11.5f, C::textMuted, 400, 1);
        const Rect wheel{wx, y + 19, ww, ww};
        // the wheel: hue around, white in the middle (drawn as rings of the hue circle)
        for (int a = 0; a < 36; ++a) {
            const double t0 = a * 10.0 * 3.14159265 / 180;
            const float cx = wheel.x + ww / 2, cy = wheel.y + ww / 2, r = ww / 2;
            const double h = a / 36.0 * 6;
            const int seg = int(h) % 6;
            const double f = h - std::floor(h);
            double rr = 0, gg = 0, bb = 0;
            switch (seg) {
            case 0: rr = 1; gg = f; break;
            case 1: rr = 1 - f; gg = 1; break;
            case 2: gg = 1; bb = f; break;
            case 3: gg = 1 - f; bb = 1; break;
            case 4: rr = f; bb = 1; break;
            default: rr = 1; bb = 1 - f; break;
            }
            const Color hc = rgb((std::uint32_t(rr * 160 + 60) << 16) | (std::uint32_t(gg * 160 + 60) << 8) | std::uint32_t(bb * 160 + 60));
            const double t1 = (a + 1) * 10.0 * 3.14159265 / 180;
            m_c->fillPolygon({{cx, cy}, {cx + float(std::cos(t0)) * r, cy + float(std::sin(t0)) * r}, {cx + float(std::cos(t1)) * r, cy + float(std::sin(t1)) * r}}, hc);
        }
        m_c->fillRoundRect({wheel.x + ww * 0.2f, wheel.y + ww * 0.2f, ww * 0.6f, ww * 0.6f}, ww * 0.3f, rgba(0x1E1E1E99));
        const double r0 = effectParam(bal, std::string(ranges[i]) + "Red", 0), g0 = effectParam(bal, std::string(ranges[i]) + "Green", 0),
                     b0 = effectParam(bal, std::string(ranges[i]) + "Blue", 0);
        // the puck: where the balance pushes the colour (red right, green up-left, blue down-left)
        const double px = (r0 - 0.5 * (g0 + b0)) / 100.0, py = (0.866 * (b0 - g0)) / 100.0;
        const float dx = wheel.x + ww / 2 + float(px) * ww / 2, dy = wheel.y + ww / 2 + float(py) * ww / 2;
        m_c->fillRoundRect({dx - 4, dy - 4, 8, 8}, 4, C::white);
        const std::string range = ranges[i];
        hit(wheel, std::string("lum:wheel:") + range, Cursor::Hand).down = [this, wheel, ww, range, bal](const Mouse& m) {
            auto set = [this, wheel, ww, range, bal](const Mouse& mm) {
                const double x = std::clamp((mm.x - (wheel.x + ww / 2)) / (ww / 2), -1.f, 1.f), yv = std::clamp((mm.y - (wheel.y + ww / 2)) / (ww / 2), -1.f, 1.f);
                // back from the puck to red / green / blue balances (-100..100)
                const double r = x * 100 * 2 / 3, g = (-x / 3 - yv / 1.732) * 100, bl = (-x / 3 + yv / 1.732) * 100;
                const qd_id e = clipEffect(bal, true);
                if (!e) return;
                const qd_id clip = idOf(m_clipInfo.at("id"));
                const double keep = 1;  // a wheel tints; it does not make the shot lighter or darker
                qd_effect_set(m_project, m_seq, clip, e, "preserveLuminosity", &keep, 1, -1);
                for (auto [c, v] : {std::pair{"Red", r}, std::pair{"Green", g}, std::pair{"Blue", bl}}) {
                    const double vv = v;
                    qd_effect_set(m_project, m_seq, clip, e, (range + c).c_str(), &vv, 1, -1);
                }
                reloadClip();
            };
            set(m);
            startDrag(set, [this](const Mouse&) { edited(); }, Cursor::Hand);
        };
    }
    y += 19 + ww + 14;
    m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    section("HSL Secondary", "", false);
    y += 39;
    m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    section("Vignette", "filter.vignette", false);
}

// ---------------------------------------------------------------- Lumetri Scopes (boards Scopes, Scopes-*)
// The engine measures (qd_render_scope "trace:...": the trace alone, its first row the top of the range) and this draws
// every line, box and number over it. The numbers used to be drawn over a picture that carried a scale of its own with
// another range, so a level read here was not the level measured.
namespace {
// What the panel shows, in m_scopeShow: one bit for each scope and the choices of the panel's menu above them.
namespace scope {
constexpr unsigned kYuv = 1, kHistogram = 2, kParade = 4, kWaveform = 8, kHls = 16, kShown = 31;
constexpr unsigned kYcShift = 8, kParadeShift = 10, kTonal = 1u << 12, kMatrixShift = 13, kClamp = 1u << 15;
constexpr unsigned field(unsigned v, unsigned shift) { return (v >> shift) & 3u; }
constexpr unsigned withField(unsigned v, unsigned shift, unsigned to) { return (v & ~(3u << shift)) | (to << shift); }

struct Cell {
    std::string trace;            // the engine's name for it
    std::string label;            // above the disc, when there are three of them
    enum Kind { Lanes, Disc, Histogram } kind;
    double low = 0, high = 100;   // percent, last row to first
};

struct Target { const char* name; double cb, cr; Color colour; };
// The primaries and secondaries at 100 % for the matrix the trace was measured with.
std::array<Target, 6> targets(unsigned matrix) {
    const double kr = matrix == 1 ? 0.299 : matrix == 2 ? 0.2627 : 0.2126, kb = matrix == 1 ? 0.114 : matrix == 2 ? 0.0593 : 0.0722;
    auto of = [=](const char* n, double r, double g, double b, std::uint32_t c) {
        const double y = kr * r + (1 - kr - kb) * g + kb * b;
        return Target{n, (b - y) / (2 * (1 - kb)), (r - y) / (2 * (1 - kr)), rgb(c)};
    };
    return {of("R", 1, 0, 0, 0xB53B36), of("Mg", 1, 0, 1, 0xA233A6), of("B", 0, 0, 1, 0x3340B0),
            of("Cy", 0, 1, 1, 0x2F98A0), of("G", 0, 1, 0, 0x2F9A45), of("Yl", 1, 1, 0, 0xA39F33)};
}
std::array<Target, 6> hlsTargets() {
    auto t = targets(0);
    const double turn[6] = {90, 30, 330, 270, 210, 150};
    for (std::size_t i = 0; i < t.size(); ++i) {
        t[i].cb = 0.5 * std::cos(turn[i] * 3.14159265 / 180);
        t[i].cr = 0.5 * std::sin(turn[i] * 3.14159265 / 180);
    }
    return t;
}
}  // namespace scope
}  // namespace

void Editor::paintScopes(const Rect& b) {
    // the source: the clip under the playhead on the topmost video track
    std::string src;
    for (auto it = m_tracks.rbegin(); it != m_tracks.rend() && src.empty(); ++it) {
        if (!it->video) continue;
        const std::size_t ti = std::size_t(m_tracks.rend() - it - 1);
        for (const auto& c : m_clips)
            if (c.track == ti && m_position >= c.start && m_position < c.start + c.duration) src = c.name;
    }
    if (!src.empty()) {
        const int f = std::max(1, int(std::lround(m_fps)));
        const long long fr = std::llround(m_position * m_fps);
        char tc[64];
        std::snprintf(tc, sizeof tc, "%02lld:%02lld:%02lld:%02lld", fr / (3600LL * f), fr / (60LL * f) % 60, fr / f % 60, fr % f);
src += " · " + std::string(tc);
    }
    const unsigned matrix = scope::field(m_scopeShow, scope::kMatrixShift), yc = scope::field(m_scopeShow, scope::kYcShift),
                   parade = scope::field(m_scopeShow, scope::kParadeShift);
    const bool tonal = m_scopeShow & scope::kTonal, clamp = m_scopeShow & scope::kClamp;
    const char* spaces[] = {"Rec. 709", "Rec. 601", "Rec. 2020"};
    m_c->fillRect(b, rgb(0x111111));

    // ---- footer: the matrix on the left; the menu, Clamp Signal and the scale on the right
    const float fy = b.bottom() - 27;
    m_c->fillRect({b.x, fy, b.w, 27}, T(C::panel));
    const std::string depth = m_scopeDepth == 8 ? "8 Bit" : "Float";
    float x = b.right() - 14;
    icon("chevron-down", {x - 10, fy + 9, 10, 10}, C::textMuted);
    x -= 14 + measure("Float", 11);
    const Rect depthBox{x - 4, fy + 3, b.right() - 6 - x, 21};
    text(depth, {x, fy + 7, measure("Float", 11) + 2, 13}, 11, C::text);
    x -= 14;
    const float clampW = measure("Clamp Signal", 11);
    x -= clampW;
    text("Clamp Signal", {x, fy + 7, clampW + 2, 13}, 11, C::textMuted);
    x -= 19;
    const Rect box{x, fy + 6.5f, 14, 14};
    if (clamp) {
        m_c->fillRoundRect(box, 3, T(C::accent));
        icon("check", {box.x + 2, box.y + 2, 10, 10}, C::onAccent);
    } else {
        m_c->strokeRoundRect(box, 3, 1.5f, T(C::textMuted));
    }
    hit({box.x - 4, fy + 3, 27 + clampW, 21}, "scope:clamp", Cursor::Hand).down = [this](const Mouse&) {
        m_scopeShow ^= scope::kClamp;
        m_host.invalidate();
    };
    const Rect wrench{box.x - 32, fy + 2.5f, 22, 22};
    if (hot("scope:menu")) m_c->fillRoundRect(wrench, 3, T(C::hoverFill));
    icon("wrench", {wrench.x + 4.5f, wrench.y + 4.5f, 13, 13}, C::textMuted);
    const std::string left = tonal && (m_scopeShow & scope::kYuv) ? "By tonal range · " + std::string(spaces[matrix]) : spaces[matrix];
    // What is measured is named beside it, when the whole name fits: the panel is clipped to its own body, so the line
    // that was meant for its title bar was never seen.
    const float room = wrench.x - b.x - 24;
    if (room > measure(left, 11)) text(left, {b.x + 12, fy + 7, room, 13}, 11, C::textMuted);
    if (const float from = measure(left, 11) + 20; !src.empty() && room - from > measure(src, 11))
        text(src, {b.x + 12 + from, fy + 7, room - from, 13}, 11, C::textFaint);
    auto openMenu = [this, matrix, yc, parade, tonal](float mx, float my, bool scaleOnly) {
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
        auto sub = [](const char* label, std::vector<MenuItem> items) {
            MenuItem it;
            it.label = label;
            it.submenu = true;
            it.items = std::move(items);
            return it;
        };
        const unsigned shown = m_scopeShow & scope::kShown;
        auto only = [&](unsigned v) { return "preset:" + std::to_string(v); };
        auto on = [&](unsigned v) { return "show:" + std::to_string(v); };
        const char* waveName[] = {"Waveform (Luma)", "", "Waveform (YC)", "Waveform (YC no Chroma)"};
        const char* paradeName[] = {"Parade (RGB)", "Parade (YUV)", "Parade (RGB-White)", "Parade (YUV-White)"};
        // HDR reads brightness in nits, which needs a sequence that is mastered in it: shown and off until there is one.
        const std::vector<MenuItem> scales = {item("8 Bit", "depth:8", m_scopeDepth == 8), item("Float", "depth:32", m_scopeDepth == 32),
                                              item("HDR", "", false, false)};
        std::vector<MenuItem> items = {
            item("Vectorscope HLS", on(scope::kHls), shown & scope::kHls), item("Vectorscope YUV", on(scope::kYuv), shown & scope::kYuv),
            item("Histogram", on(scope::kHistogram), shown & scope::kHistogram), item(paradeName[parade], on(scope::kParade), shown & scope::kParade),
            item(m_scopeWaveRgb ? "Waveform (RGB)" : waveName[yc], on(scope::kWaveform), shown & scope::kWaveform), sep,
            sub("Presets", {item("Vectorscope and Waveform", only(9), shown == 9), item("Parade and Vectorscope", only(5), shown == 5),
                            item("Parade and Waveform", only(12), shown == 12), item("All", only(15), shown == 15)}),
            sub("Waveform Type", {item("RGB", "wave:1", m_scopeWaveRgb), item("Luma", "wave:0", !m_scopeWaveRgb && yc == 0),
                                  item("YC", "wave:2", !m_scopeWaveRgb && yc == 2), item("YC no Chroma", "wave:3", !m_scopeWaveRgb && yc == 3)}),
            sub("Parade Type", {item("RGB", "parade:0", parade == 0), item("YUV", "parade:1", parade == 1),
                                item("RGB-White", "parade:2", parade == 2), item("YUV-White", "parade:3", parade == 3)}),
            sub("Vectorscope Display", {item("Normal", "tonal:0", !tonal), item("By tonal range", "tonal:1", tonal)}),
            sub("Colour Space", {item("Rec. 601", "matrix:1", matrix == 1), item("Rec. 709", "matrix:0", matrix == 0),
                                 item("Rec. 2020", "matrix:2", matrix == 2)}),
            sub("Brightness", {item("Bright", "bright:0", m_scopeBright == 0), item("Normal", "bright:1", m_scopeBright == 1),
                               item("Dimmed", "bright:2", m_scopeBright == 2)}),
            sep};
        items.insert(items.end(), scales.begin(), scales.end());
        const std::string c = menu(scaleOnly ? scales : items, mx, my);
        const auto colon = c.find(':');
        if (colon == std::string::npos) return;
        const std::string what = c.substr(0, colon);
        const unsigned v = unsigned(std::stoul(c.substr(colon + 1)));
        if (what == "show") {
            if ((m_scopeShow ^ v) & scope::kShown) m_scopeShow ^= v;  // the last one shown stays
        } else if (what == "preset") m_scopeShow = (m_scopeShow & ~scope::kShown) | v;
        else if (what == "wave") {
            m_scopeWaveRgb = v == 1;
            m_scopeShow = scope::withField(m_scopeShow, scope::kYcShift, v == 1 ? 0 : v);
        } else if (what == "parade") m_scopeShow = scope::withField(m_scopeShow, scope::kParadeShift, v);
        else if (what == "matrix") m_scopeShow = scope::withField(m_scopeShow, scope::kMatrixShift, v);
        else if (what == "tonal") m_scopeShow = v ? m_scopeShow | scope::kTonal : m_scopeShow & ~scope::kTonal;
        else if (what == "bright") m_scopeBright = int(v);
        else if (what == "depth") {
            // 8 Bit cannot hold what is outside 0..255, so choosing it clamps, as the board shows; Float keeps it.
            m_scopeDepth = int(v);
            m_scopeShow = v == 8 ? m_scopeShow | scope::kClamp : m_scopeShow & ~scope::kClamp;
        }
        m_host.invalidate();
    };
    hit(wrench, "scope:menu", Cursor::Hand).down = [openMenu, wrench](const Mouse&) { openMenu(wrench.x - 60, wrench.y, false); };
    hit(depthBox, "scope:depth", Cursor::Hand).down = [openMenu, depthBox](const Mouse&) { openMenu(depthBox.x, depthBox.y, true); };
    if (!m_project) return;

    // ---- what is shown, in the boards' order
    std::vector<scope::Cell> cells;
    const char* waves[] = {"luma", "", "yc", "yc-luma"};
    const char* parades[] = {"parade-rgb", "parade-yuv", "parade-rgb-white", "parade-yuv-white"};
    if (m_scopeShow & scope::kParade) cells.push_back({parades[parade], "", scope::Cell::Lanes});
    if (m_scopeShow & scope::kWaveform) {
        const bool luma = !m_scopeWaveRgb && yc == 0;
        cells.push_back({m_scopeWaveRgb ? "rgb" : waves[yc], "", scope::Cell::Lanes, luma ? -20.0 : 0.0, luma ? 120.0 : 100.0});
    }
    if (m_scopeShow & scope::kHistogram) cells.push_back({"histogram", "", scope::Cell::Histogram});
    if (m_scopeShow & scope::kYuv) {
        if (tonal)
            for (const auto& [t, l] : {std::pair{"vector-shadows", "Shadows"}, std::pair{"vector-midtones", "Midtones"}, std::pair{"vector-highlights", "Highlights"}})
                cells.push_back({t, l, scope::Cell::Disc});
        else cells.push_back({"vector-yuv", "", scope::Cell::Disc});
    }
    if (m_scopeShow & scope::kHls) cells.push_back({"vector-hls", tonal ? "HLS" : "", scope::Cell::Disc});

    // The grid whose cells are the largest at the shape a scope is read at (a little wider than tall).
    const Rect area{b.x + 6, b.y + 6, b.w - 12, fy - b.y - 12};
    if (area.w < 40 || area.h < 40 || cells.empty()) return;
    const float gap = 10;
    int cols = 1;
    float best = 0;
    for (int c = 1; c <= int(cells.size()); ++c) {
        const int rows = (int(cells.size()) + c - 1) / c;
        const float w = (area.w - gap * float(c - 1)) / float(c), h = (area.h - gap * float(rows - 1)) / float(rows);
        const float size = std::min(w / 1.35f, h);
        if (size > best + 0.5f) { best = size; cols = c; }
    }
    const int rows = (int(cells.size()) + cols - 1) / cols;
    const float cw = (area.w - gap * float(cols - 1)) / float(cols), ch = (area.h - gap * float(rows - 1)) / float(rows);

    // Measured again when the frame, the edit or the way it is shown changes. The frame number alone is the place on
    // the timeline, so grading the frame the playhead stands on left the scopes showing the picture before the grade.
    std::size_t key = 0;
    auto mix = [&key](std::size_t v) { key ^= v + 0x9E3779B97F4A7C15ull + (key << 6) + (key >> 2); };
    for (const std::size_t v : {std::size_t(std::llround(m_position * m_fps)), std::size_t(m_changesSinceSave), std::size_t(m_scopeShow),
                                std::size_t(m_scopeWaveRgb), std::size_t(std::lround(cw)), std::size_t(std::lround(ch)), std::size_t(m_seq)})
        mix(v);
    const long long now = static_cast<long long>(key >> 1);
    const bool again = now != m_scopeKey;
    m_scopeKey = now;
    if (m_scopes.size() != cells.size()) m_scopes.assign(cells.size(), {});
    const float dim = m_scopeBright == 0 ? 1.f : m_scopeBright == 1 ? 0.85f : 0.6f;

    // A trace runs left to right with the picture whatever the interface's direction: the mirroring stops at the cells.
    const bool mirrored = m_c->mirror();
    if (mirrored) { m_c->setMirror(false); m_mirrored = false; }
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const auto& cell = cells[i];
        Rect r{area.x + float(int(i) % cols) * (cw + gap), area.y + float(int(i) / cols) * (ch + gap), cw, ch};
        if (mirrored) r.x = m_w - r.x - r.w;
        r = {std::round(r.x), std::round(r.y), std::round(r.w), std::round(r.h)};
        // where the trace goes inside the cell
        const bool wide = r.w >= 190;
        const float labels = cell.label.empty() ? 0 : 20;
        Rect img = r;
        if (cell.kind == scope::Cell::Lanes) img = {r.x + 26, r.y + 8, r.w - (wide ? 56 : 32), r.h - 16};
        else if (cell.kind == scope::Cell::Histogram) img = {r.x + 6, r.y + 20, r.w - 26, r.h - 40};
        else {
            // The names stand outside the disc, so they never touch the boxes inside it.
            const float room = std::min(r.w, r.h - labels), side = room - (room >= 170 ? 44 : 8);
            img = {std::round(r.x + (r.w - side) / 2), std::round(r.y + labels + (r.h - labels - side) / 2), side, side};
        }
        if (img.w < 24 || img.h < 24) continue;
        const float scale = std::max(1.f, float(m_c->scale().factor()));
        const int w = int(std::lround(img.w * scale)), h = int(std::lround(img.h * scale));
        auto& sc = m_scopes[i];
        if (again || sc.w != w || sc.h != h) {
            sc.w = w;
            sc.h = h;
            sc.rgba.assign(std::size_t(w) * std::size_t(h) * 4, 0);
            const std::string name = "trace:" + cell.trace + (clamp ? ";clamp" : "") + (matrix == 1 ? ";601" : matrix == 2 ? ";2020" : "");
            if (qd_render_scope(m_project, m_seq, m_position, name.c_str(), w, h, sc.rgba.data(), w * 4) != 1) sc.rgba.clear();
        }
        // The histogram's colours are its reading, so only the traces are dimmed.
        const Color grid = rgba(0xFFFFFF1C), strong = rgba(0xFFFFFF3C), number = C::textMuted;
        if (cell.kind != scope::Cell::Disc) m_c->fillRect(r, cell.kind == scope::Cell::Histogram ? rgb(0x161616) : C::black);
        if (!sc.rgba.empty()) {
            m_c->drawImage(sc.rgba.data(), sc.w, sc.h, sc.w * 4, img);
            if (dim < 1.f && cell.kind == scope::Cell::Lanes) m_c->fillRect(img, rgba(std::uint32_t(std::lround((1 - dim) * 255))));
        } else if (cell.kind != scope::Cell::Disc) m_c->fillRect(img, C::black);

        if (cell.kind == scope::Cell::Lanes) {
            // A line every 10 %, or as many as leave the numbers apart.
            const double span = cell.high - cell.low;
            const double step = img.h / float(span / 10) >= 13 ? 10 : img.h / float(span / 20) >= 13 ? 20 : 50;
            for (double v = std::ceil(cell.low / step) * step; v <= cell.high + 0.01; v += step) {
                const float yy = std::round(img.y + float((cell.high - v) / span) * (img.h - 1));
                m_c->fillRect({img.x, yy, img.w, 1}, v == 0 || v == 100 ? strong : grid);
                text(std::to_string(int(v)), {r.x, yy - 6, 22, 12}, 9.5f, number, 400, 2, true);
                if (!wide) continue;
                char right[16];
                if (m_scopeDepth == 8) std::snprintf(right, sizeof right, "%d", int(std::lround(v * 2.55)));
                else std::snprintf(right, sizeof right, "%.1f", v / 100 + 0.0);
                text(right, {img.right() + 4, yy - 6, 26, 12}, 9.5f, number, 400, 0, true);
            }
        } else if (cell.kind == scope::Cell::Histogram) {
            m_c->fillRect({img.right() + 2, img.y, 1, img.h}, rgba(0xFFFFFF55));
            // The highest and lowest level each channel reaches, read back from the rows of the trace.
            int top[3] = {-1, -1, -1}, low[3] = {-1, -1, -1};
            for (int y = 0; y < sc.h && !sc.rgba.empty(); ++y) {
                const std::uint8_t* px = sc.rgba.data() + (std::size_t(y) * std::size_t(sc.w) + std::size_t(sc.w - 1)) * 4;
                for (int c = 0; c < 3; ++c)
                    if (px[c] >= 150) {
                        if (top[c] < 0) top[c] = y;
                        low[c] = y;
                    }
            }
            const Color colours[3] = {rgb(0xE5484D), rgb(0x3FBF4A), rgb(0x4F7BFF)};
            for (const bool atTop : {true, false}) {
                float nx = r.right() - 6;
                for (int c = 2; c >= 0; --c) {
                    const int row = atTop ? top[c] : low[c];
                    char t[16] = "—";
                    const double v = row < 0 ? 0 : 1.0 - double(row) / std::max(1, sc.h - 1);
                    if (row >= 0) std::snprintf(t, sizeof t, m_scopeDepth == 8 ? "%.0f" : "%.2f", m_scopeDepth == 8 ? v * 255 : v);
                    const float tw = measure(t, 9.5f, 400, true);
                    nx -= tw;
                    text(t, {nx, atTop ? r.y + 4 : r.bottom() - 16, tw + 2, 12}, 9.5f, colours[c], 400, 0, true);
                    nx -= 8;
                }
            }
        } else {
            const bool hls = cell.trace == "vector-hls", rings = hls || !cell.label.empty();
            if (!cell.label.empty()) text(cell.label, {r.x + 4, r.y + 3, r.w - 8, 14}, 11, C::textMuted);
            const float cx = img.x + img.w / 2, cy = img.y + img.h / 2, radius = img.w / 2, k = img.w * 0.74f;
            const bool named = std::min(r.w, r.h - labels) >= 170;
            const auto marks = hls ? scope::hlsTargets() : scope::targets(matrix);
            auto at = [&](double cb, double cr, float m) { return Canvas::Point{cx + float(cb) * k * m, cy - float(cr) * k * m}; };
            // the I and Q axes: skin lies along I, whoever's it is
            for (const double deg : {123.0, 33.0}) {
                const float dx = float(std::cos(deg * 3.14159265 / 180)) * radius, dy = float(std::sin(deg * 3.14159265 / 180)) * radius;
                if (!hls) m_c->polyline({{cx - dx, cy + dy}, {cx + dx, cy - dy}}, 1, rgba(0xFFFFFF30));
            }
            if (rings) {
                for (int ring = 1; ring <= 4; ++ring) {
                    const float rr = k * 0.125f * float(ring);
                    m_c->strokeRoundRect({cx - rr, cy - rr, rr * 2, rr * 2}, rr, 1, rgba(0xFFFFFF16));
                }
                m_c->fillRect({cx - radius + 4, std::round(cy), radius * 2 - 8, 1}, rgba(0xFFFFFF16));
                m_c->fillRect({std::round(cx), cy - radius + 4, 1, radius * 2 - 8}, rgba(0xFFFFFF16));
            } else {
                std::vector<Canvas::Point> hexagon;
                for (const auto& t : marks) hexagon.push_back(at(t.cb, t.cr, 0.75f));
                hexagon.push_back(hexagon.front());
                m_c->polyline(hexagon, 1, rgba(0xFFFFFF38));
            }
            for (const auto& t : marks) {
                const float turn = float(std::atan2(t.cr, t.cb));
                for (const auto& [m, half] : {std::pair{1.0f, radius * 0.036f}, std::pair{0.75f, radius * 0.026f}}) {
                    const Canvas::Point p = at(t.cb, t.cr, m);
                    const float ax = std::cos(turn) * half, ay = -std::sin(turn) * half;
                    m_c->polyline({{p.x + ax - ay, p.y + ay + ax}, {p.x - ax - ay, p.y - ay + ax}, {p.x - ax + ay, p.y - ay - ax},
                                   {p.x + ax + ay, p.y + ay - ax}, {p.x + ax - ay, p.y + ay + ax}}, 1, t.colour);
                }
                if (!named) continue;
                const float rr = radius + 11;
                text(t.name, {cx + std::cos(turn) * rr - 12, cy - std::sin(turn) * rr - 7, 24, 14}, 10.5f, C::textMuted, 400, 1);
            }
            if (!hls && named)
                for (const auto& [name, deg] : {std::pair{"Q", 33.0}, std::pair{"-I", 303.0}}) {
                    const double a = deg * 3.14159265 / 180;
                    text(name, {cx + float(std::cos(a)) * (radius + 11) - 12, cy - float(std::sin(a)) * (radius + 11) - 7, 24, 14}, 10.5f, C::textMuted, 400, 1);
                }
        }
    }
    if (mirrored) { m_c->setMirror(true); m_mirrored = true; }
}

// ---------------------------------------------------------------- Audio Track Mixer (board Audio, top left)
void Editor::paintAudioMixer(const Rect& b) {
    if (!m_project) return;
    text("Read", {b.right() - 40, b.y - 22, 30, 13}, 11, C::textFaint);
    std::vector<std::size_t> audio;
    for (std::size_t i = 0; i < m_tracks.size(); ++i)
        if (!m_tracks[i].video) audio.push_back(i);
    const float cw = 102, gap = 3.5f;
    float x = b.x + 6;
    auto strip = [&](const std::string& label, std::size_t ti, bool master) {
        const Rect s{x, b.y + 6, cw, b.h - 12};
        m_c->fillRoundRect(s, 4, T(master ? rgb(0x262626) : rgb(0x222222)));
        const TrackView* t = master ? nullptr : &m_tracks[ti];
        if (t && t->colour) m_c->fillRect({s.x, s.y, s.w, 4}, T(kLabels[std::size_t(std::min<int>(t->colour, int(std::size(kLabels))) - 1)].clip));  // the track's colour
        // pan knob (0 = centre)
        const double pan = t ? t->pan : 0;
        const float kx = s.x + cw / 2, ky = s.y + 70;
        m_c->strokeRoundRect({kx - 14, ky - 14, 28, 28}, 14, 2, T(C::sliderTrack));
        const double ang = (-90 + pan * 135) * 3.14159265 / 180;
        m_c->line({kx, ky}, {kx + float(std::cos(ang)) * 12, ky + float(std::sin(ang)) * 12}, 2, T(C::text));
        char pv[16];
        std::snprintf(pv, sizeof pv, "%.0f", pan * 100);
        text(pv, {s.x, ky + 17, cw, 12}, 10, C::textMuted, 400, 1);
        if (t)
            hit({kx - 16, ky - 16, 32, 32}, "mix:pan:" + label, Cursor::SizeWE).down = [this, ti, pan](const Mouse& m) {
                const float x0 = m.x;
                startDrag([this, ti, pan, x0](const Mouse& mm) {
                    const double v = std::clamp(pan + (mm.x - x0) / 100.0, -1.0, 1.0);
                    qd_track_set_level(m_project, m_seq, m_tracks[ti].id, "pan", v);
                    m_tracks[ti].pan = v;
                }, [this](const Mouse&) { edited(); }, Cursor::SizeWE);
            };
        // M S R
        const float by = ky + 34;
        auto btn = [&](const char* l, float bx, bool on, Color onc, std::function<void()> act) {
            const Rect r{bx, by, 16, 16};
            if (on) m_c->fillRoundRect(r, 3, T(onc));
            else m_c->strokeRoundRect(r, 3, 1, T(C::trackSplit));
            text(l, r, 9.5f, on ? C::onAccent : C::textMuted, 600, 1);
            if (act) hit(r, std::string("mix:") + l + label).down = [act](const Mouse&) { act(); };
        };
        if (t) {
            btn("M", kx - 26, t->muted, C::accent, [this, ti] { qd_track_set(m_project, m_seq, m_tracks[ti].id, "muted", m_tracks[ti].muted ? 0 : 1); edited(); });
            btn("S", kx - 8, t->solo, C::peak, [this, ti] {
                m_tracks[ti].solo = !m_tracks[ti].solo;
                qd_track_set(m_project, m_seq, m_tracks[ti].id, "solo", m_tracks[ti].solo ? 1 : 0);
                edited();
            });
            btn("R", kx + 10, false, C::renderRed, nullptr);
        }
        // fader: +6 dB at the top to -inf at the bottom (shown to -60)
        const float ft = by + 30, fb = s.bottom() - 52;
        m_c->fillRect({kx - 1, ft, 2, fb - ft}, T(C::sliderTrack));
        const double db = t ? t->volumeDb : 0;
        auto yOf = [&](double d) { return ft + float(std::clamp((6 - d) / 66.0, 0.0, 1.0)) * (fb - ft); };
        m_c->fillRect({kx - 6, yOf(0), 12, 1}, T(C::textFaint));
        const float fy = yOf(db);
        m_c->fillRoundRect({kx - 9.5f, fy - 5, 19, 10}, 2, T(C::text));
        char dv[16];
        std::snprintf(dv, sizeof dv, "%.1f", db);
        text(dv, {s.x, fb + 8, cw, 13}, 10.5f, C::accent, 400, 1);
        if (t)
            hit({kx - 14, ft - 6, 28, fb - ft + 12}, "mix:fader:" + label, Cursor::SizeNS).down = [this, ti, ft, fb](const Mouse& m) {
                auto set = [this, ti, ft, fb](const Mouse& mm) {
                    const double v = 6 - std::clamp(double(mm.y - ft) / (fb - ft), 0.0, 1.0) * 66;
                    qd_track_set_level(m_project, m_seq, m_tracks[ti].id, "volume", v);
                    m_tracks[ti].volumeDb = v;
                };
                set(m);
                startDrag(set, [this](const Mouse&) { edited(); }, Cursor::SizeNS);
            };
        // name in the track's label colour
        const Color nc = master ? C::sliderTrack : (ti % 2 ? rgb(0x1F9E78) : rgb(0x2F86CF));
        m_c->fillRoundRect({s.x + 4, s.bottom() - 24, cw - 8, 18}, 3, T(nc));
        text(label, {s.x + 4, s.bottom() - 24, cw - 8, 18}, 10.5f, C::white, 600, 1);
        x += cw + gap;
    };
    for (std::size_t i = 0; i < audio.size(); ++i) {
        if (x + cw > b.right() - cw - 6) break;
        strip("Audio " + std::to_string(i + 1), audio[i], false);
    }
    x = std::max(x, b.right() - cw - 6);
    strip("Mix", 0, true);
}

// ---------------------------------------------------------------- Essential Sound (board Audio, right column)
void Editor::paintEssentialSound(const Rect& b) {
    if (m_clipInfo.isNull() || !m_clipInfo.isObject()) {
        text("Select an audio clip", {b.x, b.y + 80, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    const qd_id clip = idOf(m_clipInfo.at("id"));
    std::size_t trackIdx = 0;
    for (const auto& c : m_clips)
        if (c.id == clip) trackIdx = c.track;
    const qd_id track = m_tracks.empty() ? 0 : m_tracks[trackIdx].id;
    text(m_clipInfo.at("name").asString(), {b.x + 10, b.y + 9, b.w - 60, 14}, 12, C::textStrong);
    // The kind of sound (Dialogue, Music, SFX, Ambience): what the repair offers.
    float tx = b.x + 10;
    const char* kinds[] = {"Dialogue", "Music", "SFX", "Ambience"};
    const float tw = (b.w - 20 - 12) / 4;
    for (int i = 0; i < 4; ++i) {
        const bool on = m_soundKind == i;
        const Rect r{tx, b.y + 32, tw, 26};
        m_c->fillRoundRect(r, 4, T(on ? C::accent : C::control));
        text(kinds[i], r, 11.5f, on ? C::onAccent : C::text, on ? 600 : 400, 1);
        hit(r, std::string("es:kind:") + kinds[i]).down = [this, i](const Mouse&) { m_soundKind = i; };
        tx += tw + 4;
    }
    m_c->fillRect({b.x, b.y + 98, b.w, 1}, T(C::barBorder));
    float y = b.y + 99;
    // The effect's params by value, not a pointer into m_clipInfo. The pointer was safe only because the caller read
    // it before anything could re-read the clip; every setter in this panel calls reloadClip(), which replaces
    // m_clipInfo, and a pointer taken before that read freed memory after it - the same shape that killed the
    // Properties panel. A copy cannot go stale, and it is a handful of numbers.
    auto findFx = [&](const std::string& type) -> std::pair<qd_id, Json> {
        for (const auto& fx : m_clipInfo.at("audioEffects").asArray())
            if (fx.at("type").asString() == type)
                return {idOf(fx.at("id")), fx.contains("params") ? fx.at("params") : Json()};
        return {0, Json()};
    };
    auto sectionHead = [&](const char* title, bool on) {
        text(title, {b.x + 27, y + 11, b.w - 70, 14}, 12, C::textStrong, 600);
        if (on) {
            m_c->fillRoundRect({b.right() - 24, y + 11, 14, 14}, 3, T(C::accent));
            icon("check", {b.right() - 22, y + 13, 10, 10}, C::onAccent);
        } else {
            m_c->strokeRoundRect({b.right() - 24, y + 11, 14, 14}, 3, 1.5f, T(C::textFaint));
        }
    };
    // Loudness: measure the clip's span and match the sequence to -23..-14 LUFS by the clip's level.
    sectionHead("Loudness", true);
    y += 34;
    dialogButton("es:match", {b.x + 10, y, 89, 24}, "Auto-Match", true, [this, clip] {
        const double start = m_clipInfo.at("start").asNumber(), dur = m_clipInfo.at("duration").asNumber();
        qd_loudness l{};
        if (qd_sequence_measure_loudness(m_project, m_seq, start, start + dur, &l) != 1 || l.integrated < -70) {
            m_host.ask("Loudness", "The clip's loudness could not be measured.", 1);
            return;
        }
        const double target = m_soundKind == 0 ? -14.0 : -18.0;  // dialogue louder than the bed
        const double gain = std::clamp(m_clipInfo.at("volumeDb").asNumber() + (target - l.integrated), -40.0, 15.0);
        addVolume(clip, gain - m_clipInfo.at("volumeDb").asNumber());
        m_lastLufs = target;
        reloadClip();
        edited();
    });
    char lufs[32];
    if (m_lastLufs > -99) std::snprintf(lufs, sizeof lufs, "%.1f LUFS", m_lastLufs);
    else std::snprintf(lufs, sizeof lufs, "—");
    text(lufs, {b.x + 107, y + 5, 120, 13}, 11, C::textMuted);
    y += 33;
    m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    // Repair: each a real audio effect on the clip (added when moved off zero).
    auto fxSlider = [&](const char* label, const std::string& type, const char* key, double lo, double hi, double def, const char* fmt, bool available) {
        const auto [fid, params] = findFx(type);
        const double v = params.isObject() && params.contains(key) ? params.at(key).asNumber() : def;
        char shown[32];
        std::snprintf(shown, sizeof shown, fmt, v);
        sliderRow("es:" + type + key, {b.x + 10, y, b.w - 20, 22}, label, v, lo, hi, shown,
                  [this, type, key, track, clip](double x) {
                      qd_id id = 0;
                      for (const auto& fx : m_clipInfo.at("audioEffects").asArray())
                          if (fx.at("type").asString() == type) id = idOf(fx.at("id"));
                      if (!id) id = qd_audio_effect_add(m_project, m_seq, track, clip, type.c_str());
                      if (id) qd_audio_effect_set(m_project, m_seq, track, clip, id, key, x, -1);
                      reloadClip();
                  },
                  [this] { edited(); }, available, b.x + 114, 82);
        y += 28;
    };
    sectionHead("Repair", !m_clipInfo.at("audioEffects").asArray().empty());
    y += 39;
    fxSlider("Reduce Noise", "", "amount", 0, 10, 0, "%.1f", false);
    fxSlider("Reduce Rumble", "afx.highpass", "frequency", 20, 300, 20, "%.0f Hz", true);
    fxSlider("DeHum", "afx.hum_remover", "frequency", 50, 60, 50, "%.0f Hz", true);
    fxSlider("DeEss", "afx.deesser", "threshold", -60, 0, -30, "%.1f dB", true);
    fxSlider("Reduce Reverb", "", "amount", 0, 10, 0, "%.1f", false);
    m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    sectionHead("Clarity", false);
    y += 39;
    fxSlider("Dynamics", "afx.compressor", "ratio", 1, 20, 1, "%.1f", true);
    text("EQ", {b.x + 10, y, 100, 14}, 12, C::textMuted);
    int eq = 0;
    choiceField("es:eq", {b.x + 114, y - 5, b.w - 124, 24}, {"(None)"}, eq, [](int) {});
    y += 28;
    fxSlider("Enhance Speech", "", "amount", 0, 100, 0, "%.0f %%", false);
    m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    sectionHead("Creative", false);
    y += 39;
    m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    sectionHead("Clip Volume", true);
    y += 39;
    const double db = m_clipInfo.at("volumeDb").asNumber();
    char dv[32];
    std::snprintf(dv, sizeof dv, "%.1f dB", db);
    sliderRow("es:level", {b.x + 10, y, b.w - 20, 22}, "Level", db, -40, 15, dv,
              [this, clip](double v) {
                  setVolumeHere(clip, v);
                  reloadClip();
              },
              [this] { edited(); }, true, b.x + 114, 82);
}

}  // namespace fd
