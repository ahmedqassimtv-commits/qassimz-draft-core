// Draft Core engine (EffectDraft Suite) - the Linear overlay's label text.
//
// The vendored core declares its text seam in linear/TextRaster.h and upstream implements it with GDI (a bitmap
// face, and GetTextExtentPoint32/TextOut for an installed Windows font). This file is the engine's implementation
// of that same seam: qd::text lays the string out with HarfBuzz and FreeType and returns it as an image, so a label
// is drawn with the same text stack as every other string the engine draws - no GDI, no Windows-only path, and
// Arabic in a label shapes correctly.
//
// Upstream's BitmapTextStyle is the input: scale, padding, foreground/background colours, border and shadow. Its
// "scale" is the pixel scale of a 7-pixel bitmap face, so the em size the engine is asked for is ten times it
// (a 7px cap height is about 0.7 of an em).
#include <algorithm>
#include <cmath>
#include <exception>
#include <string>

#include "linear/TextRaster.h"

#include "qd/core/Math.h"
#include "qd/image/Image.h"
#include "qd/text/Text.h"

namespace {

constexpr const char* kLabelFamily = "Noto Sans";

float emSizeFor(const linear::BitmapTextStyle& style) {
    return static_cast<float>(std::clamp(style.scale, 1, 6)) * 10.0F;
}

qd::text::TextStyle engineStyle(const std::string& text, const linear::BitmapTextStyle& style) {
    qd::text::TextStyle engine;
    engine.text = text;
    engine.family = style.fontFamily.empty() ? kLabelFamily : style.fontFamily;
    engine.size = emSizeFor(style);
    engine.align = qd::text::Align::Start;
    engine.fill = qd::Color(qd::srgbToLinear(std::clamp(style.foreground.r, 0.0F, 1.0F)),
                            qd::srgbToLinear(std::clamp(style.foreground.g, 0.0F, 1.0F)),
                            qd::srgbToLinear(std::clamp(style.foreground.b, 0.0F, 1.0F)),
                            std::clamp(style.foreground.a, 0.0F, 1.0F));
    engine.strokeWidth = 0.0F;
    engine.shadow = qd::Color(0, 0, 0, 0);
    return engine;
}

int platePadding(const linear::BitmapTextStyle& style) { return std::max(0, style.padding); }
int borderThickness(const linear::BitmapTextStyle& style) {
    return style.border.a > 0.0F ? std::max(0, style.borderThickness) : 0;
}

// Blends one straight-alpha sRGB colour over the destination, the way the vendored rasterizer does it.
void blendOver(linear::Image& image, int x, int y, const linear::Color& colour) {
    if (x < 0 || y < 0 || x >= image.width() || y >= image.height()) return;
    const float coverage = std::clamp(colour.a, 0.0F, 1.0F);
    if (coverage <= 0.0F) return;
    linear::Color& destination = image.at(x, y);
    const float inverse = 1.0F - coverage;
    destination.r = colour.r * coverage + destination.r * inverse;
    destination.g = colour.g * coverage + destination.g * inverse;
    destination.b = colour.b * coverage + destination.b * inverse;
    destination.a = coverage + destination.a * inverse;
}

void fillPlate(linear::Image& image, const linear::Point& topLeft, int width, int height,
               const linear::Color& colour, float cornerRadius) {
    const float radius = std::max(0.0F, std::min(cornerRadius, static_cast<float>(std::min(width, height)) * 0.5F));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (radius > 0.0F) {
                const float nearestX = std::clamp(static_cast<float>(x) + 0.5F, radius,
                                                  static_cast<float>(width) - radius);
                const float nearestY = std::clamp(static_cast<float>(y) + 0.5F, radius,
                                                  static_cast<float>(height) - radius);
                const float dx = static_cast<float>(x) + 0.5F - nearestX;
                const float dy = static_cast<float>(y) + 0.5F - nearestY;
                if (dx * dx + dy * dy > radius * radius) continue;
            }
            blendOver(image, static_cast<int>(topLeft.x) + x, static_cast<int>(topLeft.y) + y, colour);
        }
    }
}

void strokePlate(linear::Image& image, const linear::Point& topLeft, int width, int height,
                 const linear::Color& colour, int thickness) {
    if (thickness <= 0) return;
    for (int t = 0; t < thickness; ++t) {
        for (int x = 0; x < width; ++x) {
            blendOver(image, static_cast<int>(topLeft.x) + x, static_cast<int>(topLeft.y) + t, colour);
            blendOver(image, static_cast<int>(topLeft.x) + x, static_cast<int>(topLeft.y) + height - 1 - t, colour);
        }
        for (int y = 0; y < height; ++y) {
            blendOver(image, static_cast<int>(topLeft.x) + t, static_cast<int>(topLeft.y) + y, colour);
            blendOver(image, static_cast<int>(topLeft.x) + width - 1 - t, static_cast<int>(topLeft.y) + y, colour);
        }
    }
}

} // namespace

namespace linear {

TextMetrics measureBitmapText(const std::string& text, const BitmapTextStyle& style) noexcept {
    const int padding = platePadding(style);
    const int border = borderThickness(style);
    const int frame = padding * 2 + border * 2;
    try {
        const auto laidOut = qd::text::layout(engineStyle(text, style));
        if (laidOut) {
            TextMetrics metrics;
            metrics.width = static_cast<int>(std::ceil(laidOut.value().width)) + frame;
            metrics.height = static_cast<int>(std::ceil(laidOut.value().height)) + frame;
            return metrics;
        }
    } catch (...) {
        // Reported by rasterizeBitmapText, which is where the plate is drawn.
    }
    // No usable font: reserve a plate of the same shape so labels keep their places instead of piling up.
    TextMetrics fallback;
    const int glyphWidth = std::max(1, style.scale) * 6;
    fallback.width = static_cast<int>(text.size()) * glyphWidth + frame;
    fallback.height = std::max(1, style.scale) * 7 + frame;
    return fallback;
}

void rasterizeBitmapText(Image& image, Point topLeft, const std::string& text, const BitmapTextStyle& style) {
    const TextMetrics metrics = measureBitmapText(text, style);
    if (metrics.width <= 0 || metrics.height <= 0) return;

    if (style.shadow.a > 0.0F) {
        const Point shadowAt{topLeft.x + style.shadowOffset.x, topLeft.y + style.shadowOffset.y};
        fillPlate(image, shadowAt, metrics.width, metrics.height, style.shadow, style.cornerRadius);
    }
    if (style.backgroundEnabled) {
        fillPlate(image, topLeft, metrics.width, metrics.height, style.background, style.cornerRadius);
    }
    strokePlate(image, topLeft, metrics.width, metrics.height, style.border, borderThickness(style));

    const int padding = platePadding(style);
    const int border = borderThickness(style);
    try {
        qd::Vec2 origin{};
        const auto rendered = qd::text::render(engineStyle(text, style), &origin);
        if (!rendered) return;
        const qd::Image& block = rendered.value();
        // render() pads the block for stroke and shadow; `origin` is where the layout's top-left sits inside it.
        const int drawX = static_cast<int>(topLeft.x) + padding + border - static_cast<int>(std::lround(origin.x));
        const int drawY = static_cast<int>(topLeft.y) + padding + border - static_cast<int>(std::lround(origin.y));
        for (int y = 0; y < block.height(); ++y) {
            for (int x = 0; x < block.width(); ++x) {
                const qd::Color pixel = block.pixel(x, y);
                const float alpha = std::clamp(pixel.a, 0.0F, 1.0F);
                if (alpha <= 0.0F) continue;
                // Premultiplied linear in, straight sRGB out: the overlay's own colour space.
                Color colour{qd::linearToSrgb(std::clamp(pixel.r / alpha, 0.0F, 1.0F)),
                             qd::linearToSrgb(std::clamp(pixel.g / alpha, 0.0F, 1.0F)),
                             qd::linearToSrgb(std::clamp(pixel.b / alpha, 0.0F, 1.0F)), alpha};
                blendOver(image, drawX + x, drawY + y, colour);
            }
        }
    } catch (...) {
        // The plate stays: a label whose face cannot be loaded is visible as an empty plate rather than as a gap
        // nobody notices.
    }
}

} // namespace linear
