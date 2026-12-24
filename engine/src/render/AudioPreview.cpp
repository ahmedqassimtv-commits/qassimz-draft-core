// Draft Core engine (EffectDraft Suite) - sound mixed ahead of time. See AudioPreview.h.
#include "qd/render/AudioPreview.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <shared_mutex>

#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

namespace qd {
namespace fs = std::filesystem;

namespace {

uint64_t mixed(uint64_t h, const std::string& s) {
    for (const char c : s) h = (h ^ uint64_t(static_cast<unsigned char>(c))) * 1099511628211ull;
    return (h ^ s.size()) * 1099511628211ull;
}

// Everything heard in a sequence, and in the sequences inside it. False: something in it changes without telling (a
// sequence of another document).
bool hear(const Project& project, const Sequence& seq, uint64_t& h, int depth) {
    if (depth > 8) return false;
    h = mixed(h, std::to_string(seq.audioFormat.sampleRate) + "/" + std::to_string(seq.audioFormat.channels));
    for (const auto* list : {&seq.videoTracks, &seq.audioTracks})
        for (const auto& t : *list) {
            Json track = Json::object();
            track["muted"] = t->muted;
            track["solo"] = t->solo;
            track["volume"] = double(t->volumeDb);
            track["pan"] = double(t->pan);
            Json fx = Json::array();
            for (const auto& e : t->audioEffects) fx.push(e->toJson());
            track["effects"] = std::move(fx);
            h = mixed(h, track.dump(0));
            for (const auto& c : t->clips) {
                if (!c->enabled || !c->useAudio || c->kind == Clip::Kind::Generator || c->kind == Clip::Kind::Adjustment) continue;
                if (c->kind == Clip::Kind::Linked) return false;
                Json one = c->toJson();
                for (const char* seen : {"motion", "effects", "label", "name", "markers"}) one[seen] = Json();
                h = mixed(h, one.dump(0));
                if (c->kind == Clip::Kind::Media) {
                    std::error_code a, b;
                    const auto file = fs::u8path(c->mediaPath);
                    const auto when = fs::last_write_time(file, a);
                    const auto bytes = fs::file_size(file, b);
                    h = mixed(h, std::to_string(a ? 0 : when.time_since_epoch().count()) + ":" + std::to_string(b ? 0 : bytes) +
                                     (project.media.isOffline(c->mediaPath) ? ":offline" : ""));
                } else if (c->kind == Clip::Kind::Nested) {
                    const auto inside = project.findSequence(c->nestedSequence);
                    if (!inside || !hear(project, *inside, h, depth + 1)) return false;
                }
            }
        }
    return true;
}

int64_t samplesAt(Time t, int rate) { return int64_t(std::llround((t * Rational(rate)).toDouble())); }

}  // namespace

AudioPreview::AudioPreview(std::string directory) : m_dir(std::move(directory)) {}

AudioPreview::~AudioPreview() {
    std::lock_guard lock(m_mutex);
    while (!m_parts.empty()) removeLocked(m_parts.size() - 1);
}

void AudioPreview::removeLocked(std::size_t i) {
    std::error_code ec;
    fs::remove(fs::u8path(m_parts[i].file), ec);
    m_parts.erase(m_parts.begin() + std::ptrdiff_t(i));
}

uint64_t AudioPreview::heardIn(const Project& project, const Sequence& seq) {
    // The answer stands until one of the project's sequences changes: a nested one counts too.
    uint64_t at = 1469598103934665603ull;
    for (const auto& s : project.sequences) at = (at ^ (s->id + s->revision * 31)) * 1099511628211ull;
    if (m_heardOf == seq.id && m_heardAt == at) return m_heard;
    uint64_t h = 1469598103934665603ull;
    const bool told = hear(project, seq, h, 0);
    m_heardOf = seq.id;
    m_heardAt = at;
    m_heard = told ? (h ? h : 1) : 0;
    return m_heard;
}

Result<void> AudioPreview::render(Project& project, const Sequence& seq, Time from, Time to, const std::function<void(double)>& onProgress,
                                  const std::atomic<bool>* cancel) {
    if (to <= from) return makeError("there is nothing to render");
    Part part;
    {
        std::shared_lock project_lock(project.lock);
        std::lock_guard lock(m_mutex);
        part.heard = heardIn(project, seq);
        part.sequence = seq.id;
        part.format = seq.audioFormat;
    }
    if (!part.heard) return makeError("the sound of a sequence linked from another document cannot be rendered ahead");
    const int rate = part.format.sampleRate;
    part.first = samplesAt(from, rate);
    part.frames = samplesAt(to, rate) - part.first;
    std::error_code ec;
    fs::create_directories(fs::u8path(m_dir), ec);
    part.file = m_dir + "/mix-" + std::to_string(generateId()) + ".f32";
    const auto fail = [&](const std::string& why) {
        std::error_code gone;
        fs::remove(fs::u8path(part.file), gone);
        return makeError(why);
    };
    {
        std::ofstream out(fs::u8path(part.file), std::ios::binary);
        if (!out) return makeError("the render folder cannot be written");
        Renderer renderer(project);
        renderer.setUseAudioPreview(false);
        renderer.setUseProxies(false);
        for (int64_t done = 0; done < part.frames;) {
            if (cancel && *cancel) {
                out.close();
                return fail("cancelled");
            }
            const std::size_t n = std::size_t(std::min<int64_t>(rate, part.frames - done));
            Result<AudioBuffer> sound = makeError("");
            {
                std::shared_lock lock(project.lock);
                sound = renderer.renderAudio(seq, Time(Rational(part.first + done, rate)), n);
            }
            if (!sound) {
                out.close();
                return fail(sound.error().message);
            }
            out.write(reinterpret_cast<const char*>(sound.value().data()), std::streamsize(sound.value().samples().size() * sizeof(float)));
            done += int64_t(n);
            if (onProgress) onProgress(double(done) / double(part.frames));
        }
        out.flush();
        if (!out) {
            out.close();
            return fail("the disk is full");
        }
    }
    std::shared_lock project_lock(project.lock);
    std::lock_guard lock(m_mutex);
    if (heardIn(project, seq) != part.heard) return fail("the sound was changed while it was being rendered");
    // What it replaces, and what no longer fits, goes.
    for (std::size_t i = m_parts.size(); i-- > 0;) {
        const Part& p = m_parts[i];
        if (p.sequence == part.sequence &&
            (p.heard != part.heard || (p.first >= part.first && p.first + p.frames <= part.first + part.frames)))
            removeLocked(i);
    }
    m_parts.push_back(std::move(part));
    return {};
}

std::optional<AudioBuffer> AudioPreview::read(const Project& project, const Sequence& seq, Time start, std::size_t frames) {
    std::lock_guard lock(m_mutex);
    if (std::ranges::none_of(m_parts, [&](const Part& p) { return p.sequence == seq.id; })) return std::nullopt;
    const uint64_t heard = heardIn(project, seq);
    const int64_t first = samplesAt(start, seq.audioFormat.sampleRate);
    for (const Part& p : m_parts) {
        if (p.sequence != seq.id || p.heard != heard || first < p.first || first + int64_t(frames) > p.first + p.frames) continue;
        AudioBuffer out(frames, p.format.channels);
        std::ifstream in(fs::u8path(p.file), std::ios::binary);
        const std::streamsize bytes = std::streamsize(out.samples().size() * sizeof(float));
        in.seekg(std::streamoff((first - p.first) * p.format.channels * int64_t(sizeof(float))));
        if (in.read(reinterpret_cast<char*>(out.data()), bytes) && in.gcount() == bytes) return out;
        return std::nullopt;  // the file went away: mixed live again
    }
    return std::nullopt;
}

std::size_t AudioPreview::ready(const Project& project, const Sequence& seq) {
    std::lock_guard lock(m_mutex);
    const uint64_t heard = heardIn(project, seq);
    return std::size_t(std::ranges::count_if(m_parts, [&](const Part& p) { return p.sequence == seq.id && p.heard == heard; }));
}

}  // namespace qd
