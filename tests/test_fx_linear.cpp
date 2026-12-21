// The Linear overlay: the ported effect end to end on one still frame.
//
// What this proves: detection runs over a frame the engine hands over, the overlay lands in the rect the effect
// declared in preRender, the content dependency does not move with the request, and the manifest that installs an
// effect as a folder is refused when it is wrong. The still is built in the test rather than checked in, so the
// frame and the expected colours are both in the source and the picture is reproducible on any machine.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "qd/fx/Effect.h"
#include "qd/fx/LinearOverlay.h"
#include "qd/image/Image.h"

#include "test_must.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define LTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define LCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)
#define LCHECK_NEAR(a, b, eps) LCHECK(std::fabs((a) - (b)) <= (eps))

namespace {

using namespace qd;

constexpr int kWidth = 1280;
constexpr int kHeight = 720;
// The colour the four figures are painted with, sRGB. It is also the effect's default target colour, so a still
// that finds nothing would mean the detector is broken rather than the parameters being wrong.
constexpr float kTarget[3] = {0.95F, 0.22F, 0.18F};

Color encoded(float r, float g, float b) {
    return Color(srgbToLinear(r), srgbToLinear(g), srgbToLinear(b), 1.0F);
}

void fillRect(Image& image, int x0, int y0, int x1, int y1, Color colour) {
    for (int y = std::max(0, y0); y < std::min(image.height(), y1); ++y) {
        for (int x = std::max(0, x0); x < std::min(image.width(), x1); ++x) image.setPixel(x, y, colour);
    }
}

void fillDisc(Image& image, float cx, float cy, float radius, Color colour) {
    for (int y = static_cast<int>(cy - radius); y <= static_cast<int>(cy + radius); ++y) {
        for (int x = static_cast<int>(cx - radius); x <= static_cast<int>(cx + radius); ++x) {
            const float dx = static_cast<float>(x) + 0.5F - cx;
            const float dy = static_cast<float>(y) + 0.5F - cy;
            if (dx * dx + dy * dy <= radius * radius) image.setPixel(x, y, colour);
        }
    }
}

// A dark arena: a vertical gradient, a lighter centre band, four figures in the target colour, and a little noise so
// the mask is not one flat run of identical pixels.
Image stillFrame(int secondFigureShift = 0) {
    Image image(kWidth, kHeight, encoded(0.03F, 0.05F, 0.07F));
    for (int y = 0; y < kHeight; ++y) {
        const float t = static_cast<float>(y) / static_cast<float>(kHeight);
        const Color row = encoded(0.03F + 0.05F * t, 0.05F + 0.07F * t, 0.07F + 0.09F * t);
        for (int x = 0; x < kWidth; ++x) image.setPixel(x, y, row);
    }
    fillRect(image, 90, 120, kWidth - 90, 140, encoded(0.10F, 0.16F, 0.18F));
    fillRect(image, 90, kHeight - 140, kWidth - 90, kHeight - 120, encoded(0.10F, 0.16F, 0.18F));
    fillDisc(image, kWidth * 0.5F, kHeight * 0.5F, 96.0F, encoded(0.07F, 0.11F, 0.13F));

    const Color figure = encoded(kTarget[0], kTarget[1], kTarget[2]);
    fillRect(image, 240, 250, 292, 330, figure);
    fillRect(image, 560 + secondFigureShift, 400, 604 + secondFigureShift, 466, figure);
    fillDisc(image, 880.0F, 300.0F, 30.0F, figure);
    fillRect(image, 1030, 470, 1078, 560, figure);

    unsigned seed = 12345U;
    for (int y = 0; y < kHeight; y += 3) {
        for (int x = 0; x < kWidth; x += 3) {
            seed = seed * 1664525U + 1013904223U;
            const float noise = static_cast<float>((seed >> 16) & 0xFFU) / 255.0F - 0.5F;
            Color pixel = image.pixel(x, y);
            image.setPixel(x, y, Color(std::max(0.0F, pixel.r + noise * 0.004F),
                                       std::max(0.0F, pixel.g + noise * 0.004F),
                                       std::max(0.0F, pixel.b + noise * 0.004F), 1.0F));
        }
    }
    return image;
}

// Straight sRGB of one engine pixel, for reading a picture back.
void srgbAt(const Image& image, int x, int y, float out[3]) {
    const Color pixel = image.pixel(x, y);
    const float alpha = pixel.a > 0.0F ? pixel.a : 1.0F;
    out[0] = linearToSrgb(std::clamp(pixel.r / alpha, 0.0F, 1.0F));
    out[1] = linearToSrgb(std::clamp(pixel.g / alpha, 0.0F, 1.0F));
    out[2] = linearToSrgb(std::clamp(pixel.b / alpha, 0.0F, 1.0F));
}

// The overlay's own ink: the teal the boxes and markers are drawn with.
bool isOverlayInk(const Image& image, int x, int y) {
    float srgb[3] = {0, 0, 0};
    srgbAt(image, x, y, srgb);
    return srgb[1] > 0.55F && srgb[2] > 0.45F && srgb[0] < 0.40F;
}

int countInk(const Image& image, int x0, int y0, int x1, int y1) {
    int ink = 0;
    for (int y = std::max(0, y0); y < std::min(image.height(), y1); ++y) {
        for (int x = std::max(0, x0); x < std::min(image.width(), x1); ++x) {
            if (isOverlayInk(image, x, y)) ++ink;
        }
    }
    return ink;
}

void writePpm(const Image& image, const std::string& path) {
    std::vector<unsigned char> bytes(static_cast<size_t>(image.width()) * image.height() * 3U);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            float srgb[3] = {0, 0, 0};
            srgbAt(image, x, y, srgb);
            const size_t at = (static_cast<size_t>(y) * image.width() + x) * 3U;
            for (int c = 0; c < 3; ++c) {
                bytes[at + c] = static_cast<unsigned char>(std::lround(std::clamp(srgb[c], 0.0F, 1.0F) * 255.0F));
            }
        }
    }
    std::ofstream file(path, std::ios::binary);
    if (!file) return;
    file << "P6\n" << image.width() << " " << image.height() << "\n255\n";
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

fx::SourceFrame readLease(const Image& image) {
    auto* mutableImage = const_cast<Image*>(&image);
    return fx::SourceFrame(fx::FrameLease(mutableImage, {0, 0, image.width(), image.height()}, false, nullptr, nullptr));
}

fx::TargetFrame writeLease(Image& image, const fx::PixelRect& rect) {
    return fx::TargetFrame(fx::FrameLease(&image, rect, true, nullptr, nullptr));
}

std::string outputDir() {
    std::error_code error;
    std::filesystem::create_directories("test-output", error);
    return "test-output";
}

} // namespace

LTEST(linear_overlay_describes_itself) {
    const fx::EffectPtr effect = fx::createLinearOverlay();
    LCHECK(effect != nullptr);
    const fx::EffectDescriptor descriptor = effect->describe();
    LCHECK(descriptor.id == "fx.linear.overlay");
    LCHECK(descriptor.name == "Linear Overlay");
    LCHECK(descriptor.parameters.size() == 6U);
    LCHECK(descriptor.parameters[0].control == fx::ParameterControl::Colour);
    LCHECK(descriptor.parameters[0].components == 4);
    LCHECK(descriptor.parameters[1].id == "threshold");
    LCHECK(descriptor.parameters[4].control == fx::ParameterControl::Popup);
    LCHECK(descriptor.parameters[4].choices.size() == 6U);
    LCHECK(descriptor.parameters[5].control == fx::ParameterControl::Checkbox);
    // The values the panel passes are a flat array; the components add up to what render reads.
    int values = 0;
    for (const fx::EffectParameter& parameter : descriptor.parameters) values += parameter.components;
    LCHECK(values == 9);
    for (const fx::EffectParameter& parameter : descriptor.parameters) {
        LCHECK(parameter.minimum < parameter.maximum);
        LCHECK(parameter.defaultValue >= parameter.minimum && parameter.defaultValue <= parameter.maximum);
    }
}

// The dependency is a property of the effect: the same answer for a full frame and for a corner, so a host can key
// its cache on it.
LTEST(linear_overlay_declares_a_full_frame_dependency_whatever_it_is_asked_for) {
    const fx::EffectPtr effect = fx::createLinearOverlay();
    const fx::PixelRect frame{0, 0, kWidth, kHeight};

    const auto whole = effect->preRender({frame, frame, 32, 0.0});
    LCHECK(whole.ok());
    LCHECK(whole.value().dependency == fx::ContentDependency::WholeFrame);
    // Motion needs the frame before this one: one offset, declared, so the host knows to hold it.
    LCHECK(whole.value().temporal.requested);
    LCHECK(whole.value().temporal.timeOffsetSeconds < 0.0);
    LCHECK(fx::sameRect(whole.value().input, frame));
    LCHECK(fx::sameRect(whole.value().output, frame));

    const fx::PixelRect corner{100, 200, 320, 240};
    const auto part = effect->preRender({corner, frame, 32, 0.0});
    LCHECK(part.ok());
    LCHECK(part.value().dependency == whole.value().dependency);
    LCHECK(fx::sameRect(part.value().input, frame));      // detection needs every pixel
    LCHECK(fx::sameRect(part.value().output, corner));    // drawing is clipped to the request
    LCHECK(!part.value().note.empty());

    // A request that runs past the frame is clipped, not refused.
    const auto overhang = effect->preRender({{-50, -40, 200, 200}, frame, 32, 0.0});
    LCHECK(overhang.ok());
    LCHECK(fx::sameRect(overhang.value().output, fx::PixelRect{0, 0, 150, 160}));

    const auto noFrame = effect->preRender({frame, {}, 32, 0.0});
    LCHECK(!noFrame.ok());
}

LTEST(linear_overlay_draws_boxes_on_a_still_and_writes_the_picture) {
    const Image source = stillFrame();
    Image target = source;

    const fx::EffectPtr effect = fx::createLinearOverlay();
    const fx::PixelRect frame{0, 0, kWidth, kHeight};
    const auto answer = effect->preRender({frame, frame, 32, 0.0});
    LCHECK(answer.ok());

    const auto rendered = effect->render({readLease(source), fx::SourceFrame{}, writeLease(target, answer.value().output), 0.0, nullptr, 0});
    LCHECK(rendered.ok());

    // Every figure the still paints is boxed: ink near all four, and none in an empty corner.
    LCHECK(countInk(target, 220, 230, 320, 350) > 40);
    LCHECK(countInk(target, 540, 380, 630, 490) > 40);
    LCHECK(countInk(target, 830, 250, 930, 350) > 40);
    LCHECK(countInk(target, 1010, 450, 1100, 580) > 40);
    LCHECK(countInk(target, 0, 0, 180, 110) == 0);

    // Labels sit beside the boxes: their plates are darker than the arena floor and the text is brighter than it.
    int plate = 0;
    int text = 0;
    for (int y = 200; y < 360; ++y) {
        for (int x = 300; x < 420; ++x) {
            float srgb[3] = {0, 0, 0};
            srgbAt(target, x, y, srgb);
            const float luma = 0.2126F * srgb[0] + 0.7152F * srgb[1] + 0.0722F * srgb[2];
            if (luma > 0.55F) ++text;
            if (luma > 0.02F && luma < 0.10F && srgb[1] > srgb[0]) ++plate;
        }
    }
    LCHECK(text > 0);
    LCHECK(plate > 0);

    writePpm(target, outputDir() + "/linear-overlay-still.ppm");
}

// A render into a sub-rect fills that rect and nothing else, which is what makes the second pass cheap.
LTEST(linear_overlay_fills_only_the_extent_it_declared) {
    const Image source = stillFrame();
    Image target = source;
    const fx::EffectPtr effect = fx::createLinearOverlay();
    const fx::PixelRect frame{0, 0, kWidth, kHeight};
    const fx::PixelRect extent{520, 360, 140, 150};
    const auto answer = effect->preRender({extent, frame, 32, 0.0});
    LCHECK(answer.ok());
    LCHECK(fx::sameRect(answer.value().output, extent));

    const auto rendered = effect->render({readLease(source), fx::SourceFrame{}, writeLease(target, extent), 0.0, nullptr, 0});
    LCHECK(rendered.ok());

    // The figure inside the extent is boxed there...
    LCHECK(countInk(target, 540, 380, 630, 490) > 40);
    // ...and the one outside it is untouched, because this render never had those pixels.
    LCHECK(countInk(target, 220, 230, 320, 350) == 0);
    LCHECK(countInk(target, 830, 250, 930, 350) == 0);
}

LTEST(linear_overlay_refuses_a_target_outside_its_source) {
    const Image source = stillFrame();
    Image target(kWidth, kHeight, Color(0, 0, 0, 1));
    const fx::EffectPtr effect = fx::createLinearOverlay();
    const auto rendered = effect->render({readLease(source), fx::SourceFrame{}, writeLease(target, {-40, -40, 200, 200}), 0.0, nullptr, 0});
    LCHECK(!rendered.ok());

    const auto missing = effect->render({fx::SourceFrame{}, fx::SourceFrame{}, fx::TargetFrame{}, 0.0, nullptr, 0});
    LCHECK(!missing.ok());
}

LTEST(linear_overlay_manifest_installs_as_a_folder_and_refuses_what_is_wrong) {
    const std::string good = R"({
      "id": "fx.linear.overlay", "name": "Linear Overlay", "version": "1.0.0", "category": "Technical",
      "library": "linear-overlay.dll",
      "parameters": [{"id": "threshold", "name": "Colour Threshold", "minimum": 0, "maximum": 1, "default": 0.18}]
    })";
    const auto manifest = fx::parseEffectManifest(good);
    LCHECK(manifest.ok());
    LCHECK(manifest.value().id == "fx.linear.overlay");
    LCHECK(manifest.value().library == "linear-overlay.dll");
    LCHECK(manifest.value().parameters.size() == 1U);
    LCHECK_NEAR(manifest.value().parameters[0].defaultValue, 0.18, 1e-9);

    // Each refusal names what is wrong rather than accepting a half-read effect.
    // The three parameter kinds beyond a slider, and what makes each one wrong.
    const auto typed = fx::parseEffectManifest(R"({
      "id": "fx.typed", "name": "Typed", "version": "1", "library": "typed.dll",
      "parameters": [
        {"id": "tint", "name": "Tint", "control": "colour", "components": 4},
        {"id": "mode", "name": "Mode", "control": "popup", "choices": ["Off", "On"], "default": 1},
        {"id": "edges", "name": "Edges", "control": "checkbox", "default": 0}
      ]
    })");
    LCHECK(typed.ok());
    LCHECK(typed.value().parameters[0].components == 4);
    LCHECK(typed.value().parameters[1].choices.size() == 2U);
    LCHECK_NEAR(typed.value().parameters[1].maximum, 1.0, 1e-9);
    LCHECK_NEAR(typed.value().parameters[2].defaultValue, 0.0, 1e-9);
    LCHECK(!fx::parseEffectManifest(
                R"({"id":"a","name":"x","version":"1","library":"a.dll","parameters":[{"id":"p","control":"popup","choices":["only"]}]})")
                .ok());  // a popup needs two choices
    LCHECK(!fx::parseEffectManifest(
                R"({"id":"a","name":"x","version":"1","library":"a.dll","parameters":[{"id":"p","control":"popup","choices":["a","b"],"default":1.5}]})")
                .ok());  // a popup default is a whole index
    LCHECK(!fx::parseEffectManifest(
                R"({"id":"a","name":"x","version":"1","library":"a.dll","parameters":[{"id":"p","control":"colour","components":3}]})")
                .ok());  // a colour is four components
    LCHECK(!fx::parseEffectManifest(
                R"({"id":"a","name":"x","version":"1","library":"a.dll","parameters":[{"id":"p","control":"angle"}]})")
                .ok());  // angle is not one of the four kinds

    LCHECK(!fx::parseEffectManifest("{").ok());
    LCHECK(!fx::parseEffectManifest(R"({"name":"x","version":"1","library":"a.dll"})").ok());       // no id
    LCHECK(!fx::parseEffectManifest(R"({"id":"Bad Id","name":"x","version":"1","library":"a.dll"})").ok());
    LCHECK(!fx::parseEffectManifest(R"({"id":"a","name":"x","version":"1","library":"../a.dll"})").ok());  // a path
    LCHECK(!fx::parseEffectManifest(
                R"({"id":"a","name":"x","version":"1","library":"a.dll","parameters":[{"id":"p","minimum":1,"maximum":0}]})")
                .ok());  // inverted range
    LCHECK(!fx::parseEffectManifest(
                R"({"id":"a","name":"x","version":"1","library":"a.dll","parameters":[{"id":"p","minimum":0,"maximum":1,"default":2}]})")
                .ok());  // default outside the range
    LCHECK(!fx::parseEffectManifest(
                R"({"id":"a","name":"x","version":"1","library":"a.dll","parameters":[{"id":"p"},{"id":"p"}]})")
                .ok());  // repeated parameter

    // A folder is the install: effect.json beside the module, nothing downloaded and nothing registered.
    const std::string folder = (std::filesystem::temp_directory_path() / "qd-linear-effect-folder").string();
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    {
        std::ofstream file(folder + "/" + fx::kEffectManifestFile);
        file << good;
    }
    const auto read = fx::readEffectManifest(folder);
    LCHECK(read.ok());
    LCHECK(read.value().id == "fx.linear.overlay");
    LCHECK(!fx::readEffectManifest(folder + "/missing").ok());
    std::filesystem::remove_all(folder, error);
}

// Motion is the mode that answers "what moved", and it is what the effect declares the previous frame for.
LTEST(linear_overlay_boxes_what_moved_between_two_frames) {
    const Image first = stillFrame(0);
    const Image second = stillFrame(70);
    const fx::EffectPtr effect = fx::createLinearOverlay();
    const fx::PixelRect frame{0, 0, kWidth, kHeight};
    const auto answer = effect->preRender({frame, frame, 32, 0.0});
    LCHECK(answer.ok());
    LCHECK(answer.value().temporal.requested);

    Image target = second;
    const auto rendered = effect->render(
        {readLease(second), readLease(first), writeLease(target, answer.value().output), 0.0, nullptr, 0});
    LCHECK(rendered.ok());
    // The figure that moved is boxed where it now is...
    LCHECK(countInk(target, 600, 380, 690, 490) > 20);
    // ...and nothing is drawn for the frames that did not change: identical frames mean no motion, so no boxes.
    Image stillTarget = first;
    const auto stillRendered = effect->render(
        {readLease(first), readLease(first), writeLease(stillTarget, answer.value().output), 0.0, nullptr, 0});
    LCHECK(stillRendered.ok());
    LCHECK(countInk(stillTarget, 0, 0, kWidth, kHeight) == 0);
}
