// Draft Core engine (EffectDraft Suite) - the Linear technical overlay.
//
// One detection pass per frame, then the overlay is drawn into the output extent only. The algorithms are the
// vendored ones (engine/third_party/linear); everything in this file is the host adapter: engine pixels in,
// engine pixels out, and the two-pass contract around them.
#include "qd/fx/LinearOverlay.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "linear/Detection.h"
#include "linear/Graphics.h"
#include "linear/Mask.h"
#include "linear/Regions.h"
#include "linear/Tracking.h"

namespace qd::fx {
namespace {

// Parameter order is the order render() receives values in, and the order the panel draws them in. A colour
// parameter takes four values, so the indices are offsets into the flat array, not parameter numbers.
enum ParameterIndex : std::size_t {
    kTargetRed = 0,
    kTargetGreen,
    kTargetBlue,
    kTargetAlpha,
    kThreshold,
    kMinimumArea,
    kLabelScale,
    kLabelMode,
    kConnections,
    kValueCount,
};

constexpr double kDefaults[kValueCount] = {0.95, 0.22, 0.18, 1.0, 0.18, 240.0, 2.0, 1.0, 1.0};

const char* const kLabelModeNames[] = {"None", "Node", "Area", "Dimensions", "Track", "Confidence"};

EffectDescriptor descriptorOfLinearOverlay() {
    EffectDescriptor d;
    d.id = "fx.linear.overlay";
    d.name = "Linear Overlay";
    d.category = "Technical";
    d.version = "1.1.0";
    EffectParameter colour;
    colour.id = "targetColour";
    colour.name = "Target Colour";
    colour.control = ParameterControl::Colour;
    colour.components = 4;
    colour.defaultValue = kDefaults[kTargetRed];
    EffectParameter threshold{"threshold", "Colour Threshold", "", ParameterControl::Slider, 1, 0.0, 1.0,
                              kDefaults[kThreshold], {}};
    EffectParameter minimumArea{"minimumArea", "Minimum Area", "px", ParameterControl::Slider, 1, 1.0, 200000.0,
                                kDefaults[kMinimumArea], {}};
    EffectParameter labelScale{"labelScale", "Label Size", "", ParameterControl::Slider, 1, 1.0, 6.0,
                               kDefaults[kLabelScale], {}};
    EffectParameter labelMode{"labelMode", "Label", "", ParameterControl::Popup, 1, 0.0, 5.0, kDefaults[kLabelMode], {}};
    labelMode.choices.assign(std::begin(kLabelModeNames), std::end(kLabelModeNames));
    EffectParameter connections{"connections", "Connections", "", ParameterControl::Checkbox, 1, 0.0, 1.0,
                                kDefaults[kConnections], {}};
    d.parameters = {colour, threshold, minimumArea, labelScale, labelMode, connections};
    return d;
}

double parameter(const RenderRequest& request, std::size_t index) {
    if (request.parameters == nullptr || index >= request.parameterCount) return kDefaults[index];
    const double value = request.parameters[index];
    return std::isfinite(value) ? value : kDefaults[index];
}

// linearToSrgb from a table, straight between its entries: a frame asks for it twelve million times. It is off by less
// than half a step of 8 bits, which is what the pictures come in.
float encoded(float v) {
    constexpr int kSteps = 4096;
    static const std::vector<float> table = [] {
        std::vector<float> t(kSteps + 2);
        for (int i = 0; i < kSteps + 2; ++i) t[std::size_t(i)] = linearToSrgb(float(i) / kSteps * (float(i) / kSteps));  // by the root: dark tones lie close
        return t;
    }();
    const float at = std::sqrt(std::clamp(v, 0.0F, 1.0F)) * kSteps;
    const int i = int(at);
    return table[std::size_t(i)] + (table[std::size_t(i) + 1] - table[std::size_t(i)]) * (at - float(i));
}

// The engine keeps linear premultiplied float pixels; the vendored detector compares colours the way a host hands
// them over (sRGB-encoded, straight alpha), and its Lab conversion expects exactly that.
linear::Image analysisImage(const SourceFrame& source) {
    const int width = source.width();
    const int height = source.height();
    linear::Image image(width, height, {0.0F, 0.0F, 0.0F, 0.0F});
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const Color pixel = source.at(x, y);
            const float alpha = std::clamp(pixel.a, 0.0F, 1.0F);
            linear::Color shown{};
            if (alpha > 0.0F) shown = {encoded(pixel.r / alpha), encoded(pixel.g / alpha), encoded(pixel.b / alpha), alpha};
            image.at(x, y) = shown;
        }
    }
    return image;
}

Color toLinearPremultiplied(linear::Color encoded) {
    const float alpha = std::clamp(encoded.a, 0.0F, 1.0F);
    return {srgbToLinear(std::clamp(encoded.r, 0.0F, 1.0F)) * alpha,
            srgbToLinear(std::clamp(encoded.g, 0.0F, 1.0F)) * alpha,
            srgbToLinear(std::clamp(encoded.b, 0.0F, 1.0F)) * alpha, alpha};
}

class LinearOverlay final : public Effect {
public:
    [[nodiscard]] EffectDescriptor describe() const override { return descriptorOfLinearOverlay(); }

    // Detection is full-frame by nature: the mask is a colour comparison over every pixel, and a region that
    // crosses the requested rect would be measured differently if it were cropped, so the effect always asks for
    // the whole frame and says so through its dependency. The drawing is not full-frame: the output is clipped to
    // what the host asked for, and only that extent is written.
    [[nodiscard]] Result<PreRenderAnswer> preRender(const PreRenderRequest& request) const override {
        if (request.frame.empty()) return makeError("Linear Overlay: the frame has no size");
        PreRenderAnswer answer;
        answer.input = request.frame;
        answer.output = intersect(request.requested, request.frame);
        answer.dependency = ContentDependency::WholeFrame;
        // Motion is the only mode that holds up on real footage: colour detection segments whatever large areas
        // happen to be near the target colour, which on a scene with saturated content is the whole picture. Motion
        // needs the frame before this one, and nothing else - one offset, no history.
        answer.temporal.requested = true;
        answer.temporal.timeOffsetSeconds = -0.04;  // one frame at 25 fps; the host converts for its own rate
        answer.note = "detection compares every pixel of the frame, so the input is the whole frame; the output is "
                      "the requested rect clipped to the frame; the previous frame is the reference for motion";
        return answer;
    }

    Result<void> render(const RenderRequest& request) override {
        if (!request.source.valid()) return makeError("Linear Overlay: no source frame");
        if (!request.target.valid()) return makeError("Linear Overlay: no target frame");
        const PixelRect sourceRect = request.source.rect();
        const PixelRect targetRect = request.target.rect();
        if (!contains(sourceRect, targetRect)) {
            return makeError("Linear Overlay: the target rect is not inside the source rect the pre-render asked for");
        }

        try {
            const linear::Image analysis = analysisImage(request.source);

            // Motion first when the host handed over the previous frame: it is the mode that answers "what moved",
            // which is what the overlay is for. Colour stays the fallback for a still or for a host that gave no
            // reference frame, and the note says which one ran.
            linear::Mask mask;
            if (request.previous.valid() && request.previous.width() == request.source.width() &&
                request.previous.height() == request.source.height()) {
                const linear::Image reference = analysisImage(request.previous);
                linear::MotionDetectionSettings motion;
                const linear::MotionResult moved = linear::detectMotion(analysis, reference, motion);
                mask = moved.confidence;
            } else {
                linear::ColorDetectionSettings detection;
                    detection.target = {static_cast<float>(parameter(request, kTargetRed)),
                                    static_cast<float>(parameter(request, kTargetGreen)),
                                    static_cast<float>(parameter(request, kTargetBlue)),
                                    static_cast<float>(parameter(request, kTargetAlpha))};
                detection.colorSpace = linear::ColorSpace::Lab;
                detection.threshold = static_cast<float>(parameter(request, kThreshold));
                detection.softness = 0.05F;
                detection.preBlurRadius = 0;
                detection.postBlurRadius = 0;
                detection.morphologyRadius = 1;
                mask = linear::detectColor(analysis, detection);
            }

            linear::RegionFilter filter;
            filter.minimumArea = static_cast<std::size_t>(std::max(1.0, parameter(request, kMinimumArea)));
            filter.maximumRegions = 64;
            filter.threshold = 0.5F;
            std::vector<linear::Region> regions = linear::connectedComponents(mask, &analysis, filter);

            // One frame, one deterministic pass: identical frames give identical track ids, which is what makes a
            // label mean the same thing on every render of the same clip.
            linear::TrackingSettings tracking;
            std::vector<linear::FrameRegions> window;
            window.push_back({0, regions});
            regions = linear::trackFrameWindow(std::move(window), tracking).front().regions;

            // Everything below is in the target's own coordinates.
            const float shiftX = static_cast<float>(sourceRect.x - targetRect.x);
            const float shiftY = static_cast<float>(sourceRect.y - targetRect.y);
            for (linear::Region& region : regions) {
                region.bounds.x += shiftX;
                region.bounds.y += shiftY;
                region.centroid.x += shiftX;
                region.centroid.y += shiftY;
                region.weightedCentroid.x += shiftX;
                region.weightedCentroid.y += shiftY;
            }
            regions.erase(std::remove_if(regions.begin(), regions.end(),
                                         [&](const linear::Region& region) {
                                             return region.bounds.x + region.bounds.width <= 0.0F ||
                                                    region.bounds.y + region.bounds.height <= 0.0F ||
                                                    region.bounds.x >= static_cast<float>(targetRect.width) ||
                                                    region.bounds.y >= static_cast<float>(targetRect.height);
                                         }),
                          regions.end());

            linear::Image extent(targetRect.width, targetRect.height, {0.0F, 0.0F, 0.0F, 1.0F});
            linear::Mask extentMask(targetRect.width, targetRect.height, 0.0F);
            for (int y = 0; y < targetRect.height; ++y) {
                for (int x = 0; x < targetRect.width; ++x) {
                    extent.at(x, y) = analysis.at(x + targetRect.x - sourceRect.x, y + targetRect.y - sourceRect.y);
                    extentMask.at(x, y) = mask.at(x + targetRect.x - sourceRect.x, y + targetRect.y - sourceRect.y);
                }
            }

            const linear::Image drawn = linear::renderOverlay(std::move(extent), extentMask, regions,
                                                              styleOf(request), linear::OutputMode::SourceAndOverlay);

            for (int y = 0; y < targetRect.height; ++y) {
                for (int x = 0; x < targetRect.width; ++x) {
                    // The target holds the source already: only what was drawn is written, so a highlight above white
                    // and the grain of the picture come through as they went in.
                    const linear::Color& is = drawn.at(x, y);
                    const linear::Color& was = analysis.at(x + targetRect.x - sourceRect.x, y + targetRect.y - sourceRect.y);
                    if (std::fabs(is.r - was.r) + std::fabs(is.g - was.g) + std::fabs(is.b - was.b) + std::fabs(is.a - was.a) > 0.001F)
                        request.target.set(x, y, toLinearPremultiplied(is));
                }
            }
            return {};
        } catch (const std::exception& error) {
            return makeError(std::string("Linear Overlay: ") + error.what());
        }
    }

private:
    static linear::LabelMode labelModeOf(double index) {
        switch (static_cast<int>(std::lround(std::clamp(index, 0.0, 5.0)))) {
        case 0: return linear::LabelMode::Off;
        case 2: return linear::LabelMode::Area;
        case 3: return linear::LabelMode::Dimensions;
        case 4: return linear::LabelMode::TrackId;
        case 5: return linear::LabelMode::Confidence;
        case 1:
        default: return linear::LabelMode::NodeId;
        }
    }

    static linear::OverlayStyle styleOf(const RenderRequest& request) {
        linear::OverlayStyle style;
        style.boxesEnabled = true;
        style.boxShape = linear::BoxShape::CornerBrackets;
        style.boxColor = {0.0F, 1.0F, 0.75F, 0.9F};
        style.strokeWidth = 2.0F;
        style.padding = 6.0F;
        style.markersEnabled = true;
        style.markerShape = linear::MarkerShape::Ring;
        style.markerColor = {0.0F, 1.0F, 0.75F, 0.9F};
        style.markerSize = 8.0F;
        style.connectionsEnabled = parameter(request, kConnections) >= 0.5;
        style.topology = linear::ConnectionTopology::NearestNeighbor;
        style.maximumConnections = 24;
        style.connectionRadius = 260.0F;
        style.connectionColor = {0.35F, 0.95F, 1.0F, 0.55F};
        style.connectionWidth = 1.5F;
        style.labelMode = labelModeOf(parameter(request, kLabelMode));
        style.maximumLabels = 24;
        style.labelLeaders = true;
        style.labelLeaderColor = {0.0F, 1.0F, 0.75F, 0.75F};
        style.labelStyle.scale = static_cast<int>(std::lround(std::clamp(parameter(request, kLabelScale), 1.0, 6.0)));
        style.labelStyle.padding = 4;
        style.labelStyle.foreground = {0.85F, 1.0F, 0.9F, 1.0F};
        style.labelStyle.background = {0.02F, 0.08F, 0.07F, 0.78F};
        style.labelStyle.backgroundEnabled = true;
        style.labelStyle.border = {0.0F, 1.0F, 0.75F, 0.55F};
        style.labelStyle.borderThickness = 1;
        style.globalOpacity = 1.0F;
        return style;
    }
};

} // namespace

EffectPtr createLinearOverlay() { return std::make_unique<LinearOverlay>(); }

} // namespace qd::fx
