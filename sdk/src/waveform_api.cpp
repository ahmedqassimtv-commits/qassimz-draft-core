// EffectDraft Suite - C API of waveforms: a file's sound measured once on its own thread and read at any zoom.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "qassimz/draft.h"
#include "qd/audio/AudioBuffer.h"
#include "qd/audio/Peaks.h"
#include "qd/media/Media.h"

namespace {

namespace fs = std::filesystem;

// Paths are UTF-8 everywhere in the engine; Windows opens them by their wide name.
std::filesystem::path utf8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

struct Samples {
    double start = 0, seconds = 0;
    qd::AudioBuffer data;
    bool covers(double from, double to) const { return seconds > 0 && from >= start - 1e-9 && to <= start + seconds + 1e-9; }
};

// Which file this is and which version of it: a file saved again has another size or time.
std::string keyOf(const fs::path& p) {
    std::error_code ec;
    const auto size = fs::file_size(p, ec);
    const auto time = ec ? fs::file_time_type{} : fs::last_write_time(p, ec);
    const auto name = fs::absolute(p, ec).u8string();
    return std::string(name.begin(), name.end()) + "|" + std::to_string(size) + "|" + std::to_string(time.time_since_epoch().count());
}

std::string cacheFile(const std::string& dir, const std::string& key) {
    std::uint64_t h = 1469598103934665603ull;  // FNV-1a: a file name, not a promise; the whole key is checked on loading
    for (const char c : key) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.edpeak", static_cast<unsigned long long>(h));
    const auto s = (utf8(dir) / name).u8string();
    return std::string(s.begin(), s.end());
}

} // namespace

struct qd_waveform {
    qd_waveform(std::string file, std::string dir) : path(std::move(file)), cache(std::move(dir)) {
        worker = std::thread([this] { run(); });
    }
    ~qd_waveform() {
        stop = true;
        { std::lock_guard lock(m); }
        wake.notify_all();
        worker.join();
    }
    qd_waveform(const qd_waveform&) = delete;
    qd_waveform& operator=(const qd_waveform&) = delete;

    void fail(std::string why) {
        std::lock_guard lock(m);
        error = std::move(why);
        state = -1;
        ++revision;
    }

    void run() {
        try {
            const std::string key = keyOf(utf8(path)), kept = cache.empty() ? std::string() : cacheFile(cache, key);
            const bool known = !kept.empty() && peaks.load(kept, key);
            if (known) {
                state = 1;
                ++revision;
            }
            auto reader = qd::openMediaReader(path);
            if (!reader) return known ? void() : fail(reader.error().message);
            if (!known) {
                if (auto r = peaks.build(*reader.value(), &stop); !r) return stop ? void() : fail(r.error().message);
                if (!kept.empty()) {
                    // A cache that cannot be written costs the next opening its time and nothing else.
                    std::error_code ec;
                    fs::create_directories(utf8(cache), ec);
                    (void)peaks.save(kept, key);
                }
                state = 1;
                ++revision;
            }
            serve(*reader.value());
        } catch (const std::exception& e) {
            fail(e.what());
        } catch (...) {
            fail("the sound could not be measured");
        }
    }

    // Close in, the samples of what is on screen, with as much again either side so a scroll stays inside them.
    void serve(qd::MediaReader& reader) {
        for (;;) {
            double from = 0, to = 0;
            {
                std::unique_lock lock(m);
                wake.wait(lock, [this] { return stop || wanted; });
                if (stop) return;
                from = wanted->first;
                to = wanted->second;
                wanted.reset();
                if (samples.covers(from, to)) continue;
            }
            const int rate = peaks.rate();
            const double around = std::max(0.25, to - from), start = std::max(0.0, std::floor((from - around) * rate) / rate);
            const double end = std::min(peaks.seconds(), to + around);
            const auto frames = static_cast<std::size_t>(std::max(1.0, std::ceil((end - start) * rate)));
            auto got = reader.audio(qd::Rational(static_cast<std::int64_t>(std::llround(start * rate)), rate), frames, {rate, peaks.channels()});
            std::lock_guard lock(m);
            if (!got) { failedAt = from; continue; }  // the measured stretches are drawn instead
            samples.data = std::move(got.value());
            samples.start = start;
            samples.seconds = static_cast<double>(frames) / rate;
            ++revision;
        }
    }

    const std::string path, cache;
    qd::audio::Peaks peaks;
    std::atomic<int> state{0};
    std::atomic<unsigned> revision{0};
    std::atomic<bool> stop{false};
    std::mutex m;
    std::condition_variable wake;
    std::optional<std::pair<double, double>> wanted;
    double failedAt = -1;
    Samples samples;
    std::string error;
    std::thread worker;  // last: it uses everything above
};

extern "C" {

qd_waveform* qd_waveform_open(const char* path, const char* cache_dir) {
    if (!path || !*path) return nullptr;
    try {
        return new qd_waveform(path, cache_dir ? cache_dir : "");
    } catch (...) {
        return nullptr;
    }
}

void qd_waveform_free(qd_waveform* w) { delete w; }

int qd_waveform_status(qd_waveform* w, double* seconds, double* ready, int* channels, int* rate) {
    if (!w) return -1;
    if (seconds) *seconds = w->peaks.seconds();
    if (ready) *ready = w->peaks.ready();
    if (channels) *channels = w->peaks.channels();
    if (rate) *rate = w->peaks.rate();
    return w->state;
}

const char* qd_waveform_error(qd_waveform* w) {
    static thread_local std::string text;
    if (!w) return "no waveform";
    try {
        std::lock_guard lock(w->m);
        text = w->error;
    } catch (...) {
        return "";
    }
    return text.c_str();
}

unsigned qd_waveform_revision(qd_waveform* w) { return w ? w->revision.load() : 0; }

int qd_waveform_columns(qd_waveform* w, int channel, double from, double to, int columns, qd_peak* out) {
    if (!w || !out || columns <= 0 || !(to > from)) return 0;
    try {
        std::vector<qd::audio::Peak> got;
        if (!w->peaks.columns(channel, from, to, columns, got) && w->state == 1) {
            const double lo = std::max(0.0, from), hi = std::min(w->peaks.seconds(), to);
            if (hi > lo) {
                std::unique_lock lock(w->m);
                if (w->samples.covers(lo, hi)) {
                    got = qd::audio::measure(w->samples.data, w->samples.start, w->peaks.rate(), channel, from, to, columns);
                } else if (w->failedAt != lo) {
                    w->wanted = {lo, hi};
                    lock.unlock();
                    w->wake.notify_one();
                }
            }
        }
        for (int i = 0; i < columns; ++i) {
            const auto& p = got[static_cast<std::size_t>(i)];
            out[i] = {p.low, p.high, std::sqrt(p.energy)};
        }
        return 1;
    } catch (...) {
        return 0;
    }
}

} // extern "C"
