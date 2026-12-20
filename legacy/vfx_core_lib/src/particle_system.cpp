#include "vfx/particle_system.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
constexpr float kTwoPiF = 6.28318530718f;

inline float nextRand01(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return (state & 0xFFFFFFu) / 16777216.0f;
}
} // namespace

ParticleSystem::ParticleSystem(const ParticleEmitterParams& params)
    : params_(params), rngState_(params.seed ? params.seed : 1u) {}

void ParticleSystem::reset() {
    particles_.clear();
    spawnAccum_ = 0.0f;
    rngState_ = params_.seed ? params_.seed : 1u;
}

void ParticleSystem::step(float dtSec, int compWidth, int compHeight) {
    if (dtSec <= 0.0f) return;

    // Update existing particles
    for (auto& p : particles_) {
        p.age += dtSec;
        p.vy += params_.gravityPxPerSec2 * dtSec;
        float damp = std::max(0.0f, 1.0f - params_.drag * dtSec);
        p.vx *= damp;
        p.vy *= damp;
        p.x += p.vx * dtSec;
        p.y += p.vy * dtSec;
    }
    particles_.erase(
        std::remove_if(particles_.begin(), particles_.end(),
                       [](const Particle& p) { return p.age >= p.maxLife; }),
        particles_.end());

    // Spawn new particles
    spawnAccum_ += params_.birthRatePerSec * dtSec;
    int toSpawn = static_cast<int>(std::floor(spawnAccum_));
    spawnAccum_ -= static_cast<float>(toSpawn);

    float ox = params_.originX * compWidth;
    float oy = params_.originY * compHeight;

    for (int i = 0; i < toSpawn; ++i) {
        Particle p;
        p.maxLife = std::max(0.05f, params_.lifeSec * (0.75f + 0.5f * nextRand01(rngState_)));
        float ang = nextRand01(rngState_) * kTwoPiF;
        float spd = params_.speedPxPerSec * (0.5f + 0.8f * nextRand01(rngState_));

        if (params_.shape == EmitterShape::Box) {
            p.x = ox + (nextRand01(rngState_) - 0.5f) * params_.spreadX * compWidth;
            p.y = oy + (nextRand01(rngState_) - 0.5f) * params_.spreadY * compHeight;
        } else if (params_.shape == EmitterShape::Ring) {
            float rx = params_.spreadX * compWidth * 0.5f;
            float ry = params_.spreadY * compHeight * 0.5f;
            p.x = ox + std::cos(ang) * rx;
            p.y = oy + std::sin(ang) * ry;
        } else {
            p.x = ox;
            p.y = oy;
        }
        p.vx = std::cos(ang) * spd;
        p.vy = std::sin(ang) * spd;
        particles_.push_back(p);
    }
}

ImageRGBAF ParticleSystem::render(int width, int height, const ImageRGBAF* background) const {
    ImageRGBAF out = (background && background->width() == width && background->height() == height)
                         ? *background
                         : ImageRGBAF(width, height, PixelF{0, 0, 0, 1});

    for (const auto& p : particles_) {
        float t = clamp01(p.age / p.maxLife);
        float radius = std::max(0.5f, params_.sizeStartPx + (params_.sizeEndPx - params_.sizeStartPx) * t);
        PixelF col{
            params_.colorStart.r + (params_.colorEnd.r - params_.colorStart.r) * t,
            params_.colorStart.g + (params_.colorEnd.g - params_.colorStart.g) * t,
            params_.colorStart.b + (params_.colorEnd.b - params_.colorStart.b) * t,
            params_.colorStart.a + (params_.colorEnd.a - params_.colorStart.a) * t};

        int rInt = static_cast<int>(std::ceil(radius));
        int x0 = std::max(0, static_cast<int>(p.x) - rInt);
        int x1 = std::min(width - 1, static_cast<int>(p.x) + rInt);
        int y0 = std::max(0, static_cast<int>(p.y) - rInt);
        int y1 = std::min(height - 1, static_cast<int>(p.y) + rInt);

        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                float dx = x - p.x, dy = y - p.y;
                float dist = std::sqrt(dx * dx + dy * dy);
                if (dist >= radius) continue;
                float falloff = 1.0f - (dist / radius);
                float a = clamp01(col.a * falloff * falloff);
                if (a <= 0.0f) continue;
                PixelF& dst = out.at(x, y);
                if (params_.additiveBlend) {
                    dst.r = clamp01(dst.r + col.r * a);
                    dst.g = clamp01(dst.g + col.g * a);
                    dst.b = clamp01(dst.b + col.b * a);
                    // Emissive accumulation: coverage still has to reach the alpha
                    // channel, otherwise the layer is invisible to any compositor.
                    dst.a = clamp01(dst.a + a);
                } else {
                    dst.r = clamp01(col.r * a + dst.r * (1.0f - a));
                    dst.g = clamp01(col.g * a + dst.g * (1.0f - a));
                    dst.b = clamp01(col.b * a + dst.b * (1.0f - a));
                    dst.a = clamp01(a + dst.a * (1.0f - a));
                }
            }
        }
    }
    return out;
}

} // namespace vfx
