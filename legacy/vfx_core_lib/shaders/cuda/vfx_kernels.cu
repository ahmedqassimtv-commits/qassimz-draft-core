// =============================================================================
//  VFX Core Library - NVIDIA CUDA Kernels (Targets sm_50+, PTX 7.8 compatible)
//  Compile to PTX: nvcc -ptx -arch=sm_50 vfx_kernels.cu -o vfx_kernels.ptx
// =============================================================================

#include <cuda_runtime.h>
#include <math.h>

__device__ inline float clamp01_cu(float v) { return fminf(1.0f, fmaxf(0.0f, v)); }

__device__ inline float acesFilmic_cu(float x) {
    return clamp01_cu((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

// ITU-R BT.2390 Hermite knee, matching the CPU and HLSL implementations
__device__ inline float itu2390Curve_cu(float x, float maxRatio) {
    float ks = 0.75f;
    if (x <= ks) return x;
    float t = clamp01_cu((x - ks) / fmaxf(0.01f, maxRatio - ks));
    float h00 = 2.0f * t * t * t - 3.0f * t * t + 1.0f;
    float h10 = t * t * t - 2.0f * t * t + t;
    float h01 = -2.0f * t * t * t + 3.0f * t * t;
    return clamp01_cu(h00 * ks + h10 * (1.0f - ks) + h01);
}

// 1. Color Wheels + ToneMap Kernel
extern "C" __global__ void vfx_color_wheels_tonemap(
    const float4* __restrict__ inBuf,
    float4* __restrict__ outBuf,
    int width, int height,
    float3 lift, float3 gamma, float3 gain,
    float saturation, int toneMapMode, float maxLumRatio) {
    int x = blockIdx.x * blockDim.x + threadIdx.x;
    int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= width || y >= height) return;

    int idx = y * width + x;
    float4 s = inBuf[idx];
    float r = powf(fmaxf(0.0f, (s.x + lift.x) * gain.x), 1.0f / fmaxf(0.05f, gamma.x));
    float g = powf(fmaxf(0.0f, (s.y + lift.y) * gain.y), 1.0f / fmaxf(0.05f, gamma.y));
    float b = powf(fmaxf(0.0f, (s.z + lift.z) * gain.z), 1.0f / fmaxf(0.05f, gamma.z));

    float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    r = lum + (r - lum) * saturation;
    g = lum + (g - lum) * saturation;
    b = lum + (b - lum) * saturation;

    if (toneMapMode == 1) {
        r /= (1.0f + r); g /= (1.0f + g); b /= (1.0f + b);
    } else if (toneMapMode == 2) {
        float m = fmaxf(fmaxf(r, g), fmaxf(b, 1e-5f));
        float scale = itu2390Curve_cu(m, maxLumRatio) / m;
        r *= scale; g *= scale; b *= scale;
    } else if (toneMapMode == 3) {
        r = acesFilmic_cu(r); g = acesFilmic_cu(g); b = acesFilmic_cu(b);
    }
    outBuf[idx] = make_float4(clamp01_cu(r), clamp01_cu(g), clamp01_cu(b), s.w);
}

// 2. UltraKey Chroma Key + Spill Suppression Kernel
extern "C" __global__ void vfx_ultrakey_chroma(
    const float4* __restrict__ inBuf,
    float4* __restrict__ outBuf,
    int width, int height,
    float3 keyCol, float transparency, float pedestal, float spillSuppression, int viewMode) {
    int x = blockIdx.x * blockDim.x + threadIdx.x;
    int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= width || y >= height) return;

    int idx = y * width + x;
    float4 s = inBuf[idx];
    float cb = -0.168736f * s.x - 0.331264f * s.y + 0.5f * s.z;
    float cr =  0.5f * s.x      - 0.418688f * s.y - 0.081312f * s.z;
    float kcb = -0.168736f * keyCol.x - 0.331264f * keyCol.y + 0.5f * keyCol.z;
    float kcr =  0.5f * keyCol.x      - 0.418688f * keyCol.y - 0.081312f * keyCol.z;

    float dist = hypotf(cb - kcb, cr - kcr);
    float alpha = clamp01_cu((dist - transparency) / fmaxf(1e-4f, pedestal));

    float g = s.y;
    float rbAvg = 0.5f * (s.x + s.z);
    if (g > rbAvg) g -= (g - rbAvg) * clamp01_cu(spillSuppression);

    if (viewMode == 1)      outBuf[idx] = make_float4(alpha, alpha, alpha, 1.0f);
    else if (viewMode == 2) outBuf[idx] = make_float4(s.x, g, s.z, 1.0f);
    else                    outBuf[idx] = make_float4(s.x, g, s.z, s.w * alpha);
}

// 3. StabilizerWarp 3x3 Homography Kernel
extern "C" __global__ void vfx_stabilizer_warp(
    const float4* __restrict__ inBuf,
    float4* __restrict__ outBuf,
    int width, int height,
    const float* __restrict__ H) {
    int x = blockIdx.x * blockDim.x + threadIdx.x;
    int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= width || y >= height) return;

    float denom = H[6] * x + H[7] * y + H[8];
    if (fabsf(denom) < 1e-6f) {
        outBuf[y * width + x] = make_float4(0, 0, 0, 0);
        return;
    }
    float sx = (H[0] * x + H[1] * y + H[2]) / denom;
    float sy = (H[3] * x + H[4] * y + H[5]) / denom;
    if (sx < 0 || sy < 0 || sx >= width - 1 || sy >= height - 1) {
        outBuf[y * width + x] = make_float4(0, 0, 0, 0);
        return;
    }
    int x0 = (int)floorf(sx), y0 = (int)floorf(sy);
    float tx = sx - x0, ty = sy - y0;
    float4 p00 = inBuf[y0 * width + x0];
    float4 p10 = inBuf[y0 * width + x0 + 1];
    float4 p01 = inBuf[(y0 + 1) * width + x0];
    float4 p11 = inBuf[(y0 + 1) * width + x0 + 1];

    float4 top = make_float4(p00.x + (p10.x - p00.x) * tx, p00.y + (p10.y - p00.y) * tx,
                             p00.z + (p10.z - p00.z) * tx, p00.w + (p10.w - p00.w) * tx);
    float4 bot = make_float4(p01.x + (p11.x - p01.x) * tx, p01.y + (p11.y - p01.y) * tx,
                             p01.z + (p11.z - p01.z) * tx, p01.w + (p11.w - p01.w) * tx);
    outBuf[y * width + x] = make_float4(top.x + (bot.x - top.x) * ty, top.y + (bot.y - top.y) * ty,
                                        top.z + (bot.z - top.z) * ty, top.w + (bot.w - top.w) * ty);
}
