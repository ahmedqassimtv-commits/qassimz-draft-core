// =============================================================================
//  VFX Core Library - DirectX 12 HLSL Compute Shaders (Shader Model 6.0)
//  Compile with: dxc -T cs_6_0 -E <EntryPoint> vfx_compute_shaders.hlsl -Fo out.cso
// =============================================================================

Texture2D<float4> gInputTex  : register(t0);
Texture2D<float4> gInputTex2 : register(t1);
RWTexture2D<float4> gOutputTex : register(u0);
SamplerState gLinearClamp : register(s0);

cbuffer VfxParamsCB : register(b0) {
    uint2 gDims;
    float4 gParam0; // general params
    float4 gParam1;
    float4 gParam2;
    float4 gParam3;
    float4x4 gMatrix;
};

static const float kPi = 3.14159265359f;

float acesFilmic(float x) {
    return saturate((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

float itu2390Curve(float x, float maxRatio) {
    float ks = 0.75f;
    if (x <= ks) return x;
    float t = saturate((x - ks) / max(0.01f, maxRatio - ks));
    float h00 = 2.0f * t * t * t - 3.0f * t * t + 1.0f;
    float h10 = t * t * t - 2.0f * t * t + t;
    float h01 = -2.0f * t * t * t + 3.0f * t * t;
    return saturate(h00 * ks + h10 * (1.0f - ks) + h01);
}

// ── 1. Color Wheels + HDR Tone Mapping (16x16x1) ─────────────────────────────
[numthreads(16, 16, 1)]
void CS_ColorWheelsToneMap(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gDims.x || dtid.y >= gDims.y) return;
    float4 s = gInputTex[dtid.xy];
    float3 lift  = gParam0.xyz;
    float3 gamma = max(0.05f, gParam1.xyz);
    float3 gain  = gParam2.xyz;
    float sat    = gParam0.w;
    float mode   = gParam1.w; // 0=None, 1=Reinhard, 2=ITU2390, 3=ACES
    float maxRat = max(1.0f, gParam2.w);

    float3 c = pow(max(0.0f, (s.rgb + lift) * gain), 1.0f / gamma);
    float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
    c = lerp(lum.xxx, c, sat);

    if (mode > 0.5f && mode < 1.5f) {
        c = c / (1.0f + c);
    } else if (mode >= 1.5f && mode < 2.5f) {
        float m = max(max(c.r, c.g), max(c.b, 1e-5f));
        c *= itu2390Curve(m, maxRat) / m;
    } else if (mode >= 2.5f) {
        c = float3(acesFilmic(c.r), acesFilmic(c.g), acesFilmic(c.b));
    }
    gOutputTex[dtid.xy] = float4(saturate(c), s.a);
}

// ── 2. UltraKey YCbCr Chroma Key + Spill Suppression (16x16x1) ───────────────
[numthreads(16, 16, 1)]
void CS_UltraKeyChroma(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gDims.x || dtid.y >= gDims.y) return;
    float4 s = gInputTex[dtid.xy];
    float3 keyCol = gParam0.xyz;
    float transp  = gParam1.x;
    float ped     = max(1e-4f, gParam1.y);
    float spill   = saturate(gParam1.z);
    int viewMode  = (int)gParam1.w;

    float2 cbcrS = float2(
        -0.168736f * s.r - 0.331264f * s.g + 0.5f * s.b,
         0.5f * s.r      - 0.418688f * s.g - 0.081312f * s.b);
    float2 cbcrK = float2(
        -0.168736f * keyCol.r - 0.331264f * keyCol.g + 0.5f * keyCol.b,
         0.5f * keyCol.r      - 0.418688f * keyCol.g - 0.081312f * keyCol.b);

    float alpha = saturate((length(cbcrS - cbcrK) - transp) / ped);
    float3 c = s.rgb;
    float rbAvg = 0.5f * (c.r + c.b);
    if (c.g > rbAvg) c.g -= (c.g - rbAvg) * spill;

    if (viewMode == 1)      gOutputTex[dtid.xy] = float4(alpha.xxx, 1.0f);
    else if (viewMode == 2) gOutputTex[dtid.xy] = float4(c, 1.0f);
    else                    gOutputTex[dtid.xy] = float4(c, s.a * alpha);
}

// ── 3. Shared-Memory Horizontal Separable Gaussian Blur (128x1x1) ────────────
groupshared float4 gTile[128 + 32];
[numthreads(128, 1, 1)]
void CS_GaussianBlurH(uint3 dtid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID) {
    int radius = min(16, max(1, (int)gParam0.x));
    float sigma = max(0.5f, gParam0.y);
    int x = (int)dtid.x;
    int y = (int)dtid.y;
    int clampedX = clamp(x, 0, (int)gDims.x - 1);
    int clampedY = clamp(y, 0, (int)gDims.y - 1);

    gTile[gtid.x + radius] = gInputTex[int2(clampedX, clampedY)];
    if ((int)gtid.x < radius) {
        gTile[gtid.x] = gInputTex[int2(clamp(x - radius, 0, (int)gDims.x - 1), clampedY)];
        gTile[gtid.x + 128 + radius] = gInputTex[int2(clamp(x + 128, 0, (int)gDims.x - 1), clampedY)];
    }
    GroupMemoryBarrierWithGroupSync();

    if (dtid.x >= gDims.x || dtid.y >= gDims.y) return;
    float4 sum = 0.0f;
    float wSum = 0.0f;
    float inv2s2 = 1.0f / (2.0f * sigma * sigma);
    for (int i = -radius; i <= radius; ++i) {
        float w = exp(-(float)(i * i) * inv2s2);
        sum += gTile[gtid.x + radius + i] * w;
        wSum += w;
    }
    gOutputTex[dtid.xy] = sum / wSum;
}

// ── 4. StabilizerWarp 3x3 Homography Warp (32x4x1) ───────────────────────────
[numthreads(32, 4, 1)]
void CS_StabilizerWarp(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gDims.x || dtid.y >= gDims.y) return;
    float3 p = mul((float3x3)gMatrix, float3((float)dtid.x, (float)dtid.y, 1.0f));
    if (abs(p.z) < 1e-6f) {
        gOutputTex[dtid.xy] = float4(0, 0, 0, 0);
        return;
    }
    float2 uv = (p.xy / p.z + 0.5f) / float2(gDims);
    gOutputTex[dtid.xy] = gInputTex.SampleLevel(gLinearClamp, uv, 0);
}

// ── 5. VR 360 Equirectangular Sphere Rotation (16x16x1) ──────────────────────
[numthreads(16, 16, 1)]
void CS_VRRotateSphere(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gDims.x || dtid.y >= gDims.y) return;
    float2 uv = (float2(dtid.xy) + 0.5f) / float2(gDims);
    float lon = (uv.x - 0.5f) * 2.0f * kPi;
    float lat = (0.5f - uv.y) * kPi;

    float3 dir = float3(cos(lat) * cos(lon), sin(lat), cos(lat) * sin(lon));
    float3 rot = mul((float3x3)gMatrix, dir);

    float srcLon = atan2(rot.z, rot.x);
    float srcLat = asin(clamp(rot.y, -1.0f, 1.0f));
    float2 srcUv = float2(srcLon / (2.0f * kPi) + 0.5f, 0.5f - srcLat / kPi);
    gOutputTex[dtid.xy] = gInputTex.SampleLevel(gLinearClamp, srcUv, 0);
}

// ── 6. Stereo 3D Dubois Balanced Colored Red-Blue Anaglyph (16x16x1) ─────────
[numthreads(16, 16, 1)]
void CS_StereoAnaglyph(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gDims.x || dtid.y >= gDims.y) return;
    float2 uv = (float2(dtid.xy) + 0.5f) / float2(gDims);
    float2 shift = float2(gParam0.x * 0.5f / gDims.x, gParam0.y * 0.5f / gDims.y);
    float4 pl = gInputTex.SampleLevel(gLinearClamp, uv - shift, 0);
    float4 pr = gInputTex2.SampleLevel(gLinearClamp, uv + shift, 0);

    float3 lOut = float3(
         0.4561f * pl.r + 0.500484f * pl.g + 0.176381f * pl.b,
        -0.0400822f * pl.r - 0.0378246f * pl.g - 0.0157589f * pl.b,
        -0.0152161f * pl.r - 0.0205971f * pl.g - 0.00546856f * pl.b);
    float3 rOut = float3(
        -0.0434706f * pr.r - 0.0879388f * pr.g - 0.00155529f * pr.b,
         0.378476f * pr.r + 0.73364f * pr.g - 0.0184503f * pr.b,
        -0.0721527f * pr.r - 0.112961f * pr.g + 1.2264f * pr.b);

    gOutputTex[dtid.xy] = float4(saturate(lOut + rOut), max(pl.a, pr.a));
}
