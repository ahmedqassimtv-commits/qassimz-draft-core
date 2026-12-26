#pragma once
// Draft Core engine (EffectDraft Suite) - colour management.
//
// Working space: scene-linear, Rec.709 / sRGB primaries, D65 (what every node works in).
// This module converts between that and the colour spaces cameras, HDR video and photos use:
//   primaries: Rec.709, Rec.2020, Display P3, Adobe RGB, ACES AP0/AP1, S-Gamut3(.Cine),
//              ARRI Wide Gamut 3 / 4, Panasonic V-Gamut, Canon Cinema Gamut, DJI D-Gamut, Fujifilm F-Gamut C, Rec.601
//   transfer : linear, sRGB, gamma 2.2, BT.1886 (2.4), PQ (ST 2084), HLG, S-Log3, ARRI LogC3,
//              Panasonic V-Log, ACEScct, S-Log2, Canon Log 2 / 3, ARRI LogC4, D-Log, F-Log, F-Log2, N-Log, Apple Log
// plus embedded ICC profiles (Little CMS) and HDR -> SDR tone mapping.
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "qd/core/Result.h"
#include "qd/image/Image.h"

namespace qd::color {

enum class Primaries { Rec709, Rec2020, DisplayP3, AdobeRGB, ACES_AP0, ACES_AP1, SGamut3, SGamut3Cine, ArriWG3, VGamut,
                       CinemaGamut, ArriWG4, DGamut, FGamutC, Rec601Ntsc, Rec601Pal };
enum class Transfer { Linear, SRGB, Gamma22, BT1886, PQ, HLG, SLog3, LogC3, VLog, ACEScct,
                      SLog2, CLog2, CLog3, LogC4, DLog, FLog, FLog2, NLog, AppleLog };
// How what is brighter than white is brought under it. Filmic: each channel by the curve (By Channel). MaxRgb: the brightest
// channel by the same curve, the others with it. HuePreserving: the brightest and the darkest by the curve, the one between
// them where it stood between them. Projects keep these by name (toneMapName).
enum class ToneMap { None, Reinhard, Filmic, HuePreserving, MaxRgb };
const char* toneMapName(ToneMap t);  // "channel", "hue", "max", "none", "reinhard"
ToneMap toneMapNamed(const std::string& name, ToneMap otherwise = ToneMap::Filmic);
void toneMapRgb(ToneMap t, float rgb[3]);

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

// ---- the colour space a media file is read in
// Standard video (Rec.709, sRGB) goes through the working decode as it is; everything else is turned into the working space
// when a frame is read, once, before any effect.
struct MediaSpace {
    std::string id;      // "rec709", "rec2100-hlg", "slog3-sgamut3cine"...: what a project keeps
    std::string name;    // as a menu shows it
    Primaries primaries = Primaries::Rec709;
    Transfer transfer = Transfer::SRGB;  // SRGB: the pipeline's standard decode
    // Its maker gives the curve for the codes as they are written (code / 1023), not for the picture between black (64) and
    // white (940): a file in video range is read back to its codes before the curve.
    bool rawCodes = false;
    bool brighter = false;  // holds light brighter than white: tone mapping is for it
    bool plain() const { return primaries == Primaries::Rec709 && transfer == Transfer::SRGB; }
};
const std::vector<MediaSpace>& mediaSpaces();  // what a file can be set to, in the order a menu shows
const MediaSpace* findMediaSpace(const std::string& id);
// What a file's tags (FFmpeg names) say. all false: only HDR and Rec.2020, which is what every project before colour
// management read; true: Rec.601 and P3 too, and HDR without primaries is taken as Rec.2020.
MediaSpace mediaSpaceOfTags(const std::string& primaries, const std::string& transfer, bool all);
// What the camera wrote about its curve beside the picture: "" when it did not. Sony: the clip's XML, in the file or next to it.
std::string cameraSpaceOf(const std::string& path);
std::string cameraSpaceOfXml(std::string_view xml);

// How a reader is to give its pictures.
struct MediaColor {
    std::string space;       // set by hand; "" = what the file says
    bool detect = false;     // "says" takes in Rec.601, P3 and the camera's log
    ToneMap tone = ToneMap::Filmic;
};

// Codes (16 bits a channel, straight alpha) to linear working light multiplied by its alpha.
class MediaDecoder {
public:
    MediaDecoder(const MediaSpace& space, ToneMap tone);
    void row(const std::uint16_t* rgba, float* out, int pixels) const;
    void apply(Image& standard) const;  // a picture that went through the standard decode

private:
    std::shared_ptr<const std::vector<float>> m_light;  // by code
    Mat3x3 m_matrix;
    ToneMap m_tone;
};

} // namespace qd::color
