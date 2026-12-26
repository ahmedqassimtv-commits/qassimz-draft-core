// Draft Core engine (EffectDraft Suite) - colour management implementation.
#include "qd/color/ColorManagement.h"

#include <algorithm>
#include <cmath>

#include <lcms2.h>

#include "qd/core/JobSystem.h"

namespace qd::color {
namespace {

struct Chroma { double rx, ry, gx, gy, bx, by, wx, wy; };
constexpr double D65x = 0.3127, D65y = 0.3290;
constexpr double ACESx = 0.32168, ACESy = 0.33767;

Chroma chroma(Primaries p) {
    switch (p) {
    case Primaries::Rec709: return {0.64, 0.33, 0.30, 0.60, 0.15, 0.06, D65x, D65y};
    case Primaries::Rec2020: return {0.708, 0.292, 0.170, 0.797, 0.131, 0.046, D65x, D65y};
    case Primaries::DisplayP3: return {0.680, 0.320, 0.265, 0.690, 0.150, 0.060, D65x, D65y};
    case Primaries::AdobeRGB: return {0.64, 0.33, 0.21, 0.71, 0.15, 0.06, D65x, D65y};
    case Primaries::ACES_AP0: return {0.7347, 0.2653, 0.0, 1.0, 0.0001, -0.0770, ACESx, ACESy};
    case Primaries::ACES_AP1: return {0.713, 0.293, 0.165, 0.830, 0.128, 0.044, ACESx, ACESy};
    case Primaries::SGamut3: return {0.730, 0.280, 0.140, 0.855, 0.100, -0.050, D65x, D65y};
    case Primaries::SGamut3Cine: return {0.766, 0.275, 0.225, 0.800, 0.089, -0.087, D65x, D65y};
    case Primaries::ArriWG3: return {0.6840, 0.3130, 0.2210, 0.8480, 0.0861, -0.1020, D65x, D65y};
    case Primaries::VGamut: return {0.730, 0.280, 0.165, 0.840, 0.100, -0.030, D65x, D65y};
    case Primaries::CinemaGamut: return {0.740, 0.270, 0.170, 1.140, 0.080, -0.100, D65x, D65y};
    case Primaries::ArriWG4: return {0.7347, 0.2653, 0.1424, 0.8576, 0.0991, -0.0308, D65x, D65y};
    case Primaries::DGamut: return {0.710, 0.310, 0.210, 0.880, 0.090, -0.080, D65x, D65y};
    case Primaries::FGamutC: return {0.7347, 0.2653, 0.0263, 0.9737, 0.1173, -0.0224, D65x, D65y};
    case Primaries::Rec601Ntsc: return {0.630, 0.340, 0.310, 0.595, 0.155, 0.070, D65x, D65y};
    case Primaries::Rec601Pal: return {0.640, 0.330, 0.290, 0.600, 0.150, 0.060, D65x, D65y};
    }
    return chroma(Primaries::Rec709);
}

using M = std::array<double, 9>;
M mul(const M& a, const M& b) {
    M r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) r[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j];
    return r;
}
M inv(const M& m) {
    const double a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], h = m[7], i = m[8];
    const double A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    const double det = a * A + b * B + c * C;
    return {A / det, -(b * i - c * h) / det, (b * f - c * e) / det,
            B / det, (a * i - c * g) / det, -(a * f - c * d) / det,
            C / det, -(a * h - b * g) / det, (a * e - b * d) / det};
}
std::array<double, 3> xyz(double x, double y) { return {x / y, 1.0, (1 - x - y) / y}; }

M rgbToXyz(const Chroma& c) {
    auto r = xyz(c.rx, c.ry), g = xyz(c.gx, c.gy), b = xyz(c.bx, c.by), w = xyz(c.wx, c.wy);
    M P{r[0], g[0], b[0], r[1], g[1], b[1], r[2], g[2], b[2]};
    M Pi = inv(P);
    double S[3];
    for (int i = 0; i < 3; ++i) S[i] = Pi[i * 3] * w[0] + Pi[i * 3 + 1] * w[1] + Pi[i * 3 + 2] * w[2];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) P[i * 3 + j] *= S[j];
    return P;
}
M bradford(double sx, double sy, double dx, double dy) {
    const M B{0.8951, 0.2664, -0.1614, -0.7502, 1.7135, 0.0367, 0.0389, -0.0685, 1.0296};
    auto s = xyz(sx, sy), d = xyz(dx, dy);
    double cs[3], cd[3];
    for (int i = 0; i < 3; ++i) {
        cs[i] = B[i * 3] * s[0] + B[i * 3 + 1] * s[1] + B[i * 3 + 2] * s[2];
        cd[i] = B[i * 3] * d[0] + B[i * 3 + 1] * d[1] + B[i * 3 + 2] * d[2];
    }
    M D{cd[0] / cs[0], 0, 0, 0, cd[1] / cs[1], 0, 0, 0, cd[2] / cs[2]};
    return mul(inv(B), mul(D, B));
}

// PQ (SMPTE ST 2084). Linear 1.0 = 203 cd/m2 (BT.2408 HDR reference white).
constexpr double kPqWhite = 203.0;
constexpr double m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
// HLG (BT.2100). Linear 1.0 = 75% signal reference white.
constexpr double ha = 0.17883277, hb = 0.28466892, hc = 0.55991073;
const double kHlgWhite = (std::exp((0.75 - hc) / ha) + hb) / 12.0;

float tonemap(ToneMap t, float x) {
    if (x <= 0) return x;
    switch (t) {
    case ToneMap::None: return x;
    case ToneMap::Reinhard: return x / (1.0f + x);
    case ToneMap::Filmic: {  // ACES-like fitted curve, normalised so mid grey stays put-ish
        float v = x * 0.6f;
        return std::clamp((v * (2.51f * v + 0.03f)) / (v * (2.43f * v + 0.59f) + 0.14f), 0.0f, 1.0f);
    }
    case ToneMap::HuePreserving:
    case ToneMap::MaxRgb: return tonemap(ToneMap::Filmic, x);  // the curve they share (toneMapRgb puts it to three channels)
    }
    return x;
}

template <typename F>
void rows(int h, F&& f) {
    JobSystem::instance().parallelFor(0, static_cast<size_t>(h), 4, [&](size_t a, size_t b) {
        for (size_t y = a; y < b; ++y) f(static_cast<int>(y));
    });
}

template <typename F>
void forEachPixel(Image& img, F&& f) {
    rows(img.height(), [&](int y) {
        float* p = img.row(y);
        for (int x = 0; x < img.width(); ++x, p += 4) {
            const float a = p[3];
            if (a <= 0) continue;
            float c[3] = {p[0] / a, p[1] / a, p[2] / a};
            f(c);
            p[0] = c[0] * a; p[1] = c[1] * a; p[2] = c[2] * a;
        }
    });
}

} // namespace

const char* toneMapName(ToneMap t) {
    switch (t) {
    case ToneMap::None: return "none";
    case ToneMap::Reinhard: return "reinhard";
    case ToneMap::Filmic: return "channel";
    case ToneMap::HuePreserving: return "hue";
    case ToneMap::MaxRgb: return "max";
    }
    return "channel";
}
ToneMap toneMapNamed(const std::string& name, ToneMap otherwise) {
    for (const ToneMap t : {ToneMap::None, ToneMap::Reinhard, ToneMap::Filmic, ToneMap::HuePreserving, ToneMap::MaxRgb})
        if (name == toneMapName(t)) return t;
    return otherwise;
}

void toneMapRgb(ToneMap t, float c[3]) {
    if (t == ToneMap::None) return;
    if (t == ToneMap::MaxRgb) {
        const float top = std::max({c[0], c[1], c[2]});
        if (top <= 0) return;
        const float k = tonemap(t, top) / top;
        c[0] *= k, c[1] *= k, c[2] *= k;
        return;
    }
    if (t == ToneMap::HuePreserving) {
        const float top = std::max({c[0], c[1], c[2]}), low = std::min({c[0], c[1], c[2]});
        const float to = tonemap(t, top), from = tonemap(t, low), k = top > low ? (to - from) / (top - low) : 0.0f;
        for (int i = 0; i < 3; ++i) c[i] = from + (c[i] - low) * k;
        return;
    }
    for (int i = 0; i < 3; ++i) c[i] = tonemap(t, c[i]);
}

const std::vector<ColorSpace>& colorSpaces() {
    static const std::vector<ColorSpace> list = {
        {"srgb", "sRGB", Primaries::Rec709, Transfer::SRGB},
        {"rec709", "Rec.709 (BT.1886 2.4)", Primaries::Rec709, Transfer::BT1886},
        {"rec709-linear", "Linear Rec.709", Primaries::Rec709, Transfer::Linear},
        {"rec2020", "Rec.2020 SDR", Primaries::Rec2020, Transfer::BT1886},
        {"rec2100-pq", "Rec.2100 PQ (HDR10)", Primaries::Rec2020, Transfer::PQ},
        {"rec2100-hlg", "Rec.2100 HLG", Primaries::Rec2020, Transfer::HLG},
        {"p3-d65", "Display P3", Primaries::DisplayP3, Transfer::SRGB},
        {"p3-d65-pq", "P3-D65 PQ", Primaries::DisplayP3, Transfer::PQ},
        {"adobe-rgb", "Adobe RGB (1998)", Primaries::AdobeRGB, Transfer::Gamma22},
        {"acescg", "ACEScg", Primaries::ACES_AP1, Transfer::Linear},
        {"acescct", "ACEScct", Primaries::ACES_AP1, Transfer::ACEScct},
        {"aces2065-1", "ACES2065-1", Primaries::ACES_AP0, Transfer::Linear},
        {"slog3-sgamut3", "Sony S-Log3 / S-Gamut3", Primaries::SGamut3, Transfer::SLog3},
        {"slog3-sgamut3cine", "Sony S-Log3 / S-Gamut3.Cine", Primaries::SGamut3Cine, Transfer::SLog3},
        {"logc3-awg3", "ARRI LogC3 / Wide Gamut 3", Primaries::ArriWG3, Transfer::LogC3},
        {"vlog-vgamut", "Panasonic V-Log / V-Gamut", Primaries::VGamut, Transfer::VLog},
        // New ones go behind: the Color Space Transform effect keeps its choice by place.
        {"slog2-sgamut", "Sony S-Log2 / S-Gamut", Primaries::SGamut3, Transfer::SLog2},
        {"clog2-cgamut", "Canon Log 2 / Cinema Gamut", Primaries::CinemaGamut, Transfer::CLog2},
        {"clog3-cgamut", "Canon Log 3 / Cinema Gamut", Primaries::CinemaGamut, Transfer::CLog3},
        {"logc4-awg4", "ARRI LogC4 / Wide Gamut 4", Primaries::ArriWG4, Transfer::LogC4},
        {"dlog-dgamut", "DJI D-Log / D-Gamut", Primaries::DGamut, Transfer::DLog},
        {"flog-fgamut", "Fujifilm F-Log / F-Gamut", Primaries::Rec2020, Transfer::FLog},
        {"flog2-fgamut", "Fujifilm F-Log2 / F-Gamut", Primaries::Rec2020, Transfer::FLog2},
        {"flog2-fgamutc", "Fujifilm F-Log2 / F-Gamut C", Primaries::FGamutC, Transfer::FLog2},
        {"nlog-ngamut", "Nikon N-Log / N-Gamut", Primaries::Rec2020, Transfer::NLog},
        {"applelog", "Apple Log", Primaries::Rec2020, Transfer::AppleLog},
    };
    return list;
}

const ColorSpace* findColorSpace(const std::string& id) {
    for (const auto& c : colorSpaces())
        if (c.id == id) return &c;
    return nullptr;
}

Mat3x3 primariesMatrix(Primaries src, Primaries dst) {
    const Chroma s = chroma(src), d = chroma(dst);
    M m = mul(inv(rgbToXyz(d)), mul(bradford(s.wx, s.wy, d.wx, d.wy), rgbToXyz(s)));
    Mat3x3 r;
    for (int i = 0; i < 9; ++i) r[i] = static_cast<float>(m[i]);
    return r;
}

float decode(Transfer t, float v) {
    switch (t) {
    case Transfer::Linear: return v;
    case Transfer::SRGB: return srgbToLinear(v);
    case Transfer::Gamma22: return v <= 0 ? v : std::pow(v, 2.2f);
    case Transfer::BT1886: return v <= 0 ? v : std::pow(v, 2.4f);
    case Transfer::PQ: {
        double p = std::pow(std::max(0.0, double(v)), 1.0 / m2);
        double l = std::pow(std::max(0.0, p - c1) / (c2 - c3 * p), 1.0 / m1);
        return float(l * 10000.0 / kPqWhite);
    }
    case Transfer::HLG: {
        double e = v <= 0.5f ? double(v) * v / 3.0 : (std::exp((v - hc) / ha) + hb) / 12.0;
        return float(e / kHlgWhite);
    }
    case Transfer::SLog3:
        return v >= 171.2102946929f / 1023.0f ? float(std::pow(10.0, (v * 1023.0 - 420.0) / 261.5) * 0.19 - 0.01)
                                                : float((v * 1023.0 - 95.0) * 0.01125 / (171.2102946929 - 95.0));
    case Transfer::LogC3: {
        const double a = 5.555556, b = 0.052272, c = 0.247190, d = 0.385537, e = 5.367655, f = 0.092809, cut = 0.010591;
        return v > e * cut + f ? float((std::pow(10.0, (v - d) / c) - b) / a) : float((v - f) / e);
    }
    case Transfer::VLog:
        return v < 0.181f ? (v - 0.125f) / 5.6f : float(std::pow(10.0, (v - 0.598206) / 0.241514) - 0.00873);
    case Transfer::ACEScct:
        return v <= 0.155251141552511f ? float((v - 0.0729055341958355) / 10.5402377416545)
                                        : float(std::pow(2.0, v * 17.52 - 9.72));
    case Transfer::SLog2: {  // the paper's curve is over the picture (64..940) and over 90% white
        const double y = (v * 1023.0 - 64.0) / 876.0;
        return float((y >= 0.030001222851889303 ? std::pow(10.0, (y - 0.646596) / 0.432699) - 0.037584 : (y - 0.030001222851889303) / 5.0) * 219.0 / 155.0 * 0.9);
    }
    case Transfer::CLog2: {
        const double d = v - 0.092864125, x = (std::pow(10.0, std::abs(d) / 0.24136077) - 1.0) / 87.09937546 * 0.9;
        return float(d < 0 ? -x : x);
    }
    case Transfer::CLog3:
        return float(0.9 * (v < 0.097465473f ? -(std::pow(10.0, (0.12783901 - v) / 0.36726845) - 1.0) / 14.98325
                            : v <= 0.15277891f ? (v - 0.12512219) / 1.9754798
                                               : (std::pow(10.0, (v - 0.12240537) / 0.36726845) - 1.0) / 14.98325));
    case Transfer::LogC4: {
        const double a = 2231.8263090676883, b = 0.9071358748778103, c = 0.09286412512218964, s = 0.1135972086105891, t = -0.01805699611991131;
        return v >= 0 ? float((std::exp2(14.0 * (v - c) / b + 6.0) - 64.0) / a) : float(v * s + t);
    }
    case Transfer::DLog:
        return v <= 0.14f ? float((v - 0.0929) / 6.025) : float((std::pow(10.0, 3.89616 * v - 2.27752) - 0.0108) / 0.9892);
    case Transfer::FLog:
        return v < 0.100537775223865f ? float((v - 0.092864) / 8.735631) : float((std::pow(10.0, (v - 0.790453) / 0.344676) - 0.009468) / 0.555556);
    case Transfer::FLog2:
        return v < 0.100686685370811f ? float((v - 0.092864) / 8.799461) : float((std::pow(10.0, (v - 0.384316) / 0.245281) - 0.064829) / 5.555556);
    case Transfer::NLog: {
        const double c = v * 1023.0;
        return v < 452.0f / 1023.0f ? float(std::pow(c / 650.0, 3.0) - 0.0075) : float(std::exp((c - 619.0) / 150.0));
    }
    case Transfer::AppleLog: {
        const double r0 = -0.05641088, rt = 0.01, sigma = 47.28711236, beta = 0.00964052, gamma = 0.08550479, delta = 0.69336945;
        const double pt = sigma * (rt - r0) * (rt - r0);
        return v >= pt ? float(std::exp2((v - delta) / gamma) - beta) : v >= 0 ? float(std::sqrt(v / sigma) + r0) : float(r0);
    }
    }
    return v;
}

float encode(Transfer t, float x) {
    switch (t) {
    case Transfer::Linear: return x;
    case Transfer::SRGB: return linearToSrgb(x);
    case Transfer::Gamma22: return x <= 0 ? x : std::pow(x, 1.0f / 2.2f);
    case Transfer::BT1886: return x <= 0 ? x : std::pow(x, 1.0f / 2.4f);
    case Transfer::PQ: {
        double y = std::max(0.0, double(x) * kPqWhite / 10000.0);
        double p = std::pow(y, m1);
        return float(std::pow((c1 + c2 * p) / (1 + c3 * p), m2));
    }
    case Transfer::HLG: {
        double e = std::max(0.0, double(x) * kHlgWhite);
        return e <= 1.0 / 12.0 ? float(std::sqrt(3 * e)) : float(ha * std::log(12 * e - hb) + hc);
    }
    case Transfer::SLog3:
        return x >= 0.01125f ? float((420.0 + std::log10((x + 0.01) / 0.19) * 261.5) / 1023.0)
                             : float((x * (171.2102946929 - 95.0) / 0.01125 + 95.0) / 1023.0);
    case Transfer::LogC3: {
        const double a = 5.555556, b = 0.052272, c = 0.247190, d = 0.385537, e = 5.367655, f = 0.092809, cut = 0.010591;
        return x > cut ? float(c * std::log10(a * x + b) + d) : float(e * x + f);
    }
    case Transfer::VLog:
        return x < 0.01f ? 5.6f * x + 0.125f : float(0.241514 * std::log10(x + 0.00873) + 0.598206);
    case Transfer::ACEScct:
        return x <= 0.0078125f ? float(10.5402377416545 * x + 0.0729055341958355)
                               : float((std::log2(std::max(x, 1e-10f)) + 9.72) / 17.52);
    case Transfer::SLog2: {
        const double l = x / 0.9 * 155.0 / 219.0;
        const double y = l >= 0 ? 0.432699 * std::log10(l + 0.037584) + 0.646596 : l * 5.0 + 0.030001222851889303;
        return float((y * 876.0 + 64.0) / 1023.0);
    }
    case Transfer::CLog2: {
        const double y = 0.24136077 * std::log10(std::abs(x) / 0.9 * 87.09937546 + 1.0);
        return float(0.092864125 + (x < 0 ? -y : y));
    }
    case Transfer::CLog3: {
        const double l = x / 0.9;
        return l < -0.014 ? float(0.12783901 - 0.36726845 * std::log10(1.0 - 14.98325 * l))
               : l <= 0.014 ? float(1.9754798 * l + 0.12512219)
                            : float(0.36726845 * std::log10(14.98325 * l + 1.0) + 0.12240537);
    }
    case Transfer::LogC4: {
        const double a = 2231.8263090676883, b = 0.9071358748778103, c = 0.09286412512218964, s = 0.1135972086105891, t = -0.01805699611991131;
        return x >= t ? float((std::log2(a * x + 64.0) - 6.0) / 14.0 * b + c) : float((x - t) / s);
    }
    case Transfer::DLog: return x <= 0.0078f ? float(6.025 * x + 0.0929) : float(std::log10(x * 0.9892 + 0.0108) * 0.256663 + 0.584555);
    case Transfer::FLog: return x < 0.00089f ? float(8.735631 * x + 0.092864) : float(0.344676 * std::log10(0.555556 * x + 0.009468) + 0.790453);
    case Transfer::FLog2: return x < 0.000889f ? float(8.799461 * x + 0.092864) : float(0.245281 * std::log10(5.555556 * x + 0.064829) + 0.384316);
    case Transfer::NLog: return float((x < 0.328f ? 650.0 * std::cbrt(x + 0.0075) : 150.0 * std::log(x) + 619.0) / 1023.0);
    case Transfer::AppleLog: {
        const double r0 = -0.05641088;
        return x >= 0.01f ? float(0.08550479 * std::log2(x + 0.00964052) + 0.69336945) : x >= r0 ? float(47.28711236 * (x - r0) * (x - r0)) : 0.0f;
    }
    }
    return x;
}

void transform(Image& img, const ColorSpace& in, const ColorSpace& out, ToneMap tm, float exposure) {
    const Mat3x3 m = primariesMatrix(in.primaries, out.primaries);
    const float gain = std::exp2(exposure);
    forEachPixel(img, [&](float* c) {
        float l[3];
        for (int i = 0; i < 3; ++i) l[i] = decode(in.transfer, linearToSrgb(c[i]));  // working value -> code value -> scene light
        float v[3];
        for (int i = 0; i < 3; ++i) v[i] = (m[i * 3] * l[0] + m[i * 3 + 1] * l[1] + m[i * 3 + 2] * l[2]) * gain;
        toneMapRgb(tm, v);
        for (int i = 0; i < 3; ++i) c[i] = srgbToLinear(encode(out.transfer, v[i]));
    });
}

Result<void> applyIccProfile(Image& img, const uint8_t* profile, size_t size) {
    cmsHPROFILE src = cmsOpenProfileFromMem(profile, static_cast<cmsUInt32Number>(size));
    if (!src) return makeError("invalid ICC profile");
    if (cmsGetColorSpace(src) != cmsSigRgbData) {
        cmsCloseProfile(src);
        return makeError("ICC profile is not RGB");
    }
    cmsHPROFILE dst = cmsCreate_sRGBProfile();
    cmsHTRANSFORM xf = cmsCreateTransform(src, TYPE_RGB_FLT, dst, TYPE_RGB_FLT, INTENT_PERCEPTUAL, cmsFLAGS_NOCACHE);
    cmsCloseProfile(src);
    cmsCloseProfile(dst);
    if (!xf) return makeError("could not build ICC transform");
    rows(img.height(), [&](int y) {
        float* p = img.row(y);
        std::vector<float> buf(static_cast<size_t>(img.width()) * 3);
        for (int x = 0; x < img.width(); ++x) {
            const float a = p[x * 4 + 3];
            for (int i = 0; i < 3; ++i) buf[x * 3 + i] = a > 0 ? linearToSrgb(p[x * 4 + i] / a) : 0.0f;
        }
        cmsDoTransform(xf, buf.data(), buf.data(), static_cast<cmsUInt32Number>(img.width()));
        for (int x = 0; x < img.width(); ++x) {
            const float a = p[x * 4 + 3];
            for (int i = 0; i < 3; ++i) p[x * 4 + i] = srgbToLinear(buf[x * 3 + i]) * a;
        }
    });
    cmsDeleteTransform(xf);
    return {};
}

void decodeVideoColor(Image& img, const std::string& primaries, const std::string& transfer) {
    MediaDecoder(mediaSpaceOfTags(primaries, transfer, false), ToneMap::Filmic).apply(img);
}

} // namespace qd::color
