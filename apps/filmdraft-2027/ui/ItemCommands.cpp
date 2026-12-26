// FilmDraft Pro 2027 - what a right click on a clip or on an item of the Project panel offers beyond the menus of the bar:
// fit to the frame, find it in the Project panel or on the disk, its facts, a sequence made from it, proxies made
// elsewhere, another file in its place.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "Editor.h"
#include "Style.h"

namespace fd {
std::string timecode(double seconds, double fps);  // Panels.cpp
namespace {
const std::vector<FileType> kMedia{{"All files", "*.*"}};

std::string fileName(const std::string& path) {
    const std::u8string n = std::filesystem::path(std::u8string(path.begin(), path.end())).filename().u8string();
    return std::string(n.begin(), n.end());
}
}  // namespace

std::pair<int, int> Editor::rateOf(double fps) {
    if (fps <= 0) return {25, 1};
    if (const double whole = std::round(fps); std::fabs(fps - whole) < 0.002) return {int(whole), 1};
    if (const double tv = std::ceil(fps); std::fabs(fps - tv * 1000 / 1001) < 0.005) return {int(tv) * 1000, 1001};
    return {int(std::lround(fps * 1000)), 1000};
}

// The rows whose names say something else in the menu bar, and the one named after another system's file manager.
void Editor::itemRows(std::vector<draftui::MenuItem>& items, const std::string& of) {
    for (draftui::MenuItem& it : items) {
        if (it.label.rfind("Reveal in Finder", 0) == 0) it.label = "Reveal in Explorer…", it.command = of + "Reveal File";
        if (it.label == "Properties") it.command = of + it.label;
        if (it.label == "New Search Bin") it.label = "New Search Bin…";
        if (const auto at = std::ranges::find(it.items, "Attach Proxies…", &draftui::MenuItem::label); at != it.items.end()) {
            draftui::MenuItem off;
            off.label = off.command = "Detach Proxies";
            it.items.insert(at + 1, off);
        }
    }
}

// The Project item the first selected clip of media comes from; -1: none.
int Editor::itemOfSelectedClip() const {
    for (const ClipView& c : m_clips)
        if (m_selected.count(c.id) && !c.media.empty())
            for (std::size_t i = 0; i < m_media.size(); ++i)
                if (m_media[i].path == c.media && !m_media[i].sub) return int(i);
    return -1;
}

std::vector<qd_id> Editor::adjustable() const {
    std::vector<qd_id> out;
    for (const ClipView& c : m_clips)
        if (m_selected.count(c.id) && m_tracks[c.track].video && !m_tracks[c.track].locked && (c.kind != "adjustment" || c.adjusts)) out.push_back(c.id);
    return out;
}

void Editor::showProperties(const std::string& name, const std::string& path, const MediaView* m, const ClipView* c) {
    std::string t = name;
    const auto line = [&](const std::string& label, const std::string& value) {
        if (!value.empty()) t += "\n" + shownText(label) + ": " + value;
    };
    if (!path.empty()) line("File path", path);
    std::error_code ec;
    if (const auto bytes = path.empty() ? 0 : std::filesystem::file_size(std::filesystem::path(std::u8string(path.begin(), path.end())), ec); !ec && bytes > 0) {
        char size[32];
        std::snprintf(size, sizeof size, bytes >= 1u << 30 ? "%.2f GB" : "%.1f MB", double(bytes) / (bytes >= 1u << 30 ? 1073741824.0 : 1048576.0));
        line("File size", size);
    }
    if (m) {
        if (m->hasVideo && m->width > 0) line("Image size", std::to_string(m->width) + " x " + std::to_string(m->height));
        if (m->hasVideo && !m->still && m->fps > 0) {
            char rate[24];
            std::snprintf(rate, sizeof rate, "%.2f fps", m->fps);
            line("Frame rate", rate);
        }
        line("Video codec", m->videoCodec);
        if (m->hasAudio) line("Audio", m->audioCodec + (m->sampleRate > 0 ? ", " + std::to_string(m->sampleRate) + " Hz" : ""));
        if (!m->still) line("Media duration", timecode(m->duration, m->fps > 0 ? m->fps : m_fps));
        if (const char* proxy = qd_proxy_for(m_project, path.c_str()); proxy && *proxy) line("Proxy", proxy);
    }
    if (c) {
        line("Start", timecode(c->start, m_fps));
        line("Duration", timecode(c->duration, m_fps));
        if (c->speed != 1 || c->reverse) line("Speed", std::to_string(int(std::lround(c->speed * 100)) * (c->reverse ? -1 : 1)) + " %");
    }
    m_host.ask("Properties", t, 1);
}

void Editor::sequenceFromItem(const MediaView& m) {
    const auto [num, den] = rateOf(m.hasVideo && !m.still ? m.fps : m_fps);
    const int w = m.hasVideo && m.width > 0 ? m.width : 1920, h = m.hasVideo && m.height > 0 ? m.height : 1080;
    const std::string path = m.path, name = m.name;  // making the sequence reads the project again, and `m` goes with it
    const bool video = m.hasVideo, audio = m.hasAudio;
    const double in = m.in, length = m.sub || m.still ? m.duration : 0;
    const bool held = m.sub && m.held;
    const qd_id before = m_seq;
    createSequence(name, w, h, num, den);
    if (m_seq == before) return;
    qd_id v = 0, a = 0;
    for (const TrackView& t : m_tracks) {
        if (t.label == "V1") v = t.id;
        if (t.label == "A1") a = t.id;
    }
    qd_id made[8];
    const int n = qd_clip_add_media_linked(m_project, m_seq, video ? v : 0, audio ? a : 0, path.c_str(), 0, in, length, made, 8);
    if (n < 1) m_host.ask("New Sequence From Clip", std::string(qd_last_error()), 1);
    else if (held) qd_clips_keep_within(m_project, m_seq, made, n, in, in + length);
    edited();
}

double Editor::fileSeconds(const std::string& path) const {
    for (const MediaView& m : m_media)
        if (m.path == path && m.assumedFps > 0 && m.fileFps > 0) return m.assumedFps / m.fileFps;
    return 1;
}

// ---------------------------------------------------------------- colour spaces
namespace {
struct Space { std::string id, name; };
const std::vector<Space>& spaces() {
    static const std::vector<Space> all = [] {
        std::vector<Space> out;
        const auto j = qd::Json::parse(qd_media_color_spaces_json());
        if (j && j.value().isArray())
            for (const qd::Json& s : j.value().asArray()) out.push_back({s.at("id").asString(), s.at("name").asString()});
        return out;
    }();
    return all;
}
} // namespace

int Editor::colorSpacePlace(const std::string& id) {
    const auto it = std::ranges::find(spaces(), id, &Space::id);
    return it == spaces().end() ? 0 : int(it - spaces().begin()) + 1;
}
std::string Editor::colorSpaceAt(int place) { return place > 0 && place <= int(spaces().size()) ? spaces()[std::size_t(place - 1)].id : std::string(); }

std::vector<std::string> Editor::colorSpaceChoices(const MediaView& m) const {
    // What the file would be read as without a hand on it: its camera's word counts only where the project follows it.
    const std::string own = m.colorOverride.empty() ? m.colorSpace : m.fileColorSpace;
    const int at = colorSpacePlace(own);
    std::vector<std::string> out{shownText("From the file") + ": " + (at ? spaces()[std::size_t(at - 1)].name : std::string("Rec. 709"))};
    for (const Space& s : spaces()) out.push_back(s.name);
    return out;
}

// A file whose own word is enough is left to its reader: a photo has a profile that no space here stands for.
std::string Editor::spaceToRead(const MediaView& m) { return !m.colorOverride.empty() ? m.colorOverride : m.colorSpace == "rec709" ? std::string() : m.colorSpace; }

void Editor::keepStills(int megabytes) {
    if (m_stills) return;
    m_stills.reset(qd_stills_new(megabytes));
    tellStills();
}
void Editor::tellStills() {
    if (!m_stills) return;
    for (const MediaView& m : m_media) qd_stills_color(m_stills.get(), m.path.c_str(), spaceToRead(m).c_str());
}

const std::vector<std::string>& Editor::toneMethods() {
    static const std::vector<std::string> names{"By Channel", "Hue Preservation", "Max RGB"};
    return names;
}
std::string Editor::toneMethodId(int place) { return place == 1 ? "hue" : place == 2 ? "max" : "channel"; }
int Editor::toneMethodPlace(const std::string& id) { return id == "hue" ? 1 : id == "max" ? 2 : 0; }

// ---------------------------------------------------------------- Interpret Footage
bool Editor::openInterpret() {
    const MediaView& m = m_media[std::size_t(pickedMedia().front())];
    Dialog d;
    d.kind = "interpret";
    d.w = 400;
    d.h = 344;
    char t[24];
    const double own = m.fileFps > 0 ? m.fileFps : m.fps;
    std::snprintf(t, sizeof t, "%.3f", own);
    d.text["own"] = t;
    std::snprintf(t, sizeof t, "%.3f", m.assumedFps > 0 ? m.assumedFps : own);
    d.text["fps"] = t;
    d.text["path"] = m.path;
    d.text["length"] = std::to_string(m.sub ? 0 : m.duration * (m.fps > 0 ? m.fps : own) / std::max(0.001, own));  // at its own rate
    d.choice["rate"] = m.assumedFps > 0;
    d.choice["still"] = m.still;
    d.choice["alpha"] = m.invertAlpha ? 2 : m.ignoreAlpha ? 1 : 0;
    d.choice["space"] = colorSpacePlace(m.colorOverride);
    m_dialog = d;
    m_host.invalidate();
    return true;
}

void Editor::paintInterpret(const Rect& card) {
    Dialog& d = *m_dialog;
    const float x = card.x + 16;
    text("Frame Rate", {x, card.y + 52, 200, 13}, 11, C::textFaint, 600);
    const bool still = d.choice["still"] == 1;
    const double own = std::atof(d.text["own"].c_str()), fps = d.choice["rate"] ? std::atof(d.text["fps"].c_str()) : own;
    if (still) {
        text("A still picture has no frame rate.", {x, card.y + 74, card.w - 32, 14}, 12, C::textMuted);
    } else {
        char line[80];
        std::snprintf(line, sizeof line, "%.2f fps", own);
        radio("dlg:rate0", x, card.y + 72, d.choice["rate"] == 0, "Use the file's own rate", [this] { m_dialog->choice["rate"] = 0; });
        text(line, {card.x + 230, card.y + 72, 120, 14}, 12, C::textMuted);
        radio("dlg:rate1", x, card.y + 98, d.choice["rate"] == 1, "Assume this rate", [this] { m_dialog->choice["rate"] = 1; });
        numericField("dlg:fps", {card.x + 230, card.y + 94, 80, 24}, d.text["fps"], 1, 1, 240, [this] { m_dialog->choice["rate"] = 1; });
        text("fps", {card.x + 318, card.y + 99, 30, 14}, 12, C::textFaint);
        if (const double length = std::atof(d.text["length"].c_str()); length > 0 && fps >= 1)
            text(shownText("Duration") + "  " + timecode(length * own / fps, fps), {x, card.y + 126, card.w - 32, 14}, 11, C::textFaint);
    }
    text("Alpha Channel", {x, card.y + 152, 200, 13}, 11, C::textFaint, 600);
    const char* ways[] = {"Use", "Ignore", "Invert"};
    for (int i = 0; i < 3; ++i)
        radio("dlg:alpha" + std::to_string(i), x + float(i) * 110, card.y + 172, d.choice["alpha"] == i, ways[i], [this, i] { m_dialog->choice["alpha"] = i; });
    text("Media Color Space", {x, card.y + 208, 200, 13}, 11, C::textFaint, 600);
    const auto of = std::ranges::find(m_media, d.text["path"], &MediaView::path);
    if (of != m_media.end()) {
        const auto spaces = colorSpaceChoices(*of);
        const Rect at{x, card.y + 228, card.w - 32, 24};
        if (of->linearLight) picker("dlg:space", at, "Linear", false);
        else choiceField("dlg:space", at, spaces, d.choice["space"]);
    }
    text("Clips keep their place and length.", {x, card.y + 266, card.w - 32, 14}, 11, C::textFaint);
}

bool Editor::acceptInterpret(const Dialog& d) {
    const bool own = d.choice.at("still") == 1 || d.choice.at("rate") == 0;
    const auto [num, den] = rateOf(std::atof(d.text.at("fps").c_str()));
    const char* const file = d.text.at("path").c_str();
    bool done = false;
    {
        const Step one(*this);
        done = qd_media_interpret(m_project, file, own ? 0 : num, den, d.choice.at("alpha") == 1, d.choice.at("alpha") == 2) == 1 &&
               qd_media_set_color_space(m_project, &file, 1, colorSpaceAt(d.choice.at("space")).c_str()) == 1;
    }
    if (!done) {
        m_host.ask("Interpret Footage", std::string(qd_last_error()), 1);
        return false;  // the numbers stay to be put right
    }
    m_dialog.reset();
    m_editId.clear();
    m_editText = nullptr;
    closeSource();
    edited();
    if (m_pb) qd_playback_refresh(m_pb);
    return true;
}

bool Editor::itemCommand(const std::string& cmd) {
    static const std::set<std::string> ofItems{"item:Properties", "New Sequence From Clip", "Transcribe", "Attach Proxies…", "Detach Proxies", "Reconnect Full-Res Media…", "Replace Footage…"};
    if (ofItems.contains(cmd) && pickedMedia().empty()) return true;  // a shortcut with nothing chosen
    if ((cmd == "Clear" || cmd == "Rename…") && projectChosen()) {
        cmd == "Clear" ? clearProjectChoice() : renameProjectChoice();
    } else if (cmd == "Duplicate" && projectChosen() && m_pickedSequence) {
        if (const qd_id copy = qd_sequence_duplicate(m_project, m_pickedSequence, nullptr)) {
            refresh();
            m_pickedSequence = copy;
        } else m_host.ask(cmd, qd_last_error(), 1);
        m_host.invalidate();
    } else if (cmd == "Set to Frame Size" || cmd == "Scale to Frame Size") {
        // The engine draws a clip from its full picture and fits it to the frame at 100 %, so nothing is lost either way.
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id) && m_tracks[c.track].video && !m_tracks[c.track].locked && c.kind != "adjustment")
                if (qd_clip_set_motion(m_project, m_seq, c.id, "scale", 1, 1, -1, 0) != 1) return m_host.ask(cmd, std::string(qd_last_error()), 1), true;
        edited();
    } else if (cmd == "Transparency Grid" || cmd == "Show Audio Time Units") {
        m_prefs[prefKey("Timeline view", cmd)] = !shows(cmd.c_str(), false);
        savePrefs();
        if (m_pb && cmd[0] == 'T') qd_playback_transparency_grid(m_pb, floorShown());
        m_host.invalidate();
    } else if (cmd == "Toggle Audio During Scrubbing") {
        const bool on = !prefBool("Audio", "Play audio while scrubbing", true);
        m_prefs[prefKey("Audio", "Play audio while scrubbing")] = on;
        savePrefs();
        say(shownText(on ? "Sound while scrubbing is on" : "Sound while scrubbing is off"));
    } else if (cmd == "Multi-Camera Record On/Off") {
        m_multicam.record = !m_multicam.record;
        m_host.invalidate();
    } else if (cmd.rfind("Cut to Camera ", 0) == 0) {
        switchCamera(std::atoi(cmd.c_str() + 14) - 1, true);
    } else if (cmd == "Global FX Mute") {
        m_effectsMuted = !m_effectsMuted;
        if (m_pb) qd_playback_mute_effects(m_pb, m_effectsMuted);
        m_host.invalidate();
    } else if (cmd == "Toggle Proxies") {
        qd_proxy_enable(m_project, !m_proxiesOn);
        refresh();
        if (m_pb) qd_playback_refresh(m_pb);
        m_host.invalidate();
    } else if (cmd == "Adjustment Layer") {
        const auto clips = adjustable();
        if (qd_clips_set_adjust(m_project, m_seq, clips.data(), int(clips.size()), !itemChecked(cmd)) != 1) m_host.ask(cmd, std::string(qd_last_error()), 1);
        edited();
    } else if (cmd == "Reveal in Project") {
        const int i = itemOfSelectedClip();
        if (i < 0) return true;
        m_search.clear();
        m_openBin = m_media[std::size_t(i)].bin;
        m_picked = {m_media[std::size_t(i)].id};
        m_selectedMedia = i;
        m_projectScroll = 0;
        workspaceCall(checked("Project") ? "workspace.activate" : "workspace.open", "\"panel\":\"project\"");
        m_focus = "project";
        m_host.invalidate();
    } else if (cmd == "clip:Reveal File" || cmd == "item:Reveal File") {
        const auto files = pickedFiles();
        if (!files.empty()) m_host.reveal(files.front());
    } else if (cmd == "clip:Properties") {
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id)) {
                const int i = itemOfSelectedClip();
                showProperties(c.name, c.media, i >= 0 ? &m_media[std::size_t(i)] : nullptr, &c);
                break;
            }
    } else if (cmd == "item:Properties") {
        const MediaView& m = m_media[std::size_t(pickedMedia().front())];
        showProperties(m.name, m.path, &m, nullptr);
    } else if (cmd == "New Sequence From Clip") {
        sequenceFromItem(m_media[std::size_t(pickedMedia().front())]);
    } else if (cmd == "Create Captions…") {
        openTranscribe(-1);
    } else if (cmd == "Import Captions…") {
        importCaptions();
    } else if (cmd == "Transcribe") {
        openTranscribe(pickedMedia().front());
    } else if (cmd == "Interpret Footage…") {
        openInterpret();
    } else if (cmd == "Attach Proxies…") {
        const std::string media = m_media[std::size_t(pickedMedia().front())].path;
        const auto files = m_host.openFiles("Proxy for \"" + fileName(media) + "\"", kMedia, false);
        if (files.empty()) return true;
        if (qd_proxy_attach(m_project, media.c_str(), files.front().c_str()) != 1) m_host.ask("Attach Proxies", std::string(qd_last_error()), 1);
        else edited();
    } else if (cmd == "Detach Proxies") {
        for (const int i : pickedMedia()) qd_proxy_detach(m_project, m_media[std::size_t(i)].path.c_str());
        edited();
    } else if (cmd == "Reconnect Full-Res Media…") {
        // The small file the edit was made with becomes the proxy of the large one, and the clips take the large one.
        const std::string small = m_media[std::size_t(pickedMedia().front())].path;
        const auto files = m_host.openFiles("Full-resolution media for \"" + fileName(small) + "\"", kMedia, false);
        if (files.empty()) return true;
        const std::string& full = files.front();
        if (full == small) return m_host.ask("Reconnect Full-Res Media", "This is the same file.", 1), true;
        if (qd_proxy_attach(m_project, full.c_str(), small.c_str()) != 1) return m_host.ask("Reconnect Full-Res Media", std::string(qd_last_error()), 1), true;
        if (qd_media_relink(m_project, small.c_str(), full.c_str()) < 0) {
            const std::string why = std::string(qd_last_error());
            qd_proxy_detach(m_project, full.c_str());
            m_host.ask("Reconnect Full-Res Media", why, 1);
        }
        closeSource();
        edited();
    } else if (cmd == "Replace Footage…") {
        const std::string old = m_media[std::size_t(pickedMedia().front())].path;
        const auto files = m_host.openFiles("Replace \"" + fileName(old) + "\" with", kMedia, false);
        if (files.empty() || files.front() == old) return true;
        if (qd_media_relink(m_project, old.c_str(), files.front().c_str()) < 0) m_host.ask("Replace Footage", std::string(qd_last_error()), 1);
        closeSource();
        edited();
    } else return false;
    return true;
}

bool Editor::itemChecked(const std::string& cmd) const {
    if (cmd != "Adjustment Layer") return false;
    bool any = false;
    for (const ClipView& c : m_clips)
        if (m_selected.count(c.id) && m_tracks[c.track].video) {
            if (c.kind != "adjustment") return false;
            any = true;
        }
    return any;
}

std::optional<bool> Editor::itemEnabled(const std::string& cmd) const {
    const bool idle = m_project && !m_exporting && !m_rendering;
    if (cmd == "Set to Frame Size" || cmd == "Scale to Frame Size")
        return idle && std::ranges::any_of(m_clips, [this](const ClipView& c) { return m_selected.count(c.id) && m_tracks[c.track].video && !m_tracks[c.track].locked && c.kind != "adjustment"; });
    if (cmd == "Transparency Grid" || cmd == "Show Audio Time Units") return m_project && m_seq != 0;
    if (cmd == "Toggle Audio During Scrubbing") return true;
    if ((cmd == "Clear" || cmd == "Rename…" || (cmd == "Duplicate" && m_pickedSequence)) && projectChosen()) return idle;
    if (cmd == "Global FX Mute") return m_project && m_seq != 0;
    if (cmd == "Multi-Camera Record On/Off") return m_project && m_multicam.on;
    if (cmd.rfind("Cut to Camera ", 0) == 0) return idle && m_multicam.on && std::size_t(std::atoi(cmd.c_str() + 14)) <= cameraAngles().size();
    if (cmd == "Toggle Proxies") return idle && (m_proxiesOn || std::ranges::any_of(m_media, [this](const MediaView& x) { const char* p = qd_proxy_for(m_project, x.path.c_str()); return p && *p; }));
    if (cmd == "Adjustment Layer") return idle && !adjustable().empty();
    if (cmd == "Reveal in Project") return m_project && itemOfSelectedClip() >= 0;
    if (cmd == "clip:Reveal File" || cmd == "item:Reveal File") return m_project && !pickedFiles().empty();
    if (cmd == "clip:Properties") return m_project && !m_selected.empty();
    const auto items = m_project ? pickedMedia() : std::vector<int>{};
    const MediaView* m = items.empty() ? nullptr : &m_media[std::size_t(items.front())];
    if (cmd == "item:Properties") return m != nullptr;
    if (cmd == "New Sequence From Clip") return idle && m && m->online;
    if (cmd == "Create Captions…") return idle && m_seq != 0 && std::ranges::any_of(m_clips, [this](const ClipView& c) { return !m_tracks[c.track].video; });
    if (cmd == "Import Captions…") return idle && m_seq != 0;
    if (cmd == "Transcribe") return idle && m && m->online && m->hasAudio && !m->sub;
    if (cmd == "Interpret Footage…") return idle && m && m->online && m->hasVideo;
    if (cmd == "Attach Proxies…" || cmd == "Reconnect Full-Res Media…") return idle && m && m->online && m->hasVideo && !m->still && !m->sub;
    if (cmd == "Detach Proxies") return idle && std::ranges::any_of(pickedMedia(), [this](int i) { return proxyFor(m_media[std::size_t(i)].path); });
    if (cmd == "Replace Footage…") return idle && m && !m->sub;
    return {};
}

std::string Editor::itemDisabledReason(const std::string& cmd) const {
    if (cmd == "Clear" || cmd == "Rename…") return "wait for the export to finish";
    if (!m_project) return "open or make a project first";
    if (m_exporting) return "wait for the export to finish";
    if (m_rendering) return "wait for the render to finish";
    if (cmd == "Set to Frame Size" || cmd == "Scale to Frame Size") return "select a video clip on a track that is not locked";
    if (cmd == "Multi-Camera Record On/Off") return "turn on Multi-Camera View first";
    if (cmd.rfind("Cut to Camera ", 0) == 0) return m_multicam.on ? "there is no such camera" : "turn on Multi-Camera View first";
    if (cmd == "Global FX Mute" || cmd == "Transparency Grid" || cmd == "Show Audio Time Units") return "open a sequence first";
    if (cmd == "Toggle Proxies") return "there are no proxies yet: make them or attach them first";
    if (cmd == "Adjustment Layer") return m_selected.empty() ? "select a video clip first" : "this was made as an adjustment layer: there is no clip under it";
    if (cmd == "Reveal in Project" || cmd == "clip:Reveal File") return "select a clip of a file first";
    if (cmd == "clip:Properties") return "select a clip first";
    if (cmd == "New Sequence From Clip") return "select an online item in the Project panel first";
    if (cmd == "Create Captions…") return m_seq ? "there is no sound in the timeline" : "open a sequence first";
    if (cmd == "Import Captions…") return "open a sequence first";
    if (cmd == "Transcribe") return "select a file with sound in the Project panel first";
    if (cmd == "Interpret Footage…" || cmd == "Attach Proxies…" || cmd == "Reconnect Full-Res Media…") return "select an online video in the Project panel first";
    if (cmd == "Replace Footage…") return "select a file in the Project panel first";
    return "select an item in the Project panel first";
}

}  // namespace fd
