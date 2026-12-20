#pragma once

#include "canvas/tiled_canvas.hpp"

namespace ps {

class FilterEngine {
public:
    static TiledCanvas gaussianBlur(const TiledCanvas& src, float sigma);
    static TiledCanvas motionBlur(const TiledCanvas& src, float angleDeg, float distancePx, int samples = 11);
    static TiledCanvas unsharpMask(const TiledCanvas& src, float amount, float sigma, float threshold = 0.0f);
    static TiledCanvas highPass(const TiledCanvas& src, float radiusSigma);
    static TiledCanvas surfaceBlur(const TiledCanvas& src, int radiusPx, float threshold);
    static TiledCanvas median(const TiledCanvas& src, int radiusPx);
    static TiledCanvas addNoise(const TiledCanvas& src, float amount, bool monochromatic = false, uint32_t seed = 42);
    static TiledCanvas liquifyPush(const TiledCanvas& src, float cx, float cy, float radiusPx, float pushDx, float pushDy);
};

} // namespace ps
