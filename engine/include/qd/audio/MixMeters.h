#pragma once
// Draft Core engine (EffectDraft Suite) - how loud every strip of the mixer is. Playback mixes ahead of what is heard, so
// the levels are kept with the time they belong to and read at the playhead.
#include <array>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

#include "qd/audio/AudioBuffer.h"
#include "qd/audio/Channels.h"
#include "qd/core/Id.h"

namespace qd {

class MixMeters {
public:
    // How loud each channel of a strip was; at least two, so that one channel is read as both sides.
    struct Peaks {
        std::array<float, audio::kMostChannels> of{};
        int channels = 2;
        float operator[](std::size_t c) const { return of[c]; }
        float& operator[](std::size_t c) { return of[c]; }
    };
    using Levels = std::vector<std::pair<ObjectId, Peaks>>;

    // The peaks of one mixed piece, `first` samples into the sequence.
    void add(int64_t first, int64_t frames, int rate, Levels levels) {
        std::lock_guard lock(m_mutex);
        // Mixed again (an edit while it plays, or a jump back): what was kept from there on is of another mix.
        while (!m_pieces.empty() && (m_pieces.back().first >= first || m_pieces.back().rate != rate)) m_pieces.pop_back();
        m_pieces.push_back({first, frames, rate, std::move(levels)});
        while (m_pieces.size() > kKept) m_pieces.pop_front();
    }

    // The loudest of each strip in the `window` seconds before `time`.
    Levels at(double time, double window) const {
        std::lock_guard lock(m_mutex);
        Levels out;
        for (const Piece& p : m_pieces) {
            const double from = double(p.first) / p.rate, to = double(p.first + p.frames) / p.rate;
            if (from > time || to <= time - window) continue;
            for (const auto& [id, peak] : p.levels) {
                auto it = out.begin();
                while (it != out.end() && it->first != id) ++it;
                if (it == out.end()) out.push_back({id, peak});
                else
                    for (std::size_t c = 0; c < std::size_t(peak.channels); ++c) it->second[c] = it->second[c] < peak[c] ? peak[c] : it->second[c];
            }
        }
        return out;
    }

    void clear() {
        std::lock_guard lock(m_mutex);
        m_pieces.clear();
    }

    static Peaks peaksOf(const AudioBuffer& b) {
        Peaks top;
        const int ch = b.channels();
        top.channels = ch < 2 ? 2 : ch > audio::kMostChannels ? audio::kMostChannels : ch;
        const float* s = b.data();
        for (std::size_t i = 0; i < b.frames(); ++i, s += ch)
            for (std::size_t c = 0; c < std::size_t(top.channels); ++c) {
                const float v = s[ch > 1 ? c : 0], a = v < 0 ? -v : v;
                if (a > top[c]) top[c] = a;
            }
        return top;
    }

private:
    struct Piece {
        int64_t first = 0, frames = 0;
        int rate = 48000;
        Levels levels;
    };
    static constexpr std::size_t kKept = 512;
    mutable std::mutex m_mutex;
    std::deque<Piece> m_pieces;
};

}  // namespace qd
