// =============================================================================
//  VFX Core Library - OpenCL C 1.2+ Compute Kernels (AMD / Intel / NVIDIA)
// =============================================================================

inline float clamp01_cl(float v) { return clamp(v, 0.0f, 1.0f); }

inline float acesFilmic_cl(float x) {
    return clamp01_cl((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

// ITU-R BT.2390 Hermite knee, matching the CPU and HLSL implementations
inline float itu2390Curve_cl(float x, float maxRatio) {
    float ks = 0.75f;
    if (x <= ks) return x;
    float t = clamp01_cl((x - ks) / fmax(0.01f, maxRatio - ks));
    float h00 = 2.0f * t * t * t - 3.0f * t * t + 1.0f;
    float h10 = t * t * t - 2.0f * t * t + t;
    float h01 = -2.0f * t * t * t + 3.0f * t * t;
    return clamp01_cl(h00 * ks + h10 * (1.0f - ks) + h01);
}

__kernel void vfx_color_wheels_tonemap(
    __global const float4* inBuf,
    __global float4* outBuf,
    int width, int height,
    float4 liftSat,
    float4 gammaMode,
    float4 gainPeak,
    float maxLumRatio) {
    int x = get_global_id(0);
    int y = get_global_id(1);
    if (x >= width || y >= height) return;

    int idx = y * width + x;
    float4 s = inBuf[idx];
    float3 c = pow(fmax((float3)(0.0f), (s.xyz + liftSat.xyz) * gainPeak.xyz),
                   1.0f / fmax((float3)(0.05f), gammaMode.xyz));
    float lum = dot(c, (float3)(0.2126f, 0.7152f, 0.0722f));
    c = mix((float3)(lum), c, liftSat.w);

    int mode = (int)gammaMode.w;
    if (mode == 1)      c = c / (1.0f + c);
    else if (mode == 2) {
        float m = fmax(fmax(c.x, c.y), fmax(c.z, 1e-5f));
        c *= itu2390Curve_cl(m, maxLumRatio) / m;
    }
    else if (mode == 3) c = (float3)(acesFilmic_cl(c.x), acesFilmic_cl(c.y), acesFilmic_cl(c.z));

    outBuf[idx] = (float4)(clamp(c, 0.0f, 1.0f), s.w);
}

__kernel void vfx_ultrakey_chroma(
    __global const float4* inBuf,
    __global float4* outBuf,
    int width, int height,
    float4 keyCol,
    float4 keyParams) {
    int x = get_global_id(0);
    int y = get_global_id(1);
    if (x >= width || y >= height) return;

    int idx = y * width + x;
    float4 s = inBuf[idx];
    float2 cbcrS = (float2)(
        -0.168736f * s.x - 0.331264f * s.y + 0.5f * s.z,
         0.5f * s.x      - 0.418688f * s.y - 0.081312f * s.z);
    float2 cbcrK = (float2)(
        -0.168736f * keyCol.x - 0.331264f * keyCol.y + 0.5f * keyCol.z,
         0.5f * keyCol.x      - 0.418688f * keyCol.y - 0.081312f * keyCol.z);

    float alpha = clamp01_cl((length(cbcrS - cbcrK) - keyParams.x) / fmax(1e-4f, keyParams.y));
    float3 c = s.xyz;
    float rbAvg = 0.5f * (c.x + c.z);
    if (c.y > rbAvg) c.y -= (c.y - rbAvg) * clamp01_cl(keyParams.z);

    int viewMode = (int)keyParams.w;
    if (viewMode == 1)      outBuf[idx] = (float4)(alpha, alpha, alpha, 1.0f);
    else if (viewMode == 2) outBuf[idx] = (float4)(c, 1.0f);
    else                    outBuf[idx] = (float4)(c, s.w * alpha);
}
