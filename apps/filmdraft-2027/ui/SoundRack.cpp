// FilmDraft Pro 2027 - the Audio Clip Effect Editor and the Audio Track Effect Editor: the effects of one sound or of one
// track in a rack of sixteen places, in the order they are heard, each turned on and off, moved, opened and changed.
#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
MenuItem rowNamed(std::string label, std::string command, bool on = false, bool can = true) {
    MenuItem it;
    it.label = std::move(label);
    it.command = std::move(command);
    it.checked = on;
    it.enabled = can;
    return it;
}
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : j.asU64(0); }
}  // namespace

// Of every kind of sound effect there is, by its group.
std::vector<MenuItem> Editor::soundEffectRows() {
    std::map<std::string, MenuItem> groups;
    for (const Json& e : soundEffects().asArray()) {
        const std::string type = e.at("type").asString(), group = e.at("category").asString();
        if (type.starts_with("atrans.") || group.find("Transition") != std::string::npos) continue;
        MenuItem& g = groups[group];
        g.label = group;
        g.submenu = true;
        g.items.push_back(rowNamed(e.at("name").asString(), type));
    }
    std::vector<MenuItem> out;
    for (auto& [name, g] : groups) out.push_back(std::move(g));
    return out;
}

void Editor::paintSoundRack(const Rect& b, bool ofTrack) {
    constexpr int kPlaces = 16;
    constexpr float kRow = 28;
    qd_id owner = 0;
    std::string title;
    Json effects = Json::array();
    float top = b.y + 10;
    if (ofTrack) {
        const auto all = Json::parse(qd_mixer_json(m_project, m_seq, m_position));
        if (all && all.value().isArray()) {
            const auto& strips = all.value().asArray();
            if (!strips.empty() && std::ranges::none_of(strips, [&](const Json& s) { return idOf(s.at("id")) == m_rackTrack; })) m_rackTrack = idOf(strips.front().at("id"));
            for (const Json& s : strips)
                if (idOf(s.at("id")) == m_rackTrack) owner = m_rackTrack, title = s.at("name").asString(), effects = s.at("effects");
            if (owner) {
                const Rect r{b.x + 12, top, std::min(220.f, b.w - 24), 24};
                m_c->fillRoundRect(r, 4, T(lit("rack:which", C::controlRaised, C::control)));
                ownText(title, {r.x + 9, r.y + 5, r.w - 28, 14}, 12, C::text);
                icon("chevron-down", {r.right() - 17, r.y + 8, 9, 9}, C::textMuted);
                hit(r, "rack:which", Cursor::Hand).down = [this, r, strips](const Mouse&) {
                    std::vector<MenuItem> items;
                    for (const Json& s : strips) items.push_back(rowNamed(s.at("name").asString(), std::to_string(idOf(s.at("id"))), idOf(s.at("id")) == m_rackTrack));
                    if (const std::string pick = menu(items, r.x, r.bottom() + 2); !pick.empty()) m_rackTrack = std::strtoull(pick.c_str(), nullptr, 10);
                };
            }
        }
    } else if (m_clipInfo.isObject()) {
        const qd_id clip = idOf(m_clipInfo.at("id"));
        for (const ClipView& c : m_clips)
            if (c.id == clip && c.track < m_tracks.size() && !m_tracks[c.track].video) owner = clip, title = c.name, effects = m_clipInfo.at("audioEffects");
        if (owner) ownText(title, {b.x + 14, top + 4, b.w - 28, 16}, 12.5f, C::textStrong, 600);
    }
    if (!owner) {
        text(!m_project ? "" : ofTrack ? "Open a sequence to see its tracks" : "Select a sound in the Timeline to see its effects", {b.x + 10, b.y + b.h / 2 - 8, b.w - 20, 16}, 12, C::textOff, 400, 1);
        return;
    }
    top += 34;
    const Rect list{b.x, top, b.w, b.bottom() - top};
    m_rackScroll = std::clamp(m_rackScroll, 0.f, std::max(0.f, kPlaces * kRow + 10 - list.h));
    const std::size_t first = m_nextHits.size();
    hit(list, "rack:list");
    m_c->pushClip(list);
    const int have = effects.isArray() ? int(effects.size()) : 0;
    for (int i = 0; i < kPlaces; ++i) {
        const Rect line{b.x + 12, top + float(i) * kRow - m_rackScroll, b.w - 24, kRow - 2};
        if (line.bottom() < list.y || line.y > list.bottom()) continue;
        const std::string id = "rack:" + std::to_string(i);
        const Json e = i < have ? effects.asArray()[std::size_t(i)] : Json();
        const bool full = e.isObject(), on = full && e.at("enabled").asBool(true);
        const qd_id fx = full ? idOf(e.at("id")) : 0;
        m_c->fillRoundRect(line, 3, T(C::field));
        if (hot(id)) m_c->strokeRoundRect(line, 3, 1, T(C::fieldRing));
        text(std::to_string(i + 1), {line.x + 8, line.y + 6, 18, 14}, 11, C::textFaint, 400, 2, true);
        if (full) ownText(shownText(e.at("name").asString()), {line.x + 62, line.y + 6, line.w - 92, 14}, 12, on ? C::text : C::textOff);
        icon("chevron-right", {line.right() - 18, line.y + 9, 9, 9}, C::textFaint);
        const auto open = [this, owner, ofTrack, i, have, full, fx, on](const Mouse& m) {
            std::vector<MenuItem> items;
            MenuItem rule;
            rule.separator = true;
            if (full)
                items = {rowNamed("Edit…", "edit"), rowNamed("Bypass", "bypass", !on), rule, rowNamed("Move Up", "up", false, i > 0), rowNamed("Move Down", "down", false, i + 1 < have),
                         rowNamed("Reset", "reset"), rowNamed("Remove Effect", "gone"), rowNamed("Remove All Effects", "all"), rule};
            for (MenuItem& g : soundEffectRows()) items.push_back(std::move(g));
            const std::string pick = menu(items, m.x, m.y);
            if (pick.empty()) return;
            if (pick == "edit") return openSoundWindow(owner, fx);
            const Step one(*this);
            const auto edit = [&](qd_id which, const char* what, int value) { return qd_clip_effect_edit(m_project, m_seq, owner, which, what, value); };
            if (pick == "bypass") edit(fx, "enable", on ? 0 : 1);
            else if (pick == "up" || pick == "down") edit(fx, "move", pick == "up" ? i - 1 : i + 1);
            else if (pick == "reset") edit(fx, "reset", 0);
            else if (pick == "gone") edit(fx, "remove", 0);
            else if (pick == "all") {
                Json now = m_clipInfo.at("audioEffects");
                if (ofTrack)
                    if (const auto all = Json::parse(qd_mixer_json(m_project, m_seq, m_position)); all)
                        for (const Json& s : all.value().asArray())
                            if (idOf(s.at("id")) == owner) now = s.at("effects");
                for (const Json& x : now.asArray()) edit(idOf(x.at("id")), "remove", 0);
            } else if (const qd_id made = qd_audio_effect_add(m_project, m_seq, ofTrack ? owner : trackOfClip(owner), ofTrack ? 0 : owner, pick.c_str()); !made) {
                m_host.ask("Effects", qd_last_error(), 1);
            } else if (full) {  // another one in its place
                edit(fx, "remove", 0);
                edit(made, "move", i);
            }
            edited();
        };
        auto& h = hit(line, id, Cursor::Hand);
        h.down = [open, full](const Mouse& m) { if (!full) open(m); };
        h.right = open;
        if (full) {
            h.dbl = [this, owner, fx](const Mouse&) { openSoundWindow(owner, fx); };
            icon("power", {line.x + 36, line.y + 6, 14, 14}, on ? C::accent : C::textOff);
            hit({line.x + 32, line.y + 2, 24, 22}, id + ":on", Cursor::Hand).down = [this, owner, fx, on](const Mouse&) {
                qd_clip_effect_edit(m_project, m_seq, owner, fx, "enable", on ? 0 : 1);
                edited();
            };
            hit({line.right() - 26, line.y, 26, line.h}, id + ":menu", Cursor::Hand).down = open;
        }
    }
    m_c->popClip();
    clipHits(first, list);
    for (std::size_t i = first; i < m_nextHits.size(); ++i)
        if (!m_nextHits[i].wheel) m_nextHits[i].wheel = [this](float n, unsigned) { m_rackScroll -= n * 56; };
}

}  // namespace fd
