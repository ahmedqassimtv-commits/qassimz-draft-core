// FilmDraft Pro 2027 - Markers, History, Info (boards Markers, HistoryInfo), Metadata (board Metadata) and the Media
// Browser (board MediaBrowser): what the project, the sequence and this computer really hold.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;
namespace fs = std::filesystem;

namespace {
std::string tc(double seconds, double fps) {
    if (seconds < 0) seconds = 0;
    const long long rate = std::max(1LL, (long long)std::lround(fps));
    const long long total = (long long)std::floor(seconds * fps + 1e-6);
    char buf[96];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld:%02lld", total / rate / 3600, (total / rate / 60) % 60, (total / rate) % 60, total % rate);
    return buf;
}
fs::path u8p(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
std::string u8s(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
}  // namespace

Color markerColor(const std::string& c) {
    if (c == "red") return rgb(0xDF3422);
    if (c == "purple") return rgb(0x9A7FD6);
    if (c == "orange") return rgb(0xF0A34A);
    if (c == "yellow") return rgb(0xE8C23A);
    if (c == "white") return rgb(0xFFFFFF);
    if (c == "blue") return rgb(0x2F86CF);
    if (c == "cyan") return rgb(0x2EC4B0);
    return rgb(0x099D59);
}

void Editor::searchField(const std::string& id, const Rect& r, std::string_view placeholder) {
    fieldBox(id, r, false, true);
    icon("search", {r.x + kSmall.edge, r.y + (r.h - kSmall.icon) / 2, kSmall.icon, kSmall.icon}, ControlInk::hint);
    const float in = kSmall.edge + kSmall.icon + kSmall.gap;
    text(placeholder, {r.x + in, r.y + (r.h - kSmall.line) / 2, r.w - in - kSmall.edge, kSmall.line}, kSmall.font, ControlInk::hint);
    hit(r, id, Cursor::IBeam);
}

void Editor::searchField(const std::string& id, const Rect& r, std::string& value, std::string_view placeholder) {
    const bool editing = m_editId == id;
    fieldBox(id, r, editing, true);
    icon("search", {r.x + kSmall.edge, r.y + (r.h - kSmall.icon) / 2, kSmall.icon, kSmall.icon}, ControlInk::hint);
    const float in = kSmall.edge + kSmall.icon + kSmall.gap;
    const Rect line{r.x + in, r.y + (r.h - kSmall.line) / 2, r.w - in - kSmall.edge, kSmall.line};
    if (value.empty() && !editing) text(placeholder, line, kSmall.font, ControlInk::hint);
    fieldLine(id, value, line, r, kSmall.font, ControlInk::ink);
}

// ---------------------------------------------------------------- Markers
void Editor::paintMarkers(const Rect& b) {
    m_c->fillRect({b.x, b.y + 40, b.w, 1}, T(C::barBorder));
    searchField("mk:search", {b.x + 10, b.y + 8, std::max(80.f, b.w - 178), 24}, "Search markers");
    dropdown("mk:scope", {b.right() - 160, b.y + 8, 150, 24}, "Sequence markers", nullptr);
    m_c->fillRect({b.x, b.y + 69, b.w, 1}, T(C::barBorder));
    const std::string count = std::to_string(m_markers.size()) + (m_markers.size() == 1 ? " marker" : " markers");
    text(count, {b.x + 10, b.y + 48, b.w - 20, 13}, 11, C::textFaint, 400, 2);
    if (!m_project || m_markers.empty()) {
        text(m_project ? "No markers yet: press M to add one at the playhead" : "", {b.x, b.y + 100, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    float y = b.y + 70;
    m_c->pushClip({b.x, y, b.w, b.bottom() - y});
    for (const auto& mk : m_markers) {
        const double t = mk.at("time").asNumber(), d = mk.at("duration").asNumber();
        const std::string comment = mk.at("comment").isString() ? mk.at("comment").asString() : "";
        const float h = comment.empty() ? 57.f : 77.f;
        const bool current = std::fabs(m_position - t) < 0.5 / m_fps;
        const std::string id = "mk:" + mk.at("id").asString();
        const std::string mid = mk.at("id").asString();
        const bool selected = !m_selectedMarker.empty() && m_selectedMarker == mid;
        if (current) m_c->fillRect({b.x, y, b.w, h}, T(rgba(0xF0A34A1F)));
        else hoverGround(id, {b.x, y, b.w, h}, 0, C::hoverFill);
        if (selected) m_c->fillRect({b.x, y, 3, h}, T(C::accent));  // the one Clear Selected Marker and Edit Marker act on
        m_c->fillRect({b.x, y + h - 1, b.w, 1}, T(C::barBorder));
        m_c->fillRoundRect({b.x + 14, y + 12, 10, 10}, 2, markerColor(mk.at("color").asString()));
        const std::string name = mk.at("name").isString() && !mk.at("name").asString().empty() ? mk.at("name").asString() : "Marker";
        std::string type = mk.at("type").isString() ? mk.at("type").asString() : "comment";
        if (!type.empty()) type[0] = char(std::toupper(static_cast<unsigned char>(type[0])));
        const float tw = measure(type, 10.5f) + 12;
        text(name, {b.x + 34, y + 11, b.w - 34 - tw - 20, 14}, 12, C::textStrong, 600);
        text("In " + tc(t, m_fps), {b.x + 34, y + 31, 90, 13}, 10.5f, C::textMuted);
        text("Dur " + tc(d, m_fps), {b.x + 114, y + 31, 100, 13}, 10.5f, C::textFaint);
        if (!comment.empty()) text(comment, {b.x + 34, y + 51, b.w - 46, 14}, 11.5f, C::textMuted);
        m_c->fillRoundRect({b.right() - 12 - tw, y + 10, tw, 18}, 3, T(C::control));
        text(type, {b.right() - 12 - tw, y + 10, tw, 18}, 10.5f, C::text, 400, 1);
        hit({b.x, y, b.w, h}, id).down = [this, t, mid](const Mouse&) {
            m_selectedMarker = mid;
            seek(t);
        };
        y += h;
        if (y > b.bottom()) break;
    }
    m_c->popClip();
}

// ---------------------------------------------------------------- History
void Editor::paintHistory(const Rect& b) {
    if (!m_project) return;
    const Json h = Json::parse(qd_bridge_call(m_project, R"({"id":1,"method":"history.list","params":{}})", "project.read")).value().at("result");
    const auto& steps = h.at("steps").isArray() ? h.at("steps").asArray() : Json::Array{};
    const int done = int(h.at("done").asInt());
    float y = b.y + 6;
    m_c->pushClip({b.x, b.y, b.w, b.h - 31});
    // The project as opened, then each step; the current one amber, undone ones dimmed.
    auto row = [&](const std::string& name, int doneAfter) {
        const bool current = doneAfter == done, undone = doneAfter > done;
        const std::string id = "hist:" + std::to_string(doneAfter);
        if (current) m_c->fillRect({b.x, y, b.w, 24}, T(C::accent));
        else hoverGround(id, {b.x, y, b.w, 24}, 0, C::hoverFill);
        icon("history", {b.x + 10, y + 5, 14, 14}, current ? C::onAccent : undone ? C::textOff : C::textMuted);
        text(name, {b.x + 30, y + 5, b.w - 40, 14}, 12, current ? C::onAccent : undone ? C::textOff : C::text);
        hit({b.x, y, b.w, 24}, id).down = [this, doneAfter](const Mouse&) {
            const std::string q = "{\"id\":1,\"method\":\"history.goto\",\"params\":{\"done\":" + std::to_string(doneAfter) + "}}";
            qd_bridge_call(m_project, q.c_str(), "project.read,project.write");
            edited();
        };
        y += 24;
    };
    row(m_projectPath.empty() ? "New" : "Open", 0);
    for (std::size_t i = 0; i < steps.size(); ++i) row(steps[i].asString(), int(i) + 1);
    m_c->popClip();
    m_c->fillRect({b.x, b.bottom() - 31, b.w, 1}, T(C::barBorder));
    iconButton("hist:clear", "trash", {b.right() - 32, b.bottom() - 27, 24, 24}, 14, C::textMuted, [this] {
        if (m_host.ask("History", "Forget every step? They can no longer be undone.", 2) == 0) {
            qd_history_clear(m_project);
            m_host.invalidate();
        }
    });
}

// ---------------------------------------------------------------- Info
void Editor::paintInfo(const Rect& b) {
    float y = b.y + 11;
    auto line = [&](const std::string& label, const std::string& value, Color c = C::text) {
        text(label, {b.x + 12, y, 100, 14}, 12, C::textFaint);
        text(value, {b.x + 116, y, S::fit(b.w - 126), 14}, 12, c);
        y += 22;
    };
    // The selected Project item or clip's media.
    std::string path, name;
    if (m_selectedMedia >= 0) {
        path = m_media[std::size_t(m_selectedMedia)].path;
        name = m_media[std::size_t(m_selectedMedia)].name;
    } else if (!m_clipInfo.isNull() && m_clipInfo.isObject()) {
        path = m_clipInfo.at("media").asString();
        name = m_clipInfo.at("name").asString();
    }
    if (!path.empty()) {
        auto& info = m_probe[path];
        if (!info.done) {
            info.done = true;
            info.ok = qd_media_probe(path.c_str(), &info.info) == 1;
        }
        text(name, {b.x + 12, y, b.w - 24, 14}, 12, C::textStrong, 600);
        y += 26;
        if (info.ok) {
            const auto& mi = info.info;
            line("Type", mi.has_video ? (mi.duration > 0 ? "Movie" : "Still image") : "Audio");
            if (mi.has_video) {
                line("Video", std::to_string(mi.width) + " × " + std::to_string(mi.height) + " · " + mi.video_codec);
                char f[32];
                std::snprintf(f, sizeof f, "%.2f fps", mi.fps);
                line("Frame rate", f);
            }
            if (mi.has_audio)
                line("Audio", std::to_string(mi.sample_rate) + " Hz · " + (mi.channels == 1 ? "Mono" : mi.channels == 2 ? "Stereo" : std::to_string(mi.channels) + " channels"));
            line("Duration", tc(mi.duration, mi.fps > 0 ? mi.fps : m_fps));
        } else {
            line("Media", "Offline", C::renderRed);
        }
        m_c->fillRect({b.x + 12, y + 4, b.w - 24, 1}, T(C::fieldRing));
        y += 16;
    }
    if (!m_project) return;
    text(m_seqName, {b.x + 12, y, b.w - 24, 14}, 12, C::textStrong, 600);
    y += 26;
    line("Current", tc(m_position, m_fps), C::accent);
    // Each track: the source time under the playhead.
    for (const auto& t : m_tracks) {
        std::string v = "—";
        for (const auto& c : m_clips)
            if (&m_tracks[c.track] == &t && m_position >= c.start && m_position < c.start + c.duration) v = tc(c.sourceIn + m_position - c.start, m_fps);
        line((t.video ? "Video " : "Audio ") + t.label.substr(1), v);
        if (y > b.bottom() - 16) break;
    }
}

// ---------------------------------------------------------------- Metadata
void Editor::paintMetadata(const Rect& b) {
    searchField("md:search", {b.x + 10, b.y + 8, b.w - 20, 24}, "Search");
    m_c->fillRect({b.x, b.y + 40, b.w, 1}, T(C::barBorder));
    std::string path, name;
    int label = 0;
    if (m_selectedMedia >= 0) {
        path = m_media[std::size_t(m_selectedMedia)].path;
        name = m_media[std::size_t(m_selectedMedia)].name;
        label = m_media[std::size_t(m_selectedMedia)].label;
    } else if (!m_clipInfo.isNull() && m_clipInfo.isObject()) {
        path = m_clipInfo.at("media").asString();
        name = m_clipInfo.at("name").asString();
    }
    if (path.empty()) {
        text("Select a clip or a Project item", {b.x, b.y + 80, b.w, 16}, 12, C::textOff, 400, 1);
        return;
    }
    float y = b.y + 41;
    const float vx = b.x + 138, vw = b.w - 148;
    auto section = [&](const std::string& title) {
        icon("chevron-down", {b.x + 12, y + 13, 10, 10}, C::textMuted);
        text(title, {b.x + 27, y + 11, b.w - 40, 14}, 12, C::textStrong, 600);
        y += 39;
    };
    auto row = [&](const char* l, const std::string& v, bool field, Color c = C::text) {
        text(l, {b.x + 10, y - 3, 124, 14}, 12, C::textMuted);
        if (field) {
            m_c->fillRoundRect({vx, y - 8, vw, 24}, 4, T(C::field));
            text(v, {vx + 8, y - 3, vw - 16, 14}, 12, c);
        } else {
            text(v, {vx, y - 3, vw, 14}, 12, c);
        }
        y += 28;
    };
    section("Clip: " + name);
    row("Name", name, true);
    row("Label", label > 0 && label <= int(std::size(kLabels)) ? std::string(kLabels[label - 1].name) : "None", false);
    row("Media Start", tc(0, m_fps), false);
    row("Description", "", true);
    row("Scene", "", true);
    row("Shot", "", true);
    m_c->fillRect({b.x, y - 6, b.w, 1}, T(C::barBorder));
    section("File: " + u8s(u8p(path).filename()));
    auto& info = m_probe[path];
    if (!info.done) {
        info.done = true;
        info.ok = qd_media_probe(path.c_str(), &info.info) == 1;
    }
    if (info.ok) {
        row("Codec", info.info.has_video ? info.info.video_codec : info.info.audio_codec, false);
        if (info.info.has_video) row("Size", std::to_string(info.info.width) + " × " + std::to_string(info.info.height), false);
    }
    std::error_code ec;
    const auto when = fs::last_write_time(u8p(path), ec);
    if (!ec) {
        const std::time_t tt = std::chrono::system_clock::to_time_t(std::chrono::clock_cast<std::chrono::system_clock>(when));
        std::tm tmv{};
#ifdef _WIN32
        localtime_s(&tmv, &tt);
#else
        localtime_r(&tt, &tmv);
#endif
        char buf[64];
        std::strftime(buf, sizeof buf, "%d %b %Y, %H:%M", &tmv);
        row("Modified", buf, false);
    }
    row("Location", u8s(u8p(path).parent_path()), false, C::textMuted);
}

}  // namespace fd
