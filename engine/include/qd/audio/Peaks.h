#pragma once
// Draft Core engine - the picture of a sound, measured from its samples.
//
// Peaks holds the lowest and highest sample and the energy of every stretch of a file, at several lengths of stretch,
// so any part of it can be drawn at any zoom from a few reads. Nothing in it is guessed: a column of a waveform is the
// extremes of exactly the samples that fall under it. Closer in than the shortest stretch, the samples themselves are
// read (measure()).
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "qd/core/Result.h"

namespace qd {
class AudioBuffer;
class MediaReader;
}

namespace qd::audio {

struct Peak {
    float low = 0, high = 0;  // the extremes, -1..1 nominal; a float file may go past it
    float energy = 0;         // mean of the squares; its root is the RMS
};

// The extremes of columns laid evenly over [from, to) seconds, straight from samples that start at `start` seconds.
std::vector<Peak> measure(const AudioBuffer& samples, double start, int rate, int channel, double from, double to, int columns);

class Peaks {
public:
    static constexpr int kStretch = 256;  // samples of the shortest stretch
    static constexpr int kStep = 4;       // each level's stretch is this many of the one below

    // The whole file at its own rate, one or two channels. Can run while another thread draws what is ready.
    // `cancel` ends it early with an error.
    Result<void> build(MediaReader& reader, const std::atomic<bool>* cancel = nullptr);

    int rate() const { return m_rate.load(); }
    int channels() const { return m_channels.load(); }
    double seconds() const { return m_seconds.load(); }
    double ready() const;  // seconds measured so far, from the start

    // One Peak for each of `columns` even parts of [from, to) seconds. Parts not measured yet, or outside the file,
    // are silent. False when a column is shorter than a stretch: the samples should be asked instead.
    bool columns(int channel, double from, double to, int columns, std::vector<Peak>& out) const;

    // Kept beside the media cache, so a file is measured once. `key` says which file and which version of it.
    Result<void> save(const std::string& path, const std::string& key) const;
    Result<void> load(const std::string& path, const std::string& key);

private:
    struct Level { std::vector<Peak> peaks; };  // interleaved by channel
    void addUpper();

    mutable std::mutex m_lock;
    std::vector<Level> m_levels;
    std::atomic<int> m_rate{0}, m_channels{0};
    std::atomic<double> m_seconds{0};
    std::size_t m_done = 0;  // stretches of level 0, per channel
};

} // namespace qd::audio
