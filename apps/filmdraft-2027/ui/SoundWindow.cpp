// FilmDraft Pro 2027 - the window of one sound effect, of a clip or of a strip of the Audio Track Mixer: switched off and
// on at its corner, its presets, and its settings as the machine it is. An analog delay, a hard limiter, a multiband
// compressor and a dynamics curve have faces of their own; every other effect gets a slider for each setting.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>

#include "AudioFxRows.h"
#include "Editor.h"
#include "SoundPresets.h"
#include "Style.h"
#include "qd/audio/DynamicsCurve.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::string timecode(double seconds, double fps);  // Panels.cpp

namespace {
constexpr const char* kPrefix = "sound:";
constexpr std::array<std::size_t, 4> kBandColours{9, 5, 4, 12};  // Teal, Mango, Forest, Plum
constexpr double kSpectrumFloor = -100;

std::pair<qd_id, qd_id> partsOf(const std::string& panel) {
    const auto mid = panel.find(':', std::char_traits<char>::length(kPrefix));
    if (!panel.starts_with(kPrefix) || mid == std::string::npos) return {0, 0};
    return {std::strtoull(panel.c_str() + std::char_traits<char>::length(kPrefix), nullptr, 10), std::strtoull(panel.c_str() + mid + 1, nullptr, 10)};
}

std::string figure(double v) {
    char s[24];
    if (std::fabs(v) >= 1000 && std::fmod(std::fabs(v), 100) < 1e-6) std::snprintf(s, sizeof s, "%gk", v / 1000);
    else std::snprintf(s, sizeof s, "%g", std::round(v * 100) / 100);
    return s;
}

// The figures along a scale: 1, 2, 5, 10... where it runs by ratio, even steps where it does not, never too close.
std::vector<double> ticksOf(const audiofx::Limits& l, float width) {
    std::vector<double> out;
    if (audiofx::logarithmic(l)) {
        for (double ten = std::pow(10, std::floor(std::log10(l.lo))); ten <= l.hi; ten *= 10)
            for (const double k : {1.0, 2.0, 5.0})
                if (const double v = ten * k; v >= l.lo * 0.999 && v <= l.hi * 1.001) out.push_back(v);
        float last = -100;
        std::erase_if(out, [&](double v) {
            const float x = float(audiofx::toSlider(v, l)) * width;
            if (x - last < 34) return true;
            last = x;
            return false;
        });
        return out;
    }
    const double span = l.hi - l.lo, least = span / std::max(1.f, width / 42);
    double step = std::pow(10, std::floor(std::log10(least)));
    for (const double k : {1.0, 2.0, 5.0, 10.0})
        if (step * k >= least) {
            step *= k;
            break;
        }
    for (double v = std::ceil(l.lo / step - 1e-9) * step; v <= l.hi + step * 1e-6; v += step) out.push_back(std::fabs(v) < step * 1e-6 ? 0 : v);
    return out;
}

MenuItem item(std::string label, std::string command, bool checked = false, bool enabled = true) {
    MenuItem it;
    it.label = std::move(label);
    it.command = std::move(command);
    it.checked = checked;
    it.enabled = enabled;
    return it;
}
}  // namespace

std::optional<Editor::SoundView> Editor::soundView(qd_id owner, qd_id effect) const {
    if (!m_project || !owner || !effect) return std::nullopt;
    SoundView v;
    v.owner = owner;
    v.effect = effect;
    const auto take = [&](const Json& list) {
        if (!list.isArray()) return false;
        int n = 0;
        for (const Json& e : list.asArray()) {
            ++n;
            if (e.at("id").asU64(0) != effect) continue;
            v.number = n;
            v.type = e.at("type").asString();
            v.name = e.at("name").asString();
            v.on = e.at("enabled").asBool();
            for (const Json& p : e.at("info").asArray()) {
                const std::string key = p.at("key").asString();
                v.order.push_back(key);
                v.params[key] = {p.at("label").asString(), p.at("value").asNumber(), p.at("default").asNumber(p.at("value").asNumber()),
                                 {p.at("min").asNumber(), p.at("max").asNumber(), p.at("unit").asString()}, p.at("keyframes").size() > 0};
            }
            return true;
        }
        return false;
    };
    for (const ClipView& c : m_clips)
        if (c.id == owner) {
            const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(owner) +
                                  "\",\"time\":" + std::to_string(m_position) + "}}";
            const auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
            if (!r || !take(r.value().at("result").at("audioEffects"))) return std::nullopt;
            v.local = std::clamp(m_position - c.start, 0.0, c.duration);
            if (c.track < m_tracks.size() && m_tracks[c.track].sound == "5.1") v.channels = 6;
            v.place = (c.track < m_tracks.size() ? m_tracks[c.track].label + ", " : std::string()) + c.name;
            return v;
        }
    v.strip = true;
    const auto all = Json::parse(qd_mixer_json(m_project, m_seq, m_position));
    if (!all || !all.value().isArray()) return std::nullopt;
    for (const Json& s : all.value().asArray())
        if (s.at("id").asU64(0) == owner) {
            if (!take(s.at("effects"))) return std::nullopt;
            v.local = m_position;
            v.channels = int(s.at("channels").asNumber(2));
            v.place = s.at("name").asString();
            return v;
        }
    return std::nullopt;
}

Rect Editor::leastWindow(const std::string& panel) const {
    if (!isSoundWindow(panel)) return {0, 0, 260, 180};
    const auto [owner, effect] = partsOf(panel);
    const auto v = soundView(owner, effect);
    return {0, 0, v ? soundWindowRoom(v->type).first : 460.f, 240};
}

void Editor::openSoundWindow(qd_id owner, qd_id effect) {
    const auto v = soundView(owner, effect);
    if (!v) return;
    const std::string panel = kPrefix + std::to_string(owner) + ":" + std::to_string(effect);
    if (!floats(panel)) {
        Floating f;
        f.panel = panel;
        f.title = v->name;
        const auto [wide, high] = soundWindowRoom(v->type);
        const bool line = v->params.count("frequency") > 0 && v->type != "afx.deesser";  // its line stands over its sliders
        f.w = std::max(600.f, wide);
        f.h = high > 0 ? high + 20 : std::clamp(120.f + (line ? 186.f : 0.f) + float(v->order.size()) * 46, 220.f, 640.f);
        const float step = float(m_floating.size() % 6) * 26;  // not one exactly over another
        f.x = std::max(20.f, (m_w - f.w) / 2 + step);
        f.y = std::max(40.f, (m_h - f.h) / 2 - 40 + step);
        m_floating.push_back(std::move(f));
    }
    m_host.invalidate();
}

// "Analog Delay - A1, interview.wav - 1 - 00:00:03:12", or empty when there is no such effect any more.
std::string Editor::soundWindowTitle(const std::string& panel) const {
    const auto [owner, effect] = partsOf(panel);
    const auto v = soundView(owner, effect);
    if (!v) return {};
    return shownText(v->name) + " \u2013 " + v->place + " \u2013 " + std::to_string(v->number) + " \u2013 " + timecode(v->local, m_fps);
}

void Editor::closeLostSoundWindows() {
    if (m_soundStamp == m_editStamp) return;
    m_soundStamp = m_editStamp;
    std::vector<std::string> gone;
    for (const Floating& f : m_floating)
        if (isSoundWindow(f.panel))
            if (const auto [owner, effect] = partsOf(f.panel); !soundView(owner, effect)) gone.push_back(f.panel);
    for (const std::string& panel : gone) dropFloating(panel);
}

bool Editor::isSoundWindow(const std::string& panel) { return panel.starts_with(kPrefix); }

void Editor::sendSound(const SoundView& v, const std::string& key, double value) {
    const auto p = v.params.find(key);
    if (p == v.params.end()) return;
    qd_audio_effect_set(m_project, m_seq, v.strip ? v.owner : 0, v.strip ? 0 : v.owner, v.effect, key.c_str(), value, p->second.keyed ? v.local : -1);
    m_host.invalidate();
}

// Name, a slider with its figures under it, and the value: pulled, typed, or put back by a double-click on the slider.
void Editor::soundSlider(const SoundView& v, const std::string& key, const std::string& label, const Rect& r) {
    const auto found = v.params.find(key);
    if (found == v.params.end()) return;
    const SoundParam& p = found->second;
    const audiofx::Limits l = p.limits;
    const std::string id = "sw:" + std::to_string(v.effect) + ":" + key;
    const float labelW = std::min(150.f, r.w * 0.3f), valueW = 84, x0 = r.x + labelW + 8, w = r.w - labelW - valueW - 24, cy = r.y + 10;
    text(label, {r.x, r.y + 3, labelW, 14}, 12, C::text, 400, 2);
    sliderMark(id, x0, x0 + w, cy, audiofx::toSlider(p.value, l), v.on);
    for (const double at : ticksOf(l, w)) {
        const float x = x0 + float(audiofx::toSlider(at, l)) * w;
        m_c->fillRect({std::round(x), cy + 8, 1, 4}, T(C::rulerMinor));
        text(figure(at), {x - 20, cy + 13, 40, 11}, 9, C::textFaint, 400, 1, true);
    }
    auto& h = hit({x0 - 8, cy - 9, w + 16, 20}, id, Cursor::Hand);
    h.down = [this, v, key, l, x0, w](const Mouse& m) {
        const auto set = [this, v, key, l, x0, w](const Mouse& mm) { sendSound(v, key, audiofx::fromSlider((mm.x - x0) / w, l)); };
        startDrag(set, [this](const Mouse&) { edited(); }, Cursor::Hand);
        set(m);
    };
    h.dbl = [this, v, key, back = p.first](const Mouse&) {
        sendSound(v, key, back);
        edited();
    };
    m_fineValue = l.hi - l.lo <= 20;
    valueCell(id + ":v", x0 + w + 16, cy, m_fineValue ? std::round(p.value * 100) / 100 : std::round(p.value * 10) / 10, l.unit.c_str(), l.lo, l.hi, (l.hi - l.lo) / 400, true,
              [this, v, key](double x) { sendSound(v, key, x); });
    m_fineValue = false;
}

void Editor::soundSwitch(const SoundView& v, const std::string& key, const std::string& label, float x, float y) {
    const auto p = v.params.find(key);
    if (p == v.params.end()) return;
    bool on = p->second.value > 0.5;
    checkBox("sw:" + std::to_string(v.effect) + ":" + key, x, y, on, label, true, [this, v, key](bool now) {
        sendSound(v, key, now ? 1 : 0);
        edited();
    });
}

void Editor::soundRadio(const std::string& id, float x, float y, bool on, const std::string& label, std::function<void()> pick) {
    m_c->strokeRoundRect({x, y, 14, 14}, 7, 1.2f, T(on ? C::accent : C::textMuted));
    if (on) m_c->fillRoundRect({x + 4, y + 4, 6, 6}, 3, T(C::accent));
    text(label, {x + 21, y, 200, 14}, 12, C::text);
    hit({x - 2, y - 3, 26 + measure(label, 12), 20}, id, Cursor::Hand).down = [pick = std::move(pick)](const Mouse&) { pick(); };
}

// What the sound is made of at this effect, as heard at the playhead; empty where nothing can be told.
const std::vector<float>& Editor::soundSpectrum(const SoundView& v, bool after) {
    SoundSpectrum& s = m_spectra[v.effect];
    const auto now = std::chrono::steady_clock::now();
    const bool stale = s.position != m_position || s.stamp != m_editStamp || s.after != after || m_drag;
    if (stale && now - s.made > std::chrono::milliseconds(90)) {
        std::vector<float> fresh(160);
        const int got = qd_sound_spectrum(m_project, m_seq, v.owner, v.effect, m_position, after ? 1 : 0, fresh.data(), int(fresh.size()));
        if (got <= 0) fresh.clear();
        const bool settle = playing() && s.db.size() == fresh.size();
        for (std::size_t i = 0; settle && i < fresh.size(); ++i) fresh[i] = std::max(fresh[i], s.db[i] - 6);  // falls slower than it rises, as a meter does
        s = {std::move(fresh), m_position, m_editStamp, after, now};
    } else if (stale) {
        animatingFor(120);
    }
    return s.db;
}

// ---------------------------------------------------------------- the window

void Editor::paintSoundWindow(const std::string& panel, const Rect& b) {
    m_c->fillRect(b, T(C::panel));
    const auto [owner, effect] = partsOf(panel);
    const auto found = soundView(owner, effect);
    if (!found) return;
    const SoundView& v = *found;
    const std::string sid = "sw:" + std::to_string(effect);
    m_nextHits.clear();
    hit(b, sid).container = true;

    // Off and on, and the presets.
    const Rect power{b.x + 12, b.y + 9, 22, 22};
    m_c->fillRoundRect(power, 11, T(v.on ? C::accent : C::control));
    const float px = power.x + 11, py = power.y + 11;
    std::vector<Canvas::Point> ring;
    for (int i = 0; i <= 20; ++i) {
        const double a = -1.0 + (6.283 - 2 * 0.571) * i / 20;  // open at the top
        ring.push_back({px + float(std::cos(a)) * 5.5f, py + float(std::sin(a)) * 5.5f});
    }
    const Color mark = T(v.on ? C::onAccent : C::textMuted);
    m_c->polyline(ring, 1.6f, mark);
    m_c->fillRect({px - 0.8f, py - 7, 1.6f, 6}, mark);
    auto& ph = hit(power, sid + ":power", Cursor::Hand);
    ph.tip = shownText(v.on ? "Turn this effect off" : "Turn this effect on");
    ph.down = [this, v](const Mouse&) {
        qd_clip_effect_edit(m_project, m_seq, v.owner, v.effect, "enable", v.on ? 0 : 1);
        edited();
    };
    text("Presets:", {b.x + 46, b.y + 13, 60, 14}, 12, C::textMuted);
    const float listX = b.x + 50 + measure("Presets:", 12) + 6;
    // The preset whose every value is what is set now.
    const auto same = [&](const std::map<std::string, double>& set) {
        for (const auto& [key, p] : v.params) {
            const auto at = set.find(key);
            if (std::fabs(p.value - (at == set.end() ? p.first : at->second)) > 1e-3 * std::max(1.0, std::fabs(p.value))) return false;
        }
        return true;
    };
    struct Choice { std::string name; std::map<std::string, double> set; bool own; };
    std::vector<Choice> choices{{"Default", {}, false}};
    for (const SoundPreset& p : soundPresets())
        if (v.type == p.effect) {
            Choice c{p.name, {}, false};
            for (const auto& [key, value] : p.set) c.set[key] = value;
            choices.push_back(std::move(c));
        }
    const std::string store = prefKey("Sound Presets", v.type);
    if (m_prefs.at(store).isObject())
        for (const auto& [name, set] : m_prefs.at(store).asObject()) {
            Choice c{name, {}, true};
            if (set.isObject())
                for (const auto& [key, value] : set.asObject()) c.set[key] = value.asNumber();
            choices.push_back(std::move(c));
        }
    const auto now = std::ranges::find_if(choices, [&](const Choice& c) { return same(c.set); });
    const std::string shown = now == choices.end() ? shownText("(Custom)") : now->own ? now->name : shownText(now->name);
    const Rect list{listX, b.y + 10, std::min(260.f, b.right() - listX - 96), 20};
    dropdown(sid + ":presets", list, shown, [this, v, choices, list, at = now == choices.end() ? -1 : int(now - choices.begin())] {
        std::vector<MenuItem> items;
        for (std::size_t i = 0; i < choices.size(); ++i) {
            if (i && choices[i].own && !choices[i - 1].own) {
                MenuItem line;
                line.separator = true;
                items.push_back(line);
            }
            items.push_back(item(choices[i].name, std::to_string(i), int(i) == at));
        }
        const std::string pick = menu(items, list.x, list.bottom() + 2);
        if (pick.empty()) return;
        const Choice& c = choices[std::size_t(std::clamp(std::atoi(pick.c_str()), 0, int(choices.size()) - 1))];
        const Step one(*this);
        for (const auto& [key, p] : v.params) {
            const auto set = c.set.find(key);
            const double to = set == c.set.end() ? p.first : set->second;
            if (std::fabs(to - p.value) > 1e-9) sendSound(v, key, to);
        }
        edited();
    });
    iconButton(sid + ":save", "plus", {list.right() + 6, b.y + 9, 22, 22}, 12, C::textMuted, [this, v, store] {
        askText("Save Preset", v.name, [this, v, store](const std::string& name) {
            if (name.empty()) return;
            Json set = Json::object();
            for (const auto& [key, p] : v.params) set[key] = p.value;
            Json all = m_prefs.at(store).isObject() ? m_prefs.at(store) : Json::object();
            all[name] = std::move(set);
            m_prefs[store] = std::move(all);
            savePrefs();
        });
    });
    m_nextHits.back().tip = shownText("Save Preset");
    const bool own = now != choices.end() && now->own;
    iconButton(sid + ":drop", "trash", {list.right() + 30, b.y + 9, 22, 22}, 12, own ? C::textMuted : C::textOff, own ? std::function<void()>([this, store, name = now->name] {
        Json left = Json::object();
        for (const auto& [n, set] : m_prefs.at(store).asObject())
            if (n != name) left[n] = set;
        m_prefs[store] = std::move(left);
        savePrefs();
    }) : nullptr);
    m_nextHits.back().tip = shownText("Delete Preset");
    if (!own) m_nextHits.back().tipWhy = shownText("Only a preset you saved can be deleted.");
    m_c->fillRect({b.x, b.y + 40, b.w, 1}, T(C::barBorder));

    const Rect seen{b.x + 16, b.y + 52, b.w - 32, b.h - 52 - 30};
    // A window lower than what it holds is scrolled; nothing is pressed into what is there.
    const float least = soundWindowRoom(v.type).second - 82;  // without the head and the foot
    Rect body = seen;
    const std::size_t firstOwn = m_nextHits.size();
    if (least > seen.h) {
        float& down = m_soundScroll[effect];
        down = std::clamp(down, 0.f, least - seen.h);
        body = {seen.x, seen.y - down, seen.w - 8, least};
        hit(seen, sid + ":list").wheel = [this, effect = effect](float notches, unsigned) { m_soundScroll[effect] -= notches * 44; };
        const float bar = std::max(24.f, seen.h * seen.h / least);
        m_c->fillRoundRect({b.right() - 9, seen.y + (seen.h - bar) * down / (least - seen.h), 4, bar}, 2, T(C::controlRaised));
    }
    m_c->pushClip({b.x, seen.y - 6, b.w, seen.h + 10});
    if (v.type == "afx.analog_delay") paintAnalogDelay(v, body);
    else if (v.type == "afx.hard_limiter") paintHardLimiter(v, body);
    else if (v.type == "afx.multiband_compressor") paintMultiband(v, body);
    else if (v.type == "afx.dynamics_processing") paintDynamicsCurve(v, body);
    else if (v.type.starts_with("afx.graphic_eq")) paintGraphicEq(v, body);
    else if (v.type == "afx.parametric_eq") paintParametricEq(v, body);
    else if (v.type == "afx.notch_filter") paintNotches(v, body);
    else if (v.type == "afx.scientific_filter") paintScientific(v, body);
    else if (v.type == "afx.fft_filter") paintFftFilter(v, body);
    else if (v.type == "afx.mastering") paintMastering(v, body);
    else if (v.type == "afx.loudness_meter") paintLoudnessMeter(v, body);
    else {
        std::vector<std::pair<std::string, audiofx::Limits>> has;
        for (const auto& key : v.order) has.emplace_back(key, v.params.at(key).limits);
        const std::vector<audiofx::Row> rows = audiofx::rows(v.type, has);
        float need = m_soundLine[effect];
        for (const auto& row : rows) need += row.kind == audiofx::Kind::Value ? 44 : row.kind == audiofx::Kind::Choice ? 30 : 26;
        float& scroll = m_soundScroll[effect];
        scroll = std::clamp(scroll, 0.f, std::max(0.f, need - body.h));
        const std::size_t firstHit = m_nextHits.size();
        hit(body, sid + ":list").wheel = [this, effect = effect](float notches, unsigned) { m_soundScroll[effect] -= notches * 44; };
        m_c->pushClip(body);
        float y = body.y - scroll;
        y += m_soundLine[effect] = paintFilterLine(v, {body.x, y, body.w, body.h});
        const float valueX = body.x + std::min(150.f, body.w * 0.3f) + 8;
        for (const auto& row : rows) {
            if (row.kind == audiofx::Kind::Graph) continue;
            const std::string label = row.kind == audiofx::Kind::Heading ? row.key : v.params.at(row.key).label;
            if (row.kind == audiofx::Kind::Heading) text(label, {body.x, y + 5, body.w, 14}, 12, C::textStrong, 600);
            else if (row.kind == audiofx::Kind::Switch) soundSwitch(v, row.key, label, valueX, y + 4);
            else if (row.kind == audiofx::Kind::Choice) {
                text(label, {body.x, y + 5, valueX - body.x - 8, 14}, 12, C::text, 400, 2);
                int at = int(std::lround(v.params.at(row.key).value));
                choiceField(sid + ":" + row.key, {valueX, y, 200, 24}, row.choices, at, [this, v, key = row.key](int i) {
                    sendSound(v, key, i);
                    edited();
                });
            } else soundSlider(v, row.key, label, {body.x, y, body.w, 40});
            y += row.kind == audiofx::Kind::Value ? 44 : row.kind == audiofx::Kind::Choice ? 30 : 26;
        }
        m_c->popClip();
        clipHits(firstHit, body);
    }
    m_c->popClip();
    clipHits(firstOwn, {b.x, seen.y - 6, b.w, seen.h + 10});
    if (least > seen.h)  // over its controls too
        for (std::size_t i = firstOwn; i < m_nextHits.size(); ++i)
            if (!m_nextHits[i].wheel) m_nextHits[i].wheel = [this, effect = effect](float notches, unsigned) { m_soundScroll[effect] -= notches * 44; };

    m_c->fillRect({b.x, b.bottom() - 25, b.w, 1}, T(C::barBorder));
    {   // the channels that run through it
        std::string which = v.channels == 1 ? "1" : "L, R";
        if (v.channels == 6 && m_mixFormat != "multichannel") which = "L, R, C, LFE, Ls, Rs";
        else if (v.channels > 2) which = "1\u2013" + std::to_string(v.channels);
        text("In: " + which + "  |  Out: " + which, {b.x + 14, b.bottom() - 19, b.w - 160, 13}, 11, C::textFaint);
    }
    text(timecode(v.local, m_fps), {b.right() - 134, b.bottom() - 19, 120, 13}, 11, C::textFaint, 400, 2, true);
}

void Editor::paintAnalogDelay(const SoundView& v, const Rect& r) {
    text("Mode", {r.x, r.y, 120, 14}, 12, C::textStrong, 600);
    constexpr const char* kKinds[] = {"Tape", "Tape/Tube", "Analog"};
    for (int i = 0; i < 3; ++i)
        soundRadio("sw:" + std::to_string(v.effect) + ":mode" + std::to_string(i), r.x, r.y + 24 + float(i) * 24, std::lround(v.params.at("mode").value) == i, shownText(kKinds[i]), [this, v, i] {
            sendSound(v, "mode", i);
            edited();
        });
    const Rect right{r.x + 112, r.y, r.w - 112, 40};
    float y = r.y;
    for (const auto& [key, label] : {std::pair{"dry", "Dry Out"}, std::pair{"wet", "Wet Out"}, std::pair{"delay", "Delay"}, std::pair{"feedback", "Feedback"}, std::pair{"trash", "Trash"}, std::pair{"spread", "Spread"}}) {
        soundSlider(v, key, shownText(label), {right.x, y, right.w, 40});
        y += 46;
    }
}

void Editor::paintHardLimiter(const SoundView& v, const Rect& r) {
    const std::string sid = "sw:" + std::to_string(v.effect);
    const bool real = v.params.at("truePeak").value > 0.5;
    const auto pick = [this, v](double to) {
        return [this, v, to] {
            sendSound(v, "truePeak", to);
            edited();
        };
    };
    const float x = r.x + std::min(150.f, r.w * 0.3f) + 8;
    soundRadio(sid + ":peak", x, r.y + 2, !real, shownText("Peak"), pick(0));
    soundRadio(sid + ":true", x + 110, r.y + 2, real, shownText("True Peak"), pick(1));
    float y = r.y + 30;
    for (const auto& [key, label] : {std::pair{"ceiling", "Maximum Amplitude"}, std::pair{"inputBoost", "Input Boost"}, std::pair{"lookahead", "Look-Ahead Time"}, std::pair{"release", "Release Time"}}) {
        soundSlider(v, key, shownText(label), {r.x, y, r.w, 40});
        y += 46;
    }
    soundSwitch(v, "link", shownText("Link Channels"), x, y + 4);
}

void Editor::paintMultiband(const SoundView& v, const Rect& r) {
    const std::string sid = "sw:" + std::to_string(v.effect);
    const auto value = [&](const std::string& key) { return v.params.at(key).value; };
    const audiofx::Limits hz{20, 20000, "Hz"};
    const bool input = prefBool("Sound", "Spectrum on Input", true), linked = prefBool("Sound", "Link Band Controls", false);
    // The sound at every pitch, over the four bands in their colours; the lines between them are pulled.
    const Rect g{r.x, r.y, r.w, 170};
    m_c->fillRoundRect(g, 4, T(C::field));
    const Rect in{g.x + 34, g.y + 24, g.w - 46, g.h - 44};
    const auto px = [&](double f) { return in.x + float(audiofx::toSlider(f, hz)) * in.w; };
    const auto py = [&](double db) { return in.y + float(std::clamp(-db / -kSpectrumFloor, 0.0, 1.0)) * in.h; };
    const double low = value("x_low"), mid = std::max(low, value("x_mid")), high = std::max(mid, value("x_high"));
    const std::array<double, 5> edge{20, low, mid, high, 20000};
    bool solo = false;
    for (int k = 1; k <= 4; ++k) solo = solo || value("b" + std::to_string(k) + "_solo") > 0.5;
    const auto heard = [&](std::size_t k) { return (!solo || value("b" + std::to_string(k + 1) + "_solo") > 0.5); };
    for (int d = 0; d >= int(kSpectrumFloor); d -= 20) {
        m_c->fillRect({in.x, std::round(py(d)), in.w, 1}, T(C::rulerMinor));
        text(std::to_string(d), {g.x + 2, py(d) - 6, 27, 11}, 9, C::textFaint, 400, 2, true);
    }
    for (const double f : {20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0})
        text(figure(f), {px(f) - 20, in.bottom() + 5, 40, 11}, 9, C::textFaint, 400, 1, true);
    const std::vector<float>& db = soundSpectrum(v, !input);
    std::array<float, 4> loud{-120, -120, -120, -120};
    for (std::size_t k = 0; k < 4; ++k) {
        const Color c = kLabels[kBandColours[k]].clip;
        const float a = px(edge[k]), z = px(edge[k + 1]);
        m_c->fillRect({a, in.y, std::max(0.f, z - a), in.h}, rgba((c.rgba & 0xFFFFFF00u) | (heard(k) ? 0x26u : 0x0Cu)));
        if (db.empty() || z - a < 1) continue;
        std::vector<Canvas::Point> hill{{a, in.bottom()}};
        const auto at = [&](float x) {
            const double p = (x - in.x) / in.w * double(db.size()) - 0.5;
            const std::size_t i = std::size_t(std::clamp(p, 0.0, double(db.size() - 1))), j = std::min(i + 1, db.size() - 1);
            return db[i] + (db[j] - db[i]) * float(std::clamp(p - double(i), 0.0, 1.0));
        };
        for (float x = a; x < z; x += 3) {
            hill.push_back({x, py(at(x))});
            loud[k] = std::max(loud[k], at(x));
        }
        hill.push_back({z, py(at(z))});
        hill.push_back({z, in.bottom()});
        m_c->fillPolygon(hill, rgba((c.rgba & 0xFFFFFF00u) | (heard(k) ? 0xB0u : 0x40u)));
        hill.erase(hill.begin());
        hill.pop_back();
        m_c->polyline(hill, 1.2f, rgba((c.rgba & 0xFFFFFF00u) | (heard(k) ? 0xFFu : 0x60u)));
    }
    if (db.empty()) text("No sound at the playhead", {in.x, in.y + in.h / 2 - 7, in.w, 14}, 11, C::textOff, 400, 1);
    text("Crossover", {g.x + 8, g.y + 5, 70, 13}, 10.5f, C::textMuted);
    constexpr std::array<const char*, 3> cuts{"x_low", "x_mid", "x_high"};
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        const float x = px(edge[i + 1]);
        const std::string hid = sid + ":" + cuts[i];
        m_c->fillRect({x - 1, in.y - 2, 2, in.h + 2}, T(lit(hid, C::accent, C::text)));
        const std::string said = audiofx::shown(edge[i + 1], hz);
        const float w = measure(said, 10) + 10, tx = std::clamp(x - w / 2, g.x + 80, g.right() - w - 2);
        m_c->fillRoundRect({tx, g.y + 4, w, 15}, 3, T(lit(hid, C::accent, C::control)));
        text(said, {tx, g.y + 5, w, 13}, 10, lit(hid, C::onAccent, C::text), 400, 1);
        hit({x - 7, g.y + 3, 14, in.bottom() - g.y - 3}, hid, Cursor::SizeWE).down = [this, v, in, hz, key = std::string(cuts[i]), lo = edge[i], hi = edge[i + 2]](const Mouse&) {
            startDrag([this, v, in, hz, key, lo, hi](const Mouse& m) { sendSound(v, key, std::clamp(audiofx::fromSlider((m.x - in.x) / in.w, hz), lo, hi)); },
                      [this](const Mouse&) { edited(); }, Cursor::SizeWE);
        };
    }
    // The bands: Solo and Bypass, a threshold beside the meter of the band's own level, and the five settings.
    const float top = g.bottom() + 10, bw = (r.w - 3 * 8) / 4, bh = 236;
    const audiofx::Limits thresh = v.params.at("b1_thresh").limits;
    for (std::size_t k = 0; k < 4; ++k) {
        const std::string n = "b" + std::to_string(k + 1);
        const Color c = kLabels[kBandColours[k]].clip;
        const Rect p{r.x + float(k) * (bw + 8), top, bw, bh};
        m_c->fillRoundRect(p, 4, T(C::control));
        m_c->fillRoundRect({p.x, p.y, p.w, 3}, 1.5f, c);
        const auto press = [&](const char* letter, const std::string& key, float x, const char* tip) {
            const bool on = value(key) > 0.5;
            const Rect q{x, p.y + 9, 20, 17};
            m_c->fillRoundRect(q, 3, T(on ? C::accent : C::field));
            text(letter, q, 10, on ? C::onAccent : C::textMuted, 700, 1);
            auto& h = hit(q, sid + ":" + key, Cursor::Hand);
            h.tip = shownText(tip);
            h.down = [this, v, key, on](const Mouse&) {
                sendSound(v, key, on ? 0 : 1);
                edited();
            };
        };
        press("S", n + "_solo", p.x + 8, "Solo");
        press("B", n + "_bypass", p.x + 32, "Bypass");
        text(std::to_string(k + 1), {p.right() - 24, p.y + 10, 16, 15}, 12, c, 700, 2);
        // threshold: the triangle beside the meter
        const float mt = p.y + 36, mh = 78, mx = p.x + bw / 2 - 5;
        const auto my = [&](double d) { return mt + float(std::clamp(d / thresh.lo, 0.0, 1.0)) * mh; };
        m_c->fillRect({mx, mt, 10, mh}, T(C::meterBack));
        if (loud[k] > thresh.lo) m_c->fillRect({mx, my(loud[k]), 10, mt + mh - my(loud[k])}, heard(k) ? c : T(C::textOff));
        const double over = std::max(0.0, double(loud[k]) - value(n + "_thresh")) * (1 - 1 / std::max(1.0, value(n + "_ratio")));
        if (over > 0 && value(n + "_bypass") <= 0.5) m_c->fillRect({mx + 13, mt, 3, std::min(mh, float(over / -thresh.lo) * mh)}, T(C::meterRed));  // how much is held back
        for (int d = 0; d >= int(thresh.lo); d -= 20) text(std::to_string(d), {mx + 18, my(d) - 6, 24, 11}, 8.5f, C::textFaint, 400, 0, true);
        const float ty = my(value(n + "_thresh"));
        const std::string grip = sid + ":" + n + "grip";
        m_c->fillPolygon({{mx - 2, ty}, {mx - 11, ty - 5}, {mx - 11, ty + 5}}, T(lit(grip, C::accent, C::text)));
        const auto send = [this, v, linked](const std::string& band, const char* what, double to) {  // linked: the other bands come along by as much
            const double by = to - v.params.at(band + what).value;
            for (int i = 1; i <= 4; ++i) {
                const std::string key = "b" + std::to_string(i) + what;
                if (!linked && key != band + what) continue;
                const SoundParam& at = v.params.at(key);
                sendSound(v, key, std::clamp(at.value + by, at.limits.lo, at.limits.hi));
            }
        };
        hit({mx - 16, mt - 6, 28, mh + 12}, grip, Cursor::SizeNS).down = [this, send, n, mt, mh, lo = thresh.lo](const Mouse& m) {
            const auto set = [send, n, mt, mh, lo](const Mouse& mm) { send(n, "_thresh", std::clamp((mm.y - mt) / mh, 0.f, 1.f) * lo); };
            startDrag(set, [this](const Mouse&) { edited(); }, Cursor::SizeNS);
            set(m);
        };
        float y = mt + mh + 20;
        for (const auto& [what, label] : {std::pair{"_thresh", "Thresh."}, std::pair{"_gain", "Gain"}, std::pair{"_ratio", "Ratio"}, std::pair{"_attack", "Attack"}, std::pair{"_release", "Release"}}) {
            const SoundParam& at = v.params.at(n + what);
            text(label, {p.x + 8, y - 7, bw * 0.44f, 14}, 11, C::textMuted);
            m_fineValue = at.limits.hi - at.limits.lo <= 20;
            valueCell(sid + ":" + n + what, p.x + 8 + bw * 0.44f, y, std::round(at.value * 10) / 10, at.limits.unit.c_str(), at.limits.lo, at.limits.hi, (at.limits.hi - at.limits.lo) / 400, true,
                      [send, n, what = what](double x) { send(n, what, x); });
            m_fineValue = false;
            y += 21;
        }
    }
    // Out of the bands: the gain, and the limiter with its own switch.
    const float by = top + bh + 10;
    const auto cell = [&](const char* label, const std::string& key, float x, float y, float w) {
        const SoundParam& at = v.params.at(key);
        text(label, {x, y - 7, w - 62, 14}, 11, C::textMuted, 400, 2);
        valueCell(sid + ":" + key, x + w - 54, y, std::round(at.value * 10) / 10, at.limits.unit.c_str(), at.limits.lo, at.limits.hi, (at.limits.hi - at.limits.lo) / 400, true,
                  [this, v, key](double q) { sendSound(v, key, q); });
    };
    const float half = r.w * 0.36f;
    cell("Output Gain", "output_gain", r.x, by + 10, half - 10);
    const Rect lim{r.x + half + 4, by - 2, r.w - half - 4, 46};
    m_c->fillRoundRect(lim, 4, T(C::control));
    const bool limiting = value("limiter") > 0.5;
    text("Limiter", {lim.x + 8, lim.y + 6, 50, 14}, 11, C::textStrong, 600);
    const Rect bypass{lim.x + 8, lim.y + 23, 20, 17};
    m_c->fillRoundRect(bypass, 3, T(limiting ? C::field : C::accent));
    text("B", bypass, 10, limiting ? C::textMuted : C::onAccent, 700, 1);
    auto& bh2 = hit(bypass, sid + ":limiter", Cursor::Hand);
    bh2.tip = shownText("Bypass");
    bh2.down = [this, v, limiting](const Mouse&) {
        sendSound(v, "limiter", limiting ? 0 : 1);
        edited();
    };
    const float lw = (lim.w - 62) / 2;
    cell("Thresh.", "lim_thresh", lim.x + 58, lim.y + 13, lw);
    cell("Margin", "lim_margin", lim.x + 58, lim.y + 33, lw);
    cell("Attack", "lim_attack", lim.x + 58 + lw, lim.y + 13, lw);
    cell("Release", "lim_release", lim.x + 58 + lw, lim.y + 33, lw);
    const float oy = by + 52;
    const auto option = [&](const char* label, bool on, float x) {
        bool now = on;
        checkBox(sid + ":" + label, x, oy, now, label, true, [this, label](bool to) {
            m_prefs[prefKey("Sound", label)] = to;
            savePrefs();
        });
    };
    option("Spectrum on Input", input, r.x);
    soundSwitch(v, "brickwall", shownText("Brickwall Limiter"), r.x + r.w * 0.34f, oy);
    option("Link Band Controls", linked, r.x + r.w * 0.68f);
}

// Ten faders side by side: the row of them is the shape of the sound.
void Editor::paintGraphicEq(const SoundView& v, const Rect& r) {
    std::vector<std::string> bands;
    for (const auto& key : v.order)
        if (audiofx::drawnInGraph(v.type, key)) bands.push_back(key);
    if (bands.empty()) return;
    const Rect g{r.x, r.y, r.w, std::max(120.f, r.h - 52)};
    m_c->fillRoundRect(g, 4, T(C::field));
    const audiofx::Limits l = v.params.at(bands.front()).limits;
    const float ft = g.y + 28, fh = g.h - 58, x0 = g.x + 38, each = (g.w - 46) / float(bands.size());
    const auto yOf = [&](double db) { return ft + float(1 - audiofx::toSlider(db, l)) * fh; };
    for (const double d : ticksOf(l, fh * 1.6f)) {
        m_c->fillRect({x0, std::round(yOf(d)), g.w - 46, 1}, T(d == 0 ? C::rulerMajor : C::rulerMinor));
        text(figure(d), {g.x + 2, yOf(d) - 6, 30, 11}, 9, C::textFaint, 400, 2, true);
    }
    for (std::size_t i = 0; i < bands.size(); ++i) {
        const SoundParam& p = v.params.at(bands[i]);
        const float x = x0 + each * (float(i) + 0.5f), y = yOf(p.value);
        const std::string id = "sw:" + std::to_string(v.effect) + ":" + bands[i];
        m_c->fillRoundRect({x - 1.5f, ft, 3, fh}, 1.5f, T(C::sliderTrack));
        m_c->fillRect({x - 1.5f, std::min(y, yOf(0)), 3, std::fabs(y - yOf(0))}, T(v.on ? C::accent : C::textOff));
        const float half = std::min(9.f, each / 2 - 3);
        m_c->fillRoundRect({x - half, y - 6, 2 * half, 12}, 3, T(lit(id, C::textStrong, C::text)));
        m_c->fillRect({x - half + 3, y - 0.5f, 2 * half - 6, 1}, T(C::panel));
        char gain[16];
        std::snprintf(gain, sizeof gain, "%.1f", std::fabs(p.value) < 0.05 ? 0.0 : p.value);
        text(gain, {x - each / 2, g.y + 8, each, 12}, 10, C::accent, 400, 1, true);
        std::string named = p.label;
        if (bands.size() > 10) {  // close together: 125, 1.6k
            if (named.ends_with(" kHz")) named.replace(named.size() - 4, 4, "k");
            else if (named.ends_with(" Hz")) named.resize(named.size() - 3);
        }
        text(named, {x - each / 2, g.bottom() - 19, each, 12}, 9.5f, C::textMuted, 400, 1);
        auto& h = hit({x - each / 2, ft - 8, each, fh + 16}, id, Cursor::SizeNS);
        h.down = [this, v, key = bands[i], l, ft, fh](const Mouse& m) {
            const auto set = [this, v, key, l, ft, fh](const Mouse& mm) {
                const double to = audiofx::fromSlider(1 - (mm.y - ft) / fh, l);
                sendSound(v, key, std::fabs(to) < 0.4 ? 0 : to);
            };
            startDrag(set, [this](const Mouse&) { edited(); }, Cursor::SizeNS);
            set(m);
        };
        h.dbl = [this, v, key = bands[i]](const Mouse&) {
            sendSound(v, key, 0);
            edited();
        };
    }
    soundSlider(v, "master", v.params.at("master").label, {r.x, g.bottom() + 12, r.w, 40});
}

void Editor::paintDynamicsCurve(const SoundView& v, const Rect& r) {
    const std::string sid = "sw:" + std::to_string(v.effect);
    const auto value = [&](const std::string& key) { return v.params.at(key).value; };
    bool& settings = m_soundTab[v.effect];
    float tx = r.x;
    for (const bool second : {false, true}) {
        const char* label = second ? "Settings" : "Dynamics";
        const float w = measure(label, 12) + 24;
        const Rect tab{tx, r.y - 4, w, 24};
        text(label, {tab.x, tab.y + 5, tab.w, 14}, 12, settings == second ? C::textStrong : C::textMuted, settings == second ? 600 : 400, 1);
        if (settings == second) m_c->fillRect(chosenPlace(sid + ":line", r, {tab.x + 8, tab.bottom() - 2, tab.w - 16, 2}), T(C::accent));
        hit(tab, sid + ":tab:" + label, Cursor::Hand).down = [this, effect = v.effect, second](const Mouse&) { m_soundTab[effect] = second; };
        tx += w;
    }
    const float top = r.y + 30;
    if (settings) {
        soundSlider(v, "attack", shownText("Attack"), {r.x, top, r.w, 40});
        soundSlider(v, "release", shownText("Release"), {r.x, top + 46, r.w, 40});
        return;
    }
    using Points = std::vector<qd::DynamicsPoint>;
    Points points(std::clamp<std::size_t>(std::size_t(std::lround(value("points"))), 2, qd::DynamicsCurve::kPoints));
    for (std::size_t i = 0; i < points.size(); ++i) {
        const std::string n = "p" + std::to_string(i + 1);
        points[i] = {float(value(n + "_in")), float(value(n + "_out"))};
    }
    std::ranges::stable_sort(points, {}, &qd::DynamicsPoint::in);
    const auto put = [this, v](const Points& now) {
        const Step one(*this);
        for (std::size_t i = 0; i < qd::DynamicsCurve::kPoints; ++i) {
            const qd::DynamicsPoint& p = now[std::min(i, now.size() - 1)];  // those not in use lie on the last one
            const std::string n = "p" + std::to_string(i + 1);
            if (v.params.at(n + "_in").value != double(p.in)) sendSound(v, n + "_in", p.in);
            if (v.params.at(n + "_out").value != double(p.out)) sendSound(v, n + "_out", p.out);
        }
        if (std::size_t(std::lround(v.params.at("points").value)) != now.size()) sendSound(v, "points", double(now.size()));
    };
    const auto curveOf = [&](const Points& p, bool smooth) {
        std::array<qd::DynamicsPoint, qd::DynamicsCurve::kPoints> all{};
        std::copy(p.begin(), p.end(), all.begin());
        return qd::DynamicsCurve(all, smooth, p.size());
    };
    // The buttons beside the graph: a point more, a point less, turned over, back to a straight line.
    int& chosen = m_soundPoint[v.effect];
    chosen = std::clamp(chosen, 0, int(points.size()) - 1);
    const bool spline = value("spline") > 0.5;
    float by = top;
    const auto tool = [&](const char* id, const char* glyph, const char* tip, const char* why, std::function<void()> act) {
        const Rect q{r.x, by, 26, 24};
        const std::string hid = sid + ":" + id;
        m_c->fillRoundRect(q, 3, T(act && hot(hid) ? C::controlRaised : C::control));
        icon(glyph, {q.x + 7, q.y + 6, 12, 12}, act ? C::text : C::textOff);
        auto& h = hit(q, hid, act ? Cursor::Hand : Cursor::Arrow);
        h.tip = shownText(tip);
        if (act) h.down = [act](const Mouse&) { act(); };
        else h.tipWhy = shownText(why);
        by += 28;
    };
    tool("more", "plus", "Add Point", "It holds eight points at most.", points.size() < qd::DynamicsCurve::kPoints ? std::function<void()>([this, points, put, effect = v.effect] {
        std::size_t widest = 0;
        for (std::size_t i = 1; i + 1 < points.size(); ++i)
            if (points[i + 1].in - points[i].in > points[widest + 1].in - points[widest].in) widest = i;
        Points now = points;
        const auto &a = points[widest], &z = points[widest + 1];
        now.insert(now.begin() + std::ptrdiff_t(widest) + 1, {(a.in + z.in) / 2, (a.out + z.out) / 2});
        put(now);
        m_soundPoint[effect] = int(widest) + 1;
        edited();
    }) : nullptr);
    tool("less", "minus", "Remove Point", "It needs two points.", points.size() > 2 ? std::function<void()>([this, points, put, at = chosen] {
        Points now = points;
        now.erase(now.begin() + at);
        put(now);
        edited();
    }) : nullptr);
    tool("flip", "effects/vertical-flip", "Invert", "", [this, points, put] {  // what was held down is brought up, and the other way round
        Points now = points;
        for (auto& p : now) std::swap(p.in, p.out);
        std::ranges::stable_sort(now, {}, &qd::DynamicsPoint::in);
        put(now);
        edited();
    });
    tool("reset", "undo", "Reset", "", [this, put] {
        put({{-100, -100}, {0, 0}});
        edited();
    });
    // Level in along the bottom, level out up the side.
    const float gh = std::min(268.f, r.bottom() - top - 128);
    const Rect g{r.x + 36, top, r.w - 36, gh};
    m_c->fillRoundRect(g, 4, T(C::field));
    const Rect in{g.x + 36, g.y + 12, g.w - 52, g.h - 34};
    const auto px = [in](double d) { return in.x + float((d + 100) / 100) * in.w; };
    const auto py = [in](double d) { return in.y + float(std::clamp(-d / 100, 0.0, 1.0)) * in.h; };
    for (int d = -100; d <= 0; d += 10) {
        m_c->fillRect({std::round(px(d)), in.y, 1, in.h}, T(C::rulerMinor));
        m_c->fillRect({in.x, std::round(py(d)), in.w, 1}, T(C::rulerMinor));
        if (d % 20 == 0 || in.w > 400) text(std::to_string(d), {px(d) - 16, in.bottom() + 5, 32, 11}, 9, C::textFaint, 400, 1, true);
        if (d % 20 == 0) text(std::to_string(d), {g.x + 2, py(d) - 6, 28, 11}, 9, C::textFaint, 400, 2, true);
    }
    const qd::DynamicsCurve curve = curveOf(points, spline);
    std::vector<Canvas::Point> way;
    for (int i = 0; i <= 200; ++i) way.push_back({px(i / 2.0 - 100), py(curve.out(float(i) / 2 - 100))});
    m_c->pushClip(in);
    m_c->polyline({{px(-100), py(-100)}, {px(0), py(0)}}, 1, T(C::textOff));  // where nothing is changed
    m_c->polyline(way, 2, T(v.on ? C::accent : C::textMuted));
    m_c->popClip();
    hit(in, sid + ":graph").dbl = [this, points, put, in](const Mouse& m) {  // a point where there was none
        if (points.size() >= qd::DynamicsCurve::kPoints) return say(shownText("It holds eight points at most."));
        Points now = points;
        const float at = (m.x - in.x) / in.w * 100 - 100, out = -(m.y - in.y) / in.h * 100;
        now.insert(std::ranges::upper_bound(now, at, {}, &qd::DynamicsPoint::in), {std::clamp(at, -100.f, 0.f), std::clamp(out, -100.f, 0.f)});
        put(now);
        edited();
    };
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float cx = px(points[i].in), cy = py(points[i].out);
        const std::string hid = sid + ":point" + std::to_string(i);
        const bool on = int(i) == chosen;
        m_c->fillRoundRect({cx - 5, cy - 5, 10, 10}, 5, T(on ? Ink(C::accent) : lit(hid, C::accent, C::panel)));
        m_c->strokeRoundRect({cx - 5, cy - 5, 10, 10}, 5, 1.5f, T(C::text));
        const float left = i ? points[i - 1].in : -100.f, right = i + 1 < points.size() ? points[i + 1].in : 0.f;
        auto& h = hit({cx - 9, cy - 9, 18, 18}, hid, Cursor::Hand);
        h.tip = audiofx::shown(points[i].in, {-100, 0, "dB"}) + " > " + audiofx::shown(points[i].out, {-100, 0, "dB"});
        h.down = [this, points, put, i, in, left, right, effect = v.effect](const Mouse&) {
            m_soundPoint[effect] = int(i);
            startDrag([points, put, i, in, left, right](const Mouse& m) {
                Points now = points;
                now[i] = {std::clamp((m.x - in.x) / in.w * 100 - 100, left, right), std::clamp(-(m.y - in.y) / in.h * 100, -100.f, 0.f)};
                put(now);
            }, [this](const Mouse&) { edited(); }, Cursor::Hand);
        };
    }
    float y = g.bottom() + 12;
    soundSwitch(v, "spline", shownText("Spline Curves"), g.x, y);
    {
        const SoundParam& at = v.params.at("makeup");
        text("Make-Up Gain", {g.right() - 220, y, 140, 14}, 12, C::textMuted, 400, 2);
        valueCell(sid + ":makeup", g.right() - 70, y + 7, std::round(at.value * 10) / 10, "dB", at.limits.lo, at.limits.hi, 0.1, true, [this, v](double x) { sendSound(v, "makeup", x); });
    }
    // What each stretch between two points does, in the words of a compressor.
    y += 24;
    const std::array<float, 4> column{g.x, g.x + g.w * 0.2f, g.x + g.w * 0.45f, g.x + g.w * 0.72f};
    for (const auto& [i, label] : {std::pair{0, "Segment"}, std::pair{1, "Ratio"}, std::pair{2, "Type"}, std::pair{3, "Threshold"}}) text(label, {column[std::size_t(i)], y, 110, 13}, 10.5f, C::textFaint, 600);
    y += 17;
    for (std::size_t i = points.size() - 1; i-- > 0 && y + 14 < r.bottom() + 6;) {
        const double across = points[i + 1].in - points[i].in, up = points[i + 1].out - points[i].out;
        if (across < 0.05) continue;
        const double slope = up / across;
        const char* type = slope < -0.005 ? "Flip" : slope < 0.005 ? "Limit" : slope < 0.995 ? "Compress" : slope > 1.005 ? "Expand" : "None";
        char ratio[24];
        if (std::fabs(slope) < 0.005) std::snprintf(ratio, sizeof ratio, "\u221e : 1");
        else if (std::fabs(slope) <= 1) std::snprintf(ratio, sizeof ratio, "%.2f : 1", 1 / slope);
        else std::snprintf(ratio, sizeof ratio, "1 : %.2f", slope);
        text(std::to_string(points.size() - 1 - i), {column[0], y, 40, 13}, 11.5f, C::text);
        text(ratio, {column[1], y, 110, 13}, 11.5f, C::text, 400, 0, true);
        text(type, {column[2], y, 110, 13}, 11.5f, C::text);
        text(audiofx::shown(points[i].in, {-100, 0, "dB"}), {column[3], y, 110, 13}, 11.5f, C::text, 400, 0, true);
        y += 16;
    }
}

}  // namespace fd
