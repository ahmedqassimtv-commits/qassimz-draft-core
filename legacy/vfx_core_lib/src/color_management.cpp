#include "vfx/color_management.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace vfx {

namespace {

inline float srgbToLin(float c) {
    c = std::max(0.0f, c);
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

inline float linToSrgb(float c) {
    c = std::max(0.0f, c);
    return (c <= 0.0031308f) ? (c * 12.92f) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

inline float rec709ToLin(float c) {
    c = std::max(0.0f, c);
    return (c < 0.081f) ? (c / 4.5f) : std::pow((c + 0.099f) / 1.099f, 1.0f / 0.45f);
}

inline float linToRec709(float c) {
    c = std::max(0.0f, c);
    return (c < 0.018f) ? (4.5f * c) : (1.099f * std::pow(c, 0.45f) - 0.099f);
}

// ST 2084 PQ (normalized where 1.0 = 10,000 nits)
inline float pqToLin(float c) {
    constexpr float m1 = 0.1593017578125f;
    constexpr float m2 = 78.84375f;
    constexpr float c1 = 0.8359375f;
    constexpr float c2 = 18.8515625f;
    constexpr float c3 = 18.6875f;
    float p = std::pow(std::max(0.0f, c), 1.0f / m2);
    return std::pow(std::max(0.0f, p - c1) / std::max(1e-6f, c2 - c3 * p), 1.0f / m1);
}

inline float linToPq(float c) {
    constexpr float m1 = 0.1593017578125f;
    constexpr float m2 = 78.84375f;
    constexpr float c1 = 0.8359375f;
    constexpr float c2 = 18.8515625f;
    constexpr float c3 = 18.6875f;
    float y = std::pow(std::max(0.0f, c), m1);
    return std::pow((c1 + c2 * y) / (1.0f + c3 * y), m2);
}

inline float hlgToLin(float c) {
    constexpr float a = 0.17883277f, b = 0.28466892f, k = 0.55991073f;
    c = std::max(0.0f, c);
    return (c <= 0.5f) ? (c * c / 3.0f) : ((std::exp((c - k) / a) + b) / 12.0f);
}

inline float linToHlg(float c) {
    constexpr float a = 0.17883277f, b = 0.28466892f, k = 0.55991073f;
    c = std::max(0.0f, c);
    return (c <= 1.0f / 12.0f) ? std::sqrt(3.0f * c) : (a * std::log(12.0f * c - b) + k);
}

inline PixelF mul3x3(const PixelF& p, const float m[9]) {
    return PixelF{
        m[0] * p.r + m[1] * p.g + m[2] * p.b,
        m[3] * p.r + m[4] * p.g + m[5] * p.b,
        m[6] * p.r + m[7] * p.g + m[8] * p.b,
        p.a};
}

// ACEScg <-> Linear Rec.709/sRGB primaries matrices
constexpr float kAcesCgToRec709[9] = {
     1.7050509f, -0.6217921f, -0.0832588f,
    -0.1302564f,  1.1408047f, -0.0105483f,
    -0.0240033f, -0.1289690f,  1.1529723f};

constexpr float kRec709ToAcesCg[9] = {
     0.6130974f,  0.3395231f,  0.0473795f,
     0.0701937f,  0.9163539f,  0.0134524f,
     0.0206156f,  0.1095698f,  0.8698146f};

} // namespace

PixelF ColorManagement::toLinear(const PixelF& p, ColorSpace srcSpace) {
    switch (srcSpace) {
        case ColorSpace::Linear:    return p;
        case ColorSpace::sRGB:      return PixelF{srgbToLin(p.r), srgbToLin(p.g), srgbToLin(p.b), p.a};
        case ColorSpace::Rec709:    return PixelF{rec709ToLin(p.r), rec709ToLin(p.g), rec709ToLin(p.b), p.a};
        case ColorSpace::PQ_ST2084: return PixelF{pqToLin(p.r), pqToLin(p.g), pqToLin(p.b), p.a};
        case ColorSpace::HLG:       return PixelF{hlgToLin(p.r), hlgToLin(p.g), hlgToLin(p.b), p.a};
        case ColorSpace::ACEScg:    return mul3x3(p, kAcesCgToRec709);
    }
    return p;
}

PixelF ColorManagement::fromLinear(const PixelF& p, ColorSpace dstSpace) {
    switch (dstSpace) {
        case ColorSpace::Linear:    return p;
        case ColorSpace::sRGB:      return PixelF{linToSrgb(p.r), linToSrgb(p.g), linToSrgb(p.b), p.a};
        case ColorSpace::Rec709:    return PixelF{linToRec709(p.r), linToRec709(p.g), linToRec709(p.b), p.a};
        case ColorSpace::PQ_ST2084: return PixelF{linToPq(p.r), linToPq(p.g), linToPq(p.b), p.a};
        case ColorSpace::HLG:       return PixelF{linToHlg(p.r), linToHlg(p.g), linToHlg(p.b), p.a};
        case ColorSpace::ACEScg:    return mul3x3(p, kRec709ToAcesCg);
    }
    return p;
}

ImageRGBAF ColorManagement::convertColorSpace(const ImageRGBAF& src, ColorSpace fromSpace, ColorSpace toSpace) {
    if (fromSpace == toSpace) return src;
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        PixelF lin = toLinear(src.data()[i], fromSpace);
        out.data()[i] = fromLinear(lin, toSpace);
    }
    return out;
}

bool CubeLut3D::loadFromString(const std::string& cubeText) {
    size_ = 0;
    table_.clear();
    domainMin_[0] = domainMin_[1] = domainMin_[2] = 0.0f;
    domainMax_[0] = domainMax_[1] = domainMax_[2] = 1.0f;

    std::istringstream iss(cubeText);
    std::string line;
    while (std::getline(iss, line)) {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos || line[first] == '#') continue;
        std::istringstream ls(line.substr(first));
        std::string tok;
        ls >> tok;
        if (tok == "TITLE") continue;
        if (tok == "LUT_3D_SIZE") {
            ls >> size_;
            if (size_ >= 2 && size_ <= 128) {
                table_.reserve(static_cast<size_t>(size_) * size_ * size_);
            }
        } else if (tok == "DOMAIN_MIN") {
            ls >> domainMin_[0] >> domainMin_[1] >> domainMin_[2];
        } else if (tok == "DOMAIN_MAX") {
            ls >> domainMax_[0] >> domainMax_[1] >> domainMax_[2];
        } else {
            try {
                float r = std::stof(tok);
                float g = 0.0f, b = 0.0f;
                if (ls >> g >> b) {
                    table_.emplace_back(r, g, b, 1.0f);
                }
            } catch (...) {
                continue;
            }
        }
    }
    return valid();
}

bool CubeLut3D::loadFromFile(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return loadFromString(oss.str());
}

PixelF CubeLut3D::sampleTrilinear(const PixelF& p) const {
    if (!valid()) return p;
    float nr = clamp01((p.r - domainMin_[0]) / std::max(1e-5f, domainMax_[0] - domainMin_[0]));
    float ng = clamp01((p.g - domainMin_[1]) / std::max(1e-5f, domainMax_[1] - domainMin_[1]));
    float nb = clamp01((p.b - domainMin_[2]) / std::max(1e-5f, domainMax_[2] - domainMin_[2]));

    float maxIdx = static_cast<float>(size_ - 1);
    float fr = nr * maxIdx, fg = ng * maxIdx, fb = nb * maxIdx;
    int r0 = static_cast<int>(std::floor(fr)), r1 = std::min(size_ - 1, r0 + 1);
    int g0 = static_cast<int>(std::floor(fg)), g1 = std::min(size_ - 1, g0 + 1);
    int b0 = static_cast<int>(std::floor(fb)), b1 = std::min(size_ - 1, b0 + 1);
    float tr = fr - r0, tg = fg - g0, tb = fb - b0;

    // Standard .cube layout: R changes fastest, then G, then B
    auto at3 = [&](int ri, int gi, int bi) -> const PixelF& {
        return table_[static_cast<size_t>((bi * size_ + gi) * size_ + ri)];
    };
    auto lerpP = [](const PixelF& a, const PixelF& b, float t) {
        return PixelF{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f};
    };

    PixelF c00 = lerpP(at3(r0, g0, b0), at3(r1, g0, b0), tr);
    PixelF c10 = lerpP(at3(r0, g1, b0), at3(r1, g1, b0), tr);
    PixelF c01 = lerpP(at3(r0, g0, b1), at3(r1, g0, b1), tr);
    PixelF c11 = lerpP(at3(r0, g1, b1), at3(r1, g1, b1), tr);
    PixelF c0  = lerpP(c00, c10, tg);
    PixelF c1  = lerpP(c01, c11, tg);
    PixelF res = lerpP(c0, c1, tb);
    res.a = p.a;
    return res;
}

ImageRGBAF CubeLut3D::apply(const ImageRGBAF& src, float intensity) const {
    if (!valid() || src.empty()) return src;
    float amt = clamp01(intensity);
    ImageRGBAF out(src.width(), src.height());
    for (size_t i = 0; i < src.data().size(); ++i) {
        const auto& s = src.data()[i];
        PixelF m = sampleTrilinear(s);
        out.data()[i] = PixelF{
            s.r + (m.r - s.r) * amt,
            s.g + (m.g - s.g) * amt,
            s.b + (m.b - s.b) * amt,
            s.a};
    }
    return out;
}

} // namespace vfx
