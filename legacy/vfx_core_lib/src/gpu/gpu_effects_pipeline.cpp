#include "vfx/gpu/gpu_effects_pipeline.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {
namespace gpu {

namespace {
constexpr float kPiF = 3.14159265358979323846f;

inline float acesFilmic(float x) {
    const float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
    return clamp01((x * (a * x + b)) / (x * (c * x + d) + e));
}

inline float itu2390Curve(float x, float maxLumRatio) {
    // Simplified ITU-R BT.2390 Hermite knee roll-off
    float ks = 0.75f;
    if (x <= ks) return x;
    float t = clamp01((x - ks) / std::max(0.01f, maxLumRatio - ks));
    float h00 = 2.0f * t * t * t - 3.0f * t * t + 1.0f;
    float h10 = t * t * t - 2.0f * t * t + t;
    float h01 = -2.0f * t * t * t + 3.0f * t * t;
    return clamp01(h00 * ks + h10 * (1.0f - ks) + h01 * 1.0f);
}
} // namespace

GpuEffectsPipeline::GpuEffectsPipeline(GpuContext& ctx) : ctx_(ctx) {
    ctx_.registerShaderSource("CS_ColorWheelsToneMap", "shaders/hlsl/vfx_compute_shaders.hlsl");
    ctx_.registerShaderSource("CS_UltraKeyChroma", "shaders/hlsl/vfx_compute_shaders.hlsl");
    ctx_.registerShaderSource("CS_StabilizerWarp", "shaders/hlsl/vfx_compute_shaders.hlsl");
    ctx_.registerShaderSource("CS_VRRotateSphere", "shaders/hlsl/vfx_compute_shaders.hlsl");
}

void GpuEffectsPipeline::runColorWheelsToneMap(
    const GpuTexture2D& inTex, GpuTexture2D& outTex, const ColorWheelsToneMapParams& p) {
    const int w = inTex.width(), h = inTex.height();
    outTex = GpuTexture2D(w, h);
    const auto& src = inTex.hostMirror();
    auto& dst = outTex.hostMirror();
    float maxRatio = std::max(1.0f, p.peakLuminanceNits / std::max(1.0f, p.targetNits));

    ctx_.dispatch2D("CS_ColorWheelsToneMap", w, h, GpuKernelConfig{16, 16, 1, 4096}, [&](int x, int y) {
        PixelF s = src.at(x, y);
        // Lift / Gamma / Gain
        float r = std::pow(std::max(0.0f, (s.r + p.liftR) * p.gainR), 1.0f / std::max(0.05f, p.gammaR));
        float g = std::pow(std::max(0.0f, (s.g + p.liftG) * p.gainG), 1.0f / std::max(0.05f, p.gammaG));
        float b = std::pow(std::max(0.0f, (s.b + p.liftB) * p.gainB), 1.0f / std::max(0.05f, p.gammaB));

        // Saturation
        float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        r = lum + (r - lum) * p.saturation;
        g = lum + (g - lum) * p.saturation;
        b = lum + (b - lum) * p.saturation;

        // Tone Mapping
        if (p.toneMap == ToneMapMode::Reinhard) {
            r = r / (1.0f + r);
            g = g / (1.0f + g);
            b = b / (1.0f + b);
        } else if (p.toneMap == ToneMapMode::ACES_Filmic) {
            r = acesFilmic(r);
            g = acesFilmic(g);
            b = acesFilmic(b);
        } else if (p.toneMap == ToneMapMode::ITU2390_MaxRGB) {
            float m = std::max({r, g, b, 1e-5f});
            float mapped = itu2390Curve(m, maxRatio);
            float scale = mapped / m;
            r *= scale; g *= scale; b *= scale;
        }
        dst.at(x, y) = PixelF{clamp01(r), clamp01(g), clamp01(b), s.a};
    });
}

void GpuEffectsPipeline::runUltraKey(
    const GpuTexture2D& inTex, GpuTexture2D& outTex, const UltraKeyGpuParams& p) {
    const int w = inTex.width(), h = inTex.height();
    outTex = GpuTexture2D(w, h);
    const auto& src = inTex.hostMirror();
    auto& dst = outTex.hostMirror();

    float keyCb = -0.168736f * p.keyColor.r - 0.331264f * p.keyColor.g + 0.5f * p.keyColor.b;
    float keyCr =  0.5f * p.keyColor.r      - 0.418688f * p.keyColor.g - 0.081312f * p.keyColor.b;

    ctx_.dispatch2D("CS_UltraKeyChroma", w, h, GpuKernelConfig{16, 16, 1, 4096}, [&](int x, int y) {
        PixelF s = src.at(x, y);
        float cb = -0.168736f * s.r - 0.331264f * s.g + 0.5f * s.b;
        float cr =  0.5f * s.r      - 0.418688f * s.g - 0.081312f * s.b;
        float dist = std::sqrt((cb - keyCb) * (cb - keyCb) + (cr - keyCr) * (cr - keyCr));
        float alpha = clamp01((dist - p.transparency) / std::max(1e-4f, p.pedestal));

        PixelF c = s;
        if (p.spillSuppression > 0.0f) {
            float rbAvg = 0.5f * (c.r + c.b);
            if (c.g > rbAvg) c.g -= (c.g - rbAvg) * clamp01(p.spillSuppression);
        }

        if (p.viewMode == UltraKeyViewMode::AlphaChannel) {
            dst.at(x, y) = PixelF{alpha, alpha, alpha, 1.0f};
        } else if (p.viewMode == UltraKeyViewMode::ColorChannel) {
            dst.at(x, y) = PixelF{c.r, c.g, c.b, 1.0f};
        } else {
            dst.at(x, y) = PixelF{c.r, c.g, c.b, s.a * alpha};
        }
    });
}

void GpuEffectsPipeline::runStabilizerWarp(
    const GpuTexture2D& inTex, GpuTexture2D& outTex, const StabilizerWarpGpuParams& p) {
    const int w = inTex.width(), h = inTex.height();
    outTex = GpuTexture2D(w, h);
    const auto& src = inTex.hostMirror();
    auto& dst = outTex.hostMirror();
    const auto& H = p.invHomography;

    // Warp-aligned threadgroup configuration (32x4x1, 4096B)
    ctx_.dispatch2D("CS_StabilizerWarp", w, h, GpuKernelConfig{32, 4, 1, 4096}, [&](int x, int y) {
        float fx = static_cast<float>(x), fy = static_cast<float>(y);
        float denom = H[6] * fx + H[7] * fy + H[8];
        if (std::abs(denom) < 1e-6f) {
            dst.at(x, y) = PixelF{0, 0, 0, 0};
            return;
        }
        float sx = (H[0] * fx + H[1] * fy + H[2]) / denom;
        float sy = (H[3] * fx + H[4] * fy + H[5]) / denom;
        dst.at(x, y) = src.sampleBilinear(sx, sy, true);
    });
}

void GpuEffectsPipeline::runVRRotateSphere(
    const GpuTexture2D& inTex, GpuTexture2D& outTex, const VRRotateSphereParams& p) {
    const int w = inTex.width(), h = inTex.height();
    outTex = GpuTexture2D(w, h);
    const auto& src = inTex.hostMirror();
    auto& dst = outTex.hostMirror();

    float yaw = p.yawDeg * (kPiF / 180.0f);
    float pitch = p.pitchDeg * (kPiF / 180.0f);
    float roll = p.rollDeg * (kPiF / 180.0f);

    float cy = std::cos(yaw), sy = std::sin(yaw);
    float cp = std::cos(pitch), sp = std::sin(pitch);
    float cr = std::cos(roll), sr = std::sin(roll);

    // Combined ZYX rotation matrix (R = Rz * Ry * Rx)
    float r00 = cy * cp;
    float r01 = cy * sp * sr - sy * cr;
    float r02 = cy * sp * cr + sy * sr;
    float r10 = sy * cp;
    float r11 = sy * sp * sr + cy * cr;
    float r12 = sy * sp * cr - cy * sr;
    float r20 = -sp;
    float r21 = cp * sr;
    float r22 = cp * cr;

    ctx_.dispatch2D("CS_VRRotateSphere", w, h, GpuKernelConfig{16, 16, 1, 4096}, [&](int x, int y) {
        float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
        float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
        float lon = (u - 0.5f) * 2.0f * kPiF;
        float lat = (0.5f - v) * kPiF;

        float vx = std::cos(lat) * std::cos(lon);
        float vy = std::sin(lat);
        float vz = std::cos(lat) * std::sin(lon);

        float rx = r00 * vx + r01 * vy + r02 * vz;
        float ry = r10 * vx + r11 * vy + r12 * vz;
        float rz = r20 * vx + r21 * vy + r22 * vz;

        float srcLon = std::atan2(rz, rx);
        float srcLat = std::asin(std::max(-1.0f, std::min(1.0f, ry)));
        // Pixel-centre -> direction -> pixel-centre on the way back, so a zero
        // rotation is an exact identity (no half-pixel resample blur).
        float su = (srcLon / (2.0f * kPiF) + 0.5f) * static_cast<float>(w) - 0.5f;
        float sv = (0.5f - srcLat / kPiF) * static_cast<float>(h) - 0.5f;
        dst.at(x, y) = src.sampleBilinear(su, sv, false);
    });
}

} // namespace gpu
} // namespace vfx
