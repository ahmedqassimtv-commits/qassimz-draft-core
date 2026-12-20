#include "vfx/optical_flow.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

FlowField2D OpticalFlow::computeDenseFlow(
    const ImageRGBAF& frameA, const ImageRGBAF& frameB, float alphaSmoothness, int iterations) {
    FlowField2D flow;
    if (frameA.empty() || frameA.width() != frameB.width() || frameA.height() != frameB.height()) return flow;

    const int w = frameA.width(), h = frameA.height();
    flow.width = w;
    flow.height = h;
    flow.data.assign(static_cast<size_t>(w) * h, FlowVec{});

    auto gA = frameA.toGrayscale();
    auto gB = frameB.toGrayscale();
    std::vector<float> ix(static_cast<size_t>(w) * h, 0.0f);
    std::vector<float> iy(static_cast<size_t>(w) * h, 0.0f);
    std::vector<float> it(static_cast<size_t>(w) * h, 0.0f);

    for (int y = 0; y < h - 1; ++y) {
        for (int x = 0; x < w - 1; ++x) {
            size_t i00 = static_cast<size_t>(y) * w + x;
            size_t i10 = i00 + 1;
            size_t i01 = i00 + w;
            size_t i11 = i01 + 1;
            ix[i00] = 0.25f * ((gA[i10] - gA[i00]) + (gA[i11] - gA[i01]) + (gB[i10] - gB[i00]) + (gB[i11] - gB[i01]));
            iy[i00] = 0.25f * ((gA[i01] - gA[i00]) + (gA[i11] - gA[i10]) + (gB[i01] - gB[i00]) + (gB[i11] - gB[i10]));
            it[i00] = 0.25f * ((gB[i00] - gA[i00]) + (gB[i10] - gA[i10]) + (gB[i01] - gA[i01]) + (gB[i11] - gA[i11]));
        }
    }

    float a2 = alphaSmoothness * alphaSmoothness;
    std::vector<FlowVec> next = flow.data;
    for (int iter = 0; iter < std::max(1, iterations); ++iter) {
        for (int y = 1; y < h - 1; ++y) {
            for (int x = 1; x < w - 1; ++x) {
                size_t idx = static_cast<size_t>(y) * w + x;
                float uBar = 0.25f * (flow.data[idx - 1].u + flow.data[idx + 1].u + flow.data[idx - w].u + flow.data[idx + w].u);
                float vBar = 0.25f * (flow.data[idx - 1].v + flow.data[idx + 1].v + flow.data[idx - w].v + flow.data[idx + w].v);
                float gx = ix[idx], gy = iy[idx], gt = it[idx];
                float denom = a2 + gx * gx + gy * gy;
                float factor = (gx * uBar + gy * vBar + gt) / denom;
                next[idx].u = uBar - gx * factor;
                next[idx].v = vBar - gy * factor;
            }
        }
        flow.data.swap(next);
    }
    return flow;
}

ImageRGBAF OpticalFlow::interpolateFrame(
    const ImageRGBAF& frameA, const ImageRGBAF& frameB, float alpha, int flowIterations) {
    if (frameA.empty() || frameB.empty()) return frameA;
    float t = clamp01(alpha);
    FlowField2D flowAB = computeDenseFlow(frameA, frameB, 0.05f, flowIterations);
    FlowField2D flowBA = computeDenseFlow(frameB, frameA, 0.05f, flowIterations);

    ImageRGBAF out(frameA.width(), frameA.height());
    for (int y = 0; y < frameA.height(); ++y) {
        for (int x = 0; x < frameA.width(); ++x) {
            const auto& fAB = flowAB.at(x, y);
            const auto& fBA = flowBA.at(x, y);
            PixelF pA = frameA.sampleBilinear(x - fAB.u * t, y - fAB.v * t, false);
            PixelF pB = frameB.sampleBilinear(x - fBA.u * (1.0f - t), y - fBA.v * (1.0f - t), false);
            out.at(x, y) = PixelF{
                pA.r * (1.0f - t) + pB.r * t,
                pA.g * (1.0f - t) + pB.g * t,
                pA.b * (1.0f - t) + pB.b * t,
                pA.a * (1.0f - t) + pB.a * t};
        }
    }
    return out;
}

ImageRGBAF OpticalFlow::applyPixelMotionBlur(
    const ImageRGBAF& frame, const FlowField2D& flow, float shutterScale, int samples) {
    if (frame.empty() || flow.width != frame.width() || flow.height != frame.height() || samples <= 1) {
        return frame;
    }
    ImageRGBAF out(frame.width(), frame.height());
    float invN = 1.0f / static_cast<float>(samples);

    for (int y = 0; y < frame.height(); ++y) {
        for (int x = 0; x < frame.width(); ++x) {
            const auto& fv = flow.at(x, y);
            float r = 0, g = 0, b = 0, a = 0;
            for (int i = 0; i < samples; ++i) {
                float k = (static_cast<float>(i) / (samples - 1) - 0.5f) * shutterScale;
                PixelF p = frame.sampleBilinear(x + fv.u * k, y + fv.v * k, false);
                r += p.r; g += p.g; b += p.b; a += p.a;
            }
            out.at(x, y) = PixelF{r * invN, g * invN, b * invN, a * invN};
        }
    }
    return out;
}

} // namespace vfx
