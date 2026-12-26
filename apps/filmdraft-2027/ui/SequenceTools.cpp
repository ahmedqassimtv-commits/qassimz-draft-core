// FilmDraft Pro 2027 - what works on a whole sequence or a whole project at once: the Sequence Index panel, Simplify
// Sequence, joining through edits, closing the empty stretches, clearing out what no sequence uses.
#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

std::string timecode(double seconds, double fps);  // Panels.cpp
Color markerColor(const std::string& c);           // PanelsMore.cpp

namespace {
std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
// Everything between the two ends is one step to undo.
struct OneStep {
    qd_project* p;
    const char* name;
    OneStep(qd_project* project, const char* label) : p(project), name(label) { qd_history_group(p, 1, name); }
    ~OneStep() { qd_history_group(p, 0, name); }
    OneStep(const OneStep&) = delete;
    OneStep& operator=(const OneStep&) = delete;
};
std::string csv(std::string s) {
    if (s.find_first_of(",\"\n\r") == std::string::npos) return s;
    for (std::size_t at = 0; (at = s.find('"', at)) != std::string::npos; at += 2) s.insert(at, 1, '"');
    return "\"" + s + "\"";
}
constexpr const char* kKinds[] = {"Video", "Audio", "Graphics", "Fonts Missing", "Still Image", "Effects", "Transitions", "Offline Media", "Speed Change",
                                  "Disabled or Muted Tracks", "Disabled Clips", "Nested Sequence Clips"};
constexpr const char* kGone[] = {"Empty tracks", "Graphics", "Transitions", "Through edits", "Disabled or muted tracks", "Disabled clips", "Offline clips", "Clips with label"};
}  // namespace

// ---------------------------------------------------------------- the index
bool Editor::indexKind(const ClipView& c, const std::string& kind) {
    const TrackView& t = m_tracks[c.track];
    const auto media = std::ranges::find(m_media, c.media, &MediaView::path);
    const bool file = !c.media.empty() && media != m_media.end();
    if (kind == "Video") return t.video;
    if (kind == "Audio") return !t.video;
    if (kind == "Graphics") return c.kind == "generator";
    if (kind == "Fonts Missing") {
        if (c.kind != "generator") return false;
        const auto [at, fresh] = m_index.fontless.try_emplace(c.id, false);
        if (fresh)
            if (const auto g = Json::parse(qd_clip_generator_json(m_project, m_seq, c.id)); g && g.value().at("nodes").isArray())
                for (const Json& n : g.value().at("nodes").asArray())
                    if (const Json& f = n.at("params").at("font"); f.isString() && !f.asString().empty() && std::ranges::find(fontNames(), f.asString()) == fontNames().end()) at->second = true;
        return at->second;
    }
    if (kind == "Still Image") return file && media->still;
    if (kind == "Effects") return c.fx;
    if (kind == "Transitions") return !c.transIn.type.empty() || !c.transOut.type.empty();
    if (kind == "Offline Media") return file && !media->online;
    if (kind == "Speed Change") return c.remapped || c.reverse || std::fabs(c.speed - 1) > 1e-6;
    if (kind == "Disabled or Muted Tracks") return t.muted;
    if (kind == "Disabled Clips") return !c.enabled;
    return kind == "Nested Sequence Clips" && c.nested != 0;
}

std::vector<const Editor::ClipView*> Editor::indexRows() {
    std::vector<const ClipView*> rows;
    const std::string words = lower(m_index.words);
    for (const ClipView& c : m_clips) {
        if (c.track >= m_tracks.size() || (!words.empty() && lower(c.name).find(words) == std::string::npos)) continue;
        if (!m_index.kinds.empty()) {
            const auto is = [&](const std::string& k) { return indexKind(c, k); };
            if (!(m_index.any ? std::ranges::any_of(m_index.kinds, is) : std::ranges::all_of(m_index.kinds, is))) continue;
        }
        if (m_index.label && c.label != m_index.label) continue;
        rows.push_back(&c);
    }
    std::ranges::stable_sort(rows, [this](const ClipView* a, const ClipView* b) {
        return std::pair(a->start, !m_tracks[a->track].video) < std::pair(b->start, !m_tracks[b->track].video);
    });
    return rows;
}

std::vector<std::string> Editor::indexCells(const ClipView& c, std::size_t number) const {
    char speed[24];
    std::snprintf(speed, sizeof speed, "%.2f%%", (c.reverse ? -100 : 100) * c.speed);
    const auto name = [](const ClipView::Mix& m) { return m.type.empty() ? std::string() : m.type.substr(m.type.find('.') + 1); };
    std::string mixes = name(c.transIn);
    if (const std::string out = name(c.transOut); !out.empty()) mixes += (mixes.empty() ? "" : ", ") + out;
    const bool file = !c.media.empty();
    return {std::to_string(number), c.name, m_tracks[c.track].label, timecode(c.start, m_fps), timecode(c.duration, m_fps), c.remapped ? std::string("—") : speed,
            file ? timecode(c.sourceIn, m_fps) : std::string(), file ? timecode(c.sourceIn + c.duration * c.speed, m_fps) : std::string(), c.fx ? std::string("fx") : std::string(), mixes};
}

void Editor::paintSequenceIndex(const Rect& b) {
    static constexpr const char* kNames[] = {"#", "Clip Name", "Track", "Start", "Duration", "Speed", "Media Start", "Media End", "Effects", "Transitions"};
    static constexpr float kWide[] = {34, 190, 48, 86, 86, 70, 86, 86, 56, 130};
    const float k = m_index.size, high = std::round(22 * k), letters = std::round(11.5f * k * 2) / 2;
    const Rect find{b.x + S::stripInset, b.y + 6, std::min(200.f, b.w * 0.4f), 24};
    textField("idx:words", find, m_index.words, "Search");
    float x = find.right() + 8;
    const bool on = !m_index.kinds.empty() || m_index.label;
    const Rect funnel{x, b.y + 6, S::control, 24};
    iconButton("idx:filter", "filter", funnel, S::smallIcon, on ? C::accent : C::text, [this, funnel] {
        std::vector<MenuItem> items;
        const auto add = [&](std::string label, std::string command, bool tick) {
            MenuItem m;
            m.label = std::move(label);
            m.command = std::move(command);
            m.checked = tick;
            items.push_back(m);
        };
        const auto line = [&] {
            MenuItem m;
            m.separator = true;
            items.push_back(m);
        };
        add("All filters must match", "all", !m_index.any);
        add("Any filter may match", "any", m_index.any);
        line();
        for (const char* kind : kKinds) add(kind, std::string("kind:") + kind, m_index.kinds.count(kind) != 0);
        line();
        MenuItem colour;
        colour.label = "Label";
        colour.submenu = true;
        colour.items = labelItems("label:", m_index.label, "Any");
        items.push_back(colour);
        add("Clear all filters", "clear", false);
        const std::string c = menu(items, funnel.x, funnel.bottom() + 2);
        if (c == "all" || c == "any") m_index.any = c == "any";
        else if (c == "clear") m_index.kinds.clear(), m_index.label = 0;
        else if (c.starts_with("label:")) m_index.label = std::atoi(c.c_str() + 6);
        else if (c.starts_with("kind:"))
            if (!m_index.kinds.erase(c.substr(5))) m_index.kinds.insert(c.substr(5));
        m_host.invalidate();
    });
    m_nextHits.back().tip = shownText("Filter");
    x = funnel.right() + 4;
    const auto rows = indexRows();
    iconButton("idx:csv", "export", {x, b.y + 6, S::control, 24}, S::smallIcon, rows.empty() ? C::textOff : C::text, rows.empty() ? std::function<void()>() : [this] {
        const std::string path = m_host.saveFile("Export to CSV", {{"CSV", "*.csv"}}, "csv", timelineName());
        if (path.empty()) return;
        std::string all = "\xEF\xBB\xBF";
        const auto line = [&](const auto& cells) {
            bool first = true;
            for (const auto& cell : cells) all += (first ? "" : ",") + csv(std::string(cell)), first = false;
            all += "\r\n";
        };
        line(kNames);
        std::size_t n = 0;
        for (const ClipView* c : indexRows()) line(indexCells(*c, ++n));
        writeOwned(path, all, "the list of clips");
    });
    m_nextHits.back().tip = shownText("Export to CSV");
    x += S::control + 8;
    const float bw = buttonWidth("Select in timeline", 90, 700);
    const bool some = std::ranges::any_of(rows, [this](const ClipView* c) { return m_index.picked.count(c->id) != 0; });
    dialogButton("idx:select", {x, b.y + 6, bw, 24}, "Select in timeline", false, some ? std::function<void()>([this] {
        m_selected.clear();
        for (const ClipView* c : indexRows())
            if (m_index.picked.count(c->id)) m_selected.insert(c->id);
        reloadClip();
        m_host.invalidate();
    }) : nullptr);
    x += bw + 12;
    if (const float x0 = x, x1 = std::min(x + 80, b.right() - 100); x1 - x0 > 30) {
        sliderMark("idx:size", x0, x1, b.y + 18, (m_index.size - 0.85f) / 0.75f);
        auto& h = hit({x0 - 6, b.y + 6, x1 - x0 + 12, 24}, "idx:size", Cursor::Hand);
        const auto to = [this, x0, x1](const Mouse& m) {
            m_index.size = 0.85f + 0.75f * std::clamp((m.x - x0) / (x1 - x0), 0.f, 1.f);
            m_host.invalidate();
        };
        h.down = [this, to](const Mouse& m) { to(m), startDrag(to, nullptr, Cursor::Hand); };
    }
    text(std::to_string(rows.size()) + " " + shownText(rows.size() == 1 ? "item" : "items"), {b.right() - 90, b.y + 11, 80, 14}, 11, C::textMuted, 400, 2);

    const Rect list{b.x, b.y + 38, b.w, b.h - 38};
    m_c->fillRect({list.x, list.y, list.w, high}, T(C::bar));
    float all = 0;
    for (const float w : kWide) all += w * k;
    m_index.across = std::clamp(m_index.across, 0.f, std::max(0.f, all + 20 - list.w));
    m_index.scroll = std::clamp(m_index.scroll, 0.f, std::max(0.f, float(rows.size()) * high + 10 - (list.h - high)));
    const Rect body{list.x, list.y + high, list.w, list.h - high};
    hit(body, "idx:list").wheel = [this](float notches, unsigned mods) { (mods & ModShift ? m_index.across : m_index.scroll) -= notches * 60; };
    const auto put = [&](const auto& cells, float y, Color ink, int weight) {
        float cx = list.x + 10 - m_index.across;
        std::size_t i = 0;
        for (const auto& cell : cells) {
            const float w = kWide[i] * k;
            ownText(std::string(cell), {cx, y + (high - letters - 3) / 2, w - 8, letters + 3}, letters, ink, weight);
            cx += w, ++i;
        }
    };
    m_c->pushClip(list);
    std::vector<std::string> heads;
    for (const char* n : kNames) heads.push_back(shownText(n));
    put(heads, list.y, C::textMuted, 600);
    m_c->popClip();
    m_c->pushClip(body);
    const std::size_t firstHit = m_nextHits.size();
    for (std::size_t i = std::size_t(m_index.scroll / high); i < rows.size(); ++i) {
        const float y = body.y + float(i) * high - m_index.scroll;
        if (y > body.bottom()) break;
        const ClipView& c = *rows[i];
        const std::string id = "idx:row:" + std::to_string(c.id);
        const bool picked = m_index.picked.count(c.id) != 0;
        if (picked) m_c->fillRect({body.x, y, body.w, high}, T(C::control));
        else hoverGround(id, {body.x, y, body.w, high}, 0, C::hoverFill);
        m_c->fillRect({body.x, y + 1, 4, high - 2}, clipLabel(c));
        put(indexCells(c, i + 1), y, picked ? C::textStrong : C::text, 400);
        auto& h = hit({body.x, y, body.w, high}, id);
        h.down = [this, clip = c.id, at = c.start](const Mouse& m) {
            if ((m.mods & ModShift) && m_index.last) {  // from the last one pressed to this one
                const auto now = indexRows();
                const auto a = std::ranges::find(now, m_index.last, [](const ClipView* v) { return v->id; }), z = std::ranges::find(now, clip, [](const ClipView* v) { return v->id; });
                if (a != now.end() && z != now.end())
                    for (auto it = std::min(a, z); it != std::max(a, z) + 1; ++it) m_index.picked.insert((*it)->id);
            } else if (m.mods & ModCtrl) {
                if (!m_index.picked.erase(clip)) m_index.picked.insert(clip);
                m_index.last = clip;
            } else {
                m_index.picked = {clip};
                m_index.last = clip;
                seek(at);
            }
            m_host.invalidate();
        };
        h.wheel = [this](float notches, unsigned mods) { (mods & ModShift ? m_index.across : m_index.scroll) -= notches * 60; };
    }
    m_c->popClip();
    clipHits(firstHit, body);
    if (rows.empty()) text(m_seq ? "Nothing matches" : "Open a sequence to see its clips", {body.x, body.y + 40, body.w, 14}, 12, C::textOff, 400, 1);
}

// ---------------------------------------------------------------- cuts that cut nothing, and time in which nothing is
int Editor::joinThroughEdits(const std::set<qd_id>& only) {
    // Taken from the end: what is joined to its left neighbour hands it all it has been given.
    std::vector<ClipView> all = m_clips;
    std::ranges::sort(all, [](const ClipView& a, const ClipView& b) { return std::pair(a.track, a.start) < std::pair(b.track, b.start); });
    qd_set_linked_selection(m_project, 0);
    int joined = 0;
    for (std::size_t i = all.size(); i-- > 1;) {
        ClipView &a = all[i - 1], &z = all[i];
        if (!throughEdit(a, z) || m_tracks[a.track].locked || (!only.empty() && !only.count(a.id) && !only.count(z.id))) continue;
        // Two halves that were worked on apart are not one clip any more.
        if (a.fx || z.fx || a.changed != z.changed || a.enabled != z.enabled || a.volumeDb != z.volumeDb || a.opacity != z.opacity || !z.transIn.type.empty()) continue;
        if (qd_clip_remove(m_project, m_seq, z.id) != 1 || qd_clip_trim(m_project, m_seq, a.id, a.start, z.start + z.duration - a.start) != 1) continue;
        a.duration = z.start + z.duration - a.start;
        ++joined;
    }
    qd_set_linked_selection(m_project, m_linked);
    return joined;
}

int Editor::closeGaps() {
    std::vector<std::pair<double, double>> full;
    for (const ClipView& c : m_clips) full.emplace_back(c.start, c.start + c.duration);
    std::ranges::sort(full);
    const bool part = m_in >= 0 && m_out > m_in;
    std::vector<double> gaps;
    double end = 0;
    for (const auto& [from, to] : full) {
        const double a = part ? std::max(end, m_in) : end, z = part ? std::min(from, m_out) : from;
        if (z - a > 0.5 / std::max(1.0, m_fps)) gaps.push_back(a), gaps.push_back(z);
        end = std::max(end, to);
    }
    return gaps.empty() ? 0 : qd_edit_remove_ranges(m_project, m_seq, gaps.data(), int(gaps.size() / 2), 1) >= 0 ? int(gaps.size() / 2) : -1;
}

// ---------------------------------------------------------------- what no sequence uses
std::vector<qd_id> Editor::unusedMedia() const {
    std::set<std::string> used;
    for (const SequenceView& s : m_sequences) {
        const std::string q = "{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(s.id) + "\"}}";
        const auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
        if (!r) return {};  // not known is not unused
        for (const char* kind : {"videoTracks", "audioTracks"}) {
            const Json& tracks = r.value().at("result").at(kind);
            if (!tracks.isArray()) return {};
            for (const Json& t : tracks.asArray())
                if (t.at("clips").isArray())
                    for (const Json& c : t.at("clips").asArray())
                        if (c.at("media").isString()) used.insert(c.at("media").asString());
        }
    }
    std::vector<qd_id> out;
    for (const MediaView& m : m_media)
        if (!used.count(m.path)) out.push_back(m.id);
    return out;
}

// ---------------------------------------------------------------- Simplify Sequence: on a copy
void Editor::simplifySequence(const Dialog& d) {
    const auto on = [&](const std::string& what) { const auto it = d.flag.find(what); return it != d.flag.end() && it->second; };
    const qd_id copy = qd_sequence_duplicate(m_project, m_seq, d.text.at("name").c_str());
    if (!copy) return (void)m_host.ask("Simplify Sequence", qd_last_error(), 1);
    refresh();
    openSequence(copy);
    const int from = d.choice.at("from");  // 0 video, 1 audio, 2 both
    const auto mine = [&](const TrackView& t) { return from == 2 || (from == 0) == t.video; };
    {
        const OneStep step(m_project, "Simplify Sequence");
        std::vector<qd_id> gone;
        for (const ClipView& c : m_clips) {
            const TrackView& t = m_tracks[c.track];
            if (!mine(t)) continue;
            if ((on("Graphics") && indexKind(c, "Graphics")) || (on("Disabled clips") && !c.enabled) || (on("Offline clips") && indexKind(c, "Offline Media")) ||
                (on("Disabled or muted tracks") && t.muted) || (on("Clips with label") && c.label == d.choice.at("label") + 1))
                gone.push_back(c.id);
        }
        qd_set_linked_selection(m_project, 0);
        if (!gone.empty()) qd_clips_remove(m_project, m_seq, gone.data(), int(gone.size()));
        qd_set_linked_selection(m_project, m_linked);
        refresh();
        if (on("Transitions"))
            for (const ClipView& c : m_clips)
                if (mine(m_tracks[c.track]))
                    for (const bool out : {false, true})
                        if (!(out ? c.transOut : c.transIn).type.empty()) qd_clip_set_transition_at(m_project, m_seq, c.id, out, "", 0, 0);
        refresh();
        if (on("Through edits")) joinThroughEdits({});
        refresh();
        if (on("vertical")) {  // a clip goes down as far as nothing is in its way
            std::vector<std::size_t> video;
            for (std::size_t i = 0; i < m_tracks.size(); ++i)
                if (m_tracks[i].video) video.push_back(i);
            for (std::size_t up = 1; up < video.size(); ++up)
                for (ClipView& c : m_clips) {
                    if (c.track != video[up]) continue;
                    std::size_t to = up;
                    while (to > 0 && std::ranges::none_of(m_clips, [&](const ClipView& o) {
                               return o.track == video[to - 1] && o.start < c.start + c.duration - 1e-6 && o.start + o.duration > c.start + 1e-6;
                           })) --to;
                    if (to == up) continue;
                    qd_set_linked_selection(m_project, 0);
                    if (qd_clip_move(m_project, m_seq, c.id, c.start, m_tracks[video[to]].id) == 1) c.track = video[to];
                    qd_set_linked_selection(m_project, m_linked);
                }
            refresh();
        }
        if (on("Empty tracks")) {
            std::vector<qd_id> empty;
            for (std::size_t i = 0; i < m_tracks.size(); ++i)
                if (mine(m_tracks[i]) && std::ranges::none_of(m_clips, [i](const ClipView& c) { return c.track == i; })) empty.push_back(m_tracks[i].id);
            for (const bool video : {true, false}) {  // a sequence keeps one of each
                const auto kind = [&](const TrackView& t) { return t.video == video; };
                const auto first = std::ranges::find_if(m_tracks, kind);
                if (first != m_tracks.end() && std::ranges::count_if(empty, [&](qd_id id) { return kind(*std::ranges::find(m_tracks, id, &TrackView::id)); }) == std::ranges::count_if(m_tracks, kind)) std::erase(empty, first->id);
            }
            if (!empty.empty()) qd_tracks_remove(m_project, m_seq, empty.data(), int(empty.size()));
        }
        for (const Json& m : m_markers)
            if (m.at("color").isString() && on("marker:" + m.at("color").asString())) qd_marker_remove(m_project, m_seq, 0, std::strtoull(m.at("id").asString().c_str(), nullptr, 10));
    }
    edited();
}

void Editor::openSimplify() {
    Dialog d;
    d.kind = "simplify";
    d.w = 470;
    d.h = 372;
    d.text["name"] = timelineName() + " - Simplified";
    d.flag["vertical"] = true;
    for (const char* what : kGone) d.flag[what] = false;
    d.choice["from"] = 2;
    d.choice["label"] = 0;
    m_dialog = d;
    m_host.invalidate();
}

void Editor::paintSimplify(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "Simplify Sequence");
    const float x = card.x + 16, middle = card.x + 170;
    text("Sequence Name", {x, card.y + 60, 110, 14}, 12, C::textMuted);
    textField("dlg:name", {card.x + 134, card.y + 55, card.w - 150, 24}, d.text["name"]);
    checkBox("sim:vertical", x, card.y + 96, d.flag["vertical"], "Close vertical gaps on video tracks");
    text("Remove from", {x, card.y + 130, 110, 14}, 12, C::textMuted);
    float rx = card.x + 134;
    for (int i = 0; i < 3; ++i) {
        const char* names[] = {"Video tracks", "Audio tracks", "Both"};
        radio("sim:from" + std::to_string(i), rx, card.y + 130, d.choice["from"] == i, names[i], [this, i] { m_dialog->choice["from"] = i; });
        rx += measure(shownText(names[i]), 12) + 42;
    }
    for (int i = 0; i < 8; ++i)
        checkBox(std::string("sim:") + kGone[i], i < 4 ? x : middle, card.y + 164 + float(i % 4) * 26, d.flag[kGone[i]], kGone[i]);
    std::vector<std::string> labels;
    for (const auto& l : kLabels) labels.push_back(l.name);
    choiceField("sim:label", {card.right() - 146, card.y + 159 + 3 * 26, 130, 24}, labels, d.choice["label"]);
    text("Remove markers", {x, card.y + 278, 112, 14}, 12, C::textMuted);
    float mx = card.x + 134;
    std::set<std::string> colours;
    for (const Json& m : m_markers)
        if (m.at("color").isString()) colours.insert(m.at("color").asString());
    for (const std::string& name : colours) {
        const Rect box{mx, card.y + 274, 22, 22};
        const std::string id = "sim:marker:" + name;
        bool& on = d.flag["marker:" + name];
        m_c->fillRoundRect(box, 4, markerColor(name));
        if (on) m_c->strokeRoundRect({box.x - 3, box.y - 3, 28, 28}, 6, 2, T(C::textStrong));
        else if (hot(id)) m_c->strokeRoundRect({box.x - 3, box.y - 3, 28, 28}, 6, 1, T(C::textMuted));
        hit(box, id, Cursor::Hand).down = [this, key = "marker:" + name](const Mouse&) { m_dialog->flag[key] = !m_dialog->flag[key]; };
        mx += 32;
    }
    if (colours.empty()) text("There are no markers", {mx, card.y + 278, 200, 14}, 12, C::textOff);
    const float by = card.bottom() - 37, ow = buttonWidth("Simplify", 74, 700), cw = buttonWidth("Cancel", 59, 700);
    const auto go = [this] {
        const Dialog now = *m_dialog;
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
        simplifySequence(now);
    };
    d.primary = go;
    dialogButton("dlg:cancel", {card.right() - 16 - cw, by, cw, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
    dialogButton("dlg:ok", {card.right() - 24 - cw - ow, by, ow, 24}, "Simplify", true, go);
}

// ---------------------------------------------------------------- the commands
bool Editor::sequenceToolCommand(const std::string& cmd) {
    if (cmd == "Simplify Sequence…") openSimplify();
    else if (cmd == "Join Through Edits") {
        int n = 0;
        {
            const OneStep step(m_project, "Join Through Edits");
            n = joinThroughEdits(m_selected);
        }
        n ? edited() : say(shownText("There are no cuts to join"));
    } else if (cmd == "Close Gap") {
        const int n = closeGaps();
        if (n < 0) m_host.ask(cmd, qd_last_error(), 1);
        n ? edited() : say(shownText("There is no gap there"));
    } else if (cmd == "Insert Frame Hold Segment") {
        for (const ClipView& c : m_clips)
            if (m_selected.count(c.id) && m_tracks[c.track].video && m_position > c.start && m_position < c.start + c.duration) {
                if (qd_clip_insert_frame_hold(m_project, m_seq, c.id, m_position, 2, 1) != 1) m_host.ask(cmd, qd_last_error(), 1);
                break;
            }
        edited();
    } else if (cmd == "Fill Frame" || cmd == "Fit to Frame") {
        const OneStep step(m_project, cmd == "Fill Frame" ? "Fill Frame" : "Fit to Frame");
        for (const ClipView& c : m_clips) {
            const auto m = std::ranges::find(m_media, c.media, &MediaView::path);
            if (!m_selected.count(c.id) || !m_tracks[c.track].video || m_tracks[c.track].locked || c.kind == "adjustment") continue;
            double to = 1;  // the whole picture in the frame, which is how the engine lays a clip down
            if (cmd == "Fill Frame" && m != m_media.end() && m->width > 0 && m->height > 0) {
                const double x = double(m_seqW) / m->width, y = double(m_seqH) / m->height;
                to = std::max(x, y) / std::min(x, y);
            }
            qd_clip_set_motion(m_project, m_seq, c.id, "scale", to, to, -1, 0);
        }
        edited();
    } else if (cmd == "Remove Unused") {
        const auto gone = unusedMedia();
        if (gone.empty()) return say(shownText("Every file is used in a sequence")), true;
        if (qd_panel_remove(m_project, gone.data(), int(gone.size())) != 1) m_host.ask(cmd, qd_last_error(), 1);
        say(std::to_string(gone.size()) + " " + shownText(gone.size() == 1 ? "item removed" : "items removed"));
        edited();
    } else if (cmd == "Consolidate Duplicates") {
        std::set<std::string> seen;
        std::vector<qd_id> twice;
        for (const MediaView& m : m_media)
            if (!m.sub && !seen.insert(m.path).second) twice.push_back(m.id);
        if (twice.empty()) return say(shownText("There are no duplicates")), true;
        qd_panel_remove(m_project, twice.data(), int(twice.size()));
        edited();
    } else {
        return false;
    }
    m_host.invalidate();
    return true;
}

std::optional<bool> Editor::sequenceToolEnabled(const std::string& cmd) const {
    const bool idle = m_project && !m_exporting && !m_rendering;
    if (cmd == "Simplify Sequence…" || cmd == "Join Through Edits" || cmd == "Close Gap") return idle && m_seq && !m_clips.empty();
    if (cmd == "Remove Unused" || cmd == "Consolidate Duplicates") return idle && !m_media.empty();
    if (cmd == "Insert Frame Hold Segment")
        return idle && std::ranges::any_of(m_clips, [this](const ClipView& c) { return m_selected.count(c.id) && m_tracks[c.track].video && m_position > c.start && m_position < c.start + c.duration; });
    if (cmd == "Fill Frame" || cmd == "Fit to Frame")
        return idle && std::ranges::any_of(m_clips, [this](const ClipView& c) { return m_selected.count(c.id) && m_tracks[c.track].video && !m_tracks[c.track].locked && c.kind != "adjustment"; });
    return std::nullopt;
}

std::string Editor::sequenceToolWhy(const std::string& cmd) const {
    if (!sequenceToolEnabled(cmd)) return {};
    if (m_exporting || m_rendering) return m_exporting ? "wait for the export to finish" : "wait for the render to finish";
    if (cmd == "Insert Frame Hold Segment") return "select a video clip and put the playhead on it";
    if (cmd == "Fill Frame" || cmd == "Fit to Frame") return "select a video clip on a track that is not locked";
    if (cmd == "Remove Unused" || cmd == "Consolidate Duplicates") return "there is no media in the project";
    return "there is nothing in the timeline";
}

}  // namespace fd
