#pragma once
// Draft Core engine (EffectDraft Space) - video scopes (Lumetri Scopes style).
//
// Scopes measure the picture the viewer shows: un-premultiplied, display-encoded (sRGB curve) R'G'B',
// and Rec.709 Y'CbCr for luma and the vectorscope. Analysis (counts) and drawing are separate: the UI
// can draw its own scopes from the data, or take the engine-drawn images (graticule included).
//
//   Waveform     columns x levels; level axis covers -10 .. 110 IRE (overs and unders stay visible)
//   Parade       the same per channel, drawn side by side
//   Vectorscope  Cb (x) / Cr (y) density, 75 % colour-bar targets and the skin-tone line
//   Histogram    256 bins per channel and luma, 0 .. 100 %
#include <array>
#include <cstdint>
#include <vector>

#include "qd/image/Image.h"

namespace qd::scopes {

// Display-referred values of one pixel (straight alpha, sRGB curve) and its Rec.709 Y'CbCr.
struct Signal {
    float r, g, b;     // R'G'B', 0..1 nominal (may exceed for overs)
    float y, cb, cr;   // Y' 0..1, Cb/Cr -0.5..0.5
};
Signal signalOf(Color linearPremultiplied);

// Level axis of the waveform: IRE (-10 .. 110) <-> bin.
constexpr float kWaveMinIre = -10.0f, kWaveMaxIre = 110.0f;

struct Waveform {
    int columns = 0, levels = 0;
    // counts[c * levels + l]; l = 0 is the bottom (-10 IRE)
    std::vector<uint32_t> luma, r, g, b;
    uint32_t at(const std::vector<uint32_t>& ch, int column, int level) const {
        return ch[static_cast<size_t>(column) * levels + level];
    }
};
// step: analyse every step-th pixel in x and y (2 = a quarter of the pixels, plenty for a scope).
Waveform waveform(const Image& img, int columns = 256, int levels = 256, int step = 1);

struct Vectorscope {
    int size = 0;                 // size x size; centre = neutral; x = Cb, y = Cr (up = +Cr)
    std::vector<uint32_t> counts; // counts[y * size + x], y = 0 at the top
};
Vectorscope vectorscope(const Image& img, int size = 256, int step = 1);

struct Histogram {
    std::array<uint32_t, 256> r{}, g{}, b{}, luma{};
    uint64_t pixels = 0;
};
Histogram histogram(const Image& img, int step = 1);

// Summary numbers for meters / auto checks.
struct Stats {
    float minLuma = 0, maxLuma = 0, meanLuma = 0; // IRE
    float clippedHigh = 0, clippedLow = 0;        // fraction of pixels above 100 / below 0 IRE (any channel)
};
Stats stats(const Image& img, int step = 1);

// ---- engine-drawn scopes (dark background, graticule, labels), straight to an Image
enum class WaveformMode { Luma, RgbOverlay, Parade };
Image drawWaveform(const Waveform& wf, WaveformMode mode, int width, int height);
Image drawVectorscope(const Vectorscope& vs, int size);
Image drawHistogram(const Histogram& h, int width, int height);

// 75 % colour-bar targets (R, Mg, B, Cy, G, Yl) as Cb/Cr, for graticules and tests.
struct Target { const char* name; float cb, cr; };
std::array<Target, 6> barTargets75();

} // namespace qd::scopes
