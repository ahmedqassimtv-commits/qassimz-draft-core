// FilmDraft Pro 2027 - the sound effects that are read as a line over the pitches: the parametric equalizer, the notches,
// the classic filters, the drawn filter and the mastering chain. The line is worked out by the same sections the sound
// runs through (qd/audio/FilterDesign.h), over the spectrum of what is heard at the playhead.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "AudioFxRows.h"
#include "Editor.h"
#include "Style.h"
#include "qd/audio/FilterDesign.h"

namespace fd {
using namespace draftui;

namespace {
constexpr double kRate = 48000;  // what a sequence is mixed at
const audiofx::Limits kPitch{20, 20000, "Hz"};

std::string pitch(double hz) {
    char s[24];
    if (hz >= 1000) std::snprintf(s, sizeof s, "%gk", hz / 1000);
    else std::snprintf(s, sizeof s, "%g", hz);
    return s;
}
}  // namespace

// The least a window needs across and down for what it holds.
std::pair<float, float> Editor::soundWindowRoom(const std::string& type) {
    if (type == "afx.parametric_eq") return {720, 480};
    if (type == "afx.notch_filter") return {620, 430};
    if (type == "afx.graphic_eq20") return {760, 320};
    if (type == "afx.graphic_eq30") return {980, 320};
    if (type == "afx.scientific_filter") return {560, 520};
    if (type == "afx.fft_filter") return {560, 380};
    if (type == "afx.mastering") return {620, 620};
    if (type == "afx.loudness_meter") return {520, 396};
    if (type == "afx.multiband_compressor") return {560, 612};
    if (type == "afx.dynamics_processing") return {480, 522};
    if (type == "afx.analog_delay") return {460, 372};
    if (type == "afx.graphic_eq" || type == "afx.hard_limiter") return {460, 326};
    return {460, 0};
}

// The grid, the sound under it and the line. Hands back where things stand on it.
Editor::PitchGraph Editor::paintPitchGraph(const SoundView& v, const Rect& r, double lo, double hi, const std::function<double(double)>& level) {
    m_c->fillRoundRect(r, 4, T(C::field));
    PitchGraph g{{r.x + 34, r.y + 10, r.w - 46, r.h - 32}, lo, hi};
    const Rect& in = g.in;
    const double span = hi - lo;
    double step = 1;
    for (const double s : {1.0, 2.0, 3.0, 6.0, 10.0, 12.0, 20.0, 24.0, 40.0})
        if (step = s; s / span * in.h >= 17) break;
    for (double d = std::ceil(lo / step) * step; d <= hi + 1e-6; d += step) {
        m_c->fillRect({in.x, std::round(g.y(d)), in.w, 1}, T(d == 0 ? C::rulerMajor : C::rulerMinor));
        text(pitch(d), {r.x + 2, g.y(d) - 6, 27, 11}, 9, C::textFaint, 400, 2, true);
    }
    float last = -100;
    for (const double f : {20, 30, 40, 50, 60, 80, 100, 200, 300, 400, 500, 600, 800, 1000, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 20000}) {
        const float x = g.x(f);
        m_c->fillRect({std::round(x), in.y, 1, in.h}, T(C::rulerMinor));
        if (x - last < 34) continue;
        last = x;
        text(pitch(f), {x - 20, in.bottom() + 6, 40, 11}, 9, C::textFaint, 400, 1, true);
    }
    m_c->pushClip(in);
    if (const std::vector<float>& db = soundSpectrum(v, true); !db.empty()) {
        std::vector<Canvas::Point> hill{{in.x, in.bottom()}};
        for (std::size_t i = 0; i < db.size(); ++i)
            hill.push_back({in.x + (float(i) + 0.5f) / float(db.size()) * in.w, in.bottom() - std::clamp((db[i] + 96) / 96, 0.f, 1.f) * in.h});
        hill.push_back({in.right(), in.bottom()});
        const Color c = T(C::accent);
        m_c->fillPolygon(hill, Color{(c.rgba & 0xFFFFFF00u) | 0x24u});
    }
    if (level) {
        std::vector<Canvas::Point> way;
        for (float x = 0; x <= in.w; x += 2) way.push_back({in.x + x, g.y(std::clamp(level(audiofx::fromSlider(x / in.w, kPitch)), lo - 40, hi + 40))});
        m_c->polyline(way, 2, T(v.on ? C::accent : C::textMuted));
    }
    m_c->popClip();
    return g;
}

float Editor::PitchGraph::x(double hz) const { return in.x + float(audiofx::toSlider(hz, kPitch)) * in.w; }
float Editor::PitchGraph::y(double db) const { return in.y + float((hi - db) / (hi - lo)) * in.h; }
double Editor::PitchGraph::hz(float at) const { return audiofx::fromSlider((at - in.x) / in.w, kPitch); }
double Editor::PitchGraph::db(float at) const { return hi - std::clamp((at - in.y) / in.h, 0.f, 1.f) * (hi - lo); }

// A place on the line that is pulled: along for the pitch, up and down for the level, the wheel for how wide it is.
void Editor::pitchNode(const SoundView& v, const PitchGraph& g, const std::string& name, const std::string& hz, const std::string& gain, const std::string& width, bool on) {
    if (!on) return;
    const std::string id = "sw:" + std::to_string(v.effect) + ":node:" + name;
    const double at = v.params.at(hz).value, level = gain.empty() ? 0 : v.params.at(gain).value;
    const Rect n{g.x(at) - 9, std::clamp(g.y(level), g.in.y, g.in.bottom()) - 9, 18, 18};
    m_c->fillRoundRect(n, 9, T(lit(id, C::accent, C::controlRaised)));
    m_c->strokeRoundRect(n, 9, 1.2f, T(C::text));
    text(name, {n.x, n.y + 2, n.w, 13}, 10, hot(id) ? C::onAccent : C::textStrong, 700, 1);
    auto& h = hit({n.x - 2, n.y - 2, 22, 22}, id, Cursor::Hand);
    h.down = [this, v, g, hz, gain](const Mouse& m) {
        const double hz0 = v.params.at(hz).value, level0 = gain.empty() ? 0 : v.params.at(gain).value;
        startDrag([this, v, g, hz, gain, ox = m.x - g.x(hz0), oy = m.y - g.y(level0)](const Mouse& mm) {
            const auto& f = v.params.at(hz).limits;
            sendSound(v, hz, std::clamp(g.hz(mm.x - ox), f.lo, f.hi));
            if (gain.empty()) return;
            const auto& l = v.params.at(gain).limits;
            const double to = std::clamp(g.db(mm.y - oy), l.lo, l.hi);
            sendSound(v, gain, std::fabs(g.y(to) - g.y(0)) < 3 ? std::clamp(0.0, l.lo, l.hi) : to);
        }, [this](const Mouse&) { edited(); }, Cursor::Hand);
    };
    if (!gain.empty()) h.dbl = [this, v, gain](const Mouse&) {
        sendSound(v, gain, v.params.at(gain).first);
        edited();
    };
    if (!width.empty()) h.wheel = [this, v, width](float notches, unsigned) {
        const auto& p = v.params.at(width);
        sendSound(v, width, std::clamp(p.value * std::pow(1.15, double(notches)), p.limits.lo, p.limits.hi));
        edited();
    };
}

// One column of the table under a graph: a figure for each row, and the switch that lights when the band is in.
void Editor::bandColumn(const SoundView& v, const Rect& r, const std::string& name, const std::array<std::string, 3>& keys, const std::string& on) {
    const std::string sid = "sw:" + std::to_string(v.effect) + ":";
    const bool live = v.params.at(on).value > 0.5;
    const Rect tab{r.x + 3, r.y, r.w - 6, 20};
    if (live) m_c->fillRoundRect(tab, 3, T(C::accent));
    else m_c->strokeRoundRect(tab, 3, 1, T(C::fieldRing));
    text(name, {tab.x, tab.y + 3, tab.w, 14}, 12, live ? C::onAccent : C::textMuted, 700, 1);
    hit(tab, sid + on, Cursor::Hand).down = [this, v, on, live](const Mouse&) {
        sendSound(v, on, live ? 0 : 1);
        edited();
    };
    float y = r.y + 36;
    for (const std::string& key : keys) {
        if (!key.empty()) {
            const SoundParam& p = v.params.at(key);
            const audiofx::Limits l = p.limits;
            const bool whole = l.unit == "Hz", steps = l.hi - l.lo == 3;
            const double shown = whole ? std::round(p.value) : steps ? std::round(p.value) * 12 : std::round(p.value * 100) / 100;
            char s[24];
            std::snprintf(s, sizeof s, whole || steps ? "%.0f" : "%.2f", std::fabs(shown));
            m_fineValue = !whole && !steps;
            valueCell(sid + key + ":v", r.x + (r.w - measure(s, 12, 400, true)) / 2, y, shown, "", steps ? 12 : l.lo, steps ? 48 : l.hi, whole ? std::max(1.0, p.value / 120) : steps ? 0.4 : (l.hi - l.lo) / 400, live,
                      [this, v, key, steps](double x) { sendSound(v, key, steps ? std::round(x / 12) : x); });
            m_fineValue = false;
        }
        y += 24;
    }
}

void Editor::paintParametricEq(const SoundView& v, const Rect& r) {
    const auto get = [&v](const std::string& k) { return float(v.params.at(k).value); };
    const auto sections = qd::audio::parametricSections(get, kRate);
    const std::string sid = "sw:" + std::to_string(v.effect);
    const bool wide = prefBool("Sound", "Equalizer Range 96", false);
    constexpr float kTable = 128, kSide = 62;
    const Rect area{r.x + kSide, r.y, r.w - kSide, std::max(140.f, r.h - kTable - 14)};
    const double most = wide ? 48 : 24;
    const PitchGraph g = paintPitchGraph(v, area, -most, most, [&](double hz) { return qd::audio::gainDb(sections, hz, kRate); });
    // The level of the whole, down the side.
    {
        const SoundParam& p = v.params.at("output");
        const audiofx::Limits l = p.limits;
        const float x = r.x + 22, top = area.y + 26, high = area.h - 60;
        const auto yOf = [&](double d) { return top + float(1 - audiofx::toSlider(d, l)) * high; };
        text("Gain", {r.x, area.y + 2, 44, 13}, 11, C::textMuted, 400, 1);
        m_c->fillRoundRect({x - 1.5f, top, 3, high}, 1.5f, T(C::sliderTrack));
        m_c->fillRect({x - 7, std::round(yOf(0)), 14, 1}, T(C::rulerMajor));
        const std::string id = sid + ":output";
        m_c->fillRoundRect({x - 10, yOf(p.value) - 6, 20, 12}, 3, T(lit(id, C::textStrong, C::text)));
        auto& h = hit({x - 14, top - 8, 28, high + 16}, id, Cursor::SizeNS);
        h.down = [this, v, l, top, high](const Mouse& m) {
            const auto set = [this, v, l, top, high](const Mouse& mm) {
                const double to = audiofx::fromSlider(1 - (mm.y - top) / high, l);
                sendSound(v, "output", std::fabs(to) < 0.4 ? 0 : to);
            };
            startDrag(set, [this](const Mouse&) { edited(); }, Cursor::SizeNS);
            set(m);
        };
        h.dbl = [this, v](const Mouse&) { sendSound(v, "output", 0); edited(); };
        const double shown = std::round(p.value * 10) / 10;
        char s[16];
        std::snprintf(s, sizeof s, "%g", shown);
        valueCell(id + ":v", x - measure(s + std::string(" dB"), 12) / 2, top + high + 20, shown, "dB", l.lo, l.hi, 0.1, true, [this, v](double to) { sendSound(v, "output", to); });
    }
    const auto on = [&](const char* k) { return get(k) > 0.5f; };
    pitchNode(v, g, "HP", "hpFreq", "", "", on("hp_on"));
    pitchNode(v, g, "LP", "lpFreq", "", "", on("lp_on"));
    pitchNode(v, g, "L", "lowFreq", "lowGain", "", on("low_on"));
    pitchNode(v, g, "H", "highFreq", "highGain", "", on("high_on"));
    for (int i = 1; i <= 5; ++i) {
        const std::string n = "p" + std::to_string(i);
        pitchNode(v, g, std::to_string(i), n + "Freq", n + "Gain", n + "Q", on((n + "_on").c_str()));
    }
    // The table: from the low end to the high one.
    const float ty = area.bottom() + 14, each = (r.w - kSide) / 9;
    for (const auto& [i, label] : {std::pair{0, "Frequency"}, std::pair{1, "Gain"}, std::pair{2, "Q / Width"}}) text(label, {r.x, ty + 29 + float(i) * 24, kSide, 14}, 11, C::textMuted);
    float x = r.x + kSide;
    const auto column = [&](const char* name, std::array<std::string, 3> keys, const char* sw) {
        bandColumn(v, {x, ty, each, 100}, name, keys, sw);
        x += each;
    };
    column("HP", {"hpFreq", "hpSlope", ""}, "hp_on");
    column("L", {"lowFreq", "lowGain", ""}, "low_on");
    for (int i = 1; i <= 5; ++i) {
        const std::string n = "p" + std::to_string(i);
        bandColumn(v, {x, ty, each, 100}, std::to_string(i), {n + "Freq", n + "Gain", n + "Q"}, n + "_on");
        x += each;
    }
    column("H", {"highFreq", "highGain", ""}, "high_on");
    column("LP", {"lpFreq", "lpSlope", ""}, "lp_on");
    const float ry = ty + 110;
    text("Range:", {r.x, ry, kSide, 14}, 11, C::textMuted);
    for (const bool big : {false, true})
        soundRadio(sid + (big ? ":range96" : ":range30"), r.x + kSide + (big ? 90.f : 4.f), ry, wide == big, big ? "96 dB" : "48 dB", [this, big] {
            m_prefs[prefKey("Sound", "Equalizer Range 96")] = big;
            savePrefs();
        });
}

void Editor::paintNotches(const SoundView& v, const Rect& r) {
    const auto get = [&v](const std::string& k) { return float(v.params.at(k).value); };
    const auto sections = qd::audio::notchSections(get, kRate);
    const Rect area{r.x, r.y, r.w, std::max(140.f, r.h - 168)};
    const PitchGraph g = paintPitchGraph(v, area, -60, 6, [&](double hz) { return qd::audio::gainDb(sections, hz, kRate); });
    const float ty = area.bottom() + 14, side = 72, each = (r.w - side) / float(qd::audio::kNotches);
    text("Frequency", {r.x, ty + 29, side, 14}, 11, C::textMuted);
    text("Gain", {r.x, ty + 53, side, 14}, 11, C::textMuted);
    for (int i = 1; i <= qd::audio::kNotches; ++i) {
        const std::string n = "n" + std::to_string(i);
        pitchNode(v, g, std::to_string(i), n + "Freq", n + "Gain", "", get(n + "_on") > 0.5f);
        bandColumn(v, {r.x + side + each * float(i - 1), ty, each, 80}, std::to_string(i), {n + "Freq", n + "Gain", ""}, n + "_on");
    }
    int width = int(std::lround(get("width")));
    text("Notch Width", {r.x, ty + 86, 90, 14}, 12, C::text);
    choiceField("sw:" + std::to_string(v.effect) + ":width", {r.x + 96, ty + 81, 150, 24}, {"Narrow", "Very Narrow", "Super Narrow"}, width, [this, v](int i) {
        sendSound(v, "width", i);
        edited();
    });
    soundSlider(v, "output", shownText("Gain"), {r.x, ty + 114, r.w, 40});
}

void Editor::paintScientific(const SoundView& v, const Rect& r) {
    const auto get = [&v](const std::string& k) { return float(v.params.at(k).value); };
    const auto sections = qd::audio::scientificSections(get, kRate);
    const std::string sid = "sw:" + std::to_string(v.effect);
    int family = int(std::lround(get("family"))), mode = int(std::lround(get("mode")));
    const bool band = mode >= 2;
    const Rect area{r.x, r.y, r.w, std::max(130.f, r.h - 40 - 5 * 46)};
    const PitchGraph g = paintPitchGraph(v, area, -90, 6, [&](double hz) { return qd::audio::gainDb(sections, hz, kRate) + get("output"); });
    pitchNode(v, g, band ? "1" : "C", "cutoff", "", "", true);
    if (band) pitchNode(v, g, "2", "highCutoff", "", "", true);
    float y = area.bottom() + 12;
    const float half = r.w / 2;
    text("Types:", {r.x, y + 5, 50, 14}, 12, C::text);
    choiceField(sid + ":family", {r.x + 54, y, half - 70, 24}, {"Bessel", "Butterworth", "Chebyshev", "Chebyshev 2"}, family, [this, v](int i) { sendSound(v, "family", i); edited(); });
    text("Modes:", {r.x + half, y + 5, 50, 14}, 12, C::text);
    choiceField(sid + ":mode", {r.x + half + 54, y, half - 54, 24}, {"Low Pass", "High Pass", "Band Pass", "Band Stop"}, mode, [this, v](int i) { sendSound(v, "mode", i); edited(); });
    y += 36;
    const auto row = [&](const char* key, const char* label) {
        soundSlider(v, key, shownText(label), {r.x, y, r.w, 40});
        y += 46;
    };
    row("cutoff", "Cutoff");
    if (band) row("highCutoff", "High Cut");
    row("order", "Order");
    if (family == 2) row("ripple", "Pass Ripple");
    if (family == 3) row("attenuation", "Stop Attenuation");
    row("output", "Master Gain");
}

// The line is drawn by hand: a double-click puts a point, a point is pulled, Delete Point takes the chosen one away.
void Editor::paintFftFilter(const SoundView& v, const Rect& r) {
    using Points = std::vector<qd::audio::CurvePoint>;
    constexpr std::size_t kMost = 8;
    const std::string sid = "sw:" + std::to_string(v.effect);
    const auto get = [&v](const std::string& k) { return v.params.at(k).value; };
    Points points(std::clamp<std::size_t>(std::size_t(std::lround(get("points"))), 2, kMost));
    for (std::size_t i = 0; i < points.size(); ++i) points[i] = {float(get("p" + std::to_string(i + 1) + "_hz")), float(get("p" + std::to_string(i + 1) + "_db"))};
    std::ranges::stable_sort(points, {}, &qd::audio::CurvePoint::hz);
    const auto put = [this, v](const Points& now) {
        const Step one(*this);
        for (std::size_t i = 0; i < kMost; ++i) {
            const auto& p = now[std::min(i, now.size() - 1)];
            const std::string n = "p" + std::to_string(i + 1);
            if (v.params.at(n + "_hz").value != double(p.hz)) sendSound(v, n + "_hz", p.hz);
            if (v.params.at(n + "_db").value != double(p.db)) sendSound(v, n + "_db", p.db);
        }
        if (std::size_t(std::lround(v.params.at("points").value)) != now.size()) sendSound(v, "points", double(now.size()));
    };
    const bool spline = get("spline") > 0.5;
    const Rect area{r.x, r.y, r.w, std::max(150.f, r.h - 44)};
    int& chosen = m_soundPoint[v.effect];
    chosen = std::clamp(chosen, 0, int(points.size()) - 1);
    const PitchGraph g = paintPitchGraph(v, area, -60, 24, [&](double hz) { return double(qd::audio::drawnDb(points, float(hz), spline)); });
    hit(g.in, sid + ":graph").dbl = [this, points, put, g, effect = v.effect](const Mouse& m) {
        if (points.size() >= kMost) return say(shownText("It holds eight points at most."));
        Points now = points;
        const float at = float(g.hz(m.x));
        const auto place = std::ranges::upper_bound(now, at, {}, &qd::audio::CurvePoint::hz);
        m_soundPoint[effect] = int(place - now.begin());
        now.insert(place, {at, float(g.db(m.y))});
        put(now);
        edited();
    };
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float cx = g.x(points[i].hz), cy = std::clamp(g.y(points[i].db), g.in.y, g.in.bottom());
        const std::string id = sid + ":point" + std::to_string(i);
        m_c->fillRoundRect({cx - 5, cy - 5, 10, 10}, 5, T(int(i) == chosen ? Ink(C::accent) : lit(id, C::accent, C::panel)));
        m_c->strokeRoundRect({cx - 5, cy - 5, 10, 10}, 5, 1.5f, T(C::text));
        const float left = i ? points[i - 1].hz * 1.02f : 20.f, right = i + 1 < points.size() ? points[i + 1].hz / 1.02f : 20000.f;
        hit({cx - 9, cy - 9, 18, 18}, id, Cursor::Hand).down = [this, points, put, g, i, left, right, effect = v.effect](const Mouse&) {
            m_soundPoint[effect] = int(i);
            startDrag([points, put, g, i, left, right](const Mouse& m) {
                Points now = points;
                const bool end = i == 0 || i + 1 == now.size();  // the two ends stay at the ends
                now[i] = {end ? now[i].hz : std::clamp(float(g.hz(m.x)), left, std::max(left, right)), float(g.db(m.y))};
                if (std::fabs(now[i].db) < 0.8f) now[i].db = 0;
                put(now);
            }, [this](const Mouse&) { edited(); }, Cursor::Hand);
        };
    }
    const float y = area.bottom() + 14;
    soundSwitch(v, "spline", shownText("Spline Curves"), r.x, y + 4);
    const bool can = chosen > 0 && chosen + 1 < int(points.size());
    iconButton(sid + ":less", "minus", {r.x + 132, y, 26, 24}, 12, can ? C::text : C::textOff, can ? std::function<void()>([this, points, put, at = chosen] {
        Points now = points;
        now.erase(now.begin() + at);
        put(now);
        edited();
    }) : nullptr);
    m_nextHits.back().tip = shownText("Delete Point");
    iconButton(sid + ":reset", "undo", {r.x + 162, y, 26, 24}, 12, C::text, [this, put] {
        put({{20, 0}, {20000, 0}});
        edited();
    });
    m_nextHits.back().tip = shownText("Reset");
    int size = int(std::lround(get("size")));
    text("FFT Size", {r.right() - 190, y + 5, 80, 14}, 12, C::textMuted, 400, 2);
    choiceField(sid + ":size", {r.right() - 100, y, 100, 24}, {"1024", "2048", "4096", "8192", "16384"}, size, [this, v](int i) { sendSound(v, "size", i); edited(); });
}

void Editor::paintMastering(const SoundView& v, const Rect& r) {
    using namespace qd::audio;
    const auto get = [&v](const std::string& k) { return v.params.at(k).value; };
    const std::string sid = "sw:" + std::to_string(v.effect);
    Sections eq;
    if (get("low_on") > 0.5) eq.push_back(band(Shape::LowShelf, get("lowFreq"), 0.707, get("lowGain"), kRate));
    if (get("peak_on") > 0.5) eq.push_back(band(Shape::Peak, get("peakFreq"), get("peakQ"), get("peakGain"), kRate));
    if (get("high_on") > 0.5) eq.push_back(band(Shape::HighShelf, get("highFreq"), 0.707, get("highGain"), kRate));
    text("Equalizer", {r.x, r.y, 140, 14}, 12, C::textStrong, 600);
    float sx = r.x + 130;
    for (const auto& [key, label] : {std::pair{"low_on", "Low Shelf Enable"}, std::pair{"peak_on", "Peaking Enable"}, std::pair{"high_on", "High Shelf Enable"}}) {
        soundSwitch(v, key, shownText(label), sx, r.y - 2);
        sx += measure(label, 12) + 42;
    }
    const Rect area{r.x, r.y + 22, r.w, std::max(150.f, r.h - 22 - 6 * 46 - 40)};
    const PitchGraph g = paintPitchGraph(v, area, -18, 18, [&](double hz) { return gainDb(eq, hz, kRate); });
    pitchNode(v, g, "L", "lowFreq", "lowGain", "", get("low_on") > 0.5);
    pitchNode(v, g, "P", "peakFreq", "peakGain", "peakQ", get("peak_on") > 0.5);
    pitchNode(v, g, "H", "highFreq", "highGain", "", get("high_on") > 0.5);
    float y = area.bottom() + 14;
    const auto row = [&](const char* key, const char* label) {
        soundSlider(v, key, shownText(label), {r.x, y, r.w, 40});
        y += 46;
    };
    row("reverb", "Reverb");
    row("exciter", "Exciter");
    const float mx = r.x + std::min(150.f, r.w * 0.3f) + 8;
    float at = mx;
    for (int i = 0; i < 3; ++i) {
        const std::string label = shownText(std::array{"Retro", "Tape", "Tube"}[std::size_t(i)]);
        soundRadio(sid + ":mode" + std::to_string(i), at, y - 2, int(std::lround(get("mode"))) == i, label, [this, v, i] { sendSound(v, "mode", i); edited(); });
        at += measure(label, 12) + 48;
    }
    y += 28;
    row("widener", "Widener");
    row("loudness", "Loudness Maximizer");
    row("output", "Output Gain");
}

// The filters with one setting or two: their line over the pitches, above their sliders. How much of the height it took.
float Editor::paintFilterLine(const SoundView& v, const Rect& r) {
    using namespace qd::audio;
    const auto get = [&v](const char* k) {
        const auto p = v.params.find(k);
        return p == v.params.end() ? 0.707 : p->second.value;
    };
    static constexpr std::pair<const char*, Shape> kKinds[] = {{"afx.highpass", Shape::HighPass}, {"afx.lowpass", Shape::LowPass}, {"afx.bandpass", Shape::BandPass},
                                                               {"afx.notch", Shape::Notch}, {"afx.bass", Shape::LowShelf}, {"afx.treble", Shape::HighShelf}};
    Sections all;
    if (v.type == "afx.hum_remover")
        for (int h = 1; h <= int(std::lround(get("harmonics"))); ++h) all.push_back(band(Shape::Notch, get("frequency") * h, 30, 0, kRate));
    else if (const auto k = std::ranges::find_if(kKinds, [&](const auto& x) { return v.type == x.first; }); k != std::end(kKinds))
        all.push_back(band(k->second, get("frequency"), get("q"), v.params.count("gain") ? get("gain") : 0, kRate));
    else return 0;
    const bool shelf = v.params.count("gain") > 0;
    const PitchGraph g = paintPitchGraph(v, {r.x, r.y, r.w, 170}, shelf ? -24 : -48, shelf ? 24 : 12, [&](double hz) { return gainDb(all, hz, kRate); });
    pitchNode(v, g, "F", "frequency", shelf ? "gain" : "", v.params.count("q") ? "q" : "", true);
    return 186;
}

}  // namespace fd
