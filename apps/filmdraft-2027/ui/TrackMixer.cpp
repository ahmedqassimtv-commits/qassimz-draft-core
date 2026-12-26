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

#include "draftui/Gauges.h"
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
constexpr double kTop = 15, kFloor = -60;  // the fader's two ends; at the bottom the strip is silent
constexpr double kMeterFloor = -60;
// Where a level stands on the fader, 0 at the bottom: wide where a mix is made, narrow where it is nearly silent.
constexpr std::pair<double, double> kTaper[] = {{-60, 0}, {-37, 0.063}, {-31, 0.096}, {-25, 0.142}, {-19, 0.211}, {-16, 0.257}, {-13, 0.314}, {-10, 0.383},
                                                {-7, 0.471}, {-4, 0.575}, {-2, 0.659}, {0, 0.75}, {2, 0.789}, {4, 0.828}, {6, 0.862}, {8, 0.897}, {10, 0.929}, {13, 0.969}, {15, 1}};
constexpr double kSilence = -96;

qd_id idOf(const Json& j) { return j.asU64(0); }

double dbAt(double t) {
    if (t <= 0) return kSilence;
    const auto up = std::ranges::find_if(kTaper, [t](const auto& p) { return p.second >= t; });
    if (up == std::end(kTaper)) return kTop;
    const auto low = up == std::begin(kTaper) ? up : up - 1;
    return up == low ? low->first : low->first + (up->first - low->first) * (t - low->second) / (up->second - low->second);
}
double alongOf(double db) {
    if (db <= kFloor) return 0;
    const auto up = std::ranges::find_if(kTaper, [db](const auto& p) { return p.first >= db; });
    if (up == std::end(kTaper)) return 1;
    const auto low = up - 1;
    return low->second + (up->second - low->second) * (db - low->first) / (up->first - low->first);
}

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
                       std::function<void()> let, std::function<void()> home, bool ring) {
    t = std::clamp(t, 0.0, 1.0);
    draftui::drawKnob(*m_c, {cx, cy, radius, t, fromMiddle, hot(id), live, ring}, [this](Color c) { return T(c); });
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

namespace {
// Where a level is told in a strip's JSON.
std::string told(const std::string& level) { return level == "volume" ? "volumeDb" : level; }
std::string still(const std::string& level) {
    std::string name = told(level);
    name[0] = char(std::toupper(static_cast<unsigned char>(name[0])));
    return "still" + name;
}
}  // namespace

std::vector<std::string> Editor::levelsOf(const Json& strip) {
    const std::string panner = strip.at("panner").asString();
    if (panner == "surround") return {"volume", "pan", "depth", "center", "lfe"};
    if (panner == "none") return {"volume"};
    return {"volume", "pan"};
}

// A level moved by the hand, to `v`. Playing in a mode that writes, it is heard now and written when it is over.
void Editor::moveLevel(const Json& strip, const std::string& level, double v) {
    if (!m_project) return;
    const qd_id id = idOf(strip.at("id"));
    const int mode = int(strip.at("automation").asNumber(Read));
    const bool keyed = strip.at(level + "Animated").asBool() && mode != Off;
    if (playing() && (mode >= Latch || keyed)) {
        auto at = std::ranges::find_if(m_riding, [&](const Riding& r) { return r.strip == id && r.level == level; });
        if (at == m_riding.end()) {
            m_riding.push_back({id, level, mode, m_position, m_position, v, {}, true});
            at = m_riding.end() - 1;
        }
        at->byHand = true;
        at->value = v;
        at->points.insert(at->points.end(), {m_position, v});
        at->last = std::max(at->last, m_position);
        qd_track_hold_level(m_project, m_seq, id, level.c_str(), v, 1);
        return;
    }
    // With keyframes, all of them move by as much as the one under the playhead did.
    const double now = strip.at(told(level)).asNumber(), rest = strip.at(still(level)).asNumber();
    qd_track_set_level(m_project, m_seq, id, level.c_str(), keyed ? rest + (v - now) : v);
}

// The hand has let go.
void Editor::releaseLevel(qd_id strip, std::initializer_list<const char*> levels) {
    for (const char* level : levels) {
        const auto at = std::ranges::find_if(m_riding, [&](const Riding& r) { return r.strip == strip && r.level == level; });
        if (at == m_riding.end()) continue;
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
    const char* prop = r.level.c_str();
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
                for (const std::string& level : levelsOf(s)) {
                    const double v = s.at(told(level)).asNumber();
                    m_riding.push_back({idOf(s.at("id")), level, Write, m_position, m_position, v, {m_position, v}, false});
                    qd_track_hold_level(m_project, m_seq, idOf(s.at("id")), level.c_str(), v, 1);
                }
    }
    for (std::size_t i = m_riding.size(); i-- > 0;) {
        Riding& r = m_riding[i];
        if (m_position + 0.2 < r.last) {  // a loop, or a jump back: what was written until there stands, and it goes on from here
            const Riding again{r.strip, r.level, r.mode, m_position, m_position, r.value, {m_position, r.value}, r.byHand};
            const double here = std::exchange(m_position, r.last);
            endRide(i);
            m_position = here;
            if (!playing) continue;
            qd_track_hold_level(m_project, m_seq, again.strip, again.level.c_str(), again.value, 1);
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
                const std::size_t n = std::max<std::size_t>(2, peak.size());
                if (l.now.size() != n) l = {std::vector<float>(n), std::vector<float>(n), std::vector<float>(n)};
                for (std::size_t c = 0; c < peak.size(); ++c) l.heard[c] = float(peak.asArray()[c].asNumber());
            }
    for (auto& [id, l] : m_stripLevels)
        for (std::size_t c = 0; c < l.now.size(); ++c) {
            const float before = l.now[c], held = l.held[c];
            l.now[c] = std::max(l.heard[c], l.now[c] * 0.86f);
            l.held[c] = std::max(l.heard[c], l.held[c] - 0.004f);
            l.heard[c] = 0;
            if (std::fabs(before - l.now[c]) > 1e-4f || held != l.held[c]) moved = true;
        }
    return moved || !m_riding.empty();
}

// A fader with its scale on the left and the meter of what is heard on the right, for every mixer.
void Editor::paintFader(const std::string& grip, float left, float ft, float fb, double db, const StripLevel& l, std::function<void(double)> put, std::function<void()> let) {
    const float h = std::max(20.f, fb - ft), fx0 = left + 26, mx = left + 44, sx = mx + 26;
    const auto yOf = [&](double db) { return ft + float(1 - alongOf(db)) * h; };
    const auto meterAt = [&](double db) { return ft + float(std::clamp(db / kMeterFloor, 0.0, 1.0)) * h; };
    // The fader's levels on its left, as many as there is room for; those of the meter on its right.
    float last = -100;
    for (auto p = std::rbegin(kTaper); p != std::rend(kTaper); ++p) {
        const float at = std::round(yOf(p->first));
        m_c->fillRect({fx0 - 7, at, 14, 1}, T(p->first == 0 ? C::textMuted : C::rulerMinor));
        if (at - last < 13 || (p->first != 0 && std::fabs(at - yOf(0)) < 13) || (p->first > kFloor && yOf(kFloor) - at < 13)) continue;
        last = at;
        text(p->first <= kFloor ? "-\u221e" : std::to_string(int(p->first)), {left - 4, at - 6, 20, 12}, 10, p->first == 0 ? C::text : C::textMuted, 400, 2);
    }
    const int every = h > 170 ? 6 : h > 84 ? 12 : 24;
    for (int db = 0; db >= int(kMeterFloor); db -= 2) {
        const bool named = db % every == 0;
        m_c->fillRect({sx, std::round(meterAt(db)), named ? 5.f : 3.f, 1}, T(named ? C::rulerMajor : C::rulerMinor));
        if (named) text(db == int(kMeterFloor) ? "dB" : std::to_string(db), {sx + 4, meterAt(db) - 6, 24, 12}, 10, C::textMuted, 400, 2);
    }
    const auto themed = [this](Color c) { return T(c); };
    draftui::drawFaderLine(*m_c, fx0, ft, h, themed);
    // Two channels, or as many as there are, in the same room.
    const float each = 23.f / float(l.now.size());
    for (std::size_t c = 0; c < l.now.size(); ++c)
        draftui::drawLevel(*m_c, {.x = mx + float(c) * each, .top = ft, .width = std::max(0.6f, each - (l.now.size() > 8 ? 0.2f : 1.f)), .height = h, .now = l.now[c], .held = l.held[c]}, meterAt, themed);
    if (!put) return;
    const float gy = yOf(db);
    draftui::drawFaderGrip(*m_c, fx0, gy, hot(grip), themed);
    auto& hand = hit({fx0 - 13, ft - 8, 26, h + 16}, grip, Cursor::SizeNS);
    hand.down = [this, put, let, ft, h, gy](const Mouse& m) {
        const float grab = std::fabs(m.y - gy) <= 14 ? m.y - gy : 0;  // on the grip it comes along as it was taken; elsewhere it jumps there
        const auto set = [put, ft, h, grab](const Mouse& mm) {
            const double t = 1 - std::clamp((mm.y - grab - ft) / h, 0.f, 1.f);
            put(std::fabs(t - alongOf(0)) * h < 3 ? 0 : dbAt(t));  // it holds on to 0
        };
        startDrag(set, [let](const Mouse&) { let(); }, Cursor::SizeNS);
        if (grab == 0) set(m);
    };
    hand.dbl = [put, let](const Mouse&) {
        put(0);
        let();
    };
}

// ---------------------------------------------------------------- Audio Clip Mixer
// A strip for every sound track, for the clip that is under the playhead on it.
void Editor::paintAudioClipMixer(const Rect& b) {
    if (!m_project) return;
    m_mixerSeen = std::chrono::steady_clock::now();
    std::vector<std::size_t> own;
    for (std::size_t i = 0; i < m_tracks.size(); ++i)
        if (!m_tracks[i].video) own.push_back(i);
    if (own.empty()) return text("The sequence has no audio tracks", {b.x, b.y + 40, b.w, 14}, 12, C::textOff, 400, 1);
    constexpr float below = 48;
    const Rect area{b.x + 6, b.y, b.w - 12, b.h - 8};
    const bool tight = area.h < 8 + 74 + 26 + 72 + below;
    const float panH = tight ? 58.f : 74.f, knobR = tight ? 13.f : 20.f, high = std::max(area.h, 8 + panH + 26 + (tight ? 64.f : 72.f) + below);
    const float wide = float(own.size()) * (kStrip + kGap);
    m_clipMixerX = std::clamp(m_clipMixerX, 0.f, std::max(0.f, wide - area.w));
    m_clipMixerY = std::clamp(m_clipMixerY, 0.f, high - area.h);
    hit(area, "acm:area").wheel = [this, tall = high > area.h + 1](float notches, unsigned mods) {
        (tall && !(mods & ModShift) ? m_clipMixerY : m_clipMixerX) -= notches * 40;
    };
    const Rect upper{area.x, area.y, area.w, std::max(0.f, area.h - below - 4)};
    float x = area.x - m_clipMixerX;
    for (std::size_t n = 0; n < own.size(); ++n, x += kStrip + kGap) {
        if (x + kStrip <= area.x || x >= area.right()) continue;
        const std::size_t ti = own[n];
        const TrackView& t = m_tracks[ti];
        const auto under = std::ranges::find_if(m_clips, [&](const ClipView& c) { return c.track == ti && m_position >= c.start && m_position < c.start + c.duration; });
        const qd_id clip = under == m_clips.end() ? 0 : under->id;
        Json info;
        if (clip) {
            const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(clip) +
                                  "\",\"time\":" + std::to_string(m_position) + "}}";
            if (auto got = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"))) info = got.value().at("result");
        }
        const bool live = info.isObject(), enabled = !live || info.at("enabled").asBool();
        const double pan = live ? info.at("pan").asNumber() : 0, db = live ? info.at("volumeDb").asNumber() : 0;
        const std::string cid = std::to_string(clip), tid = std::to_string(ti);
        const float left = x + 6, cx = x + kStrip / 2;
        const std::size_t firstHit = m_nextHits.size();
        m_c->pushClip(upper);
        m_c->fillRect({x + kStrip + 1, area.y + 4, 1, area.h - 8}, T(C::divider));
        float y = area.y + 8 - m_clipMixerY;
        const auto put = [this, clip](double v) {
            qd_clip_set_pan(m_project, m_seq, clip, std::clamp(v, -1.0, 1.0));
            m_host.invalidate();
        };
        paintKnob("acm:pan:" + cid, cx, y + knobR + 3, knobR, (pan + 1) / 2, true, live, [put](double k) { put(std::fabs(k - 0.5) < 0.012 ? 0 : k * 2 - 1); },
                  [this] { edited(); }, [this, put] { put(0); edited(); }, true);
        text("L", {cx - 36, y + knobR + 14, 12, 12}, 11, live ? C::accent : C::textOff, 400, 1);
        text("R", {cx + 24, y + knobR + 14, 12, 12}, 11, live ? C::accent : C::textOff, 400, 1);
        const double panShown = std::round(pan * 1000) / 10;
        char f[16];
        std::snprintf(f, sizeof f, "%g", panShown);
        if (live) valueCell("acm:panv:" + cid, cx - measure(f, 12) / 2, y + panH - 16, panShown, "", -100, 100, 0.5, true, [this, put](double v) { put(v / 100); edited(); });
        y += panH;
        const auto button = [&](const char* l, bool diamond, float bx, bool on, Color fill, const char* tip, std::function<void()> act) {
            const Rect k{bx, y, 24, 18};
            const std::string hid = std::string("acm:") + l + tid;
            if (on) m_c->fillRoundRect(k, 3, T(fill));
            else if (act) hoverGround(hid, k, 3, C::controlRaised);
            const Ink ink = on ? C::onAccent : act ? C::textMuted : C::textOff;
            if (diamond) {
                const float mx = k.x + 12, my = k.y + 9;
                m_c->fillPolygon({{mx, my - 5}, {mx + 5, my}, {mx, my + 5}, {mx - 5, my}}, T(ink));
            }
            else text(l, k, 11, ink, on ? 700 : 400, 1);
            auto& h = hit(k, hid, act ? Cursor::Hand : Cursor::Arrow);
            h.tip = shownText(tip);
            if (act) h.down = [act = std::move(act)](const Mouse&) { act(); };
        };
        button("M", false, cx - 40, !enabled, C::accent, "Mute", clip ? std::function<void()>([this, clip, enabled] {
            qd_clip_set_enabled(m_project, m_seq, clip, enabled ? 0 : 1);
            edited();
        }) : nullptr);
        button("S", false, cx - 12, t.solo, C::peak, "Solo Track", [this, ti] {
            qd_track_set(m_project, m_seq, m_tracks[ti].id, "solo", m_tracks[ti].solo ? 0 : 1);
            edited();
        });
        const bool writes = m_clipWrites.count(t.id) > 0;  // what the hand does to the fader leaves keyframes
        button("K", true, cx + 16, writes, C::accent, "Write Keyframes", [this, id = t.id] {
            if (!m_clipWrites.erase(id)) m_clipWrites.insert(id);
        });
        y += 26;
        paintFader("acm:fader:" + cid, left, y + 8, area.y + 4 - m_clipMixerY + high - 8 - below - 6, db, m_stripLevels.count(t.id) ? m_stripLevels[t.id] : StripLevel{},
                   live ? std::function<void(double)>([this, clip, writes, start = under == m_clips.end() ? 0.0 : under->start](double v) {
                       if (writes) qd_clip_set_volume(m_project, m_seq, clip, std::clamp(v, -96.0, 15.0), std::max(0.0, m_position - start));
                       else setVolumeHere(clip, v);
                       m_host.invalidate();
                   }) : nullptr, [this] { edited(); });
        m_c->popClip();
        clipHits(firstHit, upper);
        const std::size_t firstLow = m_nextHits.size();
        m_c->pushClip(area);
        if (high > area.h + 1) m_c->fillRect({x, upper.bottom(), kStrip, 1}, T(C::divider));
        const float vy = area.bottom() - 4 - below + 9;
        const double dbShown = std::round(db * 10) / 10;
        std::snprintf(f, sizeof f, "%g", dbShown);
        if (live && db > kFloor)
            valueCell("acm:db:" + cid, left + 26 - measure(f, 12) / 2, vy, dbShown, "", kSilence, kTop, 0.1, true, [this, clip](double v) { setVolumeHere(clip, v); edited(); });
        else text(live ? "-\u221e" : "\u2014", {left + 6, vy - 7, 40, 14}, 12, live ? C::accent : C::textOff, 400, 1);
        const Rect plate{left - 2, area.bottom() - 28, kStrip - 8, 20};
        const bool chosen = clip && m_selected.count(clip);
        if (chosen) m_c->fillRoundRect(plate, 3, T(C::accentSoft));
        text("A" + std::to_string(n + 1), {plate.x + 4, plate.y + 3, 22, 14}, 12, chosen ? C::accent : C::textMuted);
        const Rect named{plate.x + 28, plate.y, plate.w - 30, plate.h};
        ownText(clip ? under->name : std::string(), {named.x, named.y + 3, named.w, 14}, 11.5f, C::text);
        m_c->fillRect({named.x, named.bottom() - 1, named.w, t.colour ? 2.f : 1.f},
                      T(t.colour ? kLabels[std::size_t(std::min<int>(t.colour, int(std::size(kLabels))) - 1)].clip : C::fieldRing));
        if (clip) hit(plate, "acm:sel:" + cid, Cursor::Hand).down = [this, clip](const Mouse&) {
            m_selected = {clip};
            refresh();
        };
        m_c->popClip();
        clipHits(firstLow, area);
    }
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
    // A low panel first gives up what is only comfort: the row of the input, the size of the knob and the length of the
    // fader; the level and the name stay in sight below whatever is scrolled.
    constexpr float below = 22 + 26;
    const bool tight = area.h < 8 + rackH + 24 + 24 + 74 + 24 + 26 + 72 + below;
    const float inputH = tight ? 0.f : 24.f, panH = tight ? 58.f : 74.f, knobR = tight ? 13.f : 20.f;
    const float above = 8 + rackH + inputH + 24 + panH + 24 + 26, least = above + (tight ? 64 : 72) + below;
    const float high = std::max(area.h, least);
    m_mixerY = std::clamp(m_mixerY, 0.f, high - area.h);
    const float wide = float(strips.size() - 1) * (kStrip + kGap);
    // The mix stands right after the tracks, and at the edge when they do not all fit.
    const Rect mixR{std::min(area.right() - kStrip - 4, area.x + wide), area.y, kStrip, area.h};
    const Rect lane{area.x, area.y, std::max(0.f, mixR.x - (area.right() - kStrip - 4 < area.x + wide ? 6 : kGap) - area.x), area.h};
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
        const Rect upper{within.x, within.y, within.w, std::max(0.f, within.h - below - 4)};
        m_c->pushClip(upper);
        const Rect r{x, area.y + 4 - m_mixerY, kStrip, high - 8};
        if (submix) m_c->fillRect(r, T(rgb(0x222222)));
        m_c->fillRect({r.right() + 1, r.y, 1, r.h}, T(C::divider));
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
                if (s.at("mixFormat").asString() == "stereo") settings.push_back({"Balance", "", std::to_string(int(std::lround(pan * 100))), (pan + 1) / 2, -1, 1, true, [put, db](double t) { put(db, t * 2 - 1); }});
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
        // What it records from: one device for all of them, the one in the preferences.
        if (kind == "track" && !tight) {
            constexpr const char* kOwn = "Default microphone";
            const std::string now = prefString("Audio Hardware", "Default input", kOwn);
            dropdown("mix:in:" + sid, {left, y, w, 19}, now.empty() || now == kOwn ? shownText("System default") : now, [this, now, x0 = left, y0 = y + 19] {
                std::vector<MenuItem> items{item("System default", kOwn, now.empty() || now == kOwn)};
                (void)audioDevices();  // asks again when it has been a while; the list that is there is shown
                {
                    std::lock_guard lk(m_devices->m);
                    if (m_devices->inputs.isArray())
                        for (const Json& d : m_devices->inputs.asArray()) items.push_back(item(d.at("name").asString(), d.at("name").asString(), d.at("name").asString() == now));
                }
                const std::string pick = menu(items, x0, y0);
                if (pick.empty()) return;
                m_prefs[prefKey("Audio Hardware", "Default input")] = pick;
                savePrefs();
            });
            m_nextHits.back().tip = shownText("Input");
        }
        y += inputH;
        // Where its sound goes.
        if (!master)
            dropdown("mix:out:" + sid, {left, y, w, 19}, idOf(s.at("output")) ? name(idOf(s.at("output"))) : shownText("Mix") + (s.at("routes").isArray() ? "  " + routesName(s) : ""),
                     [this, id, routed = s.at("routes").isArray(), now = idOf(s.at("output")), subs = submixItems(id, idOf(s.at("output"))), x0 = left, y0 = y + 19, chosenSubmix] {
                         std::vector<MenuItem> items{item("Mix", "to:0", now == 0)};
                         items.insert(items.end(), subs.begin(), subs.end());
                         items.push_back(line());
                         items.push_back(item("Create Submix", "new"));
                         if (routed) items.push_back(item("Track Output Channel Assignments…", "routes"));
                         const std::string pick = menu(items, x0, y0);
                         if (pick.empty()) return;
                         if (pick == "routes") return void(openRoutes(id));
                         const Step one(*this);
                         const qd_id to = pick == "new" ? qd_submix_add(m_project, m_seq, nullptr) : chosenSubmix(pick);
                         if (!qd_track_set_output(m_project, m_seq, id, to)) say(shownText(qd_last_error()));
                         edited();
                     });
        y += 24;
        // Balance.
        const double pan = s.at("pan").asNumber();
        const std::string panner = s.at("panner").asString();
        const bool turns = panner == "balance";
        if (!master && panner == "surround") paintSurroundTray(s, {left, y, w, panH}, tight);
        else if (!master) {
            paintKnob("mix:pan:" + sid, cx, y + knobR + 3, knobR, (pan + 1) / 2, true, turns, [this, s](double t) { moveLevel(s, "pan", std::fabs(t - 0.5) < 0.012 ? 0 : t * 2 - 1); },
                      [this, id] { releaseLevel(id, {"pan"}); }, [this, s, id] { moveLevel(s, "pan", 0); releaseLevel(id, {"pan"}); }, true);
            text("L", {cx - 36, y + knobR + 14, 12, 12}, 11, turns ? C::accent : C::textOff, 400, 1);
            text("R", {cx + 24, y + knobR + 14, 12, 12}, 11, turns ? C::accent : C::textOff, 400, 1);
            const double shown = std::round(pan * 1000) / 10;
            char figure[16];
            std::snprintf(figure, sizeof figure, "%g", shown);
            if (turns) valueCell("mix:panv:" + sid, cx - measure(figure, 12) / 2, y + panH - 16, shown, "", -100, 100, 0.5, true, [this, s, id](double v) {
                moveLevel(s, "pan", v / 100);
                releaseLevel(id, {"pan"});
            });
        }
        y += panH;
        const int mode = int(s.at("automation").asNumber(Read));
        dropdown("mix:auto:" + sid, {left, y, w, 19}, shownText(kModes[std::clamp(mode, 0, 4)]), [this, id, mode, s, x0 = left, y0 = y + 19] {
            std::vector<MenuItem> items;
            for (int i = 0; i < 5; ++i) items.push_back(item(kModes[i], std::to_string(i), i == mode));
            items.push_back(line());
            items.push_back(item("Clear Keyframes", "clear", false, std::ranges::any_of(levelsOf(s), [&](const std::string& l) { return s.at(l + "Animated").asBool(); })));
            const std::string pick = menu(items, x0, y0);
            if (pick.empty()) return;
            const Step one(*this);
            if (pick == "clear") {
                for (const std::string& level : levelsOf(s)) qd_track_write_levels(m_project, m_seq, id, level.c_str(), 0, 1e7, nullptr, 0);
            } else qd_track_set(m_project, m_seq, id, "automation", std::atoi(pick.c_str()));
            edited();
        });
        y += 24;
        if (!master) {
            const auto button = [&](const char* l, float bx, bool on, Color onFill, const char* tip, std::function<void()> act) {
                const Rect k{bx, y, 24, 18};
                const std::string hid = std::string("mix:") + l + ":" + sid;
                if (on) m_c->fillRoundRect(k, 3, T(onFill));
                else hoverGround(hid, k, 3, C::controlRaised);
                text(l, k, 11, on ? C::onAccent : C::textMuted, on ? 700 : 400, 1);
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
        const double db = s.at("volumeDb").asNumber();
        const float fx0 = left + 26;
        paintFader("mix:fader:" + sid, left, y + 8, r.bottom() - below - 6, db, m_stripLevels.count(id) ? m_stripLevels[id] : StripLevel{},
                   [this, s](double v) { moveLevel(s, "volume", v); }, [this, id] { releaseLevel(id, {"volume"}); });
        m_c->popClip();
        clipHits(firstHit, upper);
        const std::size_t firstLow = m_nextHits.size();
        m_c->pushClip(within);
        const Rect foot{r.x, area.y + 4, r.w, area.h - 8};
        if (high > area.h + 1) m_c->fillRect({within.x, upper.bottom(), within.w, 1}, T(C::divider));
        // The figure under it, and the name.
        const float vy = foot.bottom() - below + 9;
        if (db <= kFloor) {
            text(dbText(db), {fx0 - 20, vy - 7, 40, 14}, 12, C::accent, 400, 1);
        } else {
            const double shown = std::round(db * 10) / 10;
            char figure[16];
            std::snprintf(figure, sizeof figure, "%g", shown);
            valueCell("mix:db:" + sid, fx0 - measure(figure, 12) / 2, vy, shown, "", kSilence, kTop, 0.1, true, [this, s, id](double v) {
                moveLevel(s, "volume", v);
                releaseLevel(id, {"volume"});
            });
        }
        const int label = int(s.at("label").asNumber(0));
        const Rect plate{left - 2, foot.bottom() - 24, w + 4, 20};
        const Color ground = label > 0 && label <= int(std::size(kLabels)) ? kLabels[std::size_t(label - 1)].clip : master ? C::controlRaised : submix ? rgb(0x4B5563) : rgb(0x2F6F8F);
        std::string shown = master ? shownText("Mix") : s.at("name").asString();
        if (kind == "track") {
            int n = 0;
            for (const Json& t : strips) {
                if (t.at("kind").asString() == "track") ++n;
                if (idOf(t.at("id")) == id) break;
            }
            const std::string number = "A" + std::to_string(n);
            text(number, {plate.x + 2, plate.y + 3, 22, 14}, 12, C::textMuted);
            if (shown.empty()) shown = shownText("Audio") + " " + std::to_string(n);
        }
        // Its name on a line that says it can be written on, in the colour of its label.
        const Rect named = kind == "track" ? Rect{plate.x + 26, plate.y, plate.w - 28, plate.h} : plate;
        ownText(shown, {named.x + 2, named.y + 3, named.w - 4, 14}, 12, C::text, 400, 1);
        if (!master) m_c->fillRect({named.x, named.bottom() - 1, named.w, label > 0 || submix ? 2.f : 1.f}, T(label > 0 || submix ? ground : C::fieldRing));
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
        clipHits(firstLow, within);
    };

    float x = lane.x - m_mixerX;
    for (std::size_t i = 0; i + 1 < strips.size(); ++i, x += kStrip + kGap)
        if (x + kStrip > lane.x && x < lane.right()) paintStrip(strips[i], x, lane);
    paintStrip(strips.back(), mixR.x, mixR);
    if (wide > lane.w + 1) m_c->fillRect({mixR.x - 4, area.y + 4, 1, area.h - 8}, T(C::divider));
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
        m_c->fillRoundRect({b.x + 1, at, 3, h}, 1.5f, T(lit("mix:down", C::textMuted, C::controlRaised)));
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
        m_c->fillRoundRect(knob, 2.5f, T(lit("mix:scroll", C::textMuted, C::controlRaised)));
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
    text(timecode(m_position, m_fps), {b.x + kRail + 4, ty + 2, 100, 14}, 12, C::accent, 400, 0, true);
    float tx = std::max(b.x + kRail + 110, b.x + (b.w - 6 * 26) / 2);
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
}

}  // namespace fd
