// Draft Core engine (EffectDraft Suite) - scene edit detection. See SceneCuts.h.
#include "qd/media/SceneCuts.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "qd/media/Media.h"

namespace qd {
namespace {

// What a frame looks like, small: a grid of its brightness and two colour differences, and how its values are spread.
constexpr int kW = 32, kH = 18, kBins = 32;
struct Look {
    std::array<float, std::size_t(kW* kH) * 3> grid{};
    std::array<float, std::size_t(kBins) * 3> spread{};
};

Look lookAt(const Image& img) {
    Look out;
    std::array<int, std::size_t(kW* kH)> n{};
    const int w = img.width(), h = img.height();
    // A few thousand points tell as much as millions.
    const int stepX = std::max(1, w / 160), stepY = std::max(1, h / 90);
    int all = 0;
    for (int y = stepY / 2; y < h; y += stepY) {
        const float* row = img.row(y);
        for (int x = stepX / 2; x < w; x += stepX) {
            const float* p = row + std::size_t(x) * 4;
            const float r = std::clamp(p[0], 0.f, 1.f), g = std::clamp(p[1], 0.f, 1.f), b = std::clamp(p[2], 0.f, 1.f);
            const float v[3] = {0.2126f * r + 0.7152f * g + 0.0722f * b, 0.5f + (r - g) * 0.5f, 0.5f + (b - (r + g) * 0.5f) * 0.5f};
            const std::size_t cell = std::size_t(std::min(kH - 1, y * kH / h) * kW + std::min(kW - 1, x * kW / w));
            ++n[cell];
            ++all;
            for (std::size_t c = 0; c < 3; ++c) {
                out.grid[cell * 3 + c] += v[c];
                out.spread[c * std::size_t(kBins) + std::size_t(std::clamp(int(v[c] * kBins), 0, kBins - 1))] += 1;
            }
        }
    }
    for (std::size_t i = 0; i < n.size(); ++i)
        for (std::size_t c = 0; c < 3; ++c) out.grid[i * 3 + c] /= float(std::max(1, n[i]));
    for (float& v : out.spread) v /= float(std::max(1, all));
    return out;
}

double changeBetween(const Look& a, const Look& b) {
    double place = 0, spread = 0;
    for (std::size_t i = 0; i < a.grid.size(); ++i) place += std::fabs(double(a.grid[i]) - b.grid[i]) * (i % 3 == 0 ? 1.0 : 0.5);
    // How far the values moved, not how many changed their step: a flat picture that grows a little lighter moved a little.
    for (std::size_t c = 0; c < 3; ++c) {
        double below = 0;
        for (std::size_t i = 0; i < std::size_t(kBins); ++i) {
            below += double(a.spread[c * std::size_t(kBins) + i]) - b.spread[c * std::size_t(kBins) + i];
            spread += std::fabs(below);
        }
    }
    place /= double(kW * kH);
    spread /= double(kBins) * 3.0;
    return std::clamp(place * 1.5 + spread * 0.5, 0.0, 1.0);
}

}  // namespace

std::vector<std::size_t> cutsIn(const std::vector<double>& changes, double sensitivity) {
    const double s = std::clamp(sensitivity, 0.0, 1.0);
    const double least = 0.18 - 0.12 * s;   // smaller changes than this are never cuts
    const double above = 5.0 - 3.0 * s;     // how many times the changes around it a cut is
    constexpr std::size_t kAround = 6;
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        if (changes[i] < least) continue;
        double sum = 0;
        std::size_t n = 0;
        bool most = true;
        const std::size_t a = i > kAround ? i - kAround : 0, b = std::min(changes.size(), i + kAround + 1);
        for (std::size_t k = a; k < b; ++k) {
            if (k == i) continue;
            sum += changes[k];
            ++n;
            // A flash is two great changes in a row, there and back; the first of equals is the cut.
            if ((k + 2 >= i && k <= i + 2) && (changes[k] > changes[i] || (changes[k] == changes[i] && k < i))) most = false;
        }
        if (most && changes[i] >= above * (n ? sum / double(n) : 0.0) ) out.push_back(i + 1);
    }
    return out;
}

Result<std::vector<Time>> findSceneCuts(const std::string& path, Time from, Time to, double sensitivity, const std::function<void(double)>& onProgress,
                                        const std::atomic<bool>* cancel) {
    auto opened = openMediaReader(path);
    if (!opened) return opened.error();
    return findSceneCuts(*opened.value(), from, to, sensitivity, onProgress, cancel);
}

Result<std::vector<Time>> findSceneCuts(MediaReader& reader, Time from, Time to, double sensitivity, const std::function<void(double)>& onProgress,
                                        const std::atomic<bool>* cancel) {
    const MediaInfo& info = reader.info();
    if (!info.hasVideo || info.isStill) return makeError("there is no moving picture in this file");
    if (from < Time{}) from = Time{};
    if (to > info.duration) to = info.duration;
    if (to <= from) return makeError("there is nothing to look through");
    const FrameRate rate = info.frameRate;
    const int64_t first = rate.frameAt(from), last = std::max(first + 1, rate.frameAt(to));
    const float k = std::min(1.0f, 180.0f / float(std::max(1, info.height)));
    const int w = std::max(2, int(float(info.width) * k)), h = std::max(2, int(float(info.height) * k));
    std::vector<double> changes;
    changes.reserve(std::size_t(last - first));
    Look before;
    for (int64_t f = first; f < last; ++f) {
        if (cancel && *cancel) return makeError("cancelled");
        auto frame = reader.videoFrameAt(rate.timeOfFrame(f), w, h);
        if (!frame) return frame.error();
        if (!frame.value()) break;
        const Look now = lookAt(*frame.value());
        if (f > first) changes.push_back(changeBetween(before, now));
        before = now;
        if (onProgress && (f - first) % 8 == 0) onProgress(double(f - first) / double(last - first));
    }
    std::vector<Time> out;
    for (const std::size_t at : cutsIn(changes, sensitivity)) out.push_back(rate.timeOfFrame(first + int64_t(at)));
    if (onProgress) onProgress(1);
    return out;
}

}  // namespace qd
