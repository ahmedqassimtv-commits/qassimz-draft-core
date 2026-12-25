// The looks that come with the engine, made from the same grading math the panels use, so none of them is a file of
// somebody else's.
#include <algorithm>
#include <array>
#include <cstdlib>

#include "qd/color/Grade.h"
#include "qd/core/JobSystem.h"
#include "qd/effects/PixelOps.h"
#include "qd/image/Image.h"

namespace qd::fx {
namespace {
struct Made {
    const char *id, *name;
    grade::Basic basic;
    grade::Creative creative;
};
// Tints: up is red, then yellow, green, cyan, blue and magenta round to the left.
const std::array<Made, 16> kLooks{{
    {"look:clean", "Clean Contrast", {.contrast = 18, .blacks = -8, .saturation = 104}, {}},
    {"look:golden-hour", "Golden Hour", {.temperature = 24, .exposure = 0.08f, .contrast = 8, .shadows = 10}, {.vibrance = 14, .highlight = {-0.25f, 0.30f}}},
    {"look:blue-hour", "Blue Hour", {.temperature = -26, .exposure = -0.25f, .contrast = 12}, {.saturation = 88, .shadow = {0.35f, -0.25f}}},
    {"look:teal-amber", "Teal and Amber", {.contrast = 14}, {.vibrance = 10, .shadow = {0.10f, -0.45f}, .highlight = {-0.30f, 0.35f}}},
    {"look:soft-print", "Soft Print", {.contrast = -12, .highlights = -20}, {.faded = 55, .saturation = 86, .highlight = {-0.18f, 0.16f}}},
    {"look:old-reel", "Old Reel", {.temperature = 10, .contrast = 6}, {.faded = 70, .saturation = 70, .shadow = {-0.30f, -0.10f}, .highlight = {-0.30f, 0.20f}}},
    {"look:bleached", "Bleached", {.exposure = 0.1f, .contrast = 45, .saturation = 45}, {}},
    {"look:night", "Night", {.temperature = -30, .exposure = -0.9f, .contrast = 16, .saturation = 72}, {.shadow = {0.40f, -0.20f}}},
    {"look:desert", "Desert", {.temperature = 20, .tint = 4, .contrast = 10, .highlights = -12}, {.vibrance = 16, .shadow = {0.0f, 0.18f}}},
    {"look:forest", "Forest", {.temperature = -6, .tint = -12, .contrast = 14, .shadows = -10}, {.saturation = 92, .shadow = {-0.05f, -0.30f}, .highlight = {-0.22f, 0.02f}}},
    {"look:nile", "Nile", {.temperature = 8, .contrast = 12, .shadows = 14}, {.vibrance = 22, .shadow = {0.20f, -0.40f}, .highlight = {-0.20f, 0.14f}}},
    {"look:rose", "Rose", {.tint = 12, .contrast = -4, .highlights = -8}, {.faded = 25, .saturation = 94, .highlight = {0.25f, 0.30f}}},
    {"look:cold-steel", "Cold Steel", {.temperature = -18, .contrast = 28, .saturation = 62}, {.shadow = {0.25f, -0.15f}}},
    {"look:vivid", "Vivid", {.contrast = 16, .whites = 6, .blacks = -8}, {.vibrance = 45, .saturation = 108}},
    {"look:mono", "Black and White", {.contrast = 14, .saturation = 0}, {}},
    {"look:sepia", "Sepia", {.contrast = 6, .saturation = 0}, {.faded = 20, .shadow = {-0.40f, 0.45f}, .highlight = {-0.30f, 0.32f}}},
}};
}  // namespace

std::vector<std::pair<std::string, std::string>> builtInLooks() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const Made& l : kLooks) out.emplace_back(l.id, l.name);
    return out;
}

Result<Lut3D> loadLook(const std::string& name) {
    if (name.rfind("look:", 0) != 0) return loadCubeLut(name);
    const auto look = std::find_if(kLooks.begin(), kLooks.end(), [&](const Made& l) { return name == l.id; });
    if (look == kLooks.end()) return makeError("there is no look called " + name);
    Lut3D lut;
    lut.size = 33;
    const std::size_t n = std::size_t(lut.size);
    lut.table.resize(n * n * n * 3);
    std::array<float, 16> basic{}, creative{};
    grade::pack(look->basic, basic.data());
    grade::pack(look->creative, creative.data());
    JobSystem::instance().parallelFor(0, n, 4, [&](std::size_t from, std::size_t to) {
        for (std::size_t b = from; b < to; ++b)
            for (std::size_t g = 0; g < n; ++g)
                for (std::size_t r = 0; r < n; ++r) {
                    const auto light = [n](std::size_t i) { return srgbToLinear(float(i) / float(n - 1)); };
                    const grade::Rgb c = grade::creative(creative.data(), grade::basic(basic.data(), {light(r), light(g), light(b)}));
                    float* o = &lut.table[((b * n + g) * n + r) * 3];
                    o[0] = std::min(linearToSrgb(c.r), 1.f), o[1] = std::min(linearToSrgb(c.g), 1.f), o[2] = std::min(linearToSrgb(c.b), 1.f);
                }
    });
    return lut;
}

}  // namespace qd::fx
