#pragma once
// Draft Core engine (EffectDraft Suite) - analysis of a sequence: scopes of a frame, loudness of a range.
#include <atomic>
#include <functional>
#include <optional>

#include "qd/audio/Loudness.h"
#include "qd/render/Renderer.h"
#include "qd/scopes/Scopes.h"

namespace qd {

// The first five are pictures with their own scale. Trace is a trace without one (scopes::drawTrace): the kind of trace
// and its options are in the bits above it, so one value still names everything to draw.
enum class ScopeKind : unsigned { Waveform, RgbParade, RgbWaveform, Vectorscope, Histogram, Trace };
// "waveform", "parade", "rgb", "vectorscope", "histogram", or "trace:" and one of
//   luma, rgb, yc, yc-luma, parade-rgb, parade-yuv, parade-rgb-white, parade-yuv-white,
//   vector-yuv, vector-hls, vector-shadows, vector-midtones, vector-highlights, histogram
// followed by any of ";clamp", ";601", ";2020". False if unknown.
bool scopeKindFromName(const std::string& name, ScopeKind& out);

// Engine-drawn scope of the sequence frame at t. The frame is measured at its full size: a smaller one is an
// average of its pixels, which draws in the highest and lowest of them and fills codes the picture does not have.
Result<Image> renderScope(Renderer& renderer, const Sequence& seq, Time t, ScopeKind kind, int width, int height,
                          float quality = 1.0f);

struct LoudnessReport {
    double integrated = 0;    // LUFS
    double range = 0;         // LU
    double truePeak = 0;      // dBTP
    double samplePeak = 0;    // dBFS
    double rms = 0;           // dBFS, all channels together
    double maxMomentary = 0;  // LUFS
    double maxShortTerm = 0;  // LUFS
    double seconds = 0;
};
// Offline loudness of [start, end) of the mix (end defaults to the sequence end), like a final check
// before delivery (EBU R128: -23 LUFS, ATSC A/85: -24 LKFS, streaming platforms around -14 LUFS).
Result<LoudnessReport> measureLoudness(Renderer& renderer, const Sequence& seq, Time start = {},
                                       std::optional<Time> end = std::nullopt,
                                       const std::function<void(double)>& onProgress = {},
                                       const std::atomic<bool>* cancel = nullptr);
// The same of one track alone (its level and effects in, what the others and the master do out), or of one clip alone (its
// own level and effects). [start, end) is cut to where the clip is; end <= start: all of it.
Result<LoudnessReport> measureAlone(Renderer& renderer, const Sequence& seq, ObjectId track, ObjectId clip, Time start, Time end,
                                    const std::function<void(double)>& onProgress = {}, const std::atomic<bool>* cancel = nullptr);

// Momentary loudness (400 ms window, ITU-R BS.1770-4) at each hop across [start, end), in LUFS. Ducking needs
// to know when the key is talking, not one number for the whole programme. One pass over the mix; the 400 ms
// window is warmed with the half second before `start`, so the first reading is a reading and not -inf.
struct LoudnessEnvelope {
    double hop = 0.1;          // seconds between readings
    double from = 0;           // the first reading is at from + hop
    std::vector<double> lufs;  // one per hop, -inf where there was no audio
};
Result<LoudnessEnvelope> measureEnvelope(Renderer& renderer, const Sequence& seq, Time start, Time end, Time hop,
                                         const std::atomic<bool>* cancel = nullptr);

} // namespace qd
