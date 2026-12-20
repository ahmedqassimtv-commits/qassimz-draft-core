#include "compositing/compositor.hpp"

#include <algorithm>
#include <cmath>

namespace ps {

namespace {
inline float blendCh(float d, float s, BlendMode m) {
    switch (m) {
        case BlendMode::Normal:
        case BlendMode::Dissolve:   return s;
        case BlendMode::Darken:     return std::min(d, s);
        case BlendMode::Multiply:   return d * s;
        case BlendMode::ColorBurn:  return (s <= 1e-4f) ? 0.0f : clamp01(1.0f - (1.0f - d) / s);
        case BlendMode::Lighten:    return std::max(d, s);
        case BlendMode::Screen:     return 1.0f - (1.0f - d) * (1.0f - s);
        case BlendMode::ColorDodge: return (s >= 0.9999f) ? 1.0f : clamp01(d / (1.0f - s));
        case BlendMode::Overlay:    return (d < 0.5f) ? (2 * d * s) : (1 - 2 * (1 - d) * (1 - s));
        case BlendMode::SoftLight:  return (1 - 2 * s) * d * d + 2 * s * d;
        case BlendMode::HardLight:  return (s < 0.5f) ? (2 * d * s) : (1 - 2 * (1 - d) * (1 - s));
        case BlendMode::Difference: return std::abs(d - s);
        case BlendMode::Exclusion:  return d + s - 2 * d * s;
        default:                    return s;
    }
}

ColorRGBA applyAdjustment(const ColorRGBA& p, const AdjustmentData& adj) {
    switch (adj.kind) {
        case AdjustmentKind::BrightnessContrast: {
            float c = 1.0f + adj.p1;
            return ColorRGBA{
                clamp01((p.r - 0.5f) * c + 0.5f + adj.p0),
                clamp01((p.g - 0.5f) * c + 0.5f + adj.p0),
                clamp01((p.b - 0.5f) * c + 0.5f + adj.p0), p.a};
        }
        case AdjustmentKind::Exposure: {
            float g = std::pow(2.0f, adj.p0);
            float invGam = 1.0f / std::max(0.05f, adj.p2);
            return ColorRGBA{
                std::pow(clamp01(p.r * g + adj.p1), invGam),
                std::pow(clamp01(p.g * g + adj.p1), invGam),
                std::pow(clamp01(p.b * g + adj.p1), invGam), p.a};
        }
        case AdjustmentKind::Invert:
            return ColorRGBA{1.0f - p.r, 1.0f - p.g, 1.0f - p.b, p.a};
        default:
            return p;
    }
}
} // namespace

ColorRGBA Compositor::blend(const ColorRGBA& dst, const ColorRGBA& src, BlendMode mode) {
    float sa = clamp01(src.a);
    if (sa <= 0.0f) return dst;
    float r = blendCh(dst.r, src.r, mode);
    float g = blendCh(dst.g, src.g, mode);
    float b = blendCh(dst.b, src.b, mode);
    float outA = sa + dst.a * (1.0f - sa);
    return ColorRGBA{
        clamp01(r * sa + dst.r * (1.0f - sa)),
        clamp01(g * sa + dst.g * (1.0f - sa)),
        clamp01(b * sa + dst.b * (1.0f - sa)),
        clamp01(outA)};
}

TiledCanvas Compositor::compositeDocument(const Document& doc) {
    const int w = doc.spec().width;
    const int h = doc.spec().height;
    TiledCanvas out(w, h, ColorRGBA{0, 0, 0, 0});
    const auto& layers = doc.layerStack().layers();

    for (size_t i = 0; i < layers.size(); ++i) {
        const auto& layer = layers[i];
        if (!layer.visible || layer.opacity <= 0.0f) continue;

        const Layer* clipBase = (layer.clippingMask && i > 0) ? &layers[i - 1] : nullptr;
        float effOp = clamp01(layer.opacity * layer.fillOpacity);

        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float maskVal = 1.0f;
                if (layer.mask.enabled && !layer.mask.alpha.empty()) {
                    float mv = layer.mask.alpha.getPixel(x - layer.offsetX, y - layer.offsetY).a;
                    if (layer.mask.inverted) mv = 1.0f - mv;
                    maskVal = 1.0f - layer.mask.density * (1.0f - mv);
                }
                if (clipBase) {
                    maskVal *= clipBase->pixels.getPixel(x - clipBase->offsetX, y - clipBase->offsetY).a;
                }

                if (layer.type == LayerType::Adjustment) {
                    ColorRGBA cur = out.getPixel(x, y);
                    ColorRGBA adj = applyAdjustment(cur, layer.adjustment);
                    float a = clamp01(effOp * maskVal);
                    out.setPixel(x, y, ColorRGBA{
                        cur.r * (1 - a) + adj.r * a,
                        cur.g * (1 - a) + adj.g * a,
                        cur.b * (1 - a) + adj.b * a, cur.a});
                    continue;
                }

                ColorRGBA sp = layer.pixels.getPixel(x - layer.offsetX, y - layer.offsetY);
                sp.a *= effOp * maskVal;
                if (sp.a > 1e-4f) {
                    out.setPixel(x, y, blend(out.getPixel(x, y), sp, layer.blendMode));
                }
            }
        }
    }
    return out;
}

void Compositor::flattenDocument(Document& doc) {
    TiledCanvas flat = compositeDocument(doc);
    doc.layerStack().layers().clear();
    auto& bg = doc.layerStack().addLayer(LayerType::Background, "Background", doc.spec().width, doc.spec().height);
    bg.pixels = std::move(flat);
    doc.markDirty(true);
}

} // namespace ps
