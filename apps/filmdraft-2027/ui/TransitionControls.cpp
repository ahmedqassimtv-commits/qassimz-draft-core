// Effect Controls while a transition is chosen: how long it is and where it stands, how far along it begins and ends and
// how it gets from one to the other, its own settings, looks that were kept, and beside them the two clips it joins.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
std::string timecode(double seconds, double fps);
using namespace draftui;
using qd::Json;

namespace {
std::string changing(const char* key, double v) {
    Json j = Json::object();
    j[key] = v;
    return j.dump(0);
}
std::string valueOf(const std::string& key, const std::vector<double>& v) {
    Json list = Json::array();
    for (const double x : v) list.push(x);
    Json values = Json::object();
    values[key] = std::move(list);
    Json j = Json::object();
    j["values"] = std::move(values);
    return j.dump(0);
}
// Everything of a transition but its kind and its time, as qd_transition_set takes it.
std::string lookOf(const Json& mix) {
    Json j = Json::object(), values = Json::object();
    for (const char* key : {"from", "to", "easeOut", "easeIn"}) j[key] = mix.at(key).asNumber();
    j["reverse"] = mix.at("reverse").isBool() && mix.at("reverse").asBool();
    for (const Json& p : mix.at("params").asArray())
        if (p.at("type").asString() != "string") values[p.at("key").asString()] = p.at("value");
    j["values"] = std::move(values);
    return j.dump(0);
}
MenuItem rowNamed(std::string label, std::string command, bool on = false) {
    MenuItem it;
    it.label = std::move(label);
    it.command = std::move(command);
    it.checked = on;
    return it;
}
}  // namespace

// A new transition begins as it was last set as this kind's own; one of the same kind that is there already stays as it is.
int Editor::mixAt(qd_id clip, bool out, const std::string& type, double duration, double before) {
    std::string had;
    for (const ClipView& c : m_clips)
        if (c.id == clip) had = (out ? c.transOut : c.transIn).type;
    const int ok = qd_clip_set_transition_at(m_project, m_seq, clip, out, type.c_str(), duration, before);
    if (ok == 1 && !type.empty() && had != type)
        if (const std::string own = prefString("Transition looks", "default:" + type, ""); !own.empty()) (void)qd_transition_set(m_project, m_seq, clip, out, own.c_str());
    return ok;
}

bool Editor::changeTransition(const std::string& changes) {
    const auto [clip, out] = m_pickedTransition;
    if (qd_transition_set(m_project, m_seq, clip, out, changes.c_str()) != 1) return false;
    edited();
    return true;
}

// Other numbers for everything that has a range, and another seed: a look nobody planned.
void Editor::surpriseTransition(const Json& mix) {
    std::mt19937 dice{std::random_device{}()};
    Json values = Json::object();
    for (const Json& p : mix.at("params").asArray()) {
        const std::string type = p.at("type").asString(), key = p.at("key").asString();
        const double lo = p.at("min").asNumber(), hi = p.at("max").asNumber();
        Json v = Json::array();
        if (type == "float") {
            const double x = lo + std::uniform_real_distribution<double>(0, 1)(dice) * (hi - lo);
            v.push(hi - lo > 10 ? std::round(x) : x);
        } else if (type == "choice" || type == "bool") {
            v.push(double(std::uniform_int_distribution<int>(0, type == "bool" ? 1 : std::max(0, int(p.at("choices").size()) - 1))(dice)));
        } else if (type == "color") {
            for (int i = 0; i < 3; ++i) v.push(std::uniform_real_distribution<double>(0, 1)(dice));
            v.push(1.0);
        } else {
            continue;
        }
        values[key] = std::move(v);
    }
    Json j = Json::object();
    j["values"] = std::move(values);
    changeTransition(j.dump(0));
}

void Editor::transitionLooks(const Json& mix, float x, float y) {
    const std::string type = mix.at("type").asString(), key = prefKey("Transition looks", "kept:" + type);
    Json kept = Json::object();
    if (m_prefs.contains(key))
        if (auto j = Json::parse(m_prefs.at(key).asString()); j && j.value().isObject()) kept = j.value();
    std::vector<MenuItem> items;
    for (const auto& [name, look] : kept.asObject()) items.push_back(rowNamed(name, "use:" + name));
    MenuItem line;
    line.separator = true;
    if (!items.empty()) items.push_back(line);
    items.push_back(rowNamed("Save Preset…", "save"));
    if (kept.size() > 0) {
        MenuItem gone = rowNamed("Delete Preset", "");
        gone.submenu = true;
        for (const auto& [name, look] : kept.asObject()) gone.items.push_back(rowNamed(name, "gone:" + name));
        items.push_back(gone);
    }
    items.push_back(rowNamed("Set as Default", "default"));
    items.push_back(rowNamed("Reset", "reset"));
    const std::string pick = menu(items, x, y);
    if (pick.starts_with("use:")) {
        changeTransition(kept.at(pick.substr(4)).asString());
    } else if (pick == "save") {
        askText("Save Preset", transitionName(type), [this, key, kept, look = lookOf(mix)](const std::string& name) {
            if (name.empty()) return;
            Json all = kept;
            all[name] = look;
            m_prefs[key] = all.dump(0);
            savePrefs();
        });
    } else if (pick.starts_with("gone:")) {
        Json all = Json::object();
        for (const auto& [name, look] : kept.asObject())
            if (name != pick.substr(5)) all[name] = look;
        m_prefs[key] = all.dump(0);
        savePrefs();
    } else if (pick == "default") {
        m_prefs[prefKey("Transition looks", "default:" + type)] = lookOf(mix);
        savePrefs();
    } else if (pick == "reset") {
        if (const auto rest = Json::parse(qd_transition_json(m_project, 0, 0, 0, type.c_str())); rest) changeTransition(lookOf(rest.value()));
    }
    m_host.invalidate();
}

void Editor::paintTransitionControls(const Rect& b, const TransitionView& t) {
    const float split = b.w >= 480 ? std::round(b.x + b.w * 0.54f) : b.right(), valueX = b.x + std::min(150.f, (split - b.x) * 0.45f), end = split - 14;
    const double length = t.to - t.from, before = t.cut - t.from, frame = 1 / std::max(1.0, m_fps), close = 0.6 * frame;
    const auto read = Json::parse(qd_transition_json(m_project, m_seq, t.clip, t.out, nullptr));
    const Json mix = read ? read.value() : Json::object();
    const bool picture = m_tracks[t.track].video;

    const Rect body{b.x, b.y, split - b.x, b.h};
    m_mixScroll = std::clamp(m_mixScroll, 0.f, std::max(0.f, m_mixLength - body.h));
    hit(body, "tr:list").wheel = [this](float notches, unsigned) { m_mixScroll -= notches * 48; };
    m_c->pushClip(body);
    const std::size_t firstHit = m_nextHits.size();
    const float top = b.y - m_mixScroll;
    float y = top + 12;
    icon("effects/fx-transition", {b.x + 12, y, 16, 16}, C::accent);
    text(t.name, {b.x + 36, y, end - b.x - 100, 16}, 13, C::textStrong, 600);
    if (picture) {
        iconButton("tr:looks", "more", {end - S::control, y - 6, S::control, S::control}, 20, C::text, [this, mix, r = Rect{end - S::control, y + 24, 0, 0}] { transitionLooks(mix, r.x, r.y); });
        m_nextHits.back().tip = shownText("Presets");
    }
    y += 40;
    const auto label = [&](std::string_view what) { text(what, {b.x + 14, y - 7, valueX - b.x - 22, 14}, 12, C::textMuted); };
    const auto heading = [&](const char* what) {
        m_c->fillRect({b.x + 12, y - 12, end - b.x - 12, 1}, T(C::barBorder));
        text(what, {b.x + 14, y + 2, end - b.x - 28, 15}, 12, C::textStrong, 600);
        y += 34;
    };
    label("Duration");
    numberCell("tr:length", valueX, y, length, " s", frame, 60, 0.02, [this, t, before, length, frame](double v) {
        const double whole = std::max(frame, std::round(v / frame) * frame);
        setTransition(t.clip, t.out, t.type, whole, t.out ? 0 : length > 0 ? before * whole / length : 0);
    });
    text(timecode(length, m_fps), {valueX + 80, y - 7, 90, 14}, 11, C::textFaint, 400, 0, true);
    y += 28;
    const auto choose = [&](const std::string& id, const std::string& now, std::vector<MenuItem> items, std::function<void(const std::string&)> done) {
        const Rect r{valueX, y - 11, std::min(170.f, end - valueX), 22};
        m_c->fillRoundRect(r, 4, T(lit(id, C::controlRaised, C::control)));
        text(now, {r.x + 9, r.y + 4, r.w - 28, 14}, 12, C::text);
        icon("chevron-down", {r.right() - 17, r.y + 7, 9, 9}, C::textMuted);
        hit(r, id, Cursor::Hand).down = [this, r, items = std::move(items), done = std::move(done)](const Mouse&) {
            if (const std::string pick = menu(items, r.x, r.bottom() + 2); !pick.empty()) done(pick);
        };
        y += 28;
    };
    if (t.other) {
        label("Alignment");
        const char* now = std::fabs(before - length / 2) < close ? "Center at Cut" : before < close ? "Start at Cut" : before > length - close ? "End at Cut" : "Custom Start";
        choose("tr:align", now, {rowNamed("Center at Cut", "centre"), rowNamed("Start at Cut", "start"), rowNamed("End at Cut", "end")}, [this, t, length](const std::string& pick) {
            setTransition(t.clip, t.out, t.type, length, pick == "centre" ? length / 2 : pick == "end" ? length : 0);
        });
    }
    if (picture && mix.at("params").isArray()) {
        // How far along it is when it begins and when it ends.
        const double from = mix.at("from").asNumber(0), to = mix.at("to").asNumber(1), out = mix.at("easeOut").asNumber(0), in = mix.at("easeIn").asNumber(0);
        y += 8;
        heading("Timing");
        bool actual = prefBool("Effect Controls", "Show Actual Sources", false), back = mix.at("reverse").isBool() && mix.at("reverse").asBool();
        const auto percent = [&](const char* name, const char* id, const char* key, double v, double whole) {
            label(name);
            numberCell(id, valueX, y, v * 100 / whole, " %", 0, 100, 0.5, [this, key = std::string(key), whole](double to) { changeTransition(changing(key.c_str(), to / 100 * whole)); });
            y += 28;
        };
        percent("Start", "tr:from", "from", from, 1);
        percent("End", "tr:to", "to", to, 1);
        percent("Ease Out", "tr:out", "easeOut", out, 100);
        percent("Ease In", "tr:in", "easeIn", in, 100);
        // The way from one to the other, with a handle for each end.
        const Rect plot{valueX, y - 8, std::min(170.f, end - valueX), 84};
        m_c->fillRoundRect(plot, 4, T(C::field));
        const auto place = [&](double px, double py) { return Canvas::Point{plot.x + 8 + float(px) * (plot.w - 16), plot.bottom() - 8 - float(py) * (plot.h - 16)}; };
        std::vector<Canvas::Point> way;
        const double x1 = out / 100, x2 = 1 - in / 100;
        for (int i = 0; i <= 40; ++i) {
            const double s = i / 40.0, q = 1 - s;
            way.push_back(place(3 * q * q * s * x1 + 3 * q * s * s * x2 + s * s * s, 3 * q * s * s + s * s * s));
        }
        for (const auto& [a, z] : {std::pair{place(0, 0), place(x1, 0)}, std::pair{place(1, 1), place(x2, 1)}}) m_c->line(a, z, 1, T(C::textMuted));
        m_c->polyline(way, 1.5f, T(C::accent));
        for (const bool first : {true, false}) {
            const auto at = place(first ? x1 : x2, first ? 0 : 1);
            const std::string id = first ? "tr:curve:out" : "tr:curve:in";
            m_c->fillRoundRect({at.x - 4, at.y - 4, 8, 8}, 4, T(lit(id, C::textStrong, C::text)));
            hit({at.x - 8, at.y - 8, 16, 16}, id, Cursor::SizeWE).down = [this, first, plot](const Mouse&) {
                startDrag([this, first, plot](const Mouse& mm) {
                    const double v = std::clamp(double(mm.x - plot.x - 8) / double(plot.w - 16), 0.0, 1.0);
                    changeTransition(changing(first ? "easeOut" : "easeIn", std::round((first ? v : 1 - v) * 100)));
                }, nullptr, Cursor::SizeWE);
            };
        }
        y = plot.bottom() + 18;
        checkBox("tr:reverse", b.x + 14, y - 8, back, "Reverse", true, [this](bool on) {
            Json j = Json::object();
            j["reverse"] = on;
            changeTransition(j.dump(0));
        });
        checkBox("tr:actual", valueX, y - 8, actual, "Show Actual Sources", true, [this](bool on) {
            m_prefs[prefKey("Effect Controls", "Show Actual Sources")] = on;
            savePrefs();
        });
        y += 30;
        if (const Json& params = mix.at("params"); params.size() > 0) {
            heading("Settings");
            for (const Json& p : params.asArray()) {
                const std::string key = p.at("key").asString(), kind = p.at("type").asString(), id = "tr:set:" + key;
                std::vector<double> now;
                for (const Json& v : p.at("value").asArray()) now.push_back(v.asNumber());
                if (now.empty() || kind == "string") continue;
                const double lo = p.at("min").asNumber(), hi = p.at("max").asNumber();
                label(p.at("label").asString());
                if (kind == "choice") {
                    std::vector<MenuItem> items;
                    std::string name;
                    for (std::size_t i = 0; i < p.at("choices").size(); ++i) {
                        const std::string one = p.at("choices").asArray()[i].asString();
                        if (std::size_t(std::max(0.0, now[0])) == i) name = one;
                        items.push_back(rowNamed(one, std::to_string(i), std::size_t(std::max(0.0, now[0])) == i));
                    }
                    choose(id, name, std::move(items), [this, key](const std::string& pick) { changeTransition(valueOf(key, {std::atof(pick.c_str())})); });
                    continue;
                }
                if (kind == "bool") {
                    bool on = now[0] != 0;
                    checkBox(id, valueX, y - 8, on, on ? "On" : "Off", true, [this, key](bool x) { changeTransition(valueOf(key, {x ? 1.0 : 0.0})); });
                } else if (kind == "color" && now.size() == 4) {
                    const bool coded = p.at("coded").isBool() && p.at("coded").asBool();
                    std::array<double, 3> seen{};
                    for (std::size_t i = 0; i < 3; ++i) seen[i] = std::clamp(coded ? now[i] : codeOf(now[i]), 0.0, 1.0);
                    const auto part = [&](std::size_t i) { return std::uint32_t(std::lround(seen[i] * 255)); };
                    const Rect swatch{valueX, y - 8, 36, 16};
                    m_c->fillRoundRect(swatch, 3, rgb(part(0) << 16 | part(1) << 8 | part(2)));
                    m_c->strokeRoundRect(swatch, 3, 1, T(lit(id, C::text, C::pillRing)));
                    hit(swatch, id, Cursor::Hand).down = [this, seen, key, coded, alpha = now[3]](const Mouse&) {
                        pickFrom(seen, [this, key, coded, alpha](const std::array<double, 3>& c) {
                            const auto kept = [coded](double v) { return coded ? v : lightOf(v); };
                            changeTransition(valueOf(key, {kept(c[0]), kept(c[1]), kept(c[2]), alpha}));
                        });
                    };
                } else {
                    for (std::size_t i = 0; i < now.size(); ++i) {
                        const std::string unit = p.at("unit").asString();
                        numberCell(i ? id + ":y" : id, valueX + float(i) * 80, y, now[i], unit.empty() ? "" : unit == "%" ? " %" : unit.c_str(), lo, hi, (hi - lo) / 250, [this, key, now, i](double v) {
                            auto all = now;
                            all[i] = v;
                            changeTransition(valueOf(key, all));
                        });
                    }
                }
                y += 28;
            }
            const float w = buttonWidth("Surprise Me", 90, 700);
            dialogButton("tr:surprise", {b.x + 14, y - 4, w, 24}, "Surprise Me", false, [this, mix] { surpriseTransition(mix); });
            y += 36;
        }
    }
    dialogButton("tr:clear", {b.x + 14, y - 4, buttonWidth("Remove", 70, 700), 24}, "Remove", false, [this] { removeTransition(); });
    y += 40;
    m_mixLength = y - top;
    m_c->popClip();
    clipHits(firstHit, body);
    if (split >= b.right()) return;
    m_c->fillRect({split, b.y, 1, b.h}, T(C::barBorder));

    // A over B, and the transition where they meet.
    const Rect side{split + 12, b.y + 12, b.right() - split - 24, 90};
    const double span = std::max(length * 2, 2 * frame), from = t.cut - span / 2;
    const auto xOf = [&](double at) { return std::clamp(side.x + float((at - from) / span) * side.w, side.x, side.right()); };
    const ClipView *goes = nullptr, *comes = nullptr;
    for (const ClipView& c : m_clips) {
        if (c.id == (t.out ? t.clip : t.other)) goes = &c;
        if (c.id == t.clip && !t.out) comes = &c;
    }
    const auto bar = [&](float at, double a, double z, const ClipView* c) {
        if (!c) return;
        const Rect r{xOf(a), at, xOf(z) - xOf(a), 24};
        m_c->fillRoundRect(r, 3, clipLabel(*c));
        ownText(c->name, {r.x + 6, r.y + 5, r.w - 10, 14}, 11, rgb(0xFFFFFF));
    };
    bar(side.y, from, std::max(t.cut, t.to), goes);
    bar(side.y + 62, std::min(t.cut, t.from), from + span, comes);
    paintEndBox({xOf(t.from), side.y + 28, std::max(4.f, xOf(t.to) - xOf(t.from)), 30}, t.out, t.name, true, false);
    m_c->fillRect({xOf(t.cut), side.y - 4, 1, 98}, T(C::textStrong));
    if (m_position >= from && m_position <= from + span) m_c->fillRect({xOf(m_position), side.y - 4, 1, 98}, T(C::accent));
    if (!picture || b.bottom() - side.bottom() < 90) return;
    // What goes and what comes: letters, or the pictures themselves.
    const float w = std::min((side.w - 12) / 2, (b.bottom() - side.bottom() - 40) * float(m_seqW) / float(std::max(1, m_seqH))), h = w * float(m_seqH) / float(std::max(1, m_seqW));
    int n = 0;
    for (const ClipView* c : {goes, comes}) {
        const Rect r{side.x + float(n) * (w + 12), side.bottom() + 12, w, h};
        m_c->fillRoundRect(r, 3, T(C::black));
        bool shown = false;
        const auto m = c ? std::ranges::find(m_media, c->media, &MediaView::path) : m_media.end();
        if (prefBool("Effect Controls", "Show Actual Sources", false) && m != m_media.end() && m->hasVideo) {
            askThumb(*m);
            std::lock_guard lock(m_thumbMutex);
            if (const Thumb& pic = m_thumbs[m->path]; !pic.px.empty()) {
                const std::string slot = "thumb:" + m->path;
                m_c->drawImage(pic.px.data(), pic.w, pic.h, pic.w * 4, r, slot.c_str(), pic.stamp);
                shown = true;
            }
        }
        if (!shown) ownText(n ? "B" : "A", {r.x, r.y + r.h / 2 - 14, r.w, 28}, 24, c ? C::textMuted : C::textOff, 600, 1);
        ++n;
    }
}

}  // namespace fd
