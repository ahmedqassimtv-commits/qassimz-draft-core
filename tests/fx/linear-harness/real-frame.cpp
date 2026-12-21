// Local proof harness (not part of the repository): runs the ported effect over a decoded frame from a clip and
// writes the overlay, so the pipeline is exercised on real footage rather than on a frame the test drew itself.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "qd/fx/Effect.h"
#include "qd/fx/LinearOverlay.h"
#include "linear/Detection.h"
#include "linear/Regions.h"
#include "qd/image/Image.h"

namespace {

struct Ppm {
    int width = 0, height = 0;
    std::vector<unsigned char> rgb;
};

Ppm readPpm(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Ppm out;
    std::string magic;
    int maxValue = 255;
    file >> magic >> out.width >> out.height >> maxValue;
    file.get();
    out.rgb.resize(static_cast<size_t>(out.width) * out.height * 3U);
    file.read(reinterpret_cast<char*>(out.rgb.data()), static_cast<std::streamsize>(out.rgb.size()));
    return out;
}

void writePpm(const qd::Image& image, const std::string& path) {
    std::vector<unsigned char> bytes(static_cast<size_t>(image.width()) * image.height() * 3U);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const qd::Color pixel = image.pixel(x, y);
            const float alpha = pixel.a > 0.0F ? pixel.a : 1.0F;
            const float channels[3] = {pixel.r / alpha, pixel.g / alpha, pixel.b / alpha};
            const size_t at = (static_cast<size_t>(y) * image.width() + x) * 3U;
            for (int c = 0; c < 3; ++c) {
                bytes[at + c] = static_cast<unsigned char>(
                    std::lround(std::clamp(qd::linearToSrgb(std::clamp(channels[c], 0.0F, 1.0F)), 0.0F, 1.0F) * 255.0F));
            }
        }
    }
    std::ofstream file(path, std::ios::binary);
    file << "P6\n" << image.width() << " " << image.height() << "\n255\n";
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

bool isInk(const qd::Image& image, int x, int y) {
    const qd::Color pixel = image.pixel(x, y);
    const float alpha = pixel.a > 0.0F ? pixel.a : 1.0F;
    const float r = qd::linearToSrgb(std::clamp(pixel.r / alpha, 0.0F, 1.0F));
    const float g = qd::linearToSrgb(std::clamp(pixel.g / alpha, 0.0F, 1.0F));
    const float b = qd::linearToSrgb(std::clamp(pixel.b / alpha, 0.0F, 1.0F));
    return g > 0.55F && b > 0.45F && r < 0.40F;
}

// Pixels the effect actually changed, which is the only honest count on footage that is not a dark test frame:
// "ink" that matches a colour already in the picture would count the picture, not the overlay.
int countInk(const qd::Image& image) { return 0; }

int countChanged(const qd::Image& before, const qd::Image& after) {
    int changed = 0;
    for (int y = 0; y < after.height(); ++y) {
        for (int x = 0; x < after.width(); ++x) {
            const qd::Color a = before.pixel(x, y);
            const qd::Color b = after.pixel(x, y);
            if (std::fabs(a.r - b.r) > 0.004F || std::fabs(a.g - b.g) > 0.004F || std::fabs(a.b - b.b) > 0.004F) {
                ++changed;
            }
        }
    }
    return changed;
}

int run(qd::Image source, const qd::Image* previous, const double params[6], qd::Image& out) {
    const auto effect = qd::fx::createLinearOverlay();
    const qd::fx::PixelRect frame{0, 0, source.width(), source.height()};
    const auto answer = effect->preRender({frame, frame, 32, 0.0});
    if (!answer) { std::printf("preRender failed\n"); return -1; }
    out = source;
    qd::fx::SourceFrame read(qd::fx::FrameLease(&source, frame, false, nullptr, nullptr));
    qd::fx::SourceFrame before;
    if (previous != nullptr) {
        before = qd::fx::SourceFrame(qd::fx::FrameLease(const_cast<qd::Image*>(previous), frame, false, nullptr, nullptr));
    }
    qd::fx::TargetFrame write(qd::fx::FrameLease(&out, frame, true, nullptr, nullptr));
    const auto rendered = effect->render({std::move(read), std::move(before), std::move(write), 0.0, params, 6});
    if (!rendered) { std::printf("render failed: %s\n", rendered.error().message.c_str()); return -1; }
    return countChanged(source, out);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) { std::printf("usage: real-frame <current.ppm> <previous.ppm|-> <out.ppm>\n"); return 2; }
    const Ppm frame = readPpm(argv[1]);
    std::vector<unsigned char> rgba(static_cast<size_t>(frame.width) * frame.height * 4U, 255);
    for (size_t i = 0, n = static_cast<size_t>(frame.width) * frame.height; i < n; ++i) {
        rgba[i * 4 + 0] = frame.rgb[i * 3 + 0];
        rgba[i * 4 + 1] = frame.rgb[i * 3 + 1];
        rgba[i * 4 + 2] = frame.rgb[i * 3 + 2];
        rgba[i * 4 + 3] = 255;
    }
    // The engine's own 8-bit decode path, the one a decoded frame arrives through.
    const qd::Image source = qd::Image::fromRGBA8(rgba.data(), frame.width, frame.height, frame.width * 4);

    qd::Image previous;
    qd::Image* previousPtr = nullptr;
    if (std::string(argv[2]) != "-") {
        const Ppm back = readPpm(argv[2]);
        std::vector<unsigned char> rgbaPrev(static_cast<size_t>(back.width) * back.height * 4U, 255);
        for (size_t i = 0, n = static_cast<size_t>(back.width) * back.height; i < n; ++i) {
            rgbaPrev[i * 4 + 0] = back.rgb[i * 3 + 0];
            rgbaPrev[i * 4 + 1] = back.rgb[i * 3 + 1];
            rgbaPrev[i * 4 + 2] = back.rgb[i * 3 + 2];
        }
        previous = qd::Image::fromRGBA8(rgbaPrev.data(), back.width, back.height, back.width * 4);
        previousPtr = &previous;
    }
    std::printf("reference frame: %s\n", previousPtr ? "given (motion)" : "none (colour)");

    if (previousPtr != nullptr) {
        // Debug: what the motion mask actually holds, before any threshold or region filter.
        auto toLinearImage = [](const qd::Image& image) {
            linear::Image out(image.width(), image.height(), {0, 0, 0, 0});
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x) {
                    const qd::Color p = image.pixel(x, y);
                    out.at(x, y) = {qd::linearToSrgb(std::clamp(p.r, 0.0F, 1.0F)), qd::linearToSrgb(std::clamp(p.g, 0.0F, 1.0F)),
                                    qd::linearToSrgb(std::clamp(p.b, 0.0F, 1.0F)), 1.0F};
                }
            return out;
        };
        const linear::Image now = toLinearImage(source);
        const linear::Image before = toLinearImage(*previousPtr);
        linear::MotionDetectionSettings settings;
        const linear::MotionResult moved = linear::detectMotion(now, before, settings);
        float peak = 0.0F;
        double total = 0.0;
        int over = 0, overHalf = 0;
        for (float value : moved.confidence.values()) {
            peak = std::max(peak, value);
            total += value;
            if (value > 0.08F) ++over;
            if (value > 0.5F) ++overHalf;
        }
        std::printf("motion mask: peak=%.3f mean=%.4f pixels>0.08=%d pixels>0.5=%d sceneCut=%d translation=(%.1f,%.1f)\n",
                    peak, total / static_cast<double>(std::max<size_t>(1, moved.confidence.values().size())), over, overHalf,
                    moved.sceneCut ? 1 : 0, moved.estimatedTranslation.x, moved.estimatedTranslation.y);
        linear::RegionFilter filter;
        filter.minimumArea = 240;
        filter.threshold = 0.5F;
        const auto regions = linear::connectedComponents(moved.confidence, &now, filter);
        std::printf("regions at threshold 0.5, minArea 240: %zu\n", regions.size());
    }

    struct Candidate { const char* name; double target[3]; };
    const Candidate candidates[] = {
        {"effect default (0.95,0.22,0.18)", {0.95, 0.22, 0.18}},
        {"pure red (1,0,0)", {1.0, 0.0, 0.0}},
        {"yellow (0.9,0.9,0.1)", {0.9, 0.9, 0.1}},
        {"green (0.1,0.75,0.2)", {0.1, 0.75, 0.2}},
        {"magenta (0.8,0.1,0.8)", {0.8, 0.1, 0.8}},
    };
    double best[6] = {0, 0, 0, 0.18, 240.0, 2.0};
    int bestInk = -1;
    qd::Image bestImage;
    for (const Candidate& candidate : candidates) {
        double params[6] = {candidate.target[0], candidate.target[1], candidate.target[2], 0.18, 240.0, 2.0};
        qd::Image out;
        const int ink = run(source, previousPtr, params, out);
        std::printf("%-32s changed=%d\n", candidate.name, ink);
        if (ink > bestInk) {
            bestInk = ink;
            bestImage = out;
            std::copy(params, params + 6, best);
        }
    }
    std::printf("best: target=(%.2f,%.2f,%.2f) changed=%d\n", best[0], best[1], best[2], bestInk);
    if (bestInk > 0) writePpm(bestImage, argv[3]);
    return 0;
}
