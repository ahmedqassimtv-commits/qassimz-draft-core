#pragma once

#include "vfx/image.hpp"
#include <cstdint>
#include <vector>

namespace vfx {

enum class EmitterShape {
    Point,
    Box,
    Ring
};

struct ParticleEmitterParams {
    EmitterShape shape = EmitterShape::Point;
    float originX = 0.5f;      // normalized [0..1]
    float originY = 0.5f;
    float spreadX = 0.1f;
    float spreadY = 0.1f;
    float birthRatePerSec = 80.0f;
    float lifeSec = 2.0f;
    float speedPxPerSec = 120.0f;
    float gravityPxPerSec2 = 180.0f;
    float drag = 0.1f;
    float sizeStartPx = 6.0f;
    float sizeEndPx = 1.0f;
    PixelF colorStart{1.0f, 0.85f, 0.3f, 1.0f};
    PixelF colorEnd{0.9f, 0.2f, 0.05f, 0.0f};
    bool additiveBlend = true;
    uint32_t seed = 2025;
};

struct Particle {
    float x = 0, y = 0;
    float vx = 0, vy = 0;
    float age = 0, maxLife = 1.0f;
};

class ParticleSystem {
public:
    explicit ParticleSystem(const ParticleEmitterParams& params = ParticleEmitterParams{});

    void reset();
    void step(float dtSec, int compWidth, int compHeight);
    ImageRGBAF render(int width, int height, const ImageRGBAF* background = nullptr) const;
    size_t activeCount() const { return particles_.size(); }

private:
    ParticleEmitterParams params_;
    std::vector<Particle> particles_;
    float spawnAccum_ = 0.0f;
    uint32_t rngState_ = 1;
};

} // namespace vfx
