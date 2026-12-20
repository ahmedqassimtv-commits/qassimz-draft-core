// FilmDraft Pro 2027 - the Import and Export pages of the header's mode tabs (boards Import and Export): Import
// browses this computer and brings the chosen files into the project (with a bin, a sequence, proxies); Export
// writes the sequence with the chosen format, size and quality, with its preview and the estimated file size.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;
namespace fs = std::filesystem;

namespace {
fs::path u8p(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
std::string u8s(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
std::string tc(double seconds, double fps) {
    if (seconds < 0) seconds = 0;
    const long long rate = std::max(1LL, (long long)std::lround(fps));
    const long long total = (long long)std::floor(seconds * fps + 1e-6);
    char buf[96];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld:%02lld", total / rate / 3600, (total / rate / 60) % 60, (total / rate) % 60, total % rate);
    return buf;
}
std::string minsec(double s) {
    const long long v = (long long)std::lround(std::max(0.0, s));
    char buf[48];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld", v / 60, v % 60);
    return buf;
}
std::string bytes(double b) {
    char buf[48];
    if (b >= 1e9) std::snprintf(buf, sizeof buf, "%.1f GB", b / 1e9);
    else if (b >= 1e6) std::snprintf(buf, sizeof buf, "%.0f MB", b / 1e6);
    else std::snprintf(buf, sizeof buf, "%.0f KB", b / 1e3);
    return buf;
}
bool isMedia(const fs::path& p) {
    std::string e = u8s(p.extension());
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    static const char* exts[] = {".mp4", ".mov", ".mkv", ".avi", ".mxf", ".webm", ".m4v", ".mts", ".wav", ".mp3", ".aac", ".m4a",
                                 ".flac", ".aif", ".aiff", ".png", ".jpg", ".jpeg", ".tif", ".tiff", ".psd", ".exr", ".webp"};
    return std::any_of(std::begin(exts), std::end(exts), [&](const char* x) { return e == x; });
}
// Quality steps (CRF and the bitrate it tends to). The formats themselves come from the engine
// (qd_export_formats_json): the page lists what the engine can write here, never a table of its own.
struct Quality { const char* label; int crf; double mbpsAt1080; };
const Quality kQualities[] = {{"High bitrate", 16, 24}, {"Medium bitrate", 20, 12}, {"Low bitrate", 26, 5}};
// The four groups the list is shown in, in this order.
const char* const kGroupOrder[] = {"video", "audio", "sequence", "still"};
const char* const kGroupNames[] = {"Video", "Audio only", "Image sequence", "Still image"};
}  // namespace

void Editor::toggleSwitch(const std::string& id, float x, float y, bool& value, bool enabled) {
    // The board's switches: 26 x 14, radius 7, amber on, #444444 off.
    m_c->fillRoundRect({x, y, 26, 14}, 7, T(!enabled ? C::control : value ? C::accent : C::sliderTrack));
    m_c->fillRoundRect({value ? x + 14 : x + 2, y + 2, 10, 10}, 5, T(enabled ? (value ? C::onAccent : C::text) : C::textOff));
    if (enabled) hit({x - 2, y - 3, 30, 20}, id, Cursor::Hand).down = [&value](const Mouse&) { value = !value; };
}

void Editor::askProbe(const std::string& path) {
    {
        std::lock_guard lock(m_thumbMutex);
        if (m_probe[path].done || m_probeAsked.count(path)) return;
        m_probeAsked.insert(path);
    }
    m_threads.emplace_back([this, path] {
        qd_media_info info{};
        const bool ok = qd_media_probe(path.c_str(), &info) == 1;
        m_host.post([this, path, ok, info] {
            auto& p = m_probe[path];
            p.done = true;
            p.ok = ok;
            p.info = info;
            m_host.invalidate();
        });
    });
}

// ---------------------------------------------------------------- Import (board Import)
void Editor::paintImportPage(const Rect& a) {
    const float top = a.y;
    // Locations (220): this computer's usual folders and drives.
    m_c->fillRect({0, top, 220, a.bottom() - top}, T(C::bar));
    m_c->fillRect({219, top, 1, a.bottom() - top}, T(C::barBorder));
    text("LOCATIONS", {18, top + 15, 190, 13}, 11, C::textFaint, 600);
    const fs::path home = u8p(m_host.settingsDir()).parent_path().parent_path().parent_path();
    std::vector<std::pair<std::string, std::string>> places{{"Home", u8s(home)}, {"Desktop", u8s(home / "Desktop")},
                                                            {"Documents", m_host.documentsDir()}, {"Videos", u8s(home / "Videos")},
                                                            {"Downloads", u8s(home / "Downloads")}};
#ifdef _WIN32
    for (char d = 'C'; d <= 'Z'; ++d) {
        const std::string root = std::string(1, d) + ":\\";
        std::error_code ec;
        if (fs::exists(root, ec)) places.push_back({root, root});
    }
#endif
    if (m_importDir.empty()) m_importDir = places[3].second;
    float y = top + 40;
    for (const auto& [label, path] : places) {
        std::error_code ec;
        if (!fs::is_directory(u8p(path), ec)) continue;
        const bool on = m_importDir == path;
        const std::string id = "imp:loc:" + path;
        if (on) m_c->fillRoundRect({8, y, 203, 28}, 4, T(C::control));
        else if (hot(id)) m_c->fillRoundRect({8, y, 203, 28}, 4, T(C::hoverFill));
        icon(label.size() <= 3 ? "folder" : label == "Home" ? "home" : "folder", {18, y + 7, 14, 14}, on ? C::textStrong : C::textMuted);
        text(label, {40, y + 7, 165, 14}, 12, on ? C::textStrong : C::textMuted);
        hit({8, y, 203, 28}, id).down = [this, path](const Mouse&) { m_importDir = path; m_importScroll = 0; };
        y += 30;
    }
    // Project settings column (320 on the right).
    const float rx = a.right() - 320;
    m_c->fillRect({rx, top, 320, a.bottom() - top}, T(C::bar));
    m_c->fillRect({rx, top, 1, a.bottom() - top}, T(C::barBorder));
    // Files (in the middle): breadcrumb, then the folder's media with a check on each.
    const Rect mid{220, top, rx - 220, a.bottom() - top};
    m_c->fillRect(mid, T(rgb(0x161616)));
    m_c->fillRect({mid.x, top + 44, mid.w, 1}, T(C::barBorder));
    float bx = mid.x + 16;
    fs::path acc;
    std::vector<fs::path> parts;
    for (const auto& p : u8p(m_importDir)) parts.push_back(p);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        acc /= parts[i];
        const std::string name = u8s(parts[i]);
        if (name.empty() || name == "\\" || name == "/") continue;
        const bool last = i + 1 == parts.size();
        const float w = measure(name, 13, last ? 600 : 400);
        if (bx + w > mid.right() - 280) break;
        const std::string target = u8s(acc), id = "imp:crumb:" + target;
        text(name, {bx, top + 14, w + 2, 16}, 13, last || hot(id) ? C::textStrong : C::textMuted, last ? 600 : 400);
        hit({bx - 2, top + 8, w + 6, 28}, id).down = [this, target](const Mouse&) { m_importDir = target; m_importScroll = 0; };
        bx += w + 22;
    }
    searchField("imp:search", {mid.right() - 300, top + 10, 220, 24}, "Search this folder");
    iconButton("imp:view", "grid", {mid.right() - 70, top + 9, 26, 26}, 14, C::text, nullptr, true, C::control);
    std::vector<fs::directory_entry> dirs, files;
    std::error_code ec;
    for (fs::directory_iterator it(u8p(m_importDir), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const auto name = u8s(it->path().filename());
        if (name.empty() || name[0] == '.' || name[0] == '$') continue;
        std::error_code e2;
        if (it->is_directory(e2)) dirs.push_back(*it);
        else if (isMedia(it->path())) files.push_back(*it);
        if (dirs.size() + files.size() > 3000) break;
    }
    auto byName = [](const fs::directory_entry& x, const fs::directory_entry& y2) { return x.path().filename() < y2.path().filename(); };
    std::sort(dirs.begin(), dirs.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    const Rect grid{mid.x, top + 45, mid.w, mid.h - 45 - 97};
    m_c->pushClip(grid);
    const float tw = 206, th = 116, sx = 221, sy = 154;
    const int cols = std::max(1, int((grid.w - 16) / sx));
    int i = 0;
    auto cell = [&](int k) { return Rect{grid.x + 16 + float(k % cols) * sx, grid.y + 22 + float(k / cols) * sy - m_importScroll, tw, th}; };
    for (const auto& d : dirs) {
        const Rect r = cell(i++);
        if (r.bottom() < grid.y || r.y > grid.bottom()) continue;
        const std::string target = u8s(d.path()), id = "imp:dir:" + target;
        m_c->fillRoundRect(r, 6, T(hot(id) ? C::control : C::bar));
        icon("folder", {r.x + r.w / 2 - 18, r.y + r.h / 2 - 18, 36, 36}, C::textMuted);
        text(u8s(d.path().filename()), {r.x, r.bottom() + 9, r.w, 14}, 12, C::text);
        hit({r.x, r.y, r.w, r.h + 26}, id).dbl = [this, target](const Mouse&) { m_importDir = target; m_importScroll = 0; };
    }
    for (const auto& f : files) {
        const Rect r = cell(i++);
        if (r.bottom() < grid.y || r.y > grid.bottom()) continue;
        const std::string path = u8s(f.path()), id = "imp:file:" + path;
        const bool chosen = m_importChosen.count(path) > 0;
        m_c->fillRoundRect(r, 6, T(C::black));
        MediaView mv;
        mv.path = path;
        mv.hasVideo = true;
        mv.duration = 2;
        askThumb(mv);
        askProbe(path);
        {
            std::lock_guard lock(m_thumbMutex);
            const Thumb& t = m_thumbs[path];
            if (!t.px.empty()) {
                m_c->pushClip(r);
                m_c->drawImage(t.px.data(), t.w, t.h, t.w * 4, r);
                m_c->popClip();
            } else if (t.asked) icon("wave-audio", {r.x + r.w / 2 - 14, r.y + r.h / 2 - 14, 28, 28}, C::textFaint);
        }
        m_c->strokeRoundRect(r, 6, chosen ? 2.f : 1.f, T(chosen ? C::accent : C::fieldRing));
        // The check (16, radius 3): amber with a dark check when chosen, else a white ring on black.
        const Rect box{r.x + 6, r.y + 6, 16, 16};
        if (chosen) {
            m_c->fillRoundRect(box, 3, T(C::accent));
            icon("check", {box.x + 3, box.y + 3, 10, 10}, C::onAccent);
        } else {
            m_c->fillRoundRect(box, 3, rgba(0x00000080));
            m_c->strokeRoundRect(box, 3, 1.5f, rgba(0xFFFFFFB3));
        }
        if (auto it = m_probe.find(path); it != m_probe.end() && it->second.ok && it->second.info.duration > 0) {
            const std::string d = minsec(it->second.info.duration);
            const float dw = measure(d, 10, 400, true) + 8;
            m_c->fillRoundRect({r.right() - dw - 6, r.bottom() - 20, dw, 14}, 2, T(C::badge));
            text(d, {r.right() - dw - 6, r.bottom() - 20, dw, 14}, 10, C::white, 400, 1, true);
        }
        text(u8s(f.path().filename()), {r.x, r.bottom() + 9, r.w, 14}, 12, C::text);
        auto& h = hit({r.x, r.y, r.w, r.h + 26}, id);
        h.down = [this, path](const Mouse&) {
            if (m_importChosen.count(path)) m_importChosen.erase(path);
            else m_importChosen.insert(path);
        };
    }
    if (dirs.empty() && files.empty()) text("No media in this folder", {grid.x, grid.y + 60, grid.w, 16}, 12, C::textOff, 400, 1);
    m_c->popClip();
    const float content = float((i + cols - 1) / cols) * sy + 30;
    hit(grid, "imp:grid").wheel = [this, content, grid](float n, unsigned) {
        m_importScroll = std::clamp(m_importScroll - n * 70, 0.f, std::max(0.f, content - grid.h));
    };
    // Footer: how many are chosen, how long and how big; the first few; Create.
    const float fy = a.bottom() - 97;
    m_c->fillRect({mid.x, fy, mid.w, 97}, T(C::bar));
    m_c->fillRect({mid.x, fy, mid.w, 1}, T(C::barBorder));
    double total = 0, size = 0;
    for (const auto& p : m_importChosen) {
        if (auto it = m_probe.find(p); it != m_probe.end() && it->second.ok) total += it->second.info.duration;
        std::error_code e3;
        size += double(fs::file_size(u8p(p), e3));
    }
    text(std::to_string(m_importChosen.size()) + " selected", {mid.x + 16, fy + 32, 120, 16}, 13, C::textStrong, 600);
    text(minsec(total) + " total · " + bytes(size), {mid.x + 16, fy + 51, 130, 14}, 11.5f, C::textFaint);
    float sx2 = mid.x + 146;
    int shown = 0;
    for (const auto& p : m_importChosen) {
        if (shown++ >= 6 || sx2 + 76 > mid.right() - 110) break;
        const Rect r{sx2, fy + 28, 76, 43};
        std::lock_guard lock(m_thumbMutex);
        const Thumb& t = m_thumbs[p];
        if (!t.px.empty()) m_c->drawImage(t.px.data(), t.w, t.h, t.w * 4, r);
        m_c->strokeRoundRect(r, 4, 1, T(C::divider));
        sx2 += 84;
    }
    const Rect create{mid.right() - 98, fy + 33, 82, 32};
    const bool can = !m_importChosen.empty();
    m_c->fillRoundRect(create, 16, T(can ? (hot("imp:create") ? rgb(0xF5B366) : C::accent) : C::control));
    text("Create", create, 13, can ? C::onAccent : C::textOff, 600, 1);
    if (can) hit(create, "imp:create").down = [this](const Mouse&) { importChosen(); };
    // Right: the project, then the import settings.
    float ry = top + 17;
    text("PROJECT", {rx + 17, ry, 200, 13}, 11, C::textFaint, 600);
    ry += 24;
    text("Name", {rx + 17, ry, 70, 14}, 12, C::textMuted);
    std::string pname = m_project ? m_projectName : "Untitled";
    m_c->fillRoundRect({rx + 95, ry - 5, 209, 24}, 4, T(C::field));
    m_c->strokeRoundRect({rx + 95, ry - 5, 209, 24}, 4, 1, T(C::fieldRing));
    text(pname, {rx + 103, ry, 193, 14}, 12, C::text);
    ry += 28;
    text("Location", {rx + 17, ry, 70, 14}, 12, C::textMuted);
    m_c->fillRoundRect({rx + 95, ry - 5, 209, 24}, 4, T(C::field));
    m_c->strokeRoundRect({rx + 95, ry - 5, 209, 24}, 4, 1, T(C::fieldRing));
    text(m_projectPath.empty() ? std::string("Not saved yet") : u8s(u8p(m_projectPath).parent_path()), {rx + 103, ry, 193, 14}, 12,
         m_projectPath.empty() ? C::textFaint : C::text);
    ry += 33;
    m_c->fillRect({rx + 17, ry, 287, 1}, T(C::barBorder));
    ry += 16;
    text("IMPORT SETTINGS", {rx + 17, ry, 200, 13}, 11, C::textFaint, 600);
    ry += 28;
    auto toggleRow = [&](const char* label, const char* key, bool enabled) {
        text(label, {rx + 17, ry, 240, 14}, 12, enabled ? C::text : C::textOff);
        toggleSwitch(std::string("imp:") + key, rx + 278, ry, m_importFlags[key], enabled);
        ry += 32;
    };
    auto fieldRow = [&](const char* label, const char* key, std::string_view placeholder) {
        text(label, {rx + 17, ry, 70, 14}, 12, C::textMuted);
        textField(std::string("imp:") + key, {rx + 95, ry - 5, 209, 24}, m_importText[key], placeholder);
        ry += 32;
    };
    toggleRow("Copy media", "copy", true);
    if (m_importFlags["copy"]) {
        if (m_importText["to"].empty())
            m_importText["to"] = m_projectPath.empty() ? u8s(u8p(m_host.documentsDir()) / "FilmDraft Pro" / "Media")
                                                       : u8s(u8p(m_projectPath).parent_path() / "Media");
        fieldRow("To", "to", "");
    }
    toggleRow("New bin", "bin", true);
    if (m_importFlags["bin"]) fieldRow("Bin name", "binName", u8s(u8p(m_importDir).filename()));
    toggleRow("Create new sequence", "sequence", true);
    if (m_importFlags["sequence"]) fieldRow("Name", "seqName", "Sequence 01");
    toggleRow("Make proxies", "proxies", true);
    toggleRow("Transcribe speech", "transcribe", false);
    TextStyle note;
    note.size = 11.5f;
    note.color = T(C::textFaint);
    note.wrap = true;
    note.lineHeight = 15;
    (void)m_c->text("Copying and proxies run in the background on this computer.", {rx + 17, a.bottom() - 56, 287, 40}, note);
}

void Editor::importChosen() {
    if (m_importChosen.empty()) return;
    if (!m_project && !newProject()) return;
    std::vector<std::string> paths(m_importChosen.begin(), m_importChosen.end());
    // Copy media: into the folder first, then import the copies.
    if (m_importFlags["copy"]) {
        const fs::path to = u8p(m_importText["to"]);
        std::error_code ec;
        fs::create_directories(to, ec);
        for (auto& p : paths) {
            const fs::path dest = to / u8p(p).filename();
            if (!fs::exists(dest, ec)) fs::copy_file(u8p(p), dest, ec);
            if (!ec) p = u8s(dest);
        }
    }
    qd_id bin = 0;
    if (m_importFlags["bin"]) {
        const std::string name = m_importText["binName"].empty() ? u8s(u8p(m_importDir).filename()) : m_importText["binName"];
        bin = qd_bin_add(m_project, name.c_str(), 0);
    }
    std::vector<const char*> ptrs;
    for (const auto& p : paths) ptrs.push_back(p.c_str());
    const Json r = Json::parse(qd_media_import(m_project, ptrs.data(), int(ptrs.size()), bin)).value();
    std::string failed;
    for (const Json& f : r.at("failed").isArray() ? r.at("failed").asArray() : Json::Array{})
        failed += "\n" + f.at("path").asString() + ": " + f.at("reason").asString();
    if (!failed.empty()) m_host.ask("Import", "Some files were not imported:" + failed, 1);
    if (m_importFlags["proxies"]) {
        const std::string dir = u8s((m_projectPath.empty() ? u8p(m_host.documentsDir()) / "FilmDraft Pro" : u8p(m_projectPath).parent_path()) / "Proxies");
        qd_proxies_configure(m_project, dir.c_str(), "auto", 1);
        qd_proxies_create(m_project, ptrs.data(), int(ptrs.size()));
    }
    if (m_importFlags["sequence"]) {
        sequenceFromFiles(paths, m_importText["seqName"].empty() ? "Sequence 01" : m_importText["seqName"]);
    }
    m_importChosen.clear();
    m_mode = "edit";
    edited();
    zoomToSequence();
}

// ---------------------------------------------------------------- Export (board Export)
const std::vector<Editor::ExportRow>& Editor::exportRows() {
    static std::vector<ExportRow> rows;
    static bool read = false;
    if (!read) {
        read = true;
        const char* text = qd_export_formats_json();
        if (!text || !*text) return rows;
        auto parsed = qd::Json::parse(text);
        if (!parsed) return rows;
        for (const auto& g : parsed.value().at("groups").asArray()) {
            const std::string group = g.at("id").asString();
            for (const auto& f : g.at("formats").asArray()) {
                ExportRow r;
                r.id = f.at("id").asString();
                r.label = f.at("label").asString();
                r.group = group;
                r.extension = f.at("extension").asString();
                r.reason = f.at("reason").asString();
                r.available = f.at("available").asBool();
                r.hardware = f.at("hardware").asBool();
                r.qualityControl = f.at("qualityControl").asBool();
                r.qualityReason = f.at("qualityReason").asString();
                r.width = int(f.at("width").asInt());
                r.height = int(f.at("height").asInt());
                for (const auto& a : f.at("audioOptions").asArray()) r.audioOptions.push_back({a.at("codec").asString(), a.at("label").asString()});
                rows.push_back(std::move(r));
            }
        }
    }
    return rows;
}

void Editor::paintExportPage(const Rect& a) {
    const float top = a.y;
    // Destinations (260).
    m_c->fillRect({0, top, 260, a.bottom() - top}, T(C::bar));
    m_c->fillRect({259, top, 1, a.bottom() - top}, T(C::barBorder));
    text("DESTINATIONS", {20, top + 15, 200, 13}, 11, C::textFaint, 600);
    struct Dest { const char* label; const char* icon; const char* key; bool available; };
    const Dest dests[] = {{"Media File", "film", "media", true},           {"Shorts · 9:16 version", "reframe", "shorts", false},
                          {"Thumbnail image", "image", "thumb", true},     {"Audio stems", "wave-audio", "stems", false},
                          {"Captions file", "captions", "captions", false}, {"Share for review", "review", "review", false}};
    if (!m_exportFlags.count("media")) m_exportFlags["media"] = true;
    float y = top + 42;
    for (const auto& d : dests) {
        const bool on = m_exportFlags[d.key];
        if (std::string_view(d.key) == "media") m_c->fillRoundRect({10, y, 239, 36}, 4, T(C::control));
        m_c->fillRoundRect({20, y + 6, 24, 24}, 4, T(rgb(0x222222)));
        icon(d.icon, {25, y + 11, 14, 14}, d.available ? C::text : C::textOff);
        text(d.label, {54, y + 11, 150, 14}, 12, d.available ? (on ? C::textStrong : C::text) : C::textOff);
        toggleSwitch(std::string("exp:dest:") + d.key, 213, y + 11, m_exportFlags[d.key], d.available);
        y += 40;
    }
    // Settings (380).
    const float sx = 260, sw = 380;
    m_c->fillRect({sx, top, sw, a.bottom() - top}, T(C::bar));
    m_c->fillRect({sx + sw - 1, top, 1, a.bottom() - top}, T(C::barBorder));
    m_c->fillRect({sx, top + 40, sw, 1}, T(C::barBorder));
    text("Media File", {sx + 12, top + 12, 200, 16}, 13, C::textStrong, 600);
    if (m_exportText["name"].empty()) m_exportText["name"] = m_projectName;
    if (m_exportText["location"].empty())
        m_exportText["location"] = m_projectPath.empty() ? u8s(u8p(m_host.documentsDir()) / "FilmDraft Pro" / "Exports")
                                                         : u8s(u8p(m_projectPath).parent_path() / "Exports");
    const float lx = sx + 10, fx = sx + 104, fw = 265;
    float ry = top + 51;
    auto label = [&](const char* s) { text(s, {lx, ry + 5, 90, 14}, 12, C::textMuted); };
    label("File name");
    textField("exp:name", {fx, ry, fw, 24}, m_exportText["name"]);
    ry += 28;
    label("Location");
    textField("exp:location", {fx, ry, fw - 30, 24}, m_exportText["location"]);
    iconButton("exp:browse", "folder", {fx + fw - 26, ry, 26, 24}, 14, C::text, [this] {
        const std::string f = m_host.chooseFolder("Export location", m_exportText["location"]);
        if (!f.empty()) m_exportText["location"] = f;
    });
    ry += 28;
    std::vector<std::string> presets;
    for (const auto& q : kQualities) presets.push_back(std::string("Match Source · ") + q.label);
    label("Preset");
    choiceField("exp:preset", {fx, ry, fw, 24}, presets, m_exportChoice["quality"]);
    ry += 28;
    // Format: the engine's list, grouped video / audio-only / image sequence / still, with the extension each one
    // writes. A format this machine cannot run is not offered; the line under the field says which ones and why,
    // so nothing is picked that would only fail at the encoder.
    const auto& rows = exportRows();
    std::vector<std::string> formats, keys;
    std::vector<const ExportRow*> offered;
    for (std::size_t gi = 0; gi < std::size(kGroupOrder); ++gi) {
        for (const auto& r : rows) {
            if (!r.available || r.group != kGroupOrder[gi]) continue;
            formats.push_back(std::string(kGroupNames[gi]) + " · " + r.label + " (." + r.extension + ")");
            keys.push_back(r.id);
            offered.push_back(&r);
        }
    }
    if (formats.empty()) formats.push_back("No format this machine can write");
    const int chosen = std::clamp(m_exportChoice["format"], 0, int(formats.size()) - 1);
    m_exportChoice["format"] = chosen;
    const ExportRow* row = chosen < int(offered.size()) ? offered[std::size_t(chosen)] : nullptr;
    // A format's settings belong to that format: switching resets them to its own defaults rather than carrying a
    // value the new format cannot take (a bit rate into a lossless file, a ProRes profile into an MP3).
    const std::string rowId = row ? row->id : std::string();
    if (rowId != m_exportLastFormat) {
        m_exportLastFormat = rowId;
        m_exportChoice["aformat"] = 0;
        m_exportChoice["abitrate"] = 1;  // 192 kbit/s
    }
    // A field the engine cannot honour: drawn like a field, muted, with no hit area and the reason under it.
    auto fixedField = [&](float y, const std::string& shown, const std::string& why) {
        m_c->fillRoundRect({fx, y, fw, 24}, 4, T(C::control));
        m_c->strokeRoundRect({fx, y, fw, 24}, 4, 1, T(C::fieldRing));
        text(shown, {fx + 8, y + 5, fw - 60, 14}, 12, C::textMuted);
        if (!why.empty()) text(why, {fx + 8, y + 25, fw, 12}, 10.5f, C::textFaint);
    };
    label("Format");
    choiceField("exp:format", {fx, ry, fw, 24}, formats, m_exportChoice["format"]);
    ry += 26;
    {
        // What the file will be called, then what this machine cannot run and why - never a choice that would only
        // fail at the encoder. One line each: a long reason is ellipsized rather than drawn over the sections below.
        const std::string id = chosen < int(keys.size()) ? keys[std::size_t(chosen)] : std::string();
        std::string ext;
        for (const auto& r : rows)
            if (r.id == id) ext = r.extension;
        if (!ext.empty()) {
            std::string writes = "Writes " + (m_exportText["name"].empty() ? m_projectName : m_exportText["name"]) + "." + ext;
            if (row && row->width > 0 && row->height > 0) {
                // What the file will be, and what happens to the picture to make it that: the row's own frame size,
                // with the sequence scaled to fit inside it. Said before the export, not discovered after it.
                const bool fitted = row->width != m_seqW || row->height != m_seqH;
                writes += " at " + std::to_string(row->width) + " × " + std::to_string(row->height);
                if (fitted) writes += " (scaled to fit, black bars)";
            }
            text(writes, {fx, ry, fw, 13}, 11, C::textMuted);
        }
        ry += 15;
        std::string names, firstReason;
        int missing = 0;
        for (const auto& r : rows) {
            if (r.available) continue;
            ++missing;
            if (missing <= 3) names += (names.empty() ? "" : ", ") + r.label;
            if (firstReason.empty()) firstReason = r.reason;
        }
        if (missing > 0) {
            text("Not on this machine (" + std::to_string(missing) + "): " + names, {lx, ry, sw - 24, 13}, 10.5f, C::textFaint);
            text(firstReason, {lx, ry + 13, sw - 24, 13}, 10.5f, C::textFaint);
            ry += 26;
        }
    }
    ry += 13;
    m_c->fillRect({sx, ry - 6, sw, 1}, T(C::barBorder));
    auto section = [&](const char* s) {
        icon("chevron-down", {lx + 2, ry + 3, 10, 10}, C::textMuted);
        text(s, {sx + 27, ry, 200, 14}, 12, C::textStrong, 600);
        ry += 28;
    };
    section("Video");
    // The picture is the sequence's: the engine renders it and writes it at the size and rate the sequence has, so
    // these two say what that is instead of offering a choice that would reach nothing.
    label("Frame size");
    char fsz[128];
    if (row && row->width > 0 && row->height > 0) {
        // The format decides the size; the sequence only decides what the picture inside it looks like. Said in the
        // field itself, with the consequence underneath, so nobody exports a 320x180 sequence to DV and finds out
        // afterwards that it was scaled.
        std::snprintf(fsz, sizeof fsz, "%d × %d (this format's)", row->width, row->height);
        char why[160];
        if (row->width == m_seqW && row->height == m_seqH)
            std::snprintf(why, sizeof why, "the sequence is already this size");
        else
            std::snprintf(why, sizeof why, "the sequence's %d × %d is scaled to fit, with black bars, not cropped",
                          m_seqW, m_seqH);
        fixedField(ry, fsz, why);
    } else {
        std::snprintf(fsz, sizeof fsz, "%d × %d (the sequence's)", m_seqW, m_seqH);
        fixedField(ry, fsz, "written at the sequence's size");
    }
    ry += 40;
    label("Frame rate");
    char fr[64];
    std::snprintf(fr, sizeof fr, "%.3g fps (the sequence's)", m_fps);
    fixedField(ry, fr, "written at the sequence's rate");
    ry += 40;
    const Quality& q = kQualities[std::size_t(std::clamp(m_exportChoice["quality"], 0, 2))];
    const double mbps = q.mbpsAt1080 * double(m_seqW) * m_seqH / (1920.0 * 1080.0) * (m_exportChoice["format"] == 0 ? 1.0 : 0.6);
    // The format's own encoder decides whether the quality setting can do anything: OpenH264, the LGPL build's
    // software H.264, ignores it completely (measured: two qualities, the same file). Rather than draw a control that
    // changes nothing, the page says why in place.
    if (row && !row->qualityControl) {
        label("Quality");
        fixedField(ry, "fixed by the encoder", row->qualityReason);
        ry += 40;
    } else {
        char br[64];
        std::snprintf(br, sizeof br, "Constant quality (CRF %d) · about %.0f Mbps", q.crf, mbps);
        label("Bitrate");
        choiceField("exp:bitrate", {fx, ry, fw, 24}, presets.empty() ? std::vector<std::string>{} : std::vector<std::string>{br}, m_exportChoice["bitrate"]);
        ry += 28;
    }
    label("Encoding");
    choiceField("exp:encoding", {fx, ry, fw, 24}, {"Hardware (when there is one)", "Software"}, m_exportChoice["encoding"]);
    ry += 33;
    bool maxDepth = false;
    checkBox("exp:depth", lx + 12, ry, maxDepth, "Render at maximum depth", false);
    text("the render path is 8-bit: a video file cannot carry more", {lx + 12, ry + 18, sw - 40, 12}, 10.5f, C::textFaint);
    ry += 41;
    m_c->fillRect({sx, ry - 6, sw, 1}, T(C::barBorder));
    section("Audio");
    // Only the sound codings this container takes (the list's audioOptions): a container handed one it refuses
    // fails at write header, which is the failure this page exists to prevent.
    std::vector<std::string> audioLabels, audioCodecs;
    if (row)
        for (const auto& a : row->audioOptions) {
            audioLabels.push_back(a.label);
            audioCodecs.push_back(a.codec);
        }
    const bool hasSound = !audioLabels.empty();
    label("Format");
    if (hasSound) {
        m_exportChoice["aformat"] = std::clamp(m_exportChoice["aformat"], 0, int(audioLabels.size()) - 1);
        choiceField("exp:aformat", {fx, ry, fw, 24}, audioLabels, m_exportChoice["aformat"]);
        ry += 28;
    } else {
        fixedField(ry, "No sound in this format", "");
        ry += 40;
    }
    label("Sample rate");
    fixedField(ry, "48 kHz (the sequence's)", "written at the sequence's rate");
    ry += 40;
    label("Bitrate");
    // A lossless coding carries the samples themselves: a bit rate means nothing to it, so it is not offered.
    const std::string audioCodec = hasSound ? audioCodecs[std::size_t(m_exportChoice["aformat"])] : std::string();
    const bool lossy = audioCodec == "aac" || audioCodec == "libmp3lame" || audioCodec == "libopus" ||
                       audioCodec == "libvorbis";
    if (lossy) {
        choiceField("exp:abitrate", {fx, ry, fw, 24}, {"128 kbit/s", "192 kbit/s", "256 kbit/s", "320 kbit/s"},
                    m_exportChoice["abitrate"]);
        ry += 28;
    } else {
        fixedField(ry, "Lossless: no bit rate", "");
        ry += 40;
    }
    ry += 11;
    for (const char* s : {"Captions", "Effects", "Metadata", "General"}) {
        m_c->fillRect({sx, ry - 6, sw, 1}, T(C::barBorder));
        icon("chevron-right", {lx + 2, ry + 7, 10, 10}, C::textMuted);
        text(s, {sx + 27, ry + 4, 200, 14}, 12, C::textStrong, 600);
        ry += 39;
    }
    // Preview (the rest): range and scaling, the picture at the preview time, its scrub bar.
    const Rect pv{sx + sw, top, a.right() - sx - sw, a.bottom() - top};
    m_c->fillRect(pv, T(rgb(0x161616)));
    m_c->fillRect({pv.x, top + 40, pv.w, 1}, T(C::barBorder));
    text("Preview", {pv.x + 16, top + 12, 200, 16}, 13, C::textStrong, 600);
    text("Range", {pv.right() - 401, top + 13, 44, 14}, 12, C::textMuted);
    choiceField("exp:range", {pv.right() - 356, top + 8, 150, 24}, {"Entire source", "Source In/Out"}, m_exportChoice["range"]);
    text("Scaling", {pv.right() - 196, top + 13, 48, 14}, 12, C::textMuted);
    choiceField("exp:scaling", {pv.right() - 146, top + 8, 130, 24}, {"Scale to fit"}, m_exportChoice["scaling"]);
    const Rect picture{pv.x + 20, top + 60, pv.w - 40, pv.h - 60 - 65 - 46};
    m_c->fillRect(picture, T(C::pasteboard));
    {
        const double aspect = double(m_seqW) / std::max(1, m_seqH);
        float w = picture.w, h = float(w / aspect);
        if (h > picture.h) { h = picture.h; w = float(h * aspect); }
        m_c->fillRect({picture.x + (picture.w - w) / 2, picture.y + (picture.h - h) / 2, w, h}, T(C::black));
        if (!m_frame.empty() && m_frameIndex >= 0) m_c->drawImage(m_frame.data(), m_frameW, m_frameH, m_frameW * 4, picture);
    }
    const float by = pv.bottom() - 65 - 30;
    text(tc(m_position, m_fps), {pv.x + 20, by - 5, 80, 14}, 12, C::accent, 400, 0, true);
    const Rect bar{pv.x + 99, by, pv.w - 99 - 102, 3};
    m_c->fillRoundRect(bar, 2, T(C::sliderTrack));
    const float k = m_duration > 0 ? float(std::clamp(m_position / m_duration, 0.0, 1.0)) : 0;
    m_c->fillRect({bar.x, bar.y, bar.w * k, 3}, T(C::accent));
    text(tc(m_duration, m_fps), {pv.right() - 93, by - 5, 80, 14}, 12, C::textMuted, 400, 0, true);
    hit({bar.x, by - 8, bar.w, 19}, "exp:scrub", Cursor::Hand).down = [this, bar](const Mouse& m) {
        auto go = [this, bar](const Mouse& mm) { seek(std::clamp((mm.x - bar.x) / bar.w, 0.f, 1.f) * m_duration); };
        go(m);
        startDrag(go, nullptr, Cursor::Hand);
    };
    // Footer: estimated size, what is written, Export.
    const float fy = pv.bottom() - 65;
    m_c->fillRect({pv.x, fy, pv.w, 65}, T(C::bar));
    m_c->fillRect({pv.x, fy, pv.w, 1}, T(C::barBorder));
    const double range = m_exportChoice["range"] == 1 && m_in >= 0 && m_out > m_in ? m_out - m_in : m_duration;
    text("Estimated file size", {pv.x + 20, fy + 18, 120, 14}, 11.5f, C::textFaint);
    text(m_duration > 0 ? bytes((mbps + 0.32) * 1e6 / 8 * range) : "—", {pv.x + 20, fy + 33, 120, 16}, 13, C::textStrong);
    std::string outs;
    for (const auto& d : dests)
        if (d.available && m_exportFlags[d.key]) outs += (outs.empty() ? "" : " · ") + std::string(d.label);
    text("Outputs", {pv.x + 129, fy + 18, 80, 14}, 11.5f, C::textFaint);
    text(outs.empty() ? "Nothing chosen" : outs, {pv.x + 129, fy + 33, pv.w - 129 - 300, 16}, 13, C::textStrong);
    if (m_exporting) {
        const Rect prog{pv.right() - 280, fy + 28, 180, 6};
        m_c->fillRoundRect(prog, 3, T(C::sliderTrack));
        m_c->fillRoundRect({prog.x, prog.y, prog.w * float(m_exportProgress), 6}, 3, T(C::accent));
        text(std::to_string(int(m_exportProgress * 100)) + " %", {prog.right() + 8, fy + 24, 60, 14}, 12, C::text);
        return;
    }
    const Rect ex{pv.right() - 105, fy + 17, 85, 32};
    const bool can = m_duration > 0 && !outs.empty();
    m_c->fillRoundRect(ex, 16, T(can ? (hot("exp:go") ? rgb(0xF5B366) : C::accent) : C::control));
    text("Export", ex, 13, can ? C::onAccent : C::textOff, 600, 1);
    if (can) hit(ex, "exp:go").down = [this](const Mouse&) { exportFromPage(); };
}

void Editor::exportFromPage() {
    if (m_exporting || !m_project) return;
    // The format the page shows: the engine's list, filtered the same way the field filtered it.
    const auto& rows = exportRows();
    std::vector<const ExportRow*> offered;
    for (std::size_t gi = 0; gi < std::size(kGroupOrder); ++gi)
        for (const auto& r : rows)
            if (r.available && r.group == kGroupOrder[gi]) offered.push_back(&r);
    if (offered.empty()) {
        m_host.ask("Export", "This build has no export format it can write on this machine.", 1);
        return;
    }
    const ExportRow& f = *offered[std::size_t(std::clamp(m_exportChoice["format"], 0, int(offered.size()) - 1))];
    const Quality& q = kQualities[std::size_t(std::clamp(m_exportChoice["quality"], 0, 2))];
    const fs::path dir = u8p(m_exportText["location"]);
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string base = m_exportText["name"].empty() ? m_projectName : m_exportText["name"];
    if (m_exportFlags["thumb"]) {
        const std::string png = u8s(dir / (base + ".png"));
        if (qd_frame_export_image(m_project, m_seq, m_position, png.c_str(), 8) != 1)
            m_host.ask("Export", "The thumbnail was not written:\n" + std::string(qd_last_error()), 1);
    }
    if (!m_exportFlags["media"]) return;
    // An image sequence writes a folder of frames; every other format writes one file.
    const bool sequence = f.group == "sequence";
    const std::string path = sequence ? u8s(dir) : u8s(dir / (base + "." + f.extension));
    if (!sequence && fs::exists(u8p(path), ec) &&
        m_host.ask("Export", "\"" + u8s(u8p(path).filename()) + "\" is already there. Replace it?", 2) != 0)
        return;
    if (m_pb) qd_playback_pause(m_pb);
    m_exporting = true;
    m_exportProgress = 0;
    if (m_exportThread.joinable()) m_exportThread.join();
    const std::string id = f.id, name = base;
    const int crf = q.crf, hardware = m_exportChoice["encoding"] == 0 ? 1 : 0;
    // The sound the page shows: the coding the container takes, at the bit rate chosen.
    std::string audioCodec;
    for (const auto& r : rows) {
        if (r.id != id) continue;
        std::vector<std::string> codecs;
        for (const auto& a : r.audioOptions) codecs.push_back(a.codec);
        if (!codecs.empty())
            audioCodec = codecs[std::size_t(std::clamp(m_exportChoice["aformat"], 0, int(codecs.size()) - 1))];
    }
    static const int kBitrates[] = {128000, 192000, 256000, 320000};
    const int audioBitrate = kBitrates[std::size_t(std::clamp(m_exportChoice["abitrate"], 0, 3))];
    const bool inOut = m_exportChoice["range"] == 1 && m_in >= 0 && m_out > m_in;
    const double from = inOut ? m_in : 0.0;
    const double to = inOut ? m_out : 0.0;
    m_exportThread = std::thread([this, path, name, id, crf, hardware, from, to, audioCodec, audioBitrate] {
        struct Ctx { Editor* e; };
        Ctx ctx{this};
        char encoder[64] = {};
        qd_export_options o{};
        o.path = path.c_str();
        o.name = name.c_str();
        o.format = id.c_str();
        o.profile = "";
        o.crf = crf;
        o.hardware = hardware;
        o.allow_gpl = 0;
        o.from = from;
        o.to = to;
        o.start_number = 1;
        o.digits = 4;
        o.bit_depth = 0;
        o.audio_codec = audioCodec.c_str();
        o.audio_bitrate = audioBitrate;
        const int ok = qd_export_run(m_project, m_seq, &o, encoder, int(sizeof encoder),
                                     [](double p, void* user) {
                                         auto* e = static_cast<Ctx*>(user)->e;
                                         e->m_host.post([e, p] { e->m_exportProgress = p; e->m_host.invalidate(); });
                                     },
                                     &ctx);
        const std::string err = ok == 1 ? std::string() : std::string(qd_last_error());
        m_host.post([this, path, err] {
            if (m_exportThread.joinable()) m_exportThread.join();
            m_exporting = false;
            m_host.invalidate();
            logEvent(err.empty() ? "Export finished" : "Export failed", err.empty() ? u8s(u8p(path).filename()) : err);
            if (!err.empty()) m_host.ask("Export", "The export failed:\n" + err, 1);
            else if (m_host.ask("Export", "Exported:\n" + path + "\n\nShow it in its folder?", 2, {"Show", "Close"}) == 0) m_host.reveal(path);
        });
    });
}

// A sequence the size of the first picture, the files one after another (Import page, device check).
void Editor::sequenceFromFiles(const std::vector<std::string>& paths, const std::string& name) {
    int w = 1920, h = 1080, num = 25, den = 1;
    for (const auto& p : paths) {
        qd_media_info info{};
        if (qd_media_probe(p.c_str(), &info) == 1 && info.has_video && info.width > 0) {
            w = info.width;
            h = info.height;
            if (info.fps > 0) { num = int(std::lround(info.fps * 1000)); den = 1000; }
            break;
        }
    }
    createSequence(name, w, h, num, den);
    qd_id v = 0, a = 0;
    for (const auto& t : m_tracks) {
        if (t.video && !v) v = t.id;
        if (!t.video && !a) a = t.id;
    }
    double at = 0;
    for (const auto& p : paths) {
        qd_media_info info{};
        if (qd_media_probe(p.c_str(), &info) != 1) continue;
        // a still lasts Preferences › Timeline › Still image (default 5 s)
        const double len = info.duration > 0 ? info.duration : std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str()));
        qd_id ids[8];
        qd_edit_overwrite(m_project, m_seq, p.c_str(), 0, len, at, info.has_video ? v : 0, info.has_audio ? a : 0, ids, 8);
        at += len;
    }
}

}  // namespace fd
