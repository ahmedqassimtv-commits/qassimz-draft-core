#pragma once
// Draft Core engine (EffectDraft Suite) - real-time playback.
//
//   ┌─────────────┐  frames ahead of the playhead  ┌──────────────┐
//   │ video worker ├──┐                            │              │
//   │ video worker ├──┼───────────────────────────►│ frame buffer │──► frame()  (UI / program monitor)
//   │     ...      ├──┘  several frames at once    │              │
//   └─────────────┘                                └──────────────┘
//   ┌────────────┐  0.5 s of mixed audio ahead      ┌──────────────┐
//   │ audio thread├────────────────────────────────►│  ring buffer │──► pullAudio()  (audio device callback)
//   └────────────┘                                  └──────────────┘
//                         master clock = audio samples played (wall clock when no device pulls)
//
// The video picture follows the audio clock, like an NLE: if a frame isn't ready in time, the newest
// earlier frame stays on screen and the frame is counted as dropped - audio never stutters for video.
// Renders take Project::lock shared, edits take it exclusive; any edit (sequence revision change)
// drops buffered frames/audio so what you see and hear is always the current timeline.
#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

#include "qd/audio/Loudness.h"
#include "qd/render/Renderer.h"

namespace qd {

enum class PlayState { Paused, Playing };

// Live loudness of what the audio device has played (EBU R128 meter), like Premiere's Loudness Meter.
struct LoudnessLevels {
    double momentary = 0, shortTerm = 0, integrated = 0; // LUFS (-inf when not enough audio yet)
    double range = 0;                                    // LU
    double truePeak = 0, samplePeak = 0;                 // dBTP / dBFS since the last reset
    double seconds = 0;                                  // audio measured since the last reset
};

struct PlaybackStats {
    uint64_t framesRendered = 0;  // by the video thread
    uint64_t framesShown = 0;     // distinct frames handed to the display on time
    uint64_t framesDropped = 0;   // playhead frames that weren't ready when displayed
    uint64_t framesGivenUp = 0;   // begun, and left when the playhead had gone elsewhere
    uint64_t glimpses = 0;        // something near the playhead shown while its own frame was made
    uint64_t audioUnderruns = 0;  // device asked for audio the audio thread hadn't mixed yet
    double avgRenderMs = 0;       // per video frame
    size_t bufferedFrames = 0;
    double bufferedAudioSec = 0;
    bool audioClock = false;      // true while an audio device drives the clock
    std::string backend;          // "CPU" or "GPU: ..."
    int renderWorkers = 1;        // frames rendered at the same time
};

class PlaybackEngine {
public:
    struct Options {
        float quality = 0.5f;            // playback resolution (1, 0.5, 0.25) like Premiere's Full/Half/Quarter
        RenderBackend backend = RenderBackend::Auto;
        int framesAhead = 24;            // video prefetch while playing
        int renderWorkers = 0;           // frames rendered at the same time; 0 = from the performance profile
        int framesBehind = 6;            // kept for stepping back
        AudioFormat audio{48000, 2};     // device format for pullAudio
        double audioAheadSec = 0.5;
        bool loop = false;
    };

    PlaybackEngine(ProjectPtr project, SequencePtr sequence, Options options);
    ~PlaybackEngine();
    PlaybackEngine(const PlaybackEngine&) = delete;
    PlaybackEngine& operator=(const PlaybackEngine&) = delete;

    // Transport ---------------------------------------------------------------------------
    void play(double rate = 1.0);   // 1 = normal; 2, 4 = fast forward; -1, -2 = reverse (J/K/L). Audio plays at 1x only.
    void pause();
    void seek(Time t);              // also used for scrubbing: that frame is rendered first
    void refresh();                 // after an edit: the picture and the sound follow it, the clock goes on as it was
    void step(int frames);          // frame-by-frame (pauses)
    void setRange(std::optional<Time> in, std::optional<Time> out);  // in/out points
    void setLoop(bool loop);
    void setQuality(float quality); // drops buffered frames
    void setPausedQuality(float quality);  // standing still; 0: as while it plays
    // How large the picture stands on the screen, in its pixels. What was asked for is what is made; only when this computer
    // cannot make it in time while it plays is less made, and never less than can be seen there. 0, 0: always all of it.
    void setShownSize(int width, int height);
    float effectiveQuality() const;
    void setMuteEffects(bool on);   // the clips without their effects; drops buffered frames
    // Moves the playhead as seek() does and, when nothing plays, sounds a twentieth of a second of the mix there: what a
    // drag along the ruler or a step by a frame is heard as. Pieces follow one another; one is never cut short.
    void scrub(Time t);
    // The window can draw pictures from the graphics card: they are left there (Image::onCard), and what is fetched to
    // memory is only what somebody reads.
    void setPicturesOnCard(bool on) { m_onCard.store(on, std::memory_order_relaxed); }
    void setAlphaKept(bool on);         // the frames with nothing where nothing is, for looking at their alpha
    void setTransparencyGrid(bool on);  // a chequered floor where nothing covers the frame; the same
    void setOutputLatency(double seconds);  // audio device latency (keeps picture in sync with what is heard)
    // The user's own audio latency setting (Premiere: Preferences > Audio Hardware > Latency), added to what the
    // device reports: positive when the sound is heard later than the device says, so the picture waits for it.
    // Playback only; never part of an export. 0 by default.
    void setUserAudioOffset(double seconds);
    double userAudioOffset() const;

    PlayState state() const;
    double rate() const;
    Time position();                // current playhead
    int64_t positionFrame();

    // Consumers ---------------------------------------------------------------------------
    // Frame for the current playhead: never blocks. `frameIndex` receives the frame actually shown.
    ConstImagePtr frame(int64_t* frameIndex = nullptr);
    // The number of the picture frame() hands out now: another number whenever it is another picture. 0 = none.
    uint64_t picture();
    // Audio device callback: fills `frames` interleaved float frames (silence when paused/underrun).
    size_t pullAudio(float* interleaved, size_t frames);
    // What reaches the ears, and nothing else: the meters, the mix and an export go on as they are.
    enum class Heard { All, Left, Right, Nothing };
    void setHeard(Heard what) { m_ears.store(what, std::memory_order_relaxed); }
    // Blocks until the frame at the playhead is rendered (for tests, exports of a still, thumbnails).
    bool waitForFrame(int64_t frameIndex, int timeoutMs);

    PlaybackStats stats() const;
    LoudnessLevels loudness() const;
    void resetLoudness();
    // The peak of every strip of the mixer (a track, a submix, the mix) as it is heard now.
    MixMeters::Levels stripLevels();
    const Options& options() const { return m_opt; }

private:
    void videoLoop(size_t worker);
    void audioLoop();
    void scoutLoop();  // goes ahead to the next cuts, so the first picture after one is at hand
    size_t pullAudioLocked(float* interleaved, size_t frames); // m_mutex held
    std::atomic<Heard> m_ears{Heard::All};
    size_t pullScrubLocked(float* out, size_t frames);
    double clockSecondsLocked();       // m_mutex held
    double heardSecondsLocked();       // the sound's place, going evenly between the device's calls
    void reanchorLocked(double seconds);
    void flushAudioLocked(double seconds);
    // The timeline round a frame as it is drawn from: a copy, so that drawing holds up no edit and no edit holds up drawing.
    struct Pictures {
        std::shared_ptr<const Sequence> seq;
        uint64_t revision = 0;
        Time from, to;
    };
    std::shared_ptr<const Pictures> picturesAt(Time t);
    std::mutex m_picturesMutex;
    std::shared_ptr<const Pictures> m_pictures;
    void updateTimelineInfoLocked();   // duration / revision / fps, under the project lock
    int64_t frameOf(double seconds) const;
    double rangeIn() const;
    double rangeOut() const;

    ProjectPtr m_project;
    SequencePtr m_seq;
    Options m_opt;
    std::vector<std::unique_ptr<Renderer>> m_videoRenderers;  // one per worker (own caches, no lock contention)
    MixMeters m_strips;  // before the renderer that fills it
    Renderer m_audioRenderer;

    mutable std::mutex m_mutex;
    std::condition_variable m_wakeVideo, m_wakeAudio, m_wakeScout, m_frameReady;
    std::atomic<bool> m_quit{false};

    // transport (m_mutex)
    PlayState m_state = PlayState::Paused;
    double m_rate = 1.0;
    double m_anchorSec = 0;                              // sequence time at the anchor
    std::chrono::steady_clock::time_point m_anchorWall;  // wall time at the anchor
    uint64_t m_samplesSinceAnchor = 0;                   // pulled by the device since the anchor
    bool m_audioDriven = false;
    std::atomic<bool> m_onCard{false};
    bool m_muteEffects = false, m_grid = false, m_keepAlpha = false;
    std::vector<float> m_scrub;  // the piece being sounded, faded at both ends
    std::size_t m_scrubAt = 0;   // the next sample of it, counted over the channels
    bool m_scrubWanted = false;  // another when it is over and the mix is ready
    int64_t m_devicePiece = 0;                           // samples the device took in its last call
    double m_heard = 0;                                  // heardSecondsLocked: its last answer, and when it was given
    std::chrono::steady_clock::time_point m_heardAt{};
    double m_latency = 0;
    double m_userOffset = 0;
    std::optional<double> m_in, m_out;
    std::optional<int64_t> m_seekRequest;
    // What a frame being decoded is still wanted for, read without a lock from inside the reader: the last seek went to
    // m_aim, and it was the m_seeks-th. A frame begun since then is wanted, and an older one when it lies just after it.
    std::atomic<int64_t> m_aim{0};
    std::atomic<uint64_t> m_seeks{0};
    void aimLocked(int64_t frame);
    std::chrono::steady_clock::time_point m_soughtAt{};
    bool m_dragging = false;        // one seek close on another
    bool m_glimpsing = false;       // one worker is at it
    std::optional<int64_t> m_glimpsed;  // the frame that has had its glimpse

    // timeline snapshot (m_mutex)
    Rational m_fps{25};
    double m_duration = 0;
    uint64_t m_revision = 0;

    // video buffer (m_mutex)
    std::map<int64_t, ConstImagePtr> m_frames;
    int m_shownW = 0, m_shownH = 0, m_frameW = 0, m_frameH = 0;  // on the screen; the sequence's own
    float qualityLocked() const;
    float m_pausedQuality = 0;
    int m_lateFrames = 0;          // made slower than they are shown, one after the other
    bool m_eased = false;          // too slow at the size asked for: made at the size that is seen, until it plays again
    double m_recentMs = 0;          // what a frame has been taking lately
    uint64_t m_frameBytes = 0;      // what the last one takes in memory: how many are made ahead goes by it
    std::chrono::steady_clock::time_point m_lastRender{};
    bool m_released = false;        // nothing rendered for a while: the memory kept for the next frame was given back
    std::set<int64_t> m_rendering;  // frames a worker is rendering right now
    int64_t m_passedOver = -1;      // while playback is behind, the furthest frame it has skipped ahead to; a seek forgets it
    uint64_t m_framesRevision = 0;
    float m_framesQuality = 0;
    ConstImagePtr m_lastShown;
    ConstImagePtr m_numbered;       // the picture m_pictureNumber was given to (held, so its address is not used again)
    uint64_t m_pictureNumber = 0;
    int64_t m_lastShownIndex = -1;
    std::chrono::steady_clock::time_point m_audioQuietUntil{};
    uint64_t m_shownRevision = 0;  // the edit m_lastShown was made of
    void showWhatIsMadeLocked(int64_t index, const ConstImagePtr& picture, uint64_t revision);
    int64_t m_lastCountedIndex = -1;

    // audio ring (m_mutex)
    std::vector<float> m_ring;
    // live loudness of the audio handed to the device (own lock: metering runs outside m_mutex)
    mutable std::mutex m_meterMutex;
    audio::LoudnessMeter m_meter{48000, 2};
    size_t m_ringRead = 0, m_ringFill = 0;
    int64_t m_audioCursor = 0;   // next sample (sequence time) the audio thread will mix
    uint64_t m_audioRevision = 0;
    uint64_t m_audioGeneration = 0;  // bumped on flush so in-flight renders are discarded

    // stats (m_mutex)
    PlaybackStats m_stats;
    double m_renderMsTotal = 0;

    std::vector<std::thread> m_videoThreads;
    std::thread m_audioThread, m_scoutThread;
};

} // namespace qd
