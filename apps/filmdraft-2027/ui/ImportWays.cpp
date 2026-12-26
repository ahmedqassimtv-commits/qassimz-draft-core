// FilmDraft Pro 2027 - files that come in another way than one by one: numbered images as one clip, the layers of a
// Photoshop file each as a picture of its own, and the folders kept as favourites in the Media Browser.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"
#include "qassimz/draft.h"

namespace fd {
using namespace draftui;
using qd::Json;
namespace fs = std::filesystem;

namespace {
fs::path pathOf(const std::string& s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size())); }
std::string textOf(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}
bool digit(char c) { return c >= '0' && c <= '9'; }
qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : j.asU64(0); }
}  // namespace

// The images of the same name that follow this one by their number, without a gap: "shot_0001.png", "shot_0002.png"...
std::vector<std::string> Editor::numberedFrom(const std::string& first) {
    const fs::path file = pathOf(first);
    const std::string stem = textOf(file.stem()), ext = textOf(file.extension());
    std::size_t at = stem.size();
    while (at > 0 && digit(stem[at - 1])) --at;
    if (at == stem.size()) return {};
    std::map<long long, std::string> found;
    std::error_code ec;
    for (fs::directory_iterator it(file.parent_path(), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = textOf(it->path().stem());
        if (textOf(it->path().extension()) != ext || name.size() <= at || name.compare(0, at, stem, 0, at) != 0) continue;
        if (name.size() - at < 19 && std::all_of(name.begin() + std::ptrdiff_t(at), name.end(), digit)) found[std::atoll(name.c_str() + at)] = textOf(it->path());
    }
    std::vector<std::string> out;
    for (long long n = std::atoll(stem.c_str() + at); found.count(n); ++n) out.push_back(found[n]);
    return out;
}

// They become one film beside the project, a frame for each image, so that it plays like any other. The images are looked at
// by the isolated checker first, as every file that comes in.
void Editor::importNumbered(const std::string& first) {
    if (!m_project && !newProject()) return;
    const auto files = numberedFrom(first);
    if (files.size() < 2) return (void)m_host.ask("Import Image Sequence", shownText("There are no other images that follow this one by number."), 1);
    const double rate = std::clamp(std::atof(prefString("Media", "Indeterminate media timebase", "25").c_str()), 1.0, 240.0);
    const fs::path file = pathOf(first);
    std::string stem = textOf(file.stem());
    while (!stem.empty() && (digit(stem.back()) || stem.back() == '_' || stem.back() == '-' || stem.back() == '.')) stem.pop_back();
    if (stem.empty()) stem = "Image Sequence";
    const fs::path dir = m_projectPath.empty() ? pathOf(m_host.documentsDir()) / "FilmDraft Pro" / "Image Sequences" : pathOf(m_projectPath).parent_path() / "Image Sequences";
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::path to = dir / pathOf(stem + ".mov");
    for (int n = 2; fs::exists(to, ec); ++n) to = dir / pathOf(stem + " " + std::to_string(n) + ".mov");
    startSandbox();
    runWork("Import Image Sequence", stem + ", " + std::to_string(files.size()) + " " + shownText("images"), [this, files, rate, out = textOf(to)](const std::function<void(double)>& tell) -> std::string {
        if (m_sandboxStart.joinable()) m_sandboxStart.join();
        for (std::size_t i = 0; i < files.size(); ++i) {
            qd_sandbox_frame f{};
            if (const int v = qd_sandbox_first_frame(files[i].c_str(), &f); v != QD_SANDBOX_OK && v != QD_SANDBOX_UNSUPPORTED && v != QD_SANDBOX_UNAVAILABLE)
                return textOf(pathOf(files[i]).filename()) + ": " + (f.reason ? f.reason : "");
            if (i % 8 == 0) tell(0.3 * double(i) / double(files.size()));
        }
        qd_media_info info{};
        if (qd_media_probe(files.front().c_str(), &info) != 1 || info.width < 2) return qd_last_error();
        qd_project* p = qd_project_new("images");
        const int num = int(std::lround(rate * 1000)), den = 1000;
        const qd_id seq = qd_sequence_add(p, "images", info.width & ~1, info.height & ~1, num, den), v = qd_track_add(p, seq, QD_TRACK_VIDEO);
        std::string why;
        qd_history_group(p, 1, nullptr);
        for (std::size_t i = 0; i < files.size() && why.empty(); ++i)
            if (!qd_clip_add_media(p, seq, v, files[i].c_str(), double(i) / rate, 0, 1 / rate)) why = qd_last_error();
        qd_history_group(p, 0, nullptr);
        qd_export_options o{};
        o.path = out.c_str();
        o.format = "prores-mov";
        o.profile = "4444";
        o.no_audio = 1;
        struct Both { Editor* editor; const std::function<void(double)>* tell; qd_project* project; } both{this, &tell, p};
        const auto step = [](double done, void* user) {
            const Both& b = *static_cast<Both*>(user);
            (*b.tell)(0.3 + 0.7 * done);
            if (b.editor->m_workCancel) qd_export_cancel(b.project);
        };
        if (why.empty() && qd_export_run(p, seq, &o, nullptr, 0, step, &both) != 1) why = qd_last_error();
        qd_project_free(p);
        return why;
    }, [this, out = textOf(to)](const std::string& why) {
        if (!why.empty()) return (void)m_host.ask("Import Image Sequence", why, 1);
        importFiles({out});
    });
}

// The layers of a Photoshop file that is in the project: a bin with a picture for each, and a sequence with them one over the
// other as they lie in the file.
void Editor::importLayers(const std::string& file) {
    const fs::path name = pathOf(file).stem();
    const fs::path dir = (m_projectPath.empty() ? pathOf(m_host.documentsDir()) / "FilmDraft Pro" : pathOf(m_projectPath).parent_path()) / "Layers" / name;
    std::error_code ec;
    fs::create_directories(dir, ec);
    const auto got = Json::parse(qd_psd_layers(file.c_str(), textOf(dir).c_str()));
    if (!got || !got.value().at("layers").isArray() || got.value().at("layers").size() == 0) return (void)m_host.ask("Import Layers", got ? shownText("There are no layers with pixels in this file.") : std::string(qd_last_error()), 1);
    const Json doc = got.value();
    std::vector<std::string> files;
    for (const Json& l : doc.at("layers").asArray()) files.push_back(l.at("file").asString());
    importFiles(files);
    const Step step(*this);
    const qd_id bin = qd_bin_add(m_project, textOf(name).c_str(), 0);
    std::vector<qd_id> items;
    for (const MediaView& m : m_media)
        if (std::ranges::find(files, m.path) != files.end()) items.push_back(m.id);
    if (bin && !items.empty()) qd_panel_move(m_project, items.data(), int(items.size()), bin);
    const int w = std::max(2, int(doc.at("width").asInt())), h = std::max(2, int(doc.at("height").asInt()));
    const auto [num, den] = rateOf(m_fps > 0 ? m_fps : 25);
    const qd_id seq = qd_sequence_add(m_project, textOf(name).c_str(), w, h, num, den);
    const double length = std::max(0.04, std::atof(prefString("Timeline", "Still image", "5.00").c_str()));
    for (const Json& l : doc.at("layers").asArray()) {
        const qd_id track = qd_track_add(m_project, seq, QD_TRACK_VIDEO);
        qd_track_rename(m_project, seq, track, l.at("name").asString().c_str());
        const qd_id clip = qd_clip_add_media(m_project, seq, track, l.at("file").asString().c_str(), 0, 0, length);
        if (!clip) continue;
        qd_clip_set_motion(m_project, seq, clip, "opacity", l.at("opacity").asNumber(1), 0, -1, 0);
        qd_clip_set_blend(m_project, seq, clip, l.at("blend").asString().c_str());
        if (!l.at("visible").asBool(true)) qd_clip_set_enabled(m_project, seq, clip, 0);
    }
    edited();
    openSequence(seq);
}

std::vector<std::string> Editor::browseFavourites() const {
    std::vector<std::string> out;
    const std::string all = prefString("Media Browser", "Favourites", "");
    for (std::size_t at = 0; at < all.size();) {
        const std::size_t end = std::min(all.find('\n', at), all.size());
        if (end > at) out.push_back(all.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

void Editor::turnFavourite(const std::string& dir) {
    auto all = browseFavourites();
    if (const auto it = std::ranges::find(all, dir); it != all.end()) all.erase(it);
    else all.push_back(dir);
    std::string s;
    for (const auto& d : all) s += d + "\n";
    m_prefs[prefKey("Media Browser", "Favourites")] = s;
    savePrefs();
    m_host.invalidate();
}

}  // namespace fd
