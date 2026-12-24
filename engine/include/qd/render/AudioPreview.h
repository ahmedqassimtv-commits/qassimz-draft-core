#pragma once
// Draft Core engine (EffectDraft Suite) - sound mixed ahead of time (Sequence > Render Audio). The mix of a stretch of a
// sequence is written once and played from there, so tracks with heavy effects cost nothing while they play. A stretch
// is used only while everything that is heard in the sequence is still what it was when it was mixed.
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "qd/audio/AudioBuffer.h"
#include "qd/core/Id.h"
#include "qd/core/Result.h"
#include "qd/core/Time.h"

namespace qd {

class Project;
class Sequence;

class AudioPreview {
public:
    // Files go into `directory`, and are removed when this is.
    explicit AudioPreview(std::string directory);
    ~AudioPreview();
    AudioPreview(const AudioPreview&) = delete;
    AudioPreview& operator=(const AudioPreview&) = delete;

    // Mixes [from, to) and keeps it. Blocks; the project's lock is taken shared for a second of sound at a time.
    Result<void> render(Project& project, const Sequence& seq, Time from, Time to, const std::function<void(double)>& onProgress = {},
                        const std::atomic<bool>* cancel = nullptr);
    // The sound of a stretch that is mixed, or nothing. The project's lock is held by the caller.
    std::optional<AudioBuffer> read(const Project& project, const Sequence& seq, Time start, std::size_t frames);
    // How many mixed stretches still fit the sequence.
    std::size_t ready(const Project& project, const Sequence& seq);

private:
    struct Part {
        ObjectId sequence = 0;
        uint64_t heard = 0;        // what was mixed (heardIn)
        int64_t first = 0, frames = 0;  // samples of the sequence
        AudioFormat format;
        std::string file;
    };
    // A number that changes with anything heard in the sequence, and with nothing that is only seen; 0: it cannot be told.
    uint64_t heardIn(const Project& project, const Sequence& seq);
    void removeLocked(std::size_t i);

    std::string m_dir;
    std::mutex m_mutex;
    std::vector<Part> m_parts;
    ObjectId m_heardOf = 0;  // the last answer of heardIn, with the revisions it was given for
    uint64_t m_heardAt = 0, m_heard = 0;
};

}  // namespace qd
