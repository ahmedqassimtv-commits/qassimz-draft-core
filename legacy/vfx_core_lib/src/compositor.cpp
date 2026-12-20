#include "vfx/compositor.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {

constexpr float kPiF = 3.14159265358979323846f;

struct Mat2x3 {
    float a = 1, b = 0, tx = 0;
    float c = 0, d = 1, ty = 0;
};

Mat2x3 mulMat(const Mat2x3& m1, const Mat2x3& m2) {
    return Mat2x3{
        m1.a * m2.a + m1.b * m2.c,
        m1.a * m2.b + m1.b * m2.d,
        m1.a * m2.tx + m1.b * m2.ty + m1.tx,
        m1.c * m2.a + m1.d * m2.c,
        m1.c * m2.b + m1.d * m2.d,
        m1.c * m2.tx + m1.d * m2.ty + m1.ty};
}

bool invertMat(const Mat2x3& m, Mat2x3& inv) {
    float det = m.a * m.d - m.b * m.c;
    if (std::abs(det) < 1e-7f) return false;
    float id = 1.0f / det;
    inv.a = m.d * id;
    inv.b = -m.b * id;
    inv.c = -m.c * id;
    inv.d = m.a * id;
    inv.tx = -(inv.a * m.tx + inv.b * m.ty);
    inv.ty = -(inv.c * m.tx + inv.d * m.ty);
    return true;
}

Mat2x3 localTransformMat(const CompLayer& layer, int compW, int compH) {
    float lw = static_cast<float>(std::max(1, layer.image.width()));
    float lh = static_cast<float>(std::max(1, layer.image.height()));
    float ax = layer.transform.anchorX * lw;
    float ay = layer.transform.anchorY * lh;
    float px = layer.transform.posX * static_cast<float>(compW);
    float py = layer.transform.posY * static_cast<float>(compH);
    float rad = layer.transform.rotationDeg * (kPiF / 180.0f);
    float cs = std::cos(rad), sn = std::sin(rad);

    Mat2x3 tAnchor{1, 0, -ax, 0, 1, -ay};
    Mat2x3 tScale{layer.transform.scaleX, 0, 0, 0, layer.transform.scaleY, 0};
    Mat2x3 tRot{cs, -sn, 0, sn, cs, 0};
    Mat2x3 tPos{1, 0, px, 0, 1, py};
    return mulMat(tPos, mulMat(tRot, mulMat(tScale, tAnchor)));
}

Mat2x3 resolveWorldTransform(const std::vector<CompLayer>& layers, int idx, int compW, int compH, int depth = 0) {
    Mat2x3 local = localTransformMat(layers[static_cast<size_t>(idx)], compW, compH);
    int parent = layers[static_cast<size_t>(idx)].parentIndex;
    if (parent >= 0 && parent < static_cast<int>(layers.size()) && parent != idx && depth < 16) {
        Mat2x3 parentMat = resolveWorldTransform(layers, parent, compW, compH, depth + 1);
        return mulMat(parentMat, local);
    }
    return local;
}

float evalMaskAlpha(const std::vector<LayerMask>& masks, float lx, float ly, int lw, int lh) {
    if (masks.empty()) return 1.0f;
    float acc = 0.0f;
    bool first = true;
    for (const auto& m : masks) {
        float cx = m.centerX * lw;
        float cy = m.centerY * lh;
        float hw = std::max(1e-4f, m.width * lw * 0.5f);
        float hh = std::max(1e-4f, m.height * lh * 0.5f);
        float signedDist = 0.0f;
        if (m.shape == MaskShapeType::Rectangle) {
            float dx = std::abs(lx - cx) - hw;
            float dy = std::abs(ly - cy) - hh;
            signedDist = std::max(dx, dy);
        } else {
            float nx = (lx - cx) / hw;
            float ny = (ly - cy) / hh;
            float r = std::sqrt(nx * nx + ny * ny);
            signedDist = (r - 1.0f) * std::min(hw, hh);
        }
        float v = (m.featherPx <= 0.1f)
                      ? (signedDist <= 0.0f ? 1.0f : 0.0f)
                      : clamp01(0.5f - signedDist / m.featherPx);
        if (m.inverted) v = 1.0f - v;
        v *= clamp01(m.opacity);

        if (first) {
            acc = (m.op == MaskOp::Subtract) ? (1.0f - v) : v;
            first = false;
        } else if (m.op == MaskOp::Add) {
            acc = clamp01(acc + v);
        } else if (m.op == MaskOp::Subtract) {
            acc = clamp01(acc - v);
        } else if (m.op == MaskOp::Intersect) {
            acc = std::min(acc, v);
        }
    }
    return clamp01(acc);
}

inline float blendChannel(float d, float s, BlendMode mode) {
    switch (mode) {
        case BlendMode::Normal:     return s;
        case BlendMode::Multiply:   return d * s;
        case BlendMode::Screen:     return 1.0f - (1.0f - d) * (1.0f - s);
        case BlendMode::Overlay:    return (d < 0.5f) ? (2.0f * d * s) : (1.0f - 2.0f * (1.0f - d) * (1.0f - s));
        case BlendMode::Add:        return clamp01(d + s);
        case BlendMode::Darken:     return std::min(d, s);
        case BlendMode::Lighten:    return std::max(d, s);
        case BlendMode::Difference: return std::abs(d - s);
        case BlendMode::SoftLight:  return (1.0f - 2.0f * s) * d * d + 2.0f * s * d;
        case BlendMode::HardLight:  return (s < 0.5f) ? (2.0f * d * s) : (1.0f - 2.0f * (1.0f - d) * (1.0f - s));
        case BlendMode::ColorDodge: return (s >= 0.999f) ? 1.0f : clamp01(d / (1.0f - s));
        case BlendMode::Exclusion:  return d + s - 2.0f * d * s;
    }
    return s;
}

} // namespace

PixelF Compositor::blendPixels(const PixelF& dst, const PixelF& src, BlendMode mode) {
    float sa = clamp01(src.a);
    if (sa <= 0.0f) return dst;
    float br = blendChannel(dst.r, src.r, mode);
    float bg = blendChannel(dst.g, src.g, mode);
    float bb = blendChannel(dst.b, src.b, mode);

    float outA = sa + dst.a * (1.0f - sa);
    return PixelF{
        clamp01(br * sa + dst.r * (1.0f - sa)),
        clamp01(bg * sa + dst.g * (1.0f - sa)),
        clamp01(bb * sa + dst.b * (1.0f - sa)),
        clamp01(outA)};
}

ImageRGBAF Compositor::renderComposition(
    int width, int height, const std::vector<CompLayer>& layers, PixelF background) {
    ImageRGBAF canvas(width, height, background);

    for (size_t i = 0; i < layers.size(); ++i) {
        const auto& layer = layers[i];
        if (!layer.enabled || layer.image.empty() || layer.transform.opacity <= 0.0f) continue;

        Mat2x3 world = resolveWorldTransform(layers, static_cast<int>(i), width, height);
        Mat2x3 inv;
        if (!invertMat(world, inv)) continue;

        const float layerOp = clamp01(layer.transform.opacity);
        const int lw = layer.image.width();
        const int lh = layer.image.height();

        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                float fx = static_cast<float>(x) + 0.5f;
                float fy = static_cast<float>(y) + 0.5f;
                float lx = inv.a * fx + inv.b * fy + inv.tx;
                float ly = inv.c * fx + inv.d * fy + inv.ty;
                if (lx < 0.0f || ly < 0.0f || lx > static_cast<float>(lw - 1) || ly > static_cast<float>(lh - 1)) {
                    continue;
                }
                PixelF sp = layer.image.sampleBilinear(lx, ly, true);
                float maskA = evalMaskAlpha(layer.masks, lx, ly, lw, lh);
                sp.a *= layerOp * maskA;
                if (sp.a > 1e-4f) {
                    canvas.at(x, y) = blendPixels(canvas.at(x, y), sp, layer.blendMode);
                }
            }
        }
    }
    return canvas;
}

} // namespace vfx
