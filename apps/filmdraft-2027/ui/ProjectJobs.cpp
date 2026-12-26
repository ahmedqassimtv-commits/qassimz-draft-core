// FilmDraft Pro 2027 - work on a project or a sequence as a whole that asks first: another shape for a sequence, other fonts,
// a copy of the project with only what it needs, graphics kept as templates, captions made into graphics.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using qd::Json;
namespace fs = std::filesystem;

namespace {
fs::path pathOf(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
std::string textOf(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : j.asU64(0); }
Json resting(Json v) {
    Json o = Json::object();
    o["value"] = std::move(v);
    return o;
}
struct Shape { const char* name; double w, h; int effect; };
constexpr Shape kShapes[] = {{"Square 1:1", 1, 1, 2}, {"Vertical 4:5", 4, 5, 3}, {"Vertical 9:16", 9, 16, 1}, {"Horizontal 16:9", 16, 9, 4}, {"Custom", 0, 0, 0}};
std::string sizeText(double b) {
    char s[32];
    std::snprintf(s, sizeof s, b >= 1e9 ? "%.2f GB" : "%.1f MB", b >= 1e9 ? b / 1e9 : b / 1e6);
    return s;
}
}  // namespace

bool Editor::isJobDialog(std::string_view kind) { return kind == "auto-reframe" || kind == "replace-fonts" || kind == "project-manager"; }

// Every graphic of the project: its sequence, its clip and its graph.
void Editor::eachGraphic(const std::function<void(qd_id, qd_id, Json&)>& each) const {
    for (const SequenceView& s : m_sequences) {
        const auto r = Json::parse(qd_bridge_call(m_project, ("{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(s.id) + "\"}}").c_str(), "project.read"));
        if (!r) continue;
        const Json tracks = r.value().at("result").at("videoTracks");
        for (const Json& t : tracks.asArray())
            for (const Json& c : t.at("clips").asArray()) {
                if (c.at("kind").asString() != "generator") continue;
                const qd_id clip = idOf(c.at("id"));
                if (auto g = Json::parse(qd_clip_generator_json(m_project, s.id, clip)); g) each(s.id, clip, g.value());
            }
    }
}

bool Editor::jobCommand(const std::string& cmd) {
    Dialog d;
    if (cmd == "Import Image Sequence…") {
        const auto files = m_host.openFiles("Import Image Sequence", {{"Images", "*.png;*.jpg;*.jpeg;*.tif;*.tiff;*.exr;*.dpx;*.tga;*.webp;*.bmp"}}, false);
        if (!files.empty()) importNumbered(files.front());
        return true;
    }
    if (cmd == "Import Layers") {
        if (const auto of = pickedLayered(); !of.empty()) importLayers(of);
        return true;
    }
    if (cmd == "Auto Reframe Sequence…") {
        d.kind = "auto-reframe";
        d.w = 420, d.h = 292;
        d.text["name"] = timelineName() + " - Vertical 9x16";
        d.choice["shape"] = 2, d.choice["motion"] = 1, d.choice["nest"] = 0;
        d.text["w"] = "9", d.text["h"] = "16";
    } else if (cmd == "Replace Fonts in Projects…") {
        d.kind = "replace-fonts";
        d.w = 460, d.h = 400;
        std::map<std::string, int> used;
        eachGraphic([&](qd_id, qd_id, Json& g) {
            for (const Json& n : g.at("nodes").asArray())
                if (n.at("params").at("font").isString()) ++used[n.at("params").at("font").asString()];
        });
        if (used.empty()) return say(shownText("No title in this project has a font")), true;
        for (const auto& [font, n] : used) d.choice["font:" + font] = n;
        d.text["from"] = used.begin()->first;
        d.text["to"] = "";
    } else if (cmd == "Project Manager…") {
        d.kind = "project-manager";
        d.w = 520, d.h = 470;
        for (const SequenceView& s : m_sequences) d.flag["seq:" + std::to_string(s.id)] = true;
        d.flag["unused"] = true;
        d.text["to"] = textOf(pathOf(m_projectPath.empty() ? m_host.documentsDir() : m_projectPath).parent_path());
        d.text["name"] = m_projectName + " copy";
    } else if (cmd == "Upgrade Caption to Graphic") {
        const Step step(*this);
        int n = 0;
        for (const ClipView& c : std::vector<ClipView>(m_clips)) {
            if (!m_selected.count(c.id) || !captionTrack(m_tracks[c.track])) continue;
            qd_id to = 0;
            for (std::size_t i = 0; i < m_tracks.size() && !to; ++i)
                if (m_tracks[i].video && !m_tracks[i].locked && !captionTrack(m_tracks[i]) &&
                    std::ranges::none_of(m_clips, [&](const ClipView& o) { return o.track == i && o.start < c.start + c.duration && o.start + o.duration > c.start; })) to = m_tracks[i].id;
            if (!to) to = addTrack(m_seq, true);
            if (to && qd_clip_move(m_project, m_seq, c.id, c.start, to) == 1) ++n;
            refresh();
        }
        edited();
        say(std::to_string(n) + " " + shownText(n == 1 ? "caption is a graphic now" : "captions are graphics now"));
        return true;
    } else if (cmd == "Install Graphics Template…") {
        int n = 0;
        std::error_code ec;
        const fs::path home = pathOf(m_host.settingsDir()) / "Graphics Templates";
        fs::create_directories(home, ec);
        for (const std::string& f : m_host.openFiles("Install Graphics Template", {{"Graphics templates", "*.qdtemplate;*.json"}}, true)) {
            if (!qd_template_load_json(f.c_str())) {
                m_host.ask("Install Graphics Template", textOf(pathOf(f).filename()) + ":\n" + qd_last_error(), 1);
                continue;
            }
            fs::copy_file(pathOf(f), home / pathOf(f).filename(), fs::copy_options::overwrite_existing, ec);
            if (!ec) ++n;
        }
        if (n) say(std::to_string(n) + " " + shownText(n == 1 ? "template installed" : "templates installed"));
        return true;
    } else if (cmd == "Export As Graphics Template…") {
        exportTemplate();
        return true;
    } else return false;
    m_dialog = d;
    m_host.invalidate();
    return true;
}

// The Photoshop file that is chosen in the Project panel.
std::string Editor::pickedLayered() const {
    if (m_selectedMedia < 0 || m_selectedMedia >= int(m_media.size())) return {};
    std::string end = textOf(pathOf(m_media[std::size_t(m_selectedMedia)].path).extension());
    std::ranges::transform(end, end.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return end == ".psd" || end == ".psb" ? m_media[std::size_t(m_selectedMedia)].path : std::string();
}

std::optional<bool> Editor::jobEnabled(const std::string& cmd) const {
    const bool idle = m_project && !m_exporting && !m_rendering;
    if (cmd == "Auto Reframe Sequence…") return idle && m_seq && std::ranges::any_of(m_clips, [this](const ClipView& c) { return m_tracks[c.track].video; });
    if (cmd == "Replace Fonts in Projects…") return idle;
    if (cmd == "Import Image Sequence…") return !m_exporting && !m_rendering;
    if (cmd == "Import Layers") return idle && !pickedLayered().empty();
    if (cmd == "Project Manager…") return idle && !m_sequences.empty();
    if (cmd == "Install Graphics Template…") return true;
    if (cmd == "Upgrade Caption to Graphic") return idle && std::ranges::any_of(m_clips, [this](const ClipView& c) { return m_selected.count(c.id) && captionTrack(m_tracks[c.track]); });
    if (cmd == "Export As Graphics Template…") return idle && std::ranges::any_of(m_clips, [this](const ClipView& c) { return m_selected.count(c.id) && c.kind == "generator"; });
    return std::nullopt;
}

std::string Editor::jobWhy(const std::string& cmd) const {
    if (!jobEnabled(cmd)) return {};
    if (!m_project) return "open or make a project first";
    if (m_exporting || m_rendering) return m_exporting ? "wait for the export to finish" : "wait for the render to finish";
    if (cmd == "Import Layers") return "select a Photoshop file first";
    if (cmd == "Upgrade Caption to Graphic") return "select a caption first";
    if (cmd == "Export As Graphics Template…") return "select a title or a graphic first";
    return "there is no picture in the timeline";
}

// The graphic with its words, fonts, colours and sizes open to whoever uses it next.
void Editor::exportTemplate() {
    const auto c = std::ranges::find_if(m_clips, [this](const ClipView& v) { return m_selected.count(v.id) && v.kind == "generator"; });
    if (c == m_clips.end()) return;
    const auto g = Json::parse(qd_clip_generator_json(m_project, m_seq, c->id));
    if (!g) return;
    askText("Export As Graphics Template", c->name, [this, graph = g.value(), length = c->duration](const std::string& name) {
        if (name.empty()) return;
        Json t = Json::object(), slots = Json::array();
        t["schemaVersion"] = 1;
        std::string id = "user.";
        for (const char ch : name) id += std::isalnum(static_cast<unsigned char>(ch)) ? char(std::tolower(static_cast<unsigned char>(ch))) : '_';
        t["id"] = id;
        t["name"] = name;
        t["nameAr"] = name;
        t["category"] = "Titles";
        t["defaultDuration"] = length;
        t["authorWidth"] = m_seqW, t["authorHeight"] = m_seqH;
        Json named = graph;
        std::set<std::string> taken;  // what a slot changes is found by its layer's name, so no two have the same
        int n = 0;
        for (Json& node : named["nodes"].asArray()) {
            ++n;
            std::string layer = node.at("name").isString() ? node.at("name").asString() : "";
            if (layer.empty() || !taken.insert(layer).second) taken.insert(layer = "Layer " + std::to_string(n));
            node["name"] = layer;
            for (const auto& [key, label, type] : {std::tuple{"text", "Text", "string"}, std::tuple{"font", "Font", "font"}, std::tuple{"size", "Font Size", "float"}, std::tuple{"fill", "Color", "color"}}) {
                const Json& now = node.at("params").at(key);
                if (now.isNull() || (std::string_view(key) == "size" && node.at("type").asString() != "fx.generate.text")) continue;
                Json s = Json::object(), target = Json::object(), targets = Json::array();
                s["id"] = std::string(key) + std::to_string(n);
                s["label"] = layer + " - " + label;
                s["labelAr"] = layer + " - " + shownText(label);
                s["type"] = type;
                s["default"] = now.isObject() ? now.at("value") : now;
                if (std::string_view(key) == "size") s["min"] = 4, s["max"] = 600;
                target["node"] = layer, target["param"] = key;
                targets.push(std::move(target));
                s["targets"] = std::move(targets);
                slots.push(std::move(s));
            }
        }
        t["graph"] = std::move(named);
        t["slots"] = std::move(slots);
        std::error_code ec;
        const fs::path home = pathOf(m_host.settingsDir()) / "Graphics Templates";
        fs::create_directories(home, ec);
        const std::string to = m_host.saveFile("Export As Graphics Template", {{"Graphics templates", "*.qdtemplate"}}, "qdtemplate", textOf(home / pathOf(name + ".qdtemplate")));
        if (to.empty()) return;
        if (qd_template_save(t.dump(1).c_str(), to.c_str()) != 1) m_host.ask("Export As Graphics Template", std::string("The template was not written:\n") + qd_last_error(), 1);
        else logEvent("Template written", textOf(pathOf(to).filename()));
    });
}

void Editor::paintJobDialog(const Rect& card) {
    Dialog& d = *m_dialog;
    const float x = card.x + 16, fx = card.x + 140, fw = card.w - 156;
    const auto row = [&](int i) { return card.y + 55 + float(i) * 34; };
    const auto label = [&](const char* s, int i) { text(s, {x, row(i) + 5, 118, 14}, 12, C::textMuted); };
    const char* ok = "OK";
    if (d.kind == "auto-reframe") {
        dialogFrame(card, "Auto Reframe Sequence");
        label("Sequence Name", 0);
        textField("dlg:name", {fx, row(0), fw, 24}, d.text["name"]);
        label("Target Aspect Ratio", 1);
        std::vector<std::string> shapes;
        for (const Shape& s : kShapes) shapes.push_back(s.name);
        choiceField("dlg:shape", {fx, row(1), fw, 24}, shapes, d.choice["shape"], [this](int i) {
            if (i < 4) {
                std::string n = kShapes[i].name;
                std::ranges::replace(n, ':', 'x');
                m_dialog->text["name"] = timelineName() + " - " + n;
            }
        });
        if (d.choice["shape"] == 4) {
            label("Ratio", 2);
            numericField("dlg:w", {fx, row(2), 60, 24}, d.text["w"], 1, 1, 100, nullptr);
            text(":", {fx + 64, row(2) + 5, 10, 14}, 12, C::textMuted, 400, 1);
            numericField("dlg:h", {fx + 78, row(2), 60, 24}, d.text["h"], 1, 1, 100, nullptr);
        }
        label("Motion Tracking", 3);
        choiceField("dlg:motion", {fx, row(3), fw, 24}, {"Slower Motion", "Default", "Faster Motion"}, d.choice["motion"]);
        label("Clip Nesting", 4);
        choiceField("dlg:nest", {fx, row(4), fw, 24}, {"Don't nest clips", "Nest clips"}, d.choice["nest"]);
        ok = "Create";
    } else if (d.kind == "replace-fonts") {
        dialogFrame(card, "Replace Fonts in Projects");
        const Rect list{x, card.y + 54, card.w - 32, card.h - 54 - 100};
        m_c->fillRoundRect(list, 4, T(C::field));
        float y = list.y;
        for (const auto& [key, n] : d.choice) {
            if (!key.starts_with("font:") || y + 28 > list.bottom()) continue;
            const std::string font = key.substr(5), id = "rf:" + font;
            const Rect line{list.x, y, list.w, 28};
            if (d.text["from"] == font) m_c->fillRect(line, T(C::controlRaised));
            else hoverGround(id, line, 0, C::hoverFill);
            ownText(font, {line.x + 12, line.y + 7, line.w - 100, 14}, 12, C::textStrong);
            text(std::to_string(n) + " " + shownText(n == 1 ? "layer" : "layers"), {line.right() - 90, line.y + 7, 80, 14}, 11, C::textMuted, 400, 2);
            hit(line, id, Cursor::Hand).down = [this, font](const Mouse&) { m_dialog->text["from"] = font; };
            y += 28;
        }
        text("Replacement font", {x, card.bottom() - 84, 118, 14}, 12, C::textMuted);
        const Rect r{fx, card.bottom() - 89, fw, 24};
        m_c->fillRoundRect(r, 4, T(lit("rf:to", C::controlRaised, C::control)));
        if (d.text["to"].empty()) text("Choose…", {r.x + 9, r.y + 5, r.w - 28, 14}, 12, C::textMuted);
        else ownText(d.text["to"], {r.x + 9, r.y + 5, r.w - 28, 14}, 12, C::text);
        icon("chevron-down", {r.right() - 17, r.y + 8, 9, 9}, C::textMuted);
        hit(r, "rf:to", Cursor::Hand).down = [this](const Mouse&) {
            const Dialog back = *m_dialog;
            openFontList(back.text.at("to"), [this, back](const std::string& f) {
                m_dialog = back;
                m_dialog->text["to"] = f;
            });
        };
        ok = "Replace";
    } else {
        dialogFrame(card, "Project Manager");
        text("Sequences", {x, card.y + 54, 200, 14}, 12, C::textStrong, 600);
        const Rect list{x, card.y + 74, card.w - 32, card.h - 74 - 208};
        m_c->fillRoundRect(list, 4, T(C::field));
        float y = list.y + 8;
        for (const SequenceView& s : m_sequences) {
            if (y + 22 > list.bottom()) break;
            checkBox("pm:seq:" + std::to_string(s.id), list.x + 10, y, d.flag["seq:" + std::to_string(s.id)], s.name);
            y += 24;
        }
        y = list.bottom() + 14;
        checkBox("pm:unused", x, y, d.flag["unused"], "Exclude Unused Clips");
        y += 30;
        text("Name", {x, y + 5, 118, 14}, 12, C::textMuted);
        textField("dlg:name", {fx, y, fw, 24}, d.text["name"]);
        y += 32;
        text("Destination Path", {x, y + 5, 118, 14}, 12, C::textMuted);
        const float bw = buttonWidth("Browse…", 70, 700);
        ownText(d.text["to"], {fx, y + 5, fw - bw - 8, 14}, 12, C::text);
        dialogButton("pm:browse", {card.right() - 16 - bw, y, bw, 24}, "Browse…", false, [this] {
            if (const std::string f = m_host.chooseFolder("Destination Path", m_dialog->text["to"]); !f.empty()) m_dialog->text["to"] = f;
        });
        y += 36;
        double now = 0;
        std::set<std::string> counted;
        for (const MediaView& m : m_media) {
            std::error_code ec;
            if (!m.online || !counted.insert(m.path).second) continue;
            if (const auto n = fs::file_size(pathOf(m.path), ec); !ec) now += double(n);
        }
        text("Files of the project", {x, y, 118, 14}, 12, C::textMuted);
        text(std::to_string(counted.size()) + " " + shownText("files") + ", " + sizeText(now), {fx, y, fw, 14}, 12, C::text);
        ok = "Collect";
    }
    d.primary = [this] { acceptJob(); };
    const float by = card.bottom() - 37, ow = buttonWidth(ok, 53, 700), cw = buttonWidth("Cancel", 59, 700);
    dialogButton("dlg:cancel", {card.right() - 16 - cw, by, cw, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
    dialogButton("dlg:ok", {card.right() - 24 - cw - ow, by, ow, 24}, ok, true, [this] { acceptJob(); });
}

void Editor::acceptJob() {
    const Dialog d = *m_dialog;
    if (d.kind == "replace-fonts" && d.text.at("to").empty()) return;
    m_dialog.reset();
    m_editId.clear();
    m_editText = nullptr;
    if (d.kind == "auto-reframe") return reframeSequence(d);
    if (d.kind == "replace-fonts") {
        const std::string from = d.text.at("from"), to = d.text.at("to");
        const Step step(*this);
        int n = 0;
        eachGraphic([&](qd_id seq, qd_id clip, Json& g) {
            bool changed = false;
            for (Json& node : g["nodes"].asArray())
                if (node.at("params").at("font").isString() && node.at("params").at("font").asString() == from) node["params"]["font"] = to, ++n, changed = true;
            if (changed) qd_clip_set_generator(m_project, seq, clip, g.dump(0).c_str());
        });
        edited();
        return say(std::to_string(n) + " " + shownText(n == 1 ? "layer changed" : "layers changed"));
    }
    // A project of its own beside this one, with copies of the files it needs.
    std::set<qd_id> keep;
    for (const auto& [key, on] : d.flag)
        if (on && key.starts_with("seq:")) keep.insert(std::strtoull(key.c_str() + 4, nullptr, 10));
    if (keep.empty()) return say(shownText("Choose a sequence first"));
    const fs::path dir = pathOf(d.text.at("to")) / pathOf(d.text.at("name"));
    std::error_code ec;
    if (fs::exists(dir, ec) && m_host.ask("Project Manager", "\"" + textOf(dir) + "\"\nis already there. Write into it?", 2) != 0) return;
    fs::create_directories(dir, ec);
    const std::string draft = textOf(dir / "collecting.qdmovie"), out = textOf(dir / pathOf(d.text.at("name") + ".qdmovie"));
    if (ec || qd_project_save(m_project, draft.c_str(), QD_DOC_MOVIE, 0) != 1) return (void)m_host.ask("Project Manager", std::string("The copy was not made:\n") + (ec ? ec.message() : qd_last_error()), 1);
    runWork("Project Manager", d.text.at("name"), [draft, out, keep, unused = d.flag.at("unused")](const std::function<void(double)>&) {
        std::string why;
        if (qd_project* p = qd_project_open(draft.c_str())) {
            const auto info = Json::parse(qd_project_info_json(p));
            std::vector<qd_id> all, gone;
            for (const Json& s : info ? info.value().at("sequences").asArray() : Json::Array{}) all.push_back(idOf(s.at("id")));
            for (const qd_id s : all)
                if (!keep.count(s)) (void)qd_sequence_remove(p, s);  // one that another shows stays
            if (unused) {
                std::set<std::string> used;
                for (const qd_id s : all) {
                    const auto r = Json::parse(qd_bridge_call(p, ("{\"id\":1,\"method\":\"timeline.get\",\"params\":{\"sequence\":\"" + std::to_string(s) + "\"}}").c_str(), "project.read"));
                    for (const char* kind : {"videoTracks", "audioTracks"})
                        if (r && r.value().at("result").at(kind).isArray())
                            for (const Json& t : r.value().at("result").at(kind).asArray())
                                for (const Json& c : t.at("clips").asArray())
                                    if (c.at("media").isString()) used.insert(c.at("media").asString());
                }
                if (const auto panel = Json::parse(qd_panel_json(p)); panel && panel.value().at("items").isArray())
                    for (const Json& m : panel.value().at("items").asArray())
                        if (m.at("path").isString() && !used.count(m.at("path").asString())) gone.push_back(idOf(m.at("id")));
                if (!gone.empty()) qd_panel_remove(p, gone.data(), int(gone.size()));
            }
            if (qd_project_save(p, out.c_str(), QD_DOC_MOVIE, 1) != 1) why = qd_last_error();
            qd_project_free(p);
        } else {
            why = qd_last_error();
        }
        std::error_code e;
        fs::remove_all(pathOf(draft), e);
        return why;
    }, [this, out](const std::string& why) {
            logEvent(why.empty() ? "Project collected" : "Project not collected", why.empty() ? textOf(pathOf(out).filename()) : why);
            if (!why.empty()) m_host.ask("Project Manager", "The copy was not made:\n" + why, 1);
            else m_host.reveal(out);
            m_host.invalidate();
    });
}

// A copy in another shape: every picture fills it, and what it is about is followed.
void Editor::reframeSequence(const Dialog& d) {
    const Shape& s = kShapes[std::size_t(std::clamp(d.choice.at("shape"), 0, 4))];
    const double w = s.w > 0 ? s.w : std::max(1.0, std::atof(d.text.at("w").c_str())), h = s.h > 0 ? s.h : std::max(1.0, std::atof(d.text.at("h").c_str()));
    // As many lines as the shorter side has now.
    const double side = std::min(m_seqW, m_seqH);
    const int nw = int(std::lround((w >= h ? side * w / h : side) / 2)) * 2, nh = int(std::lround((w >= h ? side : side * h / w) / 2)) * 2;
    int effect = s.effect;
    if (!effect) {
        double best = 1e9;
        for (const Shape& one : kShapes)
            if (one.effect && std::fabs(one.w / one.h - w / h) < best) best = std::fabs(one.w / one.h - w / h), effect = one.effect;
    }
    const qd_id copy = qd_sequence_duplicate(m_project, m_seq, d.text.at("name").c_str());
    if (!copy) return (void)m_host.ask("Auto Reframe Sequence", qd_last_error(), 1);
    refresh();
    openSequence(copy);
    {
        const Step step(*this);
        const int was[2] = {m_seqW, m_seqH};
        int num = 0, den = 0, rate = 0;
        qd_sequence_format(m_project, m_seq, nullptr, nullptr, &num, &den, &rate);
        if (d.choice.at("nest") == 1) {
            std::vector<qd_id> all;
            for (const ClipView& c : m_clips)
                if (m_tracks[c.track].video) all.push_back(c.id);
            if (!all.empty()) (void)qd_clips_nest(m_project, m_seq, all.data(), int(all.size()), nullptr);
            refresh();
        }
        if (qd_sequence_set_format(m_project, m_seq, nw, nh, num, den, rate, 1) != 1) m_host.ask("Auto Reframe Sequence", qd_last_error(), 1);
        for (const ClipView& c : m_clips) {
            if (!m_tracks[c.track].video || (c.kind != "media" && c.kind != "nested")) continue;
            int mw = was[0], mh = was[1];
            if (const auto m = std::ranges::find(m_media, c.media, &MediaView::path); c.kind == "media" && m != m_media.end() && m->width > 0) mw = m->width, mh = m->height;
            const double x = double(nw) / mw, y = double(nh) / mh, fill = std::max(x, y) / std::min(x, y);
            qd_clip_clear_keyframes(m_project, m_seq, c.id, 0, "scale");
            qd_clip_set_motion(m_project, m_seq, c.id, "scale", fill, fill, -1, 0);
            if (const qd_id fx = qd_effect_add(m_project, m_seq, c.id, "fx.transform.auto_reframe")) {
                const double shape = effect, motion = d.choice.at("motion");
                qd_effect_set(m_project, m_seq, c.id, fx, "aspect", &shape, 1, -1);
                qd_effect_set(m_project, m_seq, c.id, fx, "motion_preset", &motion, 1, -1);
            }
        }
    }
    newFormat();
    edited();
}

}  // namespace fd
