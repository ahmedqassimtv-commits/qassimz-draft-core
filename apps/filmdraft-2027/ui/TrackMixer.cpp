// FilmDraft Pro 2027 - Audio Track Mixer: a strip for every audio track and submix, and the mix they end in. From the
// top: the effects and the sends of the strip (opened by the triangle), where its sound goes, its balance, what it does
// with its automation, mute, solo and record, its fader beside a meter of what is heard now, and its name.
// Automation is written here: what the hand does to a fader while the sequence plays is heard at once
// (qd_track_hold_level) and becomes keyframes when it lets go or the sequence stops (qd_track_write_levels).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "AudioFxRows.h"
#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::string timecode(double seconds, double fps);  // Panels.cpp

namespace {
enum Mode { Off, Read, Latch, Touch, Write };
constexpr const char* kModes[] = {"Off", "Read", "Latch", "Touch", "Write"};
constexpr int kSlots = 5;
constexpr float kStrip = 112, kGap = 3, kSlot = 18, kRail = 20, kTransport = 30;
constexpr double kTop = 6, kFloor = -60;  // the fader's two ends; at the bottom the strip is silent
constexpr double kSilence = -96;

qd_id idOf(const Json& j) { return j.asU64(0); }

double dbAt(double t) { return t <= 0 ? kSilence : kFloor + t * (kTop - kFloor); }
double alongOf(double db) { return std::clamp((db - kFloor) / (kTop - kFloor), 0.0, 1.0); }

std::string dbText(double db) {
    if (db <= kFloor) return "-\u221e";
    char s[16];
    std::snprintf(s, sizeof s, "%.1f", std::fabs(db) < 0.05 ? 0.0 : db);
    return s;
}

MenuItem item(std::string label, std::string command, bool checked = false, bool enabled = true) {
    MenuItem it;
    it.label = std::move(label);
    it.command = std::move(command);
    it.checked = checked;
    it.enabled = enabled;
    return it;
}
MenuItem line() {
    MenuItem it;
    it.separator = true;
    return it;
}
}  // namespace

const Json& Editor::soundEffects() {
    static const Json all = [] {
        auto r = Json::parse(qd_bridge_call(nullptr, "{\"id\":1,\"method\":\"effects.list\",\"params\":{}}", "project.read"));
        return r && r.value().at("result").at("audio").isArray() ? r.value().at("result").at("audio") : Json::array();
    }();
    return all;
}

// A round control: the arc of what it can be, the part up to its value, and its hand.
void Editor::paintKnob(const std::string& id, float cx, float cy, float radius, double t, bool fromMiddle, bool live, std::function<void(double)> set,
                       std::function<void()> let, std::function<void()> home) {
    constexpr double kFrom = 2.35619449, kSweep = 4.71238898;  // from the lower left round to the lower right
    const auto spot = [&](double at, float r) {
        const double a = kFrom + at * kSweep;
        return Canvas::Point{cx + float(std::cos(a)) * r, cy + float(std::sin(a)) * r};
    };
    const auto arc = [&](double a, double z, Color c) {
        if (z - a < 1e-3) return;
        std::vector<Canvas::Point> way;
        const int n = std::max(2, int((z - a) * 40));
        for (int i = 0; i <= n; ++i) way.push_back(spot(a + (z - a) * i / n, radius));
        m_c->polyline(way, 2.5f, T(c));
    };
    t = std::clamp(t, 0.0, 1.0);
    arc(0, 1, C::sliderTrack);
    arc(fromMiddle ? std::min(0.5, t) : 0, fromMiddle ? std::max(0.5, t) : t, live ? C::accent : C::textOff);
    m_c->fillRoundRect({cx - radius + 4, cy - radius + 4, 2 * radius - 8, 2 * radius - 8}, radius - 4, T(hot(id) ? C::controlRaised : C::control));
    m_c->polyline({spot(t, 2), spot(t, radius - 5)}, 2, T(live ? C::textStrong : C::textOff));
    if (!live) return;
    auto& h = hit({cx - radius - 2, cy - radius - 2, 2 * radius + 4, 2 * radius + 4}, id, Cursor::SizeNS);
    h.down = [this, t, set, let](const Mouse& m) {
        startDrag([set, last = m, at = t](const Mouse& mm) mutable {  // to the right or up is more; Ctrl is finer
            at = std::clamp(at + ((mm.x - last.x) - (mm.y - last.y)) / 150.0 * (mm.mods & ModCtrl ? 0.1 : 1.0), 0.0, 1.0);
            last = mm;
            set(at);
        }, [let](const Mouse&) { let(); }, Cursor::SizeNS);
    };
    if (home) h.dbl = [home](const Mouse&) { home(); };
}

// ---------------------------------------------------------------- automation

// A level moved by the hand, to `v`. Playing in a mode that writes, it is heard now and written when it is over.
void Editor::moveLevel(const Json& strip, bool pan, double v) {
    if (!m_project) return;
    const qd_id id = idOf(strip.at("id"));
    const int mode = int(strip.at("automation").asNumber(Read));
    const char* prop = pan ? "pan" : "volume";
    const bool keyed = strip.at(pan ? "panAnimated" : "volumeAnimated").asBool() && mode != Off;
    if (playing() && (mode >= Latch || keyed)) {
        auto at = std::ranges::find_if(m_riding, [&](const Riding& r) { return r.strip == id && r.pan == pan; });
        if (at == m_riding.end()) {
            m_riding.push_back({id, pan, mode, m_position, m_position, v, {}, true});
            at = m_riding.end() - 1;
        }
        at->byHand = true;
        at->value = v;
        at->points.insert(at->points.end(), {m_position, v});
        at->last = std::max(at->last, m_position);
        qd_track_hold_level(m_project, m_seq, id, prop, v, 1);
        return;
    }
    // With keyframes, all of them move by as much as the one under the playhead did.
    const double now = strip.at(pan ? "pan" : "volumeDb").asNumber(), still = strip.at(pan ? "stillPan" : "stillVolumeDb").asNumber();
    qd_track_set_level(m_project, m_seq, id, prop, keyed ? still + (v - now) : v);
}

// The hand has let go.
void Editor::releaseLevel(qd_id strip, bool pan) {
    const auto at = std::ranges::find_if(m_riding, [&](const Riding& r) { return r.strip == strip && r.pan == pan; });
    if (at != m_riding.end()) {
        at->byHand = false;
        if (at->mode == Touch || at->mode == Read || at->mode == Off) endRide(std::size_t(at - m_riding.begin()));
    }
    edited();
}

void Editor::endRide(std::size_t i) {
    if (i >= m_riding.size()) return;
    Riding r = std::move(m_riding[i]);
    m_riding.erase(m_riding.begin() + std::ptrdiff_t(i));
    if (!m_project) return;
    const char* prop = r.pan ? "pan" : "volume";
    if (r.mode >= Latch) {
        double to = std::max(r.last, m_position);
        r.points.insert(r.points.end(), {to, r.value});
        // Touch goes back to what was there before, over Preferences > Audio > Automatch time.
        if (r.mode == Touch) to += std::clamp(std::atof(prefString("Audio", "Automatch time", "1.000").c_str()), 0.0, 30.0);
        qd_track_write_levels(m_project, m_seq, r.strip, prop, r.from, to, r.points.data(), int(r.points.size() / 2));
    }
    qd_track_hold_level(m_project, m_seq, r.strip, prop, 0, 0);
}

// With every tick: what is being written follows the playhead, and the meters follow the sound. Whether anything moved.
bool Editor::mixerTick(bool playing) {
    if (!m_project) return false;
    const bool started = playing && !m_mixerPlaying, stopped = !playing && m_mixerPlaying;
    m_mixerPlaying = playing;
    if (started) {
        // A strip set to Write writes what it stands at from the first moment.
        const Json all = Json::parse(qd_mixer_json(m_project, m_seq, m_position)).value();
        for (const Json& s : all.asArray())
            if (int(s.at("automation").asNumber()) == Write)
                for (const bool pan : {false, true}) {
                    const double v = s.at(pan ? "pan" : "volumeDb").asNumber();
                    m_riding.push_back({idOf(s.at("id")), pan, Write, m_position, m_position, v, {m_position, v}, false});
                    qd_track_hold_level(m_project, m_seq, idOf(s.at("id")), pan ? "pan" : "volume", v, 1);
                }
    }
    for (std::size_t i = m_riding.size(); i-- > 0;) {
        Riding& r = m_riding[i];
        if (m_position + 0.2 < r.last) {  // a loop, or a jump back: what was written until there stands, and it goes on from here
            const Riding again{r.strip, r.pan, r.mode, m_position, m_position, r.value, {m_position, r.value}, r.byHand};
            const double here = std::exchange(m_position, r.last);
            endRide(i);
            m_position = here;
            if (!playing) continue;
            qd_track_hold_level(m_project, m_seq, again.strip, again.pan ? "pan" : "volume", again.value, 1);
            m_riding.push_back(again);
        } else if (m_position > r.last + 0.04) {
            r.points.insert(r.points.end(), {m_position, r.value});
            r.last = m_position;
        }
    }
    if (stopped && !m_riding.empty()) {
        const Step one(*this);
        std::set<qd_id> wrote;
        while (!m_riding.empty()) {
            if (m_riding.back().mode == Write) wrote.insert(m_riding.back().strip);
            endRide(m_riding.size() - 1);
        }
        for (const qd_id id : wrote) qd_track_set(m_project, m_seq, id, "automation", Touch);  // so that the next play does not write over it
        edited();
    }
    const bool shown = std::chrono::steady_clock::now() - m_mixerSeen < std::chrono::milliseconds(300);
    if (!shown) return false;
    bool moved = false;
    if (playing && m_pb)
        if (const auto told = Json::parse(qd_playback_strips_json(m_pb)); told && told.value().isObject())
            for (const auto& [id, peak] : told.value().asObject()) {
                StripLevel& l = m_stripLevels[qd_id(std::strtoull(id.c_str(), nullptr, 10))];
                for (std::size_t c = 0; c < 2; ++c) l.heard[c] = float(peak.asArray()[c].asNumber());
            }
    for (auto& [id, l] : m_stripLevels)
        for (std::size_t c = 0; c < 2; ++c) {
            const float before = l.now[c], held = l.held[c];
            l.now[c] = std::max(l.heard[c], l.now[c] * 0.86f);
            l.held[c] = std::max(l.heard[c], l.held[c] - 0.004f);
            l.heard[c] = 0;
            if (std::fabs(before - l.now[c]) > 1e-4f || held != l.held[c]) moved = true;
        }
    return moved || !m_riding.empty();
}

// ---------------------------------------------------------------- the panel

void Editor::paintAudioMixer(const Rect& b) {
    if (!m_project) return;
    m_mixerSeen = std::chrono::steady_clock::now();
    const Json all = Json::parse(qd_mixer_json(m_project, m_seq, m_position)).value();
    const auto& strips = all.asArray();
    if (strips.empty()) return;
    const bool rack = prefBool("Mixer", "Effects and Sends", false);
    const float bottom = b.bottom() - kTransport;
    const Rect area{b.x + kRail, b.y, b.w - kRail, bottom - b.y};
    // Every strip holds the same things at the same heights; what is left over goes to the faders. Too low a panel scrolls.
    const float rackH = rack ? 2 * kSlots * kSlot + 8 + 66 + 8 : 0;
    const float above = 8 + rackH + 24 + 66 + 24 + 26, below = 22 + 26, least = above + 110 + below;
    const float high = std::max(area.h, least);
    m_mixerY = std::clamp(m_mixerY, 0.f, high - area.h);
    const Rect mixR{area.right() - kStrip - 4, area.y, kStrip, area.h};
    const Rect lane{area.x, area.y, std::max(0.f, mixR.x - kGap - area.x), area.h};
    const float wide = float(strips.size() - 1) * (kStrip + kGap);
    m_mixerX = std::clamp(m_mixerX, 0.f, std::max(0.f, wide - lane.w));
    hit(area, "mix:area").wheel = [this, tall = high > area.h + 1](float notches, unsigned mods) {
        (tall && !(mods & ModShift) ? m_mixerY : m_mixerX) -= notches * 40;
    };
    const auto name = [&](qd_id id) -> std::string {
        for (const Json& s : strips)
            if (idOf(s.at("id")) == id) return s.at("name").asString();
        return shownText("Mix");
    };
    // Which submixes sound of this strip may go to: not itself, and none that already plays into it.
    const auto reaches = [&](qd_id from, qd_id to) {
        std::vector<qd_id> ahead{from};
        std::set<qd_id> seen;
        while (!ahead.empty()) {
            const qd_id at = ahead.back();
            ahead.pop_back();
            if (at == to) return true;
            if (!seen.insert(at).second) continue;
            for (const Json& s : strips)
                if (idOf(s.at("id")) == at) {
                    if (idOf(s.at("output"))) ahead.push_back(idOf(s.at("output")));
                    for (const Json& one : s.at("sends").asArray()) ahead.push_back(idOf(one.at("to")));
                }
        }
        return false;
    };
    const auto submixItems = [&](qd_id strip, qd_id now) {
        std::vector<MenuItem> out;
        for (const Json& s : strips)
            if (s.at("kind").asString() == "submix" && !reaches(idOf(s.at("id")), strip))
                out.push_back(item(s.at("name").asString(), "to:" + s.at("id").dump(0), idOf(s.at("id")) == now));
        return out;
    };
    const auto chosenSubmix = [](const std::string& pick) { return qd_id(std::strtoull(pick.c_str() + (pick.size() > 4 && pick[3] == '"' ? 4 : 3), nullptr, 10)); };

    const auto paintStrip = [&](const Json& s, float x, const Rect& within) {
        const qd_id id = idOf(s.at("id"));
        const std::string sid = std::to_string(id), kind = s.at("kind").asString();
        const bool master = kind == "mix", submix = kind == "submix";
        const std::size_t firstHit = m_nextHits.size();
        m_c->pushClip(within);
        const Rect r{x, area.y + 4 - m_mixerY, kStrip, high - 8};
        m_c->fillRoundRect(r, 4, T(master ? rgb(0x262626) : submix ? rgb(0x242424) : rgb(0x222222)));
        const float left = r.x + 6, w = kStrip - 12, cx = r.x + kStrip / 2;
        float y = r.y + 4;
        if (rack) {
            const auto& fx = s.at("effects").asArray();
            const auto& sends = s.at("sends").asArray();
            auto& pick = m_mixerPick.try_emplace(id, 0, 0).first->second;
            const auto slot = [&](int i, bool send) {
                const Rect f{left, y, w, kSlot - 2};
                const std::string hid = "mix:" + std::string(send ? "send:" : "fx:") + sid + ":" + std::to_string(i);
                const bool full = i < int(send ? sends.size() : fx.size()), chosen = full && pick.first == (send ? kSlots : 0) + i;
                const bool on = full && (send ? !sends[std::size_t(i)].at("muted").asBool() : fx[std::size_t(i)].at("enabled").asBool());
                m_c->fillRoundRect(f, 2, T(chosen ? C::accentSoft : C::field));
                if (chosen || hot(hid)) m_c->strokeRoundRect(f, 2, 1, T(chosen ? C::accent : C::fieldRing));
                if (full) {
                    const std::string label = send ? name(idOf(sends[std::size_t(i)].at("to"))) : shownText(fx[std::size_t(i)].at("name").asString());
                    ownText(label, {f.x + 6, f.y + 1, f.w - 24, 13}, 10.5f, on ? C::text : C::textOff);
                    if (!on) m_c->fillRect({f.x + 5, f.y + kSlot / 2 - 1, std::min(f.w - 24, measure(label, 10.5f)) + 2, 1}, T(C::textOff));
                }
                icon("chevron-down", {f.right() - 13, f.y + 4, 8, 8}, C::textFaint);
                auto& h = hit(f, hid, Cursor::Hand);
                h.tip = shownText(send ? "Send" : "Effect");
                h.tipBody = shownText(full ? "Click to set it below, right-click for more" : "Click to add one");
                const auto open = [this, i, send, full, id, s, submixes = submixItems(id, full && send ? idOf(sends[std::size_t(i)].at("to")) : 0), chosenSubmix](const Mouse& m) {
                    std::vector<MenuItem> items;
                    if (!send) {
                        const Json now = full ? s.at("effects").asArray()[std::size_t(i)] : Json();
                        if (full) {
                            items = {item("Edit…", "edit"), item("Bypass", "bypass", !now.at("enabled").asBool()), line(), item("Move Up", "up", false, i > 0),
                                     item("Move Down", "down", false, i + 1 < int(s.at("effects").size())), item("Clear", "none"), line()};
                        }
                        std::map<std::string, MenuItem> groups;
                        for (const Json& e : soundEffects().asArray()) {
                            const std::string type = e.at("type").asString(), cat = e.at("category").asString();
                            if (type.starts_with("atrans.") || cat.find("Transition") != std::string::npos) continue;
                            MenuItem& g = groups[cat];
                            g.label = cat;
                            g.submenu = true;
                            g.items.push_back(item(e.at("name").asString(), type));
                        }
                        for (auto& [cat, g] : groups) items.push_back(std::move(g));
                        const std::string pick = menu(items, m.x, m.y);
                        if (pick.empty()) return;
                        const qd_id was = full ? idOf(now.at("id")) : 0;
                        const Step one(*this);
                        if (pick == "edit") return openSoundWindow(id, was);
                        if (pick == "bypass") qd_clip_effect_edit(m_project, m_seq, id, was, "enable", now.at("enabled").asBool() ? 0 : 1);
                        else if (pick == "up" || pick == "down") qd_clip_effect_edit(m_project, m_seq, id, was, "move", pick == "up" ? i - 1 : i + 1);
                        else if (pick == "none") qd_clip_effect_edit(m_project, m_seq, id, was, "remove", 0);
                        else if (const qd_id made = qd_audio_effect_add(m_project, m_seq, id, 0, pick.c_str())) {
                            if (was) {  // another effect in the same slot
                                qd_clip_effect_edit(m_project, m_seq, id, was, "remove", 0);
                                qd_clip_effect_edit(m_project, m_seq, id, made, "move", i);
                            }
                            m_mixerPick[id] = {full ? i : int(s.at("effects").size()), 0};
                        }
                        edited();
                        return;
                    }
                    const Json now = full ? s.at("sends").asArray()[std::size_t(i)] : Json::object();
                    items = submixes;
                    if (!items.empty()) items.push_back(line());
                    items.push_back(item("Create Submix", "new"));
                    if (full) {
                        items.push_back(line());
                        items.push_back(item("Pre-Fader", "pre", now.at("preFader").asBool()));
                        items.push_back(item("Mute", "mute", now.at("muted").asBool()));
                        items.push_back(item("Clear", "none"));
                    }
                    const std::string pick = menu(items, m.x, m.y);
                    if (pick.empty()) return;
                    const Step one(*this);
                    const int index = full ? i : int(s.at("sends").size());
                    const auto put = [&](qd_id to, bool muted, bool pre) {
                        if (!qd_track_set_send(m_project, m_seq, id, index, to, now.at("volumeDb").asNumber(0), now.at("pan").asNumber(0), muted, pre)) say(shownText(qd_last_error()));
                    };
                    const bool muted = now.at("muted").asBool(), pre = now.at("preFader").asBool();
                    if (pick == "new") put(qd_submix_add(m_project, m_seq, nullptr), muted, pre);
                    else if (pick == "pre") put(idOf(now.at("to")), muted, !pre);
                    else if (pick == "mute") put(idOf(now.at("to")), !muted, pre);
                    else if (pick == "none") put(0, false, false);
                    else put(chosenSubmix(pick), muted, pre);
                    if (pick != "none") m_mixerPick[id] = {kSlots + index, 0};
                    edited();
                };
                h.right = open;
                h.down = [this, open, full, id, at = (send ? kSlots : 0) + i, arrow = f.right() - 18](const Mouse& m) {
                    if (!full || m.x >= arrow) return open(m);
                    m_mixerPick[id] = {at, 0};
                };
                if (full && !send) h.dbl = [this, id, fxId = idOf(fx[std::size_t(i)].at("id"))](const Mouse&) { openSoundWindow(id, fxId); };
                y += kSlot;
            };
            for (int i = 0; i < kSlots; ++i) slot(i, false);
            y += 8;
            if (!master) for (int i = 0; i < kSlots; ++i) slot(i, true);
            else y += kSlots * kSlot;
            // The chosen effect or send: one of its settings at a time, on a knob.
            struct Setting { std::string label, unit, shown; double t, lo, hi; bool middle; std::function<void(double)> set; };
            std::vector<Setting> settings;
            const auto dbSetting = [](const std::string& label, double v, std::function<void(double)> set) {
                return Setting{label, "dB", dbText(v), alongOf(v), 0, 1, false, [set](double t) { set(dbAt(t)); }};
            };
            const int at = pick.first;
            if (at < kSlots && at < int(fx.size())) {
                for (const Json& p : fx[std::size_t(at)].at("info").asArray()) {
                    if (p.at("key").asString() == "preset") continue;  // its window has the presets
                    const audiofx::Limits l{p.at("min").asNumber(), p.at("max").asNumber(), p.at("unit").asString()};
                    const double v = p.at("value").asNumber();
                    settings.push_back({p.at("label").asString(), l.unit, audiofx::shown(v, l), audiofx::toSlider(v, l), l.lo, l.hi, false,
                                        [this, id, fxId = idOf(fx[std::size_t(at)].at("id")), key = p.at("key").asString(), l](double t) {
                                            qd_audio_effect_set(m_project, m_seq, id, 0, fxId, key.c_str(), audiofx::fromSlider(t, l), -1);
                                        }});
                }
            } else if (at >= kSlots && at - kSlots < int(sends.size())) {
                const Json now = sends[std::size_t(at - kSlots)];
                const auto put = [this, id, now, index = at - kSlots](double db, double pan) {
                    qd_track_set_send(m_project, m_seq, id, index, idOf(now.at("to")), db, pan, now.at("muted").asBool(), now.at("preFader").asBool());
                };
                const double db = now.at("volumeDb").asNumber(), pan = now.at("pan").asNumber();
                settings.push_back(dbSetting("Volume", db, [put, pan](double v) { put(v, pan); }));
                settings.push_back({"Balance", "", std::to_string(int(std::lround(pan * 100))), (pan + 1) / 2, -1, 1, true, [put, db](double t) { put(db, t * 2 - 1); }});
            }
            y += 4;
            if (!settings.empty()) {
                pick.second = std::clamp(pick.second, 0, int(settings.size()) - 1);
                const Setting& one = settings[std::size_t(pick.second)];
                paintKnob("mix:set:" + sid, left + 18, y + 20, 15, one.t, one.middle, true, one.set, [this] { edited(); }, nullptr);
                text(one.shown, {left + 40, y + 12, w - 40, 14}, 10.5f, C::accent, 400, 0, true);
                std::vector<std::string> labels;
                for (const Setting& p : settings) labels.push_back(p.label);
                dropdown("mix:which:" + sid, {left, y + 42, w, 18}, one.label, [this, id, labels, x0 = left, y0 = y + 60, now = pick.second] {
                    std::vector<MenuItem> items;
                    for (std::size_t i = 0; i < labels.size(); ++i) items.push_back(item(labels[i], std::to_string(i), int(i) == now));
                    if (const std::string c = menu(items, x0, y0); !c.empty()) m_mixerPick[id].second = std::atoi(c.c_str());
                });
            }
            y = r.y + 4 + rackH;
        }
        // Where its sound goes.
        if (!master)
            dropdown("mix:out:" + sid, {left, y, w, 19}, idOf(s.at("output")) ? name(idOf(s.at("output"))) : shownText("Mix"),
                     [this, id, now = idOf(s.at("output")), subs = submixItems(id, idOf(s.at("output"))), x0 = left, y0 = y + 19, chosenSubmix] {
                         std::vector<MenuItem> items{item("Mix", "to:0", now == 0)};
                         items.insert(items.end(), subs.begin(), subs.end());
                         items.push_back(line());
                         items.push_back(item("Create Submix", "new"));
                         const std::string pick = menu(items, x0, y0);
                         if (pick.empty()) return;
                         const Step one(*this);
                         const qd_id to = pick == "new" ? qd_submix_add(m_project, m_seq, nullptr) : chosenSubmix(pick);
                         if (!qd_track_set_output(m_project, m_seq, id, to)) say(shownText(qd_last_error()));
                         edited();
                     });
        y += 24;
        // Balance.
        const double pan = s.at("pan").asNumber();
        paintKnob("mix:pan:" + sid, cx, y + 22, 17, (pan + 1) / 2, true, true, [this, s](double t) { moveLevel(s, true, std::fabs(t - 0.5) < 0.012 ? 0 : t * 2 - 1); },
                  [this, id] { releaseLevel(id, true); }, [this, s, id] { moveLevel(s, true, 0); releaseLevel(id, true); });
        text("L", {cx - 34, y + 28, 12, 12}, 10, C::textFaint, 600, 1);
        text("R", {cx + 22, y + 28, 12, 12}, 10, C::textFaint, 600, 1);
        {
            const double shown = std::round(pan * 1000) / 10;
            char figure[16];
            std::snprintf(figure, sizeof figure, "%g", shown);
            valueCell("mix:panv:" + sid, cx - measure(figure, 12) / 2, y + 52, shown, "", -100, 100, 0.5, true, [this, s, id](double v) {
                moveLevel(s, true, v / 100);
                releaseLevel(id, true);
            });
        }
        y += 66;
        const int mode = int(s.at("automation").asNumber(Read));
        dropdown("mix:auto:" + sid, {left, y, w, 19}, shownText(kModes[std::clamp(mode, 0, 4)]), [this, id, mode, s, x0 = left, y0 = y + 19] {
            std::vector<MenuItem> items;
            for (int i = 0; i < 5; ++i) items.push_back(item(kModes[i], std::to_string(i), i == mode));
            items.push_back(line());
            items.push_back(item("Clear Keyframes", "clear", false, s.at("volumeAnimated").asBool() || s.at("panAnimated").asBool()));
            const std::string pick = menu(items, x0, y0);
            if (pick.empty()) return;
            const Step one(*this);
            if (pick == "clear") {
                for (const char* prop : {"volume", "pan"}) qd_track_write_levels(m_project, m_seq, id, prop, 0, 1e7, nullptr, 0);
            } else qd_track_set(m_project, m_seq, id, "automation", std::atoi(pick.c_str()));
            edited();
        });
        y += 24;
        if (!master) {
            const auto button = [&](const char* l, float bx, bool on, Color onFill, const char* tip, std::function<void()> act) {
                const Rect k{bx, y, 24, 18};
                const std::string hid = std::string("mix:") + l + ":" + sid;
                m_c->fillRoundRect(k, 3, T(on ? onFill : hot(hid) ? C::controlRaised : C::control));
                text(l, k, 10, on ? C::onAccent : C::textMuted, 700, 1);
                auto& h = hit(k, hid, Cursor::Hand);
                h.tip = shownText(tip);
                h.down = [act = std::move(act)](const Mouse&) { act(); };
            };
            const auto flip = [this, id](const char* prop, bool now) {
                return [this, id, prop, now] {
                    qd_track_set(m_project, m_seq, id, prop, now ? 0 : 1);
                    edited();
                };
            };
            const bool muted = s.at("muted").asBool(), solo = s.at("solo").asBool();
            const float bx = submix ? cx - 26 : cx - 40;
            button("M", bx, muted, C::accent, "Mute Track", flip("muted", muted));
            button("S", bx + 28, solo, C::peak, "Solo Track", flip("solo", solo));
            if (!submix) button("R", bx + 56, m_armed == id, C::renderRed, "Enable Track for Recording", [this, id] { m_armed = m_armed == id ? 0 : id; });
        }
        y += 26;
        // The fader, its scale, and the meter of what is heard.
        const float ft = y + 8, fb = r.bottom() - below - 6, h = std::max(20.f, fb - ft), fx0 = left + 16, sx = left + 30, mx = r.right() - 32;
        const auto yOf = [&](double db) { return ft + float(1 - alongOf(db)) * h; };
        const int every = h > 230 ? 6 : 12;
        for (int db = int(kTop); db >= int(kFloor); db -= 3) {
            const bool named = db % every == 0 || db == int(kTop);
            m_c->fillRect({sx - 2, std::round(yOf(db)), named ? 7.f : 4.f, 1}, T(db == 0 ? C::textMuted : named ? C::rulerMajor : C::rulerMinor));
            if (named) text(db == int(kFloor) ? "-\u221e" : std::to_string(db), {sx + 6, yOf(db) - 6, 22, 12}, 9.5f, db == 0 ? C::text : C::textFaint, 400, 2);
        }
        m_c->fillRoundRect({fx0 - 2, ft - 4, 4, h + 8}, 2, T(C::field));
        const StripLevel l = m_stripLevels.count(id) ? m_stripLevels[id] : StripLevel{};
        for (std::size_t c = 0; c < 2; ++c) {
            const float bx = mx + float(c) * 12, v = l.now[c], held = l.held[c];
            m_c->fillRect({bx, ft - 7, 11, 4}, T(held >= 0.9999f ? C::meterRed : C::meterBack));
            m_c->fillRect({bx, ft, 11, h}, T(C::meterBack));
            if (v > 0.001f) {
                const float at = yOf(20 * std::log10(v)), yellow = yOf(-18), red = yOf(-6);
                m_c->fillRect({bx, std::max(at, yellow), 11, std::max(0.f, ft + h - std::max(at, yellow))}, T(C::meterGreen));
                if (at < yellow) m_c->fillRect({bx, std::max(at, red), 11, yellow - std::max(at, red)}, T(C::meterYellow));
                if (at < red) m_c->fillRect({bx, at, 11, red - at}, T(C::meterRed));
            }
            if (held > 0.001f) m_c->fillRect({bx, yOf(20 * std::log10(held)) - 1, 11, 2}, T(C::peak));
        }
        const double db = s.at("volumeDb").asNumber();
        const std::string grip = "mix:fader:" + sid;
        const float gy = yOf(db);
        const Rect g{fx0 - 11, gy - 8, 22, 16};
        m_c->fillRoundRect({g.x, g.y + 2, g.w, g.h}, 3, rgba(0x00000066));
        m_c->fillRoundRect(g, 3, T(hot(grip) ? C::textStrong : C::text));
        m_c->fillRect({g.x + 3, gy - 0.5f, g.w - 6, 1.5f}, T(C::panel));
        auto& hand = hit({fx0 - 13, ft - 8, 26, h + 16}, grip, Cursor::SizeNS);
        hand.down = [this, s, ft, h, id, gy](const Mouse& m) {
            const float grab = std::fabs(m.y - gy) <= 9 ? m.y - gy : 0;  // on the grip it comes along as it was taken; elsewhere it jumps there
            const auto set = [this, s, ft, h, grab](const Mouse& mm) {
                const double t = 1 - std::clamp((mm.y - grab - ft) / h, 0.f, 1.f), v = dbAt(t);
                moveLevel(s, false, std::fabs(v) < 0.4 ? 0 : v);
            };
            startDrag(set, [this, id](const Mouse&) { releaseLevel(id, false); }, Cursor::SizeNS);
            if (grab == 0) set(m);
        };
        hand.dbl = [this, s, id](const Mouse&) {
            moveLevel(s, false, 0);
            releaseLevel(id, false);
        };
        // The figure under it, and the name.
        const float vy = r.bottom() - below + 9;
        if (db <= kFloor) {
            text(dbText(db), {left, vy - 7, w, 14}, 12, C::accent, 400, 1);
        } else {
            const double shown = std::round(db * 10) / 10;
            char figure[16];
            std::snprintf(figure, sizeof figure, "%g", shown);
            valueCell("mix:db:" + sid, cx - (measure(figure, 12) + 18) / 2, vy, shown, "dB", kSilence, kTop, 0.1, true, [this, s, id](double v) {
                moveLevel(s, false, v);
                releaseLevel(id, false);
            });
        }
        const int label = int(s.at("label").asNumber(0));
        const Rect plate{left - 2, r.bottom() - 24, w + 4, 20};
        const Color ground = label > 0 && label <= int(std::size(kLabels)) ? kLabels[std::size_t(label - 1)].clip : master ? C::controlRaised : submix ? rgb(0x4B5563) : rgb(0x2F6F8F);
        m_c->fillRoundRect(plate, 3, T(ground));
        std::string shown = master ? shownText("Mix") : s.at("name").asString();
        if (kind == "track") {
            int n = 0;
            for (const Json& t : strips) {
                if (t.at("kind").asString() == "track") ++n;
                if (idOf(t.at("id")) == id) break;
            }
            const std::string given = shown;
            shown = "A" + std::to_string(n);
            if (!given.empty() && given != shown) shown += "  " + given;
        }
        ownText(shown, {plate.x + 5, plate.y + 3, plate.w - 10, 14}, 11, master ? C::text : T(C::white), 600, 1);  // white in both themes on a coloured plate
        if (!master) {
            auto& n = hit(plate, "mix:name:" + sid, Cursor::Hand);
            n.tip = shownText("Double-click to rename");
            n.down = [](const Mouse&) {};
            n.dbl = [this, id, now = s.at("name").asString(), submix](const Mouse&) {
                askText(submix ? "Rename Submix" : "Rename Track", now, [this, id](const std::string& name) {
                    if (!name.empty() && qd_track_rename(m_project, m_seq, id, name.c_str()) == 1) edited();
                });
            };
            n.right = [this, id, submix, now = s.at("name").asString()](const Mouse& m) {
                std::vector<MenuItem> items{item("Add Submix", "new")};
                if (submix) items.push_back(item("Delete Submix", "remove"));
                const std::string pick = menu(items, m.x, m.y);
                if (pick == "new") qd_submix_add(m_project, m_seq, nullptr);
                else if (pick == "remove") qd_submix_remove(m_project, m_seq, id);
                else return;
                edited();
            };
        }
        m_c->popClip();
        clipHits(firstHit, within);
    };

    float x = lane.x - m_mixerX;
    for (std::size_t i = 0; i + 1 < strips.size(); ++i, x += kStrip + kGap)
        if (x + kStrip > lane.x && x < lane.right()) paintStrip(strips[i], x, lane);
    paintStrip(strips.back(), mixR.x, mixR);
    if (strips.size() == 1) text("The sequence has no audio tracks", {lane.x, lane.y + 40, lane.w, 14}, 12, C::textOff, 400, 1);

    // The rail: opens and closes the effects and sends, and says which is which.
    iconButton("mix:rack", rack ? "chevron-down" : "chevron-right", {b.x + 1, b.y + 6, 18, 18}, 11, C::textMuted, [this, rack] {
        m_prefs[prefKey("Mixer", "Effects and Sends")] = !rack;
        savePrefs();
    });
    m_nextHits.back().tip = shownText("Show/Hide Effects and Sends");
    if (rack) {
        icon("fx", {b.x + 4, b.y + 8 + 2 * kSlot - m_mixerY, 12, 12}, C::textFaint);
        icon("export", {b.x + 4, b.y + 16 + (kSlots + 2) * kSlot - m_mixerY, 12, 12}, C::textFaint);
    }
    if (high > area.h + 1) {
        const float room = area.h - 8, h = std::max(24.f, room * area.h / high), at = area.y + 4 + (room - h) * m_mixerY / (high - area.h);
        m_c->fillRoundRect({b.x + 1, at, 3, h}, 1.5f, T(hot("mix:down") ? C::textMuted : C::controlRaised));
        hit({b.x, area.y, 6, area.h}, "mix:down", Cursor::Hand).down = [this, perPx = (high - area.h) / std::max(1.f, room - h)](const Mouse& m) {
            startDrag([this, perPx, last = m.y](const Mouse& mm) mutable {
                m_mixerY += (mm.y - last) * perPx;
                last = mm.y;
            }, nullptr, Cursor::Hand);
        };
    }
    // Under the strips: the bar that moves them, and the sequence's own transport.
    if (wide > lane.w + 1) {
        const float room = lane.w - 8, w = std::max(30.f, room * lane.w / wide), at = lane.x + 4 + (room - w) * m_mixerX / (wide - lane.w);
        const Rect knob{at, bottom - 1, w, 5};
        m_c->fillRoundRect(knob, 2.5f, T(hot("mix:scroll") ? C::textMuted : C::controlRaised));
        hit({lane.x, bottom - 4, lane.w, 10}, "mix:scroll", Cursor::Hand).down = [this, perPx = (wide - lane.w) / std::max(1.f, room - w)](const Mouse& m) {
            startDrag([this, perPx, last = m.x](const Mouse& mm) mutable {
                m_mixerX += (mm.x - last) * perPx;
                last = mm.x;
            }, nullptr, Cursor::Hand);
        };
    }
    std::size_t armed = m_tracks.size();
    for (std::size_t i = 0; i < m_tracks.size(); ++i)
        if (m_tracks[i].id == m_armed && !m_tracks[i].video) armed = i;
    const float ty = b.bottom() - 22;
    float tx = b.x + 8;
    const auto transport = [&](const char* id, const char* glyph, const char* tip, bool live, bool on, Color ink, std::function<void()> act) {
        iconButton(std::string("mix:go:") + id, glyph, {tx, ty - 1, 22, 20}, 13, live ? (on ? ink : C::textMuted) : C::textOff, live ? std::move(act) : nullptr);
        m_nextHits.back().tip = shownText(tip);
        tx += 26;
    };
    const bool runs = playing();
    transport("in", "go-in", "Go to In", true, false, C::textMuted, [this] { command("Go to In"); });
    transport("out", "go-out", "Go to Out", true, false, C::textMuted, [this] { command("Go to Out"); });
    transport("play", runs ? "pause" : "play", "Play-Stop Toggle", true, runs, C::accent, [this] {
        m_sourceActive = false;
        togglePlay();
    });
    transport("range", "play-in-out", "Play In to Out", true, false, C::textMuted, [this] { command("Play In to Out"); });
    transport("loop", "loop", "Loop", true, checked("Loop"), C::accent, [this] { command("Loop"); });
    const bool recording = m_voice.has_value(), ready = recording || armed < m_tracks.size();
    transport("record", "record", "Record", ready, recording, C::renderRed, [this, armed] { m_voice ? finishVoice(true) : startVoice(armed); });
    if (!ready) m_nextHits.back().tipWhy = shownText("Press R on the track to record on first.");
    text(timecode(m_position, m_fps), {b.right() - 110, ty + 2, 100, 14}, 11.5f, C::accent, 400, 2, true);
}

}  // namespace fd
