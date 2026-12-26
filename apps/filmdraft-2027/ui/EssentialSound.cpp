// FilmDraft Pro 2027 - Essential Sound: says what a clip is - speech, music, an effect, a place - and sets it right in the
// words of that kind. Each switch is a real sound effect on the clip, put on when it is turned on and passed over when it
// is turned off, so everything done here can be read, keyed and undone in Effect Controls too.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
qd_id idOf(const Json& j) { return j.asU64(0); }

enum Kind { None = -1, Dialogue, Music, Effects, Ambience };
constexpr const char* kKinds[] = {"Dialogue", "Music", "SFX", "Ambience"};
constexpr const char* kIcons[] = {"mic", "music", "bell", "waves"};
// What each kind is brought to: speech over everything, the rest under it.
constexpr double kLoudness[] = {-23, -25, -21, -30};

using Values = std::vector<std::pair<const char*, double>>;
struct Named {
    const char* name;
    Values set;
};
// Equalizer shapes, at full strength; the amount under them scales every gain.
const std::vector<Named>& shapes(int kind) {
    static const std::vector<Named> speech{
        {"Podcast Voice", {{"lowFreq", 110}, {"lowGain", 2}, {"p1Freq", 320}, {"p1Gain", -3}, {"p1Q", 1}, {"p2Freq", 3200}, {"p2Gain", 3}, {"p2Q", 0.9}, {"highFreq", 9000}, {"highGain", 2}}},
        {"Clearer Speech", {{"lowFreq", 120}, {"lowGain", -4}, {"p1Freq", 400}, {"p1Gain", -2.5}, {"p1Q", 1.2}, {"p2Freq", 3800}, {"p2Gain", 4.5}, {"p2Q", 0.8}, {"highFreq", 8000}, {"highGain", 1.5}}},
        {"Warm and Close", {{"lowFreq", 180}, {"lowGain", 4}, {"p1Freq", 700}, {"p1Gain", -2}, {"p1Q", 1}, {"highFreq", 7000}, {"highGain", -2}}},
        {"Telephone", {{"lowFreq", 420}, {"lowGain", -24}, {"p1Freq", 1300}, {"p1Gain", 8}, {"p1Q", 0.7}, {"highFreq", 3200}, {"highGain", -24}}},
        {"Old Radio", {{"lowFreq", 300}, {"lowGain", -18}, {"p1Freq", 1000}, {"p1Gain", 6}, {"p1Q", 0.6}, {"highFreq", 5000}, {"highGain", -14}}},
        {"Next Room", {{"lowFreq", 200}, {"lowGain", 3}, {"p1Freq", 1500}, {"p1Gain", -8}, {"p1Q", 0.6}, {"highFreq", 2200}, {"highGain", -20}}}};
    static const std::vector<Named> music{
        {"Room for Speech", {{"p1Freq", 700}, {"p1Gain", -3}, {"p1Q", 0.7}, {"p2Freq", 2600}, {"p2Gain", -6}, {"p2Q", 0.6}}},
        {"Deeper", {{"lowFreq", 110}, {"lowGain", 5}, {"highFreq", 9000}, {"highGain", 1}}},
        {"Brighter", {{"lowFreq", 160}, {"lowGain", -1}, {"highFreq", 6500}, {"highGain", 5}}},
        {"Through a Wall", {{"lowFreq", 160}, {"lowGain", 5}, {"highFreq", 1200}, {"highGain", -24}}}};
    return kind == Dialogue ? speech : music;
}
const std::vector<Named>& rooms(int kind) {
    static const std::vector<Named> speech{{"Close Up", {{"roomSize", 18}, {"damping", 60}, {"predelay", 2}}},
                                           {"Dry Room", {{"roomSize", 32}, {"damping", 75}, {"predelay", 6}}},
                                           {"Bathroom", {{"roomSize", 40}, {"damping", 10}, {"predelay", 3}}},
                                           {"Church", {{"roomSize", 94}, {"damping", 25}, {"predelay", 45}}}};
    static const std::vector<Named> wide{{"Small Room", {{"roomSize", 28}, {"damping", 55}, {"predelay", 4}}},
                                         {"Warehouse", {{"roomSize", 82}, {"damping", 30}, {"predelay", 22}}},
                                         {"Outside", {{"roomSize", 55}, {"damping", 85}, {"predelay", 60}}},
                                         {"Heavy Reverb", {{"roomSize", 100}, {"damping", 15}, {"predelay", 30}}}};
    return kind == Dialogue ? speech : wide;
}

struct Whole {  // a preset of the panel: what it turns on
    const char* name;
    std::vector<std::pair<const char*, Values>> on;
};
const std::vector<Whole>& wholes(int kind) {
    static const std::vector<Whole> of[4]{
        {{"Balanced Male Voice", {{"afx.highpass", {{"frequency", 80}}}, {"afx.compressor", {{"ratio", 3}, {"threshold", -20}, {"makeup", 3}}}, {"afx.vocal_enhancer", {{"mode", 0}, {"amount", 60}}}}},
         {"Balanced Female Voice", {{"afx.highpass", {{"frequency", 110}}}, {"afx.compressor", {{"ratio", 3}, {"threshold", -20}, {"makeup", 3}}}, {"afx.vocal_enhancer", {{"mode", 1}, {"amount", 60}}}}},
         {"Clean Up Noisy Dialogue", {{"afx.denoise", {{"amount", 60}}}, {"afx.highpass", {{"frequency", 100}}}, {"afx.deesser", {{"threshold", -32}}}, {"afx.compressor", {{"ratio", 2.5}, {"threshold", -22}, {"makeup", 2}}}}},
         {"Recorded in an Echoing Room", {{"afx.dereverb", {{"amount", 60}}}, {"afx.highpass", {{"frequency", 90}}}, {"afx.vocal_enhancer", {{"mode", 0}, {"amount", 50}}}}}},
        {{"Background Music", {{"afx.parametric_eq", {{"p1Freq", 700}, {"p1Gain", -3}, {"p1Q", 0.7}, {"p2Freq", 2600}, {"p2Gain", -6}, {"p2Q", 0.6}}}}},
         {"Even Volume", {{"afx.compressor", {{"ratio", 3}, {"threshold", -24}, {"makeup", 4}}}}}},
        {{"In a Room", {{"afx.studio_reverb", {{"roomSize", 28}, {"damping", 55}, {"predelay", 4}, {"mix", 20}}}}},
         {"Far Away", {{"afx.studio_reverb", {{"roomSize", 82}, {"damping", 60}, {"predelay", 30}, {"mix", 55}}}, {"afx.lowpass", {{"frequency", 4500}}}}}},
        {{"Wide and Soft", {{"afx.stereo_expander", {{"width", 190}}}, {"afx.lowpass", {{"frequency", 7000}}}}},
         {"Outside the Window", {{"afx.lowpass", {{"frequency", 1800}}}, {"afx.stereo_expander", {{"width", 120}}}}}}};
    return of[std::clamp(kind, 0, 3)];
}
}  // namespace

void Editor::paintEssentialSound(const Rect& all) {
    // The sound clips among what is chosen, the picture a clip is linked to left out. The panel shows the first of them, and
    // what is set is set for all.
    std::vector<std::pair<qd_id, qd_id>> heard;  // clip, track
    bool enabled = true;
    double earliest = 1e300;
    for (const ClipView& c : m_clips) {
        if (!m_selected.count(c.id) || c.track >= m_tracks.size() || m_tracks[c.track].video) continue;
        heard.emplace_back(c.id, m_tracks[c.track].id);
        if (c.start < earliest) earliest = c.start, enabled = c.enabled, std::swap(heard.front(), heard.back());
    }
    if (!heard.empty()) m_soundInfo = m_clipInfo.isObject() && idOf(m_clipInfo.at("id")) == heard.front().first ? m_clipInfo : clipJson(heard.front().first);
    if (heard.empty() || !m_soundInfo.isObject()) {
        text("Select an audio clip", {all.x, all.y + 80, all.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    const qd_id clip = heard.front().first;
    const auto again = [this, clip] {
        reloadClip();
        m_soundInfo = clipJson(clip);
    };
    const int kind = std::clamp(int(m_soundInfo.at("soundKind").asNumber(None)), int(None), int(Ambience));
    const auto say = [this, heard](int what) {
        return [this, heard, what](const Mouse&) {
            {
                const Step one(*this);
                for (const auto& [id, track] : heard) qd_clip_set_sound_kind(m_project, m_seq, id, what);
            }
            edited();
        };
    };

    m_soundPanelScroll = std::clamp(m_soundPanelScroll, 0.f, std::max(0.f, m_soundPanelLength - all.h));
    hit(all, "es:list").wheel = [this](float notches, unsigned) { m_soundPanelScroll -= notches * 44; };
    const std::size_t firstHit = m_nextHits.size();
    m_c->pushClip(all);
    const Rect b{all.x, all.y - m_soundPanelScroll, all.w - 8, all.h};
    float y = b.y + 8;
    ownText(heard.size() > 1 ? std::to_string(heard.size()) + " " + shownText("clips") : m_soundInfo.at("name").asString(), {b.x + 10, y, b.w - 20, 14}, 12, C::textStrong, 600);
    y += 24;

    if (kind == None) {  // it is not said what it is yet: that comes first
        text("What kind of sound is this clip?", {b.x + 10, y, b.w - 20, 14}, 12, C::textMuted);
        y += 24;
        for (int i = 0; i < 4; ++i) {
            const Rect r{b.x + 10, y, b.w - 20, 34};
            const std::string id = std::string("es:kind:") + kKinds[i];
            m_c->fillRoundRect(r, 5, T(lit(id, C::controlRaised, C::control)));
            icon(kIcons[i], {r.x + 12, r.y + 10, 14, 14}, C::accent);
            text(kKinds[i], {r.x + 36, r.y + 10, r.w - 40, 14}, 12.5f, C::text);
            hit(r, id, Cursor::Hand).down = say(i);
            y += 40;
        }
        m_c->popClip();
        clipHits(firstHit, all);
        m_soundPanelLength = y - b.y + 8;
        return;
    }
    {
        const Rect r{b.x + 10, y, b.w - 20, 28};
        m_c->fillRoundRect(r, 5, T(C::accentSoft));
        icon(kIcons[kind], {r.x + 10, r.y + 7, 14, 14}, C::accent);
        text(kKinds[kind], {r.x + 32, r.y + 7, 160, 14}, 12.5f, C::textStrong, 600);
        const Rect clear{r.right() - 78, r.y + 4, 72, 20};
        text("Clear", {clear.x, clear.y + 3, clear.w - 6, 14}, 11.5f, lit("es:clear", C::text, C::textMuted), 400, 2);
        hit(clear, "es:clear", Cursor::Hand).down = say(None);
        y += 38;
    }

    // The clip's effect of a type: what is on it now. By value: every setter reads the clip again.
    struct Now {
        qd_id id = 0;
        bool on = false;
        std::map<std::string, double> set;
    };
    const auto lookIn = [](const Json& info, const std::string& type) {
        Now n;
        if (!info.isObject()) return n;
        for (const Json& e : info.at("audioEffects").asArray())
            if (e.at("type").asString() == type) {
                n.id = idOf(e.at("id"));
                n.on = e.at("enabled").asBool();
                for (const auto& [key, v] : e.at("params").asObject()) n.set[key] = v.asNumber();
                break;
            }
        return n;
    };
    const auto look = [this, lookIn](const std::string& type) { return lookIn(m_soundInfo, type); };
    // Turns an effect on - put on the clip when it is not there - and gives it these settings.
    const auto give = [this, heard, lookIn, again](const std::string& type, const Values& set) {
        for (const auto& [id, track] : heard) {
            Now n = lookIn(heard.size() == 1 ? m_soundInfo : clipJson(id), type);
            if (!n.id) n.id = qd_audio_effect_add(m_project, m_seq, track, id, type.c_str());
            else if (!n.on) qd_clip_effect_edit(m_project, m_seq, id, n.id, "enable", 1);
            for (const auto& [key, v] : set)
                if (n.id && (!n.set.count(key) || std::fabs(n.set[key] - v) > 1e-6)) qd_audio_effect_set(m_project, m_seq, track, id, n.id, key, v, -1);
        }
        again();
    };
    const auto turn = [this, heard, lookIn, again](const std::string& type, bool on) {  // one that is there, off or on
        for (const auto& [id, track] : heard)
            if (const Now n = lookIn(heard.size() == 1 ? m_soundInfo : clipJson(id), type); n.id && n.on != on) qd_clip_effect_edit(m_project, m_seq, id, n.id, "enable", on);
        again();
    };
    const auto off = [turn](const std::string& type) { turn(type, false); };
    const auto step = [this](std::function<void()> act) {
        return [this, act = std::move(act)] {
            {
                const Step one(*this);
                act();
            }
            edited();
        };
    };
    const auto toggle = [&](const std::string& id, float x, float cy, bool on, std::function<void()> act) {  // a switch, its knob to the right when on
        const Rect r{x + 26 - kSmall.switchWidth, cy - kSmall.switchHeight / 2, kSmall.switchWidth, kSmall.switchHeight};
        switchMark(id, r, on, true);
        auto& h = hit({r.x - 4, r.y - 4, r.w + 8, r.h + 8}, id, Cursor::Hand);
        h.gives = true;
        h.down = [act = std::move(act)](const Mouse&) { act(); };
    };
    // A part of the panel: opened by its triangle, and its switch turns all of its effects off and on together.
    const auto part = [&](const char* name, const std::vector<const char*>& types) {
        const std::string id = std::string("es:part:") + name;
        const bool open = !m_soundFolded.count(name);
        if (m_soundSeek == name) m_soundSeek.clear(), m_soundPanelScroll = y - b.y, m_host.invalidate();
        m_c->fillRect({b.x, y, b.w, 1}, T(C::barBorder));
        chevron(id, open, {b.x + 9, y + 12, 10, 10}, C::textMuted);
        text(name, {b.x + 26, y + 10, b.w - 80, 14}, 12, C::textStrong, 600);
        hit({b.x, y + 2, b.w - 46, 28}, id, Cursor::Hand).down = [this, name = std::string(name)](const Mouse&) {
            if (!m_soundFolded.erase(name)) m_soundFolded.insert(name);
        };
        if (!types.empty()) {
            bool any = false, there = false;
            for (const char* t : types) {
                const Now n = look(t);
                any = any || n.on;
                there = there || n.id;
            }
            toggle(id + ":on", b.right() - 38, y + 17, any, there ? step([types, turn, any] {
                for (const char* t : types) turn(t, !any);
            }) : std::function<void()>([this, name = std::string(name)] { m_soundFolded.erase(name); }));
        }
        y += 34;
        return open;
    };
    // One setting: a tick that turns it on, and a slider for how much. lo and hi are the effect's own values at 0 and 10.
    const float sliderX = b.x + 138, sliderW = std::max(30.f, b.w - 138 - 74);
    const auto amount = [&](const char* label, const std::string& type, const char* key, double lo, double hi, double first, const char* fmt, bool ten, const Values& with) {
        const Now n = look(type);
        const double v = n.id && n.set.count(key) ? n.set.at(key) : first;
        const auto shownOf = [&](double x) {
            char s[32];
            std::snprintf(s, sizeof s, fmt, ten ? (x - lo) / (hi - lo) * 10 : x);
            return std::string(s);
        };
        const std::string id = "es:" + type + ":" + key;
        bool on = n.on;
        checkBox(id + ":on", b.x + 14, y + 1, on, label, true, [step, give, off, type, key, first, with, fresh = !n.id](bool now) {
            step([=] {
                if (!now) return off(type);
                Values set = fresh ? with : Values{};
                if (fresh) set.push_back({key, first});
                give(type, set);
            })();
        });
        const float t = float(std::clamp((v - lo) / (hi - lo), 0.0, 1.0)), cy = y + 8;
        sliderMark(id, sliderX, sliderX + sliderW, cy, t, on);
        text(shownOf(v), {sliderX + sliderW + 8, y + 1, 58, 14}, 11.5f, on ? C::accent : C::textOff, 400, 2, true);
        auto& h = hit({sliderX - 7, cy - 9, sliderW + 14, 18}, id, Cursor::Hand);
        h.down = [this, give, type, key, lo, hi, x = sliderX, w = sliderW, with, fresh = !n.id](const Mouse& m) {
            if (fresh) {
                beginStep();
                give(type, with);
            }
            const auto set = [give, type, key, lo, hi, x, w](const Mouse& mm) { give(type, {{key, lo + std::clamp((mm.x - x) / w, 0.f, 1.f) * (hi - lo)}}); };
            startDrag(set, [this](const Mouse&) { edited(); }, Cursor::Hand);
            set(m);
        };
        h.dbl = [step, give, type, key, first](const Mouse&) { step([=] { give(type, {{key, first}}); })(); };
        y += 26;
    };
    // A shape chosen by name, and how strongly it is applied. Which one it is is read back from the effect's own settings.
    const auto shaped = [&](const char* label, const std::string& type, const std::vector<Named>& list, const char* strength, double most) {
        const Now n = look(type);
        bool on = n.on;
        double much = 0.5;
        int which = -1;
        for (std::size_t i = 0; n.id && which < 0 && i < list.size(); ++i) {
            const auto& set = list[i].set;
            double k = strength ? 1 : 0;
            bool same = true;
            for (const auto& [key, v] : set) {
                const double now = n.set.count(key) ? n.set.at(key) : 0;
                const bool scaled = !strength && std::string_view(key).ends_with("Gain");
                if (scaled && k == 0 && v != 0) k = now / v;
                same = same && std::fabs(now - (scaled ? v * k : v)) < 0.02 * std::max(1.0, std::fabs(v));
            }
            if (same && (strength || k > 0)) which = int(i), much = strength ? n.set.at(strength) / most : k;
        }
        checkBox("es:" + type + ":on", b.x + 14, y + 1, on, label, true, [step, give, off, type, &list, strength, most, fresh = !n.id](bool now) {
            step([now, give, off, type, &list, strength, most, fresh] {
                if (!now) return off(type);
                Values set;
                if (fresh)
                    for (const auto& entry : list[0].set)
                        set.push_back({entry.first, !strength && std::string_view(entry.first).ends_with("Gain") ? entry.second / 2 : entry.second});
                if (fresh && strength) set.push_back({strength, most * 0.3});
                give(type, set);
            })();
        });
        std::vector<std::string> names;
        for (const Named& one : list) names.push_back(one.name);
        const auto put = [give, type, &list, strength, most](int i, double k) {
            Values set;
            if (!strength) set = {{"lowGain", 0}, {"p1Gain", 0}, {"p2Gain", 0}, {"p3Gain", 0}, {"highGain", 0}};
            for (const auto& [key, v] : list[std::size_t(i)].set) {
                const double to = !strength && std::string_view(key).ends_with("Gain") ? v * k : v;
                const auto old = std::ranges::find_if(set, [&](const auto& p) { return std::string_view(p.first) == key; });
                if (old != set.end()) old->second = to;
                else set.push_back({key, to});
            }
            if (strength) set.push_back({strength, most * k});
            give(type, set);
        };
        int picked = which;
        const Rect box{sliderX - 4, y - 3, b.right() - 12 - sliderX + 4, 22};
        choiceField("es:" + type + ":shape", box, names, picked, [step, put, much](int i) { step([=] { put(i, much); })(); });
        if (which < 0 && n.id) text("(Custom)", {box.x + 8, box.y + 4, box.w - 30, 14}, 12, C::textMuted);
        y += 27;
        const float t = float(std::clamp(much, 0.0, 1.0)), cy = y + 8;
        const bool live = on && which >= 0;
        text("Amount", {b.x + 36, y + 1, 90, 14}, 12, live ? C::textMuted : C::textOff);
        sliderMark("es:" + type + ":much", sliderX, sliderX + sliderW, cy, t, live);
        char s[16];
        std::snprintf(s, sizeof s, "%.1f", much * 10);
        text(s, {sliderX + sliderW + 8, y + 1, 58, 14}, 11.5f, live ? C::accent : C::textOff, 400, 2, true);
        if (live) hit({sliderX - 7, cy - 9, sliderW + 14, 18}, "es:" + type + ":much", Cursor::Hand).down = [this, put, which, x = sliderX, w = sliderW](const Mouse& m) {
            const auto set = [put, which, x, w](const Mouse& mm) { put(which, std::clamp((mm.x - x) / w, 0.02f, 1.f)); };
            startDrag(set, [this](const Mouse&) { edited(); }, Cursor::Hand);
            set(m);
        };
        y += 26;
    };
    const auto note = [&](const char* s) {
        text(s, {b.x + 26, y, b.w - 38, 14}, 11, C::textFaint);
        y += 20;
    };

    // The panel's own presets.
    {
        text("Preset", {b.x + 14, y + 4, 80, 14}, 12, C::textMuted);
        std::vector<std::string> names{"(Default)"};
        for (const Whole& w : wholes(kind)) names.push_back(w.name);
        int now = 0;
        for (std::size_t i = 0; i < wholes(kind).size(); ++i) {
            bool same = true;
            for (const auto& [type, set] : wholes(kind)[i].on) {
                const Now n = look(type);
                same = same && n.on;
                for (const auto& [key, v] : set) same = same && n.set.count(key) && std::fabs(n.set.at(key) - v) < 0.01 * std::max(1.0, std::fabs(v));
            }
            if (same) now = int(i) + 1;
        }
        choiceField("es:preset", {b.x + 80, y, b.w - 92, 24}, names, now, [step, give, off, kind](int i) {
            step([=] {
                for (const Whole& w : wholes(kind))
                    for (const auto& [type, set] : w.on) off(type);
                if (i > 0)
                    for (const auto& [type, set] : wholes(kind)[std::size_t(i) - 1].on) give(type, set);
            })();
        });
        y += 36;
    }

    if (kind == Dialogue && part("Enhance Speech", {"afx.enhance_speech"})) {
        note("Lifts a voice out of its noise and its room.");
        const Now n = look("afx.enhance_speech");
        dialogButton("es:enhance", {b.x + 26, y, 96, 24}, n.on ? "Remove" : "Enhance", true, step([give, off, on = n.on] {
            if (on) off("afx.enhance_speech");
            else give("afx.enhance_speech", {});
        }));
        y += 34;
        if (n.on) amount("Mix Amount", "afx.enhance_speech", "mix", 0, 100, 70, "%.1f", true, {});
        y += 4;
    }
    if (part("Loudness", {})) {
        char s[64];
        std::snprintf(s, sizeof s, "%.0f LUFS", kLoudness[kind]);
        dialogButton("es:match", {b.x + 26, y, 96, 24}, "Auto-Match", true, [this, heard, kind, again] {
            {
                const Step one(*this);
                for (const auto& [id, track] : heard) {
                    const auto c = std::ranges::find(m_clips, id, &ClipView::id);
                    if (c == m_clips.end()) continue;
                    bool heardIt = false;
                    const double now = measureTrackLufs(0, heardIt, id);  // the clip alone, not what plays with it
                    if (!heardIt || now < -70) {
                        m_host.ask("Loudness", "The clip's loudness could not be measured.", 1);
                        break;
                    }
                    const double was = c->volumeDb, gain = std::clamp(was + (kLoudness[kind] - now), -40.0, 15.0);
                    addVolume(id, gain - was);
                    m_matched[id] = kLoudness[kind];
                }
            }
            again();
            edited();
        });
        text(m_matched.count(clip) ? shownText("Matched to") + " " + s : shownText("Target") + " " + s, {b.x + 132, y + 5, b.w - 140, 14}, 11.5f, C::textMuted);
        y += 38;
    }
    if (kind == Dialogue && part("Repair", {"afx.denoise", "afx.highpass", "afx.hum_remover", "afx.deesser", "afx.dereverb"})) {
        amount("Reduce Noise", "afx.denoise", "amount", 0, 100, 50, "%.1f", true, {});
        amount("Reduce Rumble", "afx.highpass", "frequency", 20, 220, 80, "%.0f Hz", false, {});
        amount("DeHum", "afx.hum_remover", "harmonics", 1, 8, 4, "%.1f", true, {{"frequency", 50}});
        if (const Now n = look("afx.hum_remover"); n.on)
            for (const double hz : {50.0, 60.0}) {
                const std::string label = std::to_string(int(hz)) + " Hz";
                soundRadio("es:hum:" + label, b.x + 36 + (hz > 55 ? 80 : 0), y, std::fabs(n.set.at("frequency") - hz) < 1, label, step([give, hz] { give("afx.hum_remover", {{"frequency", hz}}); }));
                if (hz > 55) y += 24;
            }
        amount("DeEss", "afx.deesser", "threshold", 0, -60, -30, "%.1f", true, {});
        amount("Reduce Reverb", "afx.dereverb", "amount", 0, 100, 50, "%.1f", true, {});
        y += 4;
    }
    if (kind == Dialogue && part("Clarity", {"afx.compressor", "afx.parametric_eq", "afx.vocal_enhancer"})) {
        amount("Dynamics", "afx.compressor", "ratio", 1, 8, 3, "%.1f", true, {{"threshold", -22}, {"makeup", 3}, {"attack", 8}, {"release", 140}});
        shaped("EQ", "afx.parametric_eq", shapes(kind), nullptr, 1);
        amount("Vocal Enhancer", "afx.vocal_enhancer", "amount", 0, 100, 60, "%.1f", true, {});
        if (const Now n = look("afx.vocal_enhancer"); n.on) {
            const int tone = int(std::lround(n.set.count("mode") ? n.set.at("mode") : 0));
            soundRadio("es:tone:high", b.x + 36, y, tone == 1, shownText("High Tone"), step([give] { give("afx.vocal_enhancer", {{"mode", 1}}); }));
            soundRadio("es:tone:low", b.x + 146, y, tone == 0, shownText("Low Tone"), step([give] { give("afx.vocal_enhancer", {{"mode", 0}}); }));
            y += 24;
        }
        y += 4;
    }
    if (kind == Music && part("Clarity", {"afx.compressor", "afx.parametric_eq"})) {
        amount("Dynamics", "afx.compressor", "ratio", 1, 8, 2, "%.1f", true, {{"threshold", -24}, {"makeup", 2}});
        shaped("EQ", "afx.parametric_eq", shapes(kind), nullptr, 1);
        y += 4;
    }
    if (kind != Music && part("Creative", {"afx.studio_reverb"})) {
        shaped("Reverb", "afx.studio_reverb", rooms(kind), "mix", 100);
        y += 4;
    }
    if (kind == Ambience && part("Stereo Width", {"afx.stereo_expander"})) {
        amount("Width", "afx.stereo_expander", "width", 100, 300, 160, "%.1f", true, {});
        y += 4;
    }
    if (kind == Effects && part("Pan", {})) {
        const double pan = m_soundInfo.at("pan").asNumber();
        text("Position", {b.x + 26, y + 1, 90, 14}, 12, C::textMuted);
        const float t = float(std::clamp((pan + 1) / 2, 0.0, 1.0)), cy = y + 8;
        sliderMark("es:pan", sliderX, sliderX + sliderW, cy, t);
        const int v = int(std::lround(pan * 100));
        text(v == 0 ? std::string("0") : (v < 0 ? "L " : "R ") + std::to_string(std::abs(v)), {sliderX + sliderW + 8, y + 1, 58, 14}, 11.5f, C::accent, 400, 2, true);
        auto& h = hit({sliderX - 7, cy - 9, sliderW + 14, 18}, "es:pan", Cursor::Hand);
        const auto put = [this, heard, again](double p) {
            for (const auto& [id, track] : heard) qd_clip_set_pan(m_project, m_seq, id, std::fabs(p) < 0.03 ? 0 : p);
            again();
        };
        h.down = [this, put, x = sliderX, w = sliderW](const Mouse& m) {
            const auto set = [put, x, w](const Mouse& mm) { put(std::clamp((mm.x - x) / w, 0.f, 1.f) * 2 - 1); };
            startDrag(set, [this](const Mouse&) { edited(); }, Cursor::Hand);
            set(m);
        };
        h.dbl = [this, put](const Mouse&) {
            put(0);
            edited();
        };
        y += 30;
    }
    if ((kind == Music || kind == Ambience) && part("Duration", {})) y = remixRows(b, y, sliderX, sliderW);
    if ((kind == Music || kind == Ambience) && part("Ducking", {})) {
        note("Goes down while the other audio tracks are heard.");
        dialogButton("es:duck", {b.x + 26, y, 150, 24}, "Generate Keyframes…", true, [this] { openClipDialog("auto-duck"); });
        y += 38;
    }
    if (part("Clip Volume", {})) {
        const double db = m_soundInfo.at("volumeDb").asNumber();
        text("Level", {b.x + 26, y + 1, 90, 14}, 12, C::textMuted);
        const auto along = [](double v) { return std::clamp((v + 40) / 55, 0.0, 1.0); };
        const float t = float(along(db)), cy = y + 8;
        sliderMark("es:level", sliderX, sliderX + sliderW, cy, t);
        if (std::fabs(along(0) - t) * sliderW > 9) m_c->fillRect({sliderX + sliderW * float(along(0)), cy - 5, 1, 10}, T(C::textFaint));
        char s[24];
        std::snprintf(s, sizeof s, "%.1f dB", std::fabs(db) < 0.05 ? 0.0 : db);
        text(s, {sliderX + sliderW + 4, y + 1, 62, 14}, 11.5f, C::accent, 400, 2, true);
        auto& h = hit({sliderX - 7, cy - 9, sliderW + 14, 18}, "es:level", Cursor::Hand);
        h.down = [this, heard, again, x = sliderX, w = sliderW](const Mouse& m) {
            const auto set = [this, heard, again, x, w](const Mouse& mm) {
                const double v = -40 + std::clamp((mm.x - x) / w, 0.f, 1.f) * 55;
                for (const auto& [id, track] : heard) setVolumeHere(id, std::fabs(v) < 0.6 ? 0 : v);
                again();
            };
            startDrag(set, [this](const Mouse&) { edited(); }, Cursor::Hand);
            set(m);
        };
        h.dbl = [this, heard](const Mouse&) {
            {
                const Step one(*this);
                for (const auto& [id, track] : heard) setVolumeHere(id, 0);
            }
            edited();
        };
        y += 26;
        bool muted = !enabled;
        checkBox("es:mute", b.x + 26, y, muted, "Mute", true, [this, heard](bool now) {
            {
                const Step one(*this);
                for (const auto& [id, track] : heard) qd_clip_set_enabled(m_project, m_seq, id, now ? 0 : 1);
            }
            edited();
        });
        y += 30;
    }
    m_c->popClip();
    clipHits(firstHit, all);
    m_soundPanelLength = y - b.y + 8;
    if (m_soundPanelLength > all.h) {
        const float room = all.h - 8, h = std::max(24.f, room * all.h / m_soundPanelLength), top = all.y + 4 + (room - h) * m_soundPanelScroll / (m_soundPanelLength - all.h);
        m_c->fillRoundRect({all.right() - 7, top, 4, h}, 2, T(lit("es:scroll", C::textMuted, C::controlRaised)));
        hit({all.right() - 9, all.y, 9, all.h}, "es:scroll", Cursor::Hand).down = [this, perPx = (m_soundPanelLength - all.h) / std::max(1.f, room - h)](const Mouse& m) {
            startDrag([this, perPx, last = m.y](const Mouse& mm) mutable {
                m_soundPanelScroll += (mm.y - last) * perPx;
                last = mm.y;
            }, nullptr, Cursor::Hand);
        };
    }
}

}  // namespace fd
