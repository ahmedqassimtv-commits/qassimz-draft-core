#pragma once
// Draft Core engine (EffectDraft Suite) - in-between frames for slow motion and frame-rate changes
// (Premiere's Frame Blending and Optical Flow).
#include <vector>

#include "qd/image/Image.h"

namespace qd::gpu { class Device; }

namespace qd::interp {

// Cross-fade: (1 - t) * a + t * b. Same size images, premultiplied.
[[nodiscard]] Image blend(const Image& a, const Image& b, float t);

// Dense motion field from `from` to `to`, computed at a reduced size (max width `maxWidth`).
// u/v are in working pixels; scale converts them to full-size pixels.
struct Flow {
    int width = 0, height = 0;
    float scale = 1;
    std::vector<float> u, v;
};
Flow computeFlow(const Image& from, const Image& to, int maxWidth = 480);

// Both directions between two frames: computed once per source pair and reused for every t in between
// (slow motion asks for several in-betweens of the same pair).
struct FlowPair {
    Flow f01, f10;
};
FlowPair computeFlowPair(const Image& a, const Image& b);

// Motion-compensated in-between frame at t in (0, 1): both frames are warped along the estimated
// motion to time t and mixed (bidirectional flow, Super-SloMo style intermediate flow approximation).
[[nodiscard]] Image warpInBetween(const Image& a, const Image& b, const FlowPair& flow, float t);
// The same warp on the GPU (kernel flow_warp, within 2e-3 of the CPU). The flows stay CPU-computed: they
// run at 480 px wide, while the warp runs at full size.
[[nodiscard]] Image warpInBetweenGpu(gpu::Device& dev, const Image& a, const Image& b, const FlowPair& flow, float t);
[[nodiscard]] Image opticalFlow(const Image& a, const Image& b, float t);

} // namespace qd::interp
