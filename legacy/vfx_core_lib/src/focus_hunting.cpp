#include "vfx/focus_hunting.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {
double clampVal(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}

// 1D cubic Bezier for P0=0, P1=c1, P2=c2, P3=1
double cubicBezier(double u, double c1, double c2) {
    double inv = 1.0 - u;
    return 3.0 * inv * inv * u * c1 + 3.0 * inv * u * u * c2 + u * u * u;
}

double cubicBezierDeriv(double u, double c1, double c2) {
    double inv = 1.0 - u;
    return 3.0 * inv * inv * c1 + 6.0 * inv * u * (c2 - c1) + 3.0 * u * u * (1.0 - c2);
}
} // namespace

double FocusHuntingEffect::evaluateBezierEase(double t, double influencePercent) {
    t = clampVal(t, 0.0, 1.0);
    if (t <= 0.0) return 0.0;
    if (t >= 1.0) return 1.0;

    // Symmetric ease-in / ease-out with zero slope at endpoints:
    // x(u) uses control points (inf, 1 - inf); y(u) uses (0, 1).
    double inf = clampVal(influencePercent, 0.0, 100.0) / 100.0;
    double x1 = inf;
    double x2 = 1.0 - inf;

    // Solve x(u) = t via Newton-Raphson + bisection fallback
    double u = t;
    for (int i = 0; i < 8; ++i) {
        double err = cubicBezier(u, x1, x2) - t;
        if (std::abs(err) < 1e-7) break;
        double d = cubicBezierDeriv(u, x1, x2);
        if (std::abs(d) < 1e-6) break;
        u = clampVal(u - err / d, 0.0, 1.0);
    }
    return cubicBezier(u, 0.0, 1.0);
}

double FocusHuntingEffect::evaluateBlurEnvelope(
    double localTimeSec, double durationSec, double frameDurationSec) {
    if (durationSec <= 0.0 || localTimeSec < 0.0 || localTimeSec > durationSec) {
        return 0.0;
    }

    // 18-frame baseline blur envelope:
    // f 0 -> 0, f 4 -> 8, f 8 -> 18, f 13 -> 5, f 18 -> 0
    static constexpr double kBaselineFrames = 18.0;
    static constexpr double kKeyFrames[5]   = {0.0, 4.0, 8.0, 13.0, 18.0};
    static constexpr double kKeyValues[5]   = {0.0, 8.0, 18.0, 5.0, 0.0};

    double ratio = durationSec / (kBaselineFrames * frameDurationSec);
    double times[5];
    for (int i = 0; i < 5; ++i) {
        double kt = (kKeyFrames[i] * ratio) * frameDurationSec;
        times[i] = std::min(kt, std::max(0.0, durationSec - frameDurationSec));
    }

    if (localTimeSec <= times[0]) return kKeyValues[0];
    for (int i = 0; i < 4; ++i) {
        if (localTimeSec <= times[i + 1]) {
            double span = times[i + 1] - times[i];
            if (span <= 1e-9) return kKeyValues[i + 1];
            double alpha = (localTimeSec - times[i]) / span;
            return kKeyValues[i] + (kKeyValues[i + 1] - kKeyValues[i]) * alpha;
        }
    }
    return kKeyValues[4];
}

FocusHuntingFrameState FocusHuntingEffect::evaluateZoomRackFocus(
    double relativeTimeSec, const ZoomRackFocusParams& params) {
    FocusHuntingFrameState state;
    int durFrames = static_cast<int>(std::round(clampVal(params.durationFrames, 6.0, 60.0)));
    double zoomPct = clampVal(params.zoomPercent, 10.0, 300.0);
    double fd = 1.0 / std::max(1.0, params.fps);

    double zoomDurSec = durFrames * fd;
    double ratio = static_cast<double>(durFrames) / 30.0;
    int focusOffsetFrames = static_cast<int>(std::round(10.0 * ratio));
    int focusDurFrames = std::max(static_cast<int>(std::round(18.0 * ratio)), 2);

    double focusStartSec = focusOffsetFrames * fd;
    double focusDurSec = focusDurFrames * fd;

    // Scale interpolation (100% -> 100% + zoomPct)
    if (relativeTimeSec <= 0.0) {
        state.scaleFactor = 1.0;
    } else if (relativeTimeSec >= zoomDurSec) {
        state.scaleFactor = 1.0 + zoomPct / 100.0;
    } else {
        double eased = evaluateBezierEase(relativeTimeSec / zoomDurSec, params.easeInfluence);
        state.scaleFactor = 1.0 + (zoomPct / 100.0) * eased;
    }

    // Focus hunting blur envelope
    double blurLocal = relativeTimeSec - focusStartSec;
    if (blurLocal >= 0.0 && blurLocal <= focusDurSec) {
        state.blurRadius = evaluateBlurEnvelope(blurLocal, focusDurSec, fd);
        state.blurActive = state.blurRadius > 0.01;
    }

    return state;
}

FocusHuntingFrameState FocusHuntingEffect::evaluateStaticRackFocus(
    double relativeTimeSec, const StaticRackFocusParams& params) {
    FocusHuntingFrameState state;
    int durFrames = static_cast<int>(std::round(clampVal(params.durationFrames, 6.0, 60.0)));
    double fd = 1.0 / std::max(1.0, params.fps);
    double focusDurSec = durFrames * fd;

    state.scaleFactor = 1.0;
    if (relativeTimeSec >= 0.0 && relativeTimeSec <= focusDurSec) {
        state.blurRadius = evaluateBlurEnvelope(relativeTimeSec, focusDurSec, fd);
        state.blurActive = state.blurRadius > 0.01;
    }
    return state;
}

ImageRGBAF FocusHuntingEffect::renderFrame(
    const ImageRGBAF& input, const FocusHuntingFrameState& state, int blurIterations) {
    if (input.empty()) return input;

    ImageRGBAF zoomed(input.width(), input.height());
    double scale = std::max(0.01, state.scaleFactor);

    if (std::abs(scale - 1.0) > 1e-5) {
        float cx = static_cast<float>(input.width() - 1) * 0.5f;
        float cy = static_cast<float>(input.height() - 1) * 0.5f;
        float invScale = static_cast<float>(1.0 / scale);

        for (int y = 0; y < input.height(); ++y) {
            float sy = (static_cast<float>(y) - cy) * invScale + cy;
            for (int x = 0; x < input.width(); ++x) {
                float sx = (static_cast<float>(x) - cx) * invScale + cx;
                zoomed.at(x, y) = input.sampleBilinear(sx, sy, false);
            }
        }
    } else {
        zoomed = input;
    }

    if (state.blurActive && state.blurRadius > 0.01) {
        float r = static_cast<float>(state.blurRadius);
        return ImageRGBAF::fastBoxBlur(zoomed, r, r, blurIterations);
    }
    return zoomed;
}

} // namespace vfx
