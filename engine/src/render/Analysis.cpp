<<<<<<< HEAD
// Draft Core engine - sequence analysis (see Analysis.h).
=======
// Draft Core engine (EffectDraft Space) - sequence analysis (see Analysis.h).
>>>>>>> origin/main
#include "qd/render/Analysis.h"

#include <algorithm>

namespace qd {

bool scopeKindFromName(const std::string& n, ScopeKind& out) {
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
    switch (kind) {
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

Result<LoudnessReport> measureLoudness(Renderer& renderer, const Sequence& seq, Time start, std::optional<Time> end,
                                       const std::function<void(double)>& onProgress, const std::atomic<bool>* cancel) {
    const Time stop = end.value_or(seq.duration());
    if (stop <= start) return makeError("empty range");
    const AudioFormat fmt = seq.audioFormat;
    audio::LoudnessMeter meter(fmt.sampleRate, fmt.channels);
    const int64_t total = static_cast<int64_t>(((stop - start) * Rational(fmt.sampleRate)).toDouble());
    const int64_t chunk = fmt.sampleRate; // 1 s
    for (int64_t done = 0; done < total; done += chunk) {
        if (cancel && cancel->load()) return makeError("cancelled");
        const size_t n = static_cast<size_t>(std::min(chunk, total - done));
        auto a = renderer.renderAudio(seq, start + Rational(done, fmt.sampleRate), n);
        if (!a) return a.error();
        meter.add(a.value());
        if (onProgress) onProgress(double(done + int64_t(n)) / double(total));
    }
    LoudnessReport r;
    r.integrated = meter.integrated();
    r.range = meter.loudnessRange();
    r.truePeak = meter.truePeakDb();
    r.samplePeak = meter.samplePeakDb();
    r.maxMomentary = meter.maxMomentary();
    r.maxShortTerm = meter.maxShortTerm();
    r.seconds = meter.seconds();
    return r;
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
