// FilmDraft Pro 2027 - Link Media (board Relink): the project's offline media, each with its last known path and
// status. Locate… asks for the file of the highlighted row and relinks it in every sequence (qd_media_relink);
// with "Relink others automatically" the other offline files are then looked for in that folder, matched by
// file name (and extension, when ticked). Offline skips the row, Offline All keeps the rest offline.
// It opens by itself when a project opens with media missing, and from File > Link Media….
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

namespace {
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
}  // namespace

void Editor::openLinkMedia() {
    m_link = LinkState{};
    for (const auto& m : m_media)
        if (!m.online) m_link.rows.push_back({m.name, m.path, false});
    if (m_link.rows.empty()) return;
    Dialog d;
    d.kind = "link-media";
    d.w = 680;
    d.h = 387;
    d.flag["name"] = true;
    d.flag["ext"] = true;
    d.flag["start"] = false;
    d.flag["tape"] = false;
    d.flag["auto"] = true;
    d.flag["align"] = false;
    m_dialog = d;
    m_host.invalidate();
}

// The file in `dir` that matches the missing `path` by the ticked rules, or "".
std::string Editor::linkMatch(const std::filesystem::path& dir, const std::string& path) const {
    const std::filesystem::path want(path);
    const bool byName = m_dialog->flag.at("name"), byExt = m_dialog->flag.at("ext");
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const auto& p = e.path();
        if (byName && lower(p.stem().string()) != lower(want.stem().string())) continue;
        if (byExt && lower(p.extension().string()) != lower(want.extension().string())) continue;
        if (!byName && !byExt) continue;
        return p.string();
    }
    return {};
}

bool Editor::relinkRow(std::size_t row, const std::string& file) {
    if (row >= m_link.rows.size() || file.empty()) return false;
    if (qd_media_relink(m_project, m_link.rows[row].path.c_str(), file.c_str()) < 0) return false;
    m_link.rows[row].found = true;
    m_link.rows[row].now = file;
    m_dirty = true;
    return true;
}

void Editor::locateLinkRow() {
    if (m_link.current >= m_link.rows.size()) return;
    const auto& row = m_link.rows[m_link.current];
    const auto files = m_host.openFiles("Where is \"" + row.name + "\"?", {{"All files", "*.*"}}, false);
    if (files.empty()) return;
    if (!relinkRow(m_link.current, files.front())) {
        m_host.ask("Link Media", qd_last_error(), 1);
        return;
    }
    if (m_dialog->flag.at("auto")) {  // the others, from the same folder
        const auto dir = std::filesystem::path(files.front()).parent_path();
        for (std::size_t i = 0; i < m_link.rows.size(); ++i)
            if (!m_link.rows[i].found) relinkRow(i, linkMatch(dir, m_link.rows[i].path));
    }
    nextLinkRow();
}

void Editor::nextLinkRow() {
    std::size_t i = m_link.current + 1;
    while (i < m_link.rows.size() && m_link.rows[i].found) ++i;
    m_link.current = i;
    if (i >= m_link.rows.size()) finishLinkMedia();
    else m_host.invalidate();
}

void Editor::finishLinkMedia() {
    m_dialog.reset();
    const bool any = std::any_of(m_link.rows.begin(), m_link.rows.end(), [](const LinkRow& r) { return r.found; });
    m_link = LinkState{};
    if (any) {
        refresh();
        startPlayback();
    }
    m_host.invalidate();
}

void Editor::paintLinkMedia(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "Link Media");
    const std::size_t offline = std::size_t(std::count_if(m_link.rows.begin(), m_link.rows.end(), [](const LinkRow& r) { return !r.found; }));
    text(std::to_string(offline) + (offline == 1 ? " media file is offline." : " media files are offline.") +
             " Find them to relink, or keep working with them offline.",
         {card.x + 16, card.y + 56, card.w - 32, 16}, 12.5f, C::text);
    // the list: #161616, a 27 px header, 28 px rows, the current row amber at 12 %
    const Rect list{card.x + 16, card.y + 88, card.w - 32, 111};
    m_c->fillRoundRect(list, 4, rgb(0x161616));
    m_c->strokeRoundRect(list, 4, 1, T(C::fieldRing));
    text("Clip name", {list.x + 44, list.y + 6, 180, 13}, 11, C::textFaint);
    text("Last known path", {list.x + 234, list.y + 6, 300, 13}, 11, C::textFaint);
    text("Status", {list.x + 566, list.y + 6, 70, 13}, 11, C::textFaint);
    m_c->pushClip({list.x, list.y + 26, list.w, list.h - 27});
    const float rowsTop = list.y + 26 - float(m_link.scroll) * 28;
    for (std::size_t i = 0; i < m_link.rows.size(); ++i) {
        const auto& r = m_link.rows[i];
        const Rect row{list.x, rowsTop + float(i) * 28, list.w, 28};
        if (i == m_link.current) m_c->fillRect(row, rgba(0xF0A34A1F));
        bool audioOnly = false;
        for (const auto& m : m_media)
            if (m.path == r.path) audioOnly = !m.hasVideo;
        icon(audioOnly ? "wave-audio" : "film", {row.x + 12, row.y + 8, 13, 13}, C::textMuted);
        ownText(r.name, {row.x + 44, row.y + 8, 184, 14}, 12, C::textStrong);
        text(r.found ? r.now : r.path, {row.x + 234, row.y + 9, 324, 13}, 10.5f, C::textFaint);
        text(r.found ? "Found" : "Offline", {row.x + 566, row.y + 8, 70, 13}, 11, r.found ? rgb(0x099D59) : rgb(0xE5484D));
        auto& h = hit(row, "lm:row" + std::to_string(i));
        h.down = [this, i](const Mouse&) { m_link.current = i; m_host.invalidate(); };
        h.dbl = [this, i](const Mouse&) { m_link.current = i; locateLinkRow(); };
    }
    m_c->popClip();
    auto& wheel = hit({list.x, list.y + 26, list.w, list.h - 27}, "lm:list");
    wheel.wheel = [this](float notches, unsigned) {
        const int most = std::max(0, int(m_link.rows.size()) - 3);
        m_link.scroll = std::clamp(m_link.scroll + (notches < 0 ? 1 : -1), 0, most);
        m_host.invalidate();
    };
    text("MATCH BY", {card.x + 16, card.y + 220, 100, 13}, 11, C::textFaint, 600);
    checkBox("lm:name", card.x + 16, card.y + 246, d.flag["name"], "File name");
    checkBox("lm:ext", card.x + 108, card.y + 246, d.flag["ext"], "Extension");
    checkBox("lm:start", card.x + 202, card.y + 246, d.flag["start"], "Media start", false);  // the engine keeps no media start or
    checkBox("lm:tape", card.x + 305, card.y + 246, d.flag["tape"], "Tape name", false);     // tape name to match by
    checkBox("lm:auto", card.x + 16, card.y + 276, d.flag["auto"], "Relink others automatically");
    checkBox("lm:align", card.x + 16, card.y + 306, d.flag["align"], "Align timecode", false);
    const float by = card.bottom() - 35;
    dialogButton("lm:offall", {card.x + 16, by, 71, 24}, "Offline All", false, [this] { finishLinkMedia(); });
    dialogButton("lm:off", {card.x + 95, by, 55, 24}, "Offline", false, [this] { nextLinkRow(); });
    dialogButton("lm:cancel", {card.right() - 151, by, 59, 24}, "Cancel", false, [this] { finishLinkMedia(); });
    d.primary = [this] { locateLinkRow(); };
    dialogButton("lm:locate", {card.right() - 84, by, 68, 24}, "Locate…", true, [this] { locateLinkRow(); });
}

}  // namespace fd
