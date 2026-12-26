// EffectDraft Suite - C API of stills: small pictures from many media files, made on one thread and kept for drawing.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "qassimz/draft.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"

namespace {

using Clock = std::chrono::steady_clock;

struct Still {
    std::vector<std::uint8_t> px;  // empty: there is no picture at that time, and it is not asked for again
    int w = 0, h = 0;
};
using StillPtr = std::shared_ptr<const Still>;

struct Key {
    std::string path;
    int height = 0;
    std::int64_t ms = 0;  // a thousandth of a second is finer than any frame
    auto operator<=>(const Key&) const = default;
};

std::int64_t msOf(double t) { return static_cast<std::int64_t>(std::llround(std::max(0.0, t) * 1000)); }

} // namespace

struct qd_stills {
    explicit qd_stills(std::size_t bytes) : budget(bytes) { worker = std::thread([this] { run(); }); }
    ~qd_stills() {
        { std::lock_guard lock(m); stop = true; }
        wake.notify_all();
        worker.join();
    }
    qd_stills(const qd_stills&) = delete;
    qd_stills& operator=(const qd_stills&) = delete;

    struct Kept { StillPtr still; std::uint64_t used = 0; };
    struct Open { std::string path, space; std::unique_ptr<qd::MediaReader> reader; };  // no reader: the file does not open

    // What to make next. Only what was asked for lately counts: a drawing asks again for all it shows, so what the view
    // has left behind is dropped. Within a file time goes forward, because going back costs the decoder a seek.
    bool next(Key& out) {
        const auto latest = std::max_element(wanted.begin(), wanted.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        if (latest == wanted.end()) return false;
        const auto since = latest->second - std::chrono::milliseconds(400);
        std::erase_if(wanted, [&](const auto& w) { return w.second < since; });
        auto pick = wanted.lower_bound(last);
        if (pick == wanted.end() || pick->first.path != last.path) {
            pick = wanted.lower_bound(Key{last.path, 0, 0});
            if (pick == wanted.end()) pick = wanted.begin();
        }
        out = last = pick->first;
        wanted.erase(pick);
        return true;
    }

    std::string spaceOf(const std::string& path) const {  // m is held
        const auto it = spaces.find(path);
        return it == spaces.end() ? std::string() : it->second;
    }

    qd::MediaReader* readerFor(const std::string& path, const std::string& space) {
        readers.remove_if([&](const Open& o) { return o.path == path && o.space != space; });
        for (auto it = readers.begin(); it != readers.end(); ++it)
            if (it->path == path) {
                readers.splice(readers.begin(), readers, it);
                return readers.front().reader.get();
            }
        auto got = qd::openMediaReader(path);
        if (got && !space.empty()) got.value()->setColor({space, false, qd::color::ToneMap::Filmic});
        readers.push_front({path, space, got ? std::move(got.value()) : nullptr});
        if (readers.size() > 4) readers.pop_back();
        return readers.front().reader.get();
    }

    Still make(const Key& k, const std::string& space) {
        Still s;
        qd::MediaReader* reader = readerFor(k.path, space);
        if (!reader || !reader->info().hasVideo || reader->info().width <= 0 || reader->info().height <= 0) return s;
        const qd::MediaInfo& info = reader->info();
        const double t = info.isStill ? 0 : std::clamp(static_cast<double>(k.ms) / 1000, 0.0, std::max(0.0, info.duration.toDouble() - 0.001));
        auto frame = reader->videoFrame(qd::Rational(static_cast<std::int64_t>(std::llround(t * 1000)), 1000));
        if (!frame || !frame.value()) return s;
        const double scale = std::min(1.0, static_cast<double>(k.height) / info.height);
        s.w = std::max(1, static_cast<int>(std::lround(info.width * scale)));
        s.h = std::max(1, static_cast<int>(std::lround(info.height * scale)));
        s.px.resize(static_cast<std::size_t>(s.w) * static_cast<std::size_t>(s.h) * 4);
        const qd::Image& src = *frame.value();
        if (src.width() == s.w && src.height() == s.h) src.toRGBA8(s.px.data(), s.w * 4);
        else qd::ops::thumbnail(src, s.w, s.h).toRGBA8(s.px.data(), s.w * 4);
        return s;
    }

    void run() {
        for (;;) {
            Key k;
            std::string space;
            {
                std::unique_lock lock(m);
                wake.wait(lock, [this] { return stop || !wanted.empty(); });
                if (stop) return;
                if (!next(k)) continue;
                making = k;
                space = spaceOf(k.path);
            }
            auto made = std::make_shared<Still>();
            try {
                *made = make(k, space);
            } catch (const std::exception&) {
                *made = {};  // a file that breaks its decoder has no picture; the drawing shows the clip without one
            }
            std::lock_guard lock(m);
            making = {};
            if (space != spaceOf(k.path)) continue;  // read in another space meanwhile: it is asked for again
            bytes += made->px.size();
            kept[k] = {std::move(made), ++clock};
            while (bytes > budget && kept.size() > 1) {
                const auto oldest = std::min_element(kept.begin(), kept.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
                bytes -= oldest->second.still->px.size();
                kept.erase(oldest);
            }
            ++revision;
        }
    }

    const std::size_t budget;
    std::mutex m;
    std::condition_variable wake;
    bool stop = false;
    std::map<Key, Clock::time_point> wanted;
    std::map<Key, Kept> kept;
    std::map<std::string, std::string> spaces;  // by path; none: the file's own
    std::size_t bytes = 0;
    std::uint64_t clock = 0;
    Key last, making;
    std::list<Open> readers;  // the worker's own
    StillPtr lent;            // what the last answer points into
    std::atomic<unsigned> revision{0};
    std::thread worker;  // last: it uses everything above
};

extern "C" {

qd_stills* qd_stills_new(int megabytes) {
    try {
        return new qd_stills(static_cast<std::size_t>(std::clamp(megabytes, 1, 4096)) << 20);
    } catch (...) {
        return nullptr;
    }
}

void qd_stills_free(qd_stills* s) { delete s; }

unsigned qd_stills_revision(qd_stills* s) { return s ? s->revision.load() : 0; }

int qd_stills_get(qd_stills* s, const char* path, double time, double within, int height, const uint8_t** rgba, int* w, int* h) {
    if (rgba) *rgba = nullptr;
    if (!s || !path || !*path || height < 1 || height > 2160 || !std::isfinite(time) || !rgba || !w || !h) return 0;
    try {
        const Key k{path, height, msOf(time)};
        std::unique_lock lock(s->m);
        const auto lend = [&](qd_stills::Kept& found) {
            found.used = ++s->clock;
            s->lent = found.still;
            *rgba = s->lent->px.data();
            *w = s->lent->w;
            *h = s->lent->h;
        };
        if (const auto it = s->kept.find(k); it != s->kept.end()) {
            if (it->second.still->px.empty()) return -1;
            lend(it->second);
            return 1;
        }
        if (s->making != k) s->wanted[k] = Clock::now();
        // Until it is made, the nearest one there is, whatever size it was made at.
        qd_stills::Kept* best = nullptr;
        double off = std::max(0.0, within) * 1000 + 0.5;
        for (auto it = s->kept.lower_bound(Key{k.path, 0, 0}); it != s->kept.end() && it->first.path == k.path; ++it) {
            const double d = std::fabs(static_cast<double>(it->first.ms - k.ms));
            if (d < off && !it->second.still->px.empty()) off = d, best = &it->second;
        }
        if (best) lend(*best);
        lock.unlock();
        s->wake.notify_one();
        return best ? 2 : 0;
    } catch (...) {
        return 0;
    }
}

void qd_stills_color(qd_stills* s, const char* path, const char* space) {
    if (!s || !path) return;
    try {
        std::lock_guard lock(s->m);
        const std::string to = space ? space : "";
        if (s->spaceOf(path) == to) return;
        if (to.empty()) s->spaces.erase(path);
        else s->spaces[path] = to;
        for (auto it = s->kept.lower_bound(Key{path, 0, 0}); it != s->kept.end() && it->first.path == path;) {
            s->bytes -= it->second.still->px.size();
            it = s->kept.erase(it);
        }
        ++s->revision;
    } catch (...) {
    }
}

} // extern "C"
