// FilmDraft Pro 2027 - the Effects panel (board FxPanel): search, the GPU / 32-bit / YUV / favourites filters, the
// folders of the engine's effects (Audio Effects and Video Effects by category, the transitions, Draft Color Presets),
// each effect with its icon and badges; double-click applies to the selected clips, dragging onto a clip applies to
// it, dragging a transition onto a clip sets its transition.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "draftui/Assets.h"
#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
bool inside(const Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); }

std::string slug(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if (std::isalnum(c)) out += char(std::tolower(c));
        else if ((c == ' ' || c == '-' || c == '/') && !out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out;
}

bool matches(const std::string& name, const std::string& search) {
    if (search.empty()) return true;
    std::string a = name, b = search;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return a.find(b) != std::string::npos;
}
}  // namespace

// The FX-* boards read into one file: description, icon and Folder › Category of each effect, by engine type.
const Json* Editor::fxSpec(const std::string& type) {
    if (!m_fxSpecsLoaded) {
        m_fxSpecsLoaded = true;
        const auto specs = draftui::assets::readText(
            (std::filesystem::path(m_paths.boards).parent_path() / "fx" / "fx_specs.json").generic_string());
        if (auto j = Json::parse(specs.value_or("")); j && j.value().isArray())
            for (const auto& s : j.value().asArray())
                if (s.at("engine").isString()) m_fxSpecs[s.at("engine").asString()] = s;
    }
    const auto it = m_fxSpecs.find(type);
    return it == m_fxSpecs.end() ? nullptr : &it->second;
}

void Editor::paintEffects(const Rect& b) {
    static const Json catalog = [] {
        auto r = Json::parse(qd_bridge_call(nullptr, "{\"id\":1,\"method\":\"effects.list\",\"params\":{}}", "project.read"));
        return r && r.value().at("result").isObject() ? r.value().at("result") : Json::object();
    }();
    // search and filters, side by side
    const float searchW = std::clamp(b.w * 0.45f, 80.f, 220.f);
    searchField("fx:search", {b.x + 8, b.y + 8, searchW, 24}, m_fxSearch, "Search effects");
    const char* filters[] = {"effects/fx-gpu", "effects/fx32", "effects/fx-yuv", "effects/fx-star"};
    const char* tips[] = {"Accelerated effects", "32-bit colour effects", "YUV effects", "Favourites"};
    for (int i = 0; i < 4; ++i) {
        const Rect r{b.x + 8 + searchW + 10 + float(i) * 26, b.y + 8, 24, 24};
        const bool on = m_fxFilter & (1u << i);
        const std::string fid = std::string("fx:filter:") + tips[i];
        if (on) m_c->fillRoundRect(r, kSmall.radius, T(C::accentSoft));
        else hoverGround(fid, r, kSmall.radius, C::hoverFill);
        icon(filters[i], {r.x + 5, r.y + 5, 14, 14}, on ? Ink(C::accent) : lit(fid, C::textStrong, C::text));
        hit(r, std::string("fx:filter:") + tips[i], Cursor::Hand).down = [this, i](const Mouse&) { m_fxFilter ^= 1u << i; };
    }
    m_c->fillRect({b.x, b.y + 40, b.w, 1}, T(C::barBorder));
    // the tree: folders -> categories -> effects
    struct Item {
        std::string type, name, kind;  // kind: video, audio, transition
        bool gpu = false;
    };
    std::map<std::string, std::map<std::string, std::vector<Item>>> tree;  // folder -> category -> items
    const bool wantGpu = m_fxFilter & 1u, wantYuv = m_fxFilter & 4u, wantFav = m_fxFilter & 8u;
    auto favourite = [this](const std::string& type) { return prefBool("Effects", "favourite:" + type, false); };
    // Bins of a person's own, each with the effects they put in it.
    const std::string binsKey = prefKey("Effects", "Custom bins");
    Json bins = Json::object();
    if (m_prefs.contains(binsKey))
        if (auto j = Json::parse(m_prefs.at(binsKey).asString()); j && j.value().isObject()) bins = j.value();
    const auto keepBins = [this, binsKey](const Json& all) {
        m_prefs[binsKey] = all.dump(0);
        savePrefs();
    };
    auto add = [&](const std::string& folder, const std::string& cat, Item it) {
        if ((!matches(it.name, m_fxSearch) && !(m_arabic && matches(arabicShown(it.name), m_fxSearch))) || (wantGpu && !it.gpu) || wantYuv || (wantFav && !favourite(it.type))) return;
        for (const auto& [bin, types] : bins.asObject())
            if (std::ranges::any_of(types.asArray(), [&](const Json& t) { return t.asString() == it.type; })) tree["bin:" + bin][""].push_back(it);
        tree[folder][cat].push_back(std::move(it));
    };
    for (const EffectPreset& p : effectPresets()) add("Presets", "", Item{"preset:" + p.file, p.name, p.sound ? "audio" : "video", false});
    if (catalog.at("video").isArray())
        for (const auto& e : catalog.at("video").asArray()) {
            const std::string kind = e.at("kind").isString() ? e.at("kind").asString() : "";
            if (kind == "generator") continue;
            Item it{e.at("type").asString(), e.at("name").asString(), kind == "transition" ? "transition" : "video",
                    e.at("gpu").isBool() && e.at("gpu").asBool()};
            add(kind == "transition" ? "Video Transitions" : "Video Effects", e.at("category").asString(), it);
        }
    if (catalog.at("audio").isArray())
        for (const auto& e : catalog.at("audio").asArray())
        {
            const bool cross = e.at("type").asString().rfind("atrans.", 0) == 0;
            add(cross ? "Audio Transitions" : "Audio Effects", e.at("category").asString(), Item{e.at("type").asString(), e.at("name").asString(), cross ? "transition" : "audio", false});
        }
    const auto newBin = [this, bins, keepBins](const std::string& type) {
        askText("New Custom Bin", "Custom Bin " + std::to_string(bins.size() + 1), [bins, keepBins, type](const std::string& name) {
            if (name.empty()) return;
            Json all = bins, list = bins.contains(name) ? bins.at(name) : Json::array();
            if (!type.empty()) list.push(type);
            all[name] = std::move(list);
            keepBins(all);
        });
    };
    const float foot = b.bottom() - 28;
    m_c->fillRect({b.x, foot, b.w, 1}, T(C::barBorder));
    iconButton("fx:bin", "folder-plus", {b.right() - 60, foot + 3, S::control, 22}, 15, C::text, [newBin] { newBin(""); });
    m_nextHits.back().tip = shownText("New Custom Bin");
    const bool canGo = bins.contains(m_fxBin);
    iconButton("fx:bin:gone", "trash", {b.right() - 30, foot + 3, S::control, 22}, 15, canGo ? C::text : C::textOff, canGo ? std::function<void()>([this, bins, keepBins] {
        Json all = Json::object();
        for (const auto& [name, list] : bins.asObject())
            if (name != m_fxBin) all[name] = list;
        m_fxBin.clear();
        keepBins(all);
    }) : nullptr);
    m_nextHits.back().tip = shownText("Delete Custom Bin");
    const std::size_t firstRow = m_nextHits.size();
    m_c->pushClip({b.x, b.y + 41, b.w, b.h - 41 - 28});
    float y = b.y + 49 - m_fxScroll;
    const bool searching = !m_fxSearch.empty() || m_fxFilter;
    auto row = [&](float indent, const std::string& key, const std::string& label, bool folder, std::size_t) {
        const bool open = searching || m_fxOpen.count(key);
        const std::string id = "fx:row:" + key;
        hoverGround(id, {b.x, y - 2, b.w, 22}, 0, C::hoverFill);
        chevron(id, open, {b.x + 8 + indent, y + 2, 10, 10}, C::textMuted);
        icon(folder ? "folder" : "folder", {b.x + 24 + indent, y + 1, 13, 13}, C::textMuted);
        text(label, {b.x + 43 + indent, y, b.w - 80 - indent, 14}, 12, C::text);
        hit({b.x, y - 2, b.w, 22}, id, Cursor::Hand).down = [this, key, open](const Mouse&) {
            if (open) m_fxOpen.erase(key);
            else m_fxOpen.insert(key);
        };
        y += 22;
        return open;
    };
    const float marks = std::max(b.x + 120, std::min(b.right() - 84, b.x + 262));  // one column for all, near the names
    auto effect = [&](float indent, const Item& it) {
        const std::string id = "fx:" + it.type;
        const bool sel = m_fxSelected == it.type;
        if (sel) m_c->fillRect({b.x, y - 3, b.w, 22}, T(ControlInk::groundOver));
        else hoverGround(id, {b.x, y - 3, b.w, 22}, 0, C::hoverFill);
        const Json* spec = fxSpec(it.type);
        const std::string s = spec ? spec->at("slug").asString() : slug(it.name);
        const bool own = draftui::assets::exists(m_paths.icons + "/effects/" + s + ".svg");
        const std::string ic = own ? "effects/" + s : it.kind == "audio" ? "effects/fx-audio" : it.kind == "transition" ? "effects/fx-transition" : "effects/fx-video";
        icon(ic, {b.x + 54 + indent - 28, y, 13, 13}, C::text);
        if (it.type == defaultTransition(it.type.rfind("atrans.", 0) == 0))  // the one the handles and Ctrl+D put in
            m_c->strokeRoundRect({b.x + 52 + indent - 28, y - 2, 17, 17}, 3, 1, T(C::accent));
        text(it.name, {b.x + 73 + indent - 28, y - 1, marks - b.x - 54 - indent, 14}, 12, sel ? C::textStrong : C::text);
        if (it.kind != "audio") {  // badges: accelerated, 32-bit (the engine works in float), YUV
            if (it.gpu) icon("effects/fx-gpu", {marks, y, 13, 13}, C::textMuted);
            icon("effects/fx32", {marks + 26, y, 13, 13}, C::textMuted);
        }
        if (favourite(it.type)) icon("effects/fx-star", {marks + 52, y, 13, 13}, C::accent);
        auto& h = hit({b.x, y - 3, b.w, 22}, id, Cursor::Hand);
        h.tip = it.name;
        const Item item = it;
        h.down = [this, item, ic](const Mouse& m0) {
            m_fxSelected = item.type;
            startDrag([this, m0, name = item.name, ic, type = item.type](const Mouse& mm) {
                if (std::hypot(mm.x - m0.x, mm.y - m0.y) > 4) m_carried = Carried::Effect, m_carriedName = name, m_carriedIcon = ic, m_carriedType = type;
            },
                      [this, item](const Mouse& mm) {
                          if (m_carried != Carried::Effect) return;
                          m_carried = Carried::None;
                          // onto Effect Controls: the clip that is shown there
                          const bool controls = m_surface == "effect_controls" || (m_surface.empty() && std::ranges::any_of(m_groups, [&](const Group& g) {
                              return inside(g.r, mm.x, mm.y) && g.panels[std::size_t(std::clamp(g.active, 0, int(g.panels.size()) - 1))] == "effect_controls";
                          }));
                          if (controls) {
                              if (putOnFile(item.type, item.kind)) return;
                              for (const auto& c : m_clips)
                                  if (c.id == m_effectClip && c.track < m_tracks.size()) {
                                      // The panel shows the picture and the sound of one shot: each effect goes to its own.
                                      const auto own = std::ranges::find_if(m_clips, [&](const ClipView& o) {
                                          return (o.id == c.id || (c.link && o.link == c.link)) && takesEffect(item.type, o);
                                      });
                                      if (own != m_clips.end()) applyEffect(item.type, item.kind, qd_id(own->id), m_tracks[own->track].id);
                                      return;
                                  }
                              return;
                          }
                          if (!here("timeline") || !inside(m_tlArea, m_mouse.x, m_mouse.y)) return;  // the timeline is never mirrored
                          if (item.kind == "transition") {
                              dropTransition(item.type, m_mouse);
                              return;
                          }
                          const double at = xToTime(m_mouse.x);
                          for (const auto& c : m_clips) {
                              const TrackView& t = m_tracks[c.track];
                              const float ty = m_tlArea.y + t.y;
                              if (mm.y < ty || mm.y >= ty + t.h || at < c.start || at >= c.start + c.duration) continue;
                              if (takesEffect(item.type, c)) applyEffect(item.type, item.kind, c.id, t.id);
                              return;
                          }
                      },
                      Cursor::Arrow);
        };
        h.dbl = [this, item](const Mouse&) {
            if (item.type.starts_with("preset:")) return (void)applyEffectPreset(item.type.substr(7), {m_selected.begin(), m_selected.end()});
            std::vector<std::pair<qd_id, qd_id>> to;  // of a picture and its sound, both chosen, the one it is for
            for (const auto& c : m_clips)
                if (m_selected.count(c.id) && takesEffect(item.type, c)) to.emplace_back(c.id, m_tracks[c.track].id);
            const Step one(*this);
            if (putOnFile(item.type, item.kind)) return;
            for (const auto& [clip, track] : to) applyEffect(item.type, item.kind, clip, track);
        };
        h.right = [this, item, favourite, bins, keepBins, newBin](const Mouse& m) {
            MenuItem fav;
            fav.label = favourite(item.type) ? "Remove from Favourites" : "Add to Favourites";
            fav.command = "fav";
            std::vector<MenuItem> items{fav};
            const bool sound = item.type.rfind("atrans.", 0) == 0;
            if (sound || item.kind == "transition") {
                MenuItem first;
                first.label = "Set Selected as Default Transition";
                first.command = "default";
                first.checked = defaultTransition(sound) == item.type;
                items.insert(items.begin(), first);
            }
            if (item.type.starts_with("preset:")) {
                for (const auto& [label, what] : {std::pair{"Import Presets…", "import"}, std::pair{"Export Presets…", "export"}, std::pair{"Delete", "delete"}}) {
                    MenuItem one;
                    one.label = label;
                    one.command = std::string("preset:") + what;
                    items.push_back(one);
                }
            }
            MenuItem into;
            into.label = "Add to Custom Bin";
            into.submenu = true;
            for (const auto& [bin, types] : bins.asObject()) {
                MenuItem one;
                one.label = bin;
                one.command = "bin:" + bin;
                one.checked = std::ranges::any_of(types.asArray(), [&](const Json& t) { return t.asString() == item.type; });
                into.items.push_back(one);
            }
            MenuItem fresh;
            fresh.label = "New Custom Bin…";
            fresh.command = "bin+";
            into.items.push_back(fresh);
            items.push_back(into);
            const std::string c = menu(items, m.x, m.y);
            if (c == "bin+") newBin(item.type);
            if (c.starts_with("preset:")) presetFile(c.substr(7), item.type.substr(7));
            if (c.starts_with("bin:")) {
                Json all = bins, list = Json::array();
                bool had = false;
                for (const Json& t : bins.at(c.substr(4)).asArray()) t.asString() == item.type ? (void)(had = true) : (void)list.push(t);
                if (!had) list.push(item.type);
                all[c.substr(4)] = std::move(list);
                keepBins(all);
            }
            if (c == "default") {
                m_prefs[prefKey("Timeline", sound ? "Default audio transition" : "Default video transition")] = item.type;
                savePrefs();
            }
            if (c == "fav") {
                m_prefs[prefKey("Effects", "favourite:" + item.type)] = !favourite(item.type);
                savePrefs();
            }
        };
        y += 22;
    };
    // the folders in the board's order; Presets and Draft Color Presets hold the presets saved on this computer
    for (const char* folder : {"Presets", "Draft Color Presets", "Audio Effects", "Audio Transitions", "Video Effects", "Video Transitions"}) {
        const auto f = tree.find(folder);
        if (searching && f == tree.end()) continue;
        std::size_t n = 0;
        if (f != tree.end())
            for (const auto& [c, l] : f->second) n += l.size();
        if (!row(0, folder, folder, true, 0) || f == tree.end()) continue;
        std::vector<std::pair<std::string, std::vector<Item>>> cats(f->second.begin(), f->second.end());
        std::ranges::stable_partition(cats, [](const auto& c) { return c.first != "Legacy"; });  // the old ones last
        for (const auto& [cat, list] : cats) {
            if (cat.empty()) {
                for (const auto& it : list) effect(14, it);
                continue;
            }
            if (!row(14, std::string(folder) + "/" + cat, cat, true, list.size())) continue;
            for (const auto& it : list) effect(28, it);
        }
    }
    for (const auto& [bin, types] : bins.asObject()) {
        const auto f = tree.find("bin:" + bin);
        if (searching && f == tree.end()) continue;
        if (bin == m_fxBin) m_c->fillRect({b.x, y - 2, b.w, 22}, T(C::control));
        const std::size_t at = m_nextHits.size();
        const bool open = row(0, "bin:" + bin, bin, true, 0);
        for (std::size_t i = at; i < m_nextHits.size(); ++i)
            if (m_nextHits[i].id == "fx:row:bin:" + bin) m_nextHits[i].down = [this, bin, down = m_nextHits[i].down](const Mouse& m) { m_fxBin = bin, down(m); };
        if (open && f != tree.end())
            for (const auto& it : f->second.at("")) effect(14, it);
    }
    m_c->popClip();
    clipHits(firstRow, {b.x, b.y + 41, b.w, b.h - 41 - 28});
    const float content = y + m_fxScroll - (b.y + 49) + 28;
    hit({b.x, b.y + 41, b.w, b.h - 41}, "fx:scroll").wheel = [this, content, b](float notches, unsigned) {
        m_fxScroll = std::clamp(m_fxScroll - notches * 44, 0.f, std::max(0.f, content - (b.h - 49)));
    };
}

// What is for the sound goes on sound tracks only, and what is for the picture on picture tracks only. A preset says for
// itself what it holds.
bool Editor::takesEffect(const std::string& type, const ClipView& c) const {
    if (c.track >= m_tracks.size() || m_tracks[c.track].locked) return false;
    if (type.starts_with("preset:")) return true;
    return m_tracks[c.track].video != (type.starts_with("afx.") || type.starts_with("atrans."));
}

// A file or a sequence in the hand: its picture and its name go with the pointer, a little see-through, and how many
// there are when it is more than one.
void Editor::paintCarriedMedia(float w, float h, bool lands) {
    std::string name;
    const MediaView* m = m_carried == Carried::Media && m_selectedMedia >= 0 && m_selectedMedia < int(m_media.size()) ? &m_media[std::size_t(m_selectedMedia)] : nullptr;
    if (m) name = m->name;
    if (m_carried == Carried::Sequence)
        for (const auto& s : m_sequences)
            if (s.id == m_pickedSequence) name = s.name;
    constexpr float kWide = float(kCarriedWide), kHigh = 72;
    const Rect at{std::clamp(m_mouse.x - m_heldX * kWide, 6.f, std::max(6.f, w - kWide - 6)), std::clamp(m_mouse.y - m_heldY * kHigh, 6.f, std::max(6.f, h - kHigh - 26)), kWide, kHigh};
    m_c->fillRoundRect({at.x - 2, at.y, at.w + 4, at.h + 24}, 5, rgba(0x00000055));
    m_c->fillRoundRect({at.x - 2, at.y - 2, at.w + 4, at.h + 24}, 5, T(C::controlRaised));
    m_c->fillRect(at, C::black);
    if (lands) m_c->strokeRoundRect({at.x - 2, at.y - 2, at.w + 4, at.h + 24}, 5, 1.5f, T(C::accent));
    if (m && m->hasVideo) {
        std::lock_guard lock(m_thumbMutex);
        const Thumb& t = m_thumbs[m->path];
        if (!t.px.empty()) m_c->drawImage(t.px.data(), t.w, t.h, t.w * 4, at, "carried:" + m->path, std::uint64_t(t.w) * 4099u + std::uint64_t(t.h) + t.px.size());
    } else {
        icon(m ? "wave-audio" : "sequence", {at.x + kWide / 2 - 12, at.y + kHigh / 2 - 12, 24, 24}, C::textMuted);
    }
    ownText(name, {at.x + 4, at.bottom() + 3, kWide - 8, 14}, 11, C::textStrong);
    if (const auto n = pickedMedia().size(); m && n > 1) {
        const std::string many = std::to_string(n);
        const float tw = std::max(18.f, measure(many, 11, 600) + 10);
        m_c->fillRoundRect({at.right() - tw + 4, at.y - 8, tw, 18}, 9, T(C::accent));
        text(many, {at.right() - tw + 4, at.y - 6, tw, 14}, 11, C::onAccent, 600, 1);
    }
}

// While something is carried the pointer is a closed hand, and says where it cannot be let go.
bool Editor::holdPointer() {
    if (!m_drag || m_carried == Carried::None || m_carried == Carried::Panel) return false;
    return m_host.setEditPointer(m_carriedLands ? pointer::Edit::Hold : pointer::Edit::HoldNo);
}

// An item in the hand (effect, media, sequence, or Source monitor range) is seen beside the pointer, highlighting when over a valid drop target.
void Editor::paintCarriedEffect(float w, float h) {
    if (!m_drag || m_carried == Carried::None || m_carried == Carried::Panel || m_carriedName.empty()) return m_flow.forget("carried:in");
    bool lands = false;
    const bool inTlDrop = here("timeline") && m_mouse.x >= m_tlArea.x && m_mouse.x < m_tlArea.right() &&
                          m_mouse.y >= m_tlArea.y - 18.f && m_mouse.y < m_tlArea.bottom();
    if (m_carried == Carried::Effect) {
        if (m_carriedType.rfind("transition.", 0) == 0 || m_carriedType.rfind("atrans.", 0) == 0) {  // the place it would take on the cut
            if (here("timeline") && inside(m_tlArea, m_mouse.x, m_mouse.y))
                if (const auto to = transitionLanding(m_carriedType, m_mouse)) {
                    TransitionView t;
                    t.track = to->track, t.from = to->from, t.to = to->from + to->length;
                    paintEndBox(transitionBox(t), t.out, m_carriedName, true, true);
                    lands = true;
                }
        } else if (here("timeline") && inside(m_tlArea, m_mouse.x, m_mouse.y)) {
            const double at = xToTime(m_mouse.x);
            for (const auto& c : m_clips) {
                const TrackView& t = m_tracks[c.track];
                const float ty = m_tlArea.y + t.y;
                if (m_mouse.y < ty || m_mouse.y >= ty + t.h || at < c.start || at >= c.start + c.duration || !takesEffect(m_carriedType, c)) continue;
                const float x0 = std::max(m_tlArea.x, float(timeToX(c.start))), x1 = std::min(m_tlArea.right(), float(timeToX(c.start + c.duration)));
                const Rect r{x0, std::max(m_tlArea.y, ty + 1), std::max(2.f, x1 - x0), t.h - 2};
                const Color a = T(C::accent);
                m_c->fillRoundRect(r, 2, Color{(a.rgba & 0xFFFFFF00u) | 0x40u});
                m_c->strokeRoundRect(r, 2, 2, a);
                lands = true;
            }
        }
    } else if (m_carried == Carried::Media) {
        lands = (m_seq ? inTlDrop : (here("timeline") && inside(m_tlDropArea, m_mouse.x, m_mouse.y))) ||
                (here("source") && inside(m_srcDropArea, m_mouse.x, m_mouse.y));
        if (!lands && here("project")) {
            const float px = m_rtl ? m_w - m_mouse.x : m_mouse.x;
            for (const auto& place : m_binPlaces)
                if (inside(place.second, px, m_mouse.y)) { lands = true; break; }
        }
    } else if (m_carried == Carried::Sequence) {
        lands = m_seq && inTlDrop;
    } else if (m_carried == Carried::SourceBoth || m_carried == Carried::SourceVideo || m_carried == Carried::SourceAudio) {
        lands = m_seq ? inTlDrop : (here("timeline") && inside(m_tlDropArea, m_mouse.x, m_mouse.y));
    }
    if (std::exchange(m_carriedLands, lands) != lands) holdPointer();
    if (m_carried == Carried::Effect) return;  // the closed hand and the clip that lights up say it all
    // Over the timeline the clip itself is seen where it would lie, so the hand holds nothing more: two pictures of one
    // thing under the pointer only hide the place.
    const float seen = m_flow.to("carried", lands && here("timeline") ? 0.f : 0.92f, 120);
    if (seen <= 0.01f) return;
    m_c->pushMoved({.about = {m_mouse.x, m_mouse.y, 1, 1}, .scale = m_flow.in("carried:in", 0.8f, 1, 160), .opacity = seen});
    struct Held {
        Canvas* c;
        ~Held() { c->popMoved(); }
    } held{m_c};
    if (m_carried == Carried::Media || m_carried == Carried::Sequence) return paintCarriedMedia(w, h, lands);
    const float wide = std::min(w - 16, measure(m_carriedName, 12, 600) + 40);
    const Rect tag{std::clamp(m_mouse.x + 14, 6.f, std::max(6.f, w - wide - 6)), std::clamp(m_mouse.y + 16, 6.f, std::max(6.f, h - 32)), wide, 26};
    m_c->fillRoundRect({tag.x, tag.y + 2, tag.w, tag.h}, 5, rgba(0x00000066));
    m_c->fillRoundRect(tag, 5, T(lands ? C::accent : C::controlRaised));
    icon(m_carriedIcon.empty() ? "film" : m_carriedIcon, {tag.x + 9, tag.y + 6, 14, 14}, lands ? C::onAccent : C::accent);
    ownText(m_carriedName, {tag.x + 29, tag.y + 6, wide - 34, 14}, 12, lands ? C::onAccent : C::textStrong, 600);
}

// While Effect Controls shows the file of the clip, an effect of the picture goes on the file.
bool Editor::putOnFile(const std::string& type, const std::string& kind) {
    if (!onFile() || !m_project || kind == "audio" || kind == "transition" || type.starts_with("preset:")) return false;
    const qd_id fx = qd_effect_add(m_project, m_seq, std::strtoull(m_clipInfo.at("id").asString().c_str(), nullptr, 10), type.c_str());
    if (fx) m_effectChosen = "fx" + std::to_string(fx);
    else m_host.ask("Effects", std::string("The effect was not applied:\n") + qd_last_error(), 1);
    edited();
    return true;
}

void Editor::applyEffect(const std::string& type, const std::string& kind, qd_id clip, qd_id track) {
    if (!m_project || !clip) return;
    int ok = 0;
    if (type.starts_with("preset:")) {
        std::vector<qd_id> to{clip};
        if (m_selected.count(clip)) to.assign(m_selected.begin(), m_selected.end());
        (void)applyEffectPreset(type.substr(7), to);
        return;
    }
    if (kind == "audio") {
        const qd_id fx = qd_audio_effect_add(m_project, m_seq, track, clip, type.c_str());
        if ((ok = fx != 0)) m_effectChosen = "afx" + std::to_string(fx);
    }
    else if (kind == "transition") ok = putTransition(clip, type);
    else {
        const qd_id fx = qd_effect_add(m_project, m_seq, clip, type.c_str());
        if ((ok = fx != 0)) m_effectChosen = "fx" + std::to_string(fx);  // the one to be set next; its places are on the picture
        if (ok && type == "fx.distort.warp_stabilizer" && std::ranges::any_of(m_clips, [&](const ClipView& c) { return c.id == clip && c.kind == "media"; })) m_host.post([this, clip, fx] { analyzeShake(clip, fx); });  // it begins by itself
    }
    if (!ok) m_host.ask("Effects", std::string("The effect was not applied:\n") + qd_last_error(), 1);
    m_selected = {clip};
    edited();
}

}  // namespace fd
