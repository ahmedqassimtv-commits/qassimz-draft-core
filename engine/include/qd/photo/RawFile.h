// What a camera wrote: the numbers of its sensor, read from the file it made, and turned into a picture in light that is
// not bent yet. The readers are our own, written from what is known of how the files are laid out; none is a library.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "qd/core/Result.h"
#include "qd/photo/Geometry.h"
#include "qd/photo/Raw.h"

namespace qd::photo {

struct SensorPicture {
    std::string maker, model, taken, lens;
    double iso = 0, shutter = 0, aperture = 0, focal = 0;
    int w = 0, h = 0, planes = 1;                // of the whole sensor; three planes: every pixel has its colours already
    std::vector<uint16_t> px;
    Rect seen;                                   // the part that is a picture
    std::array<uint8_t, 4> colours{0, 1, 1, 2};  // of two by two pixels from the corner of the sensor: 0 red, 1 green, 2 blue
    bool told = true;                            // the file says where which colour is; else it is found out
    std::array<float, 4> black{};                // of the same four
    float white = 65535;
    std::array<float, 3> balance{};              // what makes grey grey, as the camera chose; nought when it does not say
    std::array<float, 9> matrix{};               // from XYZ to the sensor's colours, by day; nought when the file has none
    float brighter = 0;                          // stops, as the maker of the file asks
    int turned = 1;                              // as in EXIF
    std::size_t previewAt = 0, previewSize = 0;  // a JPEG the camera made of it, in the file
};
inline constexpr double kRawSharpen = 40, kRawColourNoise = 25;  // what a camera's file starts with: no sensor is sharp by itself
bool isCameraFile(const std::string& path);      // by its name
Result<SensorPicture> readCamera(std::span<const uint8_t> file);

// The camera's own small picture says what it made of these numbers; without it the light is bent as film does it.
struct SeenSmall { int w = 0, h = 0; std::vector<uint8_t> rgba; };
Result<RawSource> developCamera(SensorPicture picture, const SeenSmall* made);
Result<RawSource> openCamera(const std::string& path, SensorPicture* about = nullptr);

}  // namespace qd::photo
