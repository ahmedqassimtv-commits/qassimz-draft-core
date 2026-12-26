// FilmDraft Pro 2027 - the Import and Export pages of the header's mode tabs (boards Import and Export): Import
// browses this computer and brings the chosen files into the project (with a bin, a sequence, proxies); Export
// writes the sequence with the chosen format, size and quality, with its preview and the estimated file size.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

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
// The presets: a rate for 1080p at 30 frames, which follows the size and the rate of the sequence (adaptive), and a size
// of its own where the name says one. crf: what the same preset asks of a format that is coded by quality.
struct Preset { const char* label; double target, most; int height, crf; };
const Preset kPresets[] = {{"Match Source - Adaptive High Bitrate", 10, 12, 0, 18}, {"Match Source - Adaptive Medium Bitrate", 5, 6, 0, 22},
                           {"Match Source - Adaptive Low Bitrate", 2.5, 3, 0, 26},  {"High Quality 2160p 4K", 10, 12, 2160, 18},
                           {"High Quality 1080p HD", 16, 20, 1080, 16},             {"High Quality 720p HD", 16, 20, 720, 16},                {"High Quality 480p SD", 4, 5, 480, 18},
                           {"YouTube 2160p 4K Ultra HD", 40, 48, 2160, 18},          {"YouTube 1440p QHD", 16, 20, 1440, 18},
                           {"YouTube 1080p Full HD", 8, 10, 1080, 19},               {"YouTube 720p HD", 5, 6, 720, 20},
                           {"YouTube 480p SD", 2.5, 3, 480, 22}};
const int kSampleRates[] = {48000, 44100, 32000}, kAudioKbps[] = {320, 256, 192, 160, 128, 96};
const char* const kProfiles[] = {"high", "main", "baseline"};
// Even sizes no larger than the sequence, with its proportions: what the renderer makes without inventing pixels.
std::vector<int> exportWidths(int w, int h) {
    std::vector<int> out{w};
    for (const int lines : {2160, 1440, 1080, 720, 540, 480, 360}) {
        const double wide = double(w) * lines / std::max(1, h);
        if (lines < h && std::fabs(wide - std::lround(wide)) < 1e-6 && std::lround(wide) % 2 == 0) out.push_back(int(std::lround(wide)));
    }
    return out;
}
// The four groups the list is shown in, in this order.
const char* const kGroupOrder[] = {"video", "audio", "sequence", "still"};
const char* const kGroupNames[] = {"Video", "Audio only", "Image sequence", "Still image"};
}  // namespace

void Editor::toggleSwitch(const std::string& id, float x, float y, bool& value, bool enabled) {
    switchMark(id, {x + 26 - kSmall.switchWidth, y, kSmall.switchWidth, kSmall.switchHeight}, value, enabled);  // its end stays where it was
    if (!enabled) return;
    auto& h = hit({x - 2, y - 3, 30, 20}, id, Cursor::Hand);
    h.gives = true;
    h.down = [&value](const Mouse&) { value = !value; };
}

void Editor::askProbe(const std::string& path) {
    {
        std::lock_guard lock(m_thumbMutex);
        if (m_probe[path].done || m_probeAsked.count(path)) return;
        m_probeAsked.insert(path);
    }
    m_background.run([this, path] {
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
void Editor::readImportPlaces() {
    if (m_placesAsked) return;
    m_placesAsked = true;
    const fs::path home = u8p(m_host.settingsDir()).parent_path().parent_path().parent_path();
    std::vector<std::pair<std::string, std::string>> all{{"Home", u8s(home)}, {"Desktop", u8s(home / "Desktop")},
                                                         {"Documents", m_host.documentsDir()}, {"Videos", u8s(home / "Videos")},
                                                         {"Downloads", u8s(home / "Downloads")}};
#ifdef _WIN32
    for (char d = 'C'; d <= 'Z'; ++d) all.push_back({std::string(1, d) + ":\\", std::string(1, d) + ":\\"});
#endif
    m_background.run([this, all = std::move(all)]() mutable {
        std::erase_if(all, [](const auto& place) {
            std::error_code ec;
            return !fs::is_directory(u8p(place.second), ec);
        });
        m_host.post([this, all = std::move(all)]() mutable {
            m_places = std::move(all);
            m_host.invalidate();
        });
    });
}

void Editor::readImportFolder() {
    const auto now = std::chrono::steady_clock::now();
    const bool same = m_folder.path == m_importDir;
    // Read again now and then while the page is up, so a file copied into the folder shows.
    if (same && (!m_folder.ready || now - m_folder.asked < std::chrono::seconds(3))) return;
    if (!same) m_folder = Folder{m_importDir, false, {}, {}, now};
    m_folder.asked = now;
    m_background.run([this, dir = m_importDir] {
        Folder made{dir, true, {}, {}, {}};
        std::error_code ec;
        for (fs::directory_iterator it(u8p(dir), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = u8s(it->path().filename());
            if (name.empty() || name[0] == '.' || name[0] == '$') continue;
            std::error_code e2;
            if (it->is_directory(e2)) made.folders.push_back({u8s(it->path()), name, 0});
            else if (isMedia(it->path())) made.files.push_back({u8s(it->path()), name, double(it->file_size(e2))});
            if (made.folders.size() + made.files.size() > 3000) break;
        }
        std::ranges::sort(made.folders, {}, &Folder::File::name);
        std::ranges::sort(made.files, {}, &Folder::File::name);
        m_host.post([this, made = std::move(made)]() mutable {
            if (made.path != m_importDir) return;  // the person has gone on to another
            made.asked = std::chrono::steady_clock::now();
            m_folder = std::move(made);
            m_host.invalidate();
        });
    });
}

void Editor::paintImportPage(const Rect& a) {
    const float top = a.y;
    // Locations (220): this computer's usual folders and drives.
    m_c->fillRect({0, top, 220, a.bottom() - top}, T(C::bar));
    m_c->fillRect({219, top, 1, a.bottom() - top}, T(C::barBorder));
    text("LOCATIONS", {18, top + 15, 190, 13}, 11, C::textFaint, 600);
    readImportPlaces();
    if (m_importDir.empty()) m_importDir = u8s(u8p(m_host.settingsDir()).parent_path().parent_path().parent_path() / "Videos");
    float y = top + 40;
    for (const auto& [label, path] : m_places) {
        const bool on = m_importDir == path;
        const std::string id = "imp:loc:" + path;
        if (on) m_c->fillRoundRect({8, y, 203, 28}, 4, T(C::control));
        else hoverGround(id, {8, y, 203, 28}, 4, C::hoverFill);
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
        text(name, {bx, top + 14, w + 2, 16}, 13, last ? Ink(C::textStrong) : lit(id, C::textStrong, C::textMuted), last ? 600 : 400);
        hit({bx - 2, top + 8, w + 6, 28}, id).down = [this, target](const Mouse&) { m_importDir = target; m_importScroll = 0; };
        bx += w + 22;
    }
    searchField("imp:search", {mid.right() - 300, top + 10, 220, 24}, m_importSearch, "Search this folder");
    iconButton("imp:view", "grid", {mid.right() - 70, top + 9, 26, 26}, 14, C::text, nullptr, true, C::control);
    readImportFolder();
    // The search field narrows the folder to the names that hold its words.
    const auto shows = [this](const Folder::File& f) {
        const auto same = [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); };
        return m_importSearch.empty() || !std::ranges::search(f.name, m_importSearch, same).empty();
    };
    const Rect grid{mid.x, top + 45, mid.w, mid.h - 45 - 97};
    m_c->pushClip(grid);
    const float tw = 206, th = 116, sx = 221, sy = 154;
    const int cols = std::max(1, int((grid.w - 16) / sx));
    int i = 0;
    auto cell = [&](int k) { return Rect{grid.x + 16 + float(k % cols) * sx, grid.y + 22 + float(k / cols) * sy - m_importScroll, tw, th}; };
    for (const Folder::File& d : m_folder.folders) {
        if (!shows(d)) continue;
        const Rect r = cell(i++);
        if (r.bottom() < grid.y || r.y > grid.bottom()) continue;
        const std::string target = d.path, id = "imp:dir:" + target;
        m_c->fillRoundRect(r, 6, T(lit(id, C::control, C::bar)));
        icon("folder", {r.x + r.w / 2 - 18, r.y + r.h / 2 - 18, 36, 36}, C::textMuted);
        text(d.name, {r.x, r.bottom() + 9, r.w, 14}, 12, C::text);
        hit({r.x, r.y, r.w, r.h + 26}, id).dbl = [this, target](const Mouse&) { m_importDir = target; m_importScroll = 0; };
    }
    for (const Folder::File& f : m_folder.files) {
        if (!shows(f)) continue;
        const Rect r = cell(i++);
        if (r.bottom() < grid.y || r.y > grid.bottom()) continue;
        const std::string path = f.path, id = "imp:file:" + path;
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
        text(f.name, {r.x, r.bottom() + 9, r.w, 14}, 12, C::text);
        auto& h = hit({r.x, r.y, r.w, r.h + 26}, id);
        h.down = [this, path, size = f.size](const Mouse&) {
            if (m_importChosen.erase(path) == 0) m_importChosen.insert(path), m_importSizes[path] = size;
        };
    }
    if (i == 0) text(m_folder.ready ? "No media in this folder" : "Loading…", {grid.x, grid.y + 60, grid.w, 16}, 12, C::textOff, 400, 1);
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
        if (const auto it = m_importSizes.find(p); it != m_importSizes.end()) size += it->second;
    }
    text(std::to_string(m_importChosen.size()) + " selected", {mid.x + 16, fy + 32, 120, 16}, 13, C::textStrong, 600);
    text(minsec(total) + " total · " + bytes(size), {mid.x + 16, fy + 51, 130, 14}, 11.5f, C::textFaint);
    float sx2 = mid.x + 146;
    int shown = 0;
    for (const auto& p : m_importChosen) {
        if (shown++ >= 6 || sx2 + 76 > mid.right() - 190) break;
        const Rect r{sx2, fy + 28, 76, 43};
        std::lock_guard lock(m_thumbMutex);
        const Thumb& t = m_thumbs[p];
        if (!t.px.empty()) m_c->drawImage(t.px.data(), t.w, t.h, t.w * 4, r);
        m_c->strokeRoundRect(r, 4, 1, T(C::divider));
        sx2 += 84;
    }
    const Rect create{mid.right() - 98, fy + 33, 82, 32};
    const bool can = !m_importChosen.empty();
    m_c->fillRoundRect(create, 16, T(can ? (lit("imp:create", rgb(0xF5B366), C::accent)) : C::control));
    text("Create", create, 13, can ? C::onAccent : C::textOff, 600, 1);
    const Rect skip{create.x - 74, create.y, 66, 32};  // on to the edit without files
    m_c->strokeRoundRect(skip, 16, 1.5f, T(lit("imp:skip", C::textStrong, C::textMuted)));
    text("Skip", skip, 13, C::textStrong, 600, 1);
    hit(skip, "imp:skip").down = [this](const Mouse&) {
        m_mode = "edit";
        m_host.invalidate();
    };
    if (can) hit(create, "imp:create").down = [this](const Mouse&) { importChosen(); };
    // Right: the project, then the import settings.
    float ry = top + 17;
    text("PROJECT", {rx + 17, ry, 200, 13}, 11, C::textFaint, 600);
    ry += 24;
    text("Name", {rx + 17, ry, 70, 14}, 12, C::textMuted);
    std::string pname = m_project ? m_projectName : "Untitled";
    fieldBox("imp:", {rx + 95, ry - 5, 209, 24}, false);
    text(pname, {rx + 105, ry, 189, 14}, 12, C::text);
    ry += 28;
    text("Location", {rx + 17, ry, 70, 14}, 12, C::textMuted);
    fieldBox("imp:", {rx + 95, ry - 5, 209, 24}, false);
    text(m_projectPath.empty() ? std::string("Not saved yet") : u8s(u8p(m_projectPath).parent_path()), {rx + 105, ry, 189, 14}, 12,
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
                r.codec = f.at("codec").asString();
                r.reason = f.at("reason").asString();
                r.available = f.at("available").asBool();
                r.hardware = f.at("hardware").asBool();
                r.qualityControl = f.at("qualityControl").asBool();
                r.qualityReason = f.at("qualityReason").asString();
                r.gpuQuality = f.at("gpuQuality").asBool();
                for (const auto& a : f.at("audioOptions").asArray()) r.audioOptions.push_back({a.at("codec").asString(), a.at("label").asString(), a.at("surround").asBool(), a.at("multichannel").asBool()});
                rows.push_back(std::move(r));
            }
        }
    }
    return rows;
}

// The formats this machine can write, by name as an editor looks for them: the plain name is the usual file, and one that
// comes in several containers says which. The page and the export take the same list, so they mean the same row.
static std::string formatName(const std::string& id, const std::string& label) {
    static const std::map<std::string, std::string> names{
        {"h264-mp4", "H.264"},              {"h264-mov", "H.264 QuickTime"},   {"h264-mkv", "H.264 Matroska"}, {"h264-ts", "H.264 MPEG-TS"},
        {"h264-m4v", "H.264 M4V"},          {"h264-avi", "H.264 AVI"},         {"hevc-mp4", "HEVC (H.265)"},   {"hevc-mkv", "HEVC (H.265) Matroska"},
        {"av1-mp4", "AV1"},                 {"av1-mkv", "AV1 Matroska"},       {"av1-webm", "AV1 WebM"},       {"vp9-webm", "VP9 WebM"},
        {"vp9-mkv", "VP9 Matroska"},        {"prores-mov", "QuickTime ProRes 422"}, {"dnxhr-mxf", "DNxHR MXF"}, {"dnxhr-mov", "QuickTime DNxHR"},
        {"cineform-mov", "QuickTime CineForm"}, {"mpeg4-avi", "AVI MPEG-4"},   {"gif", "Animated GIF"},        {"apng", "Animated PNG"},
        {"mp3", "MP3"},                     {"wav", "Waveform Audio"},         {"m4a", "AAC Audio"},           {"flac", "FLAC"},
        {"opus", "Opus"},                   {"aiff", "AIFF"},                  {"png", "PNG"},                 {"tiff", "TIFF"},
        {"jpeg", "JPEG"},                   {"exr", "OpenEXR"},                {"still-png", "PNG, one frame"}, {"still-jpeg", "JPEG, one frame"},
        {"still-tiff", "TIFF, one frame"},  {"still-exr", "OpenEXR, one frame"}, {"still-webp", "WebP, one frame"}, {"still-psd", "Photoshop, one frame"}};
    const auto it = names.find(id);
    return it != names.end() ? it->second : label;
}
std::vector<const Editor::ExportRow*> Editor::exportOffered() {
    std::vector<const ExportRow*> out;
    for (const auto& r : exportRows())
        if (r.available) out.push_back(&r);
    std::ranges::sort(out, [](const std::string& a, const std::string& b) {
        return std::ranges::lexicographical_compare(a, b, [](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
    }, [](const ExportRow* r) { return formatName(r->id, r->label); });
    if (!m_exportChoice.count("format")) {
        const auto usual = std::ranges::find(out, "h264-mp4", &ExportRow::id);
        m_exportChoice["format"] = usual == out.end() ? 0 : int(usual - out.begin());
    }
    return out;
}

constexpr const char* kPresetChoices[] = {"size", "rate", "encoding", "profile", "aformat", "abitrate", "arate", "channels", "fps", "level", "interp", "scaling", "coding", "captions", "transparency"};
constexpr const char* kPresetNumbers[] = {"target", "most", "distance"};
constexpr const char* kPresetFlags[] = {"keys", "picture", "sound", "previews", "import", "useproxies", "alpha", "follow:size", "follow:profile", "follow:fps", "follow:level"};
// Frames of their own, for a file that is not of the sequence's shape.
struct Frame { const char* name; int w, h; };
constexpr Frame kFrames[] = {{"4K UHD (3840 x 2160)", 3840, 2160}, {"QHD (2560 x 1440)", 2560, 1440}, {"Full HD (1920 x 1080)", 1920, 1080}, {"HD (1280 x 720)", 1280, 720}, {"SD (854 x 480)", 854, 480},
                             {"Vertical HD (1080 x 1920)", 1080, 1920}, {"Portrait 4:5 (1080 x 1350)", 1080, 1350}, {"Square HD (1080 x 1080)", 1080, 1080}, {"Custom", 0, 0}};
struct Rate { const char* name; int num, den; };
constexpr Rate kFps[] = {{"23.976", 24000, 1001}, {"24", 24, 1}, {"25", 25, 1}, {"29.97", 30000, 1001}, {"30", 30, 1}, {"50", 50, 1}, {"59.94", 60000, 1001}, {"60", 60, 1}};
constexpr const char* kLevels[] = {"3.0", "3.1", "3.2", "4.0", "4.1", "4.2", "5.0", "5.1", "5.2"};
struct Coding { const char* name; const char* profile; };
constexpr Coding kProRes[] = {{"Apple ProRes 422 HQ", "hq"}, {"Apple ProRes 422", "standard"}, {"Apple ProRes 422 LT", "lt"}, {"Apple ProRes 422 Proxy", "proxy"}, {"Apple ProRes 4444", "4444"}, {"Apple ProRes 4444 XQ", "4444xq"}};
// The codings that hold what is see-through: the same ones as in the engine (FFmpegHw.cpp, encoderInputFormat).
bool seeThrough(const std::string& codec, int coding) {
    if (codec == "prores_ks") return std::string_view(kProRes[std::size_t(std::clamp(coding, 0, int(std::size(kProRes)) - 1))].profile).starts_with("4444");
    return codec == "gif" || codec == "apng" || codec == "cfhd" || codec == "vp9" || codec == "libvpx-vp9";
}
constexpr Coding kDnx[] = {{"DNxHR HQ", "dnxhr_hq"}, {"DNxHR HQX", "dnxhr_hqx"}, {"DNxHR SQ", "dnxhr_sq"}, {"DNxHR LB", "dnxhr_lb"}, {"DNxHR 444", "dnxhr_444"}};
struct Service { const char* key; const char* page; };
constexpr Service kServices[] = {{"to:behance", "https://www.behance.net/portfolio/editor"}, {"to:facebook", "https://www.facebook.com/"},
                                 {"to:vimeo", "https://vimeo.com/upload"}, {"to:x", "https://x.com/compose/post"}, {"to:youtube", "https://www.youtube.com/upload"}};

// A person's own presets: what the page's fields held when they were saved, kept beside the preferences.
std::vector<Json>& Editor::exportPresets() {
    if (!m_exportPresets) {
        m_exportPresets.emplace();
        std::ifstream in(u8p(m_host.settingsDir()) / "Export Presets.json", std::ios::binary);
        const std::string saved((std::istreambuf_iterator<char>(in)), {});
        if (auto all = Json::parse(saved); all && all.value().isArray())
            for (const Json& p : all.value().asArray())
                if (p.isObject() && p.at("name").isString()) m_exportPresets->push_back(p);
    }
    return *m_exportPresets;
}
void Editor::writeExportPresets() {
    Json all = Json::array();
    for (const Json& p : exportPresets()) all.push(p);
    writeOwned(u8p(m_host.settingsDir()) / "Export Presets.json", all.dump(1), "the export presets");
}
void Editor::saveExportPreset(const std::string& name) {
    if (name.empty()) return;
    const auto offered = exportOffered();
    Json p = Json::object();
    p["name"] = name;
    if (!offered.empty()) p["format"] = offered[std::size_t(std::clamp(m_exportChoice["format"], 0, int(offered.size()) - 1))]->id;
    for (const char* key : kPresetChoices) p[key] = m_exportChoice[key];
    for (const char* key : kPresetNumbers) p[key] = m_exportNumber[key];
    for (const char* key : kPresetFlags) p[key] = m_exportFlags[key];
    auto& all = exportPresets();
    const auto same = std::ranges::find_if(all, [&](const Json& q) { return q.at("name").asString() == name; });
    m_exportChoice["preset"] = int(std::size(kPresets)) + int(same - all.begin());
    if (same == all.end()) all.push_back(std::move(p));
    else *same = std::move(p);
    writeExportPresets();
}

// The preset's numbers for this sequence, put in the fields; after that they are the person's to change.
void Editor::applyExportPreset() {
    if (const int own = m_exportChoice["preset"] - int(std::size(kPresets)); own >= 0 && own < int(exportPresets().size())) {
        const Json& p = exportPresets()[std::size_t(own)];
        const auto offered = exportOffered();
        const auto format = std::ranges::find(offered, p.at("format").asString(), &ExportRow::id);
        if (format != offered.end()) m_exportLastFormat = (*format)->id, m_exportChoice["format"] = int(format - offered.begin());
        for (const char* key : kPresetChoices) m_exportChoice[key] = std::max(0, int(p.at(key).asNumber(0)));
        for (const char* key : kPresetNumbers) m_exportNumber[key] = p.at(key).asNumber(m_exportNumber[key]);
        for (const char* key : kPresetFlags) m_exportFlags[key] = p.at(key).asBool(false);
        m_exportSize = {m_seqW, m_seqH};
        return;
    }
    const Preset& p = kPresets[std::size_t(std::clamp(m_exportChoice["preset"], 0, int(std::size(kPresets)) - 1))];
    const std::vector<int> widths = exportWidths(m_seqW, m_seqH);
    int width = m_seqW;
    for (const int w : widths)
        if (p.height && std::lround(double(w) * m_seqH / m_seqW) == p.height) width = w;
    m_exportChoice["size"] = int(std::find(widths.begin(), widths.end(), width) - widths.begin());
    const double lines = double(width) * m_seqH / m_seqW, load = double(width) * lines / (1920.0 * 1080.0) * std::max(1.0, m_fps / 30.0);
    // A preset with a size is for that size already, except for 4K, which carries the adaptive rate.
    const double k = p.height && p.height < 2160 ? 1.0 : std::max(0.1, load);
    m_exportNumber["target"] = std::clamp(std::round(p.target * k * 10) / 10, 0.2, 240.0);
    m_exportNumber["most"] = std::clamp(std::round(p.most * k * 10) / 10, 0.2, 240.0);
    m_exportFlags["follow:size"] = m_exportChoice["size"] == 0;
    m_exportChoice["rate"] = 1;  // VBR, 1 pass
    m_exportFlags["keys"] = false;
    m_exportSize = {m_seqW, m_seqH};
}

// ---------------------------------------------------------------- the Preset Manager: all of them, found by name, with a star
void Editor::openPresetManager() {
    Dialog d;
    d.kind = "preset-manager";
    d.w = 560;
    d.h = 470;
    d.choice["chosen"] = m_exportChoice["preset"];
    d.text["search"] = "";
    m_presetScroll = 0;
    m_dialog = d;
    m_host.invalidate();
}

void Editor::paintPresetManager(const Rect& card) {
    Dialog& d = *m_dialog;
    dialogFrame(card, "Preset Manager");
    textField("dlg:search", {card.x + 16, card.y + 52, card.w - 190, 24}, d.text["search"], "Search");
    checkBox("dlg:stars", card.right() - 160, card.y + 58, d.flag["stars"], "Only favorites");
    const int own = int(std::size(kPresets));
    const auto lower = [](std::string v) {
        std::ranges::transform(v, v.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return v;
    };
    struct Row { int at; std::string name, format, summary; };
    std::vector<Row> rows;
    for (int i = 0; i < own + int(exportPresets().size()); ++i) {
        Row r{i, "", "H.264", ""};
        char what[64];
        if (i < own) {
            r.name = kPresets[i].label;
            std::snprintf(what, sizeof what, "%s, VBR %.4g / %.4g Mbps", kPresets[i].height ? (std::to_string(kPresets[i].height) + "p").c_str() : "Match Source", kPresets[i].target, kPresets[i].most);
        } else {
            const Json& p = exportPresets()[std::size_t(i - own)];
            r.name = p.at("name").asString();
            r.format = formatName(p.at("format").asString(), p.at("format").asString());
            std::snprintf(what, sizeof what, "%.4g / %.4g Mbps", p.at("target").asNumber(), p.at("most").asNumber());
        }
        r.summary = what;
        const std::string words = lower(d.text["search"]);
        if (!words.empty() && lower(r.name + " " + r.format).find(words) == std::string::npos) continue;
        if (d.flag["stars"] && !prefBool("Export presets", "star:" + r.name, false)) continue;
        rows.push_back(std::move(r));
    }
    const Rect list{card.x + 16, card.y + 88, card.w - 32, card.h - 88 - 100};
    m_c->fillRoundRect(list, 4, T(C::field));
    m_presetScroll = std::clamp(m_presetScroll, 0.f, std::max(0.f, float(rows.size()) * 30 - list.h));
    hit(list, "pm:list").wheel = [this](float n, unsigned) { m_presetScroll -= n * 60; };
    m_c->pushClip(list);
    const std::size_t first = m_nextHits.size();
    const auto use = [this] {
        m_exportChoice["preset"] = m_dialog->choice["chosen"];
        applyExportPreset();
        m_dialog.reset();
        m_editId.clear();
        m_editText = nullptr;
    };
    std::string summary;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i];
        const Rect line{list.x, list.y + float(i) * 30 - m_presetScroll, list.w, 30};
        if (r.at == d.choice["chosen"]) summary = r.format + " · " + r.summary;
        if (line.bottom() < list.y || line.y > list.bottom()) continue;
        const std::string id = "pm:row:" + std::to_string(r.at), star = "pm:star:" + std::to_string(r.at);
        if (r.at == d.choice["chosen"]) m_c->fillRect(line, T(C::controlRaised));
        else hoverGround(id, line, 0, C::hoverFill);
        text(r.name, {line.x + 40, line.y + 8, line.w * 0.56f, 15}, 12, C::textStrong);
        text(r.format, {line.x + line.w * 0.68f, line.y + 8, line.w * 0.32f - 10, 15}, 12, C::textMuted);
        auto& h = hit(line, id, Cursor::Hand);
        h.down = [this, at = r.at](const Mouse&) { m_dialog->choice["chosen"] = at; };
        h.dbl = [use, this, at = r.at](const Mouse&) { m_dialog->choice["chosen"] = at, use(); };
        h.wheel = [this](float n, unsigned) { m_presetScroll -= n * 60; };
        const std::string key = "star:" + r.name;
        const bool on = prefBool("Export presets", key, false);
        icon(on ? "star-filled" : "star", {line.x + 12, line.y + 7, 16, 16}, on ? C::accent : C::textFaint);
        hit({line.x + 6, line.y + 3, 26, 24}, star, Cursor::Hand).down = [this, key, on](const Mouse&) {
            m_prefs[prefKey("Export presets", key)] = !on;
            savePrefs();
        };
    }
    m_c->popClip();
    clipHits(first, list);
    if (rows.empty()) text("Nothing matches", {list.x, list.y + 40, list.w, 14}, 12, C::textOff, 400, 1);
    text("Summary:", {card.x + 16, card.bottom() - 86, 80, 14}, 12, C::textMuted);
    text(summary, {card.x + 26 + measure("Summary:", 12), card.bottom() - 86, card.w - 120, 14}, 12, C::text);
    d.primary = use;
    const float by = card.bottom() - 37, ow = buttonWidth("OK", 53, 700), cw = buttonWidth("Cancel", 59, 700);
    dialogButton("dlg:cancel", {card.right() - 16 - cw, by, cw, 24}, "Cancel", false, [this] { m_dialog.reset(); m_editId.clear(); m_editText = nullptr; });
    dialogButton("dlg:ok", {card.right() - 24 - cw - ow, by, ow, 24}, "OK", true, use);
}

void Editor::paintExportPage(const Rect& a) {
    // The page as an editor knows it: where it goes on the left, how it is written in the middle, what it looks like and
    // what comes of it on the right, and the one button that writes it under all three. Sizes: docs/UI_SIZES.md, Export.
    constexpr float kRow = 40, kFoot = 62, kHead = 48;
    const float top = a.y, foot = a.bottom() - kFoot;
    const float destW = std::clamp(a.w * 0.196f, 210.f, 306.f), sx = destW, sw = std::clamp(a.w * 0.309f, 360.f, 480.f);
    m_c->fillRect({0, top, a.right(), a.bottom() - top}, T(C::bar));
    m_c->fillRect({destW - 1, top, 2, foot - top}, gutter());
    m_c->fillRect({sx + sw - 1, top, 2, foot - top}, gutter());
    m_c->fillRect({0, foot, a.right(), 2}, gutter());
    m_c->fillRect({0, top + kHead, destW - 1, 2}, gutter());
    const float from = 18 + measure("Source:", 13) + 12;
    text("Source:", {18, top + 17, 60, 16}, 13, C::textStrong);
    icon("sequence-color", {from, top + 16, 18, 18}, C::text);
    text(m_seqName, {from + 27, top + 17, S::fit(destW - from - 37), 16}, 13, C::text);
    text("Destinations", {18, top + 64, 200, 16}, 13, C::textStrong);
    const auto more = [&](const char* id, float x, float my, const char* tip, std::function<void(float, float)> open) {
        iconButton(id, "more", {x, my, 26, 22}, 18, C::textMuted, [open, x, my] { open(x, my + 24); });
        m_nextHits.back().tip = tip;
    };
    const auto entry = [](const char* label, const char* command, bool enabled = true) {
        MenuItem it;
        it.label = label;
        it.command = command;
        it.enabled = enabled;
        if (!enabled) it.reason = "The presets that come with the program stay.";
        return it;
    };
    more("exp:more:dest", destW - 54, top + 63, "Destinations", [this, entry](float x, float my) {
        const std::string c = menu({entry("Show all groups", "show"), entry("Turn all off", "off")}, x, my);
        for (auto& [key, on] : m_exportFlags) {
            if (c == "show" && key.starts_with("shut:dest:")) on = false;
            if (c == "off" && (key == "media" || key == "thumb" || key == "shorts" || key == "stems" || key == "captions" || key.starts_with("to:"))) on = false;
        }
    });
    struct Dest { const char* label; const char* icon; const char* key; bool available; };
    struct Kind { const char* title; const char* key; std::vector<Dest> dests; };
    // A service is given the file by the person: once it is written, its folder opens and so does the service's own upload
    // page. Nothing is signed in to from here.
    const Kind kinds[] = {{"", "", {{"Media File", "file-out", "media", true}}},
                          {"PUBLISH", "publish", {{"Behance", "service-behance", "to:behance", true}, {"Facebook", "service-facebook", "to:facebook", true},
                                                  {"Vimeo", "service-vimeo", "to:vimeo", true}, {"X", "service-x", "to:x", true},
                                                  {"YouTube", "service-youtube", "to:youtube", true}}},
                          {"CLOUD", "cloud", {{"FTP", "file-up", "ftp", false}}},
                          {"ALSO WRITE", "also", {{"Thumbnail image", "image", "thumb", true}, {"Shorts · 9:16 version", "reframe", "shorts", true},
                                                  {"Audio stems", "wave-audio", "stems", true}, {"Captions file", "captions", "captions", true},
                                                  {"Share for review", "review", "review", false}}}};
    for (const char* on : {"media", "sound", "picture"})
        if (!m_exportFlags.count(on)) m_exportFlags[on] = true;
    std::vector<Dest> dests;
    float y = top + 97;
    for (const Kind& kind : kinds) {
        bool open = true;
        if (*kind.title) {
            const std::string flag = std::string("shut:dest:") + kind.key;
            open = !m_exportFlags[flag];
            chevron(flag, open, {33, y + 9, 14, 14}, C::textMuted);
            text(kind.title, {56, y + 10, destW - 70, 14}, 11.5f, C::textMuted);
            hit({18, y + 4, destW - 32, 26}, std::string("exp:kind:") + kind.key, Cursor::Hand).down = [this, flag](const Mouse&) { m_exportFlags[flag] = !m_exportFlags[flag]; };
            y += 39;
        }
        for (const Dest& d : kind.dests) {
            dests.push_back(d);
            if (!open) continue;
            const std::string id = std::string("exp:dest:") + d.key;
            const bool on = m_exportFlags[d.key];
            const Rect line{18, y, destW - 32, 32};
            if (std::string_view(d.key) == "media" || (d.available && hot(id))) m_c->fillRoundRect(line, 4, T(C::control));
            icon(d.icon, {35, y + 7, 18, 18}, d.available ? C::text : C::textOff);
            text(d.label, {68, y + 8, destW - 68 - 60, 16}, 13, d.available ? (on ? C::textStrong : C::text) : C::textOff);
            toggleSwitch(id, destW - 55, y + 9, m_exportFlags[d.key], d.available);
            if (d.available && std::string_view(d.key).starts_with("to:")) {
                auto& h = m_nextHits.back();
                h.tip = d.label;
            }
            if (std::string_view(d.key) == "ftp") {
                auto& h = hit({destW - 57, y + 6, 30, 20}, id, Cursor::Arrow);
                h.tip = d.label;
                h.tipWhy = "Sending to a server is not in this program yet.";
            }
            if (std::string_view(d.key) == "media")
                more("exp:more:media", destW - 91, y + 5, "Media File", [this, entry](float x, float my) {
                    const std::string c = menu({entry("Choose Location…", "where"), entry("Show in Folder", "show")}, x, my);
                    if (c == "show") m_host.reveal(m_exportText["location"]);
                    if (c != "where") return;
                    if (const std::string f = m_host.chooseFolder("Export location", m_exportText["location"]); !f.empty()) m_exportText["location"] = f;
                });
            y += 36;
        }
        y += 6;
    }
    // Settings.
    text("Settings:", {sx + 16, top + 17, 80, 16}, 13, C::textStrong);
    const float named = sx + 16 + measure("Settings:", 13) + 13;
    icon("file-out", {named, top + 16, 18, 18}, C::textStrong);
    text("Media File", {named + 27, top + 17, 200, 16}, 13, C::text);
    if (m_exportText["name"].empty()) m_exportText["name"] = m_projectName;
    if (m_exportText["location"].empty())
        m_exportText["location"] = m_projectPath.empty() ? u8s(u8p(m_host.documentsDir()) / "FilmDraft Pro" / "Exports")
                                                         : u8s(u8p(m_projectPath).parent_path() / "Exports");
    const float lx = sx + 35, fx = sx + sw * 0.27f, fw = sw - (fx - sx) - 56;
    float ry = top + 62;
    auto label = [&](const char* s) { text(s, {lx, ry + 6, fx - lx - 4, 14}, 12, C::text); };
    label("File Name");
    textField("exp:name", {fx, ry - 2, fw, 31}, m_exportText["name"]);
    ry += 42;
    label("Location");
    {  // the folder as a link: a press chooses another one
        const std::string where = m_exportText["location"];
        const float w = std::min(measure(where, 12), fw);
        const Rect link{fx, ry + 5, w, 16};
        text(where, link, 12, lit("exp:browse", C::textStrong, C::accent));
        m_c->fillRect({fx, ry + 20, w, 1}, T(lit("exp:browse", C::textStrong, C::accent)));
        auto& h = hit({fx - 2, ry, w + 4, 26}, "exp:browse", Cursor::Hand);
        h.tip = "Location";
        h.tipBody = where;
        h.down = [this](const Mouse&) {
            const std::string f = m_host.chooseFolder("Export location", m_exportText["location"]);
            if (!f.empty()) m_exportText["location"] = f;
        };
    }
    ry += 43;
    std::vector<std::string> presets;
    for (const auto& p : kPresets) presets.push_back(p.label);
    for (const Json& p : exportPresets()) presets.push_back(p.at("name").asString());
    presets.push_back("More Presets…");
    if (!m_exportNumber.count("target") || m_exportSize != std::pair{m_seqW, m_seqH}) applyExportPreset();
    label("Preset");
    choiceField("exp:preset", {fx, ry - 2, fw, 31}, presets, m_exportChoice["preset"], [this, was = m_exportChoice["preset"], last = int(presets.size()) - 1](int i) {
        if (i == last) {
            m_exportChoice["preset"] = was;
            return openPresetManager();
        }
        m_exportChoice["preset"] = i;
        applyExportPreset();
    });
    more("exp:more:preset", fx + fw + 10, ry + 3, "Preset", [this, entry](float x, float my) {
        const int own = m_exportChoice["preset"] - int(std::size(kPresets));
        const std::string c = menu({entry("Save Preset…", "save"), entry("Delete Preset", "delete", own >= 0)}, x, my);
        if (c == "save") askText("Save Preset", "My preset", [this](const std::string& name) { saveExportPreset(name); });
        if (c == "delete" && own >= 0) {
            auto& all = exportPresets();
            if (own < int(all.size())) all.erase(all.begin() + own);
            writeExportPresets();
            m_exportChoice["preset"] = 0;
            applyExportPreset();
        }
    });
    ry += 46;
    // Format: what the engine can write on this machine, by name. One it cannot run is not offered; its reason is in the
    // field's tooltip, so nothing is picked that would only fail at the encoder.
    const auto& rows = exportRows();
    const std::vector<const ExportRow*> offered = exportOffered();
    std::vector<std::string> formats;
    for (const ExportRow* r : offered) formats.push_back(formatName(r->id, r->label));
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
        m_exportChoice["abitrate"] = 0;  // 320 kbps, as Premiere's presets have it
    }
    label("Format");
    choiceField("exp:format", {fx, ry - 2, fw, 31}, formats, m_exportChoice["format"]);
    {
        auto& h = m_nextHits.back();
        h.tip = "Format";
        std::string names, why;
        for (const auto& r : rows)
            if (!r.available) {
                names += (names.empty() ? "" : ", ") + formatName(r.id, r.label);
                if (why.empty()) why = r.reason;
            }
        if (!names.empty()) h.tipWhy = "Not on this machine: " + names + ". " + why;
    }
    ry = top + 253;
    // From here down the settings are longer than the window: they scroll, in the order and with the names Premiere
    // gives them, so a person who knows that page knows this one. What cannot be done here stays visible and says why.
    const float listTop = ry - 6;
    const Rect list{sx, listTop, sw - 1, foot - listTop};
    m_c->fillRect({sx, listTop, sw, 1}, T(C::barBorder));
    m_c->pushClip(list);
    const std::size_t firstHit = m_nextHits.size();
    ry = listTop + 6 - m_exportScroll;
    const float startY = ry;
    // A section is one line: its name, and at the end a switch where the file can go without what is in it. Closed until
    // it is wanted, so all of them are seen at once.
    const auto section = [&](const char* s, const char* key, bool can, bool* use, const char* why = "") {
        const std::string flag = std::string("open:") + key, id = std::string("exp:section:") + key;
        const bool open = can && m_exportFlags[flag];
        const Rect line{sx + 1, ry - 6, sw - 2, kRow - 1};
        hoverGround(id, line, 0, C::control, can);
        chevron(id, open, {sx + 13, ry + 7, 14, 14}, can ? C::text : C::textOff);
        text(s, {lx, ry + 6, sw - 120, 15}, 12, can ? C::textStrong : C::textOff);
        auto& h = hit(line, id, can ? Cursor::Hand : Cursor::Arrow);
        if (can) h.down = [this, flag](const Mouse&) { m_exportFlags[flag] = !m_exportFlags[flag]; };
        else if (*why) h.tip = s, h.tipWhy = why;
        if (use) toggleSwitch(std::string("exp:use:") + key, sx + sw - 42, ry + 7, *use, can);
        ry += open ? kRow : kRow - 6;
        return open;
    };
    // Under a section: a heading, then rows of one field each, 48 apart. A field that follows the source is drawn quiet
    // with its box ticked; the box is what frees it.
    const float boxX = fx + fw + 17;
    auto heading = [&](const char* s) {
        ry += 8;
        text(s, {sx + 16, ry + 1, 300, 16}, 13, C::textStrong);
        ry += 32;
    };
    auto quiet = [&](const std::string& shown, const char* why) {
        const Rect at{fx, ry - 2, fw, 31};
        m_c->fillRoundRect(at, 4, T(C::control));
        text(shown, {at.x + 12, at.y + 8, at.w - 44, 15}, 12.5f, C::textOff);
        icon("chevron-down", {at.right() - 25, at.y + 8, 14, 14}, C::textOff);
        auto& h = hit(at, std::string("exp:quiet:") + shown, Cursor::Arrow);
        h.tip = shown;
        h.tipWhy = why;
    };
    auto fixedRow = [&](const char* name, const std::string& shown, const char* why, bool box) {
        label(name);
        quiet(shown, why);
        bool yes = true;
        if (box) checkBox(std::string("exp:own:") + name, boxX, ry + 6, yes, "", false);
        ry += 48;
    };
    auto choiceRow = [&](const char* name, const char* id, const std::vector<std::string>& of, const char* key) {
        label(name);
        choiceField(id, {fx, ry - 2, fw, 31}, of, m_exportChoice[key]);
        ry += 48;
    };
    auto matchedRow = [&](const char* name, const char* id, const std::vector<std::string>& of, const char* key) {
        const std::string flag = std::string("follow:") + key;
        if (!m_exportFlags.count(flag)) m_exportFlags[flag] = true;
        label(name);
        if (m_exportFlags[flag]) m_exportChoice[key] = 0, quiet(of.empty() ? std::string() : of.front(), "It follows the source. Clear the box beside it to choose another.");
        else choiceField(id, {fx, ry - 2, fw, 31}, of, m_exportChoice[key]);
        checkBox(std::string("exp:follow:") + key, boxX, ry + 6, m_exportFlags[flag], "", true);
        ry += 48;
    };
    auto divider = [&] {
        m_c->fillRect({sx + 1, ry, sw - 2, 1}, gutter());
        ry += 6;
    };
    auto number = [&](const char* name, const char* key, double lo, double hi, bool whole) {
        const double v = m_exportNumber[key];
        char shown[24];
        std::snprintf(shown, sizeof shown, whole ? "%.0f" : "%.1f", v);
        text(name, {lx, ry - 3, fx - lx - 6, 14}, 12, C::text);
        if (!whole) text("[Mbps]", {lx, ry + 14, fx - lx - 6, 14}, 12, C::text);
        // The low end is where the choices are, so the track is spread by its square root.
        sliderRow(std::string("exp:") + key, {fx, ry + 3, fw + 2, 20}, "", std::sqrt(v), std::sqrt(lo), std::sqrt(hi), shown,
                  [this, key = std::string(key), whole](double r) { m_exportNumber[key] = whole ? std::round(r * r) : std::round(r * r * 10) / 10; }, nullptr, true, fx, fw - 54);
        ry += 48;
    };
    const bool moving = row && row->group == "video";
    const bool byProfile = moving && (row->codec == "prores_ks" || row->codec == "dnxhd");
    const bool h264 = moving && row->codec == "h264";
    const std::vector<int> widths = exportWidths(m_seqW, m_seqH);
    m_exportChoice["size"] = std::clamp(m_exportChoice["size"], 0, int(widths.size() + std::size(kFrames)) - 1);
    // What the file will take, whether or not its section is open.
    const double mbps = !moving ? 0 : byProfile ? 147.0 * m_seqW * m_seqH / (1920.0 * 1080.0) * m_fps / 24.0 : m_exportNumber["target"];
    if (section("VIDEO", "video", moving, moving ? &m_exportFlags["picture"] : nullptr, "This format has no moving picture.")) {
        heading("Basic Video Settings");
        const Rect match{fx + fw - 90, ry - 1, 90, 31};
        m_c->fillRoundRect(match, 4, T(lit("exp:match", C::control, C::bar)));
        m_c->strokeRoundRect(match, 4, 1, T(C::fieldRing));
        text("Match Source", match, 12.5f, C::textStrong, 400, 1);
        hit(match, "exp:match", Cursor::Hand).down = [this](const Mouse&) {
            m_exportFlags["follow:size"] = true;
            m_exportFlags["follow:profile"] = m_exportFlags["follow:fps"] = m_exportFlags["follow:level"] = true;
        };
        ry += 48;
        std::vector<std::string> sizes;
        for (const int w : widths) sizes.push_back(std::to_string(w) + " x " + std::to_string(std::lround(double(w) * m_seqH / m_seqW)));
        for (const Frame& f : kFrames) sizes.push_back(f.name);
        matchedRow("Frame Size", "exp:size", sizes, "size");
        if (m_exportChoice["size"] == int(sizes.size()) - 1) {
            for (const auto& [key, rest] : {std::pair{"w", m_seqW}, std::pair{"h", m_seqH}})
                if (m_exportText[key].empty()) m_exportText[key] = std::to_string(rest);
            label("Width, Height");
            const float half = (fw - 34) / 2;
            const bool chained = !m_exportFlags["loose"];
            const auto other = [this, chained](const char* from, const char* to, double k) {
                return [this, chained, from, to, k] { if (chained) m_exportText[to] = std::to_string(std::max(16L, std::lround(std::atof(m_exportText[from].c_str()) * k / 2) * 2)); };
            };
            const double shape = double(m_seqW) / std::max(1, m_seqH);
            numericField("exp:w", {fx, ry - 2, half, 31}, m_exportText["w"], 2, 16, 16384, other("w", "h", 1 / shape));
            iconButton("exp:chain", "link", {fx + half + 4, ry + 1, 26, 26}, 16, chained ? C::accent : C::textMuted, [this] { m_exportFlags["loose"] = !m_exportFlags["loose"]; });
            numericField("exp:h", {fx + half + 34, ry - 2, half, 31}, m_exportText["h"], 2, 16, 16384, other("h", "w", shape));
            ry += 48;
        }
        char fr[64];
        std::snprintf(fr, sizeof fr, "%.5g", m_fps);
        std::vector<std::string> rates{fr};
        for (const Rate& one : kFps) rates.push_back(one.name);
        matchedRow("Frame Rate", "exp:fps", rates, "fps");
        fixedRow("Field Order", "Progressive", "Every file is written in whole frames.", true);
        fixedRow("Aspect", "Square Pixels (1.0)", "Every file is written with square pixels.", true);
        if (seeThrough(row->codec, m_exportChoice["coding"])) {
            if (row->codec == "gif") {  // a pixel of it is there or is not
                int& how = m_exportChoice["transparency"];
                choiceRow("Transparency", "exp:transparency", {"Dithered", "Hard Edges", "None"}, "transparency");
                m_exportFlags["alpha"] = how != 2;
            } else {
                checkBox("exp:alpha", lx, ry, m_exportFlags["alpha"], "Include Alpha Channel", true);
                ry += 40;
            }
        }
        // The rest waits behind one button, so the section opens on what is changed most.
        bool& all = m_exportFlags["open:video:more"];
        const char* const word = all ? "Less" : "More";
        const Rect rest{sx + 16, ry - 2, measure(word, 12.5f) + 39, 31};
        m_c->fillRoundRect(rest, 4, T(lit("exp:rest", C::control, C::bar)));
        m_c->strokeRoundRect(rest, 4, 1, T(C::fieldRing));
        icon("more", {rest.x + 7, rest.y + 7, 17, 17}, C::textMuted);
        text(word, {rest.x + 28, rest.y + 8, 60, 15}, 12.5f, C::textStrong);
        hit(rest, "exp:rest", Cursor::Hand).down = [&all](const Mouse&) { all = !all; };
        ry += 46;
        if (all) {
            if (row->codec == "hevc" || row->codec == "av1") {
                checkBox("exp:depth", lx, ry, m_exportFlags["depth"], "Render at Maximum Depth", true);
                ry += 40;
            }
            choiceRow("Interpolation", "exp:interp", {"Frame Sampling", "Frame Blending", "Optical Flow"}, "interp");
            heading("Encoding Settings");
            choiceRow("Performance", "exp:encoding", {"Hardware Encoding", "Software Encoding"}, "encoding");
            if (h264) {
                matchedRow("Profile", "exp:profile", {"High", "Main", "Baseline"}, "profile");
                std::vector<std::string> levels{"Automatic"};
                for (const char* one : kLevels) levels.push_back(one);
                matchedRow("Level", "exp:level", levels, "level");
            }
            if (byProfile) {
                std::vector<std::string> codings;
                if (row->codec == "prores_ks") for (const Coding& one : kProRes) codings.push_back(one.name);
                else for (const Coding& one : kDnx) codings.push_back(one.name);
                choiceRow("Video Codec", "exp:coding", codings, "coding");
            }
            fixedRow("Color Space", "Rec. 709", "Files are written in Rec. 709.", false);
            heading("Bitrate Settings");
            if (byProfile) {
                fixedRow("Bitrate", "Set by the profile", "This format's profile sets its bitrate.", false);
            } else {
                choiceRow("Encoding", "exp:rate", {"CBR", "VBR, 1 pass"}, "rate");
                number("Target Bitrate", "target", 0.2, 240, false);
                if (m_exportChoice["rate"] == 1) {
                    m_exportNumber["most"] = std::max(m_exportNumber["most"], m_exportNumber["target"]);
                    number("Maximum", "most", 0.2, 240, false);
                }
                heading("Advanced Settings");
                checkBox("exp:keys", lx, ry, m_exportFlags["keys"], "Key Frame Distance", true);
                ry += 40;
                if (m_exportFlags["keys"]) {
                    if (!m_exportNumber.count("distance")) m_exportNumber["distance"] = std::round(m_fps * 2);
                    number("Frames", "distance", 1, 300, true);
                }
            }
        }
    }
    divider();
    // Only the sound codings this container takes (the list's audioOptions): a container handed one it refuses
    // fails at write header, which is the failure this page exists to prevent.
    std::vector<std::string> audioLabels, audioCodecs;
    if (row)
        for (const auto& o : row->audioOptions) {
            audioLabels.push_back(o.label.substr(0, o.label.find(" 192")));
            audioCodecs.push_back(o.codec);
        }
    const bool hasSound = !audioLabels.empty();
    m_exportChoice["aformat"] = std::clamp(m_exportChoice["aformat"], 0, std::max(0, int(audioLabels.size()) - 1));
    m_exportChoice["abitrate"] = std::clamp(m_exportChoice["abitrate"], 0, int(std::size(kAudioKbps)) - 1);
    // A lossless coding carries the samples themselves: a bit rate means nothing to it, so it is not offered.
    const std::string audioCodec = hasSound ? audioCodecs[std::size_t(m_exportChoice["aformat"])] : std::string();
    const bool lossy = audioCodec == "aac" || audioCodec == "ac3" || audioCodec == "libmp3lame" || audioCodec == "libopus" || audioCodec == "libvorbis";
    const double kbps = !hasSound || (moving && !m_exportFlags["sound"]) ? 0 : lossy ? kAudioKbps[std::size_t(m_exportChoice["abitrate"])] : 1536;
    const bool opened = section("AUDIO", "audio", hasSound, moving && hasSound ? &m_exportFlags["sound"] : nullptr, "This format carries no sound.");
    if (opened) {
        heading("Basic Audio Settings");
        choiceRow("Audio Codec", "exp:aformat", audioLabels, "aformat");
        if (audioCodec == "libopus") fixedRow("Sample Rate", "48000 Hz", "Opus is always written at 48000 Hz.", false);
        else choiceRow("Sample Rate", "exp:arate", {"48000 Hz", "44100 Hz", "32000 Hz"}, "arate");
        // What the coding chosen here can hold of this sequence, and nothing else.
        const auto can = exportChannels(*row);
        if (m_exportMixOf != m_seq) {  // another sequence: as it is mixed, where this can hold it
            m_exportMixOf = m_seq;
            if (m_mixFormat != "stereo") m_exportChoice["channels"] = can.back().first == 3 ? 3 : m_mixFormat == "mono" ? 1 : 0;
        }
        std::vector<std::string> ways;
        for (const auto& [way, name] : can) ways.push_back(name);
        const auto now = std::ranges::find(can, m_exportChoice["channels"], &std::pair<int, std::string>::first);
        if (now == can.end()) m_exportChoice["channels"] = 0;
        m_exportChoice["channelsAt"] = now == can.end() ? 0 : int(now - can.begin());
        choiceRow("Channels", "exp:channels", ways, "channelsAt");
        m_exportChoice["channels"] = can[std::size_t(std::clamp(m_exportChoice["channelsAt"], 0, int(can.size()) - 1))].first;
        heading("Bitrate Settings");
        if (lossy) {
            std::vector<std::string> rates;
            for (const int r : kAudioKbps) rates.push_back(std::to_string(r));
            choiceRow("Bitrate [kbps]", "exp:abitrate", rates, "abitrate");
        } else {
            fixedRow("Bitrate [kbps]", "Uncompressed", "This coding carries every sample.", false);
        }
    }
    divider();
    if (section("MULTIPLEXER", "multiplexer", moving, nullptr, "This format is written without a container of its own.")) {
        heading("Basic Settings");
        std::string box = row->extension;
        std::ranges::transform(box, box.begin(), [](unsigned char ch) { return char(std::toupper(ch)); });
        fixedRow("Multiplexer", box, "The format sets it.", false);
    }
    divider();
    if (section("CAPTIONS", "captions", moving, nullptr, "This format has no moving picture."))
        choiceRow("Export", "exp:captions", {"Burn Captions Into Video", "Create Sidecar File", "None"}, "captions");
    divider();
    if (section("EFFECTS", "effects", moving, nullptr, "This format has no moving picture.")) {
        const auto part = [&](const char* name, const char* key) {
            const std::string flag = std::string("fx:") + key;
            m_c->fillRect({lx, ry - 6, sw - (lx - sx) - 16, 1}, T(C::barBorder));
            checkBox(std::string("exp:fx:") + key, lx, ry + 6, m_exportFlags[flag], name, true);
            ry += 36;
            return m_exportFlags[flag];
        };
        const auto slide = [&](const char* name, const std::string& key, double rest, double lo, double hi, const char* unit, int places = 0) {
            if (!m_exportNumber.count(key)) m_exportNumber[key] = rest;
            char shown[32];
            std::snprintf(shown, sizeof shown, "%.*f%s", places, m_exportNumber[key], unit);
            text(name, {lx, ry + 5, fx - lx - 6, 14}, 12, C::text);
            const double step = places ? 10 : 1;
            sliderRow("exp:" + key, {fx, ry + 3, fw + 2, 20}, "", m_exportNumber[key], lo, hi, shown, [this, key, step](double v) { m_exportNumber[key] = std::round(v * step) / step; }, nullptr, true, fx, fw - 54);
            ry += 36;
        };
        const auto words = [&](const char* name, const std::string& key, const char* empty) {
            text(name, {lx, ry + 6, fx - lx - 4, 14}, 12, C::text);
            textField("exp:" + key, {fx, ry - 2, fw, 31}, m_exportText[key], empty);
            ry += 44;
        };
        const auto file = [&](const char* name, const std::string& key, std::vector<FileType> kinds) {
            text(name, {lx, ry + 6, fx - lx - 4, 14}, 12, C::text);
            const std::string now = m_exportText[key].empty() ? "Choose…" : u8s(u8p(m_exportText[key]).filename());
            dialogButton("exp:" + key, {fx, ry, std::min(fw, measure(now, 12) + 34), 26}, now, false, [this, key, kinds = std::move(kinds)] {
                if (const auto got = m_host.openFiles("Choose a File", kinds, false); !got.empty()) m_exportText[key] = got.front();
            });
            ry += 44;
        };
        const auto place = [&](const std::string& key, int rest) {
            if (!m_exportChoice.count(key + ":place")) m_exportChoice[key + ":place"] = rest;
            choiceRow("Position", ("exp:" + key + ":place").c_str(), {"Top Left", "Top Center", "Top Right", "Center Left", "Center", "Center Right", "Bottom Left", "Bottom Center", "Bottom Right"}, (key + ":place").c_str());
            slide("Offset X", key + ":x", 0, -1000, 1000, " px");
            slide("Offset Y", key + ":y", 0, -1000, 1000, " px");
        };
        if (part("Lumetri Look / LUT", "look")) {
            file("Applied", "look", {{"Looks", "*.cube;*.look;*.3dl"}});
            slide("Amount", "look:amount", 100, 0, 100, " %");
        }
        if (part("SDR Conform", "sdr")) {
            slide("Brightness", "sdr:brightness", 100, 0, 400, " %");
            slide("Contrast", "sdr:contrast", 100, 0, 200, " %");
            slide("Soft Knee", "sdr:knee", 50, 0, 100, " %");
        }
        if (part("Image Overlay", "image")) {
            file("Applied", "image", {{"Pictures", "*.png;*.jpg;*.jpeg;*.tif;*.tiff;*.psd;*.webp"}});
            place("image", 8);
            slide("Size", "image:size", 15, 1, 100, " %");
            checkBox("exp:image:absolute", fx, ry, m_exportFlags["image:absolute"], "Absolute Sizing", true);
            ry += 34;
            slide("Opacity", "image:opacity", 100, 0, 100, " %");
        }
        if (part("Text Overlay", "text")) {
            words("Prefix", "text", "");
            choiceRow("Format", "exp:text:format", {"Prefix and Suffix Only", "Source File Name", "Source File Name without Extension", "Output File Name"}, "text:format");
            words("Suffix", "text:suffix", "");
            place("text", 6);
            slide("Size", "text:size", 5, 1, 30, " %");
            slide("Opacity", "text:opacity", 100, 0, 100, " %");
        }
        if (part("Timecode Overlay", "timecode")) {
            place("timecode", 7);
            slide("Size", "timecode:size", 15, 1, 100, " %");
            slide("Opacity", "timecode:opacity", 60, 0, 100, " %");
            choiceRow("Time Source", "exp:timecode:source", {"Sequence", "Media File"}, "timecode:source");
            choiceRow("Format", "exp:timecode:format", {"SMPTE", "Frames", "Feet + Frames 16mm", "Feet + Frames 35mm"}, "timecode:format");
            slide("Offset in Frames", "timecode:offset", 0, -1000, 1000, "", 1);
        }
        if (part("Time Tuner", "tuner")) {
            const auto [in, out] = exportSpan();
            slide("Target Duration", "tuner:seconds", out - in, (out - in) * 0.5, (out - in) * 2, " s", 1);
        }
        if (part("Video Limiter", "limiter")) {
            slide("Clip Level", "limiter:most", 100, 60, 110, " %");
            slide("Clip Level Low", "limiter:least", 0, 0, 40, " %");
        }
        if (part("Loudness Normalization", "loudness")) {
            choiceRow("Loudness Standard", "exp:loudness", {"ATSC A/85 (-24 LKFS)", "EBU R128 (-23 LUFS)", "Streaming (-14 LUFS)", "Custom"}, "loudness");
            if (m_exportChoice["loudness"] == 3) slide("Target Loudness", "loudness:target", -16, -40, -5, " LUFS", 1);
            slide("Max True Peak Level", "loudness:peak", -2, -10, 0, " dBTP", 1);
        }
    }
    divider();
    if (section("METADATA", "metadata", moving || hasSound, nullptr, "A picture of its own carries none.")) {
        for (const auto& [name, key] : {std::pair{"Title", "meta:title"}, std::pair{"Author", "meta:artist"}, std::pair{"Copyright", "meta:copyright"}, std::pair{"Description", "meta:comment"}, std::pair{"Keywords", "meta:keywords"}}) {
            label(name);
            textField(std::string("exp:") + key, {fx, ry - 2, fw, 31}, m_exportText[key]);
            ry += 44;
        }
    }
    divider();
    if (section("GENERAL", "general", true, nullptr)) {
        checkBox("exp:import", lx, ry, m_exportFlags["import"], "Import into Project", true);
        ry += 40;
        checkBox("exp:previews", lx, ry, m_exportFlags["previews"], "Use Previews", true);
        ry += 40;
        checkBox("exp:useproxies", lx, ry, m_exportFlags["useproxies"], "Use Proxies", true);
        ry += 40;
    }
    divider();
    m_c->popClip();
    const float content = ry - startY + 12;
    m_exportScroll = std::clamp(m_exportScroll, 0.f, std::max(0.f, content - list.h));
    // What has scrolled under the fixed part cannot be pressed there, and the wheel works over all of it.
    m_nextHits.erase(std::remove_if(m_nextHits.begin() + std::ptrdiff_t(firstHit), m_nextHits.end(),
                                    [&](const Hit& h) { return h.r.y + h.r.h / 2 < list.y || h.r.y > list.bottom(); }), m_nextHits.end());
    const auto roll = [this](float n, unsigned) { m_exportScroll = std::max(0.f, m_exportScroll - n * 48); };
    for (std::size_t i = firstHit; i < m_nextHits.size(); ++i)
        if (!m_nextHits[i].wheel) m_nextHits[i].wheel = roll;
    if (content > list.h) {
        const float th = std::max(28.f, list.h * list.h / content);
        m_c->fillRoundRect({sx + sw - 8, list.y + (list.h - th) * (m_exportScroll / (content - list.h)), 4, th}, 2, T(C::controlRaised));
    }
    Hit under;
    under.r = list;
    under.id = "exp:list";
    under.wheel = roll;
    under.mirrored = m_mirrored;
    m_nextHits.insert(m_nextHits.begin() + std::ptrdiff_t(firstHit), std::move(under));  // under the fields, not over them
    // Preview (the rest): the picture, its ruler, the range and the keys that go over it, and what goes in and comes out.
    if (m_pb) takePicture(true);
    const Rect pv{sx + sw + 1, top, a.right() - sx - sw - 1, foot - top};
    text("Preview", {pv.x + 17, top + 17, 120, 16}, 13, C::textStrong);
    const float sumH = pv.h >= 620 ? 219.f : 120.f;
    const Rect picture{pv.x + 26, top + kHead, pv.w - 52, std::max(80.f, pv.h - kHead - sumH - 130)};
    {
        const double aspect = double(m_seqW) / std::max(1, m_seqH);
        float w = picture.w, h = float(w / aspect);
        if (h > picture.h) { h = picture.h; w = float(h * aspect); }
        m_c->fillRect({picture.x + (picture.w - w) / 2, picture.y + (picture.h - h) / 2, w, h}, T(C::black));
        drawPicture(true, picture);
    }
    const float ty = picture.bottom() + 4;
    text(tc(m_position, m_fps), {pv.x + 30, ty, 110, 15}, 13, C::accent, 400, 0, true);
    text(tc(m_duration, m_fps), {pv.right() - 140, ty, 110, 15}, 13, C::text, 400, 2, true);
    const Rect bar{pv.x + 26, ty + 28, pv.w - 52, 24};
    for (int i = 0; bar.x + float(i) * 8 <= bar.right(); ++i) m_c->fillRect({std::round(bar.x + float(i) * 8), bar.y + (i % 14 ? 8.f : 2.f), 1, i % 14 ? 6.f : 12.f}, T(C::textFaint));
    m_c->fillRoundRect({bar.x + 4, bar.y + 17, bar.w - 8, 6}, 3, T(C::sliderTrack));
    const float k = m_duration > 0 ? float(std::clamp(m_position / m_duration, 0.0, 1.0)) : 0;
    const auto along = [&](double at) { return bar.x + float(m_duration > 0 ? std::clamp(at / m_duration, 0.0, 1.0) : 0) * bar.w; };
    const auto [rangeIn, rangeOut] = exportSpan();
    if (rangeIn > 0 || rangeOut < m_duration) m_c->fillRoundRect({along(rangeIn), bar.y + 17, along(rangeOut) - along(rangeIn), 6}, 3, T(C::accent));
    {  // the playhead's head: square above, a point on the ruler
        const float hx = std::round(bar.x + bar.w * k);
        m_c->fillPolygon({{hx - 5.5f, bar.y - 2}, {hx + 5.5f, bar.y - 2}, {hx + 5.5f, bar.y + 6}, {hx, bar.y + 11}, {hx - 5.5f, bar.y + 6}}, T(C::accent));
    }
    hit({bar.x - 5, bar.y - 6, bar.w + 10, bar.h + 10}, "exp:scrub", Cursor::Hand).down = [this, bar](const Mouse& m) {
        auto go = [this, bar](const Mouse& mm) { seek(std::clamp((mm.x - bar.x) / bar.w, 0.f, 1.f) * m_duration); };
        go(m);
        startDrag(go, nullptr, Cursor::Hand);
    };
    // The two ends of what is written: moved along the bar, the range becomes what is between them.
    for (const bool end : {false, true}) {
        const float ex = along(end ? rangeOut : rangeIn), ey = bar.y + 20;
        const std::string id = end ? "exp:range:out" : "exp:range:in";
        m_c->fillRoundRect({ex - 5, ey - 5, 10, 10}, 5, T(lit(id, C::textStrong, C::text)));
        m_c->fillRoundRect({ex - 3, ey - 3, 6, 6}, 3, T(C::bar));
        auto& h = hit({ex - 7, ey - 7, 14, 14}, id, Cursor::SizeWE);
        h.tip = end ? "Source Out" : "Source In";
        h.down = [this, bar, end](const Mouse&) {
            startDrag([this, bar](const Mouse& mm) { seek(std::clamp((mm.x - bar.x) / bar.w, 0.f, 1.f) * m_duration); },
                      [this, end](const Mouse&) {  // a range of the file alone: the marks of the sequence stay
                          const auto now = exportSpan();
                          m_exportNumber["from"] = now.first, m_exportNumber["to"] = now.second;
                          const double frame = 1 / std::max(1.0, m_fps);
                          if (end) m_exportNumber["to"] = std::max(m_position, now.first + frame);
                          else m_exportNumber["from"] = std::min(m_position, now.second - frame);
                          m_exportChoice["range"] = 2;
                      }, Cursor::SizeWE);
        };
    }
    // Narrower, the words beside the lists go first: the lists say what they are themselves.
    const float ky = bar.bottom() + 16, keys = 5 * 39;
    const bool words = pv.w >= 640;
    const float listW = std::min(191.f, (pv.w - 40 - keys - (words ? 96.f : 0.f)) / 2);
    if (words) text("Range", {pv.x + 26, ky + 6, 42, 14}, 12, C::textMuted);
    choiceField("exp:range", {pv.x + 26 + (words ? 42.f : 0.f), ky - 2, listW, 31}, {"Entire source", "Source In/Out", "Custom"}, m_exportChoice["range"]);
    if (words) text("Scaling", {pv.right() - 26 - listW - 52, ky + 6, 48, 14}, 12, C::textMuted, 400, 2);
    choiceField("exp:scaling", {pv.right() - 26 - listW, ky - 2, listW, 31}, {"Scale to fit", "Scale to fill", "Stretch to fill"}, m_exportChoice["scaling"]);
    {
        const bool playing = m_pb && qd_playback_is_playing(m_pb);
        const std::tuple<const char*, const char*, std::function<void()>> keysOf[] = {
            {"mark-in", "Mark In", [this] { markIn(true, false); }},
            {"step-back", "Step Back 1 Frame", [this] { m_sourceActive = false; step(-1); }},
            {playing ? "pause" : "play", "Play-Stop Toggle", [this] { m_sourceActive = false; togglePlay(); }},
            {"step-fwd", "Step Forward 1 Frame", [this] { m_sourceActive = false; step(1); }},
            {"mark-out", "Mark Out", [this] { markIn(true, true); }}};
        float kx = pv.x + (pv.w - keys) / 2 + 6;
        for (const auto& [ic, name, act] : keysOf) {
            iconButton(std::string("exp:key:") + name, ic, {kx, ky, 27, 26}, 24, C::textMuted, act);
            m_nextHits.back().tip = name;
            kx += 39;
        }
    }
    const float sy = foot - sumH;
    m_c->fillRect({pv.x, sy, pv.w, 2}, gutter());
    const double range = rangeOut - rangeIn;
    std::string outs;
    for (const auto& d : dests)
        if (d.available && m_exportFlags[d.key]) outs += (outs.empty() ? "" : " · ") + std::string(d.label);
    {
        // What goes in, and what comes out of it: the facts one after another, onto the next line where they do not fit.
        const auto facts = [&](float x, float& fy, float w, const char* name, const std::vector<std::string>& list) {
            text(name, {x + 10, fy, 60, 15}, 12, C::text);
            const float at = x + 10 + measure(name, 12) + 12;
            float fx2 = at;
            for (std::size_t i = 0; i < list.size(); ++i) {
                const float fw2 = measure(list[i], 12);
                if (fx2 > at && fx2 + fw2 > x + w) {
                    fx2 = at;
                    fy += 21;
                }
                text(list[i], {fx2, fy, std::min(fw2 + 2, x + w - fx2), 15}, 12, C::text);
                fx2 += fw2 + 6;
                if (i + 1 < list.size()) m_c->fillRect({fx2, fy + 2, 1, 11}, T(C::textFaint));
                fx2 += 7;
            }
            fy += 31;
        };
        char fps[24], rate[24];
        std::snprintf(fps, sizeof fps, "%.5g fps", m_fps);
        std::snprintf(rate, sizeof rate, "Target %.2f Mbps", mbps);
        const float half = pv.x + 26 + (pv.w - 52) * 0.515f, leftW = half - pv.x - 40, rightW = pv.right() - 20 - half;
        float ly = sy + 23, oy = sy + 20;
        text("Source:", {pv.x + 26, ly, 60, 16}, 13, C::textStrong);
        const float nx = pv.x + 26 + measure("Source:", 13) + 12;
        icon("sequence-color", {nx, ly - 1, 18, 18}, C::text);
        text(m_seqName, {nx + 24, ly, S::fit(pv.x + 26 + leftW - nx - 24), 16}, 13, C::text);
        ly += 34;
        facts(pv.x + 26, ly, leftW, "Video:", {std::to_string(m_seqW) + "x" + std::to_string(m_seqH) + " (1.0)", fps, "Progressive", tc(m_duration, m_fps)});
        facts(pv.x + 26, ly, leftW, "Audio:", {std::to_string(m_seqRate) + " Hz", "Stereo"});
        text("Output", {half, oy, 120, 16}, 13, C::textStrong);
        oy += 31;
        if (row && m_exportFlags["media"]) {
            const auto [w, h] = moving ? exportFrame() : std::pair{m_seqW, m_seqH};
            std::vector<std::string> video{formatName(row->id, row->label), std::to_string(w) + "x" + std::to_string(h) + " (1.0)"};
            if (row->group != "still") video.push_back(moving && m_exportChoice["fps"] > 0 ? std::string(kFps[std::size_t(m_exportChoice["fps"] - 1)].name) + " fps" : std::string(fps));
            if (moving) {
                video.push_back("Progressive");
                video.push_back(m_exportChoice["encoding"] == 0 ? "Hardware Encoding" : "Software Encoding");
                video.push_back(tc(range, m_fps));
                if (byProfile) video.push_back("Bitrate set by the profile");
                else video.push_back(m_exportChoice["rate"] == 0 ? "CBR" : "VBR, 1 pass"), video.push_back(rate);
            }
            if (row->group != "audio" && (!moving || m_exportFlags["picture"])) facts(half, oy, rightW, "Video:", video);
            if (hasSound && !(moving && !m_exportFlags["sound"])) {
                static constexpr const char* kRates[] = {"48 kHz", "44.1 kHz", "32 kHz"};
                facts(half, oy, rightW, "Audio:", {audioLabels[std::size_t(m_exportChoice["aformat"])], lossy ? std::to_string(kAudioKbps[std::size_t(m_exportChoice["abitrate"])]) + " kbps" : std::string("Uncompressed"),
                                                   audioCodec == "libopus" ? "48 kHz" : kRates[std::size_t(std::clamp(m_exportChoice["arate"], 0, 2))], m_exportChoice["channels"] == 1 ? "Mono" : m_exportChoice["channels"] == 2 ? (m_mixChannels > 2 ? std::to_string(m_mixChannels) + " " + shownText("files") : std::string("L + R")) : m_exportChoice["channels"] == 3 ? (m_mixFormat == "5.1" ? std::string("5.1") : std::to_string(m_mixChannels) + " " + shownText("channels")) : std::string("Stereo")});
            }
            text("Estimated File Size:", {half + 10, oy, 130, 15}, 12, C::text);
            text(m_duration > 0 ? bytes((mbps + kbps / 1000) * 1e6 / 8 * range) : "—", {half + 10 + measure("Estimated File Size:", 12) + 12, oy, 110, 15}, 12, C::text);
        } else {
            text("Nothing chosen", {half + 10, oy, rightW - 10, 15}, 12, C::textMuted);
        }
    }
    // The foot: how far it is, or the two ways to begin.
    const float fy = foot + 15;
    if (m_exporting) {
        const Rect prog{a.right() - 280, fy + 13, 180, 6};
        m_c->fillRoundRect(prog, 3, T(C::sliderTrack));
        m_c->fillRoundRect({prog.x, prog.y, prog.w * float(m_exportProgress), 6}, 3, T(C::accent));
        text(std::to_string(int(m_exportProgress * 100)) + " %", {prog.right() + 8, fy + 9, 60, 14}, 12, C::text);
        return;
    }
    const Rect ex{a.right() - 88, fy, 72, 32};
    const bool can = m_duration > 0 && !outs.empty();
    m_c->fillRoundRect(ex, 16, T(can ? (lit("exp:go", rgb(0xF5B366), C::accent)) : C::control));
    text("Export", ex, 13, can ? C::onAccent : C::textOff, 600, 1);
    if (can) hit(ex, "exp:go").down = [this](const Mouse&) { exportFromPage(); };
    // The queue is DraftEncoder's work: it writes the file behind the edit, and its panel shows every job.
    const char* const send = "Send to DraftEncoder";
    const float sendW = measure(send, 13) + 60;
    const Rect later{ex.x - 20 - sendW, ex.y, sendW, 32};
    m_c->fillRoundRect(later, 16, T(can && hot("exp:queue") ? C::controlRaised : C::control));
    icon("app-draftencoder", {later.x + 17, later.y + 7, 18, 18}, can ? C::text : C::textOff);
    text(send, {later.x + 43, later.y + 8, sendW - 50, 16}, 13, can ? C::text : C::textOff);
    if (can) hit(later, "exp:queue").down = [this](const Mouse&) { exportFromPage(true); };
}

bool Editor::queueBusy() const {
    if (!m_project) return false;
    const auto q = Json::parse(qd_export_queue_list_json(m_project));
    if (!q || !q.value().isObject()) return false;
    const Json& n = q.value().at("counts");
    return n.at("exporting").asNumber(0) > 0 || (n.at("waiting").asNumber(0) > 0 && !q.value().at("paused").asBool(false));
}

void Editor::watchExportQueue() {
    const auto now = std::chrono::steady_clock::now();
    if (m_queueOpen.empty() || !m_project || now - m_queueLooked < std::chrono::milliseconds(250)) return;
    m_queueLooked = now;
    m_host.invalidate();
    std::set<qd_id> open;
    for (const ExportQueueRow& row : exportQueueRows(qd_export_queue_list_json(m_project), nullptr)) {
        if (row.state == "waiting" || row.state == "exporting") open.insert(row.id);
        else if (m_queueOpen.count(row.id) && row.state != "canceled")
        {
            logEvent(row.state == "done" ? "Export finished" : "Export failed", row.detail);
            if (const auto it = m_queueImports.find(row.id); it != m_queueImports.end()) {
                if (row.state == "done") importFiles(it->second);
                m_queueImports.erase(it);
            }
            if (const auto it = m_queueSends.find(row.id); it != m_queueSends.end()) {
                if (row.state == "done") (void)sendToServices(it->second);
                m_queueSends.erase(it);
            }
        }
    }
    m_queueOpen = std::move(open);
}

// What the In and Out points leave: one that is not set is the sequence's own end, and two that cross are none.
std::pair<double, double> Editor::exportRange() const {
    const double in = std::clamp(m_in, 0.0, m_duration), out = m_out >= 0 ? std::min(m_out, m_duration) : m_duration;
    return out > in ? std::pair{in, out} : std::pair{0.0, m_duration};
}

// The stretch of the sequence the file is of: all of it, what the marks hold, or what was pulled on the page.
std::pair<double, double> Editor::exportSpan() const {
    const auto at = m_exportChoice.find("range");
    const int kind = at == m_exportChoice.end() ? 0 : at->second;
    if (kind == 1) return exportRange();
    const auto a = m_exportNumber.find("from"), z = m_exportNumber.find("to");
    if (kind == 2 && a != m_exportNumber.end() && z != m_exportNumber.end())
        if (const double in = std::clamp(a->second, 0.0, m_duration), out = std::clamp(z->second, 0.0, m_duration); out > in) return {in, out};
    return {0.0, m_duration};
}

std::pair<int, int> Editor::exportFrame() {
    const std::vector<int> widths = exportWidths(m_seqW, m_seqH);
    const int at = std::max(0, m_exportChoice["size"]);
    if (at < int(widths.size())) return {widths[std::size_t(at)], int(std::lround(double(widths[std::size_t(at)]) * m_seqH / std::max(1, m_seqW)))};
    const Frame& f = kFrames[std::min(std::size(kFrames) - 1, std::size_t(at) - widths.size())];
    if (f.w) return {f.w, f.h};
    const auto even = [](const std::string& v, int rest) { return v.empty() ? rest : std::clamp(int(std::lround(std::atof(v.c_str()) / 2)) * 2, 16, 16384); };
    return {even(m_exportText["w"], m_seqW), even(m_exportText["h"], m_seqH)};
}

// What the page puts on for this file alone, as qd_export_options.extras takes it; "" for nothing.
std::vector<std::pair<int, std::string>> Editor::exportChannels(const ExportRow& row) const {
    std::vector<std::pair<int, std::string>> out{{0, "Stereo"}, {1, "Mono"}};
    const bool surround = m_mixFormat == "5.1", numbered = m_mixFormat == "multichannel" && m_mixChannels > 2;
    if (row.group == "audio" && m_mixChannels > 1) out.push_back({2, surround ? "Separate Files (L, R, C, LFE, Ls, Rs)" : numbered ? "Separate Files" : "Separate Files (L, R)"});
    const auto at = m_exportChoice.find("aformat");
    const std::size_t i = std::size_t(std::max(0, at == m_exportChoice.end() ? 0 : at->second));
    if (i < row.audioOptions.size() && ((surround && row.audioOptions[i].surround) || (numbered && row.audioOptions[i].multichannel)))
        out.push_back({3, surround ? std::string("5.1") : std::to_string(m_mixChannels) + " " + shownText("channels")});
    return out;
}

std::string Editor::exportExtras(const std::string& group) {
    Json x = Json::object();
    if (group == "video") {
        const int at = m_exportChoice["size"], own = int(exportWidths(m_seqW, m_seqH).size());
        if (at >= own) {
            const auto [w, h] = exportFrame();
            x["width"] = w, x["height"] = h;
            x["scaling"] = m_exportChoice["scaling"] == 1 ? "fill" : m_exportChoice["scaling"] == 2 ? "stretch" : "fit";
        }
        if (const int fps = m_exportChoice["fps"]; fps > 0 && fps <= int(std::size(kFps))) {
            Json rate = Json::array();
            rate.push(kFps[fps - 1].num), rate.push(kFps[fps - 1].den);
            x["fps"] = std::move(rate);
            x["interpolation"] = m_exportChoice["interp"];
        }
        if (const int level = m_exportChoice["level"]; level > 0 && level <= int(std::size(kLevels))) x["level"] = int(std::lround(std::atof(kLevels[level - 1]) * 10));
        if (m_exportFlags["depth"]) x["depth"] = 10;
        if (m_exportFlags["alpha"]) x["alpha"] = true;
        if (m_exportFlags["alpha"] && m_exportChoice["transparency"] == 0) x["alphaDither"] = true;
        if (m_exportFlags["useproxies"]) x["useProxies"] = true;
        if (m_exportChoice["captions"] != 0) x["noCaptions"] = true;
        const auto numbers = [this](Json& to, const std::string& key, std::initializer_list<const char*> names) {
            for (const char* n : names)
                if (const auto it = m_exportNumber.find(key + ":" + n); it != m_exportNumber.end()) to[n] = it->second;
        };
        for (const char* key : {"look", "sdr", "image", "text", "timecode", "tuner", "limiter", "loudness"}) {
            if (!m_exportFlags[std::string("fx:") + key]) continue;
            Json one = Json::object();
            const std::string k = key;
            numbers(one, k, {"amount", "brightness", "contrast", "knee", "size", "opacity", "x", "y", "seconds", "least", "most", "peak", "offset"});
            if (k == "look" || k == "image") one["path"] = m_exportText[k];
            if (k == "text") one["text"] = m_exportText[k], one["suffix"] = m_exportText["text:suffix"], one["format"] = m_exportChoice["text:format"];
            if (k == "image" && m_exportFlags["image:absolute"]) one["absolute"] = true;
            if (k == "timecode") one["source"] = m_exportChoice["timecode:source"] == 1 ? "media" : "sequence", one["format"] = m_exportChoice["timecode:format"];
            if (m_exportChoice.count(k + ":place")) one["place"] = m_exportChoice[k + ":place"];
            if (k == "loudness") {
                constexpr double kTargets[] = {-24, -23, -14};
                const int which = std::clamp(m_exportChoice["loudness"], 0, 3);
                one["target"] = which < 3 ? kTargets[which] : m_exportNumber["loudness:target"];
            }
            x[k] = std::move(one);
        }
    }
    if (group == "audio" && m_exportChoice["channels"] == 2) x["separateChannels"] = true;
    Json meta = Json::object();
    for (const char* key : {"title", "artist", "copyright", "comment", "keywords"})
        if (const std::string& v = m_exportText[std::string("meta:") + key]; !v.empty()) meta[key] = v;
    if (meta.size() > 0) x["metadata"] = std::move(meta);
    return x.size() > 0 ? x.dump(0) : std::string();
}

bool Editor::captionTrack(const TrackView& t) { return t.video && (t.name.starts_with("Subtitle") || t.name.starts_with("Caption")); }

void Editor::writeCaptionsFile(const std::string& path) {
    const auto [in, out] = exportSpan();
    const bool own = std::ranges::any_of(m_tracks, captionTrack);
    const auto stamp = [](double s) {
        const long long ms = std::llround(std::max(0.0, s) * 1000);
        char b[40];
        std::snprintf(b, sizeof b, "%02lld:%02lld:%02lld,%03lld", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000);
        return std::string(b);
    };
    std::string all;
    int n = 0;
    for (const TextLayer& t : textLayers()) {
        const auto c = std::ranges::find(m_clips, t.clip, &ClipView::id);
        if (c == m_clips.end() || (own && !captionTrack(m_tracks[c->track])) || t.text.empty()) continue;
        const double a = std::max(t.start, in), z = std::min(t.start + t.duration, out);
        if (z <= a) continue;
        all += std::to_string(++n) + "\r\n" + stamp(a - in) + " --> " + stamp(z - in) + "\r\n" + t.text + "\r\n\r\n";
    }
    if (!n) return say(shownText("There are no captions to write"));
    if (writeOwned(path, all, "the captions file")) logEvent("Captions written", u8s(u8p(path).filename()));
}

// One more file made behind the edit, with its own extras.
void Editor::queueAlso(const std::string& path, const char* format, const Json& extras) {
    const std::string more = extras.dump(0);
    const auto [in, out] = exportSpan();
    qd_export_options o{};
    o.path = path.c_str();
    o.name = "";
    o.format = format;
    o.profile = "";
    o.crf = 18;
    o.hardware = 1;
    o.from = in;
    o.to = out;
    o.start_number = 1;
    o.digits = 4;
    o.audio_codec = "";
    o.video_profile = "";
    o.extras = more.c_str();
    const qd_id job = qd_export_queue_add(m_project, m_seq, &o);
    if (!job || qd_export_queue_start(m_project) != 1) return (void)m_host.ask("Export", "The export failed:\n" + std::string(qd_last_error()), 1);
    m_queueOpen.insert(job);
    logEvent("Added to the export queue", u8s(u8p(path).filename()));
}

void Editor::queueStems(const std::string& dir, const std::string& base) {
    for (std::size_t i = 0; i < m_tracks.size(); ++i) {
        const TrackView& t = m_tracks[i];
        if (t.video || std::ranges::none_of(m_clips, [i](const ClipView& c) { return c.track == i; })) continue;
        Json x = Json::object();
        x["onlyTrack"] = Json(t.id);
        queueAlso(u8s(u8p(dir) / (base + " - " + t.label + ".wav")), "wav", x);
    }
}

void Editor::queueShorts(const std::string& dir, const std::string& base) {
    Json x = Json::object();
    x["width"] = 1080, x["height"] = 1920;
    x["reframe"] = true;
    queueAlso(u8s(u8p(dir) / (base + " - 9x16.mp4")), "h264-mp4", x);
}

// The services that are switched on: the file is shown in its folder and each one's own upload page opens, so it is dropped
// there by the person who is signed in.
bool Editor::sendToServices(const std::string& path) {
    bool any = false;
    for (const Service& t : kServices)
        if (m_exportFlags[t.key]) {
            m_host.openUrl(t.page);
            any = true;
        }
    if (any) m_host.reveal(path);
    return any;
}

void Editor::exportFromPage(bool queued) {
    if (m_exporting || !m_project) return;
    // The format the page shows: the engine's list, filtered the same way the field filtered it.
    const auto& rows = exportRows();
    const std::vector<const ExportRow*> offered = exportOffered();
    if (offered.empty()) {
        m_host.ask("Export", "This build has no export format it can write on this machine.", 1);
        return;
    }
    const ExportRow* chosen = offered[std::size_t(std::clamp(m_exportChoice["format"], 0, int(offered.size()) - 1))];
    if (chosen->group == "video" && m_exportFlags.count("picture") && !m_exportFlags["picture"]) {
        // Without its picture a video file is a sound file, and is written as one.
        for (const char* sound : {"m4a", "wav"})
            if (const auto it = std::ranges::find(offered, sound, &ExportRow::id); chosen->group == "video" && it != offered.end()) chosen = *it;
    }
    const ExportRow& f = *chosen;
    if (!m_exportNumber.count("target") || m_exportSize != std::pair{m_seqW, m_seqH}) applyExportPreset();
    const int crf = kPresets[std::size_t(std::clamp(m_exportChoice["preset"], 0, int(std::size(kPresets)) - 1))].crf;
    const fs::path dir = u8p(m_exportText["location"]);
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string base = m_exportText["name"].empty() ? m_projectName : m_exportText["name"];
    if (m_exportFlags["thumb"]) {
        const std::string png = u8s(dir / (base + ".png"));
        if (qd_frame_export_image(m_project, m_seq, m_position, png.c_str(), 8) != 1)
            m_host.ask("Export", "The thumbnail was not written:\n" + std::string(qd_last_error()), 1);
    }
    if (m_exportFlags["captions"] || (m_exportFlags["media"] && f.group == "video" && m_exportChoice["captions"] == 1)) writeCaptionsFile(u8s(dir / (base + ".srt")));
    if (m_exportFlags["stems"]) queueStems(u8s(dir), base);
    if (m_exportFlags["shorts"]) queueShorts(u8s(dir), base);
    if (!m_exportFlags["media"]) {
        m_host.invalidate();
        return;
    }
    // An image sequence writes a folder of frames; every other format writes one file.
    const bool sequence = f.group == "sequence";
    const std::string path = sequence ? u8s(dir) : u8s(dir / (base + "." + f.extension));
    if (!sequence && fs::exists(u8p(path), ec) &&
        m_host.ask("Export", "\"" + u8s(u8p(path).filename()) + "\" is already there. Replace it?", 2) != 0)
        return;
    if (queued) {  // two jobs that write one file would leave only the second
        const auto q = Json::parse(qd_export_queue_list_json(m_project));
        const bool taken = q && q.value().at("jobs").isArray() && std::ranges::any_of(q.value().at("jobs").asArray(), [&](const Json& j) {
            const std::string state = j.at("state").asString();
            return (state == "waiting" || state == "exporting") && j.at("path").asString() == path && (!sequence || j.at("format").asString() == f.id);
        });
        if (taken) {
            m_host.ask("Export", "The export queue already has a job that writes this file. Give this one another name.", 1);
            return;
        }
    }
    const std::string id = f.id, name = base;
    const int hardware = m_exportChoice["encoding"] == 0 ? 1 : 0;
    // The sound the page shows: the coding the container takes, at the bit rate chosen.
    std::string audioCodec;
    for (const auto& r : rows) {
        if (r.id != id) continue;
        std::vector<std::string> codecs;
        for (const auto& a : r.audioOptions) codecs.push_back(a.codec);
        if (!codecs.empty())
            audioCodec = codecs[std::size_t(std::clamp(m_exportChoice["aformat"], 0, int(codecs.size()) - 1))];
    }
    const int audioBitrate = 1000 * kAudioKbps[std::size_t(std::clamp(m_exportChoice["abitrate"], 0, int(std::size(kAudioKbps)) - 1))];
    // The rest of what the page shows, as the engine takes it.
    struct Rest { int rate = 0; double target = 0, most = 0; int silent = 0, keys = 0, width = 0, sampleRate = 0, channels = 0, previews = 0; std::string profile, coding, extras; } rest;
    if (f.group == "video") {
        const std::vector<int> widths = exportWidths(m_seqW, m_seqH);
        if (const int at = std::max(0, m_exportChoice["size"]); at < int(widths.size())) rest.width = widths[std::size_t(at)];
        if (f.codec != "prores_ks" && f.codec != "dnxhd") {
            rest.rate = m_exportChoice["rate"] == 0 ? 1 : 2;
            rest.target = m_exportNumber["target"];
            rest.most = std::max(rest.target, m_exportNumber["most"]);
            if (m_exportFlags["keys"]) rest.keys = int(m_exportNumber["distance"]);
        }
        else if (f.codec == "prores_ks") rest.coding = kProRes[std::size_t(std::clamp(m_exportChoice["coding"], 0, int(std::size(kProRes)) - 1))].profile;
        else rest.coding = kDnx[std::size_t(std::clamp(m_exportChoice["coding"], 0, int(std::size(kDnx)) - 1))].profile;
        if (f.codec == "h264") rest.profile = kProfiles[std::size_t(std::clamp(m_exportChoice["profile"], 0, 2))];
        rest.previews = m_exportFlags["previews"] ? 1 : 0;
        rest.silent = !m_exportFlags.count("sound") || m_exportFlags["sound"] ? 0 : 1;
    }
    if (audioCodec != "libopus") rest.sampleRate = kSampleRates[std::size_t(std::clamp(m_exportChoice["arate"], 0, 2))];
    rest.channels = m_exportChoice["channels"] == 1 ? 1 : m_exportChoice["channels"] == 3 ? m_mixChannels : 2;
    const bool addToProject = m_exportFlags["import"] && !sequence;
    // What there is to show and to import afterwards: the file, or one for each channel.
    std::vector<std::string> landed{path};
    if (f.group == "audio" && m_exportChoice["channels"] == 2) {
        const std::size_t dot = path.size() - f.extension.size() - 1;
        landed.clear();
        static constexpr const char* kPlaces[] = {"L", "R", "C", "LFE", "Ls", "Rs"};  // as the engine names them (channelPath)
        const bool places = m_mixFormat == "stereo" || m_mixFormat == "5.1";
        for (int c = 0; c < m_mixChannels; ++c) landed.push_back(path.substr(0, dot) + "_" + (places ? kPlaces[c] : std::to_string(c + 1)) + path.substr(dot));
    }
    rest.extras = exportExtras(f.group);
    const auto [rangeIn, rangeOut] = exportSpan();
    const bool inOut = rangeIn > 0 || rangeOut < m_duration;
    const double from = inOut ? rangeIn : 0.0;
    const double to = inOut ? rangeOut : 0.0;
    // Points into the strings it was made from, which stay where they are for as long as it is used.
    const auto options = [](const std::string& path, const std::string& name, const std::string& id, const std::string& audioCodec, const Rest& rest,
                            int crf, int hardware, int audioBitrate, double from, double to) {
        qd_export_options o{};
        o.path = path.c_str();
        o.name = name.c_str();
        o.format = id.c_str();
        o.profile = rest.coding.c_str();
        o.extras = rest.extras.c_str();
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
        o.rate_control = rest.rate;
        o.target_mbps = rest.target;
        o.max_mbps = rest.most;
        o.key_frame_distance = rest.keys;
        o.video_profile = rest.profile.c_str();
        o.width = rest.width;
        o.audio_sample_rate = rest.sampleRate;
        o.audio_channels = rest.channels;
        o.use_previews = rest.previews;
        o.no_audio = rest.silent;
        return o;
    };
    if (queued) {
        const auto o = options(path, name, id, audioCodec, rest, crf, hardware, audioBitrate, from, to);
        const qd_id job = qd_export_queue_add(m_project, m_seq, &o);
        if (!job || qd_export_queue_start(m_project) != 1) {
            m_host.ask("Export", "The export failed:\n" + std::string(qd_last_error()), 1);
            return;
        }
        m_queueOpen.insert(job);
        if (addToProject) m_queueImports[job] = landed;
        if (std::ranges::any_of(kServices, [&](const Service& t) { return m_exportFlags[t.key]; })) m_queueSends[job] = landed.front();
        logEvent("Added to the export queue", u8s(u8p(path).filename()));
        m_mode = "edit";  // the work goes on; the queue's panel is there to be seen
        if (checked("Export Queue")) workspaceCall("workspace.activate", "\"panel\":\"export_queue\"");
        else openPanelById("export_queue");
        m_host.invalidate();
        return;
    }
    if (m_pb) qd_playback_pause(m_pb);
    m_exporting = true;
    m_exportProgress = 0;
    beginWork("Exporting", u8s(u8p(path).filename()));
    if (f.group != "audio" && f.group != "still") m_work.frames = std::llround((rangeOut - rangeIn) * m_fps);
    if (m_exportThread.joinable()) m_exportThread.join();
    m_exportThread = std::thread([this, options, path, name, id, crf, hardware, from, to, audioCodec, audioBitrate, rest, addToProject, landed] {
        struct Ctx { Editor* e; };
        Ctx ctx{this};
        char encoder[64] = {};
        const auto o = options(path, name, id, audioCodec, rest, crf, hardware, audioBitrate, from, to);
        const int ok = qd_export_run(m_project, m_seq, &o, encoder, int(sizeof encoder),
                                     [](double p, void* user) {
                                         auto* e = static_cast<Ctx*>(user)->e;
                                         e->m_host.post([e, p] { e->m_exportProgress = p; e->sendCancel(); e->m_host.invalidate(); });
                                     },
                                     &ctx);
        const std::string err = ok == 1 ? std::string() : std::string(qd_last_error());
        m_host.post([this, path = landed.front(), landed, err, addToProject] {
            if (m_exportThread.joinable()) m_exportThread.join();
            m_exporting = false;
            m_host.invalidate();
            const WorkEnd end = endWork();
            if (end == WorkEnd::Quitting || (end == WorkEnd::Cancelled && !err.empty())) return;
            if (err.empty() && addToProject) importFiles(landed);
            logEvent(err.empty() ? "Export finished" : "Export failed", err.empty() ? u8s(u8p(path).filename()) : err);
            if (!err.empty()) m_host.ask("Export", "The export failed:\n" + err, 1);
            else if (sendToServices(path)) return;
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
    // A new project's one sequence, still empty, becomes this one; a second beside an empty first helps nobody.
    if (m_seq && m_sequences.size() == 1 && m_clips.empty()) {
        int sound = 48000;
        (void)qd_sequence_format(m_project, m_seq, nullptr, nullptr, nullptr, nullptr, &sound);
        if (qd_sequence_set_format(m_project, m_seq, w, h, num, den, sound, 0) == 1 && qd_sequence_rename(m_project, m_seq, name.c_str()) == 1) refresh();
    } else {
        createSequence(name, w, h, num, den);
    }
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
