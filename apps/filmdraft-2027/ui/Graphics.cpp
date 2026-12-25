// FilmDraft Pro 2027 - the Captions and Graphics workspace (boards Captions and EssentialGraphics): the Text panel
// (the sequence's text layers as a transcript, searched, clicked to go there), Captions (add / edit captions) and
// Essential Graphics (the selected text layer's text, font, size, alignment, fill, stroke and shadow, which are the
// engine's Text generator parameters).
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <tuple>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }

std::string timecodeOf(double seconds, double fps) {
    const int f = std::max(1, int(std::lround(fps)));
    const long long frames = std::llround(std::max(0.0, seconds) * fps);
    char b[64];
    std::snprintf(b, sizeof b, "%02lld:%02lld:%02lld:%02lld", frames / (3600LL * f), frames / (60LL * f) % 60, frames / f % 60, frames % f);
    return b;
}

bool containsNoCase(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    auto low = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    };
    return low(hay).find(low(needle)) != std::string::npos;
}

const Json* textNode(const Json& clipInfo) {
    if (!clipInfo.isObject() || !clipInfo.at("generator").isArray()) return nullptr;
    for (const auto& n : clipInfo.at("generator").asArray())
        if (n.at("type").asString() == "fx.generate.text") return &n;
    return nullptr;
}

const Json* paramOf(const Json& node, const std::string& key) {
    for (const auto& p : node.at("params").asArray())
        if (p.at("key").asString() == key) return &p;
    return nullptr;
}
}  // namespace

// The script's trace, written straight to its own file and closed after each line: a run that hangs must not hang in a
// print, and stderr is shared with the decoders' own logging on their threads. Here rather than in the anonymous
// namespace because the editor's own steps use it too, to name the call a hang stops in.
void scriptTrace(const char* fmt, ...) {
#if QD_UI_TEST_SEAMS
    static const char* path = std::getenv("FILMDRAFT_SCRIPT_TRACE");  // a test seam: see seamVar in main.cpp
#else
    static const char* path = nullptr;
#endif
    if (!path || !*path) return;
    std::FILE* f = std::fopen(path, "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(f, fmt, ap);
    va_end(ap);
    std::fputc('\n', f);
    std::fclose(f);
}

// The sequence's text layers (generator clips whose graph holds a Text node), in time order.
std::vector<Editor::TextLayer> Editor::textLayers() {
    std::vector<TextLayer> out;
    if (!m_project) return out;
    for (const auto& c : m_clips) {
        if (c.kind != "generator") continue;
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" +
                              std::to_string(c.id) + "\",\"time\":" + std::to_string(c.start) + "}}";
        auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
        if (!r) continue;
        const Json& ci = r.value().at("result");
        const Json* n = textNode(ci);
        if (!n) continue;
        TextLayer t;
        t.clip = c.id;
        t.node = idOf(n->at("id"));
        t.start = c.start;
        t.duration = c.duration;
        if (const Json* p = paramOf(*n, "text")) t.text = p->at("value").asString();
        t.track = c.track < m_tracks.size() ? m_tracks[c.track].label : "";
        out.push_back(std::move(t));
    }
    std::sort(out.begin(), out.end(), [](const TextLayer& a, const TextLayer& b) { return a.start < b.start; });
    return out;
}

// Graphics and Titles > Align To: by the letters themselves, to the frame.
void Editor::alignText(const std::string& way) {
    const auto it = std::ranges::find_if(m_clips, [&](const ClipView& c) { return m_selected.count(c.id) && c.kind == "generator"; });
    if (it == m_clips.end()) return;
    for (const TextLayer& t : textLayers()) {
        if (t.clip != it->id) continue;
        const double at = std::clamp(m_position, it->start, it->start + it->duration - 0.5 / std::max(1.0, m_fps));
        double box[4]{};
        if (qd_effect_box(m_project, m_seq, t.clip, t.node, at, box) != 1) return say(shownText("Nothing is written in it"));
        const auto [w, h] = sequenceSize();
        const double dx = way == "Left" ? -box[0] : way == "Right" ? w - box[2] : way == "Center Horizontally" ? w / 2.0 - (box[0] + box[2]) / 2 : 0;
        const double dy = way == "Top" ? -box[1] : way == "Bottom" ? h - box[3] : way == "Center Vertically" ? h / 2.0 - (box[1] + box[3]) / 2 : 0;
        const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) + "\",\"clip\":\"" + std::to_string(t.clip) +
                              "\",\"time\":" + std::to_string(at) + "}}";
        const auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
        const Json* node = r ? textNode(r.value().at("result")) : nullptr;
        const Json* p = node ? paramOf(*node, "position") : nullptr;
        if (!p || !p->at("value").isArray() || p->at("value").size() < 2) return;
        const double to[2] = {p->at("value").asArray()[0].asNumber() + dx, p->at("value").asArray()[1].asNumber() + dy};
        if (qd_effect_set(m_project, m_seq, t.clip, t.node, "position", to, 2, -1) != 1) say(qd_last_error());
        edited();
        return;
    }
    say(shownText("Only a title can be aligned"));
}

std::vector<std::string> Editor::textLayerTexts() {
    std::vector<std::string> out;
    for (const auto& t : textLayers()) out.push_back(t.text);
    return out;
}

// A new text layer at the playhead on the topmost video track that is free there (or a new one), 3 s long.
qd_id Editor::addTextLayer(const std::string& text, bool caption) {
    if (!m_project || !m_seq) return 0;
    std::vector<std::size_t> video;
    for (std::size_t i = 0; i < m_tracks.size(); ++i)
        if (m_tracks[i].video) video.push_back(i);
    const double len = 3.0;
    qd_id track = 0;
    for (auto it = video.rbegin(); it != video.rend() && !track; ++it) {
        const bool busy = std::any_of(m_clips.begin(), m_clips.end(), [&](const ClipView& c) {
            return c.track == *it && c.start < m_position + len && c.start + c.duration > m_position;
        });
        if (!busy && !m_tracks[*it].locked) track = m_tracks[*it].id;
    }
    if (!track) track = addTrack(m_seq, true);
    if (!track) return 0;
    int w = 1920, h = 1080;
    std::tie(w, h) = sequenceSize();
    // Captions sit low in the frame at a reading size; a title is centred and larger. Both come from Preferences >
    // Graphics (the "Text" settings): Default size is in pixels at 1080 high, so a 4K sequence gets the same look.
    const double defSize = std::atof(prefString("Graphics", "Default size", "54").c_str());
    const double size = caption ? h * 0.05 : (defSize > 0 ? defSize * (double(h) / 1080.0) : h * 0.09);
    const double y = caption ? h * 0.88 : h * 0.5;
    Json node = Json::object();
    node["type"] = "fx.generate.text";
    node["id"] = "1";
    // A graph's parameters are animated properties, so a number is written as the property's own object
    // ({"value": n}). A bare number is not read at all and the node keeps its default, which is how a new text layer
    // used to come out at the node's 96 px in the middle of the frame whatever the sequence was.
    auto animated = [](Json v) {
        Json o = Json::object();
        o["value"] = std::move(v);
        return o;
    };
    Json params = Json::object();
    params["text"] = text;
    params["size"] = animated(Json(size));
    // Default font: the board writes it as family and weight ("Barlow SemiBold"); the text node takes the family and a
    // weight choice, so the two are split here rather than handed over as one name that no font has.
    {
        static const char* kWeights[] = {"Light", "Regular", "Medium", "SemiBold", "Bold", "Black"};
        std::string font = prefString("Graphics", "Default font", "Barlow SemiBold");
        int weight = 1;
        for (int i = 0; i < 6; ++i) {
            const std::string tail = std::string(" ") + kWeights[i];
            if (font.size() > tail.size() && font.compare(font.size() - tail.size(), tail.size(), tail) == 0) {
                font.resize(font.size() - tail.size());
                weight = i;
                break;
            }
        }
        if (!font.empty()) params["font"] = font;
        params["weight"] = animated(Json(double(weight)));
    }
    // Paragraph direction: Automatic / Right-to-Left / Left-to-Right, as the text node's own choice.
    {
        const std::string d = prefString("Graphics", "Paragraph direction", "Automatic");
        params["direction"] = animated(Json(double(d == "Right-to-Left" ? 1 : d == "Left-to-Right" ? 2 : 0)));
    }
    Json pos = Json::array();
    pos.push(double(w) / 2);
    pos.push(y);
    params["position"] = animated(std::move(pos));
    params["max_width"] = animated(Json(w * 0.8));
    node["params"] = std::move(params);
    Json graph = Json::object();
    Json nodes = Json::array();
    nodes.push(std::move(node));
    graph["nodes"] = std::move(nodes);
    graph["connections"] = Json::array();
    graph["output"] = "1";
    const qd_id clip = qd_clip_add_generator(m_project, m_seq, track, graph.dump().c_str(), m_position, len, caption ? "Caption" : "Text");
    if (!clip) {
        m_host.ask(caption ? "Captions" : "Graphics", std::string("The layer was not added:\n") + qd_last_error(), 1);
        return 0;
    }
    m_selected = {clip};
    edited();
    return clip;
}

// ---------------------------------------------------------------- Text / Captions (board Captions, left column)
void Editor::paintTextPanel(const Rect& b, bool captions) {
    const auto layers = textLayers();
    searchField("tx:search", {b.x + 10, b.y + 8, std::min(330.f, b.w - 20), 24}, m_transcriptSearch,
                captions ? "Search captions" : "Search transcript");
    float bx = b.x + 10;
    const float by = b.y + 40;
    if (captions) {
        dialogButton("tx:add", {bx, by, 110, 24}, "Add caption", true, [this] {
            askText("New Caption", "", [this](const std::string& t) {
                if (!t.empty()) addTextLayer(t, true);
            });
        });
        bx += 116;
        dialogButton("tx:edit", {bx, by, 90, 24}, "Edit text", false, [this, layers] {
            for (const auto& l : layers)
                if (m_selected.count(l.clip))
                    askText("Edit Caption", l.text, [this, l](const std::string& t) {
                        qd_effect_set_string(m_project, m_seq, l.clip, l.node, "text", t.c_str());
                        edited();
                    });
        });
    } else {
        // Filler words need the time of each word, which the engine does not give out yet.
        auto off = [&](const char* label, float w) {
            const Rect r{bx, by, w, 24};
            m_c->fillRoundRect(r, 12, T(C::control));
            text(label, r, 12, C::textOff, 400, 1);
            bx += w + 6;
        };
        if (enabled("Create Captions…")) {
            dialogButton("tx:create", {bx, by, 130, 24}, "Create captions", true, [this] { command("Create Captions…"); });
            bx += 136;
        } else off("Create captions", 130);
        if (enabled("Remove Pauses…")) {
            dialogButton("tx:pauses", {bx, by, 128, 24}, "Remove pauses", false, [this] { command("Remove Pauses…"); });
            bx += 134;
        } else off("Remove pauses", 128);
        bx = b.x + 10;
        const Rect r{bx, by + 30, 102, 24};
        m_c->fillRoundRect(r, 12, T(C::control));
        text("Filler words", r, 12, C::textOff, 400, 1);
    }
    const float top = b.y + (captions ? 76 : 103);
    m_c->fillRect({b.x, top - 1, b.w, 1}, T(C::barBorder));
    if (layers.empty()) {
        text(captions ? "No captions yet — Add caption puts one at the playhead" : "The sequence has no text yet",
             {b.x + 10, top + 20, b.w - 20, 14}, 12, C::textOff, 400, 1);
        return;
    }
    m_c->pushClip({b.x, top, b.w, b.bottom() - top});
    float y = top + 10 - m_textScroll;
    for (const auto& l : layers) {
        if (!containsNoCase(l.text, m_transcriptSearch)) continue;
        const float lines = std::max(1.f, std::ceil(measure(l.text, 13) / std::max(1.f, b.w - 40)));
        const float h = 32 + lines * 18;
        const bool current = m_position >= l.start && m_position < l.start + l.duration;
        const bool selected = m_selected.count(l.clip) > 0;
        if (current || selected) m_c->fillRoundRect({b.x + 6, y - 6, b.w - 12, h}, 4, T(rgb(0x222222)));
        if (selected) m_c->strokeRoundRect({b.x + 6, y - 6, b.w - 12, h}, 4, 1, T(C::accentRange));
        m_c->fillRoundRect({b.x + 16, y + 3, 8, 8}, 4, T(l.track.size() && l.track[1] % 2 ? rgb(0x6EA6E8) : rgb(0xE28AA9)));
        text(captions ? "Caption · " + l.track : l.track, {b.x + 32, y, b.w - 130, 14}, 12, C::textStrong, 600);
        text(timecodeOf(l.start, m_fps), {b.right() - 90, y + 1, 76, 13}, 10.5f, C::textFaint, 400, 2);
        TextStyle st;
        st.size = 13;
        st.color = T(C::text);
        st.wrap = true;
        st.lineHeight = 18;
        (void)m_c->text(l.text, {b.x + 16, y + 21, b.w - 32, lines * 18}, st);
        // The words found by the search, marked in amber (on a one-line caption, where they can be placed exactly).
        if (!m_transcriptSearch.empty() && lines == 1) {
            std::string low = l.text, nd = m_transcriptSearch;
            std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            std::transform(nd.begin(), nd.end(), nd.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            const auto at = low.find(nd);
            if (at != std::string::npos) {
                const float x0 = b.x + 16 + measure(std::string_view(l.text).substr(0, at), 13);
                const float ww = measure(std::string_view(l.text).substr(at, nd.size()), 13);
                m_c->fillRoundRect({x0 - 2, y + 21, ww + 4, 16}, 2, T(C::accent));
                text(std::string(l.text.substr(at, nd.size())), {x0, y + 21, ww + 2, 16}, 13, C::onAccent);
            }
        }
        auto& hh = hit({b.x + 6, y - 6, b.w - 12, h}, "tx:item:" + std::to_string(l.clip), Cursor::Hand);
        const TextLayer layer = l;
        hh.down = [this, layer](const Mouse&) {
            m_selected = {layer.clip};
            seek(layer.start);
            refresh();
        };
        hh.dbl = [this, layer, captions](const Mouse&) {
            // A title opens in the Title tool (board TitleEdit), where its box and handles sit over the frame; a
            // caption has no box or handles on any board, so its words are edited in place.
            if (!captions) {
                openTitleTool(layer.clip);
                return;
            }
            askText("Edit Caption", layer.text, [this, layer](const std::string& t) {
                qd_effect_set_string(m_project, m_seq, layer.clip, layer.node, "text", t.c_str());
                edited();
            });
        };
        y += h + 10;
    }
    m_c->popClip();
    const float content = y + m_textScroll - top;
    hit({b.x, top, b.w, b.bottom() - top}, "tx:scroll").wheel = [this, content, b, top](float notches, unsigned) {
        m_textScroll = std::clamp(m_textScroll - notches * 40, 0.f, std::max(0.f, content - (b.bottom() - top)));
    };
}

// ---------------------------------------------------------------- Essential Graphics (board EssentialGraphics)
void Editor::paintEssentialGraphics(const Rect& b) {
    const Json* node = textNode(m_clipInfo);
    // Browse / Edit, as on the board; Browse offers the layers the program can make.
    const char* tabs[] = {"Browse", "Edit"};
    float tx = b.x + 10;
    for (int i = 0; i < 2; ++i) {
        const bool on = (i == 1) == (node != nullptr || m_graphicsEdit);
        const float w = measure(tabs[i], 12) + 20;
        if (on) m_c->fillRoundRect({tx, b.y + 8, w, 24}, 12, T(C::control));
        text(tabs[i], {tx, b.y + 8, w, 24}, 12, on ? C::textStrong : C::textMuted, 400, 1);
        hit({tx, b.y + 8, w, 24}, std::string("eg:tab:") + tabs[i]).down = [this, i](const Mouse&) { m_graphicsEdit = i == 1; };
        tx += w + 4;
    }
    float y = b.y + 46;
    m_c->fillRect({b.x, y - 6, b.w, 1}, T(C::barBorder));
    if (!node) {
        text("New layer", {b.x + 10, y + 4, b.w - 20, 14}, 12, C::textStrong, 600);
        y += 28;
        const char* kinds[] = {"Text", "Caption"};
        for (int i = 0; i < 2; ++i) {
            const Rect r{b.x + 10, y, b.w - 20, 30};
            m_c->fillRoundRect(r, 4, T(lit(std::string("eg:new:") + kinds[i], C::controlRaised, C::control)));
            icon(i == 0 ? "text" : "captions", {r.x + 10, r.y + 8, 14, 14}, C::text);
            text(kinds[i], {r.x + 34, r.y + 8, r.w - 44, 14}, 12, C::text);
            hit(r, std::string("eg:new:") + kinds[i], Cursor::Hand).down = [this, i](const Mouse&) {
                if (!m_project) return;
                askText(i == 0 ? "New Text" : "New Caption", i == 0 ? "Title" : "", [this, i](const std::string& t) {
                    if (!t.empty()) addTextLayer(t, i == 1);
                });
            };
            y += 36;
        }
        return;
    }
    const qd_id clip = idOf(m_clipInfo.at("id")), nid = idOf(node->at("id"));
    auto num = [&](const char* key, double def) {
        const Json* p = paramOf(*node, key);
        return p && p->at("value").isNumber() ? p->at("value").asNumber() : def;
    };
    auto colour = [&](const char* key) {
        std::array<double, 4> c{0, 0, 0, 0};
        if (const Json* p = paramOf(*node, key); p && p->at("value").isArray())
            for (std::size_t i = 0; i < 4 && i < p->at("value").size(); ++i) c[i] = p->at("value").asArray()[i].asNumber();
        return c;
    };
    auto set = [this, clip, nid](const char* key, std::vector<double> v) {
        qd_effect_set(m_project, m_seq, clip, nid, key, v.data(), int(v.size()), -1);
        reloadClip();
    };
    const std::string textValue = paramOf(*node, "text") ? paramOf(*node, "text")->at("value").asString() : "";
    text(m_clipInfo.at("name").asString() + " · " + textValue, {b.x + 10, y, b.w - 20, 14}, 12, C::textStrong, 600);
    y += 25;
    // The layer row: the text itself; double-click edits it.
    {
        const Rect r{b.x + 10, y, b.w - 20, 26};
        m_c->fillRoundRect(r, 4, T(rgb(0x2C2C2C)));
        icon("text", {r.x + 10, r.y + 6, 14, 14}, C::text);
        text(textValue, {r.x + 40, r.y + 6, r.w - 50, 14}, 12, C::white);
        auto& h = hit(r, "eg:layer", Cursor::IBeam);
        auto edit = [this, clip, nid, textValue](const Mouse&) {
            askText("Edit Text", textValue, [this, clip, nid](const std::string& t) {
                qd_effect_set_string(m_project, m_seq, clip, nid, "text", t.c_str());
                edited();
            });
        };
        h.dbl = edit;
        y += 34;
    }
    auto section = [&](const char* title) {
        m_c->fillRect({b.x, y, b.w, 1}, T(C::barBorder));
        icon("chevron-down", {b.x + 12, y + 13, 11, 11}, C::textMuted);
        text(title, {b.x + 31, y + 11, b.w - 50, 14}, 12, C::textStrong, 600);
        y += 39;
    };
    auto slider = [&](const char* label, const char* key, double lo, double hi, double def, const char* fmt, double scale = 1) {
        const double v = num(key, def);
        char shown[32];
        std::snprintf(shown, sizeof shown, fmt, v * scale);
        sliderRow(std::string("eg:") + key, {b.x + 10, y, b.w - 20, 22}, label, v, lo, hi, shown, [set, key](double x) { set(key, {x}); },
                  [this] { edited(); }, true, b.x + 102, std::max(60.f, b.w - 200));
        y += 28;
    };
    section("Align and Transform");
    {
        const Json* p = paramOf(*node, "position");
        double px = 0, py = 0;
        if (p && p->at("value").isArray()) {
            px = p->at("value").asArray()[0].asNumber();
            py = p->at("value").asArray()[1].asNumber();
        }
        text("Position", {b.x + 10, y, 80, 14}, 12, C::textMuted);
        char v[48];
        std::snprintf(v, sizeof v, "%.1f %.1f", px, py);
        text(v, {b.x + 94, y + 1, 160, 13}, 11, C::accent);
        auto& h = hit({b.x + 90, y - 3, 150, 20}, "eg:position", Cursor::SizeWE);
        h.down = [this, px, py, set](const Mouse& m) {
            const float x0 = m.x, y0 = m.y;
            startDrag([=](const Mouse& mm) { set("position", {px + (mm.x - x0) * 2, py + (mm.y - y0) * 2}); }, [this](const Mouse&) { edited(); },
                      Cursor::Move);
        };
        y += 28;
    }
    slider("Scale", "scale", 0, 4, 1, "%.0f %%", 100);
    slider("Opacity", "opacity", 0, 1, 1, "%.1f %%", 100);
    section("Text");
    {
        static const std::vector<std::string> fonts = {"ZT Nature", "Vazirmatn", "Noto Sans Arabic", "Arial", "Segoe UI"};
        const std::string font = paramOf(*node, "font") ? paramOf(*node, "font")->at("value").asString() : "";
        std::vector<std::string> options = fonts;
        if (std::find(options.begin(), options.end(), font) == options.end() && !font.empty()) options.insert(options.begin(), font);
        int fi = int(std::find(options.begin(), options.end(), font) - options.begin());
        text("Font", {b.x + 10, y + 5, 80, 14}, 12, C::textMuted);
        choiceField("eg:font", {b.x + 98, y, b.w - 108, 24}, options, fi, [this, clip, nid, options](int i) {
            if (i < 0 || i >= int(options.size())) return;
            qd_effect_set_string(m_project, m_seq, clip, nid, "font", options[std::size_t(i)].c_str());
            edited();
        });
        y += 28;
        const Json* wp = paramOf(*node, "weight");
        std::vector<std::string> weights;
        if (wp && wp->at("choices").isArray())
            for (const auto& c : wp->at("choices").asArray()) weights.push_back(c.asString());
        int wi = int(num("weight", 1));
        text("Style", {b.x + 10, y + 5, 80, 14}, 12, C::textMuted);
        choiceField("eg:weight", {b.x + 98, y, b.w - 108, 24}, weights, wi, [this, set](int i) {
            set("weight", {double(i)});
            edited();
        });
        y += 28;
    }
    slider("Size", "size", 4, 300, 96, "%.0f");
    slider("Tracking", "tracking", -20, 200, 0, "%.0f");
    {   // alignment: centre / start / end (the engine's choices), as three 28 x 24 buttons
        const int align = int(num("align", 0));
        const char* icons[] = {"align", "align", "align"};  // one board icon; the buttons are left, centre, right
        const int value[] = {1, 0, 2};
        for (int i = 0; i < 3; ++i) {
            const Rect r{b.x + 10 + float(i) * 32, y, 28, 24};
            m_c->fillRoundRect(r, 4, T(align == value[i] ? C::sliderTrack : C::control));
            icon(icons[i], {r.x + 7, r.y + 5, 14, 14}, C::text);
            const int v = value[i];
            hit(r, std::string("eg:align:") + icons[i]).down = [set, this, v](const Mouse&) {
                set("align", {double(v)});
                edited();
            };
        }
        y += 36;
    }
    section("Appearance");
    auto toggle = [&](const std::string& id, bool on, const std::string& label, std::function<void()> act, bool enabled = true, const std::function<void()>& last = nullptr) {
        const Rect box{b.x + 10, y, 14, 14};
        if (on) {
            m_c->fillRoundRect(box, 3, T(C::accent));
            icon("check", {box.x + 2, box.y + 2, 10, 10}, C::onAccent);
        } else {
            m_c->strokeRoundRect(box, 3, 1.5f, T(enabled ? C::textFaint : C::textOff));
        }
        text(label, {b.x + 32, y, b.w - 42, 14}, 12, enabled ? C::text : C::textOff);
        if (enabled) hit({b.x + 8, y - 4, b.w - 16, 22}, id, Cursor::Hand).down = [act](const Mouse&) { act(); };
        if (last) last();
        y += 26;
    };
    const auto fill = colour("fill"), stroke = colour("stroke"), shadow = colour("shadow");
    // A tick, and at the end of its line the colour: a press opens the card.
    const auto swatch = [&](const char* key, const std::array<double, 4>& light) {
        const std::array<double, 3> now{codeOf(light[0]), codeOf(light[1]), codeOf(light[2])};
        const Rect r{b.right() - 46, y - 1, 36, 16};
        const auto part = [&](std::size_t i) { return std::uint32_t(std::lround(std::clamp(now[i], 0.0, 1.0) * 255)); };
        const std::string id = std::string("eg:colour:") + key;
        m_c->fillRoundRect(r, 3, rgb(part(0) << 16 | part(1) << 8 | part(2)));
        m_c->strokeRoundRect(r, 3, 1, T(lit(id, C::text, C::pillRing)));
        auto& h = hit(r, id, Cursor::Hand);
        h.tip = "Set color";
        h.down = [this, now, set, key, alpha = light[3]](const Mouse&) {
            pickFrom(now, [this, set, key, alpha](const std::array<double, 3>& c) {
                set(key, {lightOf(c[0]), lightOf(c[1]), lightOf(c[2]), alpha > 0 ? alpha : 1.0});
                if (m_pb) qd_playback_refresh(m_pb);
            });
        };
    };
    toggle("eg:fill", fill[3] > 0, "Fill", [set, fill, this] {
        set("fill", {fill[0], fill[1], fill[2], fill[3] > 0 ? 0.0 : 1.0});
        edited();
    }, true, [&] { swatch("fill", fill); });
    const double sw = num("stroke_width", 0);
    toggle("eg:stroke", sw > 0, "Stroke", [set, sw, stroke, this] {
        set("stroke_width", {sw > 0 ? 0.0 : 4.0});
        if (stroke[3] <= 0) set("stroke", {stroke[0], stroke[1], stroke[2], 1.0});
        edited();
    }, true, [&] { swatch("stroke", stroke); });
    toggle("eg:background", false, "Background", [] {}, false);  // the Text generator has no background box yet
    toggle("eg:shadow", shadow[3] > 0, "Shadow", [set, shadow, this] {
        set("shadow", {shadow[0], shadow[1], shadow[2], shadow[3] > 0 ? 0.0 : 0.6});
        if (shadow[3] <= 0) set("shadow_offset", {4, 4});
        edited();
    }, true, [&] { swatch("shadow", shadow); });
    section("Responsive Design · Time");
    text("Intro", {b.x + 10, y, 80, 14}, 12, C::textOff);
    text(timecodeOf(0, m_fps), {b.x + 94, y + 1, 120, 13}, 11, C::textOff);
    y += 28;
    text("Outro", {b.x + 10, y, 80, 14}, 12, C::textOff);
    text(timecodeOf(0, m_fps), {b.x + 94, y + 1, 120, 13}, 11, C::textOff);
}



std::string Editor::runCheckScript(const std::string& stepsJson) {
    auto j = Json::parse(stepsJson);
    if (!j || !j.value().isArray()) {
        // How many bytes arrived and how they begin: "not a JSON array" on its own cannot tell an empty file from a
        // file in another encoding from a script with a real mistake in it, and each has a different fix.
        std::string head = stepsJson.substr(0, 60);
        for (char& c : head)
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        char size[96];
        std::snprintf(size, sizeof size, " (%zu bytes, starts: %s)", stepsJson.size(), head.c_str());
        return "the steps are not a JSON array" + std::string(size);
    }
    for (const auto& step : j.value().asArray()) {
        if (!step.isArray() || step.size() < 1) return "a step is not [name, params]";
        const std::string name = step.asArray()[0].asString();
        // Which step is running, on stderr, so a run that never returns says where it stopped instead of leaving only a
        // picture. The picture says what the window showed; this says which step was on the stack.
        scriptTrace("script step: %s", name.c_str());
        const Json& prm = step.size() > 1 ? step.asArray()[1] : Json();
        auto str = [&](const char* k) { return prm.isObject() && prm.at(k).isString() ? prm.at(k).asString() : std::string(); };
        if (name == "project.create") {
            if (!newProject()) return "project.create: " + std::string(qd_last_error());
            const std::string nm = str("name").empty() ? "Untitled" : str("name");
            m_projectName = nm;
            qd_project_set_name(m_project, nm.c_str());
            if (!str("location").empty()) m_projectPath = str("location") + "/" + nm + ".fdproj";
        } else if (name == "media.import") {
            std::vector<std::string> files;
            if (prm.isObject() && prm.at("files").isArray())
                for (const auto& f : prm.at("files").asArray()) files.push_back(f.asString());
            // A script runs with no window between its steps, so this one waits: the step's own result is the
            // project it leaves behind, and a step that returned while the checker was still reading left the next
            // step looking at an empty project.
            checkThenImportAndWait(files);
        } else if (name == "media.newBin") {
            if (!m_project || !qd_bin_add(m_project, nullptr, 0)) return "media.newBin: " + std::string(qd_last_error());
            edited();
        } else if (name == "sequence.fromMedia") {
            // Every imported item on the timeline, one after another (as dropping them on an empty timeline does).
            std::vector<std::string> paths;
            for (const auto& m : m_media) paths.push_back(m.path);
            if (!paths.empty()) sequenceFromFiles(paths, "Sequence 01"), edited();
        } else if (name == "ui.clickHit") {
            // A real click on a real region: the same mouseDown/mouseUp the window sends, at the centre of what the
            // last paint registered. It is how a CI run reaches an interactive handler the other steps skip.
            const std::string prefix = str("hit");
            const bool dbl = prm.isObject() && prm.at("dbl").isBool() && prm.at("dbl").asBool();
            auto findHit = [this, &prefix]() -> const Hit* {
                for (const auto& h : m_hits)
                    if (hitNamed(h.id, prefix)) return &h;
                return nullptr;
            };
            const Hit* found = findHit();
            scriptTrace("clickHit %s: %s", prefix.c_str(), found ? "found" : "not found");
            // The regions a click uses are the ones the last paint registered, and this step's own predecessors (a new
            // project, an imported item) change what the window shows. A user sees the item in the Project panel before
            // clicking it, so the frame is painted again here instead of clicking a window that has not drawn yet -
            // which is why this step used to report "nothing was drawn with the id media:0" against a window that was
            // drawing fine.
            if (!found && m_host.paintNow()) {
                found = findHit();
                scriptTrace("clickHit %s: %s after painting the frame", prefix.c_str(), found ? "found" : "still not found");
            }
            if (!found) {
                // Name what was drawn: the log then says which panel was empty instead of only which id was missing.
                std::string drawn;
                for (const auto& h : m_hits) {
                    if (drawn.size() > 400) { drawn += ", ..."; break; }
                    if (!drawn.empty()) drawn += ", ";
                    drawn += h.id;
                }
                return "ui.clickHit: nothing was drawn with the id " + prefix +
                       (drawn.empty() ? "; the last paint registered no regions at all" : "; drawn: " + drawn);
            }
            const float inPlace = found->r.x + found->r.w / 2, cx = found->mirrored ? m_w - inPlace : inPlace, cy = found->r.y + found->r.h / 2;
            // Where inside the click it stops, if it stops: the down, the paint that follows it, or the up.
            scriptTrace("clickHit %s: down at %.0f,%.0f", prefix.c_str(), cx, cy);
            mouseDown(cx, cy, 0, dbl, 0);
            scriptTrace("clickHit %s: down returned", prefix.c_str());
            mouseUp(cx, cy, 0);
            scriptTrace("clickHit %s: up returned", prefix.c_str());
        } else if (name == "media.open") {
            // A file into the Source monitor, as double-clicking it in the Media Browser does.
            const std::string want = str("path");
            int idx = -1;
            for (int i = 0; i < int(m_media.size()) && idx < 0; ++i)
                if (want.empty() ? i == int(prm.isObject() ? prm.at("index").asInt() : 0) : m_media[std::size_t(i)].path == want)
                    idx = i;
            if (idx < 0) return "media.open: no such item";
            openInSource(idx);
        } else if (name == "title.open") {
            // The Title tool on a new title, the way Graphics and Titles > New Layer > Text opens it, so the run can
            // take a picture of the screen. The words are the board's own sample when the step gives them.
            const std::string nm = str("name"), rl = str("role");
            if (const qd_id clip = addTitleGraphic(nm.empty() ? "Title" : nm, rl)) openTitleTool(clip);
            if (!m_dialog || m_dialog->kind != "title-edit") return "title.open: the Title tool did not open";
        } else if (name == "panel.open") {
            // A panel from the Window menu: opened where the layout puts it, and shown.
            const std::string panel = str("panel");
            if (panel.empty()) return "panel.open: no panel";
            // Through the Window menu's own command, not straight into the workspace: the menu is what supplies the
            // placement hint for a panel the board does not draw, so a step that called workspace.open itself put the
            // panel somewhere no user would see it - and the picture then proved nothing about where it lands.
            if (!openPanelById(panel)) return "panel.open: no Window menu row for " + panel;
        } else if (name == "project.save") {
            if (m_projectPath.empty()) return "project.save: no location";
            save(false);
            if (m_dirty) return "project.save: " + std::string(qd_last_error());
        } else if (auto extra = runAcceptanceStep(name, prm); extra.has_value()) {
            if (!extra->empty()) return *extra;
        } else {
            return "unknown step " + name;
        }
    }
    refresh();
    return {};
}

}  // namespace fd
