// FilmDraft Pro 2027 - the tools that work on a project and its media: Find, Sequence Settings, subclips, Merge Clips,
// Scene Edit Detection, Make Offline, Audio Channels, placing several clips at once, search bins, the freeform view's
// places, the sound and effects renders, Play Around and the full-screen picture. Each works through the SDK.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <thread>

#include "Editor.h"
#include "TimeCode.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::string timecode(double seconds, double fps);  // Panels.cpp

namespace {
std::string lastError() {
    const char* e = qd_last_error();
    return e && *e ? e : "That did not work.";
}
std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool has(const std::string& text, const std::string& words) { return lower(text).find(lower(words)) != std::string::npos; }

struct Rate { const char* name; int num, den; };
constexpr Rate kRates[] = {{"10 fps", 10, 1}, {"12 fps", 12, 1}, {"12.5 fps", 25, 2}, {"15 fps", 15, 1}, {"23.976 fps", 24000, 1001}, {"24 fps", 24, 1}, {"25 fps", 25, 1}, {"29.97 fps", 30000, 1001}, {"30 fps", 30, 1},
                           {"50 fps", 50, 1}, {"59.94 fps", 60000, 1001}, {"60 fps", 60, 1}, {"120 fps", 120, 1}};
Json parse(const char* text) {
    auto r = Json::parse(text ? text : "{}");
    return r ? r.value() : Json::object();
}
std::filesystem::path u8path(const std::string& s) { return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
std::string u8str(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
constexpr int kSound[] = {32000, 44100, 48000, 88200, 96000};
constexpr const char* kChannels[] = {"As Recorded", "Left on Both Sides", "Right on Both Sides", "Swap Left and Right", "Mix to Mono"};
}  // namespace

// "01:02:03:04", "2:10", "75" (frames, as typed in the monitors) in seconds; below 0: not a time.
double Editor::typedTime(const std::string& s, double fps) {
    std::vector<int> parts{0};
    int digits = 0;
    for (const char c : s) {
        if (c == ':' || c == ';' || c == '.') parts.push_back(0);
        else if (c >= '0' && c <= '9' && parts.back() < 1000000) parts.back() = parts.back() * 10 + (c - '0'), ++digits;
        else if (c != ' ') return -1;
    }
    if (!digits || parts.size() > 4) return -1;
    if (fps <= 0) return -1;
    long long at[4]{};  // hours, minutes, seconds, pictures: what is not there is nothing
    for (std::size_t i = 0; i < parts.size(); ++i) at[4 - parts.size() + i] = parts[i];
    return double(frameOfTimeCode(at[0], at[1], at[2], at[3], fps, dropsFrames())) / fps;
}

const Editor::BinView* Editor::binOf(qd_id id) const {
    const auto it = std::ranges::find(m_bins, id, &BinView::id);
    return it == m_bins.end() ? nullptr : &*it;
}

// What a bin shows: what was put in it, or, for a search bin, whatever matches.
bool Editor::shownIn(const MediaView& m, qd_id bin) const {
    const BinView* b = binOf(bin);
    if (!b || b->search.empty()) return m.bin == bin;
    return has(m.name, b->search) || has(m.videoCodec, b->search) || has(m.audioCodec, b->search);
}

// ---------------------------------------------------------------- several items at once in the Project panel
void Editor::pickMedia(int item, unsigned mods) {
    if (item < 0 || std::size_t(item) >= m_media.size()) return;
    const qd_id id = m_media[std::size_t(item)].id;
    const auto at = std::ranges::find(m_picked, id);
    if (mods & ModCtrl) {
        if (at != m_picked.end()) {
            m_picked.erase(at);
            m_selectedMedia = -1;
            for (std::size_t i = 0; i < m_media.size() && !m_picked.empty(); ++i)
                if (m_media[i].id == m_picked.back()) m_selectedMedia = int(i);
            return;
        }
        m_picked.push_back(id);
    } else if ((mods & ModShift) && m_selectedMedia >= 0) {
        // From the last one to this one, in the order they are shown.
        const auto rows = projectRows();
        const auto place = [&](int i) { return std::ranges::find_if(rows, [i](const ProjectRow& r) { return !r.bin && r.item == i; }); };
        auto a = place(m_selectedMedia), b = place(item);
        if (a != rows.end() && b != rows.end()) {
            if (b < a) std::swap(a, b);
            m_picked.clear();
            for (auto it = a; it <= b; ++it)
                if (it->item >= 0) m_picked.push_back(m_media[std::size_t(it->item)].id);
        }
    } else if (at == m_picked.end() || m_picked.size() < 2) {
        m_picked = {id};  // one of several already picked is taken with the others
    }
    m_selectedMedia = item;
}

std::vector<int> Editor::pickedMedia() const {
    std::vector<int> out;
    for (const qd_id id : m_picked)
        for (std::size_t i = 0; i < m_media.size(); ++i)
            if (m_media[i].id == id) out.push_back(int(i));
    if (m_selectedMedia >= 0 && std::size_t(m_selectedMedia) < m_media.size() && std::ranges::find(out, m_selectedMedia) == out.end()) out = {m_selectedMedia};
    if (m_selectedMedia < 0) out.clear();
    return out;
}

bool Editor::isPicked(int item) const {
    return m_selectedMedia >= 0 && (item == m_selectedMedia || std::ranges::find(m_picked, m_media[std::size_t(item)].id) != m_picked.end());
}

// The files a command on media works on: the Project panel's when the work is there, else those of the selected clips.
std::vector<std::string> Editor::pickedFiles() const {
    std::vector<std::string> out;
    const auto take = [&](const std::string& p) {
        if (!p.empty() && std::ranges::find(out, p) == out.end()) out.push_back(p);
    };
    if (m_focus == "project" || m_selected.empty())
        for (const int i : pickedMedia()) take(m_media[std::size_t(i)].path);
    if (out.empty())
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id)) take(c.media);
    return out;
}

// ---------------------------------------------------------------- Find
std::vector<std::string> Editor::findColumns() {
    std::vector<std::string> out{"Name"};
    for (const ProjectColumn& c : kProjectColumns) out.push_back(c.label);
    return out;
}

// Whether a line of the Find card is so of one thing: `said` gives what stands in a column (0 the name).
bool Editor::findAgrees(const std::function<std::string(int)>& said) const {
    const auto one = [&](const FindLine& l) {
        std::string in = said(l.column == 0 ? 0 : kProjectColumns[std::size_t(l.column - 1)].index), words = l.words;
        if (!m_findRule->exact)
            for (std::string* s : {&in, &words}) std::ranges::transform(*s, s->begin(), [](unsigned char c) { return char(std::tolower(c)); });
        switch (l.how) {
            case 1: return in.starts_with(words);
            case 2: return in.ends_with(words);
            case 3: return in == words;
            case 4: return in.find(words) == std::string::npos;
            default: return in.find(words) != std::string::npos;
        }
    };
    if (m_findRule->second.words.empty()) return one(m_findRule->first);
    return m_findRule->any ? one(m_findRule->first) || one(m_findRule->second) : one(m_findRule->first) && one(m_findRule->second);
}

void Editor::findNext(const std::string& words, bool timeline) {
    if (words.empty() || !m_project) return;
    struct Found { std::string kind; qd_id id; };
    std::vector<Found> found;
    if (timeline) {
        std::vector<const ClipView*> on;
        for (const ClipView& c : m_clips)
            if (m_findRule ? findAgrees([&](int column) {
                    if (column == 0) return c.name;
                    for (std::size_t i = 0; i < m_media.size(); ++i)
                        if (m_media[i].path == c.media) return projectCell(rowOfMedia(int(i)), column);
                    return std::string();
                }) : has(c.name, words)) on.push_back(&c);
        std::ranges::stable_sort(on, {}, &ClipView::start);
        for (const ClipView* c : on) found.push_back({"clip", c->id});
    } else {
        for (const BinView& b : m_bins)
            if (m_findRule ? findAgrees([&](int column) { return column == 0 ? b.name : std::string(); }) : has(b.name, words)) found.push_back({"bin", b.id});
        for (std::size_t i = 0; i < m_media.size(); ++i)
            if (const MediaView& m = m_media[i]; m_findRule ? findAgrees([&](int column) { return column == 0 ? m.name : projectCell(rowOfMedia(int(i)), column); }) : has(m.name, words) || has(m.path, words)) found.push_back({"item", m.id});
        const auto info = Json::parse(qd_project_info_json(m_project));
        if (info && info.value().at("sequences").isArray())
            for (const Json& s : info.value().at("sequences").asArray())
                if (m_findRule ? findAgrees([&](int column) { return column == 0 ? s.at("name").asString() : std::string(); }) : has(s.at("name").asString(), words)) found.push_back({"sequence", std::strtoull(s.at("id").asString().c_str(), nullptr, 10)});
    }
    if (found.empty()) {
        if (m_dialog) m_dialog->text["result"] = "Nothing matches.";
        m_host.invalidate();
        return;
    }
    auto at = std::ranges::find(found, m_foundLast, &Found::id);
    at = at == found.end() || at + 1 == found.end() ? found.begin() : at + 1;
    m_foundLast = at->id;
    if (m_dialog) m_dialog->text["result"] = std::to_string(at - found.begin() + 1) + " / " + std::to_string(found.size());
    if (at->kind == "clip") {
        const auto c = std::ranges::find(m_clips, at->id, &ClipView::id);
        m_selected = {at->id};
        refresh();
        if (c != m_clips.end()) seek(std::ranges::find(m_clips, at->id, &ClipView::id)->start);
        followPlayhead();
    } else if (at->kind == "sequence") {
        openSequence(at->id);
    } else {
        workspaceCall("workspace.activate", "\"panel\":\"project\"");
        m_search.clear();
        if (at->kind == "bin") openBin(at->id);
        else
            for (std::size_t i = 0; i < m_media.size(); ++i)
                if (m_media[i].id == at->id) {
                    openBin(m_media[i].bin);
                    m_selectedMedia = int(i);
                    m_picked = {at->id};
                    m_showItem = true;
                }
    }
    m_host.invalidate();
}

void Editor::openSequence(qd_id seq) {
    if (!m_project || !seq || seq == m_seq) return;
    stopPlayback();
    leaveSequence();
    m_seq = seq;
    m_in = m_out = -1;
    m_selected.clear();
    m_gap = {};
    qd_project_set_active_sequence(m_project, seq);
    const auto known = std::ranges::find(m_openSeqs, seq, &OpenSequence::id);
    const OpenSequence was = known != m_openSeqs.end() ? *known : OpenSequence{};
    for (std::size_t i = 0; i < 2; ++i) m_patchTo[i] = was.patchTo[i], m_patch[i] = was.patch[i];
    if (was.left) m_position = was.position;  // open already: it is as it was left
    refresh();
    startPlayback();
    if (was.left) {
        m_view.stop();
        m_pxPerSec = was.pxPerSec;
        m_scrollSec = was.scroll;
        m_in = was.in;
        m_out = was.out;
        m_videoScroll = was.videoScroll;
        m_audioScroll = was.audioScroll;
        seek(was.position);
    } else {
        zoomToSequence();
        keepOpenSequences();
    }
    m_host.invalidate();
}

void Editor::leaveSequence() {
    const auto it = std::ranges::find(m_openSeqs, m_seq, &OpenSequence::id);
    if (m_seq && it != m_openSeqs.end()) *it = {m_seq, true, m_position, m_scrollSec, m_pxPerSec, m_in, m_out, m_videoScroll, m_audioScroll, {m_patchTo[0], m_patchTo[1]}, {m_patch[0], m_patch[1]}};
}

// timelines.json: for each project's path, the sequences that had a tab when it was saved, in their order. The last fifty
// projects, so that it does not grow for ever.
namespace {
std::filesystem::path timelinesFile(const std::string& settings) { return std::filesystem::path(std::u8string(settings.begin(), settings.end())) / "timelines.json"; }
}  // namespace
void Editor::keepOpenSequences() {
    if (m_projectPath.empty()) return;
    const auto file = timelinesFile(m_host.settingsDir());
    std::ifstream in(file, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const auto had = Json::parse(ss.str());
    Json all = Json::array(), mine = Json::object(), open = Json::array();
    for (const OpenSequence& o : m_openSeqs) open.push(Json(o.id));
    mine["project"] = m_projectPath;
    mine["open"] = open;
    all.push(mine);
    if (had && had.value().isArray())
        for (const Json& one : had.value().asArray())
            if (one.at("project").asString() != m_projectPath && all.size() < 50) all.push(one);
    in.close();
    writeOwned(file, all.dump(1) + "\n", "which sequences are open");
}

void Editor::restoreOpenSequences() {
    if (m_projectPath.empty() || !prefBool("Timeline", kRestoreTabs, true)) return;
    std::ifstream in(timelinesFile(m_host.settingsDir()), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    const auto all = Json::parse(ss.str());
    if (!all || !all.value().isArray()) return;
    for (const Json& one : all.value().asArray()) {
        if (one.at("project").asString() != m_projectPath || !one.at("open").isArray()) continue;
        std::vector<OpenSequence> open;
        for (const Json& id : one.at("open").asArray())
            if (std::ranges::find(m_sequences, qd_id(id.asU64(0)), &SequenceView::id) != m_sequences.end()) open.push_back({.id = qd_id(id.asU64(0))});
        if (std::ranges::find(open, m_seq, &OpenSequence::id) == open.end()) open.push_back({.id = m_seq});
        m_openSeqs = std::move(open);
        return;
    }
}

// Its tab goes; the sequence stays in the project. The last one leaves the timeline empty.
void Editor::closeSequence(qd_id seq) {
    const auto it = std::ranges::find(m_openSeqs, seq, &OpenSequence::id);
    if (it == m_openSeqs.end()) return;
    const std::size_t at = std::size_t(it - m_openSeqs.begin());
    m_openSeqs.erase(it);
    keepOpenSequences();
    if (seq == m_seq) {
        if (!m_openSeqs.empty()) {
            openSequence(m_openSeqs[std::min(at, m_openSeqs.size() - 1)].id);
        } else {
            stopPlayback();
            m_seq = 0;
            m_in = m_out = -1;
            m_position = 0;
            m_selected.clear();
            m_gap = {};
            refresh();
        }
    }
    m_host.invalidate();
}

// ---------------------------------------------------------------- subclips
void Editor::makeSubclip() {
    std::string path, name;
    double in = -1, out = -1, fps = m_fps;
    if (m_sourceActive && !m_src.path.empty() && !m_src.offline && (m_src.in >= 0 || m_src.out >= 0)) {
        path = m_src.path;
        name = m_src.name;
        in = m_src.base + std::max(0.0, m_src.in);
        out = m_src.base + (m_src.out > m_src.in ? m_src.out : m_src.duration);
        fps = m_src.fps;
    } else
        for (const ClipView& c : m_clips)
            if (path.empty() && m_selected.count(c.id) && c.kind == "media" && !c.remapped) {
                path = c.media;
                name = c.name;
                in = c.sourceIn;
                out = c.sourceIn + c.duration * c.speed;
            }
    if (path.empty()) return;
    int n = 1;
    for (const MediaView& m : m_media) n += m.sub && m.path == path;
    char number[16];
    std::snprintf(number, sizeof number, " %03d", n);
    openSubclipDialog(0, path, name + ".Subclip" + number, in, out, fps);
}

void Editor::openSubclipDialog(qd_id item, const std::string& path, const std::string& name, double in, double out, double fps) {
    Dialog d;
    d.kind = "subclip";
    d.w = 420;
    d.h = item ? 268 : 244;
    d.flag["held"] = true;
    for (const MediaView& m : m_media)
        if (item && m.id == item) d.flag["held"] = m.held;
    d.text["name"] = name;
    d.text["path"] = path;
    d.text["in"] = timecode(in, fps);
    d.text["out"] = timecode(out, fps);
    d.text["fps"] = std::to_string(fps);
    d.text["item"] = std::to_string(item);
    d.flag["whole"] = false;
    m_dialog = d;
    typeWhenOpen("dlg:name", name);
    m_host.invalidate();
}

// ---------------------------------------------------------------- work on a thread of its own
void Editor::runWork(const std::string& title, const std::string& what, std::function<std::string(const std::function<void(double)>&)> work,
                     std::function<void(const std::string&)> done) {
    if (m_rendering || m_exporting || !m_project) return;
    if (m_pb) qd_playback_pause(m_pb);
    m_rendering = true;
    m_workCancel = false;
    m_renderProgress = 0.f;
    beginWork(title, what);
    if (m_renderThread.joinable()) m_renderThread.join();
    m_renderThread = std::thread([this, title, work = std::move(work), done = std::move(done)] {
        const std::string why = work([this](double p) {
            m_host.post([this, p] {
                m_renderProgress = float(p);
                sendCancel();
                m_host.invalidate();
            });
        });
        m_host.post([this, title, why, done] {
            if (m_renderThread.joinable() && m_renderThread.get_id() != std::this_thread::get_id()) m_renderThread.join();
            m_rendering = false;
            m_renderProgress = 1.f;
            const WorkEnd end = endWork();
            m_host.invalidate();
            if (end != WorkEnd::Finished) return;
            if (done) done(why);
            else if (!why.empty()) m_host.ask(title, why, 1);
        });
    });
}

void Editor::renderAudio() {
    const double from = m_in >= 0 && m_out > m_in ? m_in : 0, to = m_in >= 0 && m_out > m_in ? m_out : m_duration;
    qd_project* p = m_project;
    const qd_id seq = m_seq;
    runWork("Rendering the sound", timelineName(), [p, seq, from, to](const std::function<void(double)>& tell) {
        const auto pass = [](double v, void* user) { (*static_cast<const std::function<void(double)>*>(user))(v); };
        return qd_render_audio(p, seq, from, to, pass, const_cast<std::function<void(double)>*>(&tell)) == 1 ? std::string() : lastError();
    }, nullptr);
}

// ---------------------------------------------------------------- Scene Edit Detection
void Editor::detectScenes(const std::string& path, double from, double to, double sensitivity, std::function<void(std::vector<double>)> then) {
    auto cuts = std::make_shared<std::vector<double>>();
    runWork("Looking for the cuts", std::filesystem::path(path).filename().string(), [this, path, from, to, sensitivity, cuts](const std::function<void(double)>& tell) {
        std::vector<double> times(20000);
        const auto pass = [](double v, void* user) { (*static_cast<const std::function<void(double)>*>(user))(v); };
        const int n = qd_media_scene_cuts(m_project, path.c_str(), from, to, sensitivity, times.data(), int(times.size()), pass,
                                          const_cast<std::function<void(double)>*>(&tell));
        if (n < 0) return lastError();
        times.resize(std::size_t(std::min(n, int(times.size()))));
        *cuts = std::move(times);
        return std::string();
    }, [this, cuts, then](const std::string& why) {
        if (!why.empty()) m_host.ask("Scene Edit Detection", why, 1);
        else if (cuts->empty()) m_host.ask("Scene Edit Detection", "No cuts were found: this is one shot.", 1);
        else then(*cuts);
    });
}

// ---------------------------------------------------------------- Remove Pauses
void Editor::removePauses(const Dialog& d) {
    const double shortest = std::clamp(std::atof(d.text.at("shortest").c_str()), 0.1, 10.0), keep = std::clamp(std::atof(d.text.at("keep").c_str()), 0.0, 2.0);
    const double below = std::array{0.0, -30.0, -40.0, -50.0}[std::size_t(std::clamp(d.choice.at("below"), 0, 3))];
    const int then = d.choice.at("then");
    const bool part = m_in >= 0 && m_out > m_in;
    auto found = std::make_shared<std::vector<double>>();
    runWork("Listening for pauses", timelineName(), [p = m_project, seq = m_seq, from = part ? m_in : 0.0, to = part ? m_out : 0.0, below, shortest, keep, found](const std::function<void(double)>& tell) {
        found->resize(2 * 50000);
        const auto pass = [](double v, void* user) { (*static_cast<const std::function<void(double)>*>(user))(v); };
        const int n = qd_sequence_pauses(p, seq, from, to, below, shortest, keep, found->data(), int(found->size() / 2), pass, const_cast<std::function<void(double)>*>(&tell));
        found->resize(2 * std::size_t(std::clamp(n, 0, int(found->size() / 2))));
        return n < 0 ? lastError() : std::string();
    }, [this, found, then](const std::string& why) {
        if (!why.empty() || found->empty()) {
            m_host.ask("Remove Pauses", why.empty() ? "No pause as long as that was found." : why, 1);
            return;
        }
        int n = int(found->size() / 2);
        if (then == 2) {
            const Step oneStep(*this);
            for (std::size_t i = 0; i < found->size(); i += 2) {
                const std::string j = "{\"time\":" + std::to_string((*found)[i]) + ",\"duration\":" + std::to_string((*found)[i + 1] - (*found)[i]) + ",\"color\":\"orange\",\"type\":\"comment\",\"name\":\"Pause\"}";
                qd_marker_add(m_project, m_seq, 0, j.c_str());
            }
        } else if (n = qd_edit_remove_ranges(m_project, m_seq, found->data(), n, then == 0); n < 0) {
            m_host.ask("Remove Pauses", lastError(), 1);
            return;
        }
        const double before = m_duration;
        edited();
        std::string told = shownText(then == 2 ? "Pauses marked" : "Pauses removed") + ": " + std::to_string(n);
        if (before - m_duration > 1e-6) told += "  ·  " + shownText("shorter by") + " " + timecode(before - m_duration, m_fps);
        this->say(told);
    });
}

void Editor::acceptScenes(const Dialog& d) {
    const bool cut = d.flag.at("cut"), mark = d.flag.at("mark"), subs = d.flag.at("subs");
    const double sensitivity = std::clamp(std::atof(d.text.at("sense").c_str()) / 100.0, 0.0, 1.0);
    const qd_id clip = std::strtoull(d.text.at("clip").c_str(), nullptr, 10);
    const std::string path = d.text.at("path"), name = d.text.at("name");
    const double from = std::atof(d.text.at("from").c_str()), to = std::atof(d.text.at("to").c_str());
    detectScenes(path, from, to, sensitivity, [this, cut, mark, subs, clip, path, name, from, to](const std::vector<double>& cuts) {
        const Step oneStep(*this);
        bool ok = true;
        std::string why;
        const auto c = std::ranges::find(m_clips, clip, &ClipView::id);
        if (clip && c != m_clips.end()) {
            std::vector<double> on;
            for (const double t : cuts) on.push_back(c->reverse ? c->start + (c->sourceIn + c->duration * c->speed - t) / c->speed : c->start + (t - c->sourceIn) / c->speed);
            if (mark)
                for (const double t : on) {
                    const std::string j = "{\"time\":" + std::to_string(t) + ",\"color\":\"green\",\"type\":\"comment\"}";
                    qd_marker_add(m_project, m_seq, 0, j.c_str());
                }
            if (cut && qd_clip_cut_at(m_project, m_seq, clip, on.data(), int(on.size())) < 0) ok = false, why = lastError();
        }
        if (subs) {
            std::vector<double> ends = cuts;
            ends.push_back(to);
            double a = from;
            const qd_id bin = qd_bin_add(m_project, (name + " shots").c_str(), m_openBin && binOf(m_openBin) && binOf(m_openBin)->search.empty() ? m_openBin : 0);
            for (std::size_t i = 0; i < ends.size() && ok; ++i) {
                char number[16];
                std::snprintf(number, sizeof number, " %03d", int(i) + 1);
                if (ends[i] - a < 1e-6) continue;
                const qd_id made = qd_subclip_add(m_project, path.c_str(), (name + number).c_str(), a, ends[i]);
                if (!made) ok = false, why = lastError();
                else if (bin) qd_panel_move(m_project, &made, 1, bin);
                a = ends[i];
            }
        }
        edited();
        logEvent("Scene Edit Detection", std::to_string(cuts.size()) + " cuts");
        if (!ok) m_host.ask("Scene Edit Detection", why, 1);
    });
}

// ---------------------------------------------------------------- several clips to the timeline
void Editor::automateToSequence(const Dialog& d) {
    std::vector<int> items = pickedMedia();
    if (items.size() < 2 || d.choice.at("order") == 0) {  // as shown
        std::vector<int> shown;
        for (const ProjectRow& r : projectRows())
            if (r.item >= 0 && (items.size() < 2 || std::ranges::find(items, r.item) != items.end())) shown.push_back(r.item);
        items = shown;
    }
    const bool pictures = !d.flag.at("novideo"), sounds = !d.flag.at("noaudio");
    std::erase_if(items, [&](int i) {
        const MediaView& m = m_media[std::size_t(i)];
        return !m.online || !((m.hasVideo && pictures) || (m.hasAudio && sounds));
    });
    qd_id v = 0, a = 0;
    for (const TrackView& t : m_tracks) {
        if (t.locked) continue;
        qd_id& to = t.video ? v : a;
        if (!to || t.target) to = !to || !targeted(to) ? t.id : to;
    }
    std::vector<double> marks;
    for (const Json& m : m_markers)
        if (m.at("time").asNumber() >= m_position - 1e-6) marks.push_back(m.at("time").asNumber());
    std::ranges::sort(marks);
    const bool atMarkers = d.choice.at("place") == 1, insert = d.choice.at("how") == 1;
    const auto frames = [this](const std::string& n) { return std::max(0.0, std::round(std::atof(n.c_str()))) / std::max(1.0, m_fps); };
    const Step oneStep(*this);
    std::set<qd_id> made;
    double at = m_position;
    std::string why;
    std::size_t n = 0;
    for (const int i : items) {
        const MediaView& m = m_media[std::size_t(i)];
        if (atMarkers) {
            if (n >= marks.size()) break;
            at = marks[n];
        }
        ++n;
        const bool still = m.still || m.duration <= 0;
        double length = still ? std::max(0.04, frames(d.text.at("still"))) : m.duration, from = m.in;
        // Two clips that overlap by a transition's length meet in the middle of it, each with half of it left over.
        if (const double half = frames(d.text.at("overlap")) / 2; !atMarkers && !still && half > 0 && length > 4 * half) {
            if (n > 1) from += half, length -= half;
            if (n < items.size()) length -= half;
        }
        qd_id ids[8];
        const auto put = insert ? qd_edit_insert : qd_edit_overwrite;
        const int k = put(m_project, m_seq, m.path.c_str(), from, from + length, at, m.hasVideo && pictures ? v : 0, m.hasAudio && sounds ? a : 0, ids, 8);
        if (k < 0) {
            why = lastError();
            break;
        }
        for (int j = 0; j < k; ++j) made.insert(ids[j]);
        at += length;
    }
    m_selected = made;
    refresh();
    if (d.flag.at("vtrans") && anySelectedOnTrack(true)) applyTransition(true);
    if (d.flag.at("atrans") && anySelectedOnTrack(false)) applyTransition(false);
    m_position = at;
    edited();
    if (!why.empty()) m_host.ask("Automate to Sequence", "The clip was not placed:\n" + why, 1);
}

bool Editor::targeted(qd_id track) const {
    return std::ranges::any_of(m_tracks, [track](const TrackView& t) { return t.id == track && t.target; });
}

// ---------------------------------------------------------------- dialogs
bool Editor::isToolDialog(std::string_view kind) {
    for (const std::string_view k : {"seq-settings", "project-settings", "find", "subclip", "merge", "scenes", "automate", "channels", "interpret", "transcribe", "pauses"})
        if (k == kind) return true;
    return false;
}

bool Editor::openToolDialog(const std::string& kind) {
    Dialog d;
    d.kind = kind;
    d.w = 380;
    if (kind == "seq-settings") {
        int w = 0, h = 0, num = 0, den = 0, rate = 0;
        if (!m_seq || !qd_sequence_format(m_project, m_seq, &w, &h, &num, &den, &rate)) return false;
        d.w = 420;
        d.h = 274;
        d.text["w"] = std::to_string(w);
        d.text["h"] = std::to_string(h);
        d.choice["rate"] = -1;
        for (int i = 0; i < int(std::size(kRates)); ++i)
            if (std::fabs(double(num) / den - double(kRates[i].num) / kRates[i].den) < 0.0005) d.choice["rate"] = i;
        char now[32];
        std::snprintf(now, sizeof now, "%.3f fps", double(num) / den);
        d.text["now"] = now;
        d.text["num"] = std::to_string(num);
        d.text["den"] = std::to_string(den);
        d.choice["sound"] = int(std::ranges::find(kSound, rate) - std::begin(kSound)) % int(std::size(kSound));
        d.flag["scale"] = true;
    } else if (kind == "find") {
        d.w = 520;
        d.h = 284;
        d.text["words"] = m_foundWords;
        d.text["words2"] = "";
        d.choice["column"] = d.choice["column2"] = d.choice["how"] = d.choice["how2"] = 0;
        d.choice["match"] = 0;
        d.flag["case"] = false;
        d.text["result"] = "";
        d.choice["where"] = m_focus == "timeline" ? 1 : 0;
        m_foundLast = 0;
        typeWhenOpen("dlg:words", m_foundWords);
    } else if (kind == "merge") {
        d.h = 270;
        d.choice["by"] = 3;
        d.flag["drop"] = false;
    } else if (kind == "pauses") {
        d.w = 420;
        d.h = 270;
        d.text["shortest"] = "0.50";
        d.text["keep"] = "0.15";
    } else if (kind == "scenes") {
        std::string path, name;
        double from = 0, to = 0;
        qd_id clip = 0;
        for (const ClipView& c : m_clips)
            if (!clip && m_scenesOnTimeline && m_selected.count(c.id) && m_tracks[c.track].video && c.kind == "media" && !c.remapped) {
                clip = c.id;
                path = c.media;
                name = c.name;
                from = c.sourceIn;
                to = c.sourceIn + c.duration * c.speed;
            }
        if (!clip)
            if (const auto items = pickedMedia(); !items.empty()) {
                const MediaView& m = m_media[std::size_t(items.front())];
                path = m.path;
                name = m.name;
                from = m.in;
                to = m.in + m.duration;
            }
        if (path.empty()) return false;
        d.h = clip ? 236 : 172;
        d.text["path"] = path;
        d.text["name"] = name;
        d.text["from"] = std::to_string(from);
        d.text["to"] = std::to_string(to);
        d.text["clip"] = std::to_string(clip);
        d.text["sense"] = "50";
        d.flag["cut"] = clip != 0;
        d.flag["mark"] = false;
        d.flag["subs"] = clip == 0;
    } else if (kind == "project-settings") {
        d.w = 470;
        d.h = 378;
        d.choice["ingest"] = ingestWay();
        d.choice["display"] = std::clamp(std::atoi(prefString("Project", "Display format", "0").c_str()), 0, int(timeFormats(m_fps).size()) - 1);
        d.choice["audio"] = prefString("Project", "Audio display", "Audio samples") == "Milliseconds";
        d.choice["renderer"] = 0;
        for (std::size_t i = 0; i < rendererChoices().size(); ++i)
            if (rendererChoices()[i] == prefString("Graphics", "Renderer", rendererChoices().front())) d.choice["renderer"] = int(i);
        d.text["action"] = prefString("Project", "Action safe", "10");
        d.text["title"] = prefString("Project", "Title safe", "20");
        const Json now = parse(qd_proxies_settings_json(m_project));
        d.flag["proxies"] = now.at("automatic").isBool() ? now.at("automatic").asBool() : now.at("automatic").asNumber(0) != 0;
        d.choice["proxy"] = 0;
        const Json all = parse(qd_proxy_presets_json());
        if (all.isArray())
            for (std::size_t i = 0; i < all.size(); ++i)
                if (all.asArray()[i].at("id").asString() == now.at("preset").asString()) d.choice["proxy"] = int(i);
    } else if (kind == "automate") {
        d.w = 400;
        d.h = 388;
        d.text["overlap"] = "0";
        d.text["still"] = std::to_string(std::lround(std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str())) * m_fps));
        d.flag["novideo"] = d.flag["noaudio"] = false;
        d.choice["order"] = 0;
        d.choice["place"] = 0;
        d.choice["how"] = 0;
        d.flag["vtrans"] = false;
        d.flag["atrans"] = false;
    } else if (kind == "channels") {
        d.h = 246;
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id) && !m_tracks[c.track].video) d.choice["as"] = int(clipState(c.id).at("channels").asNumber(0));
    } else {
        return false;
    }
    m_dialog = d;
    m_host.invalidate();
    return true;
}

void Editor::paintToolDialog(const Rect& card) {
    Dialog& d = *m_dialog;
    const float x = card.x + 16, by = card.bottom() - 37;
    const auto row = [&](int i) { return card.y + 55 + float(i) * 34; };
    const auto label = [&](const char* s, int i) { text(s, {x, row(i) + 5, 110, 14}, 12, C::textMuted); };
    const Rect wide{card.x + 134, 0, card.w - 150, 24};
    const auto field = [&](int i, float w = 0) { return Rect{wide.x, row(i), w > 0 ? w : wide.w, 24}; };
    const char* ok = "OK";
    if (d.kind == "seq-settings") {
        dialogFrame(card, "Sequence Settings");
        label("Frame Size", 0);
        numericField("dlg:w", field(0, 70), d.text["w"], 2, 16, 16384, nullptr);
        text("×", {wide.x + 78, row(0) + 5, 12, 14}, 12, C::textFaint, 400, 1);
        numericField("dlg:h", {wide.x + 98, row(0), 70, 24}, d.text["h"], 2, 16, 16384, nullptr);
        label("Frame Rate", 1);
        std::vector<std::string> rates;
        for (const Rate& r : kRates) rates.push_back(r.name);
        choiceField("dlg:rate", field(1), rates, d.choice["rate"]);
        if (d.choice["rate"] < 0) text(d.text["now"], {wide.x + 8, row(1) + 5, 120, 14}, 12, C::text);
        label("Sample Rate", 2);
        std::vector<std::string> sounds;
        for (const int s : kSound) sounds.push_back(std::to_string(s) + " Hz");
        choiceField("dlg:sound", field(2), sounds, d.choice["sound"]);
        checkBox("dlg:scale", x, row(3) + 4, d.flag["scale"], "Scale motion effects proportionally");
        text("Clips keep their times.", {x, row(4) + 2, card.w - 32, 14}, 11, C::textFaint);
    } else if (d.kind == "find") {
        dialogFrame(card, "Find");
        const float cw = 128, full = card.w - 32 - 2 * (cw + 8);
        const char* heads[] = {"Column", "Operator", "Find what"};
        for (int i = 0; i < 3; ++i) text(heads[i], {x + float(i) * (cw + 8), row(0) - 4, cw, 14}, 11, C::textMuted);
        for (int i = 0; i < 2; ++i) {
            const std::string n = i ? "2" : "";
            const float fy = row(0) + 14 + float(i) * 32;
            choiceField("dlg:column" + n, {x, fy, cw, 24}, findColumns(), d.choice["column" + n]);
            choiceField("dlg:how" + n, {x + cw + 8, fy, cw, 24}, {"Contains", "Starts with", "Ends with", "Matches exactly", "Contains no"}, d.choice["how" + n]);
            textField("dlg:words" + n, {x + 2 * (cw + 8), fy, full, 24}, d.text["words" + n]);
        }
        label("Match", 3);
        choiceField("dlg:match", field(3, 128), {"All", "Any"}, d.choice["match"]);
        checkBox("dlg:case", wide.x + 144, row(3) + 4, d.flag["case"], "Case Sensitive");
        label("Look in", 4);
        choiceField("dlg:where", field(4, 128), {"Project", "Timeline"}, d.choice["where"]);
        text(d.text["result"], {x, by + 5, 130, 14}, 12, C::textMuted);
        ok = "Find Next";
    } else if (d.kind == "subclip") {
        const bool edit = d.text["item"] != "0";
        dialogFrame(card, edit ? "Edit Subclip" : "Make Subclip");
        label("Name", 0);
        textField("dlg:name", field(0), d.text["name"]);
        const bool whole = d.flag["whole"];
        label("Start", 1);
        label("End", 2);
        if (whole) {
            text(d.text["in"], {wide.x + 8, row(1) + 5, 120, 14}, 12, C::textOff, 400, 0, true);
            text(d.text["out"], {wide.x + 8, row(2) + 5, 120, 14}, 12, C::textOff, 400, 0, true);
        } else {
            textField("dlg:in", field(1, 110), d.text["in"]);
            textField("dlg:out", field(2, 110), d.text["out"]);
        }
        checkBox("dlg:held", x, row(3) + 2, d.flag["held"], "Restrict Trims to Subclip", !whole);
        if (edit) checkBox("dlg:whole", x, row(3) + 28, d.flag["whole"], "Convert to the whole file");
    } else if (d.kind == "merge") {
        dialogFrame(card, "Merge Clips");
        const char* ways[] = {"Clip Start", "Clip End", "Clip Marker", "Audio"};
        text("Synchronize Point", {x, card.y + 56, 200, 13}, 11, C::textFaint, 600);
        for (int i = 0; i < 4; ++i)
            radio("dlg:by" + std::to_string(i), x, card.y + 80 + float(i) * 26, d.choice["by"] == i, ways[i], [this, i] { m_dialog->choice["by"] = i; });
        checkBox("dlg:drop", x, card.y + 192, d.flag["drop"], "Remove the sound that came with the video");
    } else if (d.kind == "scenes") {
        const bool clip = d.text["clip"] != "0";
        dialogFrame(card, clip ? "Scene Edit Detection" : "Analyze Content");
        if (clip) {
            checkBox("dlg:cut", x, row(0), d.flag["cut"], "Cut the clip at each cut that is found");
            checkBox("dlg:mark", x, row(0) + 28, d.flag["mark"], "Put a marker at each cut");
            checkBox("dlg:subs", x, row(0) + 56, d.flag["subs"], "Make a bin with a subclip for each shot");
        } else {
            text("Finds the shots and makes a bin with a subclip for each.", {x, row(0), card.w - 32, 14}, 12, C::textMuted);
        }
        const float sy = clip ? row(0) + 90 : row(1);
        text("Sensitivity", {x, sy + 5, 110, 14}, 12, C::textMuted);
        numericField("dlg:sense", {wide.x, sy, 70, 24}, d.text["sense"], 5, 0, 100, nullptr);
        text("%", {wide.x + 78, sy + 5, 20, 14}, 12, C::textFaint);
        ok = "Analyze";
    } else if (d.kind == "project-settings") {
        dialogFrame(card, "Project Settings");
        label("Renderer", 0);
        choiceField("dlg:renderer", field(0), rendererChoices(), d.choice["renderer"]);
        label("Display format", 1);
        choiceField("dlg:display", field(1), timeFormats(m_fps), d.choice["display"]);
        label("Audio display", 2);
        choiceField("dlg:audio", field(2), {"Audio samples", "Milliseconds"}, d.choice["audio"]);
        label("Title Safe Area", 3);
        numericField("dlg:title", field(3, 70), d.text["title"], 1, 0, 90, nullptr);
        text("%", {wide.x + 78, row(3) + 5, 20, 14}, 12, C::textFaint);
        label("Action Safe Area", 4);
        numericField("dlg:action", field(4, 70), d.text["action"], 1, 0, 90, nullptr);
        text("%", {wide.x + 78, row(4) + 5, 20, 14}, 12, C::textFaint);
        m_c->fillRect({x, row(5) + 2, card.w - 32, 1}, T(C::divider));
        text("Ingest", {x, row(5) + 21, 110, 14}, 12, C::textMuted);
        choiceField("dlg:ingest", {wide.x, row(5) + 16, wide.w, 24}, ingestWays(), d.choice["ingest"]);
        d.flag["proxies"] = d.choice["ingest"] >= 3;
        std::vector<std::string> presets;
        if (const Json all = parse(qd_proxy_presets_json()); all.isArray())
            for (const Json& p : all.asArray()) presets.push_back(p.at("name").asString());
        if (d.flag["proxies"]) {
            choiceField("dlg:proxy", {wide.x, row(6) + 16, wide.w, 24}, presets, d.choice["proxy"]);
            text("Preset", {x, row(6) + 21, 110, 14}, 12, C::textMuted);
        }
    } else if (d.kind == "automate") {
        dialogFrame(card, "Automate to Sequence");
        label("Order", 0);
        choiceField("dlg:order", field(0), {"As Shown", "As Selected"}, d.choice["order"]);
        label("Placement", 1);
        choiceField("dlg:place", field(1), {"One After Another", "At the Markers"}, d.choice["place"]);
        label("Method", 2);
        choiceField("dlg:how", field(2), {"Overwrite", "Insert"}, d.choice["how"]);
        label("Clip Overlap", 3);
        numericField("dlg:overlap", {wide.x, row(3), 70, 24}, d.text["overlap"], 1, 0, 1000, nullptr);
        text("frames", {wide.x + 78, row(3) + 5, 90, 14}, 12, C::textFaint);
        label("Still Clip Duration", 4);
        numericField("dlg:still", {wide.x, row(4), 70, 24}, d.text["still"], 1, 1, 100000, nullptr);
        text("frames", {wide.x + 78, row(4) + 5, 90, 14}, 12, C::textFaint);
        checkBox("dlg:vtrans", x, row(5) + 2, d.flag["vtrans"], "Apply Default Video Transition");
        checkBox("dlg:atrans", x, row(5) + 28, d.flag["atrans"], "Apply Default Audio Transition");
        checkBox("dlg:noaudio", x, row(5) + 54, d.flag["noaudio"], "Ignore Audio");
        checkBox("dlg:novideo", x, row(5) + 80, d.flag["novideo"], "Ignore Video");
    } else if (d.kind == "pauses") {
        dialogFrame(card, "Remove Pauses");
        label("Shortest pause", 0);
        numericField("dlg:shortest", {wide.x, row(0), 70, 24}, d.text["shortest"], 0.05, 0.1, 10, nullptr);
        text("seconds", {wide.x + 78, row(0) + 5, 90, 14}, 12, C::textFaint);
        label("Keep each side", 1);
        numericField("dlg:keep", {wide.x, row(1), 70, 24}, d.text["keep"], 0.01, 0, 2, nullptr);
        text("seconds", {wide.x + 78, row(1) + 5, 90, 14}, 12, C::textFaint);
        label("Quieter than", 2);
        choiceField("dlg:below", {wide.x, row(2), wide.w, 24}, {"Found from the sound", "-30 dB", "-40 dB", "-50 dB"}, d.choice["below"]);
        label("Then", 3);
        choiceField("dlg:then", {wide.x, row(3), wide.w, 24}, {"Remove them and close the gaps", "Remove them and leave the gaps", "Only mark them"}, d.choice["then"]);
        text(m_in >= 0 && m_out > m_in ? "Between the In and Out points, on every track that is not locked." : "On every track that is not locked.", {x, row(4) + 2, card.w - 32, 14}, 11, C::textFaint);
        ok = d.choice["then"] == 2 ? "Mark" : "Remove";
    } else if (d.kind == "transcribe") {
        dialogFrame(card, d.text["path"].empty() ? "Create Captions" : "Transcribe");
        paintTranscribe(card);
        ok = "Create";
    } else if (d.kind == "interpret") {
        dialogFrame(card, "Interpret Footage");
        paintInterpret(card);
    } else if (d.kind == "channels") {
        dialogFrame(card, "Audio Channels");
        for (int i = 0; i < int(std::size(kChannels)); ++i)
            radio("dlg:as" + std::to_string(i), x, card.y + 58 + float(i) * 28, d.choice["as"] == i, kChannels[i], [this, i] { m_dialog->choice["as"] = i; });
    }
    d.primary = [this] { acceptDialog(); };
    const char* away = d.kind == "find" ? "Close" : "Cancel";
    const float ow = buttonWidth(ok, 53, 700), cw = buttonWidth(away, 59, 700);
    const Rect awayAt{card.right() - 16 - cw, by, cw, 24}, okAt{awayAt.x - 8 - ow, by, ow, 24};
    dialogButton("dlg:cancel", awayAt, away, false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
    dialogButton("dlg:ok", okAt, ok, true, [this] { acceptDialog(); });
}

bool Editor::acceptToolDialog() {
    if (!m_dialog) return false;
    const Dialog d = *m_dialog;
    if (d.kind == "find") {  // it stays open, for the next one
        m_foundWords = d.text.at("words");
        m_findRule = {{d.choice.at("column"), d.choice.at("how"), d.text.at("words")}, {d.choice.at("column2"), d.choice.at("how2"), d.text.at("words2")}, d.choice.at("match") == 1, d.flag.at("case")};
        if (m_foundWords.empty() && !d.text.at("words2").empty()) std::swap(m_findRule->first, m_findRule->second);
        findNext(m_foundWords.empty() ? d.text.at("words2") : m_foundWords, d.choice.at("where") == 1);
        m_findRule.reset();
        return true;
    }
    const auto close = [this] {
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
    };
    const auto say = [this, &d](const std::string& why) {
        m_host.ask(d.kind == "seq-settings" ? "Sequence Settings" : d.kind == "merge" ? "Merge Clips" : d.kind == "channels" ? "Audio Channels" : "Subclip", why, 1);
        return false;
    };
    if (d.kind == "interpret") return acceptInterpret(d);
    if (d.kind == "transcribe") return acceptTranscribe(d);
    if (d.kind == "project-settings") {
        m_prefs[prefKey("Project", "Display format")] = std::to_string(d.choice.at("display"));
        m_prefs[prefKey("Project", "Audio display")] = std::string(d.choice.at("audio") == 1 ? "Milliseconds" : "Audio samples");
        m_prefs[prefKey("Project", "Title safe")] = d.text.at("title");
        m_prefs[prefKey("Project", "Ingest")] = ingestWays()[std::size_t(std::clamp(d.choice.at("ingest"), 0, 4))];
        m_prefs[prefKey("Project", "Action safe")] = d.text.at("action");
        const auto renderers = rendererChoices();
        if (const std::string to = renderers[std::size_t(std::clamp(d.choice.at("renderer"), 0, int(renderers.size()) - 1))]; to != prefString("Graphics", "Renderer", renderers.front())) {
            m_prefs[prefKey("Graphics", "Renderer")] = to;
            applyRenderBackend();
        }
        savePrefs();
        const Json all = parse(qd_proxy_presets_json()), now = parse(qd_proxies_settings_json(m_project));
        if (all.isArray() && all.size() > 0) {
            std::string dir = now.at("directory").asString();
            if (dir.empty()) dir = m_projectPath.empty() ? m_host.documentsDir() + "/FilmDraft Pro/Proxies" : u8str(u8path(m_projectPath).parent_path() / "Proxies");
            qd_proxies_configure(m_project, dir.c_str(), all.asArray()[std::size_t(std::clamp(d.choice.at("proxy"), 0, int(all.size()) - 1))].at("id").asString().c_str(), d.flag.at("proxies"));
        }
        close();
        return true;
    }
    if (d.kind == "seq-settings") {
        const int i = d.choice.at("rate");
        const int num = i < 0 ? std::atoi(d.text.at("num").c_str()) : kRates[std::size_t(i)].num, den = i < 0 ? std::atoi(d.text.at("den").c_str()) : kRates[std::size_t(i)].den;
        if (qd_sequence_set_format(m_project, m_seq, std::atoi(d.text.at("w").c_str()), std::atoi(d.text.at("h").c_str()), num, den,
                                   kSound[std::size_t(d.choice.at("sound"))], d.flag.at("scale")) != 1)
            return say(lastError());  // the numbers stay to be put right
        close();
        newFormat();
        return true;
    }
    if (d.kind == "subclip") {
        const double fps = std::atof(d.text.at("fps").c_str());
        const bool whole = d.flag.at("whole");
        const double in = typedTime(d.text.at("in"), fps), out = typedTime(d.text.at("out"), fps);
        if (!whole && (in < 0 || out < 0)) return say("Type the times as 00:00:05:00.");
        const qd_id item = std::strtoull(d.text.at("item").c_str(), nullptr, 10);
        const Step one(*this);
        const qd_id made = item ? 0 : qd_subclip_add(m_project, d.text.at("path").c_str(), d.text.at("name").c_str(), in, out);
        if (!(item ? qd_subclip_edit(m_project, item, d.text.at("name").c_str(), in, out, whole) == 1 : made != 0)) return say(lastError());
        if (!whole) qd_subclip_hold(m_project, item ? item : made, d.flag.at("held"));
        close();
        edited();
        return true;
    }
    close();
    if (d.kind == "scenes") acceptScenes(d);
    else if (d.kind == "pauses") removePauses(d);
    else if (d.kind == "automate") automateToSequence(d);
    else if (d.kind == "merge") {
        const std::vector<qd_id> sel(m_selected.begin(), m_selected.end());
        const bool ok = qd_clips_merge(m_project, m_seq, sel.data(), int(sel.size()), d.choice.at("by"), d.flag.at("drop")) == 1;
        const std::string why = ok ? std::string() : lastError();
        edited();
        if (!ok) return say(why);
    } else if (d.kind == "channels") {
        const Step oneStep(*this);
        for (const ClipView& c : std::vector(m_clips))
            if (m_selected.count(c.id) && !m_tracks[c.track].video && qd_clip_set_channels(m_project, m_seq, c.id, d.choice.at("as")) != 1) return say(lastError());
        edited();
    }
    m_host.invalidate();
    return true;
}

// The open sequence has another frame or rate: its playback is made again, at the same place.
void Editor::newFormat() {
    const double at = m_position;
    stopPlayback();
    edited();
    startPlayback();
    seek(at);
}

// Undo and redo can bring back another frame: the playback is made for one size and rate.
void Editor::keepFormat() {
    if (m_pb && m_pbFormat != std::tuple{m_seqW, m_seqH, m_fps}) newFormat();
}

// ---------------------------------------------------------------- the commands
// The timeline as other programs read it.
void Editor::exportTimeline(const std::string& kind) {
    struct Way { const char *kind, *title; };
    static constexpr Way kWays[] = {{"edl", "Edit Decision List (CMX 3600)"}, {"xml", "Final Cut Pro XML"}, {"fcpxml", "FCPXML"}, {"otio", "OpenTimelineIO"}};
    const auto way = std::ranges::find_if(kWays, [&](const Way& w) { return kind == w.kind; });
    if (way == std::end(kWays) || !m_project || !m_seq) return;
    const std::string path = m_host.saveFile("Export Timeline", {{way->title, "*." + kind}}, kind, m_seqName);
    if (path.empty()) return;
    if (qd_sequence_export_interchange(m_project, m_seq, path.c_str()) == 1) logEvent("Export Timeline", path);
    else (void)m_host.ask("Export Timeline", qd_last_error(), 1);
}

// One line for each marker: its name, where it stands, how long it is, its kind and what is written in it.
void Editor::exportMarkers() {
    const std::string path = m_host.saveFile("Export Markers", {{"Comma-separated text", "*.csv"}}, "csv", m_seqName + " markers");
    if (path.empty()) return;
    const auto field = [](const std::string& s) {
        std::string out = "\"";
        for (const char c : s) out += c == '"' ? "\"\"" : std::string(1, c);
        return out + "\"";
    };
    std::ofstream out(u8path(path), std::ios::binary | std::ios::trunc);
    out << "\xEF\xBB\xBFName,In,Out,Duration,Type,Comment\r\n";
    for (const Json& m : m_markers) {
        const double at = m.at("time").asNumber(), length = m.at("duration").asNumber(0);
        const auto said = [&](const char* k) { return m.at(k).isString() ? m.at(k).asString() : std::string(); };
        out << field(said("name")) << ',' << shownTime(at) << ',' << shownTime(at + length) << ',' << shownTime(length) << ',' << field(said("type")) << ',' << field(said("comment")) << "\r\n";
    }
    out.flush();
    if (!out) (void)m_host.ask("Export Markers", shownText("The file could not be written") + ":\n" + path, 1);
    else logEvent("Export Markers", path);
}

bool Editor::toolCommand(const std::string& cmd) {
    if (cmd == "Sequence Settings…") openToolDialog("seq-settings");
    else if (cmd == "Find…") openToolDialog("find");
    else if (cmd == "Merge Clips…") openToolDialog("merge");
    else if (cmd == "Remove Pauses…") openToolDialog("pauses");
    else if (cmd == "Automate to Sequence…") openToolDialog("automate");
    else if (cmd == "Audio Channels…") openToolDialog("channels");
    else if (cmd == "Scene Edit Detection…" || cmd == "Analyze Content…") {
        m_scenesOnTimeline = cmd[0] == 'S';
        openToolDialog("scenes");
    } else if (cmd == "Make Subclip…") makeSubclip();
    else if (cmd == "Edit Subclip…") {
        const MediaView& m = m_media[std::size_t(pickedMedia().front())];
        openSubclipDialog(m.id, m.path, m.name, m.in, m.in + m.duration, m.fps > 0 ? m.fps : m_fps);
    } else if (cmd == "Refresh All Projects") {
        const int n = qd_media_refresh(m_project);
        refresh();
        if (m_pb) qd_playback_refresh(m_pb);
        logEvent("Project refreshed", std::to_string(std::max(0, n)) + " files read again");
    } else if (cmd == "Ripple Sequence Markers") {
        m_prefs[prefKey("Timeline view", "Ripple Sequence Markers")] = !shows("Ripple Sequence Markers", false);
        savePrefs();
        qd_set_ripple_markers(m_project, shows("Ripple Sequence Markers", false));
        m_host.invalidate();
    } else if (cmd == "Edit Original") {
        for (const auto& f : pickedFiles()) m_host.openFile(f);
    } else if (cmd == "Make Offline…") {
        const auto files = pickedFiles();
        if (m_host.ask("Make Offline", "Make this media offline? The clips stay with everything done to them, the files stay on the disk, and Link Media brings them back.", 2,
                       {"Make Offline", "Cancel"}) != 0)
            return true;
        std::vector<const char*> list;
        for (const auto& f : files) list.push_back(f.c_str());
        if (qd_media_set_offline(m_project, list.data(), int(list.size()), 1) != 1) m_host.ask("Make Offline", lastError(), 1);
        closeSource();
        edited();
    } else if (cmd == "Import from Media Browser") {
        checkThenImport(std::vector<std::string>(m_browsePicked.begin(), m_browsePicked.end()));
        m_browsePicked.clear();
    } else if (cmd == "New Search Bin…") {
        askText("New Search Bin", m_search, [this](const std::string& words) {
            if (words.empty()) return;
            if (!qd_search_bin_add(m_project, words.c_str(), 0)) m_host.ask("New Search Bin", lastError(), 1);
            m_search.clear();
            edited();
        });
    } else if (cmd.starts_with("timeline:")) {
        exportTimeline(cmd.substr(9));
    } else if (cmd == "Export Markers…") {
        exportMarkers();
    } else if (cmd.starts_with("make:")) {
        makeItem(cmd.substr(5));
    } else if (cmd == "New Bin From Selection") {
        const Step one(*this);
        std::vector<qd_id> items;
        for (const int i : pickedMedia()) items.push_back(m_media[std::size_t(i)].id);
        const BinView* in = binOf(m_openBin);
        const qd_id bin = qd_bin_add(m_project, nullptr, in && in->search.empty() ? in->id : 0);
        if (bin && !items.empty()) qd_panel_move(m_project, items.data(), int(items.size()), bin);
        edited();
    } else if (cmd == "New Bin") {
        const BinView* in = binOf(m_openBin);
        if (qd_bin_add(m_project, nullptr, in && in->search.empty() ? in->id : 0)) edited();
    } else if (cmd == "Render Effects In to Out") renderPreviews(m_in, m_out, true);
    else if (cmd == "Render Audio") renderAudio();
    else if (cmd == "Play Around") {
        if (!m_pb) return true;
        const double before = std::max(0.0, std::atof(prefString("Playback", "Preroll", "2").c_str())), after = std::max(0.0, std::atof(prefString("Playback", "Postroll", "2").c_str()));
        const double at = m_position;
        seek(std::max(0.0, at - (before > 0 ? before : 2)));
        m_around = {std::min(m_duration, at + (after > 0 ? after : 2)), at};
        qd_playback_play(m_pb, 1.0);
    } else if (cmd == "Toggle Full Screen") {
        m_fullScreen = !m_fullScreen;
        m_host.setFullScreen(m_fullScreen);
        m_host.invalidate();
    } else if (cmd == "Toggle All Source Video" || cmd == "Toggle All Source Audio") {
        bool& on = m_patch[cmd.ends_with("Audio")];
        on = !on;
        m_host.invalidate();
    } else return sequenceToolCommand(cmd) || jobCommand(cmd) || itemCommand(cmd);
    return true;
}

std::optional<bool> Editor::toolEnabled(const std::string& cmd) const {
    const bool idle = m_project && !m_exporting && !m_rendering;
    if (cmd == "Sequence Settings…" || cmd == "Play Around" || cmd == "Toggle Full Screen") return idle && m_seq != 0;
    if (cmd == "Remove Pauses…") return idle && std::ranges::any_of(m_clips, [this](const ClipView& c) { return !m_tracks[c.track].video; });
    if (cmd == "Render Audio") return idle && m_seq != 0 && m_duration > 0;
    if (cmd == "Render Effects In to Out") return idle && m_in >= 0 && m_out > m_in;
    if (cmd == "Find…" || cmd == "Refresh All Projects" || cmd == "Ripple Sequence Markers" || cmd == "New Bin" || cmd == "New Search Bin…" || cmd.starts_with("make:")) return idle;
    if (cmd.starts_with("timeline:") || cmd == "Export Markers…") return idle && m_seq != 0;
    if (cmd == "New Bin From Selection") return idle && !pickedMedia().empty();
    if (cmd == "Toggle All Source Video" || cmd == "Toggle All Source Audio") return m_project != nullptr;
    if (cmd == "Edit Original" || cmd == "Make Offline…") return idle && !pickedFiles().empty();
    if (cmd == "Import from Media Browser") return idle && !m_browsePicked.empty();
    if (cmd == "Automate to Sequence…") return idle && m_seq != 0 && std::ranges::any_of(m_media, &MediaView::online);
    if (cmd == "Audio Channels…") return idle && anySelectedOnTrack(false);
    if (cmd == "Merge Clips…") {
        int pictures = 0, sounds = 0;
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id)) ++(m_tracks[c.track].video ? pictures : sounds);
        return idle && pictures <= 1 && sounds >= 1 && pictures + sounds >= 2;
    }
    if (cmd == "Scene Edit Detection…")
        return idle && std::ranges::any_of(m_clips, [this](const ClipView& c) { return m_selected.count(c.id) && m_tracks[c.track].video && c.kind == "media" && !c.remapped; });
    const auto items = pickedMedia();
    if (cmd == "Analyze Content…") return idle && !items.empty() && m_media[std::size_t(items.front())].hasVideo && !m_media[std::size_t(items.front())].still && m_media[std::size_t(items.front())].online;
    if (cmd == "Edit Subclip…") return idle && !items.empty() && m_media[std::size_t(items.front())].sub;
    if (cmd == "Make Subclip…")
        return idle && ((m_sourceActive && !m_src.path.empty() && !m_src.offline && (m_src.in >= 0 || m_src.out >= 0)) ||
                        std::ranges::any_of(m_clips, [this](const ClipView& c) { return m_selected.count(c.id) && c.kind == "media" && !c.remapped; }));
    if (const auto can = sequenceToolEnabled(cmd)) return can;
    if (const auto can = jobEnabled(cmd)) return can;
    return itemEnabled(cmd);
}

std::string Editor::toolDisabledReason(const std::string& cmd) const {
    if (itemEnabled(cmd)) return itemDisabledReason(cmd);
    if (jobEnabled(cmd)) return jobWhy(cmd);
    if (m_project && sequenceToolEnabled(cmd)) return sequenceToolWhy(cmd);
    if (!m_project) return "open or make a project first";
    if (m_exporting) return "wait for the export to finish";
    if (m_rendering) return "wait for the render to finish";
    if (cmd == "Render Effects In to Out") return "set In and Out points first";
    if (cmd == "Remove Pauses…") return "there is no sound in the timeline";
    if (cmd == "Render Audio" && m_seq) return "there is nothing in the timeline";
    if (cmd == "Edit Original" || cmd == "Make Offline…") return "select a clip first";
    if (cmd == "Import from Media Browser") return "select a file in the Media Browser first";
    if (cmd == "Automate to Sequence…" && m_seq) return "import some media first";
    if (cmd == "Audio Channels…") return "select an audio clip first";
    if (cmd == "Merge Clips…") return "select one video clip and the sound that belongs to it";
    if (cmd == "Scene Edit Detection…") return "select a video clip first";
    if (cmd == "Analyze Content…") return "select a video in the Project panel first";
    if (cmd == "Edit Subclip…") return "select a subclip in the Project panel first";
    if (cmd == "Make Subclip…") return "select a clip, or set In and Out in the Source Monitor";
    return "open a sequence first";
}

// ---------------------------------------------------------------- the picture over the whole screen
void Editor::paintFullScreen(float w, float h) {
    m_c->clear(T(C::black));
    takePicture(true);
    drawPicture(true, {0, 0, w, h});
    hit({0, 0, w, h}, "full:picture").dbl = [this](const Mouse&) { command("Toggle Full Screen"); };
}

}  // namespace fd
