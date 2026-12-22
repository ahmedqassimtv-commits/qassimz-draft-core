// FilmDraft Pro 2027 - the panels of the editing workspace, laid out as on the board "Main" (and C-Transport,
// C-MonitorFooter, C-TrackHeader, C-Ruler, C-Clip, C-Slider, C-ToolButton, C-MeterScroll) at their real size:
// every panel takes the size its group has, nothing is scaled, nothing is sample data.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <string>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
bool inside(const Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); }

std::string timecode(double seconds, double fps) {
    if (seconds < 0) seconds = 0;
    const long long rate = std::max(1LL, (long long)std::lround(fps));
    const long long total = (long long)std::floor(seconds * fps + 1e-6);
    char buf[96];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld:%02lld", total / rate / 3600, (total / rate / 60) % 60, (total / rate) % 60,
                  total % rate);
    return buf;
}
std::string minsec(double seconds) {
    const long long s = (long long)std::lround(std::max(0.0, seconds));
    char buf[48];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld", s / 60, s % 60);
    return buf;
}
// Label colours (C-LabelColors) by what a clip is, as the board's clips are coloured.
Color clipColor(const std::string& kind, bool video, bool audioOnlyFile) {
    if (kind == "generator") return kLabels[5].clip;   // Mango: titles and graphics
    if (kind == "nested") return kLabels[6].clip;      // Rose: sequences
    if (video) return kLabels[0].clip;                 // Violet: video
    return audioOnlyFile ? kLabels[3].clip : kLabels[2].clip;  // Cerulean: audio files; Caribbean: a video's sound
}
// The colour taken towards black (by < 0) or white (by > 0).
Color shade(Color c, float by) {
    const auto to = [by](std::uint8_t v) { return std::uint32_t(std::lround(by < 0 ? v * (1 + by) : v + (255 - v) * by)); };
    return Color{(to(c.r()) << 24) | (to(c.g()) << 16) | (to(c.b()) << 8) | c.a()};
}
}  // namespace

void Editor::paintPanel(const std::string& id, const Rect& bIn) {
    // Board RTL-Rules: "Time: timeline, ruler, playhead, clips, keyframes, scrub bars, transport buttons, monitor
    // footer, timecodes" stay left to right. The panel itself still takes its mirrored place in the workspace; what it
    // draws inside keeps its own direction, so the ruler starts at the panel's left edge and the playhead still runs
    // left to right. Mirroring is switched off around the panel and its box is mirrored by hand, which is the same
    // thing QML does with LayoutMirroring.enabled: false on the part that holds the time.
    const bool keepsDirection = id == "timeline" || id == "program" || id == "source" || id == "reference_monitor" ||
                                id == "timecode";
    Rect b = bIn;
    if (m_rtl && keepsDirection) {
        b.x = m_w - bIn.x - bIn.w;
        if (m_c) m_c->setMirror(false);
    }
    if (id == "program" || id == "source") paintMonitor(id == "program", b);
    else if (id == "project") paintProject(b);
    else if (id == "timeline") paintTimeline(b);
    else if (id == "properties") paintProperties(b);
    else if (id == "effect_controls") paintEffectControls(b);
    else if (id == "tools") paintTools(b);
    else if (id == "audio_meters") paintMeters(b);
    else if (id == "effects") paintEffects(b);
    else if (id == "markers") paintMarkers(b);
    else if (id == "lumetri_color") paintLumetri(b);
    else if (id == "scopes") paintScopes(b);
    else if (id == "audio_mixer") paintAudioMixer(b);
    else if (id == "essential_sound") paintEssentialSound(b);
    else if (id == "text") paintTextPanel(b, false);
    else if (id == "captions") paintTextPanel(b, true);
    else if (id == "essential_graphics" || id == "graphics") paintEssentialGraphics(b);
    else if (id == "history") paintHistory(b);
    else if (id == "audio_clip_mixer") paintAudioClipMixer(b);
    else if (id == "timecode") paintTimecode(b);
    else if (id == "reference_monitor") paintReferenceMonitor(b);
    else if (id == "progress") paintProgress(b);
    else if (id == "export_queue") paintExportQueue(b);
    else if (id == "events") paintEvents(b);
    else if (id == "info") paintInfo(b);
    else if (id == "metadata") paintMetadata(b);
    else if (id == "media_browser") paintMediaBrowser(b);
    else paintEmpty(b, panelTitle(id));
    if (m_rtl && keepsDirection && m_c) m_c->setMirror(true);
}

void Editor::paintEmpty(const Rect& b, std::string_view) {
    // C-Panel: "Panel content" in #6D6D6D until the panel's own board is built.
    text("This panel is coming next", {b.x, b.y + b.h / 2 - 8, b.w, 16}, 12, C::textOff, 400, 1);
}

// ---------------------------------------------------------------- Source / Program (Main, C-Transport, C-MonitorFooter)
const char* qualityLabel(float quality) {
    // Exact halves, quarters, eighths and sixteenths of the frame.
    if (quality >= 0.99f) return "Full";
    if (quality >= 0.49f) return "1/2";
    if (quality >= 0.24f) return "1/4";
    if (quality >= 0.124f) return "1/8";
    return "1/16";
}

void Editor::paintMonitor(bool program, const Rect& b) {
    if (program && m_trim.active) {  // Trim Mode takes the Program monitor's picture (TrimMode.cpp)
        paintTrimMode(b);
        if (m_trim.active) return;
    }
    if (program && m_multicam.on) {  // Multi-Camera View (Multicam.cpp)
        paintMulticam(b);
        return;
    }
    const std::string side = program ? "pgm" : "src";
    // The picture stands in a well of its own inside the panel: the panel's surface shows on all four sides, so two
    // monitors side by side are two panels whatever is on them.
    const Rect pic{b.x + 6, b.y + 2, b.w - 12, std::max(40.f, b.h - S::monitorFooter - 4)};
    m_c->fillRoundRect(pic, 3, T(C::pasteboard));
    // The picture: the engine's frame at the sequence's (or clip's) aspect, 6 px from the edges.
    qd_playback* pb = program ? m_pb : m_src.pb;
    std::vector<std::uint8_t>& frame = program ? m_frame : m_src.frame;
    int& fw = program ? m_frameW : m_src.w;
    int& fh = program ? m_frameH : m_src.h;
    long long& fi = program ? m_frameIndex : m_src.index;
    if (pb) {
        int w = 0, h = 0;
        if (qd_playback_frame(pb, nullptr, 0, &w, &h) >= 0 && w > 0 && h > 0) {
            if (w != fw || h != fh || frame.empty()) frame.assign(std::size_t(w) * std::size_t(h) * 4, 0);
            fw = w;
            fh = h;
            fi = qd_playback_frame(pb, frame.data(), w * 4, &w, &h);
        }
    }
    const Rect inner{pic.x + 4, pic.y + 4, pic.w - 8, pic.h - 8};
    if (pb && !frame.empty() && fi >= 0) {
        // black under the frame's own aspect (what Premiere shows for an empty or letterboxed sequence)
        const double aspect = program ? double(m_seqW) / std::max(1, m_seqH) : double(fw) / std::max(1, fh);
        float w = inner.w, h = float(w / aspect);
        if (h > inner.h) { h = inner.h; w = float(h * aspect); }
        m_c->fillRect({inner.x + (inner.w - w) / 2, inner.y + (inner.h - h) / 2, w, h}, T(C::black));
        m_c->drawImage(frame.data(), fw, fh, fw * 4, inner);
    } else if (program && m_seq == 0) {
        // Board States: the Program monitor with no sequence open.
        text("No sequence open", {pic.x, pic.y + pic.h / 2 - 18, pic.w, 18}, 13, C::textStrong, 600, 1);
        text("Open a sequence from the Project panel to see it here.", {pic.x, pic.y + pic.h / 2 + 4, pic.w, 16}, 12, C::textMuted, 400, 1);
    } else if (program && m_project) {
        const double aspect = double(m_seqW) / std::max(1, m_seqH);
        float w = inner.w, h = float(w / aspect);
        if (h > inner.h) { h = inner.h; w = float(h * aspect); }
        m_c->fillRect({inner.x + (inner.w - w) / 2, inner.y + (inner.h - h) / 2, w, h}, T(C::black));
    } else if (!program && m_src.offline) {
        // Board States: Media Offline in the Source monitor - the file's name, where it was, and Link Media…
        text("Media Offline", {pic.x, pic.y + pic.h / 2 - 42, pic.w, 28}, 20, C::renderRed, 700, 1);
        text(m_src.name, {pic.x, pic.y + pic.h / 2 - 8, pic.w, 16}, 12, C::text, 400, 1);
        text(m_src.path, {pic.x + 8, pic.y + pic.h / 2 + 12, pic.w - 16, 14}, 11, C::textMuted, 400, 1);
        const float lw = measure("Link Media…", 12, 600) + 32;
        const Rect link{std::round(pic.x + (pic.w - lw) / 2), pic.y + pic.h / 2 + 40, lw, 24};
        m_c->fillRoundRect(link, 12, T(hot("src:link") ? rgb(0xF5B366) : C::accent));
        text("Link Media…", {link.x, link.y + 4, link.w, 15}, 12, C::onAccent, 600, 1);
        hit(link, "src:link").down = [this](const Mouse&) { command("Link Media…"); };
    } else if (!program) {
        text(m_project ? "Double-click a clip in Project to open it here" : "", {pic.x, pic.y + pic.h / 2 - 8, pic.w, 16}, 12, C::textOff, 400, 1);
    }
    // Each monitor's picture rectangle and the panel it sits in, printed when asked, so a check can crop the seam
    // between two panels instead of guessing where the boundary is: the gap the owner keeps rejecting is the one
    // between the panels, and the picture's own margin inside one of them is not part of it.
    if (std::getenv("FILMDRAFT_LOG_PANELS"))
        std::fprintf(stderr, "panel picture: %s %g,%g %gx%g panel=%g,%g %gx%g gap=%g gutter=%02X%02X%02X\n", side.c_str(),
                     double(pic.x), double(pic.y), double(pic.w), double(pic.h), double(b.x), double(b.y), double(b.w),
                     double(b.h), double(S::panelGutter), int(gutter().r()), int(gutter().g()), int(gutter().b()));
    auto& ph = hit(pic, side + ":pic");
    ph.down = [this, program](const Mouse&) { m_sourceActive = !program; m_focus = program ? "program" : "source"; };
    ph.dbl = [this, program](const Mouse&) { m_sourceActive = !program; togglePlay(); };
    // Row 1: timecode (amber), Fit, quality, wrench, duration.
    const double pos = program ? m_position : m_src.position;
    const double fps = program ? m_fps : m_src.fps;
    const double dur = program ? ((m_in >= 0 && m_out > m_in) ? m_out - m_in : m_duration)
                               : ((m_src.in >= 0 && m_src.out > m_src.in) ? m_src.out - m_src.in : m_src.duration);
    const float y1 = pic.bottom();
    // Row 1 is the board's own row (C-MonitorFooter): the position timecode is bare text at the width of its own
    // string, 10 px inside the panel; 12 px after it the zoom chip; then the resolution chip, the wrench and the
    // duration grouped at the right edge - the duration ending 10 px in, the wrench 12 px before it, the chip 12 px
    // before that. Nothing is padded out to fill the row: the slack sits between the two groups, and at a narrow
    // panel it is the gap that gives, not the string.
    const std::string tcPos = timecode(pos, fps), tcDur = timecode(dur, fps);
    const float tcw = measure(tcPos, 12, 400, true), durw = measure(tcDur, 12, 400, true);
    const float durRight = b.right() - 10, wrenchX = durRight - durw - 12 - 14;
    const float chipW = 46, chipX = wrenchX - 12 - chipW, fitW = std::ceil(measure(zoomLabel(), 11)) + 30;
    float fitX = b.x + 10 + tcw + 12;
    if (fitX + fitW > chipX - 8) fitX = std::max(b.x + 10 + tcw + 4, chipX - 8 - fitW);
    // Five pixels of slack on the position too: the same measured-box defect, and at the minimum width it showed
    // first - both monitors drew `00:00:00:...`. The text starts at the same place and the gap to Fit is measured
    // from the string, so nothing moves; the box only stops eliding its own content.
    text(tcPos, {b.x + 10, y1 + 7, tcw + 5, 14}, 12, C::accent, 400, 0, true);
    // The ladder is real: every row sets a zoom, 100 % being the zoom that fits the sequence, and the chip says which
    // one is showing. Until this existed every row but Fit was greyed out - a menu that looked like a control and
    // could not do anything, which is also why the zoom felt broken rather than disabled.
    dropdown(side + ":fit", {fitX, y1 + 4, fitW, 20}, zoomLabel(), [this, fitX, y1] {
        std::vector<MenuItem> items;
        const double fit = fitPxPerSec();
        const double now = fit > 0 ? zoomGoal() / fit * 100.0 : 100.0;
        for (double pct : {0.0, 10.0, 25.0, 50.0, 75.0, 100.0, 150.0, 200.0, 400.0}) {
            MenuItem it;
            it.label = pct == 0 ? "Fit" : std::to_string(int(pct)) + "%";
            it.command = pct == 0 ? std::string("zoom:set:0") : "zoom:set:" + std::to_string(int(pct));
            it.enabled = true;
            it.checked = pct == 0 ? std::abs(now - 100.0) < 1.0 : std::abs(now - pct) < 1.0;
            items.push_back(it);
        }
        command(menu(items, fitX, y1 + 26));
    });
    const std::string q = program ? qualityLabel(m_quality) : "1/2";
    dropdown(side + ":quality", {chipX, y1 + 4, chipW, 20}, q, [this, program, chipX, y1] {
        if (!program) return;
        std::vector<MenuItem> items;
        // The resolutions the engine can render at. The playback quality is a multiplier on the frame's size, so 1/8
        // and 1/16 are real sizes the engine renders, not labels: a render at 0.125 comes back one eighth as wide.
        for (auto [label, cmd] : {std::pair{"Full", "quality:1"}, std::pair{"1/2", "quality:0.5"},
                                  std::pair{"1/4", "quality:0.25"}, std::pair{"1/8", "quality:0.125"},
                                  std::pair{"1/16", "quality:0.0625"}}) {
            MenuItem it;
            it.label = label;
            it.command = cmd;
            it.checked = checked(cmd);
            items.push_back(it);
        }
        command(menu(items, chipX, y1 + 26));
    });
    iconButton(side + ":wrench", "wrench", {wrenchX - 2, y1 + 4, 18, 20}, 14, C::textMuted, [this, wrenchX, y1] {
        if (const Menu* m = m_menus.contextMenu("PROGRAM MONITOR")) {
            auto items = m->items;
            bind(items);
            command(menu(items, wrenchX, y1 + 28));
        }
    });
    // Four pixels of slack: a box exactly as wide as the measured string elides it, because the measurement and the
    // renderer disagree by a pixel or two and the ellipsis takes whole characters with it. The right edge does not
    // move - the box grows to the left.
    text(tcDur, {durRight - durw - 4, y1 + 7, durw + 4, 14}, 12, C::text, 400, 2, true);
    // Row 2: the scrub bar with In..Out (amber 40 %) and the playhead mark; drag to scrub.
    const Rect scrub{b.x + 10, y1 + 28, b.w - 20, 15};
    m_c->fillRect({scrub.x, scrub.bottom() - 1, scrub.w, 1}, T(C::divider));
    const double total = program ? std::max(m_duration, 1e-6) : std::max(m_src.duration, 1e-6);
    const double in = program ? m_in : m_src.in, out = program ? m_out : m_src.out;
    auto xOf = [&](double t) { return scrub.x + float(std::clamp(t / total, 0.0, 1.0)) * scrub.w; };
    if (in >= 0 || out >= 0) {
        const float a = xOf(in >= 0 ? in : 0), z = xOf(out >= 0 ? out : total);
        m_c->fillRect({a, y1 + 36, std::max(1.f, z - a), 6}, T(C::accentRange));
    }
    icon("marker2", {xOf(pos) - 4.5f, y1 + 31, 9, 12}, C::accent);
    auto& sh = hit({scrub.x - 4, scrub.y - 2, scrub.w + 8, scrub.h + 6}, side + ":scrub", Cursor::Hand);
    sh.down = [this, program, scrub, total](const Mouse& m) {
        m_sourceActive = !program;
        auto go = [this, program, scrub, total](const Mouse& mm) {
            const double t = std::clamp(double(mm.x - scrub.x) / scrub.w, 0.0, 1.0) * total;
            if (program) seek(t);
            else sourceSeek(t);
        };
        go(m);
        startDrag(go, nullptr, Cursor::Hand);
    };
    // Row 3: the monitor's button bar (MonitorButtons.cpp), centred; Play on a 32 x 28 #2C2C2C pill; the Button
    // Editor (+) on the right. While the editor is open the bar's buttons can be dragged out or along.
    const std::vector<std::string> row = monitorBar(program);
    float rowW = 0;
    for (const auto& c : row) rowW += c == "play" ? 38.f : 27.f;
    rowW = std::max(0.f, rowW - 6.f);
    float x = std::round(b.x + (b.w - rowW) / 2);
    const float y3 = y1 + 47;
    const bool playing = pb && qd_playback_is_playing(pb);
    const bool editing = m_btnEdit.open && m_btnEdit.program == program;
    if (editing) {
        m_btnEdit.barRect = {x - 5, y3, std::max(40.f, rowW + 10), 28};
        m_btnEdit.barCentres.clear();
        if (row.empty()) m_c->strokeRoundRect({b.x + b.w / 2 - 60, y3, 120, 28}, 3, 1, T(C::fieldRing));
        if (row.empty()) m_btnEdit.barRect = {b.x + b.w / 2 - 60, y3, 120, 28};
    }
    for (std::size_t i = 0; i < row.size(); ++i) {
        const std::string& cmd = row[i];
        const MonitorButton* btn = monitorButton(cmd);
        if (!btn) continue;
        const std::string id = side + ":" + cmd;
        const bool isPlay = cmd == "play";
        const float w = isPlay ? 32.f : 26.f;
        const Rect r{x - (isPlay ? 0 : 5), y3, w, 28};
        if (editing) m_btnEdit.barCentres.push_back(r.x + r.w / 2);
        const bool canDo = monitorButtonEnabled(cmd);
        if (isPlay) m_c->fillRoundRect(r, 4, T(hot(id) ? C::controlRaised : C::control));
        else if (hot(id) && canDo) m_c->fillRoundRect(r, 3, T(C::hoverFill));
        const float is = isPlay ? 16.f : 15.f;
        const bool on = (cmd == "Multi-Camera View" && m_multicam.on) || (cmd == "Trim Edit" && m_trim.active);
        icon(isPlay && playing ? "pause" : btn->icon, {r.x + (r.w - is) / 2, r.y + (28 - is) / 2, is, is},
             !canDo ? C::textOff : on ? C::accent : hot(id) || isPlay ? C::textStrong : C::text);
        auto& bh = hit(r, id);
        bh.tip = monitorButtonTip(cmd);
        if (editing)
            bh.down = [this, cmd, i](const Mouse& m) {
                m_btnEdit.dragging = cmd;
                m_btnEdit.dragFromBar = int(i);
                m_btnEdit.dragAt.x = m.x; m_btnEdit.dragAt.y = m.y;
                startDrag([this](const Mouse& mm) { m_btnEdit.dragAt.x = mm.x; m_btnEdit.dragAt.y = mm.y; m_host.invalidate(); },
                          [this](const Mouse& mm) { dropMonitorButton(mm.x, mm.y); }, Cursor::Hand);
            };
        else
            bh.down = [this, program, cmd](const Mouse&) { pressMonitorButton(program, cmd); };
        x += isPlay ? 32 + 6 : 27;
    }
    iconButton(side + ":buttons", "plus", {b.right() - 30, y1 + 50, 22, 22}, 12, C::text,
               [this, program] { if (m_btnEdit.open) closeButtonEditor(false); else openButtonEditor(program); }, true, C::control);
    // The card is drawn in the overlay layer, above every panel (paintDialog), so it is never clipped to this panel.
    // All that is needed here is where this monitor's picture is, so the card can sit over it.
    if (editing) m_btnEdit.anchor = pic;
}

// ---------------------------------------------------------------- Project (Main)
void Editor::paintProject(const Rect& b) {
    // Search field and filter (C-Field): what is typed in it filters the panel, and no match is board States' own
    // tile ("No results for ...").
    const Rect field{b.x + 8, b.y + 6, std::max(60.f, b.w - 46), 24};
    searchField("prj:search", field, m_search, "Search");
    icon("filter", {b.right() - 27, b.y + 11, 14, 14}, C::textMuted);
    if (!m_project) {
        text("No project open", {b.x, b.y + b.h / 2 - 8, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    // The count is composed, so it is worded here rather than looked up whole: Arabic counts 1, 2, 3 to 10 and 11 up
    // differently, and one table entry could only ever be right for one of them.
    const std::size_t nMedia = m_media.size();
    const std::string mediaCount =
        !m_arabic ? std::to_string(nMedia) + (nMedia == 1 ? " item" : " items")
      : nMedia == 1 ? std::string("عنصر واحد")
      : nMedia == 2 ? std::string("عنصران")
      : (nMedia >= 3 && nMedia <= 10) ? std::to_string(nMedia) + " عناصر"
                                      : std::to_string(nMedia) + " عنصرًا";
    if (std::none_of(m_bins.begin(), m_bins.end(), [this](const BinView& x) { return x.id == m_openBin; })) m_openBin = 0;
    if (m_openBin) {  // inside a bin: the way back, and where this is
        iconButton("prj:up", "chevron-left", {b.x + 6, b.y + 34, 20, 20}, 11, C::text, [this] {
            for (const auto& x : m_bins)
                if (x.id == m_openBin) { openBin(x.parent); return; }
        });
        std::string path;
        qd_id at = m_openBin;
        for (int guard = 0; at && guard < 32; ++guard) {
            qd_id up = 0;
            for (const auto& x : m_bins)
                if (x.id == at) { path = x.name + (path.empty() ? "" : " › " + path); up = x.parent; }
            at = up;
        }
        text(path, {b.x + 28, b.y + 37, b.w * 0.6f, 13}, 11, C::text);
    } else {
        text(projectFileName() + " · " + mediaCount, {b.x + 8, b.y + 37, b.w - 16, 13}, 11, C::textFaint);
    }
    // "1 of 34 items selected", right-aligned on the same line (board ProjectList).
    if (m_selectedMedia >= 0)
        text("1 of " + std::to_string(m_media.size()) + " items selected", {b.x + 8, b.y + 37, b.w - 16, 13}, 11, C::textFaint, 400, 2);
    // Footer (31 px with a top line): view switches, zoom, and the item buttons.
    const float fy = b.bottom() - S::projectFooter;
    m_c->fillRect({b.x, fy, b.w, 1}, T(C::barBorder));
    iconButton("prj:lock", "lock", {b.x + 6, fy + 4, 24, 24}, 14, C::textMuted, nullptr);
    iconButton("prj:list", "list", {b.x + 32, fy + 4, 24, 24}, 14, m_listView ? C::textStrong : C::textMuted,
               [this] { m_listView = true; m_host.invalidate(); }, m_listView, C::control);
    iconButton("prj:grid", "grid", {b.x + 58, fy + 4, 24, 24}, 14, !m_listView ? C::textStrong : C::textMuted,
               [this] { m_listView = false; m_host.invalidate(); }, !m_listView, C::control);
    iconButton("prj:freeform", "freeform", {b.x + 84, fy + 4, 24, 24}, 14, C::textMuted, nullptr);
    const Rect track{b.x + 118, fy + 15, 70, 2};
    m_c->fillRect(track, T(C::sliderTrack));
    const float kx = track.x + (m_tileZoom - 0.6f) / 1.4f * track.w;
    m_c->fillRoundRect({kx - 5, fy + 11, 10, 10}, 5, T(C::text));
    auto& zh = hit({track.x - 6, fy + 4, track.w + 12, 24}, "prj:zoom", Cursor::Hand);
    zh.down = [this, track](const Mouse& m) {
        auto set = [this, track](const Mouse& mm) { m_tileZoom = 0.6f + std::clamp((mm.x - track.x) / track.w, 0.f, 1.f) * 1.4f; };
        set(m);
        startDrag(set, nullptr, Cursor::Hand);
    };
    float bx = b.x + 199;
    iconButton("prj:sequence", "sequence", {bx, fy + 4, 24, 24}, 14, C::textMuted, nullptr);
    iconButton("prj:find", "search", {bx + 26, fy + 4, 24, 24}, 14, C::textMuted, nullptr);
    iconButton("prj:bin", "folder-plus", {bx + 52, fy + 4, 24, 24}, 14, C::text, [this] {
        if (qd_bin_add(m_project, nullptr, 0)) edited();
    });
    iconButton("prj:new", "plus", {bx + 78, fy + 4, 24, 24}, 14, C::text, [this] { importDialog(); });
    iconButton("prj:trash", "trash", {bx + 104, fy + 4, 24, 24}, 14, m_selectedMedia >= 0 ? C::text : C::textOff, [this] {
        if (m_selectedMedia < 0) return;
        const qd_id id = m_media[std::size_t(m_selectedMedia)].id;
        if (qd_panel_remove(m_project, &id, 1) >= 0) { m_selectedMedia = -1; edited(); }
    });
    // Body: the list view of board ProjectList, the thumbnails, or board States' empty and no-results tiles.
    const Rect area{b.x, b.y + 58, b.w, fy - (b.y + 58)};
    // The panel's own hit is registered before its items, because the hit list is a z-order: a click goes to the last
    // hit registered under the pointer. Registered after the items, as it was, every double-click inside the panel went
    // to this one instead of the item under it - so double-clicking a clip opened the Import dialog (and hung on a
    // machine with no dialog) rather than opening the clip in the Source monitor.
    auto& ah = hit(area, "prj:area");
    ah.down = [this](const Mouse&) { m_selectedMedia = -1; m_focus = "project"; };
    ah.dbl = [this](const Mouse&) { importDialog(); };
    m_binPlaces.clear();
    m_c->pushClip(area);
    if (m_media.empty() && m_bins.empty()) {
        paintProjectEmpty(area);
    } else {
        const auto rows = projectRows();
        if (rows.empty()) paintProjectNoResults(area);
        else if (m_listView) paintProjectList(area, rows);
        else paintProjectGrid(area, rows);
    }
    m_c->popClip();
    // The wheel anywhere over the list or the tiles, above their own hits.
    m_projectScroll = std::clamp(m_projectScroll, 0.f, std::max(0.f, m_projectLength - area.h));
    for (auto& h : m_nextHits)
        if (h.id == "prj:area" || h.id.rfind("media:", 0) == 0 || h.id.rfind("bin:", 0) == 0 || h.id.rfind("prjbin:", 0) == 0)
            h.wheel = [this](float notches, unsigned) { m_projectScroll = std::max(0.f, m_projectScroll - notches * 60); };
}

void Editor::openBin(qd_id bin) {
    m_openBin = bin;
    m_projectScroll = 0;
    m_selectedMedia = -1;
    m_host.invalidate();
}

// ---------------------------------------------------------------- Project list (board ProjectList) and the panel's states (board States)
namespace {
std::string lowerOf(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool containsNoCase(const std::string& hay, const std::string& needle) { return lowerOf(hay).find(lowerOf(needle)) != std::string::npos; }
}  // namespace

std::vector<Editor::ProjectRow> Editor::projectRows() {
    std::vector<ProjectRow> rows;
    auto rateOf = [](const MediaView& m) {
        if (!m.hasVideo) return m.sampleRate > 0 ? std::to_string(m.sampleRate) + " Hz" : std::string();
        char b[32];
        if (std::abs(m.fps - std::round(m.fps)) < 0.005) std::snprintf(b, sizeof b, "%d fps", int(std::lround(m.fps)));
        else std::snprintf(b, sizeof b, "%.2f fps", m.fps);
        return std::string(b);
    };
    auto fill = [&](ProjectRow& r, const MediaView& m) {
        r.name = m.name;
        r.offline = !m.online;
        const double fps = m.fps > 0 ? m.fps : 25;
        r.rate = r.offline ? std::string("—") : rateOf(m);
        r.rateNum = m.hasVideo ? m.fps : double(m.sampleRate);
        r.start = r.offline ? std::string("—") : timecode(0, fps);
        r.duration = r.offline ? std::string("—") : timecode(m.duration, fps);
        r.seconds = m.duration;
        r.video = r.offline ? std::string("—")
                            : (m.width > 0 && m.height > 0 ? std::to_string(m.width) + "×" + std::to_string(m.height) : std::string());
        r.pixels = static_cast<long long>(m.width) * m.height;
        r.codec = r.offline ? std::string("Offline") : (m.hasVideo ? m.videoCodec : m.audioCodec);
    };
    // The column the headers chose; the name breaks a tie, so the order never depends on the project's own order.
    auto less = [this](const ProjectRow& a, const ProjectRow& b) {
        int c = 0;
        switch (m_sortColumn) {
            case 1: c = a.rateNum < b.rateNum ? -1 : a.rateNum > b.rateNum ? 1 : 0; break;
            case 2: c = 0; break;  // media start: every item starts at 0
            case 3: c = a.seconds < b.seconds ? -1 : a.seconds > b.seconds ? 1 : 0; break;
            case 4: c = a.pixels < b.pixels ? -1 : a.pixels > b.pixels ? 1 : 0; break;
            case 5: c = lowerOf(a.codec).compare(lowerOf(b.codec)); break;
            default: break;
        }
        if (c == 0) c = lowerOf(a.name).compare(lowerOf(b.name));
        if (c == 0) c = a.name.compare(b.name);
        return m_sortUp ? c < 0 : c > 0;
    };
    // Searching shows what matches, from every bin (board States: "Search all bins").
    if (!m_search.empty()) {
        for (int i = 0; i < int(m_media.size()); ++i) {
            const MediaView& m = m_media[std::size_t(i)];
            if (!containsNoCase(m.name, m_search)) continue;
            ProjectRow r;
            r.id = m.id;
            r.item = i;
            fill(r, m);
            rows.push_back(std::move(r));
        }
        std::sort(rows.begin(), rows.end(), less);
        return rows;
    }
    // The bins as a tree, each with its items under it (the board's Footage and Audio rows).
    std::function<void(qd_id, int)> walk = [&](qd_id parent, int depth) {
        std::vector<const BinView*> bins;
        for (const auto& b : m_bins)
            if (b.parent == parent) bins.push_back(&b);
        std::sort(bins.begin(), bins.end(), [](const BinView* a, const BinView* b) { return lowerOf(a->name) < lowerOf(b->name); });
        std::vector<ProjectRow> items;
        for (int i = 0; i < int(m_media.size()); ++i) {
            const MediaView& m = m_media[std::size_t(i)];
            if (m.bin != parent) continue;
            ProjectRow r;
            r.id = m.id;
            r.item = i;
            r.depth = depth;
            fill(r, m);
            items.push_back(std::move(r));
        }
        std::sort(items.begin(), items.end(), less);
        for (const BinView* b : bins) {
            ProjectRow r;
            r.bin = true;
            r.depth = depth;
            r.id = b->id;
            r.name = b->name;
            rows.push_back(std::move(r));
            if (!m_collapsedBins.count(b->id)) walk(b->id, depth + 1);
        }
        for (auto& r : items) rows.push_back(std::move(r));
    };
    walk(m_openBin, 0);
    return rows;
}

std::vector<std::string> Editor::projectListRows() {
    std::vector<std::string> out;
    for (const auto& r : projectRows())
        out.push_back(std::to_string(r.depth) + "|" + (r.bin ? "bin" : "item") + "|" + r.name + "|" + r.rate + "|" + r.start + "|" +
                      r.duration + "|" + r.video + "|" + r.codec);
    return out;
}

void Editor::paintProjectList(const Rect& area, const std::vector<ProjectRow>& rows) {
    // Header (board ProjectList): Name, Frame rate, Media start, Media duration, Video info, Codec, at the board's
    // columns; the sorted column carries its arrow, and clicking a header sorts by it (again flips the direction).
    struct Col {
        const char* label;
        float x;
        int index;
    };
    const Col cols[] = {{"Name", 0, 0},      {"Frame rate", 202, 1}, {"Media start", 284, 2},
                        {"Media duration", 402, 3}, {"Video info", 520, 4}, {"Codec", 624, 5}};
    const float headerY = area.y;
    m_c->fillRect({area.x, headerY + 19, area.w, 1}, T(C::barBorder));
    for (const auto& c : cols) {
        const float x = area.x + 10 + c.x;
        if (x > area.right() - 20) break;
        const bool active = m_sortColumn == c.index;
        const std::string label = std::string(c.label) + (active ? (m_sortUp ? " ▴" : " ▾") : "");
        text(label, {x, headerY + 3, 118, 13}, 11, active ? C::text : C::textFaint);
        hit({x - 4, headerY, 110, 20}, "prjsort:" + std::to_string(c.index)).down = [this, index = c.index](const Mouse&) {
            if (m_sortColumn == index) m_sortUp = !m_sortUp;
            else {
                m_sortColumn = index;
                m_sortUp = true;
            }
            m_host.invalidate();
        };
    }
    // Rows, 26 px apart (board ProjectList): a bin with its disclosure arrow, or an item with the six columns.
    const float firstY = headerY + 20;
    m_projectLength = 22 + 26 * float(rows.size()) + 8;
    float y = headerY + 22 - m_projectScroll;
    m_c->pushClip({area.x, firstY, area.w, area.bottom() - firstY});
    for (const auto& r : rows) {
        if (y > area.bottom()) break;
        if (y + 26 < firstY) { y += 26; continue; }
        const Rect row{area.x, y, area.w, 26};
        const std::string id = (r.bin ? "prjbin:" : "media:") + std::to_string(r.bin ? r.id : qd_id(r.item));
        const bool selected = !r.bin && r.item == m_selectedMedia;
        if (selected) m_c->fillRect(row, T(C::control));
        else if (hot(id)) m_c->fillRect(row, T(C::hoverFill));
        const float x = area.x + 10 + float(r.depth) * 18;
        if (r.bin) {
            const bool open = !m_collapsedBins.count(r.id);
            icon(open ? "chevron-down" : "chevron-right", {x, y + 8, 10, 10}, C::textMuted);
            icon("folder", {x + 14, y + 7, 12, 12}, C::textMuted);
            text(r.name, {x + 30, y + 5, std::max(40.f, area.right() - x - 34), 14}, 12, C::text);
        } else {
            text(r.name, {x, y + 5, 185, 14}, 12, r.offline ? C::renderRed : selected ? C::white : C::text);
            auto cell = [&](float cx, const std::string& s, bool strong = false) {
                if (area.x + cx > area.right() - 10) return;
                text(s, {area.x + cx, y + 6, 110, 13}, 11, r.offline ? C::renderRed : strong ? C::text : C::textMuted);
            };
            cell(212, r.rate);
            cell(294, r.start);
            cell(412, r.duration, true);
            cell(530, r.video);
            cell(634, r.codec);
        }
        const float from = std::max(row.y, firstY), to = std::min(row.bottom(), area.bottom());
        auto& h = hit({row.x, from, row.w, std::max(0.f, to - from)}, id);
        if (r.bin) {
            m_binPlaces.push_back({r.id, row});
            h.down = [this, id = r.id](const Mouse&) {
                if (m_collapsedBins.count(id)) m_collapsedBins.erase(id);
                else m_collapsedBins.insert(id);
                m_host.invalidate();
            };
            h.dbl = [this, id = r.id](const Mouse&) {
                m_collapsedBins.erase(id);
                openBin(id);
            };
        } else {
            h.down = [this, item = r.item](const Mouse& m0) { carryMedia(item, m0); };
            h.dbl = [this, item = r.item](const Mouse&) { openInSource(item); };
            h.right = [this, item = r.item](const Mouse& m) {
                m_selectedMedia = item;
                projectItemMenu(item, m.x, m.y);
            };
        }
        y += 26;
    }
    m_c->popClip();
}

void Editor::paintProjectGrid(const Rect& area, const std::vector<ProjectRow>& rows) {
    // Thumbnails (111 x 62, 117 / 89 apart, scaled by the zoom slider).
    const float tw = S::tileW * m_tileZoom, th = S::tileH * m_tileZoom, sx = tw + 6, syStep = th + 27;
    const int cols = std::max(1, int((area.w - 8 + 6) / sx));
    int n = 0;
    float last = 0;
    for (const auto& r : rows) {
        if (r.depth > 0) continue;  // what is in a bin is seen by opening it
        if (r.bin) {
            const float x = area.x + 8 + float(n % cols) * sx, y = area.y + float(n / cols) * syStep - m_projectScroll;
            last = y + m_projectScroll - area.y + syStep;
            ++n;
            if (y > area.bottom() || y + syStep < area.y) continue;
            const Rect tile{x, y, tw, th};
            const std::string id = "bin:" + std::to_string(r.id);
            m_c->fillRoundRect(tile, 3, T(C::control));
            m_c->strokeRoundRect(tile, 3, hot(id) ? 1.5f : 1.f, T(hot(id) ? C::accent : C::fieldRing));
            const float side = std::min(34.f, th * 0.55f);
            icon("folder", {x + (tw - side) / 2, y + (th - side) / 2, side, side}, C::textMuted);
            std::size_t inside = 0;
            for (const auto& m : m_media) inside += m.bin == r.id;
            text(r.name, {x, y + th + 4, tw - 24, 13}, 11, C::text);
            text(std::to_string(inside), {x, y + th + 4, tw, 13}, 10.5f, C::textFaint, 400, 2);
            m_binPlaces.push_back({r.id, tile});
            auto& h = hit({tile.x, std::max(tile.y, area.y), tile.w, std::max(0.f, std::min(tile.bottom() + 18, area.bottom()) - std::max(tile.y, area.y))}, id);
            h.down = [this](const Mouse&) { m_selectedMedia = -1; m_focus = "project"; };
            h.dbl = [this, bin = r.id](const Mouse&) { openBin(bin); };
            continue;
        }
        const int i = r.item;
        const MediaView& m = m_media[std::size_t(i)];
        const std::string id = "media:" + std::to_string(i);
        const float x = area.x + 8 + float(n % cols) * sx, y = area.y + float(n / cols) * syStep - m_projectScroll;
        last = y + m_projectScroll - area.y + syStep;
        ++n;
        if (y > area.bottom() || y + syStep < area.y) continue;
        Rect tile{x, y, tw, th};
        m_c->fillRoundRect(tile, 3, T(C::black));
        if (m.hasVideo) {
            askThumb(m);
            std::lock_guard lock(m_thumbMutex);
            const Thumb& t = m_thumbs[m.path];
            if (!t.px.empty()) m_c->drawImage(t.px.data(), t.w, t.h, t.w * 4, tile);
        } else {
            icon("wave-audio", {x + tw / 2 - 12, y + th / 2 - 12, 24, 24}, C::textFaint);
        }
        m_c->strokeRoundRect(tile, 3, 1, T(C::fieldRing));
        const Color lc = m.hasVideo ? kLabels[m.still ? 1 : 0].clip : kLabels[3].clip;
        m_c->fillRect({x, y + th - 3, tw, 3}, T(lc));
        const std::string d = minsec(m.duration);
        const float dw = measure(d, 9.5f, 400, true) + 6;
        m_c->fillRoundRect({x + tw - dw - 3, y + th - 17, dw, 12}, 2, T(C::badge));
        text(d, {x + tw - dw - 3, y + th - 17, dw, 12}, 9.5f, C::white, 400, 1, true);
        text(m.name, {x, y + th + 4, tw, 13}, 11, m.online ? C::text : C::renderRed);
        if (int(i) == m_selectedMedia) m_c->strokeRoundRect(tile, 3, 2, T(C::accent));
        else if (hot(id)) m_c->strokeRoundRect(tile, 3, 1, T(C::textMuted));
        tile.h += 18;
        auto& h = hit({tile.x, std::max(tile.y, area.y), tile.w, std::max(0.f, std::min(tile.bottom(), area.bottom()) - std::max(tile.y, area.y))}, id);
        h.down = [this, i](const Mouse& m0) { carryMedia(i, m0); };
        h.dbl = [this, i](const Mouse&) { openInSource(i); };
        h.right = [this, i](const Mouse& m) {
            m_selectedMedia = i;
            projectItemMenu(i, m.x, m.y);
        };
    }
    m_projectLength = last + 8;
}

void Editor::carryMedia(int i, const Mouse& m0) {
    m_selectedMedia = i;
    m_focus = "project";
    // Dragging an item onto the timeline places it there (Overwrite on the track under the pointer).
    startDrag(
        [this, m0](const Mouse& mm) {
            if (std::hypot(mm.x - m0.x, mm.y - m0.y) > 4) m_carried = Carried::Media;
            if (m_carried == Carried::Media) (void)mediaDrop(m_selectedMedia, mm);  // for the line where it snaps
        },
        [this, i](const Mouse& mm) {
            if (m_carried != Carried::Media) return;
            m_carried = Carried::None;
            m_snapLine.reset();
            if (i >= int(m_media.size())) return;
            for (const auto& place : m_binPlaces)  // onto a bin: into it
                if (inside(place.second, mm.x, mm.y)) {
                    const qd_id item = m_media[std::size_t(i)].id;
                    if (qd_panel_move(m_project, &item, 1, place.first) >= 0) edited();
                    return;
                }
            if (!inside(m_tlArea, mm.x, mm.y)) return;
            const MediaView md = m_media[std::size_t(i)];
            if (mm.mods & ModAlt) {  // Replace edit (board ReplaceEdit-ColorMatte): Alt + drop onto a clip
                for (const auto& c : m_clips) {
                    if (c.track >= m_tracks.size()) continue;  // a clip whose track outlived it is not drawn or hit
                    const TrackView& t = m_tracks[c.track];
                    const float ry = m_tlArea.y + t.y;
                    if (onTrack(t, mm.y) && mm.x >= timeToX(c.start) && mm.x < timeToX(c.start + c.duration)) {
                        if (qd_clip_replace_source(m_project, m_seq, c.id, md.path.c_str(), 0) != 1)
                            m_host.ask("Replace", "The clip was not replaced:\n" + std::string(qd_last_error()), 1);
                        edited();
                        return;
                    }
                }
            }
            const auto drop = mediaDrop(i, mm);
            m_snapLine.reset();
            if (!drop) return;
            qd_id ids[8];
            const bool insert = (mm.mods & ModCtrl) != 0;  // Ctrl: what is there makes room
            const auto put = insert ? qd_edit_insert : qd_edit_overwrite;
            if (put(m_project, m_seq, md.path.c_str(), 0, drop->length, drop->at, drop->video, drop->audio, ids, 8) < 0)
                m_host.ask(insert ? "Insert" : "Overwrite", "The clip was not placed:\n" + std::string(qd_last_error()), 1);
            edited();
        },
        Cursor::Arrow);
}

std::optional<Editor::Drop> Editor::mediaDrop(int item, const Mouse& mm) {
    m_snapLine.reset();
    if (item < 0 || item >= int(m_media.size()) || !m_seq || !inside(m_tlArea, mm.x, mm.y)) return std::nullopt;
    const MediaView& md = m_media[std::size_t(item)];
    Drop d;
    for (const auto& t : m_tracks)
        if (const float y = m_tlArea.y + t.y; mm.y >= y && mm.y < y + t.h) (t.video ? d.video : d.audio) = t.id;
    for (const auto& t : m_tracks) {  // the other half goes to the first track of its kind
        if (!d.video && t.video) d.video = t.id;
        if (!d.audio && !t.video) d.audio = t.id;
    }
    if (!md.hasVideo) d.video = 0;
    if (!md.hasAudio) d.audio = 0;
    d.at = xToTime(mm.x);
    d.length = md.duration > 0 ? md.duration : std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str()));
    double s = 0;
    if (m_snap && qd_snap(m_project, m_seq, d.at, 8 / m_pxPerSec, m_position, 0, &s) == 1) m_snapLine = d.at = s;
    return d;
}

void Editor::paintProjectEmpty(const Rect& area) {
    // Board States: the empty Project panel.
    text("Import media to start", {area.x, area.y + 44, area.w, 18}, 13, C::textStrong, 600, 1);
    text("Drag files here, or use File › Import. Proxies and transcripts are made in the background.",
         {area.x + 12, area.y + 68, area.w - 24, 16}, 12, C::textMuted, 400, 1);
    const float bw = measure("Import…", 12, 600) + 32, mw = measure("Media Browser", 12) + 32;
    const float bx = std::round(area.x + (area.w - (bw + 8 + mw)) / 2);
    const Rect imp{bx, area.y + 104, bw, 24}, mb{bx + bw + 8, area.y + 104, mw, 24};
    m_c->fillRoundRect(imp, 12, T(hot("prj:empty-import") ? rgb(0xF5B366) : C::accent));
    text("Import…", {imp.x, imp.y + 4, imp.w, 15}, 12, C::onAccent, 600, 1);
    hit(imp, "prj:empty-import").down = [this](const Mouse&) { importDialog(); };
    m_c->fillRoundRect(mb, 12, T(hot("prj:empty-browser") ? C::controlRaised : C::control));
    text("Media Browser", {mb.x, mb.y + 4, mb.w, 15}, 12, C::textStrong, 400, 1);
    hit(mb, "prj:empty-browser").down = [this](const Mouse&) { command("Media Browser"); };
}

void Editor::paintProjectNoResults(const Rect& area) {
    // Board States: a search with no match. The panel searches every bin already, so the link clears the filter.
    text("No results for “" + m_search + "”", {area.x, area.y + 40, area.w, 18}, 13, C::textStrong, 600, 1);
    text("Check the spelling, or search all bins.", {area.x + 12, area.y + 64, area.w - 24, 16}, 12, C::textMuted, 400, 1);
    const float w = measure("Search all bins", 12) + 24;
    const Rect all{std::round(area.x + (area.w - w) / 2), area.y + 92, w, 24};
    if (hot("prj:search-all")) m_c->fillRoundRect(all, 12, T(C::hoverFill));
    text("Search all bins", {all.x, all.y + 4, all.w, 15}, 12, C::text, 400, 1);
    hit(all, "prj:search-all").down = [this](const Mouse&) {
        m_search.clear();
        if (m_editText == &m_search) m_editText = nullptr;
        m_editId.clear();
        m_host.invalidate();
    };
}

void Editor::projectItemMenu(int item, float x, float y) {
    const Menu* m = m_menus.contextMenu("PROJECT ITEM");
    if (!m) return;
    auto items = m->items;
    bind(items);
    for (auto& it : items) {
        if (it.label.rfind("Open in Source", 0) == 0 || it.label == "Open in Source Monitor") { it.command = "src"; it.enabled = true; }
        if (it.label.rfind("Reveal in", 0) == 0) { it.command = "reveal"; it.enabled = true; }
        if (it.label == "Clear" || it.label == "Delete") { it.command = "remove-item"; it.enabled = true; }
        if (it.label == "Insert" || it.label == "Overwrite") it.enabled = true;
    }
    const std::string c = menu(items, x, y);
    if (c == "src") openInSource(item);
    else if (c == "reveal") m_host.reveal(m_media[std::size_t(item)].path);
    else if (c == "remove-item") {
        const qd_id id = m_media[std::size_t(item)].id;
        if (qd_panel_remove(m_project, &id, 1) >= 0) { m_selectedMedia = -1; edited(); }
    } else if (c == "Insert" || c == "Overwrite") {
        openInSource(item);
        command(c);
    } else command(c);
}

// ---------------------------------------------------------------- Timeline (Main, C-TrackHeader, C-Ruler, C-Clip)
void Editor::paintTimeline(const Rect& b) {
    if (!m_project || m_seq == 0) {
        // Board States: an empty timeline, with the dashed amber area a clip is dropped in to make a sequence.
        const Rect drop{b.x + 12, b.y + 12, b.w - 24, b.h - 24};
        for (float x = drop.x; x < drop.right(); x += 10) {
            const float w = std::min(6.f, drop.right() - x);
            m_c->fillRect({x, drop.y, w, 1}, T(C::accentSoft));
            m_c->fillRect({x, drop.bottom() - 1, w, 1}, T(C::accentSoft));
        }
        for (float y = drop.y; y < drop.bottom(); y += 10) {
            const float h = std::min(6.f, drop.bottom() - y);
            m_c->fillRect({drop.x, y, 1, h}, T(C::accentSoft));
            m_c->fillRect({drop.right() - 1, y, 1, h}, T(C::accentSoft));
        }
        text("Drop media here to create a sequence", {b.x, b.y + b.h / 2 - 18, b.w, 18}, 13, C::textStrong, 600, 1);
        text("The sequence takes the frame size and rate of the first clip.", {b.x, b.y + b.h / 2 + 4, b.w, 16}, 12, C::textMuted, 400, 1);
        hit(drop, "tl:drop").dbl = [this](const Mouse&) { importDialog(); };
        return;
    }
    // Timecode (15 px amber) and the timeline's toggles (23 x 22, #3A3A3A when on).
    text(timecode(m_position, m_fps), {b.x + S::stripInset, b.y + 2, 140, 18}, 15, C::accent, 400, 0, true);
    const float tx = b.x + S::stripInset, ty = b.y + 25;
    const auto place = [tx, ty](int i) { return Rect{tx + float(i) * (S::control + S::controlGap), ty, S::control, S::control}; };
    const auto says = [this](const char* tip, const char* keys, const char* why = "") {
        m_nextHits.back().tip = shownText(tip);
        m_nextHits.back().tipKeys = keys;
        m_nextHits.back().tipWhy = shownText(why);
    };
    iconButton("tl:nest", "insert", place(0), S::smallIcon, C::textOff, nullptr);
    says("Insert sequences as nests", "", "a sequence cannot be dragged into another one yet");
    iconButton("tl:snap", "snap", place(1), S::smallIcon, m_snap ? C::textStrong : C::textMuted, [this] { command("Snap in Timeline"); }, m_snap, C::controlRaised);
    says("Snap in Timeline", "S");
    iconButton("tl:link", "link", place(2), S::smallIcon, m_linked ? C::textStrong : C::textMuted, [this] { command("Linked Selection"); }, m_linked, C::controlRaised);
    says("Linked Selection", "");
    iconButton("tl:marker", "marker2", place(3), S::smallIcon, C::textMuted, [this] { addMarker(); });
    says("Add Marker", "M");
    iconButton("tl:settings", "wrench", place(4), S::smallIcon, C::textMuted, [this, r = place(4)] { timelineView(r.x, r.bottom() + 4); });
    says("Timeline display settings", "");
    iconButton("tl:captions", "captions", place(5), S::smallIcon, C::textOff, nullptr);
    says("Caption tracks", "", "captions are clips on a video track for now");
    // Areas: the headers; ruler to y + 54; tracks under it; scrollbars right (14) and bottom (12).
    const float hx = b.x + S::trackHeaders();
    const Rect ruler{hx, b.y, b.right() - S::vScroll - hx, 54};
    const Rect tracks{b.x, b.y + 55, b.w - S::vScroll, b.h - 55 - S::hScroll - 2};
    m_tlArea = {hx, tracks.y, ruler.w, tracks.h};
    stepView();
    // Ruler: a labelled mark every N s (labels about 80 px apart), four small marks between.
    double stepSec = 1;
    for (double s : {1 / m_fps, 5 / m_fps, 10 / m_fps, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0})
        if ((stepSec = s) * m_pxPerSec >= 80) break;
    m_c->pushClip(ruler);
    for (double t = std::floor(m_scrollSec / stepSec) * stepSec; timeToX(t) < ruler.right(); t += stepSec) {
        const float x = float(timeToX(t));
        m_c->fillRect({x, b.y + 42, 1, 9}, T(C::rulerMajor));
        for (int k = 1; k < 5; ++k) m_c->fillRect({float(timeToX(t + stepSec * k / 5)), b.y + 47, 1, 4}, T(C::rulerMinor));
        text(timecode(t, m_fps), {x + 3, b.y + 17, 80, 11}, 9.5f, C::textMuted, 400, 0, true);
    }
    // Render bar (3 px): what plays as it is, should play, may not play in real time, is rendered.
    const Json bar = Json::parse(qd_render_bar_json(m_project, m_seq, m_scrollSec, xToTime(ruler.right()))).value();
    if (bar.isArray())
        for (const auto& run : bar.asArray()) {
            const std::string st = run.at("state").asString();
            if (st == "none") continue;
            const Color c = st == "green" ? C::renderGreen : st == "red" ? C::renderRed : C::renderYellow;
            const float a = float(timeToX(run.at("start").asNumber())), z = float(timeToX(run.at("end").asNumber()));
            m_c->fillRect({a, b.y + 51, z - a, 3}, T(c));
        }
    // In / Out on the ruler, sequence markers.
    if (m_in >= 0 || m_out >= 0) {
        const float a = float(timeToX(m_in >= 0 ? m_in : 0)), z = float(timeToX(m_out >= 0 ? m_out : m_duration));
        m_c->fillRect({a, b.y + 30, z - a, 10}, T(C::accentRange));
    }
    for (const auto& mk : m_markers) {
        const float x = float(timeToX(mk.at("time").asNumber()));
        const std::string col = mk.at("color").asString();
        const Color c = col == "red" ? C::renderRed : col == "purple" ? rgb(0x9A7FD6) : col == "orange" ? C::accent
                      : col == "yellow" ? C::peak : col == "blue" ? kLabels[3].clip : col == "cyan" ? rgb(0x2EC4B0)
                      : col == "white" ? C::white : C::renderGreen;
        icon("marker2", {x - 4, b.y + 4, 8, 9}, c);
    }
    // where the pointer is in time, on the ruler, wherever it is over the tracks
    if (m_mouseIn && m_mouse.x >= ruler.x && m_mouse.x < ruler.right() && m_mouse.y >= ruler.y && m_mouse.y < tracks.bottom())
        m_c->fillRect({m_mouse.x, b.y + 4, 1, 47}, T(C::textMuted));
    m_c->popClip();
    auto& rh = hit(ruler, "tl:ruler", Cursor::Hand);
    rh.down = [this](const Mouse& m) {
        m_sourceActive = false;
        m_view.stop();
        const auto to = [this](const Mouse& mm) {  // Shift: from edit to edit and marker to marker
            double at = xToTime(mm.x), s = 0;
            m_snapLine.reset();
            if ((mm.mods & ModShift) && qd_snap(m_project, m_seq, at, 10 / m_pxPerSec, -1, 0, &s) == 1) m_snapLine = at = s;
            seek(at);
        };
        to(m);
        m_scrubbing = true;
        startDrag(to, [this](const Mouse&) {
            m_scrubbing = false;
            m_snapLine.reset();
        }, Cursor::Hand);
    };
    rh.wheel = [this](float n, unsigned mods) {
        // Alt zooms about the moment under the pointer, Ctrl goes through the tracks, Shift goes further.
        if (mods & ModAlt) zoomAbout(zoomGoal() * std::pow(1.25, double(n)), xToTime(m_mouse.x));
        else if (mods & ModCtrl) scrollTracks(m_mouse.y < m_audioLanes.y, n * 40);
        else viewTo(zoomGoal(), std::max(0.0, scrollGoal() - n * (mods & ModShift ? 300 : 90) / zoomGoal()));
    };

    // Tracks: video V3..V1 over audio A1..A4 (all as tall as each other until the person changes them).
    std::vector<std::size_t> order;
    for (std::size_t i = m_tracks.size(); i-- > 0;)
        if (m_tracks[i].video) order.push_back(i);
    for (std::size_t i = 0; i < m_tracks.size(); ++i)
        if (!m_tracks[i].video) order.push_back(i);
    float tall[2] = {0, 0};  // the sound tracks' height, the picture tracks'
    for (std::size_t k = 0; k < order.size(); ++k) {
        TrackView& t = m_tracks[order[k]];
        t.h = std::round(std::max(24.f, S::trackHeight * (t.video ? m_videoHeight : m_audioHeight)));
        tall[t.video] += t.h + 1;
    }
    // The line between them: where the person put it, or low enough for the picture tracks while the sound keeps a share.
    const float share = m_split >= 0 ? m_split * tracks.h : std::min(tall[1], std::max(tracks.h * 0.35f, tracks.h - tall[0] - S::trackLine));
    const float line = std::round(std::clamp(share, std::min(24.f, tracks.h), std::max(24.f, tracks.h - 26)));
    m_videoLanes = {tracks.x, tracks.y, tracks.w, line};
    m_audioLanes = {tracks.x, tracks.y + line + S::trackLine, tracks.w, std::max(0.f, tracks.h - line - S::trackLine)};
    m_trackScrollMax = std::max(0.f, tall[1] - line);
    m_audioScrollMax = std::max(0.f, tall[0] - m_audioLanes.h);
    scrollTracks(true, 0);
    scrollTracks(false, 0);
    float vy = line - tall[1] + m_videoScroll, ay = line + S::trackLine - m_audioScroll;
    for (const std::size_t i : order) {
        TrackView& t = m_tracks[i];
        float& y = t.video ? vy : ay;
        t.y = y;
        y += t.h + 1;
    }
    m_tlTracks = tracks;
    m_c->pushClip(tracks);
    for (const bool pictures : {true, false}) {
    const Rect& view = pictures ? m_videoLanes : m_audioLanes;
    const std::size_t firstHit = m_nextHits.size();
    m_c->pushClip(view);
    m_c->fillRect({hx, view.y, tracks.right() - hx, view.h}, T(C::track));
    for (std::size_t k = 0; k < order.size(); ++k) {
        const std::size_t ti = order[k];
        TrackView& t = m_tracks[ti];
        if (t.video != pictures) continue;
        const float ry = tracks.y + t.y;
        const Rect head{b.x, ry, S::trackHeaders(), t.h}, lane{hx, ry, tracks.right() - hx, t.h};
        m_c->fillRect(head, T(C::panel));
        m_c->fillRect(lane, T(C::track));
        m_c->fillRect({b.x, ry + t.h, tracks.w, 1}, T(C::trackLine));
        const float cy = ry + t.h / 2;
        const bool first = t.label == "V1" || t.label == "A1";
        // Source patch (the Source clip's V1 / A1 goes here), lock, the track's target button, its toggles.
        if (first && !m_src.path.empty()) {
            m_c->fillRoundRect({b.x + S::headerStep(0) + 2, cy - 10, 20, 20}, 3, T(C::accentSoft));
            text(t.label, {b.x + S::headerStep(0) + 2, cy - 5.5f, 20, 11}, 9.5f, C::accent, 400, 1, true);
        }
        const auto step = [&](int i) { return Rect{b.x + S::headerStep(i), cy - S::control / 2, S::control, S::control}; };
        iconButton("trk:lock:" + t.label, t.locked ? "lock" : "unlock", step(1), S::smallIcon, t.locked ? C::accent : C::textMuted,
                   [this, ti] {
                       TrackView& tt = m_tracks[ti];
                       qd_track_set(m_project, m_seq, tt.id, "locked", tt.locked ? 0 : 1);
                       edited();
                   });
        const Rect tb{b.x + S::headerStep(2), ry, S::control, t.h};
        if (t.target) m_c->fillRoundRect(tb, 3, T(C::accent));
        text(t.label, {tb.x, cy - 6.5f, tb.w, 13}, 10.5f, t.target ? C::onAccent : C::textMuted, t.target ? 600 : 400, 1, true);
        auto& th = hit(tb, "trk:target:" + t.label);
        th.tip = shownText("Target track");
        th.tipBody = shownText("Shift: every track of this kind");
        th.down = [this, ti](const Mouse& m) {
            const bool on = !m_tracks[ti].target;
            for (std::size_t i = 0; i < m_tracks.size(); ++i)
                if (i == ti || ((m.mods & ModShift) && m_tracks[i].video == m_tracks[ti].video)) m_tracks[i].target = on;
        };
        if (t.h >= 58) {  // an open track says its name under its buttons
            const std::string name = shownText(t.video ? "Video" : "Audio") + " " + t.label.substr(1);
            text(name, {b.x + S::headerStep(3) + 5, cy + 12, S::trackHeaders() - S::headerStep(3) - 12, 13}, 11, C::textMuted);
        }
        const auto sync = [this, ti] {
            qd_track_set(m_project, m_seq, m_tracks[ti].id, "syncLocked", m_tracks[ti].synced ? 0 : 1);
            edited();
        };
        if (t.video) {
            iconButton("trk:sync:" + t.label, "film", step(3), S::smallIcon, t.synced ? C::textMuted : C::textOff, sync);
            says(t.synced ? "Sync lock: on" : "Sync lock: off", "");
            iconButton("trk:eye:" + t.label, t.muted ? "eye-off" : "eye", step(4), S::smallIcon, t.muted ? C::textOff : C::textMuted,
                       [this, ti] {
                           qd_track_set(m_project, m_seq, m_tracks[ti].id, "muted", m_tracks[ti].muted ? 0 : 1);
                           edited();
                       });
        } else {
            iconButton("trk:sync:" + t.label, "film", step(3), S::smallIcon, t.synced ? C::textMuted : C::textOff, sync);
            says(t.synced ? "Sync lock: on" : "Sync lock: off", "");
            const Rect mb = step(4), sb = step(5);
            if (t.muted) m_c->fillRoundRect(mb, 3, T(C::accent));
            text("M", mb, 10, t.muted ? C::onAccent : C::textMuted, 600, 1);
            hit(mb, "trk:mute:" + t.label).down = [this, ti](const Mouse&) {
                qd_track_set(m_project, m_seq, m_tracks[ti].id, "muted", m_tracks[ti].muted ? 0 : 1);
                edited();
            };
            if (t.solo) m_c->fillRoundRect(sb, 3, T(C::peak));
            text("S", sb, 10, t.solo ? C::onAccent : C::textMuted, 600, 1);
            hit(sb, "trk:solo:" + t.label).down = [this, ti](const Mouse&) {
                m_tracks[ti].solo = !m_tracks[ti].solo;
                qd_track_set(m_project, m_seq, m_tracks[ti].id, "solo", m_tracks[ti].solo ? 1 : 0);
                edited();
            };
            iconButton("trk:mic:" + t.label, "mic", step(6), S::smallIcon, C::textOff, nullptr);
            says("Voice-over", "", "recording from a microphone is not built yet");
        }
        hit(head, "trk:head:" + t.label).right = [this, ti](const Mouse& m) { trackMenu(ti, m.x, m.y); };
    }
    m_c->popClip();
    clipHits(firstHit, view);
    }
    m_c->fillRect({b.x, m_videoLanes.bottom(), tracks.w, S::trackLine}, T(C::trackSplit));
    // Clips.
    m_c->pushClip(m_tlArea);
    // The selected gap: an outline over the empty stretch, so Ripple Delete has something visible to act on.
    if (m_gap.track) {
        double from = 0, to = 0;
        for (const TrackView& t : m_tracks)
            if (t.id == m_gap.track && gapAt(t.id, m_gap.at, from, to)) {
                const float ry = tracks.y + t.y;
                const float gx0 = float(timeToX(from)), gx1 = float(timeToX(to));
                m_c->strokeRoundRect({gx0 + 1, ry + 2, std::max(2.f, gx1 - gx0 - 2), t.h - 4}, 2, 1.5f, T(C::accent));
            }
    }
    // Thumbnails are asked for before any clip is drawn: askThumb can rebuild the clip and media lists, and a reference
    // into m_clips held across that rebuild is a dangling read. That is the access violation this function took inside
    // WM_PAINT (0xC0000005, stack: paintTimeline <- paintPanel <- paintGroup <- paintWorkspace).
    for (const ClipView& c : m_clips) {
        if (c.media.empty()) continue;
        bool have = false;
        {
            std::lock_guard lock(m_thumbMutex);
            have = !m_thumbs[c.media].px.empty();
        }
        if (have) continue;
        for (const auto& m : m_media)
            if (m.path == c.media) {
                askThumb(m);
                break;
            }
    }
    // What the hand holds is drawn last, over everything it passes.
    const bool carrying = m_gesture.on && m_gesture.moved && m_gesture.edit == pointer::Edit::Move;
    for (const bool pictures : {true, false}) {
    m_c->pushClip(pictures ? m_videoLanes : m_audioLanes);
    for (const bool shadow : {false, true})
    for (const ClipView& c : m_clips) {
        if (c.track >= m_tracks.size() || m_tracks[c.track].video != pictures) continue;
        if (shadow && !(carrying && m_gesture.clips.count(c.id) != 0)) continue;
        // A clip whose track index outlived its track is not drawn: indexing m_tracks with it is a read past the end.
        if (c.track >= m_tracks.size()) continue;
        const Placed at = shadow ? targetOf(c) : placed(c);  // where it is, or where the hand is taking it
        const TrackView& t = m_tracks[at.track];
        const float x0 = float(timeToX(at.start)), x1 = float(timeToX(at.start + at.duration));
        if (x1 < m_tlArea.x || x0 > m_tlArea.right()) continue;
        const float ry = tracks.y + t.y;
        const Rect r{x0, ry + 1, std::max(2.f, x1 - x0), t.h - 2};
        bool audioOnly = false, offline = false;
        for (const auto& m : m_media)
            if (m.path == c.media) {
                audioOnly = audioOnly || !m.hasVideo;
                offline = offline || !m.online;
            }
        // board ClipTypes: offline clips are #5A2224 with #F2A0A0 names; a disabled clip is drawn at 40 %
        const auto dim = [this, &c, shadow](Color col) {
            col = T(col);
            if (shadow) return Color{(col.rgba & 0xFFFFFF00u) | std::uint32_t(std::lround(col.a() * 0.72f))};
            return c.enabled ? col : Color{(col.rgba & 0xFFFFFF00u) | std::uint32_t(std::lround(col.a() * 0.4f))};
        };
        const Color label = offline ? rgb(0x5A2224) : clipColor(c.kind, t.video, audioOnly);
        // A sound clip is its label's colour made dark, and its waveform the same colour made light: whatever the label,
        // the sound stands out of the clip.
        const Color fill = t.video || offline ? label : shade(label, -0.52f);
        if (shadow) m_c->fillRoundRect(r, 2, rgba(0x0A0A0A99));
        m_c->fillRoundRect(r, 2, dim(fill));
        const bool expanded = t.h >= S::trackHeight;
        // A video clip shows its first frame on an open track; an audio clip its file's sound.
        const std::string mediaPath = c.media;  // a copy: nothing below may hold a reference into m_clips
        if (t.video && expanded && !shadow && !mediaPath.empty() && shows("Show Video Thumbnails")) {
            std::lock_guard lock(m_thumbMutex);
            const Thumb& th = m_thumbs[mediaPath];
            // The picture is only drawn when the buffer really holds w x h pixels: a thumbnail whose size and buffer
            // disagree would be read past its end by drawImage, which is an access violation, not a wrong picture.
            if (!th.px.empty() && th.w > 0 && th.h > 0 && th.px.size() >= std::size_t(th.w) * std::size_t(th.h) * 4) {
                const float tw = std::min(r.w, (t.h - 2) * 16.f / 9.f);
                m_c->pushClip({r.x, r.y, tw, r.h});
                m_c->drawImage(th.px.data(), th.w, th.h, th.w * 4, {r.x, r.y, tw, r.h});
                m_c->popClip();
            }
        }
        if (!t.video && expanded) {
            const Rect wave{r.x, r.y + 13, r.w, r.h - 13};
            if (shows("Show Audio Waveforms")) paintWaveform(c, wave, shade(label, 0.42f));
            if (!shadow && !c.volumeAnimated && shows("Show Volume Line")) {
                const float vy = volumeLineY(c.volumeDb, wave);
                m_c->fillRect({r.x, vy - 1, r.w, 3}, rgba(0x00000040));
                m_c->fillRect({r.x, vy - 0.5f, r.w, 1.5f}, rgba(0xFFFFFFD9));
            }
        }
        std::string name = shows(t.video ? "Show Video Names" : "Show Audio Names") ? c.name : std::string();
        if (shows("Show Clip Durations", false) && r.w > 110) name += (name.empty() ? "" : "  ") + timecode(c.duration, m_fps);
        if (std::fabs(c.speed - 1.0) > 1e-9 || c.reverse) {  // "Drone_Nile_02.mov [150 %]", reversed "[-100 %]"
            char pct[32];
            std::snprintf(pct, sizeof pct, " [%s%g %%]", c.reverse ? "-" : "", std::round(c.speed * 10000.0) / 100.0);
            name += pct;
        }
        if (c.remapped && t.video) name += " · Time Remapping ▾";
        const Color nameColor = offline ? rgb(0xF2A0A0) : C::white;
        text(name, {r.x + 5, expanded ? r.y + 1 : r.y + (r.h - 13) / 2, std::max(0.f, r.w - (c.fx ? 24 : 10)), 13},
             t.video ? 11.f : 10.5f, dim(nameColor));
        if (offline && r.w > 40) icon("warn", {r.right() - 34, r.y + 2, 12, 12}, rgb(0xF2A0A0));
        if (!offline && !c.media.empty() && m_proxiesOn && r.w > 90 && proxyFor(c.media)) {  // "PROXY" while a proxy plays
            const Rect badge{r.right() - 61, r.y + 2, 39, 12};
            m_c->fillRoundRect(badge, 2, rgba(0x000000AA));
            text("PROXY", {badge.x + 4, badge.y, 35, 12}, 9.5f, C::accent);
        }
        if (c.fx && r.w > 30 && shows("Show FX Badges")) text("fx", {r.right() - 14, r.y + 1, 10, 13}, 10, dim(C::white));
        const bool sel = m_selected.count(c.id) > 0;
        if (shadow) {
            m_c->strokeRoundRect(r, 2, 1.5f, T(C::accent));
        } else if (sel) {
            m_c->fillRoundRect(r, 2, T(C::clipSelectedFill));
            m_c->strokeRoundRect(r, 2, 1.5f, T(C::white));
        } else {
            m_c->strokeRoundRect(r, 2, 1, T(C::clipRing));
        }
        if (!shadow && r.w > 12) {  // a white corner: the file has nothing before its first frame, or after its last
            double length = 0;
            for (const auto& m : m_media)
                if (m.path == c.media && !m.still) length = m.duration;
            const double end = c.sourceIn + c.duration * std::fabs(c.speed), close = 0.5 / std::max(1.0, m_fps);
            const bool first = length > 0 && c.sourceIn < close, last = length > 0 && end > length - close;
            if (c.reverse ? last : first) m_c->fillPolygon({{r.x, r.y}, {r.x + 5, r.y}, {r.x, r.y + 5}}, T(C::white));
            if (c.reverse ? first : last) m_c->fillPolygon({{r.right(), r.y}, {r.right() - 5, r.y}, {r.right(), r.y + 5}}, T(C::white));
        }
    }
    m_c->popClip();
    }
    if (shows("Show Through Edits"))  // a cut with nothing missing: the two halves still run on
        for (const ClipView& a : m_clips)
            for (const ClipView& z : m_clips)
                if (throughEdit(a, z) && a.track < m_tracks.size()) {
                    const TrackView& t = m_tracks[a.track];
                    const float x = float(timeToX(z.start)), y0 = tracks.y + t.y;
                    if (x < m_tlArea.x || x > m_tlArea.right() || t.h < 20) continue;
                    m_c->fillPolygon({{x - 4, y0 + 2}, {x, y0 + 6}, {x - 4, y0 + 10}}, T(C::white));
                    m_c->fillPolygon({{x + 4, y0 + 2}, {x, y0 + 6}, {x + 4, y0 + 10}}, T(C::white));
                }
    paintTimelineGesture(tracks);
    // The playhead: an amber line through the tracks, two pixels wide with a dark edge so that it reads on any clip.
    const float px = float(timeToX(m_position));
    if (px >= m_tlArea.x && px <= m_tlArea.right()) {
        m_c->fillRect({px - 1.5f, tracks.y, 4, tracks.h}, rgba(0x00000059));
        m_c->fillRect({px - 0.5f, tracks.y, 2, tracks.h}, T(C::accent));
    }
    m_c->popClip();
    m_c->popClip();
    // Playhead head on the ruler (11 x 16, pointing down).
    if (px >= m_tlArea.x && px <= m_tlArea.right()) {
        const float yb = b.y + 54;
        m_c->fillPolygon({{px - 5, yb - 16}, {px + 6, yb - 16}, {px + 6, yb - 6}, {px + 0.5f, yb}, {px - 5, yb - 6}}, T(C::accent));
        m_c->fillRect({px - 0.5f, yb - 4, 2, std::max(4.f, tracks.y - yb + 5)}, T(C::accent));
    }
    // Clip interaction: one hit for the whole lane area (tools decide).
    auto& ch = hit(m_tlArea, "tl:clips", Cursor::Arrow);
    ch.down = [this, tracks](const Mouse& m) { timelineDown(m, tracks, false); };
    ch.dbl = [this, tracks](const Mouse& m) { timelineDown(m, tracks, true); };
    ch.right = [this, tracks](const Mouse& m) {
        // The clip is found first and acted on after the loop: refresh() rebuilds m_clips and m_tracks, so nothing may
        // hold a reference into either across it, and a clip whose track index outlived its track must not index
        // m_tracks at all.
        qd_id target = 0;
        for (const auto& c : m_clips) {
            if (c.track >= m_tracks.size()) continue;
            const TrackView& t = m_tracks[c.track];
            const float ry = tracks.y + t.y;
            if (onTrack(t, m.y) && m.x >= timeToX(c.start) && m.x < timeToX(c.start + c.duration)) {
                target = c.id;
                break;
            }
        }
        if (target == 0) return;
        if (!m_selected.count(target)) { m_selected = {target}; refresh(); }
        clipMenu(target, m.x, m.y);
    };
    ch.wheel = rh.wheel;
    // Scrollbars (C-MeterScroll): vertical on the right, the zoom bar along the bottom.
    const float vx = b.right() - S::vScroll;
    // One bar for the picture tracks and one for the sound: the bar is the stretch of tracks on screen, the circle at
    // each end is a handle. Pulled away from each other they show more tracks, so the tracks get lower; pulled together
    // the tracks grow.
    for (const bool pictures : {true, false}) {
        const Rect& view = pictures ? m_videoLanes : m_audioLanes;
        if (view.h < 40) continue;
        const float most = pictures ? m_trackScrollMax : m_audioScrollMax, at = pictures ? most - m_videoScroll : m_audioScroll;
        const float grooveY = view.y + 14, grooveH = std::max(2.f, view.h - 28);
        const float knobH = std::max(14.f, grooveH * view.h / (view.h + most)), knobY = grooveY + (most > 0 ? (grooveH - knobH) * at / most : 0);
        const std::string id = pictures ? "tl:v" : "tl:a";
        m_c->fillRoundRect({vx + 5, grooveY, 4, grooveH}, 2, T(C::control));
        m_c->fillRoundRect({vx + 4, knobY, 6, knobH}, 3, T(hot(id + "scroll") ? C::textMuted : C::controlRaised));
        for (const bool top : {true, false}) {
            const float cy = top ? knobY - 1 : knobY + knobH + 1;
            m_c->fillRoundRect({vx + 3, cy - 4, 8, 8}, 4, T(C::panel));
            m_c->strokeRoundRect({vx + 3, cy - 4, 8, 8}, 4, 1.5f, T(C::textMuted));
        }
        auto& bar = hit({vx, grooveY - 6, S::vScroll, grooveH + 12}, id + "scroll", most > 0 ? Cursor::Hand : Cursor::Arrow);
        bar.down = [this, pictures, id, grooveH, knobH, knobY, most](const Mouse& m) {
            m_pressed = id + "scroll";
            const float perPx = most / std::max(1.f, grooveH - knobH);
            float last = m.y;
            if (m.y < knobY || m.y > knobY + knobH) scrollTracks(pictures, -(m.y - knobY - knobH / 2) * perPx);  // a press on the groove goes there
            startDrag([this, pictures, perPx, last](const Mouse& mm) mutable {
                scrollTracks(pictures, -(mm.y - last) * perPx);
                last = mm.y;
            }, nullptr, Cursor::Hand);
        };
        for (const bool top : {true, false}) {
            auto& end = hit({vx - 1, (top ? knobY - 1 : knobY + knobH + 1) - 7, 16, 14}, id + (top ? "top" : "end"), Cursor::SizeNS);
            end.down = [this, pictures, top](const Mouse& m) {
                const float y0 = m.y, h0 = pictures ? m_videoHeight : m_audioHeight;
                startDrag([this, pictures, top, y0, h0](const Mouse& mm) {
                    (pictures ? m_videoHeight : m_audioHeight) = std::clamp(h0 * std::pow(2.f, (top ? mm.y - y0 : y0 - mm.y) / 60.f), 0.6f, 6.f);
                }, nullptr, Cursor::SizeNS);
            };
            end.dbl = [this, pictures](const Mouse&) { (pictures ? m_videoHeight : m_audioHeight) = 1; };
        }
    }
    // The line between them moves; a double-click puts it back where the tracks want it.
    auto& mid = hit({b.x, m_videoLanes.bottom() - 1, S::trackHeaders(), S::trackLine + 2}, "tl:line", Cursor::SizeNS);
    mid.down = [this, tracks](const Mouse&) {
        startDrag([this, tracks](const Mouse& mm) { m_split = std::clamp((mm.y - tracks.y) / std::max(1.f, tracks.h), 0.05f, 0.95f); }, nullptr, Cursor::SizeNS);
    };
    mid.dbl = [this](const Mouse&) { m_split = -1; };
    const float hy = b.bottom() - S::hScroll;
    const float visible = float(m_tlArea.w / m_pxPerSec), total = float(std::max(m_duration + visible * 0.25, double(visible)));
    const Rect hbar{b.x + S::stripInset + 10, hy + 3, b.right() - S::vScroll - 10 - (b.x + S::stripInset + 10), 5};
    const float a = hbar.x + float(m_scrollSec / total) * hbar.w, w = std::max(16.f, visible / total * hbar.w);
    m_c->fillRoundRect({a, hbar.y, std::min(w, hbar.right() - a), 5}, 3, T(C::controlRaised));
    m_c->strokeRoundRect({a - 10, hy + 1, 8, 8}, 4, 1.5f, T(C::textMuted));
    m_c->strokeRoundRect({std::min(a + w, hbar.right()) + 2, hy + 1, 8, 8}, 4, 1.5f, T(C::textMuted));
    // The circles at the ends of the thumb are handles: the thumb is the stretch of time on screen, so pulling one end
    // zooms and the other end stays where it is.
    auto& sbh = hit({b.x, hy - 1, hbar.right() + 10 - b.x, S::hScroll + 2}, "tl:hscroll", Cursor::Hand);
    sbh.down = [this, hbar, total](const Mouse& m) {
        m_view.stop();
        const double grab = m_scrollSec - double(m.x - hbar.x) / hbar.w * total;
        startDrag([this, hbar, total, grab](const Mouse& mm) {
            m_scrollSec = std::max(0.0, double(mm.x - hbar.x) / hbar.w * total + grab);
        }, nullptr, Cursor::Hand);
    };
    for (const bool left : {true, false}) {
        auto& end = hit({left ? a - 13 : std::min(a + w, hbar.right()) - 1, hy - 1, 14, S::hScroll + 2}, left ? "tl:hleft" : "tl:hright", Cursor::SizeWE);
        end.down = [this, left, hbar, total, visible](const Mouse& m) {
            m_view.stop();
            const double from = m_scrollSec, to = m_scrollSec + double(visible);
            const float x0 = m.x;
            startDrag([this, left, hbar, total, from, to, x0](const Mouse& mm) {
                const double d = double(mm.x - x0) / std::max(1.f, hbar.w) * total, least = m_tlArea.w / 4000.0;
                const double s0 = left ? std::clamp(from + d, 0.0, to - least) : from, s1 = left ? to : std::max(from + least, to + d);
                m_pxPerSec = std::clamp(double(m_tlArea.w) / (s1 - s0), 0.5, 4000.0);
                m_scrollSec = s0;
            }, nullptr, Cursor::SizeWE);
        };
        end.dbl = [this](const Mouse&) { zoomToSequence(); };
    }
}

bool Editor::gapAt(qd_id track, double at, double& from, double& to) const {
    from = 0;
    to = -1;
    for (const ClipView& c : m_clips) {
        if (c.track >= m_tracks.size() || m_tracks[c.track].id != track) continue;
        const double end = c.start + c.duration;
        if (at >= c.start && at < end) return false;  // on a clip
        if (end <= at) from = std::max(from, end);
        else if (to < 0 || c.start < to) to = c.start;
    }
    return to > from;  // nothing after `at`: not a gap, just the end of the track
}

bool Editor::selectGap(qd_id track, double at) {
    double from = 0, to = 0;
    if (!gapAt(track, at, from, to)) {
        m_gap = {};
        return false;
    }
    m_selected.clear();
    m_gap = {track, at};
    m_host.invalidate();
    return true;
}

// The end of a Slip or Slide drag. `delta` is how far the pointer moved on the timeline, in seconds. Slip, as in
// Premiere: dragging right shows earlier source frames, so the clip's source In moves the other way.
bool Editor::toolDragClip(qd_id id, double delta) {
    const bool slide = m_tool == "slide";
    if (!slide && m_tool != "slip") return false;
    const int ok = slide ? qd_clip_slide(m_project, m_seq, id, delta) : qd_clip_slip(m_project, m_seq, id, -delta);
    if (ok != 1) {
        m_host.ask(slide ? "Slide" : "Slip", qd_last_error(), 1);
        refresh();
        return false;
    }
    edited();
    return true;
}

void Editor::clipMenu(qd_id, float x, float y) {
    const Menu* m = m_menus.contextMenu("CLIP IN TIMELINE");
    if (!m) return;
    auto items = m->items;
    bind(items);
    command(menu(items, x, y));
}

void Editor::trackMenu(std::size_t track, float x, float y) {
    const Menu* m = m_menus.contextMenu("TRACK HEADER");
    if (!m) return;
    auto items = m->items;
    for (auto& it : items) it.command = "track:" + it.label;
    bind(items);
    for (auto& it : items)
        for (const char* can : {"Add Track", "Add Tracks…", "Delete Track", "Delete Tracks…"})
            if (it.label == can) {
                it.enabled = m_project != nullptr && !m_exporting;
                it.reason.clear();
            }
    for (auto& it : items)
        for (auto& sub : it.items)
            if (sub.label == "Minimize All Tracks" || sub.label == "Expand All Tracks") {
                sub.command = sub.label;
                sub.enabled = it.enabled = true;
                sub.reason.clear();
                it.reason.clear();
            }
    const std::string c = menu(items, x, y);
    if (c.empty() || track >= m_tracks.size()) return;
    if (c == "track:Add Track") {
        qd_track_add(m_project, m_seq, m_tracks[track].video ? QD_TRACK_VIDEO : QD_TRACK_AUDIO);
        edited();
    } else if (c == "track:Delete Track") {
        deleteTracks({m_tracks[track].id});
    } else if (c == "Minimize All Tracks" || c == "Expand All Tracks") {
        runShortcut(c);
    } else {
        command(c.substr(6));
    }
}

// ---------------------------------------------------------------- Properties (Main): the selected clip
void Editor::paintProperties(const Rect& b) {
    // A text layer's properties are its text (board Captions: the Properties tab shows the caption's style).
    if (m_clipInfo.isObject() && m_clipInfo.at("generator").isArray())
        for (const auto& n : m_clipInfo.at("generator").asArray())
            if (n.at("type").asString() == "fx.generate.text") {
                paintEssentialGraphics(b);
                return;
            }
    if (m_clipInfo.isNull() || !m_clipInfo.isObject()) {
        if (!m_project || !m_c) return;
        // The sentence gets the room its own font needs: at the narrowest window it is two lines, and it wraps rather
        // than ending in an ellipsis. It used to be one ellipsised line, which reached the owner as "Select a clip in
        // the Timeline to see its prop...".
        const EmptyState es = propertiesEmptyStyle();
        TextStyle st;
        st.family = Fonts::ui();  // a setting since #220, not a constant
        st.size = es.size;
        st.color = T(C::textOff);
        st.weight = Weight::Regular;
        st.wrap = es.wrap;          // the panel's own width decides how many lines
        st.lineHeight = es.lineHeight;
        st.ellipsis = es.ellipsis;  // and no line ends in "..."
        const float h = es.lineHeight * 2 + 2;  // room for the two lines the narrowest panel needs
        (void)m_c->text("Select a clip in the Timeline to see its properties",
                        {b.x + 10, b.y + b.h / 2 - h / 2, b.w - 20, h}, st);
        return;
    }
    // A copy, not a reference. Everything below may call setMotion(), which replaces m_clipInfo with a fresh read;
    // a reference into the old tree then pointed at freed memory and the rest of the paint - or the drag still
    // running from this paint - read it. That is the 0xC0000005 in Json::at under mouseMove.
    const Json ci = m_clipInfo;
    const Json& mo = ci.at("motion");
    const qd_id clip = std::strtoull(ci.at("id").asString().c_str(), nullptr, 10);
    bool isVideo = true;
    for (const auto& c : m_clips)
        if (c.id == clip) isVideo = m_tracks[c.track].video;
    // Header: the clip's label colour with its kind, name, track and length.
    m_c->fillRoundRect({b.x + 10, b.y + 10, 26, 26}, 4, T(isVideo ? kLabels[0].clip : kLabels[2].clip));
    icon(isVideo ? "film" : "wave-audio", {b.x + 16, b.y + 16, 14, 14}, C::white);
    text(ci.at("name").asString(), {b.x + 44, b.y + 8, b.w - 54, 14}, 12, C::textStrong, 600);
    std::string trackName;
    for (const auto& c : m_clips)
        if (c.id == clip) trackName = m_tracks[c.track].label;
    char info[96];
    std::snprintf(info, sizeof info, "%s · %d × %d · %.3g fps · %.1f s", trackName.c_str(), m_seqW, m_seqH, m_fps, ci.at("duration").asNumber());
    text(info, {b.x + 44, b.y + 24, b.w - 54, 13}, 11, C::textFaint);
    m_c->fillRect({b.x, b.y + 47, b.w, 1}, T(C::barBorder));
    float y = b.y + 47;
    auto section = [&](const char* title, bool open) {
        icon(open ? "chevron-down" : "chevron-right", {b.x + 10, y + 13, 11, 11}, C::textMuted);
        text(title, {b.x + 27, y + 11, b.w - 60, 14}, 12, C::textStrong, 600);
        if (open) iconButton(std::string("prop:reset:") + title, "undo", {b.right() - 26, y + 8, 20, 20}, 12, C::textMuted, nullptr);
    };
    auto endSection = [&](float h) {
        y += h;
        m_c->fillRect({b.x, y - 1, b.w, 1}, T(C::barBorder));
    };
    const double local = m_position - ci.at("start").asNumber();
    const bool animatedAny = mo.at("animated").size() > 0;
    (void)animatedAny;
    // Owned by value: a slider's drag lambda captures this by copy and outlives the paint, so it must not hold a
    // reference into ci, which lives only for this frame.
    const std::vector<std::string> animNames = [&mo] {
        std::vector<std::string> n;
        for (const auto& a : mo.at("animated").asArray()) n.push_back(a.asString());
        return n;
    }();
    auto isAnimated = [animNames](const char* prop) {
        for (const auto& a : animNames)
            if (a == prop) return true;
        return false;
    };
    // A property row: label, slider (62 px track, 12 px knob), value (amber, right), keyframe toggle.
    auto slider = [&](float ry, const char* label, const char* prop, double value, double lo, double hi, const std::string& shown,
                      std::function<void(double)> set) {
        text(label, {b.x + 10, ry, S::propControlX - 14, 14}, 12, C::textMuted);
        // The value is read, the track is only pulled: in a narrow panel the track gives up its length first.
        const float shownW = std::ceil(measure(shown, 11, 400, true)) + 2, all = b.right() - S::propValueRight - b.x - S::propControlX;
        const Rect tr{b.x + S::propControlX, ry + 6, std::clamp(all - 12 - shownW, 30.f, 62.f), 2};
        const float k = float(std::clamp((value - lo) / (hi - lo), 0.0, 1.0));
        m_c->fillRoundRect(tr, 1, T(C::sliderTrack));
        m_c->fillRect({tr.x, tr.y, tr.w * k, 2}, T(C::text));
        m_c->fillRoundRect({tr.x + tr.w * k - 6, ry + 1, 12, 12}, 6, T(C::knobFill));
        m_c->strokeRoundRect({tr.x + tr.w * k - 6, ry + 1, 12, 12}, 6, 2, T(C::text));
        text(shown, {b.right() - S::propValueRight - std::max(shownW, all - tr.w - 8), ry, std::max(shownW, all - tr.w - 8), 13}, 11, C::accent, 400, 2, true);
        const bool anim = prop && isAnimated(prop);
        icon("key-f", {b.right() - 24, ry + 2, 11, 11}, anim ? C::accent : C::textMuted);
        auto drag = [this, tr, lo, hi, set](const Mouse& m) {
            set(lo + std::clamp(double(m.x - tr.x) / tr.w, 0.0, 1.0) * (hi - lo));
        };
        auto& h = hit({tr.x - 8, ry - 4, b.right() - S::propValueRight - tr.x + 8, 22}, std::string("prop:") + label, Cursor::SizeWE);
        h.down = [this, drag, value, lo, hi, set, tr](const Mouse& m) {
            if (m.x <= tr.right() + 4) drag(m);
            const float x0 = m.x;
            const double v0 = value;
            startDrag([this, drag, x0, v0, lo, hi, set, tr](const Mouse& mm) {
                if (x0 <= tr.right() + 4) drag(mm);
                else set(std::clamp(v0 + (mm.x - x0) * (hi - lo) / 400.0, lo, hi));  // scrubbing the value
            },
            [this](const Mouse&) { edited(); }, Cursor::SizeWE);
        };
    };
    auto setMotion = [this, clip, local](const char* prop, double x, double yv, bool animated) {
        qd_clip_set_motion(m_project, m_seq, clip, prop, x, yv, animated ? local : -1, 0);
        m_dirty = true;
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" +
                              std::to_string(clip) + "\",\"time\":" + std::to_string(m_position) + "}}";
        m_clipInfo = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read")).value().at("result");
        if (m_pb) qd_playback_seek(m_pb, m_position);
    };
    if (isVideo) {
        // Transform (151 px): Position, Scale, Rotation, Anchor.
        section("Transform", true);
        const auto& pos = mo.at("position").asArray();
        const double px = pos[0].asNumber() + m_seqW / 2.0, py = pos[1].asNumber() + m_seqH / 2.0;
        char v[64];
        std::snprintf(v, sizeof v, "%.0f, %.0f", px, py);
        slider(y + 39, "Position", "position", px, 0, m_seqW, v, [=, this](double nx) {
            setMotion("position", nx - m_seqW / 2.0, py - m_seqH / 2.0, isAnimated("position"));
        });
        const double sc = mo.at("scale").asArray()[0].asNumber() * 100;
        std::snprintf(v, sizeof v, "%.1f", sc);
        slider(y + 67, "Scale", "scale", sc, 0, 400, v, [=, this](double s) { setMotion("scale", s / 100, s / 100, isAnimated("scale")); });
        const double rot = mo.at("rotation").asNumber();
        std::snprintf(v, sizeof v, "%.1f°", rot);
        slider(y + 95, "Rotation", "rotation", rot, -360, 360, v, [=, this](double r) { setMotion("rotation", r, 0, isAnimated("rotation")); });
        text("Anchor", {b.x + 10, y + 123, 90, 14}, 12, C::textMuted);
        const Rect af{b.x + S::propControlX, y + 118, std::min(176.f, b.w - S::propControlX - 10), 24};
        m_c->fillRoundRect(af, 4, T(C::field));
        m_c->strokeRoundRect(af, 4, 1, T(C::fieldRing));
        const auto& an = mo.at("anchor").asArray();
        std::snprintf(v, sizeof v, "%.0f", an[0].asNumber() + m_seqW / 2.0);
        text(v, {af.x + 8, af.y + 5, 30, 14}, 12, C::accent, 400, 0, true);
        std::snprintf(v, sizeof v, "%.0f", an[1].asNumber() + m_seqH / 2.0);
        text(v, {af.x + 41, af.y + 5, 34, 14}, 12, C::accent, 400, 0, true);
        endSection(151);
        // Opacity (95 px): Opacity, Blend mode.
        section("Opacity", true);
        const double op = mo.at("opacity").asNumber() * 100;
        std::snprintf(v, sizeof v, "%.1f %%", op);
        slider(y + 39, "Opacity", "opacity", op, 0, 100, v, [=, this](double o) { setMotion("opacity", o / 100, 0, isAnimated("opacity")); });
        text("Blend mode", {b.x + 10, y + 67, 100, 14}, 12, C::textMuted);
        const Rect bf{b.x + S::propControlX, y + 62, std::min(176.f, b.w - S::propControlX - 10), 24};
        const std::string blend = mo.at("blend").asString();
        std::string shown = "Normal";
        for (const auto& [k, n] : blendModes())
            if (blend == k) shown = n;
        m_c->fillRoundRect(bf, 4, T(C::field));
        m_c->strokeRoundRect(bf, 4, 1, T(hot("prop:blend") ? C::pillRing : C::fieldRing));
        text(shown, {bf.x + 8, bf.y + 5, bf.w - 30, 14}, 12, C::text);
        icon("chevron-down", {bf.right() - 18, bf.y + 7, 10, 10}, C::textMuted);
        hit(bf, "prop:blend").down = [this, bf, blend, clip](const Mouse&) {
            std::vector<MenuItem> items;
            for (const auto& [k, n] : blendModes()) {
                MenuItem it;
                it.label = n;
                it.command = k;
                it.checked = blend == k;
                items.push_back(it);
            }
            const std::string c = menu(items, bf.x, bf.bottom() + 2);
            if (!c.empty() && qd_clip_set_blend(m_project, m_seq, clip, c.c_str()) == 1) edited();
        };
        endSection(95);
        // Masking (71 px): the board's three ways to make a mask.
        section("Masking", true);
        float mx = b.x + 10;
        struct Pill { const char* label; const char* icon; bool primary; };
        for (const Pill& p : {Pill{"Select object", "obj-mask", true}, Pill{"Ellipse", "ellipse", false}, Pill{"Pen", "pen", false}}) {
            const float pw = measure(p.label, 12, p.primary ? 600 : 400) + 40;
            if (mx + pw > b.right() - 6) break;
            const Rect pr{mx, y + 36, pw, 24};
            m_c->fillRoundRect(pr, 12, T(p.primary ? C::accent : C::control));
            icon(p.icon, {pr.x + 10, pr.y + 5, 14, 14}, p.primary ? C::onAccent : C::textStrong);
            text(p.label, {pr.x + 30, pr.y + 5, pw - 34, 14}, 12, p.primary ? C::onAccent : C::textStrong, p.primary ? 600 : 400);
            mx += pw + 6;
        }
        endSection(71);
    }
    // Audio (117 px): Volume and the link to the audio panels.
    section("Audio", true);
    {
        const double db = ci.at("volumeDb").asNumber();
        char v[32];
        std::snprintf(v, sizeof v, "%.1f dB", db);
        slider(y + 39, "Volume", "volume", db, -40, 15, v, [=, this](double d) {
            qd_clip_set_volume(m_project, m_seq, clip, d, isAnimated("volume") ? local : -1);
            m_dirty = true;
            const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" +
                                  std::to_string(clip) + "\",\"time\":" + std::to_string(m_position) + "}}";
            m_clipInfo = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read")).value().at("result");
        });
        text("Open more audio controls", {b.x + 10, y + 95, b.w - 20, 14}, 12, C::accent);
        hit({b.x + 10, y + 92, measure("Open more audio controls", 12), 20}, "prop:audio-more").down = [this](const Mouse&) {
            workspaceCall("workspace.open", "\"panel\":\"essential_sound\",\"near\":\"properties\"");
            saveWorkspace();
        };
    }
    endSection(117);
    section("Crop", false);
    endSection(39);
    section("Time Remapping", false);
    endSection(39);
}

const std::vector<std::pair<std::string, std::string>>& Editor::blendModes() {
    static const std::vector<std::pair<std::string, std::string>> modes{
        {"normal", "Normal"}, {"darken", "Darken"}, {"multiply", "Multiply"}, {"lighten", "Lighten"}, {"screen", "Screen"},
        {"add", "Linear Dodge (Add)"}, {"overlay", "Overlay"}, {"softlight", "Soft Light"}, {"hardlight", "Hard Light"},
        {"difference", "Difference"}};
    return modes;
}

// ---------------------------------------------------------------- Tools: one column, each in the strip's middle
void Editor::paintTools(const Rect& b) {
    struct Tool { const char* id; const char* icon; bool more; };
    const Tool tools[] = {{"select", "select", false}, {"track", "track-fwd", true}, {"ripple", "ripple", true}, {"blade", "blade", false},
                          {"slip", "slip", true},     {"pen", "pen", true},          {"hand", "hand", true},     {"type", "type", true}};
    float y = b.y + S::stripTop;
    for (const auto& t : tools) {
        const Rect r{std::round(b.x + (b.w - S::control) / 2), y, S::control, S::control};
        // Slip and Slide share one button, as in Premiere.
        // Tools that belong together share a button: it shows the one chosen last, and holding or right-clicking it
        // offers the others.
        static const std::map<std::string, std::vector<std::pair<std::string, std::string>>, std::less<>> kFamily{
            {"track", {{"track", "Track Select Forward Tool"}, {"track-back", "Track Select Backward Tool"}}},
            {"ripple", {{"ripple", "Ripple Edit Tool"}, {"roll", "Rolling Edit Tool"}, {"stretch", "Rate Stretch Tool"}}},
            {"slip", {{"slip", "Slip Tool"}, {"slide", "Slide Tool"}}},
            {"hand", {{"hand", "Hand Tool"}, {"zoom", "Zoom Tool"}}}};
        const auto family = kFamily.find(t.id);
        bool on = m_tool == t.id;
        if (family != kFamily.end())
            for (const auto& [tid, label] : family->second) on = on || m_tool == tid;
        const std::string id = std::string("tool:") + t.id;
        if (on) m_c->fillRoundRect(r, 4, T(C::accent));
        else if (hot(id)) m_c->fillRoundRect(r, 4, T(C::hoverFill));
        static const std::map<std::string, const char*, std::less<>> kOther{{"track-back", "track-back"}, {"roll", "roll"}, {"stretch", "rate"}, {"zoom", "search"}};
        const auto other = on ? kOther.find(m_tool) : kOther.end();
        icon(other != kOther.end() ? other->second : t.icon, {r.x + (r.w - S::toolIcon) / 2, r.y + (r.h - S::toolIcon) / 2, S::toolIcon, S::toolIcon}, on ? C::onAccent : C::text);
        if (t.more) m_c->fillPolygon({{r.right(), r.bottom() - 4}, {r.right(), r.bottom()}, {r.right() - 4, r.bottom()}}, T(on ? C::onAccent : C::text));
        auto& th = hit(r, id);
        th.down = [this, tid = std::string(t.id), on](const Mouse&) { if (!on) m_tool = tid; };
        if (family != kFamily.end())
            th.right = [this, r, tools = family->second](const Mouse&) {
                std::vector<MenuItem> items;
                for (const auto& [tid, label] : tools) {
                    MenuItem it;
                    it.label = label;
                    it.command = tid;
                    it.shortcut = shortcutOf(label);
                    it.checked = m_tool == tid;
                    items.push_back(it);
                }
                if (const std::string pick = menu(items, r.right() + 4, r.y); !pick.empty()) m_tool = pick;
            };
        static const std::map<std::string, std::pair<const char*, const char*>> names = {
            {"select", {"Selection Tool", ""}},
            {"track", {"Track Select Forward Tool", "Selects a clip and everything after it on the track."}},
            {"ripple", {"Ripple Edit Tool", "Trims a clip and moves everything after it to close or open the gap."}},
            {"blade", {"Razor Tool", "Cuts a clip in two where you click."}},
            {"slip", {"Slip Tool", "Changes which part of the source a clip shows, keeping its place and length."}},
            {"pen", {"Pen Tool", "Adds and moves keyframes on a clip's lines."}},
            {"hand", {"Hand Tool", "Drags the timeline's view."}},
            {"type", {"Type Tool", "Adds text in the Program monitor."}}};
        if (auto n = names.find(t.id); n != names.end()) {
            th.tip = n->second.first;
            th.tipKeys = shortcutOf(n->second.first);
            th.tipBody = n->second.second;
        }
        y += S::control + S::controlGap;
        if (y + S::control > b.bottom()) break;
    }
}

// ---------------------------------------------------------------- Audio Meters (Main): 0 to -60 dB, held peaks
void Editor::paintMeters(const Rect& b) {
    const float top = b.y + 8, bottom = b.bottom() - 24, h = bottom - top;
    auto yOf = [&](double db) { return top + float(std::clamp(-db / 60.0, 0.0, 1.0)) * h; };
    for (int db = 0; db >= -54; db -= 6) {
        const std::string s = std::to_string(db);
        text(s, {b.x + 1, yOf(db) - 5, 20, 10}, 8.5f, C::textFaint, 400, 2, true);
    }
    text("dB", {b.x + 1, bottom + 2, 20, 10}, 8.5f, C::textFaint, 400, 2, true);
    for (int ch = 0; ch < 2; ++ch) {
        const float x = b.x + 24 + float(ch) * 9;
        m_c->fillRect({x, top, 6, h}, T(C::meterBack));
        const float v = m_peaks[std::size_t(ch)];
        if (v > 1e-5f) {
            const double db = 20 * std::log10(v);
            const float y = yOf(db);
            // green to -18 dB, yellow to -6 dB, red above (Premiere's meter colours)
            const float yy = yOf(-18), yr = yOf(-6);
            if (y < bottom) m_c->fillRect({x, std::max(y, yy), 6, bottom - std::max(y, yy)}, T(C::meterGreen));
            if (y < yy) m_c->fillRect({x, std::max(y, yr), 6, yy - std::max(y, yr)}, T(C::meterYellow));
            if (y < yr) m_c->fillRect({x, y, 6, yr - y}, T(C::meterRed));
        }
        if (m_peakHold[std::size_t(ch)] > 1e-5f) m_c->fillRect({x, yOf(20 * std::log10(m_peakHold[std::size_t(ch)])) - 1, 6, 2}, T(C::peak));
        const Rect sb{x - 1, bottom + 4, 8, 12};
        text("S", sb, 8.5f, C::textFaint, 600, 1);
    }
}

// ---------------------------------------------------------------- Effects: the engine's effects by category
}  // namespace fd
