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
#include <string_view>
#include <unordered_map>

#include "../../shared/ClipLook.h"
#include "Editor.h"
#include "TimeCode.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::string timecode(double seconds, double fps) { return timeCode(seconds, fps); }

// A time of the sequence as the monitor and the ruler write it: frames, or samples of the sound (Show Audio Time Units).
std::string Editor::shownTime(double seconds, double fps) const {
    if (fps <= 0) fps = m_fps;
    char buf[64];
    if (!shows("Show Audio Time Units", false)) {
        const TimeShown how = timeShown();
        if (how == TimeShown::Timecode) return timecode(seconds, fps);
        const long long frame = (long long)std::floor(std::max(0.0, seconds) * fps + 1e-6), foot = how == TimeShown::Feet16 ? 40 : 16;
        if (how == TimeShown::Frames) return std::to_string(frame);
        std::snprintf(buf, sizeof buf, "%lld+%02lld", frame / foot, frame % foot);
        return buf;
    }
    if (prefString("Project", "Audio display", "Audio samples") == "Milliseconds") {
        const long long ms = std::llround(std::max(0.0, seconds) * 1000);
        std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld.%03lld", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000);
        return buf;
    }
    const long long rate = std::max(1, m_seqRate), all = std::llround(std::max(0.0, seconds) * double(rate)), whole = all / rate;
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld:%05lld", whole / 3600, whole / 60 % 60, whole % 60, all % rate);
    return buf;
}

namespace {
bool inside(const Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); }

std::string minsec(double seconds) {
    const long long s = (long long)std::lround(std::max(0.0, seconds));
    char buf[48];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld", s / 60, s % 60);
    return buf;
}
// The colour taken towards black (by < 0) or white (by > 0).
Color shade(Color c, float by) {
    const auto to = [by](std::uint8_t v) { return std::uint32_t(std::lround(by < 0 ? v * (1 + by) : v + (255 - v) * by)); };
    return Color{(to(c.r()) << 24) | (to(c.g()) << 16) | (to(c.b()) << 8) | c.a()};
}
}  // namespace

// A clip's own colour; without one, its track's; then its file's in the project; then the colour of its kind.
Color Editor::clipLabel(const ClipView& c) const {
    const auto of = [](int label) { return kLabels[std::size_t(std::clamp(label, 1, int(std::size(kLabels))) - 1)].clip; };
    const bool known = c.track < m_tracks.size();
    if (c.label) return of(c.label);
    if (known && m_tracks[c.track].colour && shows("Clips Take the Track's Colour")) return of(m_tracks[c.track].colour);
    if (c.kind == "generator") return of(labelOf("Graphic"));
    if (c.kind == "nested") return sequenceColour();
    // The picture and the sound of one file are one thing in the project, so they have one colour (Premiere).
    if (!c.media.empty())
        for (const auto& m : m_media)
            if (m.path == c.media) return of(labelOf(m));
    return of(labelOf(known && !m_tracks[c.track].video ? "Audio" : "Video"));
}

Color Editor::sequenceColour() const { return kLabels[std::size_t(labelOf("Sequence") - 1)].clip; }

// A colour chosen in Preferences > Labels: 1 to 16, or 0 for none.
int Editor::labelPref(const std::string& what) const {
    const std::string key = prefKey("Labels", what);
    return m_prefs.contains(key) && m_prefs.at(key).isNumber() ? std::clamp(int(m_prefs.at(key).asNumber()), 0, int(std::size(kLabels))) : 0;
}

// A new track, in the colour Preferences > Labels gives new tracks. Adding and colouring are one step to undo.
qd_id Editor::addTrack(qd_id sequence, bool video, const char* sound) {
    const int colour = labelPref(video ? "New video tracks" : "New audio tracks");
    if (colour) qd_history_group(m_project, 1, nullptr);
    const qd_id track = video ? qd_track_add(m_project, sequence, QD_TRACK_VIDEO) : qd_track_add_sound(m_project, sequence, sound);
    if (track && colour) qd_track_set_label(m_project, sequence, track, colour);
    if (colour) qd_history_group(m_project, 0, nullptr);
    return track;
}

std::vector<MenuItem> Editor::labelItems(const std::string& command, int now, const char* none) const {
    std::vector<MenuItem> items;
    for (std::size_t i = 0; i < std::size(kLabels); ++i) {
        MenuItem it;
        it.label = kLabels[i].name;
        it.command = command + std::to_string(i + 1);
        it.checked = now == int(i) + 1;
        it.swatch = kLabels[i].clip;
        items.push_back(it);
    }
    MenuItem line, own;
    line.separator = true;
    own.label = none;
    own.command = command + "0";
    own.checked = now == 0;
    items.push_back(line);
    items.push_back(own);
    return items;
}

void Editor::paintPanel(const std::string& id, const Rect& body) {
    if (!m_measure) return paintPanelBody(id, body);
    const auto began = std::chrono::steady_clock::now();
    paintPanelBody(id, body);
    auto& [n, ms] = m_paintCost[id];
    ++n;
    ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
}

void Editor::paintPanelBody(const std::string& id, const Rect& bIn) {
    // Board RTL-Rules: "Time: timeline, ruler, playhead, clips, keyframes, scrub bars, transport buttons, monitor
    // footer, timecodes" stay left to right. The panel itself still takes its mirrored place in the workspace; what it
    // draws inside keeps its own direction, so the ruler starts at the panel's left edge and the playhead still runs
    // left to right. Mirroring is switched off around the panel and its box is mirrored by hand, which is the same
    // thing QML does with LayoutMirroring.enabled: false on the part that holds the time.
    const bool keepsDirection = id == "timeline" || id == "program" || id == "source" || id == "reference_monitor" ||
                                id == "timecode" || id == "audio_meters";  // left is left in every language
    Rect b = bIn;
    if (m_rtl && keepsDirection) {
        b.x = m_w - bIn.x - bIn.w;
        if (m_c) m_c->setMirror(false);
        m_mirrored = false;
    }
    if (id == "program" || id == "source") paintMonitor(id == "program", b);
    else if (id == "project") {
        swapBin(m_inBin);  // the panel's own place, while something is being done in a bin's
        paintProject(b);
        swapBin(m_inBin);
    } else if (binPanel(id)) paintBinPanel(id, b);
    else if (id == "timeline") paintTimeline(b);
    else if (id == "properties") paintProperties(b);
    else if (id == "effect_controls") paintEffectControls(b);
    else if (id == "tools") paintTools(b);
    else if (id == "audio_meters") paintMeters(b);
    else if (id == "effects") paintEffects(b);
    else if (id == "markers") paintMarkers(b);
    else if (id == "lumetri_color") paintLumetri(b);
    else if (id == "color_controls") paintColorControls(b);
    else if (id == "clip_grid") paintClipGrid(b);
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
    else if (id == "search") paintSearch(b);
    else if (id == "export_queue") paintExportQueue(b);
    else if (id == "events") paintEvents(b);
    else if (id == "sequence_index") paintSequenceIndex(b);
    else if (id == "audio_clip_effect_editor" || id == "audio_track_effect_editor") paintSoundRack(b, id == "audio_track_effect_editor");
    else if (id == "info") paintInfo(b);
    else if (id == "metadata") paintMetadata(b);
    else if (id == "media_browser") paintMediaBrowser(b);
    else paintEmpty(b, panelTitle(id));
    if (m_rtl && keepsDirection && m_c) {
        m_c->setMirror(true);
        m_mirrored = true;
    }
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

// The newest picture of a monitor's playback: where it lies on the graphics card, else copied when there is a new one.
void Editor::takePicture(bool program) {
    qd_playback* pb = program ? m_pb : m_src.pb;
    if (!pb) return;
    std::vector<std::uint8_t>& frame = program ? m_frame : m_src.frame;
    int &fw = program ? m_frameW : m_src.w, &fh = program ? m_frameH : m_src.h;
    long long& fi = program ? m_frameIndex : m_src.index;
    unsigned long long& picture = program ? m_framePicture : m_src.picture;
    CardPicture& card = cardOf(program);
    const bool fromCard = m_c && m_c->drawsFromCard() && !m_cardRefused;
    qd_playback_keep_on_card(pb, fromCard ? 1 : 0);
    int w = 0, h = 0;
    const unsigned long long now = qd_playback_picture(pb);
    if ((now == picture && (!frame.empty() || (fromCard && card.handle))) || now == 0) return;
    const long long was = fi;
    if (CardPicture next; fromCard && qd_playback_card_picture(pb, &next.handle, &next.serial, &w, &h) == 1) {
        card = next;
        frame.clear();  // the last one's; pictureBytes fetches this one's for whoever reads them
        fi = qd_playback_frame(pb, nullptr, 0, nullptr, nullptr);
    } else {
        if (qd_playback_frame(pb, nullptr, 0, &w, &h) < 0 || w <= 0 || h <= 0) return;
        card = {};
        if (w != fw || h != fh || frame.empty()) frame.assign(std::size_t(w) * std::size_t(h) * 4, 0);
        fi = qd_playback_frame(pb, frame.data(), w * 4, &w, &h);
    }
    picture = now;
    fw = w;
    fh = h;
    if (program && fi != was) ++m_pictureStamp;
}

bool Editor::hasPicture(bool program) const {
    return (program ? m_pb : m_src.pb) && (program ? m_frameIndex : m_src.index) >= 0 &&
           ((program ? m_onCard : m_src.onCard).handle || !(program ? m_frame : m_src.frame).empty());
}

const std::vector<std::uint8_t>& Editor::pictureBytes(bool program) {
    std::vector<std::uint8_t>& frame = program ? m_frame : m_src.frame;
    qd_playback* pb = program ? m_pb : m_src.pb;
    int &fw = program ? m_frameW : m_src.w, &fh = program ? m_frameH : m_src.h;
    int w = 0, h = 0;
    if (frame.empty() && pb && qd_playback_frame(pb, nullptr, 0, &w, &h) >= 0 && w > 0 && h > 0) {
        frame.assign(std::size_t(w) * std::size_t(h) * 4, 0);
        if (qd_playback_frame(pb, frame.data(), w * 4, &w, &h) < 0) frame.clear();
        else fw = w, fh = h;
    }
    return frame;
}

bool Editor::drawPicture(bool program, const Rect& r) {
    if (!hasPicture(program)) return false;
    if (CardPicture& card = cardOf(program); card.handle) {
        if (m_c->drawsFromCard() && m_c->drawCard(card.handle, card.serial, r)) return true;
        if (m_c->drawsFromCard()) {  // a window that says it can and then does not: two cards, or a driver that refuses
            m_cardRefused = true;
            logEvent("Pictures go through memory", "The window could not open the graphics card's picture");
        }
        card = {};
    }
    const std::vector<std::uint8_t>& px = pictureBytes(program);
    if (px.empty()) return false;
    const int w = program ? m_frameW : m_src.w, h = program ? m_frameH : m_src.h;
    m_c->drawImage(px.data(), w, h, w * 4, r, program ? "program" : "source", program ? m_framePicture : m_src.picture);
    return true;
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
    if (!program) m_srcDropArea = b;
    const std::string side = program ? "pgm" : "src";
    // The picture lies on the panel's own surface with a wide margin, so two monitors side by side are two panels
    // whatever is on them. A short panel gives up the zoom bar and then the ruler before the picture gets small.
    std::vector<std::string>& barButtons = monitorBar(program);
    const float perButton = S::control + S::controlGap, sides = 2 * (S::monitorSide + 2 * S::control);
    const bool editingBar = m_btnEdit.open && m_btnEdit.program == program;
    const int fitRow = std::max(1, int((b.w - sides + S::controlGap) / perButton)), count = int(barButtons.size());
    const bool zoomRow = b.h >= 250 && option("Show Scroll Bars"), rulerRow = b.h >= 190, buttonsRow = editingBar || option("Show Transport Controls");
    const int lines = editingBar || count <= fitRow || b.h < 300 ? 1 : 2;
    const float footer = 34 + (rulerRow ? 25 : 19) + (zoomRow ? 21 : 0) + (buttonsRow ? 38 + (lines == 2 ? 25.f : 0.f) : 8.f);
    const Rect pic{b.x + S::monitorSide, b.y + 8, b.w - 2 * S::monitorSide, std::max(40.f, b.h - footer - 8)};
    // The picture: the engine's frame at the sequence's (or clip's) aspect, 6 px from the edges.
    qd_playback* pb = program ? m_pb : m_src.pb;
    const Rect inner = program && m_seq ? insideRulers(pic) : pic;
    const LookAt look = program ? LookProgram : LookSource;
    Rect whole{0, 0, 0, 0};  // the whole picture, where it stands: larger than the monitor when it is looked at from near
    if (pb) {
        // Tell the playback engine the exact display pixel size BEFORE taking the first frame so frame 0 renders sharp.
        whole = lookRect(look, inner, program ? m_seqW : m_src.wide, program ? m_seqH : m_src.high);
        const float dots = m_c->scale().factor();
        if (program && m_outputW > 0 && outputs().empty()) m_outputW = m_outputH = 0;
        // as large as the largest place it is seen in: the monitor here, or a whole screen it is sent to
        qd_playback_set_shown_size(pb, std::max(program ? m_outputW : 0, int(std::ceil(whole.w * dots))), std::max(program ? m_outputH : 0, int(std::ceil(whole.h * dots))));
    }
    takePicture(program);
    const auto meet = [](const Rect& a, const Rect& b) {
        const float x = std::max(a.x, b.x), y = std::max(a.y, b.y);
        return Rect{x, y, std::max(0.f, std::min(a.right(), b.right()) - x), std::max(0.f, std::min(a.bottom(), b.bottom()) - y)};
    };
    const bool comparing = program && m_compare.on && m_seq != 0 && hasPicture(true);
    if (comparing) whole = {0, 0, 0, 0};
    bool overPicture = false;  // the masks of a grade and the scope of its control lie on it, above the picture's own hits
    if (comparing) {
        m_picture = m_pictureSeen = {0, 0, 0, 0};  // nothing on it is taken hold of
    } else if (hasPicture(program)) {
        // black under the frame's own aspect (what Premiere shows for an empty or letterboxed sequence)
        m_c->pushClip(inner);
        m_c->fillRect(whole, T(C::black));
        if (program && m_channel) {
            const auto& px = channelPicture();
            m_c->drawImage(px.data(), m_frameW, m_frameH, m_frameW * 4, whole, "channel", m_framePicture * 6 + unsigned(m_channel));
        } else drawPicture(program, whole);
        m_c->popClip();
        if (program) {
            m_picture = whole;
            m_pictureSeen = meet(whole, inner);
            if (!m_pick.empty()) {
                m_c->strokeRoundRect(m_pictureSeen, 0, 2, T(C::accent));
                hit(m_pictureSeen, "pgm:pick", Cursor::Hand).down = [this](const Mouse& m) { colourPicked(m.x, m.y); };
            } else overPicture = true;
        }
    } else if (program && m_seq == 0) {
        // Board States: the Program monitor with no sequence open.
        text("No sequence open", {pic.x, pic.y + pic.h / 2 - 18, pic.w, 18}, 13, C::textStrong, 600, 1);
        text("Open a sequence from the Project panel to see it here.", {pic.x, pic.y + pic.h / 2 + 4, pic.w, 16}, 12, C::textMuted, 400, 1);
    } else if (program && m_project) {
        m_picture = whole = lookRect(look, inner, m_seqW, m_seqH);
        m_pictureSeen = meet(whole, inner);
        m_c->fillRect(m_pictureSeen, T(C::black));
    } else if (!program && m_src.offline) {
        // Board States: Media Offline in the Source monitor - the file's name, where it was, and Link Media…
        text("Media Offline", {pic.x, pic.y + pic.h / 2 - 42, pic.w, 28}, 20, C::renderRed, 700, 1);
        ownText(m_src.name, {pic.x, pic.y + pic.h / 2 - 8, pic.w, 16}, 12, C::text, 400, 1);
        text(m_src.path, {pic.x + 8, pic.y + pic.h / 2 + 12, pic.w - 16, 14}, 11, C::textMuted, 400, 1);
        const float lw = measure("Link Media…", 12, 600) + 32;
        const Rect link{std::round(pic.x + (pic.w - lw) / 2), pic.y + pic.h / 2 + 40, lw, 24};
        m_c->fillRoundRect(link, 12, T(lit("src:link", rgb(0xF5B366), C::accent)));
        text("Link Media…", {link.x, link.y + 4, link.w, 15}, 12, C::onAccent, 600, 1);
        hit(link, "src:link").down = [this](const Mouse&) { command("Link Media…"); };
    } else if (!program) {
        text(m_opening && !program ? "Opening…" : m_project ? "Double-click or drop a clip from Project to open it here" : "", {pic.x, pic.y + pic.h / 2 - 8, pic.w, 16}, 12, C::textOff, 400, 1);
    }
    if (!program && m_carried == Carried::Media && here("source") && inside(m_srcDropArea, m_mouse.x, m_mouse.y)) {
        const Color a = T(C::accent);
        m_c->fillRoundRect(pic, 3, Color{(a.rgba & 0xFFFFFF00u) | 0x20u});
        m_c->strokeRoundRect(pic, 3, 1.5f, a);
    }
    if (program && m_seq && !comparing && (safeMargins() || titleMargins())) {  // where a caption is sure to be seen, and what may be cut
        const Rect f = lookRect(look, inner, m_seqW, m_seqH);
        m_c->pushClip(inner);
        const float action = float(std::clamp(std::atof(prefString("Project", "Action safe", "10").c_str()), 0.0, 90.0) / 200);
        const float title = float(std::clamp(std::atof(prefString("Project", "Title safe", "20").c_str()), 0.0, 90.0) / 200);
        for (const float part : {action, title}) {
            const Rect m{std::round(f.x + f.w * part), std::round(f.y + f.h * part), std::round(f.w * (1 - 2 * part)), std::round(f.h * (1 - 2 * part))};
            m_c->strokeRoundRect({m.x + 1, m.y + 1, m.w, m.h}, 0, 1, rgba(0x00000080));
            m_c->strokeRoundRect(m, 0, 1, rgba(0xFFFFFFE0));
            if (part != title) continue;
            const float cx = m.x + m.w / 2, cy = m.y + m.h / 2;
            for (const Rect& t : {Rect{cx - 0.5f, m.y - 5, 1, 11}, Rect{cx - 0.5f, m.bottom() - 6, 1, 11}, Rect{m.x - 5, cy - 0.5f, 11, 1}, Rect{m.right() - 6, cy - 0.5f, 11, 1}})
                m_c->fillRect(t, rgba(0xFFFFFFE0));
        }
        m_c->popClip();
    }
    // Each monitor's picture rectangle and the panel it sits in, printed when asked, so a check can crop the seam
    // between two panels instead of guessing where the boundary is: the gap the owner keeps rejecting is the one
    // between the panels, and the picture's own margin inside one of them is not part of it.
    if (std::getenv("FILMDRAFT_LOG_PANELS"))
        std::fprintf(stderr, "panel picture: %s %g,%g %gx%g panel=%g,%g %gx%g gap=%g gutter=%02X%02X%02X\n", side.c_str(),
                     double(pic.x), double(pic.y), double(pic.w), double(pic.h), double(b.x), double(b.y), double(b.w),
                     double(b.h), double(S::panelGutter), int(gutter().r()), int(gutter().g()), int(gutter().b()));
    auto& ph = hit(pic, side + ":pic");
    ph.down = [this, program, look, near = whole.w > inner.w + 0.5f || whole.h > inner.h + 0.5f](const Mouse& m) {
        m_sourceActive = !program;
        m_focus = program ? "program" : "source";
        if (near && m_tool == "hand") {
            startDrag([this, look, from = m_look[look], x = m.x, y = m.y](const Mouse& mm) {
                m_look[look].dx = from.dx + mm.x - x, m_look[look].dy = from.dy + mm.y - y;
            }, nullptr, Cursor::Move);
            return;
        }
        if (!program && !m_src.path.empty() && !m_src.offline && !m_opening) carrySource(0, m);
    };
    if (whole.w > 0)
        ph.wheel = [this, look, inner, whole](float notches, unsigned mods) {
            if (mods & (ModCtrl | ModAlt)) lookNearer(look, inner, whole, notches);
        };
    ph.dbl = [this, program](const Mouse&) { m_sourceActive = !program; togglePlay(); };
    if (overPicture) {
        if (!pb || !qd_playback_is_playing(pb) || option("Direct Manipulation During Playback")) paintPictureHands();
        m_c->pushClip(inner);
        paintMasksOnPicture();
        if (!pb || !qd_playback_is_playing(pb) || option("Direct Manipulation During Playback")) paintEffectPoints();
        paintColourHud();
        m_c->popClip();
    }
    if (program && m_seq && !comparing && option("Overlays")) paintOverlays(m_pictureSeen);
    if (program && m_seq && !comparing && paintEditView(pic)) {
    } else if (program && m_gesture.on && m_gesture.moved && !m_gesture.box && m_pictureSeen.w > 200 && option("Timecode Overlay During Edit")) {
        const auto to = targetOf(m_gesture.clip);
        const std::string s = (m_gesture.delta < 0 ? "-" : "+") + shownTime(std::fabs(m_gesture.delta), m_fps) + "   " + shownTime(to.start, m_fps);
        const float w = measure(s, 13, 600, true) + 24;
        const Rect box{std::round(m_pictureSeen.x + (m_pictureSeen.w - w) / 2), m_pictureSeen.bottom() - 40, w, 26};
        m_c->fillRoundRect(box, 4, rgba(0x000000B0));
        ownText(s, {box.x + 12, box.y + 6, box.w - 20, 15}, 13, C::white, 600);
    }
    if (program && !comparing && m_cm.tool == "select") paintDrawTools(m_pictureSeen);
    if (program) paintCountIn(pic);
    if (whole.w > 0) lookBars(look, inner, whole);
    if (program && m_seq && !comparing) paintRulers(pic);
    // Row 1: timecode (amber), Fit, quality, wrench, duration.
    const double pos = program ? m_position : m_src.position;
    const double fps = program ? m_fps : m_src.fps;
    const double dur0 = program ? m_duration : m_src.duration;  // all of it
    const double dur = program ? ((m_in >= 0 && m_out > m_in) ? m_out - m_in : m_duration)
                               : ((m_src.in >= 0 && m_src.out > m_src.in) ? m_src.out - m_src.in : m_src.duration);
    const float y1 = pic.bottom() + 6;
    // Row 1 is the board's own row (C-MonitorFooter): the position timecode is bare text at the width of its own
    // string, 10 px inside the panel; 12 px after it the zoom chip; then the resolution chip, the wrench and the
    // duration grouped at the right edge - the duration ending 10 px in, the wrench 12 px before it, the chip 12 px
    // before that. Nothing is padded out to fill the row: the slack sits between the two groups, and at a narrow
    // panel it is the gap that gives, not the string.
    const std::string tcPos = shownTime(pos, fps), tcDur = shownTime(dur, fps);
    const float tcw = measure(tcPos, 12, 400, true), durw = measure(tcDur, 12, 400, true);
    const float edge = b.x + S::monitorSide, durRight = b.right() - S::monitorSide - 2, fitW = pickerWidth(lookLabel(m_look[look]), 20);
    const float chipW = pickerWidth(qualityLabel(program ? m_quality : m_sourceQuality), 20);
    // Where the row has no air left for all of it the wrench goes: its menu is the picture's right-click too.
    const bool wrench = b.w - 2 * S::monitorSide - tcw - durw - fitW - chipW - 14 >= 5 * 10;
    const float wrenchX = wrench ? durRight - durw - 12 - 14 : durRight - durw;
    const float chipX = wrenchX - 12 - chipW;
    float fitX = edge + tcw + S::stripInset;
    if (fitX + fitW > chipX - 8) fitX = std::max(edge + tcw + 4, chipX - 8 - fitW);
    // Five pixels of slack on the position too: the same measured-box defect, and at the minimum width it showed
    // first - both monitors drew `00:00:00:...`. The text starts at the same place and the gap to Fit is measured
    // from the string, so nothing moves; the box only stops eliding its own content.
    (void)timeCell(side + ":time", edge, y1 + 14, 12, tcPos, pos, dur0, fps, [this, program](double t) { program ? seek(t) : sourceSeek(t); });
    if (comparing) paintComparison(pic, {edge + tcw + S::stripInset, y1 + 2, wrenchX - 10 - edge - tcw - S::stripInset, 24});
    else lookChip(look, side + ":fit", {fitX, y1 + 4, fitW, 20});
    const std::string q = qualityLabel(program ? m_quality : m_sourceQuality);
    if (!comparing) dropdown(side + ":quality", {chipX, y1 + 4, chipW, 20}, q, [this, program, chipX, y1] {
        std::vector<MenuItem> items;
        // The resolutions the engine can render at. The playback quality is a multiplier on the frame's size, so 1/8
        // and 1/16 are real sizes the engine renders, not labels: a render at 0.125 comes back one eighth as wide.
        for (auto [label, cmd] : {std::pair{"Full", "quality:1"}, std::pair{"1/2", "quality:0.5"},
                                  std::pair{"1/4", "quality:0.25"}, std::pair{"1/8", "quality:0.125"},
                                  std::pair{"1/16", "quality:0.0625"}}) {
            MenuItem it;
            it.label = label;
            it.command = cmd;
            it.checked = program ? checked(cmd) : std::string(qualityLabel(m_sourceQuality)) == label;
            items.push_back(it);
        }
        const std::string chosen = menu(items, chipX, y1 + 26);
        if (program) return command(chosen);
        if (chosen.rfind("quality:", 0) != 0) return;
        m_sourceQuality = std::stof(chosen.substr(8));
        if (m_src.pb) qd_playback_set_quality(m_src.pb, m_sourceQuality), qd_playback_set_paused_quality(m_src.pb, m_sourceQuality);
        m_host.invalidate();
    });
    const auto monitorMenu = [this, program](float x, float y) {
        if (const Menu* m = m_menus.contextMenu("PROGRAM MONITOR")) {
            auto items = m->items;
            bind(items);
            for (MenuItem& it : monitorRows(program)) items.push_back(std::move(it));
            command(menu(items, x, y));
        }
    };
    ph.right = [monitorMenu](const Mouse& m) { monitorMenu(m.x, m.y); };
    if (wrench) iconButton(side + ":wrench", "wrench", {wrenchX - 5, y1 + 2, S::control, S::control}, S::smallIcon, C::text, [monitorMenu, wrenchX, y1] { monitorMenu(wrenchX, y1 + 28); });
    // Four pixels of slack: a box exactly as wide as the measured string elides it, because the measurement and the
    // renderer disagree by a pixel or two and the ellipsis takes whole characters with it. The right edge does not
    // move - the box grows to the left.
    text(tcDur, {durRight - durw - 4, y1 + 7, durw + 4, 14}, 12, C::text, 400, 2, true);
    if (pb && option("Show Dropped Frame Indicator")) {  // green while every frame was shown, yellow from the first that was not
        if (const auto st = qd::Json::parse(qd_playback_stats_json(pb)); st) {
            const long long dropped = (long long)st.value().at("frames_dropped").asNumber();
            long long& from = m_droppedFrom[program];
            if (!qd_playback_is_playing(pb) || dropped < from) from = std::min(from, dropped);
            const Rect dot{chipX - 18, y1 + 10, 9, 9};
            m_c->fillRoundRect(dot, 4.5f, T(dropped > from ? C::peak : C::renderGreen));
            auto& dh = hit({dot.x - 4, dot.y - 4, 17, 17}, side + ":dropped");
            dh.tip = shownText("Dropped frames") + ": " + std::to_string(dropped - from);
            dh.down = [&from = m_droppedFrom[program], dropped](const Mouse&) { from = dropped; };
        }
    }
    // Row 2: the ruler of what is shown, with In..Out and the playhead; drag to scrub. The bar under it is the stretch
    // shown: pull an end to look closer, drag it to go along, double-click for everything.
    const double total = program ? std::max(m_duration, 1e-6) : std::max(m_src.duration, 1e-6);
    MonitorView& view = m_monitorView[program];
    if (view.of != total) view = {0, 1, total};  // another length: all of it again
    const Rect scrub{b.x + S::stripInset, y1 + (rulerRow ? 28.f : 25.f), b.w - 2 * S::stripInset, rulerRow ? 20.f : 10.f};
    const bool playing = pb && qd_playback_is_playing(pb);
    if (playing && (pos / total < view.from || pos / total > view.to) && view.to - view.from < 1) {  // it goes along with the playhead
        const double span = view.to - view.from;
        view.from = std::clamp(pos / total, 0.0, 1 - span);
        view.to = view.from + span;
    }
    const double t0 = view.from * total, t1 = view.to * total, perPx = (t1 - t0) / scrub.w;
    const auto xOf = [&](double t) { return scrub.x + float((t - t0) / perPx); };
    const double in = program ? m_in : m_src.in, out = program ? m_out : m_src.out;
    m_c->pushClip({scrub.x - 6, scrub.y - 4, scrub.w + 12, scrub.h + 6});
    if (in >= 0 || out >= 0) {
        const float a = xOf(in >= 0 ? in : 0), z = xOf(out >= 0 ? out : total);
        m_c->fillRect({a, scrub.y + 2, std::max(1.f, z - a), scrub.h - 2}, T(C::accentRange));
    }
    if (!program)  // the picture's own points over the sound's, where they are apart
        for (int i = 0; i < 2; ++i) {
            const double *own = &m_src.split[i * 2], from = own[0] >= 0 ? own[0] : std::max(0.0, in), to = own[1] >= 0 ? own[1] : out >= 0 ? out : total;
            if (own[0] < 0 && own[1] < 0) continue;
            m_c->fillRect({xOf(from), scrub.y + 2 + float(i) * 4, std::max(1.f, float(xOf(to) - xOf(from))), 3}, T(i == 0 ? C::accent : C::textStrong));
        }
    {
        const double frame = 1 / std::max(1.0, fps);
        double small = frame, large = frame * 5;
        for (const auto& [sm, lg] : {std::pair{frame, 5 * frame}, std::pair{5 * frame, 1.0}, std::pair{0.5, 5.0}, std::pair{1.0, 10.0}, std::pair{5.0, 60.0},
                                     std::pair{10.0, 60.0}, std::pair{30.0, 300.0}, std::pair{60.0, 600.0}, std::pair{300.0, 3600.0}, std::pair{600.0, 3600.0}}) {
            small = sm;
            large = lg;
            if (small / perPx >= 9) break;
        }
        for (long long k = (long long)std::ceil(t0 / small - 1e-6); double(k) * small <= t1 + 1e-9 && k - t0 / small < 4000; ++k) {
            const double t = double(k) * small, near = std::fabs(t / large - std::round(t / large)) * large;
            const float h = near < small / 4 ? 11 : 5;
            m_c->fillRect({std::round(xOf(t)), scrub.bottom() - h, 1, h}, T(near < small / 4 ? C::rulerMajor : C::rulerMinor));
        }
        if (rulerRow && option("Time Ruler Numbers")) {
            const double every = large * std::max(1.0, std::ceil((measure(shownTime(t1, fps), 9, 400, true) + 14) * perPx / large));
            for (double t = std::ceil(t0 / every - 1e-6) * every; t <= t1; t += every) text(shownTime(t, fps), {std::round(xOf(t)) + 3, scrub.y - 3, 90, 10}, 9, C::textMuted, 400, 0, true);
        }
        if (program && option("Show Markers"))
            for (const auto& mk : m_markers)
                if (const double t = mk.at("time").asNumber(); t >= t0 && t <= t1) icon("marker2", {float(std::round(xOf(t))) - 4, scrub.y - 3, 8, 9}, C::renderGreen);
    }
    if (pos >= t0 - perPx && pos <= t1 + perPx) {
        const float x = m_c->onPixel(xOf(pos)) + 0.5f, y = scrub.bottom() - 13;
        m_c->fillPolygon({{x - 5.5f, y}, {x + 5.5f, y}, {x + 5.5f, y + 8}, {x, y + 13}, {x - 5.5f, y + 8}}, T(C::accent));
    }
    m_c->popClip();
    auto& sh = hit({scrub.x - 4, scrub.y - 4, scrub.w + 8, scrub.h + 6}, side + ":scrub", Cursor::Hand);
    sh.down = [this, program, scrub, total, t0, perPx](const Mouse& m) {
        m_sourceActive = !program;
        auto go = [this, program, scrub, total, t0, perPx](const Mouse& mm) {
            const double t = std::clamp(t0 + double(mm.x - scrub.x) * perPx, 0.0, total);
            scrubTo(t, program);
        };
        go(m);
        startDrag(go, nullptr, Cursor::Hand);
    };
    float y3 = scrub.bottom() + 6;
    if (zoomRow) {
        const Rect groove{scrub.x, scrub.bottom() + 16, scrub.w, 9};
        const float room = groove.w - 9, a = groove.x + float(view.from) * room, z = groove.x + float(view.to) * room + 9;
        m_c->fillRoundRect(groove, 4.5f, T(C::control));
        m_c->fillRoundRect({a, groove.y, z - a, groove.h}, 4.5f, T(lit(side + ":zoombar", C::sliderTrack, C::controlRaised)));
        for (const float x : {a, z - 9}) {
            m_c->fillRoundRect({x, groove.y, 9, 9}, 4.5f, T(C::panel));
            m_c->strokeRoundRect({x + 0.75f, groove.y + 0.75f, 7.5f, 7.5f}, 3.75f, 1.5f, T(C::text));
        }
        auto& zb = hit({groove.x, groove.y - 5, groove.w, groove.h + 10}, side + ":zoombar", Cursor::Hand);
        zb.down = [this, program, room, x0 = 0.f](const Mouse& m) mutable {
            x0 = m.x;
            startDrag([this, program, room, x0, was = m_monitorView[program]](const Mouse& mm) {
                const double span = was.to - was.from, from = std::clamp(was.from + double(mm.x - x0) / room, 0.0, 1 - span);
                m_monitorView[program] = {from, from + span, was.of};
            }, nullptr, Cursor::Hand);
        };
        zb.dbl = [this, program](const Mouse&) { m_monitorView[program] = {0, 1, m_monitorView[program].of}; };
        for (const bool first : {true, false}) {
            auto& end = hit({(first ? a : z - 9) - 4, groove.y - 5, 17, groove.h + 10}, side + (first ? ":zoomfrom" : ":zoomto"), Cursor::SizeWE);
            end.down = [this, program, first, room, least = std::min(1.0, 10 / std::max(1.0, fps * total))](const Mouse& m) {
                startDrag([this, program, first, room, least, x0 = m.x, was = m_monitorView[program]](const Mouse& mm) {
                    const double d = double(mm.x - x0) / room;
                    MonitorView v = was;
                    if (first) v.from = std::clamp(was.from + d, 0.0, was.to - least);
                    else v.to = std::clamp(was.to + d, was.from + least, 1.0);
                    m_monitorView[program] = v;
                }, nullptr, Cursor::SizeWE);
            };
            end.dbl = zb.dbl;
        }
        y3 = groove.bottom() + 8;
    }
    if (!buttonsRow) return;
    // Row 3: the monitor's buttons (MonitorButtons.cpp), centred, on a second line when one is not enough; what does
    // not fit on two is behind the arrows. While the Button Editor is open they stand on one line and can be dragged.
    const float middle = b.x + b.w / 2;
    const int shown = editingBar ? count : std::min(count, fitRow * lines);
    const float step = editingBar && count > fitRow ? std::max(12.f, (b.w - 60) / float(std::max(1, count))) : perButton;
    if (editingBar) {
        const float w = std::max(40.f, float(count) * step + 6);
        m_btnEdit.barRect = {middle - w / 2, y3 - 2, w, S::control + 4};
        m_btnEdit.barCentres.clear();
        if (barButtons.empty()) {
            m_btnEdit.barRect = {middle - 60, y3 - 2, 120, S::control + 4};
            m_c->strokeRoundRect(m_btnEdit.barRect, 3, 1, T(C::fieldRing));
        }
    }
    const int firstLine = lines == 2 ? (shown + 1) / 2 + (shown > 8 ? 1 : 0) : shown;
    for (int i = 0; i < shown; ++i) {
        const int line = i < firstLine ? 0 : 1, inLine = line ? shown - firstLine : firstLine, k = line ? i - firstLine : i;
        const std::string& cmd = barButtons[std::size_t(i)];
        const MonitorButton* btn = monitorButton(cmd);
        if (!btn) continue;
        const std::string id = side + ":" + cmd;
        const float cx = middle + (float(k) - float(inLine - 1) / 2) * step;
        const Rect r{std::round(cx - S::control / 2), y3 + float(line) * 25, S::control, S::control};
        if (editingBar) m_btnEdit.barCentres.push_back(cx);
        const bool canDo = monitorButtonEnabled(cmd);
        const bool on = (canDo && checked(cmd)) || (cmd == "Trim Edit" && m_trim.active) || (cmd == "Safe Margins" && safeMargins());
        if (on) m_c->fillRoundRect(r, 4, T(C::controlRaised));
        else hoverGround(id, r, 4, C::hoverFill, canDo);
        const float is = S::smallIcon;
        icon(cmd == "play" && playing ? "pause" : btn->icon, {r.x + (r.w - is) / 2, r.y + (r.h - is) / 2, is, is},
             !canDo ? C::textOff : hot(id) || on ? C::textStrong : C::text);
        auto& bh = hit(r, id);
        bh.tip = monitorButtonTip(cmd);
        if (editingBar)
            bh.down = [this, cmd, i](const Mouse& m) {
                m_btnEdit.dragging = cmd;
                m_btnEdit.dragFromBar = i;
                m_btnEdit.dragAt.x = m.x; m_btnEdit.dragAt.y = m.y;
                startDrag([this](const Mouse& mm) { m_btnEdit.dragAt.x = mm.x; m_btnEdit.dragAt.y = mm.y; m_host.invalidate(); },
                          [this](const Mouse& mm) { dropMonitorButton(mm.x, mm.y); }, Cursor::Hand);
            };
        else
            bh.down = [this, program, cmd](const Mouse&) { pressMonitorButton(program, cmd); };
    }
    const float sideY = y3 + (lines == 2 ? 12.5f : 0);
    if (program) {  // what is drawn over the picture
        const Rect o{b.x + S::stripInset, sideY, S::control + 16, S::control};
        hoverGround("pgm:over", o, 4, C::hoverFill);
        icon("safe-margins", {o.x + 3, o.y + 3, S::smallIcon, S::smallIcon}, safeMargins() ? C::textStrong : C::text);
        icon("chevron-down", {o.right() - 14, o.y + 7, 10, 10}, C::textMuted);
        auto& h = hit(o, "pgm:over");
        h.tip = shownText("Show over the picture");
        h.down = [this, o](const Mouse&) {
            std::vector<MenuItem> items;
            for (const char* label : {"Safe Margins", "Show Rulers", "Show Guides"}) {
                MenuItem it;
                it.label = it.command = label;
                it.enabled = enabled(label);
                it.checked = checked(label);
                if (!it.enabled) it.reason = disabledReason(label);
                items.push_back(it);
            }
            command(menu(items, o.x, o.bottom() + 4));
        };
    } else {  // Premiere-style Drag Video Only & Drag Audio Only handles on Source monitor
        const bool ready = !m_src.path.empty() && !m_src.offline && !m_opening;
        const auto dragBtn = [&](const std::string& id, const char* ic, float x, bool can, int mode, const char* tip, const char* why) {
            const Rect r{x, sideY, S::control, S::control};
            hoverGround(id, r, 4, C::hoverFill, can);
            icon(ic, {r.x + (r.w - S::smallIcon) / 2, r.y + (r.h - S::smallIcon) / 2, S::smallIcon, S::smallIcon}, can ? (lit(id, C::textStrong, C::text)) : C::textOff);
            auto& h = hit(r, id, can ? Cursor::Hand : Cursor::Arrow);
            h.tip = shownText(tip);
            if (!can) h.tipWhy = shownText(why);
            else h.down = [this, mode](const Mouse& m) { carrySource(mode, m); };
        };
        dragBtn("src:drag-video", "film", b.x + S::stripInset, ready && m_src.hasVideo, 1, "Drag Video Only",
                ready ? "This clip has no video stream" : "Open a clip in Source to drag video");
        dragBtn("src:drag-audio", "wave-audio", b.x + S::stripInset + S::control + S::controlGap, ready && m_src.hasAudio, 2, "Drag Audio Only",
                ready ? "This clip has no audio stream" : "Open a clip in Source to drag audio");
    }
    iconButton(side + ":buttons", "plus", {b.right() - S::stripInset - S::control, sideY, S::control, S::control}, S::smallIcon, C::text,
               [this, program] { if (m_btnEdit.open) closeButtonEditor(false); else openButtonEditor(program); }, editingBar, C::controlRaised);
    m_nextHits.back().tip = shownText("Button Editor");
    if (shown < count) {
        const Rect o{b.right() - S::stripInset - 2 * S::control, sideY, S::control, S::control};
        hoverGround(side + ":rest", o, 4, C::hoverFill);
        icon("chevron-right", {o.x + 3, o.y + 6, 12, 12}, C::text);
        icon("chevron-right", {o.x + 9, o.y + 6, 12, 12}, C::text);
        hit(o, side + ":rest").down = [this, program, o, shown](const Mouse&) {
            std::vector<MenuItem> items;
            const auto& all = monitorBar(program);
            for (std::size_t i = std::size_t(shown); i < all.size(); ++i) {
                MenuItem it;
                it.label = monitorButtonTip(all[i]);
                it.command = std::to_string(i);
                it.enabled = monitorButtonEnabled(all[i]);
                items.push_back(it);
            }
            const std::string c = menu(items, o.x, o.bottom() + 4);
            if (!c.empty()) pressMonitorButton(program, all[std::size_t(std::stoi(c))]);
        };
    }
    // The card is drawn in the overlay layer, above every panel (paintDialog), so it is never clipped to this panel.
    // All that is needed here is where this monitor's picture is, so the card can sit over it.
    if (editingBar) m_btnEdit.anchor = pic;
}

// ---------------------------------------------------------------- Project (Main)
void Editor::paintProject(const Rect& b) {
    // Where this is, then the search and how much there is, then the items in their own frame, then the foot.
    const float inset = 18;
    const float lookH = option("Preview Area") && b.h > 260 && b.w > 220 ? 84.f : 0.f;
    const Rect box{b.x + inset, b.y + 61 + lookH, std::max(40.f, b.w - 2 * inset + 1), std::max(20.f, b.h - 61 - 40 - lookH)};
    const float counted = 86;
    const Rect field{b.x + inset, b.y + 29, std::max(60.f, box.w - counted - 40), 24};
    searchField("prj:search", field, m_search, "Search");
    iconButton("prj:search-bin", "folder-search", {field.right() + 8, field.y, S::control, S::control}, S::smallIcon, m_project ? C::text : C::textOff, [this] { if (m_project) command("New Search Bin…"); });
    m_nextHits.back().tip = shownText("New search bin");
    if (!m_project) {
        text("No project open", {b.x, b.y + b.h / 2 - 8, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    // The count is composed, so it is worded here rather than looked up whole: Arabic counts 1, 2, 3 to 10 and 11 up
    // differently, and one table entry could only ever be right for one of them.
    const bool listed = !m_media.empty() || !m_bins.empty() || m_sequences.size() > 1;  // before that the panel says how to start
    const std::size_t nMedia = m_media.size() + (listed ? m_sequences.size() : 0);
    const std::string mediaCount =
        !m_arabic ? std::to_string(nMedia) + (nMedia == 1 ? " item" : " items")
      : nMedia == 1 ? std::string("عنصر واحد")
      : nMedia == 2 ? std::string("عنصران")
      : (nMedia >= 3 && nMedia <= 10) ? std::to_string(nMedia) + " عناصر"
                                      : std::to_string(nMedia) + " عنصرًا";
    if (std::none_of(m_bins.begin(), m_bins.end(), [this](const BinView& x) { return x.id == m_openBin; })) m_openBin = 0;
    if (m_openBin) {  // inside a bin: the way back, and where this is
        iconButton("prj:up", "folder-up", {b.x + inset, b.y - 2, S::control, S::control}, S::smallIcon, C::text, [this] {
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
        text(path, {b.x + inset + 30, b.y + 3, box.w - 34, 14}, 12, C::text);
    } else {
        icon("folder-up", {b.x + inset + 3, b.y + 1, S::smallIcon, S::smallIcon}, C::textOff);
        text(projectFileName() + (m_search.empty() ? "" : " " + shownText("(filtered)")), {b.x + inset + 30, b.y + 3, box.w - 34, 14}, 12, C::text);
    }
    const std::string counts = m_selectedMedia >= 0 ? (m_arabic ? "محدد " + std::to_string(pickedMedia().size()) + " من " + std::to_string(nMedia) : std::to_string(pickedMedia().size()) + " of " + std::to_string(nMedia) + " selected") : mediaCount;
    text(counts, {box.right() - counted - 8, field.y + 5, counted + 2, 14}, 12, C::textMuted, 400, 2);
    if (lookH > 0) paintPreviewArea({box.x, b.y + 61, box.w, lookH - 8});
    m_c->strokeRoundRect(box, 4, 1, T(C::field));
    // The foot: how the items are shown on the left, what is made and done on the right, on one step. A narrow panel
    // gives up the size slider first and then the air between the buttons.
    const float fy = b.bottom() - 32;
    const float step = std::min(S::control + S::controlGap, (b.w - 2 * inset - S::control - (b.w > 330 ? 62 : 0)) / 9.f);
    const auto place = [&](float x) { return Rect{std::round(x), fy, S::control, S::control}; };
    const float lx = b.x + inset, rx = b.right() - inset - S::control;
    icon("pen", {lx + 3, fy + 3, S::smallIcon, S::smallIcon}, C::renderGreen);
    hit(place(lx), "prj:lock").tip = shownText("This project can be changed");
    iconButton("prj:list", "list", place(lx + step), S::smallIcon, m_listView ? C::textStrong : C::text,
               [this] { command("List"); }, m_listView, C::controlRaised);
    m_nextHits.back().tip = shownText("List View");
    iconButton("prj:grid", "grid", place(lx + 2 * step), S::smallIcon, !m_listView && !m_freeView ? C::textStrong : C::text,
               [this] { command("Thumbnails"); }, !m_listView && !m_freeView, C::controlRaised);
    m_nextHits.back().tip = shownText("Icon View");
    iconButton("prj:freeform", "freeform", place(lx + 3 * step), S::smallIcon, m_freeView ? C::textStrong : C::text,
               [this] { m_freeView = true; m_listView = false; m_host.invalidate(); }, m_freeView, C::controlRaised);
    m_nextHits.back().tip = shownText("Freeform View");
    if (const float from = lx + 4 * step + 8, to = std::min(from + 70, rx - 5 * step - 8); to - from >= 40) {
        const Rect track{from, fy + 11, to - from, 2};
        sliderMark("prj:zoom", track.x, track.right(), fy + 12, (m_tileZoom - 0.6f) / 1.4f);
        auto& zh = hit({track.x - 6, fy, track.w + 12, S::control}, "prj:zoom", Cursor::Hand);
        zh.down = [this, track](const Mouse& m) {
            auto set = [this, track](const Mouse& mm) { m_tileZoom = 0.6f + std::clamp((mm.x - track.x) / track.w, 0.f, 1.f) * 1.4f; };
            set(m);
            startDrag(set, nullptr, Cursor::Hand);
        };
    }
    iconButton("prj:sort", "sort", place(rx - 5 * step), S::smallIcon, C::text, [this, r = place(rx - 5 * step)] {
        std::vector<MenuItem> items;
        const std::pair<const char*, int> by[] = {{"Name", 0}, {"Frame rate", 1}, {"Media start", 2}, {"Media end", 6}, {"Media duration", 3}, {"Video info", 4}, {"Codec", 5}};
        for (const auto& [label, column] : by) {
            MenuItem it;
            it.label = label;
            it.command = std::to_string(column);
            it.checked = m_sortColumn == column;
            items.push_back(it);
        }
        MenuItem line;
        line.separator = true;
        items.push_back(line);
        MenuItem down;
        down.label = "Descending";
        down.command = "down";
        down.checked = !m_sortUp;
        items.push_back(down);
        const std::string c = menu(items, r.x, r.y - 8);
        if (c == "down") m_sortUp = !m_sortUp;
        else if (!c.empty()) m_sortColumn = std::stoi(c);
        m_host.invalidate();
    });
    m_nextHits.back().tip = shownText("Sort Icons");
    iconButton("prj:sequence", "sequence", place(rx - 4 * step), S::smallIcon, toolEnabled("Automate to Sequence…").value_or(false) ? C::text : C::textOff,
               [this] { if (*toolEnabled("Automate to Sequence…")) command("Automate to Sequence…"); });
    m_nextHits.back().tip = shownText("Automate to Sequence");
    if (!*toolEnabled("Automate to Sequence…")) m_nextHits.back().tipWhy = shownText(toolDisabledReason("Automate to Sequence…"));
    iconButton("prj:find", "search", place(rx - 3 * step), S::smallIcon, C::text, [this] {
        typeInto("prj:search", m_search);
    });
    m_nextHits.back().tip = shownText("Find");
    iconButton("prj:bin", "folder", place(rx - 2 * step), S::smallIcon, C::text, [this] {
        command("New Bin");
    });
    m_nextHits.back().tip = shownText("New Bin");
    iconButton("prj:new", "plus", place(rx - step), S::smallIcon, C::text, [this] { importDialog(); });
    m_nextHits.back().tip = shownText("New Item");
    iconButton("prj:trash", "trash", place(rx), S::smallIcon, m_selectedMedia >= 0 || m_pickedSequence ? C::text : C::textOff, [this] {
        clearProjectChoice();
    });
    m_nextHits.back().tip = shownText("Clear");
    // Body: the list view of board ProjectList, the thumbnails, or board States' empty and no-results tiles.
    const Rect area{box.x + 1, box.y + 1, box.w - 2, box.h - 2};
    // The panel's own hit is registered before its items, because the hit list is a z-order: a click goes to the last
    // hit registered under the pointer. Registered after the items, as it was, every double-click inside the panel went
    // to this one instead of the item under it - so double-clicking a clip opened the Import dialog (and hung on a
    // machine with no dialog) rather than opening the clip in the Source monitor.
    auto& ah = hit(area, "prj:area");
    ah.container = true;  // the panel's background, not a control
    ah.down = [this](const Mouse&) { m_selectedMedia = -1; m_pickedSequence = 0; m_focus = "project"; };
    ah.dbl = [this](const Mouse&) { importDialog(); };
    m_binPlaces.clear();
    m_projectArea = area;
    m_c->pushClip(area);
    if (!listed) {
        paintProjectEmpty(area);
    } else {
        const auto rows = projectRows();
        if (rows.empty()) paintProjectNoResults(area);
        else if (m_listView) paintProjectList(area, rows);
        else if (m_freeView) paintProjectFree(area, rows);
        else paintProjectGrid(area, rows);
    }
    m_c->popClip();
    // The wheel anywhere over the list or the tiles, above their own hits.
    m_projectScroll = std::clamp(m_projectScroll, 0.f, std::max(0.f, m_projectLength - area.h));
    for (auto& h : m_nextHits)
        if (h.id == "prj:area" || h.id.rfind("media:", 0) == 0 || h.id.rfind("seq:", 0) == 0 || h.id.rfind("bin:", 0) == 0 || h.id.rfind("prjbin:", 0) == 0)
            h.wheel = [this](float notches, unsigned mods) { (mods & ModShift ? m_projectAcross : m_projectScroll) -= notches * 60; };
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

// What the columns say of one file.
Editor::ProjectRow Editor::rowOfMedia(int item) const {
    ProjectRow row;
    row.item = item;
    row.id = m_media[std::size_t(item)].id;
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
        r.start = r.offline ? std::string("—") : timecode(m.sub ? m.in : 0, fps);
        r.end = r.offline ? std::string("—") : timecode((m.sub ? m.in : 0) + std::max(0.0, m.duration - 1 / fps), fps);
        r.startNum = m.sub ? m.in : 0;
        r.duration = r.offline ? std::string("—") : timecode(m.duration, fps);
        r.seconds = m.duration;
        r.video = r.offline ? std::string("—")
                            : (m.width > 0 && m.height > 0 ? std::to_string(m.width) + "×" + std::to_string(m.height) : std::string());
        r.pixels = static_cast<long long>(m.width) * m.height;
        r.codec = r.offline ? std::string("Offline") : (m.hasVideo ? m.videoCodec : m.audioCodec);
    };
    fill(row, m_media[std::size_t(item)]);
    return row;
}

std::vector<Editor::ProjectRow> Editor::projectRows() {
    std::vector<ProjectRow> rows;
    const auto fill = [this](ProjectRow& r, const MediaView& m) {
        ProjectRow said = rowOfMedia(int(&m - m_media.data()));
        said.id = r.id, said.item = r.item, said.depth = r.depth;
        r = std::move(said);
    };
    const auto sequenceRow = [&](const SequenceView& s, int depth) {
        ProjectRow r;
        r.sequence = true;
        r.id = s.id;
        r.depth = depth;
        r.name = s.name;
        char rate[32];
        std::snprintf(rate, sizeof rate, std::fabs(s.fps - std::round(s.fps)) < 0.005 ? "%.0f fps" : "%.2f fps", s.fps);
        r.rate = rate;
        r.rateNum = s.fps;
        r.start = timecode(0, s.fps);
        r.end = timecode(std::max(0.0, s.duration - 1 / std::max(1.0, s.fps)), s.fps);
        r.duration = timecode(s.duration, s.fps);
        r.seconds = s.duration;
        r.video = std::to_string(s.width) + "×" + std::to_string(s.height);
        r.pixels = static_cast<long long>(s.width) * s.height;
        r.codec = shownText("Sequence");
        return r;
    };
    // The column the headers chose; the name breaks a tie, so the order never depends on the project's own order.
    auto less = [this](const ProjectRow& a, const ProjectRow& b) {
        int c = 0;
        switch (m_sortColumn) {
            case 1: c = a.rateNum < b.rateNum ? -1 : a.rateNum > b.rateNum ? 1 : 0; break;
            case 2: c = a.startNum < b.startNum ? -1 : a.startNum > b.startNum ? 1 : 0; break;
            case 6: c = a.startNum + a.seconds < b.startNum + b.seconds ? -1 : a.startNum + a.seconds > b.startNum + b.seconds ? 1 : 0; break;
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
        for (const SequenceView& s : m_sequences)
            if (containsNoCase(s.name, m_search)) rows.push_back(sequenceRow(s, 0));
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
            if (!shownIn(m, parent)) continue;
            ProjectRow r;
            r.id = m.id;
            r.item = i;
            r.depth = depth;
            fill(r, m);
            items.push_back(std::move(r));
        }
        if (!parent)  // sequences lie at the top of the project
            for (const SequenceView& s : m_sequences) items.push_back(sequenceRow(s, depth));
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
        if (!r.sequence) out.push_back(std::to_string(r.depth) + "|" + (r.bin ? "bin" : "item") + "|" + r.name + "|" + r.rate + "|" + r.start + "|" +
                      r.duration + "|" + r.video + "|" + r.codec);
    return out;
}

void Editor::paintProjectList(const Rect& area, const std::vector<ProjectRow>& rows) {
    // Header (board ProjectList): the name, which stays while the rest is moved along, then the columns. The sorted one
    // carries its arrow, a press sorts by it (again turns it round), and the line after the name pulls it wider.
    using Col = ProjectColumn;
    std::vector<Col> cols;
    for (const int i : projectColumns())
        for (const Col& c : kProjectColumns)
            if (c.index == i) cols.push_back(c);
    float wide = 0;
    for (const Col& c : cols) wide += c.w;
    const float headerY = area.y, nameW = std::clamp(m_projectNameW, 120.f, std::max(120.f, area.w - 90)), room = std::max(0.f, area.w - nameW);
    m_projectAcross = std::clamp(m_projectAcross, 0.f, std::max(0.f, wide - room));
    const float restX = area.x + nameW - m_projectAcross;
    const auto head = [&](const char* label, int index, float x, float w) {
        const bool active = m_sortColumn == index;
        const std::string said = shownText(label);
        ownText(said, {x + 8, headerY + 3, w - 18, 13}, 11, active ? C::text : C::textFaint);
        if (active) icon(m_sortUp ? "chevron-up" : "chevron-down", {x + 8 + std::min(w - 20, measure(said, 11)) + 4, headerY + 6, 8, 8}, C::textMuted);
        // pressed: sorted by it; pulled over another one: it stands there from now on
        if (m_columnHeld == index && m_columnAt >= 0) m_c->fillRect({x, headerY, w, 20}, T(C::controlRaised));
        hit({x + 2, headerY, w - 6, 20}, "prjsort:" + std::to_string(index)).down = [this, index, cols, restX](const Mouse& m) {
            startDrag([this, index, cols, restX, x0 = m.x](const Mouse& mm) {
                if (index == 0 || (m_columnHeld != index && std::fabs(mm.x - x0) < 5)) return;
                m_columnHeld = index;
                float at = restX;
                m_columnAt = 0;
                for (std::size_t i = 0; i < cols.size(); ++i, at += cols[i - 1].w)
                    if (mm.x >= at) m_columnAt = int(i);
            }, [this, index](const Mouse&) {
                if (m_columnHeld != index) {
                    if (m_sortColumn == index) m_sortUp = !m_sortUp;
                    else m_sortColumn = index, m_sortUp = true;
                } else {
                    auto all = projectColumns();
                    std::erase(all, index);
                    all.insert(all.begin() + std::clamp(m_columnAt, 0, int(all.size())), index);
                    keepColumns(all);
                }
                m_columnHeld = -1, m_columnAt = -1;
                m_host.invalidate();
            }, Cursor::Arrow);
        };
    };
    const Rect rest{area.x + nameW, area.y, room, area.h};
    {
        const std::size_t firstHit = m_nextHits.size();
        m_c->pushClip(rest);
        float x = restX;
        for (const Col& c : cols) {
            head(c.label, c.index, x, c.w);
            m_c->fillRect({x, headerY + 4, 1, 12}, T(m_columnHeld >= 0 && m_columnAt == int(&c - cols.data()) ? C::accent : C::barBorder));
            x += c.w;
        }
        m_c->popClip();
        clipHits(firstHit, rest);
    }
    head("Name", 0, area.x + 16, nameW - 16);
    m_c->fillRect({area.x, headerY + 19, area.w, 1}, T(C::barBorder));
    hit({area.x + nameW - 4, headerY, 8, 20}, "prj:namewide", Cursor::SizeWE).down = [this, nameW](const Mouse& m) {
        startDrag([this, nameW, x0 = m.x](const Mouse& mm) { m_projectNameW = nameW + mm.x - x0; }, nullptr, Cursor::SizeWE);
    };
    // Rows, 26 px apart (board ProjectList): a bin with its disclosure arrow, or an item with the six columns.
    const float firstY = headerY + 20;
    m_projectLength = 22 + 26 * float(rows.size()) + 8;
    if (std::exchange(m_showItem, false))
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (!rows[i].bin && rows[i].item == m_selectedMedia) m_projectScroll = std::clamp(m_projectScroll, 26 * float(i + 2) + 22 - area.h, 26 * float(i));
    float y = headerY + 22 - m_projectScroll;
    m_c->pushClip({area.x, firstY, area.w, area.bottom() - firstY});
    for (const auto& r : rows) {
        if (y > area.bottom()) break;
        if (y + 26 < firstY) { y += 26; continue; }
        const Rect row{area.x, y, area.w, 26};
        const std::string id = (r.bin ? "prjbin:" : r.sequence ? "seq:" : "media:") + std::to_string(r.bin || r.sequence ? r.id : qd_id(r.item));
        const bool selected = r.sequence ? r.id == m_pickedSequence : !r.bin && isPicked(r.item);
        if (selected) m_c->fillRect(row, T(C::control));
        else hoverGround(id, row, 0, C::hoverFill);
        const float x = area.x + 26 + float(r.depth) * 16;
        const float nameRoom = area.x + nameW - 8;
        if (r.bin) {
            const bool open = !m_collapsedBins.count(r.id);
            chevron(id, open, {x, y + 8, 10, 10}, C::textMuted);
            icon(binOf(r.id) && !binOf(r.id)->search.empty() ? "folder-search" : "folder", {x + 14, y + 7, 12, 12}, C::textMuted);
            ownText(r.name, {x + 32, y + 5, std::max(40.f, area.right() - x - 36), 14}, 12, C::text);
        } else {
            // Its label, what it is, and its name.
            const MediaView* m = r.sequence || r.item < 0 ? nullptr : &m_media[std::size_t(r.item)];
            const Color label = m ? kLabels[std::size_t(labelOf(*m) - 1)].clip : sequenceColour();
            m_c->fillRoundRect({area.x + 8, y + 8, 10, 10}, 2, T(label));
            const Color ink = r.offline ? C::renderRed : selected ? C::white : C::text;
            icon(r.sequence ? "sequence" : m && m->still ? "image" : m && !m->hasVideo ? "wave-audio" : "film", {x, y + 7, 12, 12}, r.sequence && r.id == m_seq ? C::accent : C::textMuted);
            ownText(r.name, {x + 18, y + 5, std::max(20.f, nameRoom - x - 18), 14}, 12, ink);
            m_c->pushClip(rest);
            float cx = restX;
            for (std::size_t i = 0; i < std::size(cols); ++i) {
                if (cx + cols[i].w > rest.x && cx < rest.right())
                    text(projectCell(r, cols[i].index), {cx + 8, y + 6, cols[i].w - 12, 13}, 11, r.offline ? C::renderRed : cols[i].index == 3 ? C::text : C::textMuted);
                cx += cols[i].w;
            }
            m_c->popClip();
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
            h.dbl = [this, id = r.id](const Mouse& m) {
                openBinAs(id, m.mods);
            };
        } else if (r.sequence) {
            sequenceHits(h, r.id);
        } else {
            h.down = [this, item = r.item](const Mouse& m0) { carryMedia(item, m0); };
            h.dbl = [this, item = r.item](const Mouse&) { openInSource(item); };
            h.right = [this, item = r.item](const Mouse& m) {
                if (!isPicked(item)) pickMedia(item, 0);
                projectItemMenu(item, m.x, m.y);
            };
        }
        y += 26;
    }
    m_c->popClip();
    if (wide > room + 1 && room > 40) {  // the columns are moved along by their own bar
        const float w = std::max(24.f, room * room / wide), at = rest.x + (room - w) * m_projectAcross / (wide - room);
        m_c->fillRoundRect({at, area.bottom() - 6, w, 4}, 2, T(lit("prj:across", C::textMuted, C::controlRaised)));
        hit({rest.x, area.bottom() - 9, room, 9}, "prj:across", Cursor::Hand).down = [this, perPx = (wide - room) / std::max(1.f, room - w)](const Mouse& m) {
            startDrag([this, perPx, last = m.x](const Mouse& mm) mutable {
                m_projectAcross += (mm.x - last) * perPx;
                last = mm.x;
            }, nullptr, Cursor::Hand);
        };
    }
}

void Editor::paintProjectGrid(const Rect& area, const std::vector<ProjectRow>& rows) {
    // Pictures, 21 apart and 43 from row to row, scaled by the slider; the name under each and its length at the end.
    const float tw = S::tileW * m_tileZoom, th = S::tileH * m_tileZoom, sx = tw + 21, syStep = th + 43, pad = 11;
    const int cols = std::max(1, int((area.w - 2 * pad + 21) / sx));
    int n = 0;
    for (const auto& r : rows) {
        if (r.depth > 0) continue;  // what is in a bin is seen by opening it
        if (m_showItem && !r.bin && r.item == m_selectedMedia) {
            m_showItem = false;
            m_projectScroll = std::clamp(m_projectScroll, float(n / cols + 1) * syStep + 10 - area.h, float(n / cols) * syStep);
        }
        paintProjectTile(area, r, area.x + pad + float(n % cols) * sx, area.y + 10 + float(n / cols) * syStep - m_projectScroll);
        ++n;
    }
    m_projectLength = float((n + cols - 1) / cols) * syStep + 8;
}

// Freeform View: each item where it was put; what was never put anywhere follows in rows, as in the grid.
void Editor::paintProjectFree(const Rect& area, const std::vector<ProjectRow>& rows) {
    const float tw = S::tileW * m_tileZoom, th = S::tileH * m_tileZoom, pad = 11;
    const int cols = std::max(1, int((area.w - 2 * pad + 21) / (tw + 21)));
    float down = 0;
    int n = 0;
    const ProjectRow* last = nullptr;  // the selected one lies over the others
    const auto draw = [&](const ProjectRow& r, int at) {
        const MediaView* m = r.bin || r.sequence ? nullptr : &m_media[std::size_t(r.item)];
        const bool placed = m && m->x >= 0 && m->y >= 0;
        const float x = placed ? std::min(m->x * tw, std::max(0.f, area.w - 2 * pad - tw)) : float(at % cols) * (tw + 21);
        const float y = placed ? m->y * th : float(at / cols) * (th + 43);
        down = std::max(down, y + th + 43);
        paintProjectTile(area, r, area.x + pad + x, area.y + 10 + y - m_projectScroll);
    };
    int lastAt = 0;
    for (const auto& r : rows) {
        if (r.depth > 0) continue;
        if (!r.bin && !r.sequence && r.item == m_selectedMedia) last = &r, lastAt = n;
        else draw(r, n);
        ++n;
    }
    if (last) draw(*last, lastAt);
    m_showItem = false;
    m_projectLength = down + 8;
}

void Editor::paintProjectTile(const Rect& area, const ProjectRow& r, float x, float y) {
    const float tw = S::tileW * m_tileZoom, th = S::tileH * m_tileZoom;
    if (y > area.bottom() || y + th + 43 < area.y) return;
    if (r.bin) {
        const Rect tile{x, y, tw, th};
        const std::string id = "bin:" + std::to_string(r.id);
        m_c->fillRoundRect(tile, 3, T(C::control));
        m_c->strokeRoundRect(tile, 3, hot(id) ? 1.5f : 1.f, T(lit(id, C::accent, C::fieldRing)));
        const float side = std::min(34.f, th * 0.55f);
        const BinView* own = binOf(r.id);
        icon(own && !own->search.empty() ? "folder-search" : "folder", {x + (tw - side) / 2, y + (th - side) / 2, side, side}, C::textMuted);
        std::size_t inside = 0;
        for (const auto& m : m_media) inside += shownIn(m, r.id);
        ownText(r.name, {x, y + th + 9, tw - 24, 14}, 11.5f, C::text);
        text(std::to_string(inside), {x, y + th + 9, tw, 14}, 11, C::textMuted, 400, 2);
        m_binPlaces.push_back({r.id, tile});
        auto& h = hit({tile.x, std::max(tile.y, area.y), tile.w, std::max(0.f, std::min(tile.bottom() + 26, area.bottom()) - std::max(tile.y, area.y))}, id);
        h.down = [this](const Mouse&) { m_selectedMedia = -1; m_picked.clear(); m_focus = "project"; };
        h.dbl = [this, bin = r.id](const Mouse& m) { openBinAs(bin, m.mods); };
        return;
    }
        if (r.sequence) return paintSequenceTile(area, r, x, y);
        const int i = r.item;
        const MediaView& m = m_media[std::size_t(i)];
        const std::string id = "media:" + std::to_string(i);
        Rect tile{x, y, tw, th};
        m_c->fillRoundRect(tile, 3, T(C::black));
        if (m.hasVideo) {
            askThumb(m);
            std::lock_guard lock(m_thumbMutex);
            const Thumb& t = m_thumbs[m.path];
            if (!t.px.empty()) {
                const std::string slot = "thumb:" + m.path;
                m_c->drawImage(t.px.data(), t.w, t.h, t.w * 4, tile, slot.c_str(), t.stamp);
            }
        } else {
            icon("wave-audio", {x + tw / 2 - 12, y + th / 2 - 12, 24, 24}, C::textFaint);
        }
        const bool scrubbing = hoverScrub(m, id, tile);
        // What it holds, in the corner of the picture.
        float mark = x + tw - 2;
        for (const bool sound : {true, false}) {
            if (scrubbing || !option("Badges") || !(sound ? m.hasAudio : m.hasVideo && !m.still)) continue;
            mark -= 16;
            const Rect badge{mark, y + th - 15, 15, 13};
            m_c->fillRoundRect(badge, 2, rgba(0x000000CC));
            m_c->strokeRoundRect(badge, 2, 1, sound ? C::text : T(C::accent));  // the chip is dark in every theme
            m_c->drawSvg(m_paths.icons + (sound ? "/wave-audio.svg" : "/film.svg"), {badge.x + 2, badge.y + 1, 11, 11}, sound ? C::text : T(C::accent));
        }
        std::string d = m.still ? std::string() : timecode(m.duration, m.fps > 0 ? m.fps : m_fps);
        while (d.size() > 4 && (d[0] == '0' || d[0] == ':')) d.erase(0, 1);  // 5:00, 57:37:19
        const float dw = d.empty() ? 0 : std::ceil(measure(d, 11)) + 2;
        const auto line = [&](int which) {
            const std::string what = m_freeView ? tileLine(which) : which == 1 ? "Name" : "None";
            if (what == "Name") return m.name;
            for (const ProjectColumn& c : kProjectColumns)
                if (what == c.label) return projectCell(r, c.index);
            return std::string();
        };
        const float in = m_freeView && option("Label Colours") ? 14.f : 0.f;
        if (in > 0) m_c->fillRoundRect({x, y + th + 11, 9, 9}, 2, T(kLabels[std::size_t(labelOf(m) - 1)].clip));
        ownText(line(1), {x + in, y + th + 9, tw - dw - 8 - in, 14}, 11.5f, m.online ? C::text : C::renderRed);
        if (const std::string more = line(2); !more.empty()) text(more, {x, y + th + 24, tw, 12}, 10.5f, C::textMuted);
        if (!d.empty()) text(d, {x + tw - dw, y + th + 9, dw, 14}, 11, C::textMuted, 400, 2);
        if (isPicked(i)) m_c->strokeRoundRect(tile, 3, 2, T(C::accent));
        else if (hot(id)) m_c->strokeRoundRect(tile, 3, 1, T(C::textMuted));
        tile.h += 26;
        auto& h = hit({tile.x, std::max(tile.y, area.y), tile.w, std::max(0.f, std::min(tile.bottom(), area.bottom()) - std::max(tile.y, area.y))}, id);
        h.down = [this, i](const Mouse& m0) { carryMedia(i, m0); };
        h.dbl = [this, i](const Mouse&) { openInSource(i); };
        h.right = [this, i](const Mouse& m) {
            if (!isPicked(i)) pickMedia(i, 0);
            projectItemMenu(i, m.x, m.y);
        };
}

bool Editor::createSequenceForMedia(const std::vector<int>& items) {
    if (!m_project || items.empty()) return false;
    std::vector<MediaView> list;
    for (int idx : items)
        if (idx >= 0 && idx < int(m_media.size())) list.push_back(m_media[std::size_t(idx)]);
    if (list.empty()) return false;
    const MediaView* lead = &list.front();
    for (const auto& mv : list)
        if (mv.hasVideo && !mv.still && mv.width > 0 && mv.height > 0) { lead = &mv; break; }
    const auto [num, den] = rateOf(lead->hasVideo && !lead->still && lead->fps > 0 ? lead->fps : m_fps);
    const int w = lead->hasVideo && lead->width > 0 ? lead->width : 1920;
    const int h = lead->hasVideo && lead->height > 0 ? lead->height : 1080;
    const qd_id before = m_seq;
    createSequence(lead->name, w, h, num, den);
    if (m_seq == before || m_seq == 0) return false;
    qd_id v = 0, a = 0;
    for (const TrackView& t : m_tracks) {
        if (t.label == "V1") v = t.id;
        if (t.label == "A1") a = t.id;
    }
    const double stillLen = std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str()));
    double at = 0;
    {
        Step step(*this);
        for (const MediaView& md : list) {
            const double len = md.duration > 0 ? md.duration : stillLen;
            qd_id made[8];
            const int n = qd_clip_add_media_linked(m_project, m_seq, md.hasVideo ? v : 0, md.hasAudio ? a : 0, md.path.c_str(), at, md.in, md.sub || md.still ? len : 0, made, 8);
            if (n < 1) continue;
            if (md.sub && md.held) qd_clips_keep_within(m_project, m_seq, made, n, md.in, md.in + len);
            at += len;
        }
    }
    edited();
    return true;
}

void Editor::placeMediaOnTimeline(const std::vector<int>& items, const Drop& dropIn, bool insert) {
    if (!m_project || !m_seq || items.empty()) return;
    std::vector<MediaView> list;
    for (int idx : items)
        if (idx >= 0 && idx < int(m_media.size())) list.push_back(m_media[std::size_t(idx)]);
    if (list.empty()) return;
    for (const MediaView& m : list)
        if (m.hasVideo && !m.still && m.width > 0) { fitToFirst(m.width, m.height, m.fps); break; }
    Drop drop = dropIn;
    const double stillLen = std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str()));
    bool anyFailed = false;
    {
        Step step(*this);
        if (drop.newTrack > 0) {
            if (const qd_id nt = addTrack(m_seq, true)) drop.video = nt;
        } else if (drop.newTrack < 0) {
            if (const qd_id nt = addTrack(m_seq, false)) drop.audio = nt;
        }
        // Fallback track IDs if drop came from an OS drop with empty target tracks
        for (const auto& t : m_tracks) {
            if (!drop.video && t.video) drop.video = t.id;
            if (!drop.audio && !t.video) drop.audio = t.id;
        }
        double at = std::max(0.0, drop.at);
        const auto put = insert ? qd_edit_insert : qd_edit_overwrite;
        for (const MediaView& md : list) {
            const double len = md.duration > 0 ? md.duration : stillLen;
            qd_id ids[8];
            const qd_id v = md.hasVideo ? drop.video : 0;
            const qd_id a = md.hasAudio ? drop.audio : 0;
            if (!v && !a) continue;
            const int n = put(m_project, m_seq, md.path.c_str(), md.in, md.in + len, at, v, a, ids, 8);
            if (n < 0) {
                anyFailed = true;
                continue;
            }
            if (md.sub && md.held) qd_clips_keep_within(m_project, m_seq, ids, n, md.in, md.in + len);
            at += len;
        }
    }
    if (anyFailed) m_host.ask(insert ? "Insert" : "Overwrite", "The clip was not placed:\n" + std::string(qd_last_error()), 1);
    edited();
}

void Editor::carryMedia(int i, const Mouse& m0) {
    pickMedia(i, m0.mods);
    m_pickedSequence = 0;
    if (m_selectedMedia < 0) return;
    m_focus = "project";
    takeHold("media:" + std::to_string(i), m0);
    // Dragging an item onto the timeline places it there (Overwrite on the track under the pointer).
    startDrag(
        [this, i, m0](const Mouse& mm) {
            if (std::hypot(mm.x - m0.x, mm.y - m0.y) > 4 && m_carried != Carried::Media) {
                m_carried = Carried::Media;
                const auto picked = pickedMedia();
                if (picked.size() > 1) {
                    m_carriedName = std::to_string(picked.size()) + " clips";
                    m_carriedIcon = "film";
                } else if (i >= 0 && i < int(m_media.size())) {
                    m_carriedName = m_media[std::size_t(i)].name;
                    m_carriedIcon = m_media[std::size_t(i)].hasVideo ? "film" : "wave-audio";
                }
            }
            if (m_carried == Carried::Media) (void)mediaDrop(m_selectedMedia, m_mouse);  // for the line where it snaps
        },
        [this, i, m0](const Mouse& seen) {
            const Mouse mm = m_mouse;  // the timeline is never mirrored; the list the file came from may be
            if (m_carried != Carried::Media) {  // a plain click on one of several leaves that one
                if (!(m0.mods & (ModCtrl | ModShift)) && i < int(m_media.size())) m_picked = {m_media[std::size_t(i)].id};
                return;
            }
            m_carried = Carried::None;
            m_carriedName.clear();
            m_carriedIcon.clear();
            m_snapLine.reset();
            if (i >= int(m_media.size())) return;
            for (const auto& place : m_binPlaces)  // onto a bin: into it
                if (here("project") && inside(place.second, seen.x, seen.y)) {
                    std::vector<qd_id> ids;
                    for (const int k : pickedMedia()) ids.push_back(m_media[std::size_t(k)].id);
                    if (qd_panel_move(m_project, ids.data(), int(ids.size()), place.first) != 1) m_host.ask("Move to Bin", qd_last_error(), 1);
                    edited();
                    return;
                }
            if (m_freeView && here("project") && inside(m_projectArea, seen.x, seen.y)) {  // laid down where it was let go, the others by as much
                const float tw = S::tileW * m_tileZoom, th = S::tileH * m_tileZoom;
                std::vector<qd_id> ids;
                std::vector<float> xs, ys;
                for (const int k : pickedMedia()) {
                    const MediaView& m = m_media[std::size_t(k)];
                    float px = -1, py = -1;
                    for (const auto& h : m_hits)
                        if (h.id == "media:" + std::to_string(k)) px = h.r.x - m_projectArea.x - 11, py = h.r.y - m_projectArea.y - 10 + m_projectScroll;
                    if (px < 0 && m.x >= 0) px = m.x * tw, py = m.y * th;
                    ids.push_back(m.id);
                    xs.push_back(std::max(0.f, px + seen.x - m0.x) / tw);
                    ys.push_back(std::max(0.f, py + seen.y - m0.y) / th);
                }
                if (qd_panel_place(m_project, ids.data(), xs.data(), ys.data(), int(ids.size())) == 1) edited();
                return;
            }
            if (here("source") && inside(m_srcDropArea, mm.x, mm.y)) {  // Premiere: drop onto Source Monitor to load it
                openInSource(i);
                return;
            }
            std::vector<int> items = pickedMedia();
            if (items.empty()) items.push_back(i);
            if (!m_seq && here("timeline") && inside(m_tlDropArea, mm.x, mm.y)) {  // Premiere: drop onto empty timeline creates sequence
                createSequenceForMedia(items);
                return;
            }
            const bool inTimelineDrop = here("timeline") && mm.x >= m_tlArea.x && mm.x < m_tlArea.right() &&
                                        mm.y >= m_tlArea.y - 18.f && mm.y < m_tlArea.bottom();
            if (!inTimelineDrop) return;
            const MediaView md = m_media[std::size_t(i)];
            if (mm.mods & ModAlt) {  // Replace edit (board ReplaceEdit-ColorMatte): Alt + drop onto a clip
                for (const auto& c : m_clips) {
                    if (c.track >= m_tracks.size()) continue;  // a clip whose track outlived it is not drawn or hit
                    const TrackView& t = m_tracks[c.track];
                    if (onTrack(t, mm.y) && mm.x >= timeToX(c.start) && mm.x < timeToX(c.start + c.duration)) {
                        if (qd_clip_replace_source(m_project, m_seq, c.id, md.path.c_str(), md.in) != 1)
                            m_host.ask("Replace", "The clip was not replaced:\n" + std::string(qd_last_error()), 1);
                        edited();
                        return;
                    }
                }
            }
            const auto drop = mediaDrop(items.front(), mm);
            m_snapLine.reset();
            if (!drop) return;
            placeMediaOnTimeline(items, *drop, (mm.mods & ModCtrl) != 0);
        },
        Cursor::Arrow);
}

std::optional<Editor::Drop> Editor::timelineDropFor(bool hasVideo, bool hasAudio, double length, const Mouse& mm, double before) {
    m_snapLine.reset();
    if (!m_seq || !here("timeline") || mm.x < m_tlArea.x || mm.x >= m_tlArea.right() ||
        mm.y < m_tlArea.y - 18.f || mm.y >= m_tlArea.bottom())
        return std::nullopt;
    Drop d;
    bool hitVideo = false, hitAudio = false;
    float topVideoY = 1e9f, bottomAudioY = -1e9f;
    for (const auto& t : m_tracks) {
        const float y = m_tlTracks.y + t.y;
        if (t.video) topVideoY = std::min(topVideoY, y);
        else bottomAudioY = std::max(bottomAudioY, y + t.h);
        if (onTrack(t, mm.y)) {
            if (t.video) { d.video = t.id; hitVideo = true; }
            else { d.audio = t.id; hitAudio = true; }
        }
    }
    if (hasVideo && !hitVideo && topVideoY < 1e8f && mm.y >= m_tlArea.y - 18.f && mm.y < topVideoY)
        d.newTrack = 1;
    else if (hasAudio && !hitAudio && mm.y >= m_audioLanes.y && mm.y < m_audioLanes.bottom() && bottomAudioY > -1e8f && mm.y >= bottomAudioY)
        d.newTrack = -1;
    else if (mm.y < m_tlArea.y)
        return std::nullopt;
    for (const auto& t : m_tracks) {  // the other half goes to the first track of its kind
        if (!d.video && t.video) d.video = t.id;
        if (!d.audio && !t.video) d.audio = t.id;
    }
    if (!hasVideo) d.video = 0;
    if (!hasAudio) d.audio = 0;
    d.at = std::max(0.0, xToTime(mm.x) - before);
    d.length = length;
    double s = 0;
    if (m_snap && qd_snap(m_project, m_seq, d.at, 8 / m_pxPerSec, m_position, 0, &s) == 1) m_snapLine = d.at = s;
    return d;
}

// A thing is carried by the spot it was taken by: a third of the way along its picture stays a third of the way along it.
void Editor::takeHold(const std::string& id, const Mouse& at) {
    m_heldX = m_heldY = 0.5f;  // a row of the list has no picture to speak of: by the middle
    if (m_listView && !m_freeView) return;
    const auto h = std::ranges::find(m_hits, id, &Hit::id);
    if (h == m_hits.end() || h->r.w <= 0) return;
    m_heldX = std::clamp((at.x - h->r.x) / h->r.w, 0.f, 1.f);
    if (m_rtl) m_heldX = 1 - m_heldX;
    m_heldY = std::clamp((at.y - h->r.y) / std::max(1.f, S::tileH * m_tileZoom), 0.f, 1.f);
}

// Never more than the picture in the hand was wide, so that the start of a long clip stays in sight.
double Editor::heldBefore(double length) const {
    return std::min(length, kCarriedWide / std::max(1e-6, m_pxPerSec)) * m_heldX;
}

std::optional<Editor::Drop> Editor::mediaDrop(int item, const Mouse& mm) {
    if (item < 0 || item >= int(m_media.size())) return std::nullopt;
    const MediaView& md = m_media[std::size_t(item)];
    const double len = md.duration > 0 ? md.duration : std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str()));
    double first = len;  // of several the first is the one in the hand
    if (const auto all = pickedMedia(); !all.empty())
        if (const double d = m_media[std::size_t(all.front())].duration; d > 0) first = d;
    return timelineDropFor(md.hasVideo, md.hasAudio, len, mm, heldBefore(first));
}

std::optional<Editor::Drop> Editor::sourceDrop(int mode, const Mouse& mm) {
    if (m_src.path.empty() || m_src.offline) return std::nullopt;
    const bool wantV = mode != 2 && m_src.hasVideo;
    const bool wantA = mode != 1 && m_src.hasAudio;
    if (!wantV && !wantA) return std::nullopt;
    const double in = m_src.in >= 0 ? m_src.in : 0;
    const double out = m_src.out > in ? m_src.out : m_src.duration;
    return timelineDropFor(wantV, wantA, std::max(0.04, out - in), mm, heldBefore(std::max(0.04, out - in)));
}

void Editor::carrySource(int mode, const Mouse& m0) {
    if (m_src.path.empty() || m_src.offline || m_opening) return;
    const Carried kind = mode == 1 ? Carried::SourceVideo : mode == 2 ? Carried::SourceAudio : Carried::SourceBoth;
    m_heldX = m_heldY = 0.5f;
    startDrag(
        [this, mode, kind, m0](const Mouse& mm) {
            if (std::hypot(mm.x - m0.x, mm.y - m0.y) > 4 && m_carried != kind) {
                m_carried = kind;
                m_carriedIcon = mode == 2 ? "wave-audio" : "film";
                m_carriedName = m_src.name + (mode == 1 ? " (Video)" : mode == 2 ? " (Audio)" : "");
            }
            if (m_carried == kind) (void)sourceDrop(mode, m_mouse);
        },
        [this, mode, kind](const Mouse&) {
            const Mouse mm = m_mouse;
            if (m_carried != kind) return;
            m_carried = Carried::None;
            m_carriedName.clear();
            m_carriedIcon.clear();
            m_snapLine.reset();
            if (!m_project || m_src.path.empty() || m_src.offline) return;
            const bool wantV = mode != 2 && m_src.hasVideo;
            const bool wantA = mode != 1 && m_src.hasAudio;
            if (!wantV && !wantA) return;
            const double in = m_src.in >= 0 ? m_src.in : 0;
            const double out = m_src.out > in ? m_src.out : m_src.duration;
            if (!m_seq && here("timeline") && inside(m_tlDropArea, mm.x, mm.y)) {
                const auto [num, den] = rateOf(m_src.fps > 0 ? m_src.fps : m_fps);
                const int w = m_src.wide > 0 ? m_src.wide : 1920, h = m_src.high > 0 ? m_src.high : 1080;
                const std::string path = m_src.path, name = m_src.name;
                const double base = m_src.base;
                const qd_id before = m_seq;
                createSequence(name, w, h, num, den);
                if (m_seq == before || !m_seq) return;
                qd_id v = 0, a = 0;
                for (const TrackView& t : m_tracks) {
                    if (t.label == "V1") v = t.id;
                    if (t.label == "A1") a = t.id;
                }
                qd_id ids[8];
                qd_edit_overwrite(m_project, m_seq, path.c_str(), base + in, base + out, 0, wantV ? v : 0, wantA ? a : 0, ids, 8);
                edited();
                return;
            }
            const auto drop = sourceDrop(mode, mm);
            m_snapLine.reset();
            if (!drop) return;
            Drop d = *drop;
            const bool insert = (mm.mods & ModCtrl) != 0;
            int n = 0;
            {
                Step step(*this);
                if (d.newTrack > 0) { if (const qd_id nt = addTrack(m_seq, true)) d.video = nt; }
                else if (d.newTrack < 0) { if (const qd_id nt = addTrack(m_seq, false)) d.audio = nt; }
                qd_id ids[8];
                const auto put = insert ? qd_edit_insert : qd_edit_overwrite;
                n = put(m_project, m_seq, m_src.path.c_str(), m_src.base + in, m_src.base + out, d.at, wantV ? d.video : 0, wantA ? d.audio : 0, ids, 8);
            }
            if (n < 0) m_host.ask(insert ? "Insert" : "Overwrite", "The clip was not placed:\n" + std::string(qd_last_error()), 1);
            edited();
        },
        Cursor::Arrow);
}

void Editor::paintProjectEmpty(const Rect& area) {
    // Board States: the empty Project panel.
    text("Import media to start", {area.x, area.y + 44, area.w, 18}, 13, C::textStrong, 600, 1);
    text("Drag files here, or use File › Import. Proxies and transcripts are made in the background.",
         {area.x + 12, area.y + 68, area.w - 24, 16}, 12, C::textMuted, 400, 1);
    const float bw = measure("Import…", 12, 600) + 32, mw = measure("Media Browser", 12) + 32;
    const float bx = std::round(area.x + (area.w - (bw + 8 + mw)) / 2);
    const Rect imp{bx, area.y + 104, bw, 24}, mb{bx + bw + 8, area.y + 104, mw, 24};
    m_c->fillRoundRect(imp, 12, T(lit("prj:empty-import", rgb(0xF5B366), C::accent)));
    text("Import…", {imp.x, imp.y + 4, imp.w, 15}, 12, C::onAccent, 600, 1);
    hit(imp, "prj:empty-import").down = [this](const Mouse&) { importDialog(); };
    m_c->fillRoundRect(mb, 12, T(lit("prj:empty-browser", C::controlRaised, C::control)));
    text("Media Browser", {mb.x, mb.y + 4, mb.w, 15}, 12, C::textStrong, 400, 1);
    hit(mb, "prj:empty-browser").down = [this](const Mouse&) { command("Media Browser"); };
}

void Editor::paintProjectNoResults(const Rect& area) {
    // Board States: a search with no match. The panel searches every bin already, so the link clears the filter.
    // The words are set apart (U+2068, U+2069), so Arabic ones in an English line, and the other way round, stay whole.
    ownText((m_arabic ? "لا توجد نتائج لـ «\u2068" : "No results for “\u2068") + m_search + (m_arabic ? "\u2069»" : "\u2069”"), {area.x, area.y + 40, area.w, 18}, 13, C::textStrong, 600, 1);
    text("Check the spelling, or search all bins.", {area.x + 12, area.y + 64, area.w - 24, 16}, 12, C::textMuted, 400, 1);
    const float w = measure("Search all bins", 12) + 24;
    const Rect all{std::round(area.x + (area.w - w) / 2), area.y + 92, w, 24};
    hoverGround("prj:search-all", all, 12, C::hoverFill);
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
    m_focus = "project";
    itemRows(items, "item:");
    bind(items);
    for (auto& it : items) {
        if (it.label.rfind("Open in Source", 0) == 0 || it.label == "Open in Source Monitor") { it.command = "src"; it.enabled = true; }
        if (it.label == "Clear" || it.label == "Delete") { it.command = "remove-item"; it.enabled = true; }
        if (it.label == "Insert" || it.label == "Overwrite") it.enabled = true;
    }
    const std::string c = menu(items, x, y);
    if (c == "src") openInSource(item);
    else if (c == "remove-item") clearProjectChoice();
    else if (c == "Insert" || c == "Overwrite") {
        openInSource(item);
        command(c);
    } else command(c);
}

// ---------------------------------------------------------------- Timeline (Main, C-TrackHeader, C-Ruler, C-Clip)
void Editor::paintTimeline(const Rect& b) {
    m_tlDropArea = b;
    if (!m_project || m_seq == 0) {
        // Board States: an empty timeline, with the dashed amber area a clip is dropped in to make a sequence.
        const Rect drop{b.x + 12, b.y + 12, b.w - 24, b.h - 24};
        const bool dropping = (m_carried == Carried::Media || m_carried == Carried::SourceBoth ||
                               m_carried == Carried::SourceVideo || m_carried == Carried::SourceAudio) &&
                              here("timeline") && inside(b, m_mouse.x, m_mouse.y);
        if (dropping) {
            const Color a = T(C::accent);
            m_c->fillRoundRect(drop, 4, Color{(a.rgba & 0xFFFFFF00u) | 0x22u});
        }
        const Color dash = T(dropping ? C::accent : C::accentSoft);
        for (float x = drop.x; x < drop.right(); x += 10) {
            const float w = std::min(6.f, drop.right() - x);
            m_c->fillRect({x, drop.y, w, dropping ? 2.f : 1.f}, dash);
            m_c->fillRect({x, drop.bottom() - (dropping ? 2.f : 1.f), w, dropping ? 2.f : 1.f}, dash);
        }
        for (float y = drop.y; y < drop.bottom(); y += 10) {
            const float h = std::min(6.f, drop.bottom() - y);
            m_c->fillRect({drop.x, y, dropping ? 2.f : 1.f, h}, dash);
            m_c->fillRect({drop.right() - (dropping ? 2.f : 1.f), y, dropping ? 2.f : 1.f, h}, dash);
        }
        text("Drop media here to create a sequence", {b.x, b.y + b.h / 2 - 18, b.w, 18}, 13, dropping ? C::accent : C::textStrong, 600, 1);
        text("The sequence takes the frame size and rate of the first clip.", {b.x, b.y + b.h / 2 + 4, b.w, 16}, 12, C::textMuted, 400, 1);
        hit(drop, "tl:drop").dbl = [this](const Mouse&) { importDialog(); };
        return;
    }
    // Timecode (15 px amber) and the timeline's toggles (23 x 22, #3A3A3A when on).
    (void)timeCell("tl:time", b.x + S::stripInset, b.y + 11, 15, shownTime(m_position), m_position, m_duration, m_fps, [this](double t) { seek(t); });
    const float tx = b.x + S::stripInset, ty = b.y + 25;
    const auto place = [tx, ty](int i) { return Rect{tx + float(i) * (S::control + S::controlGap), ty, S::control, S::control}; };
    const auto says = [this](const char* tip, const char* keys, const char* why = "") {
        m_nextHits.back().tip = shownText(tip);
        m_nextHits.back().tipKeys = keys;
        m_nextHits.back().tipWhy = shownText(why);
    };
    iconButton("tl:nest", "insert", place(0), S::smallIcon, m_nestDrops ? C::textStrong : C::textMuted, [this] { m_nestDrops = !m_nestDrops; m_host.invalidate(); }, m_nestDrops, C::controlRaised);
    says(m_nestDrops ? "Sequences go in as one clip" : "Sequences go in as their clips", "");
    iconButton("tl:snap", "snap", place(1), S::smallIcon, m_snap ? C::textStrong : C::textMuted, [this] { command("Snap in Timeline"); }, m_snap, C::controlRaised);
    says("Snap in Timeline", "S");
    iconButton("tl:link", "link", place(2), S::smallIcon, m_linked ? C::textStrong : C::textMuted, [this] { command("Linked Selection"); }, m_linked, C::controlRaised);
    says("Linked Selection", "");
    const bool follows = shows("Selection Follows Playhead", false);
    iconButton("tl:follow", "follow-playhead", place(3), S::smallIcon, follows ? C::textStrong : C::textMuted, [this] { command("Selection Follows Playhead"); }, follows, C::controlRaised);
    says("Selection Follows Playhead", "");
    iconButton("tl:marker", "marker2", place(4), S::smallIcon, C::textMuted, [this] { addMarker(); });
    says("Add Marker", "M");
    iconButton("tl:settings", "wrench", place(5), S::smallIcon, C::textMuted, [this, r = place(5)] { timelineView(r.x, r.bottom() + 4); });
    says("Timeline display settings", "");
    // Areas: the headers; ruler to y + 54; tracks under it; scrollbars right (14) and bottom (12).
    const float hx = b.x + S::trackHeaders();
    const Rect ruler{hx, b.y, b.right() - S::vScroll - hx, 54};
    const Rect tracks{b.x, b.y + 55, b.w - S::vScroll, b.h - 55 - S::hScroll - 2};
    m_tlArea = {hx, tracks.y, ruler.w, tracks.h};
    stepView();
    // A view that stands, or goes along with the playhead, begins on a whole pixel: all the clips then move by the same
    // number of pixels, instead of each rounding for itself and trembling against its neighbour.
    if (!m_view.on()) m_scrollSec = std::max(0.0, std::round(m_scrollSec * m_pxPerSec * m_c->scale().factor()) / m_c->scale().factor() / m_pxPerSec);
    // Ruler: a labelled mark every N s (labels at least 110 px apart), nine small marks between.
    double stepSec = 1;
    for (double s : {1 / m_fps, 5 / m_fps, 10 / m_fps, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0})
        if ((stepSec = s) * m_pxPerSec >= (shows("Show Audio Time Units", false) ? 130 : 110)) break;  // samples take more room
    m_c->pushClip(ruler);
    for (double t = std::floor(m_scrollSec / stepSec) * stepSec; timeToX(t) < ruler.right(); t += stepSec) {
        const float x = float(timeToX(t));
        m_c->fillRect({x, b.y + 42, 1, 9}, T(C::rulerMajor));
        for (int k = 1; k < 10; ++k) m_c->fillRect({float(timeToX(t + stepSec * k / 10)), b.y + 47, 1, 4}, T(C::rulerMinor));
        text(shownTime(t), {x - 60, b.y + 17, 120, 11}, 9.5f, C::textMuted, 400, 1, true);  // over its mark
    }
    // Render bar (3 px): cached across frames over a padded time window so scrolling and playback do not parse JSON every paint.
    {
        const double visFrom = m_scrollSec, visTo = xToTime(ruler.right());
        const auto now = std::chrono::steady_clock::now();
        const bool stale = m_renderBarRev != m_uiRevision || m_renderBarSeq != m_seq ||
                           visFrom < m_renderBarFrom || visTo > m_renderBarTo ||
                           (m_rendering && now - m_renderBarAt > std::chrono::milliseconds(150));
        if (stale) {
            const double pad = std::max(5.0, visTo - visFrom);
            m_renderBarFrom = std::max(0.0, visFrom - pad);
            m_renderBarTo = visTo + pad;
            m_renderBarRev = m_uiRevision;
            m_renderBarSeq = m_seq;
            m_renderBarAt = now;
            m_renderBar.clear();
            const auto parsed = Json::parse(qd_render_bar_json(m_project, m_seq, m_renderBarFrom, m_renderBarTo));
            if (parsed && parsed.value().isArray()) {
                for (const auto& run : parsed.value().asArray()) {
                    const std::string st = run.at("state").asString();
                    if (st == "none") continue;
                    const int code = st == "green" ? 1 : st == "red" ? 3 : 2;
                    m_renderBar.push_back({run.at("start").asNumber(), run.at("end").asNumber(), code});
                }
            }
        }
        for (const auto& run : m_renderBar) {
            if (run.end < visFrom || run.start > visTo) continue;
            const Color c = run.state == 1 ? C::renderGreen : run.state == 3 ? C::renderRed : C::renderYellow;
            const float a = float(timeToX(run.start)), z = float(timeToX(run.end));
            m_c->fillRect({a, b.y + 51, z - a, 3}, T(c));
        }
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
            const bool snaps = (mm.mods & ModShift) || (m_snap && prefBool("Timeline", "Snap playhead in Timeline when Snap is enabled", false));
            if (snaps && qd_snap(m_project, m_seq, at, 10 / m_pxPerSec, -1, 0, &s) == 1) m_snapLine = at = s;
            scrubTo(at, true);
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
        if ((mods & ModAlt) && m_mouse.x < m_tlArea.x) {  // over the headers: the track under the pointer grows or shrinks
            for (const TrackView& t : m_tracks)
                if (const float at = m_mouse.y - m_tlTracks.y; at >= t.y && at < t.y + t.h) {
                    float& high = trackHeight(t);
                    high = std::clamp(high * std::pow(1.15f, n), 0.6f, 6.f);
                    keepTrackHeights();
                    break;
                }
            m_host.invalidate();
        } else if (mods & ModAlt) zoomAbout(zoomGoal() * std::pow(1.25, double(n)), xToTime(m_mouse.x));
        else if (((mods & ModCtrl) != 0) != (prefString("Timeline", "Mouse scrolling", "Horizontal") == "Vertical")) scrollTracks(m_mouse.y < m_audioLanes.y, n * 40);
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
        const auto own = m_trackHeights.find(t.id);
        t.h = std::round(std::max(24.f, S::trackHeight * (own != m_trackHeights.end() ? own->second : t.video ? m_videoHeight : m_audioHeight)));
        tall[t.video] += t.h + 1;
    }
    tall[0] += kMixRow + 1;  // under the last sound track, what they end in
    constexpr float kAbove = 22;  // over the last picture track, where a clip is dropped to make another one
    // The line between them: where the person put it, or low enough for the picture tracks while the sound keeps a share.
    const float share = m_split >= 0 ? m_split * tracks.h : std::min(tall[1], std::max(tracks.h * 0.35f, tracks.h - tall[0] - S::trackLine));
    const float line = std::round(std::clamp(share, std::min(24.f, tracks.h), std::max(24.f, tracks.h - 26)));
    m_videoLanes = {tracks.x, tracks.y, tracks.w, line};
    m_audioLanes = {tracks.x, tracks.y + line + S::trackLine, tracks.w, std::max(0.f, tracks.h - line - S::trackLine)};
    m_trackScrollMax = tall[1] > line ? tall[1] + kAbove - line : 0;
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
    const float mixY = tracks.y + ay;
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
        if (t.colour) {  // the track's colour: a band at the edge of its header, and the whole lane when asked for
            const Color own = kLabels[std::size_t(std::min<int>(t.colour, int(std::size(kLabels))) - 1)].clip;
            m_c->fillRect({b.x, ry, 5, t.h}, T(own));
            m_c->fillRect({b.x + 5, ry, S::trackHeaders() - 5, t.h}, Color{(T(own).rgba & 0xFFFFFF00u) | 0x26u});
            if (shows("Fill Tracks", false)) m_c->fillRect(lane, Color{(T(own).rgba & 0xFFFFFF00u) | 0x40u});
        }
        m_c->fillRect({b.x, ry + t.h, tracks.w, 1}, T(C::trackLine));
        const float cy = ry + t.h / 2;
        // The header itself lies under its buttons and its name, so each of those answers first.
        auto& hd = hit(head, "trk:head:" + t.label);
        hd.right = [this, ti](const Mouse& m) { trackMenu(ti, m.x, m.y); };
        hd.dbl = [this, id = t.id, open = t.h > S::trackHeight * 1.2f](const Mouse&) {  // small, or open enough to read
            for (const TrackView& one : m_tracks)
                if (one.id == id) trackHeight(one) = open ? 0.6f : 2.f;
            keepTrackHeights();
        };
        hd.wheel = rh.wheel;
        // Source patch (the Source clip's picture and sound go here, and are dragged to another track), lock, the track's
        // target button, its toggles.
        const std::size_t patched = patchTrack(t.video);
        if (headerShows("Source Patch") && !m_src.path.empty() && (patched < m_tracks.size() ? patched == ti : t.label == "V1" || t.label == "A1")) {
            const Rect patch{b.x + S::headerStep(0) + 2, ry, S::control, t.h};
            const bool on = m_patch[t.video ? 0 : 1];
            if (on) m_c->fillRoundRect(patch, 3, T(C::accent));
            text(t.video ? "V1" : "A1", {patch.x, cy - 6.5f, patch.w, 13}, 10.5f, on ? C::onAccent : C::textOff, on ? 600 : 400, 1, true);
            auto& ph = hit(patch, std::string("trk:patch:") + (t.video ? "V1" : "A1"));
            ph.tip = shownText(t.video ? "Source video goes here" : "Source audio goes here");
            ph.down = [this, video = t.video, y0 = tracks.y](const Mouse& m) {
                const auto moved = std::make_shared<bool>(false);
                startDrag([this, video, y0, moved, from = m.y](const Mouse& mm) {
                    if (!*moved && std::fabs(mm.y - from) < 4) return;
                    *moved = true;
                    for (const TrackView& at : m_tracks)
                        if (at.video == video && mm.y - y0 >= at.y && mm.y - y0 < at.y + at.h) m_patchTo[video ? 0 : 1] = at.id;
                }, [this, video, moved](const Mouse&) {
                    if (!*moved) command(video ? "Toggle All Source Video" : "Toggle All Source Audio");
                }, Cursor::SizeNS);
            };
        }
        // One row of buttons in the middle; two when the track is open; three when there is height for the keyframes.
        const int rows = t.h >= 64 ? 3 : t.h >= 50 ? 2 : 1;
        const auto line = [&](int row) { return cy + (float(row) - float(rows - 1) / 2) * 20; };
        const auto step = [&](int i) { return Rect{b.x + S::headerStep(i), (i > 2 ? line(0) : cy) - (rows > 1 ? 10 : S::control / 2), S::control, rows > 1 ? 20 : S::control}; };
        if (headerShows("Toggle Track Lock")) iconButton("trk:lock:" + t.label, t.locked ? "lock" : "unlock", step(1), S::smallIcon, t.locked ? C::accent : C::textMuted,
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
        th.down = [this, ti](const Mouse& m) {
            const bool on = !m_tracks[ti].target;
            for (std::size_t i = 0; i < m_tracks.size(); ++i)
                if (i == ti || ((m.mods & ModShift) && m_tracks[i].video == m_tracks[ti].video)) m_tracks[i].target = on;
        };
        if (rows > 1) {  // an open track says its name under its buttons, and a tall one steps through its keyframes
            const std::string name = t.name.empty() ? shownText(t.video ? "Video" : "Audio") + " " + t.label.substr(1) : t.name;
            const Rect nr{b.x + S::headerStep(3) + 5, line(1) - 8, S::trackHeaders() - S::headerStep(3) - 12, 16};
            text(name, nr, 11.5f, C::text);
            auto& nh = hit({nr.x - 3, nr.y, std::min(nr.w, measure(name, 11.5f) + 8), nr.h}, "trk:name:" + t.label);
            nh.tip = "Double-click to rename";
            nh.down = [](const Mouse&) {};
            nh.dbl = [this, id = t.id, name](const Mouse&) {
                askText("Rename Track", name, [this, id](const std::string& n) {
                    if (!n.empty() && qd_track_rename(m_project, m_seq, id, n.c_str()) == 1) edited();
                });
            };
        }
        if (rows > 2 && headerShows("Keyframe Navigator")) paintTrackKeys(ti, b.x, line(2));
        const auto sync = [this, ti] {
            qd_track_set(m_project, m_seq, m_tracks[ti].id, "syncLocked", m_tracks[ti].synced ? 0 : 1);
            edited();
        };
        if (t.video) {
            if (headerShows("Toggle Sync Lock")) {
                iconButton("trk:sync:" + t.label, "film", step(3), S::smallIcon, t.synced ? C::textMuted : C::textOff, sync);
                says(t.synced ? "Sync lock: on" : "Sync lock: off", "");
            }
            if (headerShows("Toggle Track Output"))
                iconButton("trk:eye:" + t.label, t.muted ? "eye-off" : "eye", step(4), S::smallIcon, t.muted ? C::textOff : C::textMuted,
                       [this, ti] {
                           qd_track_set(m_project, m_seq, m_tracks[ti].id, "muted", m_tracks[ti].muted ? 0 : 1);
                           edited();
                       });
        } else {
            if (headerShows("Toggle Sync Lock")) {
                iconButton("trk:sync:" + t.label, "film", step(3), S::smallIcon, t.synced ? C::textMuted : C::textOff, sync);
                says(t.synced ? "Sync lock: on" : "Sync lock: off", "");
            }
            const Rect mb = step(4), sb = step(5);
            if (headerShows("Toggle Track Output")) {
                if (t.muted) m_c->fillRoundRect(mb, 3, T(C::accent));
                text("M", mb, 10, t.muted ? C::onAccent : C::textMuted, 600, 1);
                hit(mb, "trk:mute:" + t.label).down = [this, ti](const Mouse&) {
                    qd_track_set(m_project, m_seq, m_tracks[ti].id, "muted", m_tracks[ti].muted ? 0 : 1);
                    edited();
                };
            }
            if (headerShows("Solo Track")) {
                if (t.solo) m_c->fillRoundRect(sb, 3, T(C::peak));
                text("S", sb, 10, t.solo ? C::onAccent : C::textMuted, 600, 1);
                hit(sb, "trk:solo:" + t.label).down = [this, ti](const Mouse&) {
                    m_tracks[ti].solo = !m_tracks[ti].solo;
                    qd_track_set(m_project, m_seq, m_tracks[ti].id, "solo", m_tracks[ti].solo ? 1 : 0);
                    edited();
                };
            }
            const bool recording = m_voice && m_voice->track == t.id;
            if (recording || headerShows("Voice-Over Record")) {
                if (recording) m_c->fillRoundRect(step(6), 4, rgb(0xC93A34));
                iconButton("trk:mic:" + t.label, "mic", step(6), S::smallIcon, recording ? C::white : C::textMuted, [this, ti] { m_voice ? finishVoice(true) : startVoice(ti); });
                says(recording ? "Stop recording" : "Record a voice-over", "");
            }
        }
    }
    if (!pictures) paintMixRow({b.x, mixY, tracks.w, kMixRow});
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
    const bool softer = prefBool("Appearance", "Reduce Contrast", false);
    struct SoundBadge { std::string id; qd_id clip; Rect r; };
    std::vector<SoundBadge> soundBadges;
    // What the clips' files are, looked up once: asking the whole project for every clip drawn cost clips times files.
    struct Facts { bool soundOnly = false, both = false, offline = false; double length = 0; };
    std::unordered_map<std::string_view, Facts> files;
    files.reserve(m_media.size());
    for (const auto& m : m_media) {
        Facts& f = files[m.path];
        f.soundOnly = f.soundOnly || !m.hasVideo;
        f.both = f.both || (m.hasVideo && m.hasAudio);
        f.offline = f.offline || !m.online;
        if (!m.still) f.length = m.duration;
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
        const auto known = files.find(c.media);
        const Facts file = known != files.end() ? known->second : Facts{};
        const bool offline = file.offline;
        // board ClipTypes: offline clips are #5A2224 with #F2A0A0 names; a clip that is not seen or heard is drawn at 40 %
        const auto dim = [this, runs = plays(c), shadow](Color col) {
            col = T(col);
            if (shadow) return Color{(col.rgba & 0xFFFFFF00u) | std::uint32_t(std::lround(col.a() * 0.72f))};
            return runs ? col : Color{(col.rgba & 0xFFFFFF00u) | std::uint32_t(std::lround(col.a() * 0.4f))};
        };
        const Color label = offline ? rgb(0x5A2224) : clipLabel(c);
        // A sound clip is its label's colour made dark, and its waveform the same colour made light: whatever the label,
        // the sound stands out of the clip.
        const cliplook::Look look = offline ? cliplook::Look{label, shade(label, 0.42f), rgb(0xF2A0A0)}
                                    : t.video ? cliplook::picture(label) : cliplook::sound(label, softer);
        const Color fill = look.fill;
        if (shadow) m_c->fillRoundRect(r, 2, rgba(0x0A0A0A99));
        m_c->fillRoundRect(r, 2, dim(fill));
        const bool expanded = t.h >= S::trackHeight;
        if (t.video && expanded && !shadow && !offline) paintPictures(c, {r.x, r.y + 14, r.w, r.h - 14});
        if (!t.video && expanded) {
            const Rect wave{r.x, r.y + 13, r.w, r.h - 13};
            if (shows("Show Audio Waveforms")) paintWaveform(c, wave, dim(look.wave));
            if (!c.pieces.empty()) paintSeams(c, wave, dim(look.name));
        }
        std::string name = (t.video ? shows("Show Video Names") : shows("Show Audio Names", false)) ? c.name : std::string();
        if (!name.empty() && file.both) name += t.video ? " [V]" : " [A]";  // one half of a file that has both
        if (shows("Show Clip Durations", false) && r.w > 110) name += (name.empty() ? "" : "  ") + timecode(c.duration, m_fps);
        if (!c.pieces.empty() && !name.empty()) name += " · " + shownText("Remixed") + " " + timecode(c.duration, m_fps);
        if (std::fabs(c.speed - 1.0) > 1e-9 || c.reverse) {  // "Drone_Nile_02.mov [150%]", reversed "[-100%]"
            char pct[32];
            std::snprintf(pct, sizeof pct, " [%s%g%%]", c.reverse ? "-" : "", std::round(c.speed * 10000.0) / 100.0);
            name += pct;
        }
        if (c.remapped && t.video) name += " · Time Remapping ▾";
        const Color nameColor = look.name;
        const bool badge = r.w > 30 && shows("Show FX Badges");
        ownText(name, {r.x + 6, expanded ? r.y + 1 : r.y + (r.h - 13) / 2, std::max(0.f, r.w - (badge ? t.video ? 28 : 46 : 12)), 13},
             t.video ? 11.f : 10.5f, dim(nameColor));
        if (offline && r.w > 40) icon("warn", {r.right() - 34, r.y + 2, 12, 12}, rgb(0xF2A0A0));
        if (!offline && !c.media.empty() && m_proxiesOn && r.w > 90 && shows("Show Proxy Badges") && proxyFor(c.media)) {  // "PROXY" while a proxy plays
            const Rect badge{r.right() - 61, r.y + 2, 39, 12};
            m_c->fillRoundRect(badge, 2, rgba(0x000000AA));
            text("PROXY", {badge.x + 4, badge.y, 35, 12}, 9.5f, C::accent);
        }
        if (badge) {
            // Always there: faint while the clip is as it came, as clear as its name once something was put on it or changed.
            const Color ink = dim(nameColor);
            if (!shadow && r.right() - 18 > m_tlArea.x) soundBadges.push_back({"tl:fx:" + std::to_string(c.id), c.id, {r.right() - 19, r.y, 16, 15}});
            icon("fx-clip", {r.right() - 18, r.y + 1, 13, 13}, c.fx || c.changed ? ink : Color{(ink.rgba & 0xFFFFFF00u) | std::uint32_t(ink.a() * 2 / 5)});
        }
        if (badge && !t.video && expanded && r.w > 56 && shows("Show Audio Type Badges")) {  // what kind of sound it is; a press opens the panel that says it
            static constexpr const char* kOf[] = {"mic", "music", "bell", "waves"};
            const std::string id = "tl:sound:" + std::to_string(c.id);
            const Color ink = dim(nameColor);
            const Rect at{r.right() - 36, r.y + 1, 13, 13};
            icon(c.soundKind >= 0 && c.soundKind < 4 ? kOf[c.soundKind] : "wave-audio", at, c.soundKind >= 0 || hot(id) ? ink : Color{(ink.rgba & 0xFFFFFF00u) | std::uint32_t(ink.a() * 2 / 5)});
            if (!shadow && at.x > m_tlArea.x) soundBadges.push_back({id, c.id, {at.x - 2, at.y, 17, 14}});
        }
        if (const auto late = m_outOfSync.find(c.id); !shadow && late != m_outOfSync.end() && r.w > 60) {
            // How far it has moved against what it came with, on red (Premiere).
            const std::string by = (late->second > 0 ? "+" : "-") + timecode(std::fabs(late->second), m_fps);
            const float wide = measure(by, 9.5f, 400, true) + 8;
            const Rect tag{r.x + 3, r.y + (expanded ? 15.f : 2.f), std::min(wide, r.w - 6), 13};
            m_c->fillRoundRect(tag, 2, rgb(0xC93A34));
            text(by, {tag.x + 4, tag.y, tag.w - 4, 13}, 9.5f, C::white, 400, 0, true);
        }
        const bool sel = m_selected.count(c.id) > 0;
        if (shadow) {
            m_c->strokeRoundRect(r, 2, 1.5f, T(C::accent));
        } else if (sel) {
            m_c->fillRoundRect(r, 2, T(C::clipSelectedFill));
            m_c->strokeRoundRect({r.x + 1, r.y + 1, std::max(0.f, r.w - 2), r.h - 2}, 2, 2, T(C::white));
            if (r.w > 12) m_c->strokeRoundRect({r.x + 2.5f, r.y + 2.5f, r.w - 5, r.h - 5}, 1, 1, rgba(0x00000073));  // the white is read on a pale clip too
        } else {
            m_c->strokeRoundRect(r, 2, 1, T(C::clipRing));
        }
        if (!shadow && expanded) paintFades(c, lineArea(c));
        if (!shadow && hasSpeedLine(c)) paintSpeed(c, lineArea(c));
        if (!shadow && hasLine(c)) paintLine(c, lineArea(c));
        if (!shadow && !m_keyLines.empty() && m_keyLines.count(c.id)) paintKeyLine(c, lineArea(c));
        if (!shadow && r.w > 12) {  // a white quarter in the corner: the file has nothing before its first frame, or after its last
            const double length = file.length;
            const double end = c.sourceIn + c.duration * std::fabs(c.speed), close = 0.5 / std::max(1.0, m_fps);
            const bool first = length > 0 && c.sourceIn < close, last = length > 0 && end > length - close;
            if (c.reverse ? last : first) m_c->fillPolygon({{r.x, r.y}, {r.x + 6, r.y}, {r.x + 5.2f, r.y + 3}, {r.x + 3, r.y + 5.2f}, {r.x, r.y + 6}}, T(C::white));
            if (c.reverse ? first : last) m_c->fillPolygon({{r.right(), r.y}, {r.right() - 6, r.y}, {r.right() - 5.2f, r.y + 3}, {r.right() - 3, r.y + 5.2f}, {r.right(), r.y + 6}}, T(C::white));
        }
    }
    paintTransitions(pictures);
    m_c->popClip();
    }
    if (shows("Show Through Edits"))  // a cut with nothing missing: the two halves still run on
        for (const auto& [ti, at] : m_throughEdits) {
            if (ti >= m_tracks.size()) continue;
            const TrackView& t = m_tracks[ti];
            const float x = float(timeToX(at)), y0 = tracks.y + t.y;
            if (x < m_tlArea.x || x > m_tlArea.right() || t.h < 20) continue;
            if (std::ranges::any_of(m_transitions, [&](const TransitionView& mix) { return mix.track == ti && std::fabs(mix.cut - at) < 1e-3; })) continue;
            const Color ink = rgba(0xFFFFFFB0);
            m_c->fillPolygon({{x - 5, y0 + 4}, {x - 1, y0 + 8}, {x - 5, y0 + 12}}, ink);
            m_c->fillPolygon({{x + 6, y0 + 4}, {x + 2, y0 + 8}, {x + 6, y0 + 12}}, ink);
        }
    paintTimelineGesture(tracks);
    // The playhead: an amber line through the tracks, one pixel wide with a dark edge so that it reads on any clip.
    // On whole pixels, line and head together: between two pixels it would blur and sharpen by turns as it goes.
    const float px = m_c->onPixel(float(timeToX(m_position)));
    if (px >= m_tlArea.x - 0.5f && px <= m_tlArea.right()) {
        m_c->fillRect({px - 1, tracks.y, 3, tracks.h}, rgba(0x00000059));
        m_c->fillRect({px, tracks.y, 1, tracks.h}, T(C::accent));
    }
    m_c->popClip();
    m_c->popClip();
    // Playhead head on the ruler (11 x 16, pointing down).
    if (px >= m_tlArea.x - 0.5f && px <= m_tlArea.right()) {
        const float yb = b.y + 54;
        m_c->fillPolygon({{px - 5, yb - 16}, {px + 6, yb - 16}, {px + 6, yb - 6}, {px + 0.5f, yb}, {px - 5, yb - 6}}, T(C::accent));
        m_c->fillRect({px, yb - 4, 1, std::max(4.f, tracks.y - yb + 5)}, T(C::accent));
    }
    // Clip interaction: one hit for the whole lane area (tools decide).
    auto& ch = hit(m_tlArea, "tl:clips", Cursor::Arrow);
    ch.container = true;  // the track area is an area: a clip under the pointer is its own hit, empty space is nothing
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
        if (const auto mix = transitionUnder(m)) {
            transitionMenu(*mix, m.x, m.y);
            return;
        }
        if (const auto key = keyLineAt(m); key && key->point >= 0) {
            const auto c = std::ranges::find(m_clips, key->clip, &ClipView::id);
            const KeyLine* l = keyLineOf(*c);
            const auto& p = l->points[std::size_t(key->point)];
            const KeyAt own{key->clip, l->effect, l->prop, p.time};
            if (!keyChosen(own)) m_chosenKeys = {own};
            m_effectClip = key->clip;
            return keyframeMenu(own, key->start, p.kind, m.x, m.y);
        }
        if (const auto fast = speedAt(m)) return speedMenu(*fast, m.x, m.y);
        if (const auto line = lineAt(m); line && (line->point >= 0 || line->onLine)) {
            lineMenu(*line, m.x, m.y);
            return;
        }
        if (!m_selected.count(target)) { m_selected = {target}; refresh(); }
        clipMenu(target, m.x, m.y);
    };
    ch.wheel = rh.wheel;
    const auto over = ch.wheel;
    for (const SoundBadge& s : soundBadges) {
        auto& h = hit(s.r, s.id, Cursor::Hand);
        h.wheel = over;
        if (s.id.starts_with("tl:fx:")) {  // what the line on the clip is of
            h.down = [this, clip = s.clip, at = s.r](const Mouse&) { keyLineMenu(clip, at.x, at.bottom() + 2); };
            h.right = h.down;
            continue;
        }
        h.tip = shownText("Essential Sound");
        h.down = [this, clip = s.clip](const Mouse&) {
            m_selected = {clip};
            refresh();
            command("Essential Sound");
        };
    }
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
        m_c->fillRoundRect({vx + 4, knobY, 6, knobH}, 3, T(lit(id + "scroll", C::textMuted, C::controlRaised)));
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
                std::erase_if(m_trackHeights, [this, pictures](const auto& own) { return std::ranges::any_of(m_tracks, [&](const TrackView& t) { return t.id == own.first && t.video == pictures; }); });
                startDrag([this, pictures, top, y0, h0](const Mouse& mm) {
                    (pictures ? m_videoHeight : m_audioHeight) = std::clamp(h0 * std::pow(2.f, (top ? mm.y - y0 : y0 - mm.y) / 60.f), 0.6f, 6.f);
                }, [this](const Mouse&) { keepTrackHeights(); }, Cursor::SizeNS);
            };
            end.dbl = [this, pictures](const Mouse&) {
                (pictures ? m_videoHeight : m_audioHeight) = kOpenTrack;
                keepTrackHeights();
            };
        }
    }
    // The line between two headers makes the one track taller or lower (Shift: every one of its kind).
    for (const TrackView& t : m_tracks) {
        const Rect& view = t.video ? m_videoLanes : m_audioLanes;
        const float at = tracks.y + (t.video ? t.y - 1 : t.y + t.h);
        if (at < view.y + 2 || at > view.bottom() - 2) continue;
        auto& pull = hit({b.x, at - 2, S::trackHeaders(), 5}, "trk:pull:" + t.label, Cursor::SizeNS);
        pull.down = [this, id = t.id, video = t.video, h0 = t.h / S::trackHeight](const Mouse& m) {
            startDrag([this, id, video, h0, y0 = m.y](const Mouse& mm) {
                const float to = std::clamp(h0 + (video ? y0 - mm.y : mm.y - y0) / S::trackHeight, 0.6f, 6.f);
                for (const TrackView& one : m_tracks)
                    if (one.id == id || ((mm.mods & ModShift) && one.video == video)) trackHeight(one) = to;
            }, [this](const Mouse&) { keepTrackHeights(); }, Cursor::SizeNS);
        };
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
    // A long film leaves a thumb too short to hold: it is drawn no shorter than a hand can take, and the way it has to go is
    // what the bar leaves it.
    const float w = std::min(hbar.w, std::max(44.f, visible / total * hbar.w)), way = std::max(1.f, hbar.w - w);
    const double far = std::max(1e-6, double(total) - double(visible));
    const float a = hbar.x + float(std::clamp(m_scrollSec / far, 0.0, 1.0)) * way;
    m_c->fillRoundRect({a, hbar.y, std::min(w, hbar.right() - a), 5}, 3, T(C::controlRaised));
    m_c->strokeRoundRect({a - 10, hy + 1, 8, 8}, 4, 1.5f, T(C::textMuted));
    m_c->strokeRoundRect({std::min(a + w, hbar.right()) + 2, hy + 1, 8, 8}, 4, 1.5f, T(C::textMuted));
    // The circles at the ends of the thumb are handles: the thumb is the stretch of time on screen, so pulling one end
    // zooms and the other end stays where it is.
    auto& sbh = hit({b.x, hy - 1, hbar.right() + 10 - b.x, S::hScroll + 2}, "tl:hscroll", Cursor::Hand);
    sbh.down = [this, far, way](const Mouse& m) {
        m_view.stop();
        startDrag([this, far, way, x0 = m.x, from = m_scrollSec](const Mouse& mm) {
            m_scrollSec = std::clamp(from + double(mm.x - x0) / way * far, 0.0, far > 1e-3 ? far : 0.0);
        }, nullptr, Cursor::Hand);
    };
    for (const bool left : {true, false}) {
        auto& end = hit({left ? a - 12 : std::min(a + w, hbar.right()) + 1, hy - 1, 11, S::hScroll + 2}, left ? "tl:hleft" : "tl:hright", Cursor::SizeWE);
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

// The rows of a clip in the timeline, in the order an editor's hand knows them. A row that cannot run now says why.
void Editor::clipMenu(qd_id clip, float x, float y) {
    static constexpr std::array kRows{
        "Cut", "Copy", "Paste Attributes…", "Remove Attributes…", "Clear", "Ripple Delete", "",
        "Edit Original", "Replace With Clip>", "",
        "Enable", "Unlink", "Group", "Ungroup", "Synchronize…", "Merge Clips…", "Nest…", "Make Subsequence", "Multi-Camera>", "",
        "Label>", "",
        "Speed/Duration…", "Remix>", "Scene Edit Detection…", "Audio Gain…", "Audio Channels…", "Frame Hold Options…", "Add Frame Hold", "Insert Frame Hold Segment", "Set to Frame Size", "Scale to Frame Size", "Fill Frame", "Join Through Edits", "Adjustment Layer", "",
        "Link Media…", "Make Offline…", "Rename…", "Make Subclip…", "Reveal in Finder…", "Reveal in Project", "Properties"};
    m_focus = "timeline";
    std::vector<MenuItem> items;
    for (std::string_view row : kRows) {
        MenuItem it;
        it.separator = row.empty();
        it.submenu = row.ends_with('>');
        it.label = std::string(it.submenu ? row.substr(0, row.size() - 1) : row);
        items.push_back(std::move(it));
    }
    itemRows(items, "clip:");
    bind(items);
    if (m_outOfSync.count(clip)) {  // it has moved against what it came with: take it back, or take what it shows back
        MenuItem move, slip, line;
        move.label = "Move into Sync", move.command = "sync:move";
        slip.label = "Slip into Sync", slip.command = "sync:slip";
        line.separator = true;
        items.insert(items.begin(), {move, slip, line});
    }
    int now = -1;  // the colour they share, if they do
    for (const auto& c : m_clips)
        if (m_selected.count(c.id)) now = now == -1 || now == c.label ? c.label : -2;
    for (auto& it : items)
        if (it.label == "Label") {
            MenuItem group, line;
            group.label = group.command = "Select Label Group";
            line.separator = true;
            it.items = labelItems("label:", now, "By track or kind");
            it.items.insert(it.items.begin(), {group, line});
            it.enabled = !m_exporting;
            it.reason.clear();
        }
    if (const auto c = std::ranges::find(m_clips, clip, &ClipView::id); c != m_clips.end() && canRamp(*c)) {  // Time Remapping, under Speed/Duration
        const auto at = std::ranges::find(items, std::string("Speed/Duration…"), &MenuItem::label);
        MenuItem line;
        line.label = "Time Remapping: Speed", line.command = "speed:line";
        line.checked = hasSpeedLine(*c);
        if (at != items.end()) items.insert(at + 1, line);
    }
    const std::string got = menu(items, x, y);
    if (got == "speed:line") {
        const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
        if (c == m_clips.end()) return;
        m_speedShown[clip] = !hasSpeedLine(*c);
        if (m_speedShown[clip] && m_tracks[c->track].h < S::trackHeight) say(shownText("Make the track taller to see the speed line"));
        return m_host.invalidate();
    }
    got.starts_with("sync:") ? bringIntoSync(clip, got == "sync:slip") : command(got);
}

void Editor::trackMenu(std::size_t track, float x, float y) {
    const Menu* m = m_menus.contextMenu("TRACK HEADER");
    if (!m) return;
    auto items = m->items;
    for (auto& it : items) it.command = "track:" + it.label;
    const auto keep = [&](const char* label, std::vector<MenuItem> rows) {
        for (auto& it : items)
            if (it.label == label) {
                it.submenu = true;
                it.items = std::move(rows);
                it.enabled = true;
                it.reason.clear();
            }
    };
    bind(items);
    {   // what the line on the clips is of, and which buttons the headers carry
        const bool picture = m_tracks[track].video;
        const char* name = picture ? "Show Opacity Line" : "Show Volume Line";
        MenuItem line, none, own;
        line.label = picture ? "Opacity" : "Volume";
        line.command = std::string("view:") + name;
        line.checked = shows(name, !picture);
        none.label = "None";
        none.command = line.checked ? line.command : "track:none";
        none.checked = !line.checked;
        keep("Show Clip Keyframes", {line, none});
        own.label = picture ? "Opacity" : "Track Volume";
        own.enabled = !picture;
        own.reason = picture ? "a picture track has no level of its own: its clips have" : "";
        own.command = "Audio Track Mixer";
        keep("Show Track Keyframes", {own});
        std::vector<MenuItem> buttons;
        for (const char* what : {"Source Patch", "Toggle Track Lock", "Toggle Sync Lock", "Toggle Track Output", "Solo Track", "Voice-Over Record", "Keyframe Navigator"}) {
            MenuItem b;
            b.label = what;
            b.command = std::string("header:") + what;
            b.checked = headerShows(what);
            buttons.push_back(b);
        }
        keep("Customize…", buttons);
    }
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
    // The heights Premiere offers, of the tracks of this kind (pulled by hand they go together too).
    static const std::map<std::string, float> kHeights{{"Small", 0.6f}, {"Medium", 1.f}, {"Large", 2.f}, {"Extra large", 4.f}};
    const auto own = m_trackHeights.find(m_tracks[track].id);
    const float height = own != m_trackHeights.end() ? own->second : m_tracks[track].video ? m_videoHeight : m_audioHeight;
    for (auto& it : items) {
        const auto can = [](MenuItem& row) { row.enabled = true; row.reason.clear(); };
        if (it.label == "Rename") can(it);
        if (it.label != "Track Height") continue;
        can(it);
        for (auto& sub : it.items)
            if (const auto h = kHeights.find(sub.label); h != kHeights.end()) {
                can(sub);
                sub.command = "height:" + sub.label;
                sub.checked = std::fabs(height - h->second) < 0.01f;
            }
    }
    MenuItem line, colour;
    line.separator = true;
    colour.label = "Track Colour";
    colour.submenu = true;
    colour.items = labelItems("colour:", m_tracks[track].colour, "None");
    colour.items.push_back(line);
    for (const auto& [label, first] : {std::pair{"Clips Take the Track's Colour", true}, std::pair{"Fill Tracks", false}}) {
        MenuItem it;
        it.label = label;
        it.command = std::string("view:") + label;
        it.checked = shows(label, first);
        colour.items.push_back(it);
    }
    items.push_back(line);
    items.push_back(colour);
    for (MenuItem& it : trackRows(track)) items.push_back(std::move(it));
    const std::string c = menu(items, x, y);
    if (c.empty() || track >= m_tracks.size() || trackCommand(c, track)) return;
    if (c.rfind("colour:", 0) == 0) {
        if (qd_track_set_label(m_project, m_seq, m_tracks[track].id, std::stoi(c.substr(7))) == 1) edited();
        return;
    }
    if (c.rfind("view:", 0) == 0) {
        const std::string what = c.substr(5);
        m_prefs[prefKey("Timeline view", what)] = !shows(what.c_str(), what != "Fill Tracks" && what != "Show Opacity Line");
        savePrefs();
        m_host.invalidate();
        return;
    }
    if (c.rfind("header:", 0) == 0) {
        m_prefs[prefKey("Track header", c.substr(7))] = !headerShows(c.c_str() + 7);
        savePrefs();
        m_host.invalidate();
        return;
    }
    if (c == "Audio Track Mixer") {
        if (!checked(c)) command(c);
        return;
    }
    if (c.rfind("height:", 0) == 0) {
        trackHeight(m_tracks[track]) = kHeights.at(c.substr(7));
        keepTrackHeights();
        m_host.invalidate();
    } else if (c == "track:Rename") {
        const TrackView& t = m_tracks[track];
        askText("Rename Track", t.name.empty() ? t.label : t.name, [this, id = t.id](const std::string& name) {
            if (qd_track_rename(m_project, m_seq, id, name.c_str()) == 1) edited();
            else m_host.ask("Rename Track", qd_last_error(), 1);
        });
    } else if (c == "track:Add Track") {
        addTrack(m_seq, m_tracks[track].video);
        edited();
    } else if (c == "track:Delete Track") {
        deleteTracks({m_tracks[track].id});
    } else if (c == "Minimize All Tracks" || c == "Expand All Tracks") {
        runShortcut(c);
    } else {
        command(c.substr(6));
    }
}

// Properties: PropertiesPanel.cpp
const std::vector<std::pair<std::string, std::string>>& Editor::blendModes() {
    static const std::vector<std::pair<std::string, std::string>> modes{
        {"normal", "Normal"}, {"darken", "Darken"}, {"multiply", "Multiply"}, {"lighten", "Lighten"}, {"screen", "Screen"},
        {"add", "Linear Dodge (Add)"}, {"overlay", "Overlay"}, {"softlight", "Soft Light"}, {"hardlight", "Hard Light"},
        {"difference", "Difference"}};
    return modes;
}

// ---------------------------------------------------------------- Tools: one column in the strip's middle, and pulled wider
// as many columns as there is room for, up to one row
void Editor::paintTools(const Rect& b) {
    struct Tool { const char* id; const char* icon; bool more; };
    const Tool tools[] = {{"select", "select", false}, {"track", "track-fwd", true}, {"ripple", "ripple", true}, {"blade", "blade", false},
                          {"slip", "slip", true},     {"pen", "pen", true},          {"hand", "hand", true},     {"type", "type", true}};
    constexpr int kTools = int(std::size(tools));
    const float step = S::control + S::controlGap;
    const int columns = std::clamp(int((b.w - S::controlGap) / step), 1, kTools);
    const float x0 = columns == 1 ? std::round(b.x + (b.w - S::control) / 2) : b.x + S::controlGap;
    for (int i = 0; i < kTools; ++i) {
        const Tool& t = tools[i];
        const float y = b.y + S::stripTop + float(i / columns) * step;
        if (i && y + S::control > b.bottom()) break;
        const Rect r{x0 + float(i % columns) * step, y, S::control, S::control};
        // Slip and Slide share one button, as in Premiere.
        // Tools that belong together share a button: it shows the one chosen last, and holding or right-clicking it
        // offers the others.
        static const std::map<std::string, std::vector<std::pair<std::string, std::string>>, std::less<>> kFamily{
            {"track", {{"track", "Track Select Forward Tool"}, {"track-back", "Track Select Backward Tool"}}},
            {"ripple", {{"ripple", "Ripple Edit Tool"}, {"roll", "Rolling Edit Tool"}, {"stretch", "Rate Stretch Tool"}, {"remix", "Remix Tool"}}},
            {"slip", {{"slip", "Slip Tool"}, {"slide", "Slide Tool"}}},
            {"hand", {{"hand", "Hand Tool"}, {"zoom", "Zoom Tool"}}},
            {"pen", {{"pen", "Pen Tool"}, {"shape-rect", "Rectangle Tool"}, {"shape-ellipse", "Ellipse Tool"}, {"shape-polygon", "Polygon Tool"}}},
            {"type", {{"type", "Type Tool"}, {"type-vertical", "Vertical Type Tool"}}}};
        const auto family = kFamily.find(t.id);
        bool on = m_tool == t.id;
        if (family != kFamily.end())
            for (const auto& [tid, label] : family->second) on = on || m_tool == tid;
        const std::string id = std::string("tool:") + t.id;
        if (on) m_c->fillRoundRect(r, 4, T(C::accent));
        else hoverGround(id, r, 4, C::hoverFill);
        static const std::map<std::string, const char*, std::less<>> kOther{{"track-back", "track-back"}, {"roll", "roll"}, {"stretch", "rate"}, {"remix", "remix"}, {"zoom", "search"}, {"shape-rect", "rect"}, {"shape-ellipse", "ellipse"}, {"shape-polygon", "star"}};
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
        static const std::map<std::string, const char*> names = {
            {"select", "Selection Tool"}, {"track", "Track Select Forward Tool"}, {"ripple", "Ripple Edit Tool"}, {"blade", "Razor Tool"},
            {"slip", "Slip Tool"}, {"pen", "Pen Tool"}, {"hand", "Hand Tool"}, {"type", "Type Tool"}};
        if (auto n = names.find(t.id); n != names.end()) {
            th.tip = n->second;
            th.tipKeys = shortcutOf(n->second);
        }
    }
}

// ---------------------------------------------------------------- Audio Meters (Main): 0 to -60 dB, held peaks
void Editor::paintMeters(const Rect& b) {
    // A bar for each channel and their scale beside them; over each a lamp that is lit once the sound has gone past full
    // scale, and under it the channel's letter. A strip too narrow for both keeps the bars and drops the scale's marks.
    const int channels = int(m_peaks.size());
    const float gap = channels > 8 ? 0.5f : 1.f;
    const float lamp = b.y + S::stripTop, top = lamp + 9, bottom = b.bottom() - 52, h = bottom - top;
    const bool scale = b.w >= 46 && (b.w - 34 - S::stripInset) / float(channels) - gap >= 5;
    const float scaleW = scale ? 34.f : 12.f, barW = std::clamp((b.w - scaleW - S::stripInset) / float(channels) - gap, channels > 2 ? 0.8f : 5.f, 18.f), all = float(channels) * (barW + gap) - gap;
    const float x0 = std::round(b.x + std::max(4.f, (b.w - scaleW - all) / 2)), sx = x0 + all + 3;
    const auto yOf = [&](double db) { return top + float(std::clamp(-db / 60.0, 0.0, 1.0)) * h; };
    for (int db = 0; db > -60; db -= h > 330 ? 1 : 2) {
        const bool named = db % 6 == 0;
        m_c->fillRect({sx, std::round(yOf(db)), named ? 6.f : 3.f, 1}, T(named ? C::rulerMajor : C::rulerMinor));
        if (named && scale) text(std::to_string(db), {sx + 7, yOf(db) - 6, 20, 12}, 9.5f, C::textMuted, 400, 2);
    }
    if (scale) text("dB", {sx + 7, bottom - 6, 20, 12}, 9.5f, C::textMuted, 400, 2);
    float named = -100;
    for (int ch = 0; ch < channels; ++ch) {
        const float x = x0 + float(ch) * (barW + gap), held = m_peakHold[std::size_t(ch)], v = m_peaks[std::size_t(ch)];
        m_c->fillRect({x, lamp, barW, 7}, T(held >= 0.9999f ? C::meterRed : C::meterBack));
        m_c->fillRect({x, top, barW, h}, T(C::meterBack));
        if (v > 1e-5f) {
            const float y = yOf(20 * std::log10(v)), yy = yOf(-18), yr = yOf(-6);  // green to -18 dB, yellow to -6, red above
            if (y < bottom) m_c->fillRect({x, std::max(y, yy), barW, bottom - std::max(y, yy)}, T(C::meterGreen));
            if (y < yy) m_c->fillRect({x, std::max(y, yr), barW, yy - std::max(y, yr)}, T(C::meterYellow));
            if (y < yr) m_c->fillRect({x, y, barW, yr - y}, T(C::meterRed));
        }
        if (held > 1e-5f) m_c->fillRect({x, yOf(20 * std::log10(held)) - 1, barW, 2}, T(C::peak));
        const std::string name = channelName(ch);
        const float size = channels > 2 ? 8.f : 9.5f, wide = measure(name, size, 600), at = x + barW / 2 - wide / 2;
        const bool own = at - named >= 2;  // letters that would touch take turns on two lines
        text(name, {at - 6, bottom + (own ? 4 : 13) + (channels > 2 ? 0 : 5), wide + 12, 11}, size, C::textMuted, 600, 1);
        if (own) named = at + wide;
        // Heard alone, one channel at a time: the ears only, the mix stays as it is.
        const float key = std::min(14.f, barW + gap);
        const Rect solo{x + barW / 2 - key / 2, bottom + 25, key, 14};
        const std::string id = channels > 2 ? "meters:solo:" + std::to_string(ch + 1) : ch ? "meters:solo:R" : "meters:solo:L";
        const bool on = m_hear == ch + 1;
        if (on) m_c->fillRoundRect(solo, 3, T(C::peak));
        else hoverGround(id, solo, 3, C::hoverFill);
        if (key >= 8) text("S", {solo.x, solo.y + 1, key, 12}, 9.5f, on ? C::onAccent : C::textMuted, 600, 1);
        else if (key >= 3) m_c->fillRect({solo.x + 0.5f, solo.y + 5, key - 1, 4}, T(on ? C::onAccent : C::controlRaised));
        auto& sh = hit(solo, id);
        sh.tip = channels > 2 ? shownText("Solo") + " " + name : shownText(ch ? "Hear the right channel alone" : "Hear the left channel alone");
        sh.down = [this, ch](const Mouse&) { m_hear = m_hear == ch + 1 ? 0 : ch + 1; };
    }
}

}  // namespace fd
