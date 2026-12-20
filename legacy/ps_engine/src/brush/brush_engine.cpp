#include "brush/brush_engine.hpp"

#include <algorithm>
#include <cmath>

namespace ps {

namespace {
void stampDab(
    TiledCanvas& target,
    float cx, float cy, float pressure,
    const BrushSettings& s,
    const SelectionMask* sel) {
    float diam = s.diameterPx * (s.sizeJitterByPressure ? std::max(0.1f, pressure) : 1.0f);
    float rad = std::max(0.5f, diam * 0.5f);
    float op = clamp01(s.opacity * s.flow * (s.opacityByPressure ? pressure : 1.0f));
    int x0 = std::max(0, static_cast<int>(std::floor(cx - rad - 1)));
    int x1 = std::min(target.width() - 1, static_cast<int>(std::ceil(cx + rad + 1)));
    int y0 = std::max(0, static_cast<int>(std::floor(cy - rad - 1)));
    int y1 = std::min(target.height() - 1, static_cast<int>(std::ceil(cy + rad + 1)));

    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float dx = (x + 0.5f) - cx;
            float dy = (y + 0.5f) - cy;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (dist > rad) continue;

            float mask = 1.0f;
            if (s.mode != BrushToolMode::Pencil) {
                float rNorm = dist / rad;
                float hard = clamp01(s.hardness);
                if (rNorm > hard) {
                    float t = (rNorm - hard) / std::max(1e-4f, 1.0f - hard);
                    mask = 1.0f - t * t * (3.0f - 2.0f * t);
                }
            }
            if (sel) mask *= sel->get(x, y);
            float a = clamp01(mask * op);
            if (a <= 1e-4f) continue;

            ColorRGBA dst = target.getPixel(x, y);
            switch (s.mode) {
                case BrushToolMode::Brush:
                case BrushToolMode::Pencil: {
                    float outA = a + dst.a * (1.0f - a);
                    target.setPixel(x, y, ColorRGBA{
                        clamp01(s.color.r * a + dst.r * (1.0f - a)),
                        clamp01(s.color.g * a + dst.g * (1.0f - a)),
                        clamp01(s.color.b * a + dst.b * (1.0f - a)),
                        clamp01(outA)});
                    break;
                }
                case BrushToolMode::Eraser:
                    dst.a = clamp01(dst.a * (1.0f - a));
                    target.setPixel(x, y, dst);
                    break;
                case BrushToolMode::CloneStamp: {
                    ColorRGBA src = target.getPixel(x + s.cloneOffsetX, y + s.cloneOffsetY);
                    target.setPixel(x, y, ColorRGBA{
                        clamp01(src.r * a + dst.r * (1.0f - a)),
                        clamp01(src.g * a + dst.g * (1.0f - a)),
                        clamp01(src.b * a + dst.b * (1.0f - a)),
                        std::max(dst.a, src.a * a)});
                    break;
                }
                case BrushToolMode::Dodge:
                    target.setPixel(x, y, ColorRGBA{
                        clamp01(dst.r + a * 0.25f), clamp01(dst.g + a * 0.25f), clamp01(dst.b + a * 0.25f), dst.a});
                    break;
                case BrushToolMode::Burn:
                    target.setPixel(x, y, ColorRGBA{
                        clamp01(dst.r * (1.0f - a * 0.25f)), clamp01(dst.g * (1.0f - a * 0.25f)), clamp01(dst.b * (1.0f - a * 0.25f)), dst.a});
                    break;
            }
        }
    }
}
} // namespace

void BrushEngine::applyStroke(
    TiledCanvas& target,
    const std::vector<BrushPoint>& stroke,
    const BrushSettings& settings,
    const SelectionMask* selection) {
    if (stroke.empty() || target.empty()) return;
    if (stroke.size() == 1) {
        stampDab(target, stroke[0].x, stroke[0].y, stroke[0].pressure, settings, selection);
        return;
    }

    float stepPx = std::max(1.0f, settings.diameterPx * std::max(0.05f, settings.spacing));
    float accum = 0.0f;
    stampDab(target, stroke[0].x, stroke[0].y, stroke[0].pressure, settings, selection);

    for (size_t i = 1; i < stroke.size(); ++i) {
        float dx = stroke[i].x - stroke[i - 1].x;
        float dy = stroke[i].y - stroke[i - 1].y;
        float segLen = std::sqrt(dx * dx + dy * dy);
        if (segLen < 1e-4f) continue;

        float dist = stepPx - accum;
        while (dist <= segLen) {
            float t = dist / segLen;
            float px = stroke[i - 1].x + dx * t;
            float py = stroke[i - 1].y + dy * t;
            float pr = stroke[i - 1].pressure + (stroke[i].pressure - stroke[i - 1].pressure) * t;
            stampDab(target, px, py, pr, settings, selection);
            dist += stepPx;
        }
        accum = segLen - (dist - stepPx);
    }
}

} // namespace ps
