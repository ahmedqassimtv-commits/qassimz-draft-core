// FilmDraft Pro 2027 - the Search panel: words looked for in the whole project, in what its titles and captions say, its
// markers, the clips of every sequence and its files with what is known about them. What is found is one press away.
#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
struct Kind { const char* kind; const char* title; const char* icon; };
constexpr std::array<Kind, 4> kGroups{{{"text", "Text", "text"}, {"marker", "Markers", "marker"}, {"clip", "Clips", "film"}, {"file", "Files and Metadata", "folder"}}};
qd_id idOf(const Json& j) { return std::strtoull(j.asString().c_str(), nullptr, 10); }
}  // namespace

void Editor::goToFound(const Json& one) {
    if (const qd_id item = idOf(one.at("item"))) {
        for (std::size_t i = 0; i < m_media.size(); ++i)
            if (m_media[i].id == item) return openInSource(int(i));
        return;
    }
    openSequence(idOf(one.at("sequence")));
    if (const qd_id clip = idOf(one.at("clip")); clip && std::ranges::any_of(m_clips, [clip](const ClipView& c) { return c.id == clip; })) {
        m_selected = {clip};
        refresh();
    }
    seek(one.at("time").asNumber());
}

void Editor::paintSearch(const Rect& b) {
    if (!m_project) {
        text("No project is open", {b.x, b.y + 40, b.w, 14}, 12, C::textOff, 400, 1);
        return;
    }
    const float x = b.x + 12, w = b.w - 24;
    const std::vector<std::string> scopes{"Everything", "Text", "Markers", "Clips", "Files and Metadata"};
    constexpr float kScope = 118;
    choiceField("find:scope", {x, b.y + 8, kScope, 24}, scopes, m_findScope, [this](int i) {
        m_findScope = i;
        m_findScroll = 0;
    });
    searchField("find:words", {x + kScope + 6, b.y + 8, std::max(40.f, w - kScope - 6), 24}, m_findWords, "Search the project");
    // From where: the project's own files, or what stands in a sequence.
    float px = x;
    for (int i = 0; i < 3; ++i) {
        const char* const name = i == 0 ? "All" : i == 1 ? "Source" : "Sequence";
        const std::string id = std::string("find:place:") + name;
        const Rect r{px, b.y + 40, measure(shownText(name), 12) + 22, 22};
        const bool on = m_findPlace == i;
        m_c->fillRoundRect(r, 11, T(on ? Ink(C::accentSoft) : lit(id, C::controlRaised, C::control)));
        text(name, {r.x, r.y + 4, r.w, 14}, 12, on ? C::accent : C::text, on ? 600 : 400, 1);
        hit(r, id, Cursor::Hand).down = [this, i](const Mouse&) { m_findPlace = i, m_findScroll = 0; };
        px += r.w + 6;
    }
    const float top = b.y + 71;
    m_c->fillRect({b.x, top - 1, b.w, 1}, T(C::barBorder));
    if (m_findStale || m_findDone != m_findWords) {
        m_findStale = false;
        if (m_findDone != m_findWords) m_findScroll = 0;  // other words: from the top
        m_findDone = m_findWords;
        auto j = Json::parse(qd_project_search_json(m_project, m_findWords.c_str()));
        m_foundAll = j && j.value().isArray() ? j.value() : Json::array();
    }
    if (m_findWords.empty()) {
        text("What titles and captions say, markers, clips and files", {x, top + 22, w, 16}, 12, C::textMuted, 400, 1);
        return;
    }
    const float room = b.bottom() - top;
    m_c->pushClip({b.x, top, b.w, room});
    hit({b.x, top, b.w, room}, "find:list").wheel = [this](float notches, unsigned) { m_findScroll -= notches * 48; };
    m_findScroll = std::clamp(m_findScroll, 0.f, std::max(0.f, m_findLength - room));  // before it is drawn, or it is seen past its end
    float y = top + 6 - m_findScroll;
    int shown = 0;
    for (std::size_t g = 0; g < kGroups.size(); ++g) {
        const Kind& group = kGroups[g];
        if (m_findScope && std::size_t(m_findScope) != g + 1) continue;
        std::vector<const Json*> rows;
        for (const Json& one : m_foundAll.asArray()) {
            const bool file = one.at("kind").asString() == "file";
            if (one.at("kind").asString() == group.kind && (m_findPlace == 0 || (m_findPlace == 1) == file)) rows.push_back(&one);
        }
        if (rows.empty()) continue;
        shown += int(rows.size());
        const bool open = !m_findClosed.contains(group.kind);
        const std::string gid = std::string("find:group:") + group.kind;
        if (y > top - 28 && y < b.bottom()) {
            chevron(gid, open, {x, y + 8, 10, 10}, C::textMuted);
            text(group.title, {x + 18, y + 5, w - 70, 15}, 12.5f, C::textStrong, 600);
            text(std::to_string(rows.size()), {b.right() - 60, y + 6, 48, 14}, 11.5f, C::textMuted, 400, 2);
            hit({b.x, std::max(top, y), b.w, 26}, gid, Cursor::Hand).down = [this, kind = std::string(group.kind)](const Mouse&) {
                if (!m_findClosed.erase(kind)) m_findClosed.insert(kind);
            };
        }
        y += 28;
        if (!open) continue;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const Json& one = *rows[i];
            constexpr float kRow = 40;
            if (y > top - kRow && y < b.bottom()) {
                const std::string id = gid + ":" + std::to_string(i);
                const Rect r{b.x + 6, y, b.w - 12, kRow - 2};
                hoverGround(id, r, 4, C::hoverFill);
                icon(group.icon, {r.x + 10, r.y + 11, 15, 15}, C::textMuted);
                std::string name = one.at("name").asString();
                std::ranges::replace(name, '\n', ' ');
                const bool placed = one.at("kind").asString() != "file";
                const float time = placed ? 84.f : 0.f;
                ownText(name, {r.x + 36, r.y + 5, r.w - 46 - time, 15}, 12, C::textStrong);
                const std::string where = one.at("where").asString(), sequence = one.at("sequenceName").asString();
                ownText(where.empty() ? sequence : sequence.empty() ? where : sequence + "  -  " + where, {r.x + 36, r.y + 21, r.w - 46, 13}, 11, C::textMuted);
                if (placed) text(shownTime(one.at("time").asNumber()), {r.right() - 90, r.y + 6, 82, 13}, 11, C::textMuted, 400, 2, true);
                hit({r.x, std::max(top, r.y), r.w, r.h}, id, Cursor::Hand).down = [this, one](const Mouse&) { goToFound(one); };
            }
            y += kRow;
        }
        y += 6;
    }
    m_c->popClip();
    if (const float was = std::exchange(m_findLength, y + m_findScroll - top); was != m_findLength) m_host.invalidate();  // it got shorter or longer: drawn again within it
    if (!shown) text("Nothing has these words", {x, top + 22, w, 16}, 12, C::textMuted, 400, 1);
}

}  // namespace fd
