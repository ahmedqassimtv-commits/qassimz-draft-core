#pragma once

#include "vfx/image.hpp"
#include <string>
#include <vector>

namespace vfx {

enum class ColorSpace {
    Linear,
    sRGB,
    Rec709,
    PQ_ST2084,
    HLG,
    ACEScg
};

class ColorManagement {
public:
    static PixelF toLinear(const PixelF& p, ColorSpace srcSpace);
    static PixelF fromLinear(const PixelF& p, ColorSpace dstSpace);
    static ImageRGBAF convertColorSpace(const ImageRGBAF& src, ColorSpace fromSpace, ColorSpace toSpace);
};

// Standard .cube 3D LUT loader and trilinear interpolator
class CubeLut3D {
public:
    bool loadFromString(const std::string& cubeText);
    bool loadFromFile(const std::string& path);

    bool valid() const { return size_ >= 2 && table_.size() == static_cast<size_t>(size_) * size_ * size_; }
    int gridSize() const { return size_; }

    PixelF sampleTrilinear(const PixelF& p) const;
    ImageRGBAF apply(const ImageRGBAF& src, float intensity = 1.0f) const;

private:
    int size_ = 0;
    float domainMin_[3] = {0.0f, 0.0f, 0.0f};
    float domainMax_[3] = {1.0f, 1.0f, 1.0f};
    std::vector<PixelF> table_;
};

} // namespace vfx
