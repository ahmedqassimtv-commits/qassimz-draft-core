// FotoDraft 2027 - saving beside the work: a file is written from a copy of the document that shares its pixels, on
// another thread, while this one goes on. The same way what was not saved yet is kept every few minutes, and offered
// again if the program ends before it was.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

#include "Editor.h"
#include "qassimz/draft_photo.h"

namespace foto {
using qd::Json;

namespace {
std::filesystem::path fileAt(const std::string& utf8) { return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())); }
std::string textOf(const std::filesystem::path& p) { const auto u = p.u8string(); return {u.begin(), u.end()}; }
}  // namespace

bool Editor::write(const std::string& path, bool copy, bool silent) {
    Doc* d = doc();
    if (!d) return false;
    if (std::ranges::any_of(m_jobs, [&](const Job& j) { return j.path == path; })) finishJobs(true);  // two never write one file
    std::shared_ptr<qd_photo> still(qd_photo_snapshot(d->photo.get()), Free{});
    if (!still) return fails();
    Job j;
    j.doc = d->key;
    j.step = static_cast<int>(m_info.at("historyIndex").asNumber());
    j.path = path;
    j.name = path.substr(path.find_last_of("/\\") + 1);
    j.copy = copy;
    j.silent = silent;
    j.done = std::async(std::launch::async, [still = std::move(still), path]() -> std::pair<bool, std::string> {
        const bool ok = qd_photo_save(still.get(), path.c_str(), 92) != 0;
        return {ok, ok ? qd_photo_notes_json(still.get()) : qd_photo_last_error()};
    });
    m_jobs.push_back(std::move(j));
    if (!turnedOn("file.background") && !silent) finishJobs(true);
    redraw();
    return true;
}

void Editor::finishJobs(bool wait) {
    for (std::size_t i = 0; i < m_jobs.size();) {
        if (!wait && m_jobs[i].done.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { ++i; continue; }
        Job j = std::move(m_jobs[i]);
        m_jobs.erase(m_jobs.begin() + static_cast<std::ptrdiff_t>(i));
        const auto [ok, said] = j.done.get();
        if (j.silent) continue;
        if (!ok) { say("\"" + j.name + "\" was not saved: " + said); continue; }
        const auto d = std::ranges::find(m_docs, j.doc, &Doc::key);
        if (d != m_docs.end() && !j.copy) {
            qd_photo_mark_saved_at(d->photo.get(), j.step);
            forgetSafe(j.doc);
        }
        auto notes = Json::parse(said);
        say(notes && notes->isArray() && notes->size() ? notes->asArray()[0].asString() : (j.copy ? "Saved a copy: " : "Saved ") + j.name);
        if (d != m_docs.end() && d->photo.get() == photo()) refresh();
    }
}

void Editor::keepSafe() {
    const std::string dir = folder("recovery");
    if (dir.empty()) return;
    const std::size_t was = m_at;
    for (std::size_t i = 0; i < m_docs.size(); ++i) {
        Doc& d = m_docs[i];
        auto info = Json::parse(qd_photo_json(d.photo.get()));
        if (!info || !info->at("dirty").asBool()) continue;
        const std::string state = std::to_string(info->at("history").size()) + ":" + std::to_string(static_cast<int>(info->at("historyIndex").asNumber()));
        if (state == d.kept) continue;  // nothing happened since
        d.kept = state;
        const std::string file = dir + "/" + std::to_string(m_host.number()) + "-" + std::to_string(d.key) + ".ftd";
        m_at = i;
        const bool begun = write(file, true, true);
        m_at = was;
        if (!begun) continue;
        std::ofstream out(fileAt(file + ".json"), std::ios::binary | std::ios::trunc);
        out << object({{"name", Json(d.name)}, {"path", Json(d.path)}, {"when", Json(static_cast<double>(std::time(nullptr)))}, {"program", Json(m_host.number())}}).dump(0);
    }
}
void Editor::forgetSafe(std::uint64_t key) {
    if (!key || m_paths.settings.empty()) return;
    const std::string file = folder("recovery") + "/" + std::to_string(m_host.number()) + "-" + std::to_string(key) + ".ftd";
    if (std::ranges::any_of(m_jobs, [&](const Job& j) { return j.path == file; })) finishJobs(true);
    std::error_code e;
    std::filesystem::remove(fileAt(file), e);
    std::filesystem::remove(fileAt(file + ".json"), e);
    if (const auto d = std::ranges::find(m_docs, key, &Doc::key); d != m_docs.end()) d->kept.clear();
}
void Editor::lookForLost() {
    const std::string dir = folder("recovery");
    if (dir.empty()) return;
    std::error_code e;
    for (const auto& f : std::filesystem::directory_iterator(fileAt(dir), e)) {
        if (f.path().extension() != ".json") continue;
        std::ifstream in(f.path(), std::ios::binary);
        auto j = Json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
        std::filesystem::path picture = f.path();
        picture.replace_extension();
        if (!j || !j->isObject() || !std::filesystem::exists(picture, e)) continue;
        if (m_host.running(static_cast<int>(j->at("program").asNumber()))) continue;  // another window's, which is still at work
        m_lost.push_back({textOf(picture), j->at("name").asString(), j->at("path").asString(), static_cast<std::int64_t>(j->at("when").asNumber())});
    }
    std::ranges::sort(m_lost, std::greater{}, &Lost::when);
}

}  // namespace foto
