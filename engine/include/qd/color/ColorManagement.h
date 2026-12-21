#pragma once
// Draft Core engine (EffectDraft Suite) - colour management.
//
// Working space: scene-linear, Rec.709 / sRGB primaries, D65 (what every node works in).
// This module converts between that and the colour spaces cameras, HDR video and photos use:
//   primaries: Rec.709, Rec.2020, Display P3, Adobe RGB, ACES AP0/AP1, S-Gamut3(.Cine),
//              ARRI Wide Gamut 3, Panasonic V-Gamut
//   transfer : linear, sRGB, gamma 2.2, BT.1886 (2.4), PQ (ST 2084), HLG, S-Log3, ARRI LogC3,
//              Panasonic V-Log, ACEScct
// plus embedded ICC profiles (Little CMS) and HDR -> SDR tone mapping.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "qd/core/Result.h"
#include "qd/image/Image.h"

namespace qd::color {

enum class Primaries { Rec709, Rec2020, DisplayP3, AdobeRGB, ACES_AP0, ACES_AP1, SGamut3, SGamut3Cine, ArriWG3, VGamut };
enum class Transfer { Linear, SRGB, Gamma22, BT1886, PQ, HLG, SLog3, LogC3, VLog, ACEScct };
enum class ToneMap { None, Reinhard, Filmic };

struct ColorSpace {
    std::string id;     // "rec709", "slog3-sgamut3cine", ...
    std::string name;   // "Sony S-Log3 / S-Gamut3.Cine"
    Primaries primaries;
    Transfer transfer;
};

const std::vector<ColorSpace>& colorSpaces();
const ColorSpace* findColorSpace(const std::string& id);

using Mat3x3 = std::array<float, 9>;
// Linear RGB(src primaries) -> linear RGB(dst primaries), with Bradford adaptation if white points differ.
Mat3x3 primariesMatrix(Primaries src, Primaries dst);
float decode(Transfer t, float encoded);  // code value -> linear (1.0 = reference white)
float encode(Transfer t, float linear);   // linear -> code value

// Colour-space transform on display-encoded values (what the working pipeline holds after
// its standard sRGB decode). Used by the Color Space Transform effect.
void transform(Image& img, const ColorSpace& in, const ColorSpace& out, ToneMap tm = ToneMap::None, float exposure = 0);

// Media decode helpers (FFmpeg reader).
Result<void> applyIccProfile(Image& img, const uint8_t* profile, size_t size);
void decodeVideoColor(Image& img, const std::string& primaries, const std::string& transfer);

} // namespace qd::color
