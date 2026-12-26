// Media Browser (board MediaBrowser): the drives and favourites of this computer, and the folder that is open - where it is, the
// way back, what kind of files, a search, as pictures or as a list. Two presses show a file in the Source monitor; it comes into
// the project when it is imported or laid on a timeline.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
namespace fs = std::filesystem;

namespace {
fs::path u8p(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
std::string u8s(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
enum Kind { None, Video, Sound, Picture };
Kind kindOf(const fs::path& p) {
    static const std::map<std::string, Kind, std::less<>> kinds{
        {".mp4", Video}, {".mov", Video}, {".mkv", Video}, {".avi", Video}, {".mxf", Video}, {".webm", Video}, {".m4v", Video}, {".mts", Video},
        {".wav", Sound}, {".mp3", Sound}, {".aac", Sound}, {".m4a", Sound}, {".flac", Sound}, {".aif", Sound}, {".aiff", Sound},
        {".png", Picture}, {".jpg", Picture}, {".jpeg", Picture}, {".tif", Picture}, {".tiff", Picture}, {".psd", Picture}, {".exr", Picture}, {".webp", Picture}};
    const auto it = kinds.find(lower(u8s(p.extension())));
    return it == kinds.end() ? None : it->second;
}
std::string lengthOf(double seconds) {
    char s[32];
    const int all = int(std::lround(seconds));
    if (all >= 3600) std::snprintf(s, sizeof s, "%d:%02d:%02d", all / 3600, all / 60 % 60, all % 60);
    else std::snprintf(s, sizeof s, "%d:%02d", all / 60, all % 60);
    return s;
}
}  // namespace

void Editor::browseTo(const std::string& dir) {
    if (dir.empty() || dir == m_browseDir) return;
    if (!m_browseDir.empty()) m_browseBack.push_back(m_browseDir);
    m_browseAhead.clear();
    m_browseDir = dir, m_browseScroll = 0;
    m_browsePicked.clear();
    m_host.invalidate();
}

// What the folder holds: read again when another one is opened, and now and then while it stays open, never for every paint.
const Editor::BrowseList& Editor::browseList() {
    const auto now = std::chrono::steady_clock::now();
    if (m_browseList.dir == m_browseDir && now - m_browseList.read < std::chrono::seconds(3)) return m_browseList;
    BrowseList out;
    out.dir = m_browseDir, out.read = now;
    std::error_code ec;
    for (fs::directory_iterator it(u8p(m_browseDir), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = u8s(it->path().filename());
        if (name.empty() || name[0] == '.' || name[0] == '$') continue;
        std::error_code e2;
        if (it->is_directory(e2)) out.dirs.push_back(u8s(it->path()));
        else if (const Kind k = kindOf(it->path())) out.files.push_back({u8s(it->path()), k});
        if (out.dirs.size() + out.files.size() > 5000) break;
    }
    const auto before = [](const std::string& a, const std::string& b) { return lower(a) < lower(b); };
    std::ranges::sort(out.dirs, before);
    std::ranges::sort(out.files, before, &std::pair<std::string, int>::first);
    m_browseList = std::move(out);
    return m_browseList;
}

// Shown in the Source monitor without being a part of the project. The checker sees it first, as with everything that is read.
void Editor::browseOpen(const std::string& path) {
    for (std::size_t i = 0; i < m_media.size(); ++i)
        if (m_media[i].path == path) return openInSource(int(i));
    if (!m_project && !newProject()) return;
    {
        const std::lock_guard lock(m_sandboxLock);
        m_onlyLookAt.insert(path);
    }
    checkThenImport({path});
}

void Editor::paintMediaBrowser(const Rect& b) {
    if (m_browseDir.empty()) {
        const fs::path home = u8p(m_host.settingsDir()).parent_path().parent_path().parent_path();
        std::error_code ec;
        m_browseDir = u8s(fs::is_directory(home / "Videos", ec) ? home / "Videos" : home);
    }
    const bool known = m_browsePrefs;  // how it was left
    if (!known) {
        m_browsePrefs = true;
        m_browseRows = prefBool("Media Browser", "List", false);
        m_browseZoom = float(std::clamp(std::atof(prefString("Media Browser", "Size", "1").c_str()), 0.5, 1.6));
    }
    const auto keep = [this] {
        m_prefs[prefKey("Media Browser", "List")] = m_browseRows ? "true" : "false";
        char s[16];
        std::snprintf(s, sizeof s, "%.2f", double(m_browseZoom));
        m_prefs[prefKey("Media Browser", "Size")] = s;
        savePrefs();
    };
    // ---- the side: drives, then favourites
    const float lw = std::min(200.f, b.w * 0.3f), kFoot = 34;
    m_c->fillRect({b.x + lw, b.y, 1, b.h}, T(C::fieldRing));
    m_c->pushClip({b.x, b.y, lw, b.h});
    float y = b.y + 12;
    const auto heading = [&](const char* name) {
        text(name, {b.x + 16, y, lw - 24, 14}, 12, C::text, 600);
        y += 24;
    };
    const auto place = [&](const std::string& id, const char* glyph, const Ink& ink, const std::string& name, const std::string& dir, bool on) -> Hit& {
        const Rect r{b.x + 8, y - 5, lw - 16, 24};
        if (on) m_c->fillRoundRect(r, 3, T(C::control));
        else hoverGround(id, r, 3, C::hoverFill);
        icon(glyph, {r.x + 10, y, 14, 14}, ink);
        ownText(name, {r.x + 32, y, r.w - 40, 14}, 12, on ? C::textStrong : C::text);
        auto& h = hit(r, id, Cursor::Hand);
        h.down = [this, dir](const Mouse&) { browseTo(dir); };
        y += 25;
        return h;
    };
    heading("Local Drives");
    std::vector<std::string> drives;
#ifdef _WIN32
    for (char d = 'A'; d <= 'Z'; ++d) {
        const std::string root = std::string(1, d) + ":\\";
        std::error_code ec;
        if (fs::exists(root, ec)) drives.push_back(root);
    }
#else
    drives.push_back("/");
#endif
    const auto favourites = browseFavourites();
    const bool ofFavourite = std::ranges::find(favourites, m_browseDir) != favourites.end();
    for (const auto& d : drives) place("mb:drive:" + d, "folder", C::textMuted, d, d, !ofFavourite && m_browseDir.starts_with(d));
    if (!favourites.empty()) y += 8, heading("Favorites");
    for (const auto& d : favourites) {
        const std::string leaf = u8s(u8p(d).filename());
        auto& h = place("mb:fav:" + d, "star-filled", C::accent, leaf.empty() ? d : leaf, d, m_browseDir == d);
        h.tip = d;
        h.right = [this, d](const Mouse& m) {
            MenuItem gone;
            gone.label = "Remove from Favorites", gone.command = "gone";
            if (menu({gone}, m.x, m.y) == "gone") turnFavourite(d);
        };
    }
    m_c->popClip();

    // ---- above: back, ahead, up, where this is; ingest, kinds, search
    const Rect top{b.x + lw + 1, b.y, b.w - lw - 1, 41};
    m_c->fillRect({top.x, top.bottom() - 1, top.w, 1}, T(C::barBorder));
    float x = top.x + 8;
    const auto step = [&](const char* id, const char* glyph, const char* tip, bool can, std::function<void()> act) {
        iconButton(id, glyph, {x, top.y + 9, 24, 24}, 14, can ? C::text : C::textOff, can ? std::move(act) : std::function<void()>([] {}));
        m_nextHits.back().tip = shownText(tip);
        x += 26;
    };
    step("mb:back", "chevron-left", "Back", !m_browseBack.empty(), [this] {
        m_browseAhead.push_back(m_browseDir);
        m_browseDir = m_browseBack.back(), m_browseBack.pop_back(), m_browseScroll = 0;
        m_browsePicked.clear();
    });
    step("mb:ahead", "chevron-right", "Forward", !m_browseAhead.empty(), [this] {
        m_browseBack.push_back(m_browseDir);
        m_browseDir = m_browseAhead.back(), m_browseAhead.pop_back(), m_browseScroll = 0;
        m_browsePicked.clear();
    });
    const fs::path above = u8p(m_browseDir).parent_path();
    step("mb:up", "folder-up", "Up", !above.empty() && above != u8p(m_browseDir), [this, to = u8s(above)] { browseTo(to); });
    float right = top.right() - 10;
    if (const float w = std::clamp(top.w * 0.24f, 90.f, 190.f); top.w > 330) {
        searchField("mb:search", {right - w, top.y + 9, w, 24}, m_browseSearch, "Search");
        right -= w + 8;
    }
    iconButton("mb:kinds", "filter", {right - 24, top.y + 9, 24, 24}, 14, m_browseKind ? C::accent : C::text, [this, at = Rect{right - 24, top.y + 9, 24, 24}] {
        std::vector<MenuItem> rows;
        int i = 0;
        for (const char* name : {"All Media", "Video", "Audio", "Images"}) {
            MenuItem it;
            it.label = name, it.command = std::to_string(i), it.checked = m_browseKind == i;
            rows.push_back(it), ++i;
        }
        if (const std::string c = menu(rows, at.x, at.bottom() + 4); !c.empty()) m_browseKind = std::atoi(c.c_str()), m_browseScroll = 0;
    }, m_browseKind != 0, C::controlRaised);
    m_nextHits.back().tip = shownText("File Types");
    right -= 32;
    if (top.w > 430) {
        const float w = measure(shownText("Ingest"), 12) + 22;
        iconButton("mb:ingest-set", "wrench", {right - 24, top.y + 9, 24, 24}, 14, C::text, [this] { command("more:project-settings"); });
        m_nextHits.back().tip = shownText("Ingest Settings");
        right -= 28 + w;
        bool on = ingestWay() != 0;
        checkBox("mb:ingest", right, top.y + 13, on, "Ingest", m_project != nullptr, [this](bool to) {
            const int last = std::clamp(std::atoi(prefString("Project", "Ingest Way", "1").c_str()), 1, 4);
            if (!to && ingestWay()) m_prefs[prefKey("Project", "Ingest Way")] = std::to_string(ingestWay());
            m_prefs[prefKey("Project", "Ingest")] = ingestWays()[std::size_t(to ? last : 0)];
            savePrefs();
        });
        right -= 10;
    }
    {  // the parts of the path; when there is no room for all of them, the last ones
        struct Part { std::string name, target; float w; };
        std::vector<Part> parts;
        fs::path acc;
        for (const auto& one : u8p(m_browseDir)) {
            acc /= one;
            const std::string name = u8s(one);
            if (name.empty() || name == "\\" || name == "/") continue;
            parts.push_back({name, u8s(acc), measure(name, 12)});
        }
        float px = x + 8, room = right - px;
        std::size_t from = parts.size();
        while (from > 0 && room - parts[from - 1].w - 20 > 0) room -= parts[--from].w + 20;
        for (std::size_t i = from; i < parts.size(); ++i) {
            const Part& p = parts[i];
            const std::string id = "mb:crumb:" + p.target;
            if (i > from) icon("chevron-right", {px - 14, top.y + 16, 10, 10}, C::textFaint);
            ownText(p.name, {px, top.y + 14, p.w + 2, 14}, 12, i + 1 == parts.size() ? Ink(C::textStrong) : Ink(lit(id, C::textStrong, C::textMuted)));
            hit({px - 3, top.y + 9, p.w + 6, 24}, id, Cursor::Hand).down = [this, target = p.target](const Mouse&) { browseTo(target); };
            px += p.w + 20;
        }
    }

    // ---- the folder
    const BrowseList& all = browseList();
    const std::string words = lower(m_browseSearch);
    const auto fits = [&](const std::string& path) { return words.empty() || lower(u8s(u8p(path).filename())).find(words) != std::string::npos; };
    struct Cell { std::string path; int kind; };
    std::vector<Cell> cells;
    for (const auto& d : all.dirs)
        if (fits(d)) cells.push_back({d, None});
    for (const auto& [path, kind] : all.files)
        if ((!m_browseKind || m_browseKind == kind) && fits(path)) cells.push_back({path, kind});
    const Rect area{top.x, top.bottom(), top.w, b.bottom() - top.bottom() - kFoot};
    const float tw = std::round(168 * m_browseZoom), th = std::round(tw * 9 / 16), stepX = tw + 14, stepY = th + 32, row = 26;
    const int cols = m_browseRows ? 1 : std::max(1, int((area.w - 12) / stepX));
    const float content = m_browseRows ? float(cells.size()) * row + 8 : float((int(cells.size()) + cols - 1) / cols) * stepY + 16;
    m_browseScroll = std::clamp(m_browseScroll, 0.f, std::max(0.f, content - area.h));
    hit(area, "mb:area").container = true;  // the panel's background, not a control
    m_nextHits.back().down = [this](const Mouse&) { m_browsePicked.clear(); m_focus = "media_browser"; };
    const auto wheel = [this, content, area](float n, unsigned) { m_browseScroll = std::clamp(m_browseScroll - n * 60, 0.f, std::max(0.f, content - area.h)); };
    m_nextHits.back().wheel = wheel;
    m_c->pushClip(area);
    for (std::size_t k = 0; k < cells.size(); ++k) {
        const Cell& c = cells[k];
        const Rect r = m_browseRows ? Rect{area.x + 6, area.y + 4 + float(k) * row - m_browseScroll, area.w - 12, row - 2}
                                    : Rect{area.x + 12 + float(int(k) % cols) * stepX, area.y + 12 + float(int(k) / cols) * stepY - m_browseScroll, tw, th};
        const Rect whole = m_browseRows ? r : Rect{r.x, r.y, r.w, r.h + 20};
        if (whole.bottom() < area.y || whole.y > area.bottom()) continue;
        const bool folder = c.kind == None, picked = m_browsePicked.contains(c.path);
        const std::string id = (folder ? "mb:dir:" : "mb:file:") + c.path, name = u8s(u8p(c.path).filename());
        const Rect pic = m_browseRows ? Rect{r.x + 6, r.y + 2, 36, 20} : r;
        if (m_browseRows) picked ? m_c->fillRoundRect(r, 3, T(C::control)) : hoverGround(id, r, 3, C::hoverFill);
        std::string length;
        if (folder) {
            const float s = m_browseRows ? 16 : std::min(34.f, pic.h * 0.4f);
            if (!m_browseRows) m_c->fillRoundRect(pic, 4, T(lit(id, C::control, rgb(0x161616))));
            icon("folder", {pic.x + (pic.w - s) / 2, pic.y + (pic.h - s) / 2, s, s}, C::textMuted);
        } else {
            m_c->fillRoundRect(pic, m_browseRows ? 2 : 4, T(C::black));
            MediaView mv;
            mv.path = c.path, mv.hasVideo = true, mv.duration = 2;
            askThumb(mv);
            std::uint64_t stamp = 0;
            const std::lock_guard lock(m_thumbMutex);
            const Thumb& t = m_thumbs[c.path];
            stamp = t.stamp;
            const float s = m_browseRows ? 14 : 28;
            if (!t.px.empty()) m_c->drawImage(t.px.data(), t.w, t.h, t.w * 4, pic, "mb:" + c.path, stamp);
            else if (t.asked) icon(c.kind == Sound ? "wave-audio" : c.kind == Picture ? "image" : "film", {pic.x + (pic.w - s) / 2, pic.y + (pic.h - s) / 2, s, s}, C::textFaint);
            if (t.seconds > 0 && c.kind != Picture) length = lengthOf(t.seconds);
        }
        const float lengthW = length.empty() ? 0 : measure(length, 11, 400, true) + 8;
        if (m_browseRows) {
            ownText(name, {pic.right() + 10, r.y + 5, r.right() - pic.right() - 20 - lengthW, 14}, 12, picked ? C::textStrong : C::text);
            if (lengthW > 0) text(length, {r.right() - lengthW - 4, r.y + 6, lengthW, 13}, 11, C::textMuted, 400, 2, true);
        } else {
            if (picked) m_c->strokeRoundRect(r, 4, 2, T(C::accent));
            else if (hot(id)) m_c->strokeRoundRect(r, 4, 1, T(C::textMuted));
            ownText(name, {r.x, r.bottom() + 5, r.w - lengthW, 13}, 11, C::text);
            if (lengthW > 0) text(length, {r.right() - lengthW, r.bottom() + 5, lengthW, 13}, 11, C::textMuted, 400, 2, true);
        }
        auto& h = hit(whole, id);
        h.wheel = wheel;
        if (folder) {
            h.down = [this](const Mouse&) { m_focus = "media_browser"; };
            h.dbl = [this, to = c.path](const Mouse&) { browseTo(to); };
            h.right = [this, to = c.path, had = std::ranges::find(favourites, c.path) != favourites.end()](const Mouse& m) {
                MenuItem fav, rev;
                fav.label = had ? "Remove from Favorites" : "Add to Favorites", fav.command = "fav";
                rev.label = "Reveal in Explorer", rev.command = "reveal";
                const std::string was = menu({fav, rev}, m.x, m.y);
                if (was == "fav") turnFavourite(to);
                else if (was == "reveal") m_host.reveal(to);
            };
            continue;
        }
        h.down = [this, path = c.path](const Mouse& m) {
            m_focus = "media_browser";
            if (m.mods & ModShift && !m_browsePicked.empty()) {  // all between the last one and this one
                const auto& files = m_browseList.files;
                const auto at = [&](const std::string& p) { return std::ranges::find(files, p, &std::pair<std::string, int>::first); };
                auto a = at(m_browseLast), z = at(path);
                if (a != files.end() && z != files.end()) {
                    if (z < a) std::swap(a, z);
                    for (; a <= z && a != files.end(); ++a) m_browsePicked.insert(a->first);
                    return;
                }
            }
            if (!(m.mods & ModCtrl)) m_browsePicked = {path};
            else if (!m_browsePicked.erase(path)) m_browsePicked.insert(path);
            m_browseLast = path;
        };
        h.dbl = [this, path = c.path](const Mouse&) { browseOpen(path); };
        h.right = [this, path = c.path](const Mouse& m) {
            if (!m_browsePicked.contains(path)) m_browsePicked = {path};
            const auto rowOf = [](const char* label, const char* command) {
                MenuItem it;
                it.label = label, it.command = command;
                return it;
            };
            MenuItem run = rowOf("Import as Image Sequence", "numbered");
            run.enabled = numberedFrom(path).size() > 1;
            run.reason = "there are no other images that follow this one by number";
            const std::string was = menu({rowOf("Import", "import"), run, rowOf("Open in Source Monitor", "source"), rowOf("Reveal in Explorer", "reveal")}, m.x, m.y);
            if (was == "numbered") importNumbered(path);
            else if (was == "source") browseOpen(path);
            else if (was == "reveal") m_host.reveal(path);
            else if (was == "import") {
                if (!m_project && !newProject()) return;
                command("Import from Media Browser");
            }
        };
    }
    if (cells.empty()) text(words.empty() ? "No media in this folder" : "Nothing found", {area.x, area.y + 40, area.w, 16}, 12, C::textOff, 400, 1);
    m_c->popClip();

    // ---- below: as a list or as pictures, and how large
    const float fy = b.bottom() - 29;
    m_c->fillRect({top.x, area.bottom(), top.w, 1}, T(C::barBorder));
    iconButton("mb:list", "list", {top.x + 8, fy, 24, 24}, 14, C::text, [this, keep] { m_browseRows = true, m_browseScroll = 0; keep(); }, m_browseRows, C::controlRaised);
    m_nextHits.back().tip = shownText("List View");
    iconButton("mb:grid", "grid", {top.x + 36, fy, 24, 24}, 14, C::text, [this, keep] { m_browseRows = false, m_browseScroll = 0; keep(); }, !m_browseRows, C::controlRaised);
    m_nextHits.back().tip = shownText("Thumbnail View");
    if (!m_browseRows) {
        const float x0 = top.x + 76, x1 = x0 + 90;
        sliderMark("mb:zoom", x0, x1, fy + 12, (m_browseZoom - 0.5f) / 1.1f);
        hit({x0 - 6, fy, x1 - x0 + 12, 24}, "mb:zoom", Cursor::Hand).down = [this, x0, x1, keep](const Mouse& m) {
            const auto set = [this, x0, x1](const Mouse& mm) { m_browseZoom = 0.5f + std::clamp((mm.x - x0) / (x1 - x0), 0.f, 1.f) * 1.1f; };
            set(m);
            startDrag(set, [keep](const Mouse&) { keep(); }, Cursor::Hand);
        };
    }
    if (const std::string count = std::to_string(cells.size()) + " " + shownText(cells.size() == 1 ? "item" : "items"); top.w > 300)
        ownText(count, {b.right() - 132, fy + 5, 120, 14}, 11, C::textMuted, 400, 2);
}

}  // namespace fd
