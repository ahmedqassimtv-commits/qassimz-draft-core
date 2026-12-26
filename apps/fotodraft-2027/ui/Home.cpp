// FotoDraft 2027 - the home screen: a new picture, opening one, the sizes people start with, and the pictures worked on
// last, with what they look like. It shows when nothing is open, and over what is open when the house is pressed.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"
#include "qassimz/draft_photo.h"

namespace foto {
using namespace draftui;
using qd::Json;

namespace {
std::filesystem::path fileAt(const std::string& utf8) { return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())); }
std::string textOf(const std::filesystem::path& p) { const auto u = p.u8string(); return {u.begin(), u.end()}; }
std::string nameOf(const std::string& path) { return path.substr(path.find_last_of("/\\") + 1); }
std::string folderOf(const std::string& path) { const auto i = path.find_last_of("/\\"); return i == std::string::npos ? std::string() : path.substr(0, i); }
std::string kindOf(const std::string& path) {
    std::string e = path.substr(std::min(path.size(), path.find_last_of('.') + 1));
    for (char& c : e) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    return e;
}
std::string ago(std::int64_t when) {
    const auto s = static_cast<std::int64_t>(std::time(nullptr)) - when;
    const auto say = [](std::int64_t n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s") + " ago"; };
    if (when <= 0) return {};
    if (s < 60) return "Just now";
    if (s < 3600) return say(s / 60, "minute");
    if (s < 86400) return say(s / 3600, "hour");
    if (s < 30 * 86400) return say(s / 86400, "day");
    if (s < 365 * 86400) return say(s / (30 * 86400), "month");
    return say(s / (365 * 86400), "year");
}
}  // namespace

bool Editor::atHome() const { return m_docs.empty() ? turnedOn("general.home") : m_home; }

std::string Editor::folder(const char* name) const {
    if (m_paths.settings.empty()) return {};
    const auto dir = fileAt(m_paths.settings).parent_path() / name;
    std::error_code e;
    std::filesystem::create_directories(dir, e);
    return textOf(dir);
}

// A small picture of the document as it is, for its place on the home screen.
void Editor::keepPicture(Recent& r) {
    const std::string dir = folder("recent");
    if (dir.empty() || !photo()) return;
    const double w = m_info.at("width").asNumber(1), h = m_info.at("height").asNumber(1), zoom = std::min({1.0, 480 / w, 320 / h});
    const int tw = std::max(1, static_cast<int>(std::lround(w * zoom))), th = std::max(1, static_cast<int>(std::lround(h * zoom)));
    std::vector<std::uint8_t> px(static_cast<std::size_t>(tw) * th * 4);
    const qd_photo_view v{std::max(0.001, zoom), 0, 0, tw, th, -1, 1};
    if (!qd_photo_draw(photo(), &v, px.data())) return;
    m_drawnOf = nullptr;  // the document now remembers this view, not the window's
    for (std::size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    std::uint64_t hash = 14695981039346656037ull;
    for (const char c : r.path + std::to_string(r.when)) hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.png", static_cast<unsigned long long>(hash));
    const std::string file = dir + "/" + name;
    const std::unique_ptr<qd_photo, Free> small(qd_photo_new(tw, th, ""));
    if (!small || !qd_photo_add_pixels(small.get(), "", px.data(), 0, 0, tw, th) || !qd_photo_save(small.get(), file.c_str(), 90)) return;
    std::error_code e;
    if (!r.picture.empty() && r.picture != file) std::filesystem::remove(fileAt(r.picture), e);  // under a new name, since a picture is read once and kept
    r.picture = file;
    r.width = static_cast<int>(w);
    r.height = static_cast<int>(h);
}

void Editor::remember(const std::string& path) {
    Recent r;
    if (const auto it = std::ranges::find(m_recent, path, &Recent::path); it != m_recent.end()) { r = *it; m_recent.erase(it); }
    r.path = path;
    r.when = static_cast<std::int64_t>(std::time(nullptr));
    keepPicture(r);
    m_missing.erase(path);
    m_recent.insert(m_recent.begin(), std::move(r));
    const auto most = static_cast<std::size_t>(settingNumber("file.recent"));
    std::error_code e;
    for (; m_recent.size() > most; m_recent.pop_back())
        if (!m_recent.back().picture.empty()) std::filesystem::remove(fileAt(m_recent.back().picture), e);
    remind();
}
void Editor::lookForRecent() {
    std::error_code e;
    for (const Recent& r : m_recent) m_missing[r.path] = !std::filesystem::exists(fileAt(r.path), e);
}

void Editor::nav(const std::string& id, std::string_view label, std::string_view iconName, const Rect& r, bool on, std::function<void()> go, std::string_view off) {
    const bool can = off.empty();
    const float chosen = flow(id + "/on", on ? 1.0f : 0.0f);
    if (chosen < 1) lit(r, kMedium.radius, id, can);
    if (chosen > 0) { Color c = m_painter.tone(C::control); c.rgba = (c.rgba & 0xFFFFFF00u) | static_cast<std::uint32_t>(std::lround(c.a() * chosen)); const Painter::Plain plain(m_painter); m_c->fillRoundRect(r, kMedium.radius, c); }
    if (!iconName.empty()) icon(iconName, {r.x + 10, r.y + (r.h - 18) / 2, 18, 18}, !can ? C::textOff : on ? C::textStrong : C::text);
    const float x = iconName.empty() ? 12.0f : 38.0f;
    text(label, {r.x + x, r.y, r.w - x - 8, r.h}, 13.5f, !can ? C::textOff : on || hot(id) ? C::textStrong : C::text, on ? 600 : 400);
    Hit& h = hit(r, id);
    if (!can) h.tip = std::string(label) + ": " + std::string(off);
    h.down = [this, go = std::move(go), off = std::string(off)](const Mouse&) { if (off.empty()) go(); else say(off); };
}

void Editor::dashed(const Rect& r, Color c) {
    constexpr float dash = 6, gap = 4, corner = 6;
    const auto side = [&](float length, const auto& piece) {
        const int n = std::max(1, static_cast<int>((length - 2 * corner + gap) / (dash + gap)));
        const float step = (length - 2 * corner + gap) / static_cast<float>(n);
        for (int i = 0; i < n; ++i) piece(corner + step * static_cast<float>(i), step - gap);
    };
    side(r.w, [&](float at, float l) { m_c->fillRect({r.x + at, r.y, l, 1}, c); m_c->fillRect({r.x + at, r.bottom() - 1, l, 1}, c); });
    side(r.h, [&](float at, float l) { m_c->fillRect({r.x, r.y + at, 1, l}, c); m_c->fillRect({r.right() - 1, r.y + at, 1, l}, c); });
}

void Editor::drawHome(const Rect& r) {
    // The places people look for on the left, in the order they know them; what this program has no place for yet says so.
    const float side = 232;
    const Rect left{r.x, r.y, side, r.h}, main{r.x + side + S::panelGutter, r.y, r.w - side - S::panelGutter, r.h};
    m_c->fillRoundRect(left, S::panelRadius, C::bar);
    m_c->fillRoundRect(main, S::panelRadius, C::panel);
    const float x = left.x + 14, w = side - 28;
    float y = left.y + 18;
    button("start:new", "New file", {x, y, 92, 32}, [this] { act("file.new"); }, true);
    y += 40;
    {
        const Rect b{x, y, 92, 32};
        const Pressed press(*this, "start:open", b);
        lit(b, b.h / 2, "start:open");
        text("Open", b, 14, C::textStrong, 650, 1);
        hit(b, "start:open").down = [this](const Mouse&) { act("file.open"); };
    }
    y += 46;
    m_c->fillRect({x, y, w, 1}, C::divider);
    y += 13;
    constexpr const char* account = "Needs the EffectDraft account, which is not connected to this program yet";
    const auto place = [&](const char* id, const char* name, const char* sign, std::function<void()> go, const char* off = "") {
        nav(std::string("home:") + id, name, sign, {x, y, w, 34}, m_homePage == id, std::move(go), off);
        if (m_homePage == id) {  // a mark at the edge that goes to where one is
            const Rect mark = flow("home:mark", Rect{left.x + 4, y - left.y + 7, 3, 20});
            m_c->fillRoundRect({mark.x, left.y + mark.y, mark.w, mark.h}, 1.5f, C::textStrong);
        }
        y += 36;
    };
    const auto turnTo = [this](const char* id) { return [this, id] { m_homePage = id; m_homeScroll = 0; m_drift.clear(); }; };
    place("home", "Home", "home", turnTo("home"));
    place("learn", "Learn", "learn", {}, "There are no lessons in the program yet");
    y += 12;
    text("FILES", {x + 10, y, w, 20}, 11, C::textFaint, 600);
    y += 24;
    place("files", "Your files", "folder", turnTo("files"));
    place("shared", "Shared with you", "people", {}, account);
    place("projects", "Projects", "projects", {}, account);
    place("templates", "Templates", "templates", [this] { act("file.new"); });
    place("deleted", "Deleted", "trash", {}, account);
    if (!m_docs.empty()) {
        y += 6;
        m_c->fillRect({x, y, w, 1}, C::divider);
        y += 9;
        nav("home:back", "Back to " + m_docs[m_at].name, "image", {x, y, w, 34}, false, [this] { m_home = false; });
    }
    if (left.bottom() - y > 60) {
        icon("cloud-sync", {x + 10, left.bottom() - 32, 16, 16}, C::textFaint);
        text("Files stay on this computer", {x + 34, left.bottom() - 34, w - 34, 20}, 12, C::textFaint);
    }

    m_c->pushClip(main);
    const float pad = 32, in = main.w - 2 * pad;
    float at = main.y + 28 - m_homeScroll;
    const float top = at;
    const bool files = m_homePage == "files";
    text(files ? "Your files" : "Welcome to FotoDraft", {main.x + pad, at, in - 160, 34}, 24, C::textStrong, 650);
    const std::string tips = m_homeTips ? "Hide suggestions" : "Show suggestions";
    if (const float tw = measure(tips, 13) + 42; !files) {
        const Rect b{main.right() - pad - tw, at + 3, tw, 28};
        lit(b, kSmall.radius, "home:tips");
        icon(m_homeTips ? "chevron-up" : "chevron-down", {b.x + 10, b.y + 9, 10, 10}, C::textMuted);
        text(tips, {b.x + 28, b.y, b.w - 30, b.h}, 13, C::text, 500);
        hit(b, "home:tips").down = [this](const Mouse&) { m_homeTips = !m_homeTips; remind(); };
    }
    at += 52;
    for (std::size_t i = 0; i < m_lost.size(); ++i) {  // work that a program which ended left behind
        const Lost& l = m_lost[i];
        const Rect b{main.x + pad, at, in, 48};
        m_c->fillRoundRect(b, kMedium.radius, C::control);
        icon("history", {b.x + 14, b.y + 16, 16, 16}, C::renderYellow);
        text("\"" + l.name + "\" was not saved when the program ended  \u00B7  " + ago(l.when), {b.x + 40, b.y, b.w - 260, b.h}, 13, C::textStrong);
        const std::string id = "lost:" + std::to_string(i);
        button(id + ".open", "Recover", {b.right() - 190, b.y + 10, 90, 28}, [this, l] {
            qd_photo* p = qd_photo_open(l.file.c_str());
            if (!p) { fails(); return; }
            addDoc(p, l.name, l.path);
            run("layer.set", object({{"label", Json("Recovered")}}));  // not saved yet, and it says so
            // The one copy there is goes only when this window's own is written.
            keepSafe();
            finishJobs(true);
            if (const std::string own = folder("recovery") + "/" + std::to_string(m_host.number()) + "-" + std::to_string(m_docs[m_at].key) + ".ftd"; std::filesystem::path(own).filename() != fileAt(l.file).filename()) {
                std::error_code e;
                std::filesystem::remove(fileAt(l.file), e);
                std::filesystem::remove(fileAt(l.file + ".json"), e);
            }
            std::erase_if(m_lost, [&](const Lost& k) { return k.file == l.file; });
        }, true);
        button(id + ".drop", "Discard", {b.right() - 92, b.y + 10, 80, 28}, [this, l] {
            std::error_code e;
            std::filesystem::remove(fileAt(l.file), e);
            std::filesystem::remove(fileAt(l.file + ".json"), e);
            std::erase_if(m_lost, [&](const Lost& k) { return k.file == l.file; });
        });
        at += 58;
    }
    if (m_homeTips && !files) {
        text("Start something new", {main.x + pad, at, in, 22}, 16, C::textStrong, 600);
        at += 34;
        struct Start { const char *name, *size; double w, h, ppi; };
        constexpr std::array<Start, 7> starts{{{"Screen", "1920 \u00D7 1080 px", 1920, 1080, 72}, {"Square post", "1080 \u00D7 1080 px", 1080, 1080, 72}, {"Portrait post", "1080 \u00D7 1350 px", 1080, 1350, 72}, {"Story", "1080 \u00D7 1920 px", 1080, 1920, 72},
                                               {"A4 paper", "210 \u00D7 297 mm", 2480, 3508, 300}, {"Photo", "6 \u00D7 4 in", 1800, 1200, 300}, {"4K video", "3840 \u00D7 2160 px", 3840, 2160, 72}}};
        const int n = std::clamp(static_cast<int>((in + 12) / 152), 2, static_cast<int>(starts.size()) + 1) - 1;
        const float cw = (in - 12 * static_cast<float>(n)) / static_cast<float>(n + 1), ch = 132;
        {   // a picture to begin with: pressed, or dropped anywhere
            const Rect b{main.x + pad, at, cw, ch};
            lit(b, kMedium.radius, "start:image");
            dashed(b, hot("start:image") ? C::textMuted : C::textFaint);
            icon("add-image", {b.x + (b.w - 28) / 2, b.y + 32, 28, 28}, hot("start:image") ? C::textStrong : C::text);
            text("Add an image", {b.x + 6, b.y + 72, b.w - 12, 20}, 13.5f, C::textStrong, 600, 1);
            text("Or drop it on the window", {b.x + 6, b.y + 93, b.w - 12, 16}, 11, C::textMuted, 400, 1);
            hit(b, "start:image").down = [this](const Mouse&) { act("file.open"); };
        }
        for (int i = 0; i < n; ++i) {
            const Start& s = starts[static_cast<std::size_t>(i)];
            const Rect b{main.x + pad + static_cast<float>(i + 1) * (cw + 12), at, cw, ch};
            const std::string id = "size:" + std::to_string(i);
            m_c->fillRoundRect(b, kMedium.radius, C::bar);
            lit(b, kMedium.radius, id);
            const float big = 56, k = big / static_cast<float>(std::max(s.w, s.h)), pw = static_cast<float>(s.w) * k, ph = static_cast<float>(s.h) * k;
            m_c->strokeRoundRect({std::round(b.x + (b.w - pw) / 2), std::round(b.y + 14 + (big - ph) / 2), std::round(pw), std::round(ph)}, 2, 1.5f, hot(id) ? C::textStrong : C::textFaint);
            text(s.name, {b.x + 6, b.y + 82, b.w - 12, 18}, 12.5f, C::textStrong, 500, 1);
            text(s.size, {b.x + 6, b.y + 101, b.w - 12, 16}, 11, C::textMuted, 400, 1);
            hit(b, id).down = [this, s](const Mouse&) {
                if (!newDocument(static_cast<int>(s.w), static_cast<int>(s.h), "#FFFFFF", "")) return;
                qd_photo_start_resolution(photo(), static_cast<float>(s.ppi));
                refresh();
            };
        }
        at += ch + 28;
    }
    drawRecent({main.x + pad, at, in, main.bottom() - at});
    const float content = m_homeEnd - top + 28 + 24;  // where the last row ended
    m_c->popClip();
    m_nextHits.erase(std::remove_if(m_nextHits.begin(), m_nextHits.end(), [&](const Hit& h) { return (h.id.starts_with("recent:") || h.id.starts_with("size:") || h.id == "start:image") && (h.r.bottom() < main.y || h.r.y > main.bottom()); }), m_nextHits.end());
    // Turning the wheel anywhere on it moves the page; it lies under everything else.
    Hit page;
    page.r = main;
    page.id = "home:page";
    page.wheel = [this](float turns) { scroll(m_homeScroll, turns, 60); };
    for (Hit& h : m_nextHits) if (inside(main, h.r.x + 1, h.r.y + 1) && !h.wheel) h.wheel = page.wheel;
    m_nextHits.insert(m_nextHits.begin(), std::move(page));
    scrollbar("home:scroll", {main.x, main.y + 4, main.w, main.h - 8}, content, m_homeScroll);
}

void Editor::drawRecent(const Rect& r) {
    float y = r.y;
    text(m_homePage == "files" ? "All files" : "Recent", {r.x, y, 120, 28}, 16, C::textStrong, 600);
    float right = r.right();
    iconButton("home:list", "menu", {right - 28, y, 28, 28}, "As a list", [this] { m_homeList = true; remind(); }, m_homeList);
    iconButton("home:grid", "swatches", {right - 58, y, 28, 28}, "As pictures", [this] { m_homeList = false; remind(); }, !m_homeList);
    right -= 66;
    if (m_homePage == "home") {
        const float bw = measure("View all files", 13, 650) + 30;
        const Rect b{right - bw, y - 1, bw, 30};
        const Pressed press(*this, "home:all", b);
        lit(b, b.h / 2, "home:all");
        m_c->strokeRoundRect(b, b.h / 2, 1.5f, C::textMuted);
        text("View all files", b, 13, C::textStrong, 650, 1);
        hit(b, "home:all").down = [this](const Mouse&) { m_homePage = "files"; m_homeScroll = 0; };
        right -= bw + 8;
    }
    iconButton("home:turn", m_homeTurned ? "arrow-up" : "arrow-down", {right - 28, y, 28, 28}, m_homeTurned ? "The other way round: turned" : "Turn the order round", [this] { m_homeTurned = !m_homeTurned; remind(); });
    right -= 34;
    const auto sortName = [](const std::string& s) { return s == "name" ? "Name" : s == "kind" ? "Kind" : s == "size" ? "Size" : "Last opened"; };
    const Rect sort{right - 130, y, 130, 28};
    dropdown("home:sort", sortName(m_homeSort), sort, [this, sort, sortName] {
        std::vector<Row> rows;
        for (const char* k : {"last", "name", "size", "kind"}) { Row q; q.label = sortName(k); q.ui = k; q.check = m_homeSort == k ? "on" : ""; rows.push_back(q); }
        openMenu(rows, sort.x, sort.bottom() + 4, [this](const Row& k) { m_homeSort = k.ui; remind(); });
    });
    right -= 136;
    if (const float sw = measure("Sort", 13); right - r.x > 140) { text("Sort", {right - sw, y, sw + 2, 28}, 13, C::textMuted); right -= sw + 16; }
    if (right - r.x > 280) textField("home:find", {right - 190, y, 190, 28}, m_homeFind, [this](const std::string& t, bool) { m_homeFind = t; }, "Filter recent files");
    y += 44;
    std::vector<const Recent*> list;
    for (const Recent& k : m_recent) if (m_homeFind.empty() || lower(nameOf(k.path)).find(lower(m_homeFind)) != std::string::npos) list.push_back(&k);
    if (m_homeSort == "name") std::ranges::stable_sort(list, {}, [](const Recent* k) { return lower(nameOf(k->path)); });
    else if (m_homeSort == "kind") std::ranges::stable_sort(list, {}, [](const Recent* k) { return kindOf(k->path); });
    else if (m_homeSort == "size") std::ranges::stable_sort(list, std::greater{}, [](const Recent* k) { return static_cast<std::int64_t>(k->width) * k->height; });
    if (m_homeTurned) std::ranges::reverse(list);
    if (list.empty()) {
        const Rect b{r.x, y, r.w, 150};
        dashed(b, C::trackSplit);
        text(m_recent.empty() ? "What you open and save shows up here" : "No recent file has this in its name", {b.x, b.y + 48, b.w, 22}, 14, C::text, 500, 1);
        text(m_recent.empty() ? "Drop a picture, a .psd or a .ftd anywhere on the window to open it" : "Try a shorter one", {b.x, b.y + 74, b.w, 20}, 12.5f, C::textMuted, 400, 1);
        m_homeEnd = b.bottom();
        return;
    }
    const auto choice = [this](const Recent& k) {
        return [this, path = k.path](const Mouse& m) {
            if (m.button != 1) { open(path); return; }
            Row a, b;
            a.label = "Open"; a.ui = "file.recent"; a.args = object({{"path", Json(path)}});
            b.label = "Take off this list"; b.ui = "recent.forget"; b.args = a.args;
            openMenu({a, b}, m.x, m.y);
        };
    };
    const auto picture = [this](const Recent& k, const Rect& b, float radius) {
        m_c->fillRoundRect(b, radius, C::pasteboard);
        if (k.picture.empty()) { icon("image", {b.x + (b.w - 22) / 2, b.y + (b.h - 22) / 2, 22, 22}, C::textOff); return; }
        // The whole picture, on the dark its kind of place has: what it is matters more than filling the tile.
        const float w = static_cast<float>(std::max(1, k.width)), h = static_cast<float>(std::max(1, k.height)), s = std::min(b.w / w, b.h / h);
        const Rect p{std::round(b.x + (b.w - w * s) / 2), std::round(b.y + (b.h - h * s) / 2), std::round(w * s), std::round(h * s)};
        m_painter.canvas().drawPhoto(k.picture, p, p.w > b.w - 1 && p.h > b.h - 1 ? radius : 2.0f);
    };
    const auto gone = [this](const Recent& k) { const auto it = m_missing.find(k.path); return it != m_missing.end() && it->second; };
    if (m_homeList) {
        const float when = r.right() - 130, size = when - 140, kind = size - 70;
        for (const auto& [t, x] : {std::pair{"Name", r.x + 60}, {"Kind", kind}, {"Size", size}, {"Opened", when}}) text(t, {x, y, 130, 22}, 11.5f, C::textMuted);
        y += 26;
        for (std::size_t i = 0; i < list.size(); ++i, y += 48) {
            const Recent& k = *list[i];
            const Rect b{r.x, y, r.w, 46};
            const std::string id = "recent:" + std::to_string(i);
            lit(b, kMedium.radius, id);
            picture(k, {b.x + 6, b.y + 6, 44, 34}, 3);
            text(nameOf(k.path), {r.x + 60, b.y + 5, kind - r.x - 72, 19}, 13, gone(k) ? C::textFaint : C::textStrong, 500);
            text(gone(k) ? "It is not there any more" : folderOf(k.path), {r.x + 60, b.y + 23, kind - r.x - 72, 17}, 11, C::textFaint);
            text(kindOf(k.path), {kind, b.y, 60, b.h}, 12, C::textMuted);
            text(k.width ? std::to_string(k.width) + " \u00D7 " + std::to_string(k.height) : "", {size, b.y, 130, b.h}, 12, C::textMuted);
            text(ago(k.when), {when, b.y, 128, b.h}, 12, C::textMuted);
            hit(b, id).down = choice(k);
        }
        m_homeEnd = y;
        return;
    }
    const int n = std::max(1, static_cast<int>((r.w + 16) / 236));
    const float w = (r.w - 16 * static_cast<float>(n - 1)) / static_cast<float>(n), ph = std::round(w * 0.62f), h = ph + 56;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Recent& k = *list[i];
        const Rect b{r.x + static_cast<float>(i % static_cast<std::size_t>(n)) * (w + 16), y + static_cast<float>(i / static_cast<std::size_t>(n)) * (h + 14), w, h};
        const std::string id = "recent:" + std::to_string(i);
        m_c->fillRoundRect(b, kMedium.radius, C::bar);
        lit(b, kMedium.radius, id);
        picture(k, {b.x + 6, b.y + 6, b.w - 12, ph - 6}, kMedium.radius - 2);
        text(nameOf(k.path), {b.x + 10, b.y + ph + 8, b.w - 20, 19}, 13, gone(k) ? C::textFaint : C::textStrong, 500);
        text(gone(k) ? "It is not there any more" : kindOf(k.path) + "  \u00B7  " + ago(k.when), {b.x + 10, b.y + ph + 27, b.w - 20, 18}, 11.5f, C::textMuted);
        Hit& q = hit(b, id);
        q.down = choice(k);
        q.tip = k.path + (k.width ? "\n" + std::to_string(k.width) + " \u00D7 " + std::to_string(k.height) + " px" : "");
        m_homeEnd = b.bottom();
    }
}

}  // namespace foto
