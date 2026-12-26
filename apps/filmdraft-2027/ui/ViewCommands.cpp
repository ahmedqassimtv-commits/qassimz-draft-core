// FilmDraft Pro 2027 - the rulers and guides over the Program monitor, and the commands of the File, Clip, Markers and
// Help menus that are a few lines each. The guides belong to a sequence and are kept with the settings, in parts of the
// picture (0 left or top, 1 right or bottom), so they stand at the same place at every size of the monitor.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
constexpr float kRuler = 16;
constexpr const char* kSite = "https://effectdraft.com";
}  // namespace

std::vector<Editor::Guide> Editor::guides() const {
    std::vector<Guide> out;
    std::istringstream in(prefString("Guides", std::to_string(m_seq), ""));
    for (std::string one; in >> one;)
        if (one.size() > 1 && (one[0] == 'v' || one[0] == 'h')) out.push_back({one[0] == 'v', std::clamp(std::atof(one.c_str() + 1), 0.0, 1.0)});
    return out;
}

void Editor::keepGuides(const std::vector<Guide>& all) {
    std::string s;
    for (const Guide& g : all) {
        char one[32];
        std::snprintf(one, sizeof one, "%c%.5f ", g.vertical ? 'v' : 'h', g.at);
        s += one;
    }
    m_prefs[prefKey("Guides", std::to_string(m_seq))] = s;
    savePrefs();
    m_host.invalidate();
}

// Where a guide let go near something stands: the middle, the edges, the safe margins and the other guides.
double Editor::snapGuide(double at, bool vertical, int except) const {
    if (!shows("Snap in Program Monitor")) return at;
    const double reach = 6.0 / std::max(1.0f, vertical ? m_picture.w : m_picture.h);
    double best = at, off = reach;
    const auto near = [&](double to) { if (std::fabs(to - at) < off) off = std::fabs(to - at), best = to; };
    for (const double to : {0.0, 0.05, 0.1, 1.0 / 3, 0.5, 2.0 / 3, 0.9, 0.95, 1.0}) near(to);
    const auto all = guides();
    for (std::size_t i = 0; i < all.size(); ++i)
        if (int(i) != except && all[i].vertical == vertical) near(all[i].at);
    return best;
}

// `index` -1: a new one, pulled out of a ruler. Let go off the picture it is taken away, as in every design program.
void Editor::dragGuide(int index, bool vertical) {
    m_guideDrag = {index, {vertical, -1}};
    const auto follow = [this, vertical](const Mouse& m) {
        const Rect& p = m_picture;
        const double at = vertical ? (m.x - p.x) / std::max(1.0f, p.w) : (m.y - p.y) / std::max(1.0f, p.h);
        m_guideDrag->second.at = at < 0 || at > 1 ? -1 : snapGuide(at, vertical, m_guideDrag->first);
        m_host.invalidate();
    };
    startDrag(follow, [this, follow](const Mouse& m) {
        follow(m);
        const auto [i, g] = *m_guideDrag;
        m_guideDrag.reset();
        auto all = guides();
        if (i >= 0 && std::size_t(i) < all.size()) all.erase(all.begin() + i);
        if (g.at >= 0) all.push_back(g);
        keepGuides(all);
    }, vertical ? Cursor::SizeWE : Cursor::SizeNS);
}

// The picture gives up a strip on its left and one above for the rulers.
Rect Editor::insideRulers(const Rect& r) const {
    return rulersShown() ? Rect{r.x + kRuler, r.y + kRuler, r.w - kRuler, r.h - kRuler} : r;
}

void Editor::paintRulers(const Rect& area) {
    const Rect& p = m_picture;
    if (p.w < 2 || p.h < 2) return;
    if (rulersShown()) {
        m_c->fillRect({area.x, area.y, area.w, kRuler}, T(C::control));
        m_c->fillRect({area.x, area.y, kRuler, area.h}, T(C::control));
        for (const bool across : {true, false}) {
            const double units = across ? m_seqW : m_seqH, scale = (across ? p.w : p.h) / std::max(1.0, units);
            // The smallest step of 1, 2 or 5 whose numbers have room.
            double step = 1;
            for (int k = 0; step * scale < (across ? 44 : 34) && k < 20; ++k) step *= k % 3 == 1 ? 2.5 : 2;
            for (int i = 0; double(i) * step / 5 <= units + 0.01; ++i) {
                const double v = double(i) * step / 5;
                const float at = std::round((across ? p.x : p.y) + float(v * scale));
                const float len = i % 5 == 0 ? kRuler : 4;
                m_c->fillRect(across ? Rect{at, area.y + kRuler - len, 1, len} : Rect{area.x + kRuler - len, at, len, 1}, T(C::textOff));
                if (i % 5) continue;
                const std::string n = std::to_string(std::lround(v));
                if (across) text(n, {at + 3, area.y + 1, 40, 11}, 9, C::textMuted, 400, 0, true);
                else {  // the figures one under the other, so the strip stays narrow
                    if (at + 2 + float(n.size()) * 8 > area.bottom()) continue;  // no room under the last one
                    for (std::size_t d = 0; d < n.size(); ++d)
                        text(n.substr(d, 1), {area.x + 1, at + 2 + float(d) * 8, 8, 9}, 8, C::textMuted, 400, 0, true);
                }
            }
        }
        m_c->fillRect({area.x, area.y, kRuler, kRuler}, T(C::control));
        hit({area.x + kRuler, area.y, area.w - kRuler, kRuler}, "pgm:ruler-x", Cursor::SizeNS).down = [this](const Mouse&) { if (!guidesLocked()) dragGuide(-1, false); };
        hit({area.x, area.y + kRuler, kRuler, area.h - kRuler}, "pgm:ruler-y", Cursor::SizeWE).down = [this](const Mouse&) { if (!guidesLocked()) dragGuide(-1, true); };
    }
    const Color line = rgb(0x4DD8E8);
    const auto draw = [&](const Guide& g) {
        const Rect r = g.vertical ? Rect{std::round(p.x + p.w * float(g.at)), p.y, 1, p.h} : Rect{p.x, std::round(p.y + p.h * float(g.at)), p.w, 1};
        m_c->fillRect(r, line);
        return r;
    };
    if (guidesShown()) {
        const auto all = guides();
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (m_guideDrag && m_guideDrag->first == int(i)) continue;
            const Rect r = draw(all[i]);
            if (guidesLocked()) continue;
            const Rect grip = all[i].vertical ? Rect{r.x - 3, r.y, 7, r.h} : Rect{r.x, r.y - 3, r.w, 7};
            hit(grip, "pgm:guide" + std::to_string(i), all[i].vertical ? Cursor::SizeWE : Cursor::SizeNS).down =
                [this, i, v = all[i].vertical](const Mouse&) { dragGuide(int(i), v); };
        }
    }
    if (m_guideDrag && m_guideDrag->second.at >= 0) draw(m_guideDrag->second);
}

bool Editor::oneSelectedAtPlayhead() const {
    return std::any_of(m_clips.begin(), m_clips.end(), [&](const ClipView& c) {
        return m_tracks[c.track].video && (m_selected.empty() || m_selected.count(c.id)) && m_position > c.start + 1e-6 && m_position < c.start + c.duration - 1e-6;
    });
}

// Add Frame Hold: the clip is cut at the playhead and what follows stands still on the frame it was cut at.
void Editor::addFrameHold() {
    bool any = false;
    const auto clips = m_clips;
    for (const ClipView& c : clips) {
        if (!m_tracks[c.track].video || m_tracks[c.track].locked || (!m_selected.empty() && !m_selected.count(c.id))) continue;
        if (m_position <= c.start + 1e-6 || m_position >= c.start + c.duration - 1e-6) continue;
        const qd_id after = qd_clip_split(m_project, m_seq, c.id, m_position);
        if (after && qd_clip_set_frame_hold(m_project, m_seq, after, 1, m_position, 0) == 1) any = true;
    }
    if (any) edited();
    else m_host.ask("Add Frame Hold", *qd_last_error() ? qd_last_error() : "That did not work.", 1);
}

void Editor::addMarkerOf(const char* type, const char* colour) {
    if (!m_project || !m_seq) return;
    askText(std::string_view(type) == "chapter" ? "Add Chapter Marker" : "Add Segmentation Marker", "", [this, type, colour](const std::string& name) {
        Json j = Json::object();
        j["time"] = m_position;
        j["name"] = name;
        j["color"] = std::string(colour);
        j["type"] = std::string(type);
        const qd_id id = qd_marker_add(m_project, m_seq, 0, j.dump().c_str());
        if (!id) return;
        m_selectedMarker = std::to_string(id);
        edited();
    });
}

// The commands of this file; false: not one of them.
bool Editor::viewCommand(const std::string& cmd) {
    if (moreCommand(cmd) || optionCommand(cmd)) return true;
    const auto flip = [this](const char* what, bool now) {
        m_prefs[prefKey("Timeline view", what)] = !now;
        savePrefs();
        m_host.invalidate();
    };
    if (cmd == "Show Rulers") flip("Show Rulers", rulersShown());
    else if (cmd == "Show Guides") flip("Show Guides", guidesShown());
    else if (cmd == "Lock Guides") flip("Lock Guides", guidesLocked());
    else if (cmd == "Comparison View" || cmd == "compare") {
        m_compare.on = !m_compare.on;
        if (!m_compare.on) closeComparison();
        m_host.invalidate();
    }
    else if (cmd == "Loop") {
        flip("Loop", shows("Loop", false));
        for (qd_playback* pb : {m_pb, m_src.pb})
            if (pb) qd_playback_set_loop(pb, shows("Loop", false) ? 1 : 0);
    } else if (cmd == "Snap in Program Monitor") flip("Snap in Program Monitor", shows("Snap in Program Monitor"));
    else if (cmd == "Workspaces Bar") flip("Workspaces Bar", shows("Workspaces Bar"));
    else if (cmd == "Mute Monitors") m_quiet = !m_quiet, m_host.invalidate();
    else if (cmd == "Revert Trim Session") {  // as it was when Trim Edit was opened
        const int out = std::exchange(m_trim.shiftOut, 0), in = std::exchange(m_trim.shiftIn, 0);
        const bool roll = std::exchange(m_trim.roll, false);
        const Step one(*this);
        if (out) trimBy(-out, 0);
        if (in) trimBy(-in, 1);
        m_trim.shiftOut = m_trim.shiftIn = 0, m_trim.roll = roll;
    }
    else if (cmd == "Clear Guides") keepGuides({});
    else if (cmd == "Add Guide…") openClipDialog("guide");
    else if (cmd == "Synchronize…" || cmd == "Synchronise…") openClipDialog("sync");
    else if (cmd == "Frame Hold Options…") openClipDialog("frame-hold");
    else if (cmd == "Add Frame Hold") addFrameHold();
    else if (cmd == "Add Chapter Marker…") addMarkerOf("chapter", "red");
    else if (cmd == "Add Segmentation Marker…") addMarkerOf("segmentation", "purple");
    else if (cmd == "Close" || cmd == "Close All Projects") command("Close Project");  // one project is open at a time
    else if (cmd == "Save All") command("Save");
    else if (cmd == "Show Logs") {
        logEvent("Logs shown", "");  // so there is a file to show
        m_host.reveal(m_host.settingsDir() + "/events.log");
    } else if (cmd == "Copy System Info") {
        m_host.copyText(std::string("FilmDraft Pro 2027\r\nEngine ") + qd_version() + "\r\n" + qd_hardware_info_json() + "\r\n");
        logEvent("System info copied", "");
    } else if (cmd == "FilmDraft Pro Help…") m_host.openUrl("https://help.effectdraft.com/");
    else if (cmd == "Learn") m_host.openUrl(std::string(kSite) + "/learn/");
    else if (cmd == "What's New in 2027" || cmd == "Release Notes") m_host.openUrl(std::string(kSite) + "/apps/filmdraft-pro/");
    else if (cmd == "Updates…") m_host.openUrl(std::string(kSite) + "/suite/");
    else if (cmd == "Send Feedback…") m_host.openUrl(std::string(kSite) + "/contact/");
    else return toolCommand(cmd);
    return true;
}

// Whether one of them can be done now; no value: not one of them.
std::optional<bool> Editor::viewEnabled(const std::string& cmd) const {
    if (cmd.starts_with("opt:")) return true;
    if (const auto known = moreEnabled(cmd)) return known;
    const bool idle = !m_exporting;
    if (cmd == "Show Rulers" || cmd == "Show Guides" || cmd == "Lock Guides" || cmd == "Snap in Program Monitor" || cmd == "Add Guide…" || cmd == "Loop" || cmd == "Comparison View" ||
        cmd == "compare")
        return m_seq != 0;
    if (cmd == "Mute Monitors") return true;
    if (cmd == "Revert Trim Session") return idle && m_trim.active && (m_trim.shiftOut != 0 || m_trim.shiftIn != 0);
    if (cmd == "Clear Guides") return m_seq != 0 && !guides().empty();
    if (cmd == "Workspaces Bar" || cmd == "Show Logs" || cmd == "Copy System Info" || cmd == "FilmDraft Pro Help…" || cmd == "Learn" ||
        cmd == "What's New in 2027" || cmd == "Release Notes" || cmd == "Updates…" || cmd == "Send Feedback…")
        return true;
    if (cmd == "Close" || cmd == "Close All Projects" || cmd == "Save All") return m_project != nullptr && idle;
    if (cmd == "Synchronize…" || cmd == "Synchronise…") {  // two takes, not the picture and the sound of one
        std::set<qd_id> takes;
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id)) takes.insert(m_linked && c.link ? c.link : c.id);
        return idle && takes.size() >= 2;
    }
    if (cmd == "Frame Hold Options…") return idle && anySelectedOnTrack(true);
    if (cmd == "Add Frame Hold") return idle && oneSelectedAtPlayhead();
    if (cmd == "Add Chapter Marker…" || cmd == "Add Segmentation Marker…") return idle && m_seq != 0;
    return toolEnabled(cmd);
}

std::string Editor::viewDisabledReason(const std::string& cmd) const {
    if (!viewEnabled(cmd)) return {};
    if (moreEnabled(cmd)) return moreDisabledReason(cmd);
    if (toolEnabled(cmd)) return toolDisabledReason(cmd);
    if (!m_project) return "open or make a project first";
    if (m_exporting) return "wait for the export to finish";
    if (!m_seq) return "open a sequence first";
    if (cmd == "Clear Guides") return "there are no guides";
    if (cmd == "Synchronize…" || cmd == "Synchronise…") return "select clips of two takes or more first";
    if (cmd == "Frame Hold Options…") return "select a video clip first";
    if (cmd == "Add Frame Hold") return "put the playhead inside a video clip first";
    return "open or make a project first";
}

}  // namespace fd
