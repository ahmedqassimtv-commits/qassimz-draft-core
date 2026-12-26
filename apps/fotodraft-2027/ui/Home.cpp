// FotoDraft 2027 - the home screen: a new picture, opening one, the sizes people start with, and the pictures worked on
// last, with what they look like. It shows when nothing is open, and over what is open when the house is pressed.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "Editor.h"
#include "draftui/Assets.h"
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

namespace {
// The ways to begin that are one press: what it is for, its size, and how it is printed.
struct Start { const char *name, *size; double w, h, ppi; };
constexpr std::array<Start, 3> kStarts{{{"A full screen", "1920 \u00D7 1080 px", 1920, 1080, 72}, {"A post or a story", "1080 \u00D7 1920 px", 1080, 1920, 72}, {"A4 paper, for print", "210 \u00D7 297 mm", 2480, 3508, 300}}};
// What there is to see first: each opens a photograph of its own with the work already begun.
struct Shown { const char *id, *kind, *name, *card, *picture; };
constexpr std::array<Shown, 3> kShown{{{"guide", "QUICK GUIDE", "Explore the best of FotoDraft", "card-guide.jpg", "felucca.jpg"}, {"blendif", "WHAT'S NEW", "Blend If", "card-blendif.jpg", "night.jpg"}, {"compare", "WHAT'S NEW", "Quick Compare", "card-compare.jpg", "market.jpg"}}};
}  // namespace

std::string Editor::homeFile(const std::string& name) const { return m_paths.logo.empty() ? std::string() : m_paths.logo.substr(0, m_paths.logo.find_last_of("/\\") + 1) + "home/" + name; }

void Editor::tryIt(std::string_view id) {
    const auto it = std::ranges::find(kShown, id, &Shown::id);
    if (it == kShown.end()) return;
    // It may lie sealed in the program's one file: a copy is what gets opened, under no path, so it is saved elsewhere.
    const auto bytes = assets::read(homeFile(it->picture));
    std::error_code e;
    const std::filesystem::path at = std::filesystem::temp_directory_path(e) / (std::string("fotodraft-") + it->picture);
    if (!bytes || e) { say("The example is not with this copy of the program"); return; }
    { std::ofstream out(at, std::ios::binary); out.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size())); }
    const std::u8string u8 = at.u8string();
    qd_photo* p = qd_photo_open(std::string(u8.begin(), u8.end()).c_str());
    std::filesystem::remove(at, e);
    if (!p) { fails(); return; }
    addDoc(p, it->name, {});
    if (id == "guide") {
        run("adjust.new", *Json::parse(R"({"type":"curves","points":[[0,0],[90,70],[190,210],[255,255]]})"));
        run("text.new", *Json::parse(R"({"text":"Your words here","family":"Vazirmatn","weight":700,"size":64,"x":420,"y":60,"colour":"#FFFFFF"})"));
        run("effect.set", *Json::parse(R"({"effect":"dropShadow","opacity":0.6,"distance":6,"size":12})"));
        say("Every layer can be changed: press one in the Layers panel, and its settings are in Properties");
    } else if (id == "blendif") {
        run("layer.new");
        run("edit.fill", *Json::parse(R"({"colour":"#FF8C28"})"));
        run("layer.set", *Json::parse(R"({"blending":{"under":[[0,0,40,90],[0,0,255,255],[0,0,255,255],[0,0,255,255]]}})"));
        openStyle("blending");
    } else {
        run("adjust.new", *Json::parse(R"({"type":"bw"})"));
        act("view.compare");
    }
}

void Editor::drawHome(const Rect& r) {
    // One ground, no frames. The places people look for on the left, in the order they know them; what this program has
    // no place for yet is there and says so.
    m_c->fillRoundRect(r, S::panelRadius, C::panel);
    const float x = r.x + 19, w = 200;
    float y = r.y + 34;
    button("start:new", "New file", {x, y, 82, 32}, [this] { act("file.new"); }, true);
    y += 40;
    {
        const Rect b{x, y, 72, 32};
        const Pressed press(*this, "start:open", b);
        lit(b, b.h / 2, "start:open");
        text("Open", b, 14, C::textStrong, 600, 1);
        hit(b, "start:open").down = [this](const Mouse&) { act("file.open"); };
    }
    y += 47;
    m_c->fillRect({x, y, w, 1}, C::divider);
    y += 19;
    constexpr const char* account = "Needs the EffectDraft account, which is not connected to this program yet";
    const auto place = [&](const char* id, const char* name, const char* sign, std::function<void()> go, const char* off = "") {
        const std::string key = std::string("home:") + id;
        const bool on = m_homePage == id, can = !*off;
        const Rect b{x + 6, y, w - 6, 34};
        lit(b, kMedium.radius, key, can);
        const Color c = !can ? C::textOff : on || hot(key) ? C::textStrong : C::text;
        icon(sign, {x + 11, y + 7, 20, 20}, c);
        text(name, {x + 41, y, w - 46, 34}, 14, c, on ? 650 : 400);
        if (on) {  // a mark at the edge that goes to where one is
            const Rect mark = flow("home:mark", Rect{x - r.x, y - r.y + 6, 2.5f, 22});
            m_c->fillRoundRect({r.x + mark.x, r.y + mark.y, mark.w, mark.h}, 1.2f, C::textStrong);
        }
        Hit& h = hit(b, key);
        if (!can) h.tip = std::string(name) + ": " + off;
        h.down = [this, go = std::move(go), off = std::string(off)](const Mouse&) { if (off.empty()) go(); else say(off); };
        y += 36;
    };
    const auto head = [&](const char* name) { y += 11; text(name, {x + 11, y, w, 24}, 11.5f, C::textMuted, 600); y += 37; };
    const auto turnTo = [this](const char* id) { return [this, id] { m_homePage = id; m_homeScroll = 0; m_drift.clear(); }; };
    place("home", "Home", "home", turnTo("home"));
    place("learn", "Learn", "learn", {}, "There are no lessons in the program yet");
    head("FOTODRAFT");
    if (!m_docs.empty()) place("back", ("Back to " + m_docs[m_at].name).c_str(), "image", [this] { m_home = false; });
    else place("keys", "Keyboard shortcuts", "keyboard", [this] { act("help.keys"); });
    place("prefs", "Preferences", "properties", [this] { act("app.preferences"); });
    head("FILES");
    place("files", "Your files", "file", turnTo("files"));
    place("shared", "Shared with you", "people", {}, account);
    place("projects", "Projects", "projects", {}, account);
    place("templates", "Templates", "templates", [this] { act("file.new"); });
    place("deleted", "Deleted", "trash", {}, account);
    if (r.bottom() - y > 66) {
        icon("cloud-sync", {x + 11, r.bottom() - 69, 20, 20}, C::textMuted);
        text("On this computer", {x + 40, r.bottom() - 70, w - 40, 22}, 14, C::textMuted);
        hit({x + 6, r.bottom() - 74, w - 6, 30}, "home:where").tip = "Files stay on this computer. Nothing is sent anywhere.";
    }

    const Rect main{r.x + (r.w > 1300 ? 286.0f : 236.0f), r.y, r.w - (r.w > 1300 ? 286.0f : 236.0f), r.h};
    m_c->pushClip(main);
    const float left = main.x + 20, right = main.right() - 44, in = right - left;
    float at = main.y - m_homeScroll;
    const float top = at;
    const bool files = m_homePage == "files";
    {
        const float wide = std::min(989.0f, in * 0.834f), bx = std::round(left + (in - wide) / 2);
        text(files ? "Your files" : "Welcome to FotoDraft", {bx, at + 28, wide, 34}, 22, C::textStrong, 650, 1);
        if (!files) {
            const std::string tips = m_homeTips ? "Hide suggestions" : "Show suggestions";
            const float tw = measure(tips, 13.5f, 500) + 34;
            const Rect b{right - tw + 8, at + 34, tw, 28};
            lit(b, kSmall.radius, "home:tips");
            icon(m_homeTips ? "chevron-up" : "chevron-down", {b.x + 7, b.y + 7, 14, 14}, C::textStrong);
            text(tips, {b.x + 28, b.y, b.w - 28, b.h}, 13.5f, C::textStrong, 500);
            hit(b, "home:tips").down = [this](const Mouse&) { m_homeTips = !m_homeTips; remind(); };
        }
        at += 82;
        for (std::size_t i = 0; i < m_lost.size(); ++i) {  // work that a program which ended left behind
            const Lost& l = m_lost[i];
            const Rect b{left, at, in, 48};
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
            // To begin something: a picture put in the frame, or a size said in words, or one of three that are common.
            const Rect box{bx, at, wide, 300};
            m_c->fillRoundRect(box, kSmall.radius, C::control);
            float tx = box.x + 27;
            const auto tab = [&](const char* id, const char* name, const char* sign, bool on, std::function<void()> go, const std::string& off = {}) {
                const Color c = !off.empty() ? C::textOff : on || hot(id) ? C::textStrong : C::textMuted;
                const float tw = measure(name, 13.5f, on ? 650 : 400);
                icon(sign, {tx, box.y + 14, 18, 18}, c);
                text(name, {tx + 21, box.y + 11, tw + 2, 24}, 13.5f, c, on ? 650 : 400);
                Hit& h = hit({tx - 4, box.y + 8, tw + 30, 30}, id);
                if (!off.empty()) h.tip = off;
                h.down = [this, go = std::move(go), off](const Mouse&) { if (off.empty()) go(); else say(off); };
                tx += tw + 54;
            };
            tab("start:tab", "Start something new", "add-image", true, [] {});
            tab("start:paste", "From the clipboard", "copy", false, [this] {
                const auto p = m_host.clipboard();
                if (!p || p->width < 1) { say("There is no picture on the clipboard"); return; }
                if (newDocument(p->width, p->height, "", "")) act("edit.paste");
            });
            tab("start:sizes", "All sizes", "templates", false, [this] { act("file.new"); });
            const Rect f{box.x + 13, box.y + 52, box.w - 26, 168};
            m_c->fillRect(f, C::panel);
            // Its frame goes from one of the theme's colours to another.
            constexpr int parts = 48;
            const Color a = m_painter.tone(C::renderRed), z = m_painter.tone(C::accent);
            for (int i = 0; i < parts; ++i) {
                const Painter::Plain plain(m_painter);
                const float k = static_cast<float>(i) / parts, px = f.x + f.w * k, pw = f.w / parts + 0.5f;
                const Color c = blend(a, z, k);
                m_c->fillRect({px, f.y, std::min(pw, f.right() - px), 2}, c);
                m_c->fillRect({px, f.bottom() - 2, std::min(pw, f.right() - px), 2}, c);
                if (i == 0) m_c->fillRect({f.x, f.y, 2, f.h}, c);
                if (i == parts - 1) m_c->fillRect({f.right() - 2, f.y, 2, f.h}, c);
            }
            {
                const Rect b{f.x + 13, f.y + 14, 140, 140};
                lit(b, kSmall.radius, "start:image");
                dashed(b, hot("start:image") ? C::textStrong : C::textMuted);
                icon("add-image", {b.x + 46, b.y + 28, 48, 48}, C::textStrong);
                text("Upload image", {b.x, b.y + 87, b.w, 22}, 14, C::textStrong, 600, 1);
                hit(b, "start:image").down = [this](const Mouse&) { act("file.open"); };
                hit(b, "start:image").tip = "Choose a picture, or drop one anywhere on the window";
            }
            const float fx = f.x + 178;
            const auto make = [this] {
                const std::optional<Preset> p = sizeIn(m_homeSize);
                if (!p) { say("Say a size, such as 1080 \u00D7 1350 or 21 \u00D7 29.7 cm, or what it is for: A4, story, banner"); return; }
                m_field.reset();
                if (newDocument(static_cast<int>(p->width), static_cast<int>(p->height), "#FFFFFF", "")) { qd_photo_start_resolution(photo(), static_cast<float>(p->ppi)); refresh(); m_homeSize.clear(); }
            };
            const Rect words{fx, f.y + 14, f.right() - 16 - fx, 28};
            if (m_field && m_field->id == "home:size") editing(words, 14, false, 0);
            else text(m_homeSize.empty() ? "Say what you want to create. For example, \"1080 \u00D7 1350\", \"A4\", or \"story\"." : m_homeSize, words, 14, m_homeSize.empty() ? C::textMuted : C::textStrong);
            hit({fx - 6, f.y + 6, f.right() - 10 - fx, f.h - 58}, "home:size", Cursor::Text).down = [this, make](const Mouse&) {
                if (m_field && m_field->id == "home:size") { m_field->all = false; return; }
                m_field = Field{"home:size", m_homeSize, m_homeSize.size(), false, false, 1, [this, make](const std::string& t, bool done) { m_homeSize = t; if (done && !t.empty()) make(); }};
            };
            if (const std::optional<Preset> p = sizeIn(m_homeSize)) text(p->name + "  \u00B7  " + trimmed(p->width, 0) + " \u00D7 " + trimmed(p->height, 0) + " px, " + trimmed(p->ppi, 0) + " ppi", {fx, f.y + 44, words.w, 22}, 12.5f, C::textMuted);
            button("home:make", "Create", {f.right() - 129, f.bottom() - 46, 115, 32}, make, true, "plus");
            const float ty = box.y + 233, lw = measure("Try a sample:", 14.5f, 600);
            text("Try a sample:", {box.x + 12, ty, lw + 2, 57}, 14.5f, C::text, 600);
            const float sx = box.x + 12 + lw + 10, sw = (f.right() - sx - 16) / 3;
            for (std::size_t i = 0; i < kStarts.size(); ++i) {
                const Start& s = kStarts[i];
                const Rect b{sx + static_cast<float>(i) * (sw + 8), ty, sw, 57};
                const std::string id = "size:" + std::to_string(i);
                m_c->fillRoundRect(b, kSmall.radius, C::panel);
                lit(b, kSmall.radius, id);
                const Rect t{b.x + 8, b.y + 8, 41, 41};
                m_c->fillRoundRect(t, kSmall.radius, C::controlRaised);
                const float k = 29 / static_cast<float>(std::max(s.w, s.h)), pw = std::round(static_cast<float>(s.w) * k), ph = std::round(static_cast<float>(s.h) * k);
                m_c->fillRoundRect({t.x + std::round((41 - pw) / 2), t.y + std::round((41 - ph) / 2), pw, ph}, 1.5f, C::textStrong);
                text(s.name, {t.right() + 8, b.y + 10, b.right() - t.right() - 14, 20}, 14.5f, C::textStrong, 500);
                text(s.size, {t.right() + 8, b.y + 30, b.right() - t.right() - 14, 17}, 11.5f, C::textMuted);
                hit(b, id).down = [this, s](const Mouse&) {
                    if (!newDocument(static_cast<int>(s.w), static_cast<int>(s.h), "#FFFFFF", "")) return;
                    qd_photo_start_resolution(photo(), static_cast<float>(s.ppi));
                    refresh();
                };
            }
            at += 333;
            text("Featured", {left, at, in, 28}, 17, C::textStrong, 650);
            at += 42;
            const int n = in > 860 ? 3 : 2;
            const float cw = (in - 16 * static_cast<float>(n - 1)) / static_cast<float>(n);
            for (int i = 0; i < n; ++i) {
                const Shown& s = kShown[static_cast<std::size_t>(i)];
                const Rect b{left + static_cast<float>(i) * (cw + 16), at, cw, 120};
                const std::string id = std::string("try:") + s.id;
                m_c->fillRect(b, C::control);
                m_painter.canvas().drawPhoto(homeFile(s.card), {b.x, b.y, 120, 120}, 0, 1 + 0.06f * over(id));  // it comes a little closer
                lit({b.x + 120, b.y, b.w - 120, b.h}, 0, id);
                text(s.kind, {b.x + 138, b.y + 11, b.w - 146, 20}, 11.5f, C::text, 500);
                text(s.name, {b.x + 138, b.y + 38, b.w - 146, 22}, 15, C::textStrong, 600);
                text("Try it now", {b.x + 138, b.y + 87, b.w - 146, 22}, 13.5f, C::textStrong, hot(id) ? 650 : 400);
                hit(b, id).down = [this, k = s.id](const Mouse&) { tryIt(k); };
            }
            at += 120 + 32;
        }
    }
    drawRecent({left, at, in, main.bottom() - at});
    const float content = m_homeEnd - top + 40;  // where the last row ended
    m_c->popClip();
    std::erase_if(m_nextHits, [&](const Hit& h) { return (h.id.starts_with("recent:") || h.id.starts_with("size:") || h.id.starts_with("start:image") || h.id.starts_with("try:") || h.id.starts_with("home:size") || h.id == "home:make") && (h.r.bottom() < main.y || h.r.y > main.bottom()); });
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
    const bool all = m_homePage == "files";
    text(all ? "All files" : "Recent", {r.x, y, 200, 32}, 17, C::textStrong, 650);
    float right = r.right();
    iconButton("home:list", m_homeList ? "swatches" : "list", {right - 30, y + 1, 30, 30}, m_homeList ? "Show pictures" : "Show a list", [this] { m_homeList = !m_homeList; remind(); }, false, {}, 22);
    if (!all) {
        const float bw = 122;
        const Rect b{right - 48 - bw, y, bw, 32};
        const Pressed press(*this, "home:all", b);
        lit(b, b.h / 2, "home:all");
        m_c->strokeRoundRect(b, b.h / 2, 2, C::textMuted);
        text("View all files", b, 13.5f, C::textStrong, 650, 1);
        hit(b, "home:all").down = [this](const Mouse&) { m_homePage = "files"; m_homeScroll = 0; };
    }
    y += 40;
    // The tab, and at the other end what the list is looked through and ordered by.
    {
        const float tw = measure("Your files", 13.5f, 650);
        icon("file", {r.x + 1, y + 6, 18, 18}, C::textStrong);
        text("Your files", {r.x + 23, y, tw + 2, 30}, 13.5f, C::textStrong, 650);
        m_c->fillRoundRect({r.x, y + 33, tw + 25, 2}, 1, C::textStrong);
    }
    iconButton("home:turn", m_homeTurned ? "arrow-up" : "arrow-down", {right - 28, y + 1, 28, 28}, "Turn the order round", [this] { m_homeTurned = !m_homeTurned; remind(); });
    right -= 34;
    const auto sortName = [](const std::string& s) { return s == "name" ? "Name" : s == "kind" ? "Kind" : s == "size" ? "Size" : "Last opened"; };
    const Rect sort{right - 126, y + 1, 126, 28};
    dropdown("home:sort", sortName(m_homeSort), sort, [this, sort, sortName] {
        std::vector<Row> rows;
        for (const char* k : {"last", "name", "size", "kind"}) { Row q; q.label = sortName(k); q.ui = k; q.check = m_homeSort == k ? "on" : ""; rows.push_back(q); }
        openMenu(rows, sort.x, sort.bottom() + 4, [this](const Row& k) { m_homeSort = k.ui; remind(); });
    });
    right -= 136;
    if (right - r.x > 330) textField("home:find", {right - 190, y + 1, 190, 28}, m_homeFind, [this](const std::string& t, bool) { m_homeFind = t; }, "Filter recent files");
    y += 52;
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
    const int n = std::max(1, static_cast<int>((r.w + 12) / 190));
    const float w = (r.w - 12 * static_cast<float>(n - 1)) / static_cast<float>(n), ph = std::round(w * 0.62f), h = ph + 56;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Recent& k = *list[i];
        const Rect b{r.x + static_cast<float>(i % static_cast<std::size_t>(n)) * (w + 12), y + static_cast<float>(i / static_cast<std::size_t>(n)) * (h + 14), w, h};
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
