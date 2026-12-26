// Draft Core engine (EffectDraft Suite) - sequence analysis (see Analysis.h).
#include "qd/render/Analysis.h"

#include <functional>
#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace qd {

namespace {
constexpr unsigned kTraceShift = 8, kClampBit = 1u << 16, kMatrixShift = 17;

bool traceFromName(std::string_view n, ScopeKind& out) {
    static constexpr std::pair<std::string_view, scopes::Trace> kNames[] = {
        {"luma", scopes::Trace::Luma}, {"rgb", scopes::Trace::Rgb}, {"yc", scopes::Trace::Yc}, {"yc-luma", scopes::Trace::YcNoChroma},
        {"parade-rgb", scopes::Trace::ParadeRgb}, {"parade-yuv", scopes::Trace::ParadeYuv},
        {"parade-rgb-white", scopes::Trace::ParadeRgbWhite}, {"parade-yuv-white", scopes::Trace::ParadeYuvWhite},
        {"vector-yuv", scopes::Trace::VectorYuv}, {"vector-hls", scopes::Trace::VectorHls},
        {"vector-shadows", scopes::Trace::VectorShadows}, {"vector-midtones", scopes::Trace::VectorMidtones},
        {"vector-highlights", scopes::Trace::VectorHighlights}, {"histogram", scopes::Trace::Histogram}};
    std::string_view rest;
    if (const auto at = n.find(';'); at != n.npos) {
        rest = n.substr(at + 1);
        n = n.substr(0, at);
    }
    const auto found = std::find_if(std::begin(kNames), std::end(kNames), [n](const auto& k) { return k.first == n; });
    if (found == std::end(kNames)) return false;
    unsigned v = static_cast<unsigned>(ScopeKind::Trace) | (static_cast<unsigned>(found->second) << kTraceShift);
    while (!rest.empty()) {
        const auto at = rest.find(';');
        const std::string_view word = rest.substr(0, at);
        if (word == "clamp") v |= kClampBit;
        else if (word == "601") v |= static_cast<unsigned>(scopes::Matrix::Rec601) << kMatrixShift;
        else if (word == "2020") v |= static_cast<unsigned>(scopes::Matrix::Rec2020) << kMatrixShift;
        else return false;
        rest = at == rest.npos ? std::string_view() : rest.substr(at + 1);
    }
    out = static_cast<ScopeKind>(v);
    return true;
}
} // namespace

bool scopeKindFromName(const std::string& n, ScopeKind& out) {
    if (n.rfind("trace:", 0) == 0) return traceFromName(std::string_view(n).substr(6), out);
    if (n == "waveform" || n == "luma") out = ScopeKind::Waveform;
    else if (n == "parade") out = ScopeKind::RgbParade;
    else if (n == "rgb") out = ScopeKind::RgbWaveform;
    else if (n == "vectorscope") out = ScopeKind::Vectorscope;
    else if (n == "histogram") out = ScopeKind::Histogram;
    else return false;
    return true;
}

Result<Image> renderScope(Renderer& renderer, const Sequence& seq, Time t, ScopeKind kind, int width, int height, float quality) {
    if (width < 16 || height < 16) return makeError("scope too small");
    RenderSettings rs;
    rs.quality = std::clamp(quality, 0.1f, 1.0f);
    auto frame = renderer.renderFrame(seq, t, rs);
    if (!frame) return frame.error();
    const Image& img = *frame.value();
    if (const auto v = static_cast<unsigned>(kind); (v & 0xFFu) == static_cast<unsigned>(ScopeKind::Trace)) {
        scopes::TraceOptions opt;
        opt.clamp = (v & kClampBit) != 0;
        opt.matrix = static_cast<scopes::Matrix>((v >> kMatrixShift) & 3u);
        // Every pixel of an HD frame, and every second one each way of a 4K one: a trace made of fewer has gaps and grain that
        // the picture does not.
        opt.step = std::max(1, static_cast<int>(std::lround(std::sqrt(static_cast<double>(img.width()) * img.height() / 2.4e6))));
        return scopes::drawTrace(img, static_cast<scopes::Trace>((v >> kTraceShift) & 0xFFu), width, height, opt);
    }
    switch (kind) {
        case ScopeKind::Trace: break;  // answered above
        case ScopeKind::Waveform:
            return scopes::drawWaveform(scopes::waveform(img, std::min(img.width(), width)), scopes::WaveformMode::Luma, width, height);
        case ScopeKind::RgbParade:
            return scopes::drawWaveform(scopes::waveform(img, std::min(img.width(), width / 3)), scopes::WaveformMode::Parade, width, height);
        case ScopeKind::RgbWaveform:
            return scopes::drawWaveform(scopes::waveform(img, std::min(img.width(), width)), scopes::WaveformMode::RgbOverlay, width, height);
        case ScopeKind::Vectorscope: {
            const int s = std::min(width, height);
            return scopes::drawVectorscope(scopes::vectorscope(img, s), s);
        }
        case ScopeKind::Histogram:
            return scopes::drawHistogram(scopes::histogram(img), width, height);
    }
    return makeError("unknown scope");
}

namespace {
using ReadSound = std::function<Result<AudioBuffer>(Time, std::size_t)>;
Result<LoudnessReport> measureRead(const ReadSound& read, const AudioFormat& fmt, Time start, Time stop, const std::function<void(double)>& onProgress, const std::atomic<bool>* cancel) {
    if (stop <= start) return makeError("empty range");
    audio::LoudnessMeter meter(fmt.sampleRate, fmt.channels);
    const int64_t total = static_cast<int64_t>(((stop - start) * Rational(fmt.sampleRate)).toDouble());
    const int64_t chunk = fmt.sampleRate; // 1 s
    double squares = 0;
    for (int64_t done = 0; done < total; done += chunk) {
        if (cancel && cancel->load()) return makeError("cancelled");
        const size_t n = static_cast<size_t>(std::min(chunk, total - done));
        auto a = read(start + Rational(done, fmt.sampleRate), n);
        if (!a) return a.error();
        meter.add(a.value());
        for (const float v : a.value().samples()) squares += double(v) * v;
        if (onProgress) onProgress(double(done + int64_t(n)) / double(total));
    }
    LoudnessReport r;
    r.integrated = meter.integrated();
    r.range = meter.loudnessRange();
    r.truePeak = meter.truePeakDb();
    r.samplePeak = meter.samplePeakDb();
    r.rms = 10 * std::log10(squares / double(std::max<int64_t>(1, total) * fmt.channels) + 1e-20);
    r.maxMomentary = meter.maxMomentary();
    r.maxShortTerm = meter.maxShortTerm();
    r.seconds = meter.seconds();
    return r;
}
}  // namespace

Result<LoudnessReport> measureLoudness(Renderer& renderer, const Sequence& seq, Time start, std::optional<Time> end,
                                       const std::function<void(double)>& onProgress, const std::atomic<bool>* cancel) {
    return measureRead([&](Time at, size_t n) { return renderer.renderAudio(seq, at, n); }, seq.audioFormat, start, end.value_or(seq.duration()), onProgress, cancel);
}

Result<LoudnessReport> measureAlone(Renderer& renderer, const Sequence& seq, ObjectId track, ObjectId clip, Time start, Time end,
                                    const std::function<void(double)>& onProgress, const std::atomic<bool>* cancel) {
    TrackPtr of;
    for (const auto* list : {&seq.videoTracks, &seq.audioTracks})
        for (const auto& t : *list)
            if (clip ? t->findClip(clip) != nullptr : t->id == track) of = t;
    if (!of) return makeError("nothing to measure");
    auto own = Track::fromJson(of->toJson());  // effects of its own: the ones in the project may be playing
    if (!own) return own.error();
    Track& t = *own.value();
    t.output = 0, t.muted = t.solo = false;
    t.sends.clear();
    if (end <= start) start = Time{}, end = t.end();
    if (clip) {
        std::erase_if(t.clips, [&](const ClipPtr& c) { return c->id != clip; });
        t.audioEffects.clear();
        t.volumeDb = 0.0f, t.pan = 0.0f;
        const Clip& c = *t.clips.front();
        start = std::max(start, c.start), end = std::min(end, c.end());
    }
    Sequence alone;
    alone.width = seq.width, alone.height = seq.height, alone.frameRate = seq.frameRate, alone.audioFormat = seq.audioFormat;
    (of->type == TrackType::Audio ? alone.audioTracks : alone.videoTracks).push_back(own.value());
    return measureRead([&](Time at, size_t n) { return renderer.renderAudio(alone, at, n, seq.audioFormat, false); }, seq.audioFormat, start, end, onProgress, cancel);
}

Result<LoudnessEnvelope> measureEnvelope(Renderer& renderer, const Sequence& seq, Time start, Time end, Time hop,
                                         const std::atomic<bool>* cancel) {
    if (end <= start) return makeError("empty range");
    if (hop <= Time{}) return makeError("empty hop");
    const AudioFormat fmt = seq.audioFormat;
    audio::LoudnessMeter meter(fmt.sampleRate, fmt.channels);
    // The momentary window is 400 ms: feed it the half second before the range first, so its first reading is a
    // reading of what is playing rather than "not enough audio yet".
    const Time warm = Time(Rational(1, 2));
    const Time from = start > warm ? start - warm : Time{};
    const int64_t hopFrames = std::max<int64_t>(1, static_cast<int64_t>((hop * Rational(fmt.sampleRate)).toDouble()));
    const int64_t total = static_cast<int64_t>(((end - from) * Rational(fmt.sampleRate)).toDouble());
    LoudnessEnvelope env;
    env.hop = hop.toDouble();
    env.from = start.toDouble();
    for (int64_t done = 0; done < total; done += hopFrames) {
        if (cancel && cancel->load()) return makeError("cancelled");
        const size_t n = static_cast<size_t>(std::min(hopFrames, total - done));
        auto a = renderer.renderAudio(seq, from + Rational(done, fmt.sampleRate), n);
        if (!a) return a.error();
        meter.add(a.value());
        if (from + Rational(done + int64_t(n), fmt.sampleRate) > start) env.lufs.push_back(meter.momentary());
    }
    return env;
}

} // namespace qd
