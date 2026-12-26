// Draft Core engine (EffectDraft Suite) - real-time playback implementation.
#include "qd/playback/Playback.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <shared_mutex>
#include <tuple>
#include <utility>

#include "qd/core/JobSystem.h"
#include "qd/core/Log.h"
#include "qd/core/MemoryBudget.h"
#include "qd/perf/Profile.h"

namespace qd {

using Clock = std::chrono::steady_clock;

namespace {
double secondsSince(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
constexpr size_t kAudioBlock = 1024;
constexpr double kIdleSeconds = 20;      // paused with nothing to render for this long: memory kept for speed is given back
constexpr double kKeptThroughAnEdit = 0.08;  // seconds of the sound already mixed that an edit while it plays leaves alone
constexpr std::chrono::milliseconds kQuietAfterEdit{200};
constexpr double kDragSeconds = 0.1;     // seeks no farther apart than this are one drag
constexpr int kStillWanted = 6;          // frames after the playhead that a decode begun for another place may go on to
constexpr double kDeviceTimeout = 0.25;  // no pull for this long -> back to the wall clock

// The last cut on any video track at or before a frame, and the first one after it.
std::pair<int64_t, int64_t> cutsAround(const Sequence& seq, int64_t frame) {
    std::pair cuts{std::numeric_limits<int64_t>::min(), std::numeric_limits<int64_t>::max()};
    for (const auto& track : seq.videoTracks) {
        if (!track || track->muted) continue;
        for (const auto& clip : track->clips) {
            if (!clip || !clip->enabled) continue;
            for (const Time& t : {clip->start, clip->end()}) {
                const int64_t at = seq.frameRate.frameAt(t);
                if (at <= frame) cuts.first = std::max(cuts.first, at);
                else cuts.second = std::min(cuts.second, at);
            }
        }
    }
    return cuts;
}
} // namespace

PlaybackEngine::PlaybackEngine(ProjectPtr project, SequencePtr sequence, Options options)
    : m_project(std::move(project)), m_seq(std::move(sequence)), m_opt(options),
      m_audioRenderer(*m_project) {
    m_audioRenderer.setMeters(&m_strips);
    m_meter = audio::LoudnessMeter(m_opt.audio.sampleRate, m_opt.audio.channels);
    {
        std::shared_lock pl(m_project->lock);
        m_fps = m_seq->frameRate.fps;
        m_frameW = m_seq->width, m_frameH = m_seq->height;
        m_duration = m_seq->duration().toDouble();
        m_revision = m_seq->revision;
        m_opt.audio = m_seq->audioFormat;  // pullAudio delivers the sequence's format
    }
    if (m_opt.audio.sampleRate <= 0) m_opt.audio.sampleRate = 48000;
    if (m_opt.audio.channels <= 0) m_opt.audio.channels = 2;
    const size_t capFrames = size_t(std::ceil(m_opt.audio.sampleRate * (m_opt.audioAheadSec * 2 + 0.25)));
    m_ring.assign(capFrames * size_t(m_opt.audio.channels), 0.0f);
    m_anchorWall = Clock::now();
    int workers = m_opt.renderWorkers > 0 ? m_opt.renderWorkers : perf::currentProfile().renderWorkers;
    workers = std::clamp(workers, 1, 8);
    m_opt.renderWorkers = workers;
    for (int i = 0; i < workers; ++i) m_videoRenderers.push_back(std::make_unique<Renderer>(*m_project));
    for (int i = 0; i < workers; ++i) m_videoThreads.emplace_back([this, i] { videoLoop(size_t(i)); });
    m_audioThread = std::thread([this] { audioLoop(); });
    m_scoutThread = std::thread([this] { scoutLoop(); });
}

PlaybackEngine::~PlaybackEngine() {
    m_quit = true;
    m_wakeVideo.notify_all();
    m_wakeAudio.notify_all();
    for (auto& t : m_videoThreads)
        if (t.joinable()) t.join();
    m_wakeScout.notify_all();
    if (m_audioThread.joinable()) m_audioThread.join();
    if (m_scoutThread.joinable()) m_scoutThread.join();
}

// ---------------------------------------------------------------- clock & transport

int64_t PlaybackEngine::frameOf(double s) const { return int64_t(std::floor(s * m_fps.toDouble() + 1e-6)); }
double PlaybackEngine::rangeIn() const { return std::clamp(m_in.value_or(0.0), 0.0, std::max(0.0, m_duration)); }
double PlaybackEngine::rangeOut() const {
    const double out = m_out.value_or(m_duration);
    return std::clamp(out, rangeIn(), std::max(0.0, m_duration));
}

void PlaybackEngine::reanchorLocked(double s) {
    m_anchorSec = s;
    m_anchorWall = Clock::now();
    m_samplesSinceAnchor = 0;
    m_heardAt = {};
}

void PlaybackEngine::flushAudioLocked(double s) {
    m_ringRead = m_ringFill = 0;
    m_audioCursor = int64_t(std::llround(s * m_opt.audio.sampleRate));
    ++m_audioGeneration;
    m_wakeAudio.notify_all();
}

// The device takes sound in pieces, ten milliseconds or more at a time, and not evenly. Read as it stands, its clock
// goes in leaps, and a playhead drawn by it shivers when the timeline is looked at closely. So the time goes at the
// speed of the wall clock, drawn gently to one piece behind what the device has taken (that piece is only now being
// heard), and never past what it has taken: when the device stops, the time stops on the last sample it was given.
double PlaybackEngine::heardSecondsLocked() {
    const double taken = double(m_samplesSinceAnchor) / m_opt.audio.sampleRate, piece = double(m_devicePiece) / m_opt.audio.sampleRate;
    const auto now = Clock::now();
    const double passed = m_heardAt == Clock::time_point{} ? -1 : std::chrono::duration<double>(now - m_heardAt).count();
    m_heardAt = now;
    if (passed < 0 || passed > 0.5 || taken - m_heard > 0.12 + piece) return m_heard = taken;  // first asked, or far behind
    const double going = m_heard + passed;
    m_heard = std::max(m_heard, std::min(taken, going + (taken - piece - going) * (1 - std::exp(-passed / 0.3))));
    return m_heard;
}

double PlaybackEngine::clockSecondsLocked() {
    if (m_state != PlayState::Playing) return m_anchorSec;
    double t;
    if (m_audioDriven && m_rate == 1.0) {
        t = m_anchorSec + std::max(0.0, heardSecondsLocked() - m_latency - m_userOffset);
    } else {
        t = m_anchorSec + secondsSince(m_anchorWall) * m_rate;
    }
    const double in = rangeIn(), out = rangeOut();
    const double lastFrame = std::max(in, out - m_fps.inverse().toDouble());
    if (m_rate > 0 && t >= out) {
        if (m_opt.loop && out > in) {
            reanchorLocked(in);
            flushAudioLocked(in);
            m_audioDriven = false;
            t = in;
        } else {
            m_state = PlayState::Paused;
            m_anchorSec = t = lastFrame;
        }
    } else if (m_rate < 0 && t <= in) {
        m_state = PlayState::Paused;
        m_anchorSec = t = in;
    }
    return t;
}

void PlaybackEngine::play(double rate) {
    if (rate == 0) { pause(); return; }
    std::lock_guard lk(m_mutex);
    double pos = clockSecondsLocked();
    const double lastFrame = std::max(rangeIn(), rangeOut() - m_fps.inverse().toDouble());
    if (rate > 0 && pos >= lastFrame - 1e-9) pos = rangeIn();  // play from the start when parked at the end
    if (rate < 0 && pos <= rangeIn() + 1e-9) pos = lastFrame;
    m_rate = rate;
    m_state = PlayState::Playing;
    m_eased = false;
    m_lateFrames = 0;
    m_audioDriven = false;
    reanchorLocked(pos);
    // Pre-roll: while paused the audio thread already mixed from the playhead; keep it if it still starts here.
    const int64_t want = int64_t(std::llround(pos * m_opt.audio.sampleRate));
    if (rate != 1.0 || m_audioCursor - int64_t(m_ringFill) != want) flushAudioLocked(pos);
    m_wakeVideo.notify_all();
    m_wakeAudio.notify_all();
}

void PlaybackEngine::pause() {
    std::lock_guard lk(m_mutex);
    const double pos = clockSecondsLocked();
    m_state = PlayState::Paused;
    m_rate = 1.0;
    reanchorLocked(pos);
    flushAudioLocked(pos);  // pre-roll restarts at the new playhead
    m_wakeVideo.notify_all();
}

void PlaybackEngine::seek(Time t) {
    // The sequence's length now, not as the video thread last saw it: a clip added a moment ago (while paused,
    // with the video thread asleep) must be reachable at once. Project lock first and alone, as the video thread
    // takes it, never together with m_mutex.
    double duration;
    {
        std::shared_lock pl(m_project->lock);
        duration = m_seq->duration().toDouble();
    }
    std::lock_guard lk(m_mutex);
    m_duration = duration;
    const double s = std::clamp(t.toDouble(), 0.0, std::max(0.0, m_duration));
    reanchorLocked(s);
    m_audioDriven = false;
    flushAudioLocked(s);
    m_passedOver = -1;
    aimLocked(frameOf(s));
    m_wakeVideo.notify_all();
}

void PlaybackEngine::aimLocked(int64_t frame) {
    const auto now = Clock::now();
    m_dragging = m_soughtAt != Clock::time_point{} && now - m_soughtAt < std::chrono::duration<double>(kDragSeconds);
    m_soughtAt = now;
    m_seekRequest = frame;
    m_glimpsed.reset();
    m_aim.store(frame, std::memory_order_relaxed);
    m_seeks.fetch_add(1, std::memory_order_release);  // after the aim: whoever sees the number sees the aim it goes with
}

// Something in the sequence was changed. The clock is not touched: going back to where the window last saw the playhead
// threw away the sound that was ready and set the playhead back a little, every time a control moved while it played.
void PlaybackEngine::refresh() {
    double duration;
    {
        std::shared_lock pl(m_project->lock);
        duration = m_seq->duration().toDouble();
    }
    std::lock_guard lk(m_mutex);
    m_duration = duration;
    if (m_state != PlayState::Playing) {
        const double s = std::clamp(clockSecondsLocked(), 0.0, std::max(0.0, m_duration));
        reanchorLocked(s);
        m_audioDriven = false;
        flushAudioLocked(s);  // what play() would start with is of before the edit...
        m_audioQuietUntil = Clock::now() + kQuietAfterEdit;  // ...and is mixed once the hand rests, not for each move of it
        m_passedOver = -1;
        m_seekRequest = frameOf(s);
    }
    m_wakeVideo.notify_all();
}

void PlaybackEngine::scrub(Time t) {
    seek(t);
    std::lock_guard lk(m_mutex);
    if (m_state != PlayState::Playing) m_scrubWanted = true;
}

// The next samples of a scrub into `out`, which is silent.
size_t PlaybackEngine::pullScrubLocked(float* out, size_t frames) {
    const std::size_t ch = std::size_t(m_opt.audio.channels), length = std::size_t(m_opt.audio.sampleRate / 20), fade = length / 10, cap = m_ring.size() / ch;
    size_t done = 0;
    while (done < frames) {
        if (m_scrubAt >= m_scrub.size()) {
            if (!m_scrubWanted || m_ringFill < length) break;  // the mix there is still being made
            m_scrub.resize(length * ch);
            for (std::size_t i = 0; i < length; ++i) {
                const float gain = std::min({1.0f, float(i + 1) / float(fade), float(length - i) / float(fade)});
                for (std::size_t c = 0; c < ch; ++c) m_scrub[i * ch + c] = gain * m_ring[((m_ringRead + i) % cap) * ch + c];
            }
            m_scrubAt = 0;
            m_scrubWanted = false;
        }
        const std::size_t n = std::min((frames - done) * ch, m_scrub.size() - m_scrubAt);
        std::copy_n(m_scrub.begin() + std::ptrdiff_t(m_scrubAt), n, out + done * ch);
        m_scrubAt += n;
        done += n / ch;
    }
    return done;
}

void PlaybackEngine::step(int frames) {
    Time target;
    {
        std::lock_guard lk(m_mutex);
        const double pos = clockSecondsLocked();
        m_state = PlayState::Paused;
        const int64_t f = std::max<int64_t>(0, frameOf(pos) + frames);
        target = Rational(f) * m_fps.inverse();
    }
    seek(target);
}

void PlaybackEngine::setRange(std::optional<Time> in, std::optional<Time> out) {
    std::lock_guard lk(m_mutex);
    m_in = in ? std::optional<double>(in->toDouble()) : std::nullopt;
    m_out = out ? std::optional<double>(out->toDouble()) : std::nullopt;
    m_wakeVideo.notify_all();
}

void PlaybackEngine::setLoop(bool loop) {
    std::lock_guard lk(m_mutex);
    m_opt.loop = loop;
}

void PlaybackEngine::setQuality(float q) {
    std::lock_guard lk(m_mutex);
    m_opt.quality = std::clamp(q, 0.0625f, 1.0f);
    m_eased = false;
    m_lateFrames = 0;
    m_frames.clear();
    m_framesQuality = qualityLocked();
    m_wakeVideo.notify_all();
}

void PlaybackEngine::setPausedQuality(float q) {
    std::lock_guard lk(m_mutex);
    const float was = qualityLocked();
    m_pausedQuality = q <= 0 ? 0 : std::clamp(q, 0.0625f, 1.0f);
    if (qualityLocked() == was) return;
    m_frames.clear();
    m_framesQuality = qualityLocked();
    m_wakeVideo.notify_all();
}

void PlaybackEngine::setShownSize(int width, int height) {
    std::lock_guard lk(m_mutex);
    const float was = qualityLocked();
    m_shownW = std::max(0, width), m_shownH = std::max(0, height);
    if (qualityLocked() != was) {
        m_frames.clear();
        m_passedOver = -1;
        m_framesQuality = qualityLocked();
        m_wakeVideo.notify_all();
    }
}

float PlaybackEngine::effectiveQuality() const {
    std::lock_guard lk(m_mutex);
    return qualityLocked();
}

// What was asked for: one size while it plays, one standing still. Playing too slowly at it, half or a quarter of the frame
// when that still has half as many pixels again as its place on the screen.
float PlaybackEngine::qualityLocked() const {
    float q = m_opt.quality;
    if (m_state != PlayState::Playing) return m_pausedQuality > 0 ? m_pausedQuality : q;
    if (m_eased && m_shownW > 0 && m_shownH > 0)
        for (; q > 0.26f && float(m_frameW) * q * 0.5f >= 1.5f * float(m_shownW) && float(m_frameH) * q * 0.5f >= 1.5f * float(m_shownH);) q *= 0.5f;
    return q;
}

std::shared_ptr<const PlaybackEngine::Pictures> PlaybackEngine::picturesAt(Time t) {
    std::shared_lock pl(m_project->lock);
    const uint64_t revision = m_seq->revision;
    std::lock_guard lk(m_picturesMutex);
    if (m_pictures && m_pictures->revision == revision && t >= m_pictures->from && t < m_pictures->to) return m_pictures;
    auto made = std::make_shared<Pictures>();
    made->from = t - Rational(1), made->to = t + Rational(5), made->revision = revision;
    made->seq = m_seq->picturesOf(made->from, made->to);
    return m_pictures = std::move(made);
}

void PlaybackEngine::setMuteEffects(bool on) {
    std::lock_guard lk(m_mutex);
    if (on == m_muteEffects) return;
    m_muteEffects = on;
    m_frames.clear();
    m_wakeVideo.notify_all();
}

void PlaybackEngine::setTransparencyGrid(bool on) {
    std::lock_guard lk(m_mutex);
    if (on == m_grid) return;
    m_grid = on;
    m_frames.clear();
    m_wakeVideo.notify_all();
}

void PlaybackEngine::setAlphaKept(bool on) {
    std::lock_guard lk(m_mutex);
    if (on == m_keepAlpha) return;
    m_keepAlpha = on;
    m_frames.clear();
    m_wakeVideo.notify_all();
}

void PlaybackEngine::setOutputLatency(double s) {
    std::lock_guard lk(m_mutex);
    m_latency = std::max(0.0, s);
}

void PlaybackEngine::setUserAudioOffset(double s) {
    std::lock_guard lk(m_mutex);
    m_userOffset = std::clamp(s, -1.0, 1.0);  // within a second either way
}

double PlaybackEngine::userAudioOffset() const {
    std::lock_guard lk(m_mutex);
    return m_userOffset;
}

PlayState PlaybackEngine::state() const {
    std::lock_guard lk(m_mutex);
    return m_state;
}
double PlaybackEngine::rate() const {
    std::lock_guard lk(m_mutex);
    return m_rate;
}
Time PlaybackEngine::position() {
    std::lock_guard lk(m_mutex);
    return Rational(int64_t(std::llround(clockSecondsLocked() * 1e6)), 1000000);
}
int64_t PlaybackEngine::positionFrame() {
    std::lock_guard lk(m_mutex);
    return frameOf(clockSecondsLocked());
}

// ---------------------------------------------------------------- consumers

ConstImagePtr PlaybackEngine::frame(int64_t* frameIndex) {
    std::lock_guard lk(m_mutex);
    const double pos = clockSecondsLocked();
    const int64_t last = std::max<int64_t>(0, frameOf(std::max(0.0, rangeOut() - 1e-9)));
    const int64_t cur = std::clamp<int64_t>(frameOf(pos), 0, last);
    const bool playing = m_state == PlayState::Playing;
    auto it = m_frames.find(cur);
    if (it != m_frames.end()) {
        if (cur != m_lastShownIndex && playing) ++m_stats.framesShown;
        m_lastShown = it->second;
        m_lastShownIndex = cur;
        m_shownRevision = m_framesRevision;
    } else {
        if (playing && cur != m_lastCountedIndex && cur != m_lastShownIndex) {
            ++m_stats.framesDropped;
            m_lastCountedIndex = cur;
        }
        // Newest frame before the playhead (in play direction) that we have.
        const bool reverse = playing && m_rate < 0;
        if (!reverse) {
            auto ub = m_frames.lower_bound(cur);
            if (ub != m_frames.begin()) {
                --ub;
                // Standing still, what is nearest the playhead: a drag backwards has better than the last frame before it.
                if (m_lastShownIndex < 0 || ub->first > m_lastShownIndex || !m_lastShown || (!playing && cur - ub->first <= std::abs(m_lastShownIndex - cur))) {
                    if (playing && ub->first != m_lastShownIndex) ++m_stats.framesShown;
                    m_lastShown = ub->second;
                    m_lastShownIndex = ub->first;
                    m_shownRevision = m_framesRevision;
                }
            }
        } else {
            auto ub = m_frames.upper_bound(cur);
            if (ub != m_frames.end() && (m_lastShownIndex < 0 || ub->first < m_lastShownIndex)) {
                m_lastShown = ub->second;
                m_lastShownIndex = ub->first;
            }
        }
    }
    m_wakeVideo.notify_all();
    if (frameIndex) *frameIndex = m_lastShown ? m_lastShownIndex : -1;
    return m_lastShown;
}

uint64_t PlaybackEngine::picture() {
    const ConstImagePtr now = frame(nullptr);
    if (!now) return 0;
    std::lock_guard lk(m_mutex);
    if (now != m_numbered) {
        m_numbered = now;
        ++m_pictureNumber;
    }
    return m_pictureNumber;
}

size_t PlaybackEngine::pullAudio(float* out, size_t frames) {
    size_t heard = 0;
    {
        std::lock_guard lk(m_mutex);
        heard = pullAudioLocked(out, frames);
    }
    if (heard > 0) { // meter what is actually played, outside the transport lock
        const int ch = m_opt.audio.channels;
        AudioBuffer b(heard, ch);
        std::memcpy(b.data(), out, heard * size_t(ch) * sizeof(float));
        std::lock_guard ml(m_meterMutex);
        m_meter.add(b);
    }
    if (const Heard what = m_ears.load(std::memory_order_relaxed); what != Heard::All) {
        const std::size_t ch = std::size_t(m_opt.audio.channels), kept = what == Heard::Left ? 0 : what == Heard::Right ? 1 : ch;
        for (std::size_t i = 0; i < frames; ++i)
            for (std::size_t c = 0; c < ch; ++c)
                if (c != kept) out[i * ch + c] = 0;
    }
    return frames;
}

MixMeters::Levels PlaybackEngine::stripLevels() {
    if (state() != PlayState::Playing) return {};
    return m_strips.at(position().toDouble(), 0.05);
}

LoudnessLevels PlaybackEngine::loudness() const {
    std::lock_guard ml(m_meterMutex);
    LoudnessLevels l;
    l.momentary = m_meter.momentary();
    l.shortTerm = m_meter.shortTerm();
    l.integrated = m_meter.integrated();
    l.range = m_meter.loudnessRange();
    l.truePeak = m_meter.truePeakDb();
    l.samplePeak = m_meter.samplePeakDb();
    l.seconds = m_meter.seconds();
    return l;
}

void PlaybackEngine::resetLoudness() {
    std::lock_guard ml(m_meterMutex);
    m_meter.reset();
}

// Returns how many frames of real (non-silent-fill) audio were handed out.
size_t PlaybackEngine::pullAudioLocked(float* out, size_t frames) {
    const int ch = m_opt.audio.channels;
    clockSecondsLocked();  // handles end-of-range before we decide
    if (m_state != PlayState::Playing || m_rate != 1.0) {
        std::memset(out, 0, frames * size_t(ch) * sizeof(float));
        if (m_state != PlayState::Playing) return pullScrubLocked(out, frames);
        return 0;
    }
    m_scrubWanted = false;
    m_scrub.clear();
    m_scrubAt = 0;
    if (!m_audioDriven) {
        // Hand the clock to the device. The ring starts at the anchor, so the clock restarts there.
        m_audioDriven = true;
        m_samplesSinceAnchor = 0;
        m_heardAt = {};
        m_anchorWall = Clock::now();
    }
    const size_t capFrames = m_ring.size() / size_t(ch);
    const size_t got = std::min(frames, m_ringFill);
    for (size_t i = 0; i < got; ++i) {
        const size_t src = ((m_ringRead + i) % capFrames) * size_t(ch);
        std::memcpy(out + i * size_t(ch), m_ring.data() + src, size_t(ch) * sizeof(float));
    }
    m_ringRead = (m_ringRead + got) % capFrames;
    m_ringFill -= got;
    if (got < frames) {
        std::memset(out + got * size_t(ch), 0, (frames - got) * size_t(ch) * sizeof(float));
        ++m_stats.audioUnderruns;
        // Skip the samples we couldn't play so the mix stays aligned with the clock. The block being mixed now stays
        // good for whatever of it is still to come: throwing it away here meant that a mix slower than one pull (a
        // decoder being opened) was thrown away every time, and the sound never came back.
        m_audioCursor += int64_t(frames - got);
    }
    m_samplesSinceAnchor += frames;
    m_devicePiece = int64_t(frames);
    m_anchorWall = Clock::now();  // last pull time (device watchdog)
    m_wakeAudio.notify_all();
    m_wakeVideo.notify_all();
    return got;
}

bool PlaybackEngine::waitForFrame(int64_t idx, int timeoutMs) {
    std::unique_lock lk(m_mutex);
    m_seekRequest = m_frames.count(idx) ? m_seekRequest : std::optional<int64_t>(idx);
    m_wakeVideo.notify_all();
    return m_frameReady.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&] { return m_frames.count(idx) > 0; });
}

PlaybackStats PlaybackEngine::stats() const {
    std::lock_guard lk(m_mutex);
    PlaybackStats s = m_stats;
    s.bufferedFrames = m_frames.size();
    s.bufferedAudioSec = double(m_ringFill) / m_opt.audio.sampleRate;
    s.audioClock = m_audioDriven;
    s.renderWorkers = m_opt.renderWorkers;
    s.avgRenderMs = m_stats.framesRendered ? m_renderMsTotal / double(m_stats.framesRendered) : 0;
    return s;
}

// While something is dragged, edits come faster than pictures are made, so every picture is behind by the time it is ready
// and one after the other was thrown away: the monitor stood still until the hand did. Each is newer than the one on the
// screen, though, so it is shown; the last edit's own picture follows and settles it. Never backwards: not an older
// revision, and not a frame farther from the playhead than what is there.
void PlaybackEngine::showWhatIsMadeLocked(int64_t index, const ConstImagePtr& picture, uint64_t revision) {
    if (m_state == PlayState::Playing && m_framesRevision == revision) return;  // frame() takes these when their time comes
    if (m_lastShown && revision < m_shownRevision) return;
    const int64_t cur = frameOf(clockSecondsLocked());
    if (m_state == PlayState::Playing && (index > cur) == (m_rate > 0) && index != cur) return;  // not before its time
    if (m_lastShown && std::abs(index - cur) > std::abs(m_lastShownIndex - cur)) return;
    m_lastShown = picture;
    m_lastShownIndex = index;
    m_shownRevision = revision;
}

// ---------------------------------------------------------------- video thread

void PlaybackEngine::videoLoop(size_t worker) {
    Renderer& renderer = *m_videoRenderers[worker];
    while (!m_quit) {
        // Timeline snapshot first (project lock only, never together with an edit).
        uint64_t rev;
        double dur;
        Rational fps;
        int wide, high;
        {
            std::shared_lock pl(m_project->lock);
            wide = m_seq->width, high = m_seq->height;
            rev = m_seq->revision;
            dur = m_seq->duration().toDouble();
            fps = m_seq->frameRate.fps;
        }
        int64_t target = -1;
        float quality;
        bool muted = false, grid = false, keepAlpha = false, glimpse = false;
        uint64_t seeks = 0;
        int span = kStillWanted;
        Rational frameFps;
        {
            std::unique_lock lk(m_mutex);
            m_revision = rev;
            m_duration = dur;
            m_fps = fps;
            m_frameW = wide, m_frameH = high;
            if (rev != m_framesRevision || qualityLocked() > m_framesQuality) {
                m_frames.clear();  // an edit, or more of the picture is wanted: everything buffered is stale
                m_passedOver = -1;
                m_framesRevision = rev;
                m_framesQuality = qualityLocked();
            }
            auto pick = [&]() -> int64_t {
                if (m_duration <= 0) return -1;
                const double pos = clockSecondsLocked();
                const int64_t first = frameOf(rangeIn());
                const int64_t last = std::max(first, frameOf(std::max(0.0, rangeOut() - 1e-9)));
                const int64_t cur = std::clamp(frameOf(pos), first, last);
                const bool playing = m_state == PlayState::Playing;
                glimpse = false;
                if (m_seekRequest) {
                    const int64_t s = std::clamp(*m_seekRequest, int64_t(0), last);
                    // Standing still, something of the place is seen first when the frame itself is far to reach: deep in a
                    // long stretch without key frames it takes as long as everything before it. In a drag the frame is begun
                    // only when that is there, since the hand has mostly gone on by then; after a jump both are begun at once.
                    if (!m_frames.count(s) && !m_rendering.count(s) && (playing || !m_dragging || !m_glimpsing)) {
                        glimpse = !playing && m_glimpsed != s && !m_glimpsing;
                        if (glimpse) m_glimpsed = s;
                        return s;
                    }
                    if (m_frames.count(s)) m_seekRequest.reset();
                }
                const int dir = playing && m_rate < 0 ? -1 : 1;
                const int stride = playing ? std::max(1, int(std::floor(std::abs(m_rate)))) : 1;
                // As many ahead as asked for, fewer when a frame is large for this computer's memory.
                const int wanted = std::max(1, m_opt.framesAhead) * (m_frameBytes > 0 && m_frameBytes < (4u << 20) ? 2 : 1);  // small ones: enough to ride over a cut
                const int most = int(memory::picturesThatFit(m_frameBytes, size_t(wanted), 4));
                const int ahead = playing ? most : std::max(2, most / 4);
                // Evict frames that fell out of the window (the frame on screen is kept separately).
                for (auto it = m_frames.begin(); it != m_frames.end();) {
                    const int64_t d = (it->first - cur) * dir;
                    if (d < -m_opt.framesBehind || d > int64_t(ahead) * stride) it = m_frames.erase(it);
                    else ++it;
                }
                if (!playing && secondsSince(m_soughtAt) < kDragSeconds) return -1;  // frames for later are for when the hand rests
                // Slower than real time with nothing in hand: aim past the playhead by what a frame takes, and at every
                // second (third...) frame, so what is made is made in time and goes by evenly. Making the frame under the
                // playhead, late every time, showed next to nothing.
                int from = 0, every = 1;
                if (!playing || m_passedOver > cur + int64_t(ahead) * stride) m_passedOver = -1;  // paused, edited, or round the loop again
                if (playing && m_recentMs > 0) {
                    const double frameMs = 1000.0 * stride / std::max(1e-6, m_fps.toDouble() * std::abs(m_rate));
                    const double need = m_recentMs / double(m_videoRenderers.size()) / frameMs;
                    const auto inHand = std::count_if(m_frames.begin(), m_frames.end(), [&](const auto& f) { return (f.first - cur) * dir > 0; });
                    if (need > 1.02 && inHand < 4) {
                        every = std::clamp(int(std::ceil(need)), 2, 12);
                        from = std::min(ahead, int(std::ceil(m_recentMs / frameMs)));
                    }
                }
                for (int k = from; k <= ahead; ++k) {
                    int64_t idx = cur + int64_t(dir) * k * stride;
                    if (every > 1 && (idx / stride) % every != 0) continue;
                    if (idx > last || idx < first) {
                        if (!(playing && m_opt.loop && dir > 0)) break;
                        idx = first + (idx - last - 1);  // wrap around for looping
                        if (idx > last) break;
                    }
                    // A frame that was passed over stays passed over: going back for one makes a long-GOP file start again
                    // from its last key frame, and everything after it waits. Two frames back is what a reader keeps.
                    if (playing && dir > 0 && idx >= cur && idx < m_passedOver - 2 * stride) continue;
                    if (m_frames.count(idx) || m_rendering.count(idx)) continue;
                    if (every > 1) m_passedOver = std::max(m_passedOver, idx);
                    return idx;
                }
                return -1;
            };
            const bool playing = m_state == PlayState::Playing;
            m_wakeVideo.wait_for(lk, std::chrono::milliseconds(playing ? 4 : 50), [&] { return m_quit || (target = pick()) >= 0; });
            if (m_quit) break;
            if (target < 0) {
                if (worker == 0 && !playing && !m_released && m_lastRender != Clock::time_point{} && secondsSince(m_lastRender) > kIdleSeconds) {
                    m_released = true;
                    lk.unlock();
                    renderer.releaseIdleMemory();
                }
                continue;
            }
            quality = qualityLocked();
            muted = m_muteEffects;
            grid = m_grid;
            keepAlpha = m_keepAlpha;
            frameFps = m_fps;  // m_fps is rewritten by every worker under m_mutex: render with a copy
            seeks = m_seeks.load(std::memory_order_relaxed);
            if (playing) span = 2 * std::max(1, m_opt.framesAhead) * std::max(1, int(std::abs(m_rate)));
            if (glimpse) m_glimpsing = true;
            m_rendering.insert(target);
        }

        const auto t0 = Clock::now();
        Result<ConstImagePtr> r = makeError("not rendered");
        uint64_t renderedRev;
        FrameWish wish;
        wish.glimpse = glimpse;
        bool letGo = false;  // another worker makes the frame itself meanwhile
        int64_t cutBefore = std::numeric_limits<int64_t>::min(), cutAfter = std::numeric_limits<int64_t>::max();
        // A glimpse is always finished: were it given up too, a quick drag would show nothing until it ended.
        wish.stillWanted = [this, target, seeks, span, glimpse] {
            if (m_quit) return false;
            if (glimpse || m_seeks.load(std::memory_order_acquire) == seeks) return true;
            const int64_t aim = m_aim.load(std::memory_order_relaxed);
            return target >= aim && target <= aim + span;
        };
        {
            const Time at = Rational(target) * frameFps.inverse();
            RenderSettings rs;
            rs.quality = quality;
            rs.backend = m_opt.backend;
            rs.forDisplay = true;
            rs.onCard = m_onCard.load(std::memory_order_relaxed);
            rs.muteEffects = muted;
            rs.transparencyGrid = grid && !keepAlpha;
            rs.keepAlpha = keepAlpha;
            const auto pictures = picturesAt(at);
            if (glimpse) {
                // Between two cuts what is on the screen can be nearer than anything that is at hand. A picture of another
                // clip is near to nothing, however short the way to it is.
                if (pictures->seq) std::tie(cutBefore, cutAfter) = cutsAround(*pictures->seq, target);
                std::lock_guard lk(m_mutex);
                if (m_lastShown && m_shownRevision == m_framesRevision && m_lastShownIndex >= cutBefore && m_lastShownIndex < cutAfter)
                    wish.within = double(std::abs(m_lastShownIndex - target)) * frameFps.inverse().toDouble();
                wish.onApproximate = [&] {
                    std::lock_guard held(m_mutex);
                    if (m_dragging) return;
                    m_rendering.erase(target);
                    letGo = true;
                    m_wakeVideo.notify_all();
                };
            }
            if (pictures->seq) {
                renderedRev = pictures->revision;
                r = renderer.renderFrame(*pictures->seq, at, rs);
            } else {  // another sequence is seen in it: the whole project stays as it is meanwhile
                std::shared_lock pl(m_project->lock);
                renderedRev = m_seq->revision;
                r = renderer.renderFrame(*m_seq, at, rs);
            }
        }
        const double ms = secondsSince(t0) * 1000.0;
        std::unique_lock lk(m_mutex);
        if (glimpse) m_glimpsing = false;
        if (!letGo) m_rendering.erase(target);
        m_wakeVideo.notify_all();  // a seek target another worker skipped may be free now
        if (wish.givenUp) {
            if (!glimpse) ++m_stats.framesGivenUp;
            continue;
        }
        if (wish.approximate) {  // never a frame of the timeline: only on the screen, until something better is there
            const int64_t of = std::clamp<int64_t>(target + std::llround(wish.offBy * frameFps.toDouble()), cutBefore, cutAfter - 1);
            const bool asked = muted == m_muteEffects && grid == m_grid && keepAlpha == m_keepAlpha;
            if (r && r.value() && asked && m_state != PlayState::Playing) {
                ++m_stats.glimpses;
                showWhatIsMadeLocked(of, r.value(), renderedRev);
            }
            continue;
        }
        if (!r) {
            QD_WARN("playback: frame {} failed: {}", target, r.error().message);
            if (m_seekRequest == target) m_seekRequest.reset();
            lk.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));  // the same frame is next again: not flat out
            continue;
        }
        if (r.value() && muted == m_muteEffects && grid == m_grid && keepAlpha == m_keepAlpha) showWhatIsMadeLocked(target, r.value(), renderedRev);
        if (renderedRev != m_framesRevision || quality < qualityLocked() || muted != m_muteEffects || grid != m_grid || keepAlpha != m_keepAlpha) continue;  // stale by now
        m_framesQuality = std::min(m_framesQuality, quality);  // the least there is: more wanted, and all are made again
        m_frames[target] = r.value();
        m_frameBytes = r.value() ? r.value()->memoryBytes() : 0;
        m_lastRender = Clock::now();
        m_released = false;
        ++m_stats.framesRendered;
        m_renderMsTotal += ms;
        m_recentMs = m_recentMs > 0 ? m_recentMs * 0.8 + ms * 0.2 : ms;
        if (m_state == PlayState::Playing && !m_eased) {
            const double shownMs = 1000.0 / std::max(1e-6, m_fps.toDouble() * std::abs(m_rate));
            m_lateFrames = m_recentMs / double(m_videoRenderers.size()) > shownMs * 1.05 ? m_lateFrames + 1 : 0;
            if (m_lateFrames >= 6) m_eased = true;
        }
        m_stats.backend = renderer.lastBackend();
        if (m_seekRequest == target) m_seekRequest.reset();
        m_frameReady.notify_all();
    }
}

// ---------------------------------------------------------------- scout thread

// A cut into the middle of a file is reached by decoding from the key frame before it, which can be two hundred pictures
// back. Left until the picture is wanted, everything stops at every cut. So while it plays, the next cut on every track
// is gone to as soon as the one before it has been reached.
void PlaybackEngine::scoutLoop() {
    std::map<ObjectId, uint64_t> gone;  // clips gone to, and in which revision
    uint64_t since = 0;                 // the seek they were gone to after
    while (!m_quit) {
        double front = -1;
        uint64_t seeks = 0;
        {
            std::unique_lock lk(m_mutex);
            m_wakeScout.wait_for(lk, std::chrono::milliseconds(m_state == PlayState::Playing ? 40 : 200), [&] { return m_quit.load(); });
            if (m_quit) return;
            if (m_state != PlayState::Playing || m_rate <= 0) {
                gone.clear();
                continue;
            }
            seeks = m_seeks.load(std::memory_order_relaxed);
            if (std::exchange(since, seeks) != seeks) gone.clear();
            front = clockSecondsLocked();
            if (!m_frames.empty()) front = std::max(front, double(m_frames.rbegin()->first) / std::max(1e-6, m_fps.toDouble()));
        }
        struct Next { std::string media; Time at; ObjectId clip; uint64_t revision; double start; };
        std::vector<Next> next;
        {
            std::shared_lock pl(m_project->lock);
            for (const auto& track : m_seq->videoTracks) {
                if (!track) continue;
                const Clip* first = nullptr;
                for (const auto& c : track->clips) {
                    if (!c || c->kind != Clip::Kind::Media || !c->enabled) continue;
                    const double start = c->start.toDouble();
                    if (start <= front || start > front + 4 || (first && first->start <= c->start)) continue;
                    first = c.get();
                }
                if (!first) continue;
                if (const auto it = gone.find(first->id); it != gone.end() && it->second == m_seq->revision) continue;
                next.push_back({first->mediaPath, first->sourceFrameTime(first->start, m_seq->frameRate.frameDuration()), first->id, m_seq->revision, first->start.toDouble()});
            }
        }
        std::ranges::sort(next, {}, &Next::start);
        FrameWish wish;  // the way to a cut can be long: not gone to its end when the playhead is elsewhere meanwhile
        wish.stillWanted = [this, seeks] { return !m_quit && m_seeks.load(std::memory_order_acquire) == seeks; };
        for (const Next& n : next) {
            if (m_quit) return;
            gone[n.clip] = n.revision;
            if (auto reader = m_project->media.reader(n.media); reader && reader.value()->info().hasVideo) reader.value()->prepare(n.at);
        }
    }
}

// ---------------------------------------------------------------- audio thread

void PlaybackEngine::audioLoop() {
    putThreadFirst();  // a late picture is not noticed, a gap in the sound is
    const int sr = m_opt.audio.sampleRate, ch = m_opt.audio.channels;
    const size_t capFrames = m_ring.size() / size_t(ch);
    const size_t aheadFrames = std::min(capFrames, size_t(m_opt.audioAheadSec * sr));
    int64_t lead = 0;  // how far past the ring's end the next block is mixed, to catch up with a device that has run dry
    while (!m_quit) {
        int64_t start;  // may be ahead of the ring's end: see `lead`
        size_t block;
        uint64_t gen;
        {
            std::unique_lock lk(m_mutex);
            auto needWork = [&] {
                if (m_rate != 1.0 && m_state == PlayState::Playing) return false;  // shuttle: no audio
                if (m_state != PlayState::Playing && Clock::now() < m_audioQuietUntil) return false;
                // Device watchdog: if nobody has pulled audio for a while, the wall clock takes over again.
                if (m_state == PlayState::Playing && m_audioDriven && secondsSince(m_anchorWall) > kDeviceTimeout) {
                    const double pos = m_anchorSec + double(m_samplesSinceAnchor) / sr;
                    m_audioDriven = false;
                    reanchorLocked(pos);
                }
                return m_ringFill < aheadFrames;
            };
            m_wakeAudio.wait_for(lk, std::chrono::milliseconds(20), [&] { return m_quit || needWork(); });
            if (m_quit) break;
            if (!needWork()) continue;
            if (lead > 0 && m_ringFill + size_t(lead) + kAudioBlock > capFrames) lead = 0;
            start = m_audioCursor + lead;
            block = std::min(kAudioBlock, capFrames - m_ringFill - size_t(lead));
            gen = m_audioGeneration;
        }
        Result<AudioBuffer> buf = makeError("not rendered");
        uint64_t rev;
        {
            std::shared_lock pl(m_project->lock);
            rev = m_seq->revision;
            try {
                buf = m_audioRenderer.renderAudio(*m_seq, Rational(start, sr), block);
            } catch (const std::exception& e) {  // no memory: silence for a moment, not the end of the program
                buf = makeError(e.what());
            }
        }
        std::unique_lock lk(m_mutex);
        if (gen != m_audioGeneration) {  // flushed (a seek) while we were mixing
            lead = 0;
            continue;
        }
        if (rev != m_audioRevision) {
            if (m_audioRevision != 0 && m_ringFill > 0) {
                // Edited: mixed again from a moment after the read head. What lies before that is played as it is, so a
                // control that is dragged while it plays is heard at once and never empties the ring under the device.
                const size_t kept = std::min(m_ringFill, size_t(kKeptThroughAnEdit * sr));
                m_audioCursor -= int64_t(m_ringFill - kept);
                m_ringFill = kept;
                m_audioRevision = rev;
                ++m_audioGeneration;
                continue;
            }
            m_audioRevision = rev;
        }
        if (!buf) {
            QD_WARN("playback: audio failed: {}", buf.error().message);
            lk.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        const AudioBuffer& b = buf.value();
        const int64_t mixed = int64_t(std::min(block, b.frames()));
        // The device may have run dry and moved on while this was mixed: what it has passed is dropped, and a block that
        // came too late altogether is followed by one far enough ahead to be in time.
        const int64_t late = m_audioCursor - start;
        if (late >= mixed && mixed > 0) {
            // As far as it takes, up to a second: opening a file on a slow disk or a busy computer can be that slow.
            lead = std::min<int64_t>(sr, late * 2);
            continue;
        }
        for (; m_audioCursor < start; ++m_audioCursor, ++m_ringFill)  // still to come before a block mixed ahead: silence
            std::fill_n(&m_ring[((m_ringRead + m_ringFill) % capFrames) * size_t(ch)], ch, 0.0f);
        lead = 0;
        for (int64_t i = std::max<int64_t>(0, late); i < mixed; ++i, ++m_ringFill) {
            const size_t dst = ((m_ringRead + m_ringFill) % capFrames) * size_t(ch);
            for (int c = 0; c < ch; ++c) m_ring[dst + size_t(c)] = c < b.channels() ? b.data()[size_t(i) * size_t(b.channels()) + size_t(c)] : 0.0f;
        }
        m_audioCursor = start + mixed;
    }
}

} // namespace qd
