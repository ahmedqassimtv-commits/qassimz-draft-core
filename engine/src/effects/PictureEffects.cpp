// Draft Core engine (EffectDraft Suite) - the picture effects of engine/shaders/fx_blur, fx_light, fx_shape and fx_ball: one text
// for the graphics card and the processor, as with the transitions (SceneTransitions.cpp). What is in this file is the table:
// each effect's name, its family and its settings. An effect that looks at many places of the picture is given a softer
// copy of it too, so that a hundred looks are as good as thousands.
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "GlslOnCpu.h"
#include "qd/core/JobSystem.h"
#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"

namespace qd {
namespace picture {
using namespace glsl;

struct Numbers {
    int w = 0, h = 0, mode = 0, seed = 0;
    float t = 0;
    std::array<float, 26> p{};
};

struct Kernel {
    const Numbers& numbers;
    const float* a;
    const float* b;
    float W, H;
    Kernel(const Numbers& all, const float* one, const float* two)
        : numbers(all), a(one), b(two), W(static_cast<float>(all.w)), H(static_cast<float>(all.h)) {}

    vec4 point(const float* from, int x, int y) const {
        if (x < 0 || y < 0 || x >= numbers.w || y >= numbers.h) return {};
        const float* q = from + (static_cast<std::size_t>(y) * static_cast<std::size_t>(numbers.w) + static_cast<std::size_t>(x)) * 4;
        return {q[0], q[1], q[2], q[3]};
    }
    vec4 picture(const float* from, float x, float y) const {
        const float fx = floor(x - 0.5f), fy = floor(y - 0.5f), s = x - 0.5f - fx, t = y - 0.5f - fy;
        const int ix = static_cast<int>(clamp(fx, -9.0f, 100000.0f)), iy = static_cast<int>(clamp(fy, -9.0f, 100000.0f));
        return mix(mix(point(from, ix, iy), point(from, ix + 1, iy), s), mix(point(from, ix, iy + 1), point(from, ix + 1, iy + 1), s), t);
    }
    vec4 pictureA(float x, float y) const { return picture(a, x, y); }
    vec4 pictureB(float x, float y) const { return picture(b, x, y); }

#define P(i) numbers.p[i]
#define SEED numbers.seed
#define OUT2(name) vec2& name
#include "../../shaders/tr_common.glsl"
#include "../../shaders/fx_common.glsl"
#include "../../shaders/fx_blur.glsl"
#include "../../shaders/fx_light.glsl"
#include "../../shaders/fx_shape.glsl"
#include "../../shaders/fx_ball.glsl"
#undef P
#undef SEED
#undef OUT2
};

// ---------------------------------------------------------------- the table
enum class Family { Blur, Light, Shape, Ball };
struct Setting {
    // Percent goes in as 0..1; Pixels are pixels of the whole picture; Colour takes three places, as stored light.
    enum Kind { Percent, Plain, Pixels, Bool, Choice, Colour, Seed } kind;
    int slot;
    const char* key;
    const char* label;
    float def, least, most;
    Color colour{};
    std::vector<std::string> choices{};
};
struct Entry {
    const char* type;
    const char* name;
    const char* category;
    const char* match;  // the name another program gives it, for projects that come in
    Family family;
    int mode;
    std::vector<Setting> settings;
    float softer = 0;     // how much softer the second picture is, as a part of the setting in place 0 ...
    int softFrom = 0;     // ... or in this one
    bool moves = false;   // it is another picture at every moment
};

using S = Setting;
using F = Family;
S percent(int slot, const char* key, const char* label, float def, float least = 0, float most = 100) { return {S::Percent, slot, key, label, def, least, most, {}, {}}; }
S plain(int slot, const char* key, const char* label, float def, float least, float most) { return {S::Plain, slot, key, label, def, least, most, {}, {}}; }
S pixels(int slot, const char* key, const char* label, float def, float most, float least = 0) { return {S::Pixels, slot, key, label, def, least, most, {}, {}}; }
S angle(int slot, float def, const char* key = "angle", const char* label = "Angle") { return plain(slot, key, label, def, -360, 360); }
S tick(int slot, const char* key, const char* label, bool on) { return {S::Bool, slot, key, label, on ? 1.f : 0.f, 0, 1, {}, {}}; }
S choice(int slot, const char* key, const char* label, std::vector<std::string> of, int def = 0) { return {S::Choice, slot, key, label, float(def), 0, 1, {}, std::move(of)}; }
S colour(Color c, int slot = 8, const char* key = "color", const char* label = "Color") { return {S::Colour, slot, key, label, 0, 0, 1, c, {}}; }
S seed() { return {S::Seed, 0, "seed", "Random Seed", 0, 0, 1000, {}, {}}; }
S centreX(int slot = 5, float def = 50) { return percent(slot, "center_x", "Center X", def, -100, 200); }
S centreY(int slot = 6, float def = 50) { return percent(slot, "center_y", "Center Y", def, -100, 200); }

const std::vector<Entry>& table() {
    const Color white(1, 1, 1, 1), black(0, 0, 0, 1), warm(1, 0.35f, 0.08f, 1), gold(1, 0.8f, 0.4f, 1), blue(0.35f, 0.6f, 1, 1);
    static const std::vector<Entry> all{
        // Blur & Sharpen
        {"fx.blur.bokeh", "Bokeh Blur", "Blur & Sharpen", "Bokeh Blur", F::Blur, 0,
         {pixels(0, "radius", "Radius", 24, 300), plain(1, "blades", "Blades", 0, 0, 9), angle(2, 0, "rotation", "Rotation"), percent(3, "brightness", "Bokeh Brightness", 35)}, 0.14f},
        {"fx.blur.focus", "Focus Blur", "Blur & Sharpen", "Focus Blur", F::Blur, 1,
         {pixels(0, "radius", "Radius", 24, 300), percent(1, "center_x", "Center X", 50, -100, 200), percent(2, "center_y", "Center Y", 50, -100, 200),
          percent(3, "size", "Focus Size", 30, 0, 300), percent(4, "feather", "Focus Feather", 40, 0, 300), tick(5, "invert", "Invert", false)}, 0.14f},
        {"fx.blur.compound", "Compound Blur", "Blur & Sharpen", "Compound Blur", F::Blur, 2, {pixels(0, "maximum_blur", "Maximum Blur", 20, 300), tick(1, "invert", "Invert Blur", false)}, 0.14f},
        {"fx.blur.channel", "Channel Blur", "Blur & Sharpen", "Channel Blur", F::Blur, 3,
         {pixels(0, "red", "Red Blurriness", 12, 300), pixels(1, "green", "Green Blurriness", 0, 300), pixels(2, "blue", "Blue Blurriness", 0, 300), pixels(3, "alpha", "Alpha Blurriness", 0, 300)}},
        {"fx.blur.radial", "Radial Blur", "Blur & Sharpen", "Radial Blur", F::Blur, 4, {plain(0, "amount", "Amount", 12, 0, 360), percent(1, "center_x", "Center X", 50, -100, 200), percent(2, "center_y", "Center Y", 50, -100, 200)}},
        {"fx.blur.interlace_flicker", "Reduce Interlace Flicker", "Blur & Sharpen", "Reduce Interlace Flicker", F::Blur, 5, {pixels(0, "softness", "Softness", 1.5f, 20)}},
        // Lights & Glows
        {"fx.light.echo_glow", "Echo Glow", "Lights & Glows", "Echo Glow", F::Light, 2,
         {percent(0, "spread", "Spread", 12, -50, 100), percent(1, "intensity", "Intensity", 50, 0, 500), percent(2, "threshold", "Threshold", 45), plain(3, "echoes", "Echoes", 6, 1, 12), percent(4, "decay", "Decay", 75),
          centreX(), centreY(), pixels(16, "softness", "Softness", 10, 200), colour(warm)}, 1.0f, 16},
        {"fx.light.edge_glow", "Edge Glow", "Lights & Glows", "Edge Glow", F::Light, 0,
         {pixels(0, "radius", "Radius", 14, 200), percent(1, "intensity", "Intensity", 150, 0, 1000), percent(2, "threshold", "Threshold", 8), pixels(3, "edge_width", "Edge Width", 2, 30), tick(4, "only", "Edges Only", false), colour(blue)}},
        {"fx.light.glint", "Glint", "Lights & Glows", "Glint", F::Light, 5,
         {pixels(0, "length", "Length", 160, 2000), percent(1, "intensity", "Intensity", 100, 0, 1000), percent(2, "threshold", "Threshold", 80), plain(3, "arms", "Arms", 4, 1, 8), angle(4, 45), colour(white)}, 0.022f},
        {"fx.light.light_leaks", "Light Leaks", "Lights & Glows", "Light Leaks", F::Light, 4,
         {percent(0, "size", "Size", 100, 10, 500), percent(1, "intensity", "Intensity", 60, 0, 300), percent(3, "speed", "Speed", 30, 0, 500), percent(4, "colors", "Rainbow", 0), colour(warm), colour(gold, 11, "color_2", "Color 2"), seed()}, 0, 0, true},
        {"fx.light.rgb_split", "RGB Split", "Lights & Glows", "RGB Split", F::Light, 6, {pixels(0, "amount", "Amount", 12, 500), angle(1, 0), percent(2, "outside", "Edges", 100), tick(3, "from_center", "From the Center", false)}},
        {"fx.light.volumetric_rays", "Volumetric Rays", "Lights & Glows", "Volumetric Rays", F::Light, 3,
         {percent(0, "length", "Ray Length", 70), percent(1, "intensity", "Intensity", 120, 0, 1000), percent(2, "threshold", "Threshold", 40), centreX(5, 50), centreY(6, 20), pixels(16, "softness", "Softness", 5, 100), colour(gold)}, 1.0f, 16},
        {"fx.light.wonder_glow", "Wonder Glow", "Lights & Glows", "Wonder Glow", F::Light, 1,
         {pixels(0, "radius", "Radius", 40, 500), percent(1, "intensity", "Intensity", 80, 0, 500), percent(2, "threshold", "Threshold", 30), colour(white)}, 1.0f},
        // Adjust, Color Correction, Generate, Keying, Video
        {"fx.adjust.lighting", "Lighting Effects", "Adjust", "Lighting Effects", F::Light, 7,
         {choice(3, "type", "Light Type", {"Spotlight", "Omni", "Directional"}), centreX(), centreY(), percent(0, "radius", "Radius", 70, 1, 500), angle(4, 0), percent(7, "focus", "Focus", 60), percent(1, "intensity", "Intensity", 120, 0, 1000),
          percent(2, "ambience", "Ambience Intensity", 20, 0, 300), colour(white, 8, "color", "Light Color")}},
        {"fx.generate.lightning", "Lightning", "Generate", "Lightning", F::Light, 8,
         {percent(5, "start_x", "Start X", 20, -100, 200), percent(6, "start_y", "Start Y", 25, -100, 200), percent(14, "end_x", "End X", 80, -100, 200), percent(15, "end_y", "End Y", 75, -100, 200), pixels(0, "width", "Width", 5, 100),
          percent(3, "amplitude", "Amplitude", 60, 0, 400), plain(4, "branches", "Branches", 3, 0, 5), percent(7, "speed", "Speed", 50, 0, 500), percent(1, "intensity", "Intensity", 150, 0, 1000), colour(blue, 8, "color", "Outside Color"), seed()}, 0, 0, true},
        {"fx.generate.gradient", "Gradient", "Generate", "Gradient", F::Light, 9,
         {choice(2, "shape", "Shape", {"Linear", "Radial", "Angle", "Diamond"}), angle(1, 90), centreX(), centreY(), percent(0, "scale", "Scale", 100, 1, 500), percent(3, "opacity", "Opacity", 100),
          colour(Color(0.10f, 0.16f, 0.45f, 1), 8, "color_1", "Start Color"), colour(Color(0.95f, 0.45f, 0.30f, 1), 11, "color_2", "End Color")}},
        {"fx.color.asc_cdl", "ASC CDL", "Color Correction", "ASC CDL", F::Light, 10,
         {plain(0, "red_slope", "Red Slope", 1, 0, 10), plain(3, "red_offset", "Red Offset", 0, -10, 10), plain(6, "red_power", "Red Power", 1, 0.01f, 10), plain(1, "green_slope", "Green Slope", 1, 0, 10),
          plain(4, "green_offset", "Green Offset", 0, -10, 10), plain(7, "green_power", "Green Power", 1, 0.01f, 10), plain(2, "blue_slope", "Blue Slope", 1, 0, 10), plain(5, "blue_offset", "Blue Offset", 0, -10, 10),
          plain(8, "blue_power", "Blue Power", 1, 0.01f, 10), plain(9, "saturation", "Saturation", 1, 0, 10)}},
        {"fx.image.color_replace", "Color Replace", "Image Control", "Color Replace", F::Light, 11,
         {percent(0, "similarity", "Similarity", 20), tick(3, "solid", "Solid Colors", false), colour(Color(0.8f, 0.1f, 0.1f, 1), 8, "target", "Target Color"), colour(Color(0.1f, 0.3f, 0.8f, 1), 11, "replace", "Replace Color")}},
        {"fx.video.sdr_conform", "SDR Conform", "Video", "SDR Conform", F::Light, 12, {percent(1, "brightness", "Brightness", 100, 0, 400), percent(0, "contrast", "Contrast", 100, 0, 200), percent(2, "soft_knee", "Soft Knee", 50)}},
        {"fx.opacity.mask", "Opacity Mask", "Keying", "", F::Light, 16, {}},
        {"fx.color.video_limiter", "Video Limiter", "Color Correction", "Video Limiter", F::Light, 15, {percent(1, "least", "Clip Level Low", 0, 0, 40), percent(0, "most", "Clip Level", 100, 60, 110)}},
        {"fx.keying.color_key", "Color Key", "Keying", "Color Key", F::Light, 13,
         {colour(Color(0.1f, 0.7f, 0.2f, 1), 8, "color", "Key Color"), percent(0, "tolerance", "Color Tolerance", 25), percent(1, "feather", "Edge Feather", 10), tick(3, "invert", "Invert", false)}},
        {"fx.keying.alpha_adjust", "Alpha Adjust", "Keying", "Alpha Adjust", F::Light, 14, {percent(0, "opacity", "Opacity", 100), tick(1, "ignore", "Ignore Alpha", false), tick(2, "invert", "Invert Alpha", false), tick(3, "mask", "Mask Only", false)}},
        // Transform, Distort, Stylize, Transition, Motion
        {"fx.transform.rounded_crop", "Rounded Crop", "Transform", "Rounded Crop", F::Shape, 0,
         {percent(0, "left", "Left", 8), percent(1, "top", "Top", 8), percent(2, "right", "Right", 8), percent(3, "bottom", "Bottom", 8), pixels(4, "roundness", "Roundness", 60, 2000), pixels(7, "feather", "Feather", 0, 500),
          pixels(5, "border", "Border", 0, 200), colour(white, 8, "color", "Border Color"), pixels(11, "offset_x", "Offset X", 0, 4000, -4000), pixels(12, "offset_y", "Offset Y", 0, 4000, -4000),
          angle(13, 0, "angle", "Angle"), percent(14, "scale", "Scale", 100, 1, 1000), tick(15, "zoom", "Zoom to Crop", false), tick(16, "invert", "Invert Crop", false),
          tick(17, "symmetrical", "Symmetrical Crop", false), tick(18, "corners", "Custom Roundness", false), pixels(19, "top_left", "Top Left Roundness", 60, 2000), pixels(20, "top_right", "Top Right Roundness", 60, 2000),
          pixels(21, "bottom_left", "Bottom Left Roundness", 60, 2000), pixels(22, "bottom_right", "Bottom Right Roundness", 60, 2000)}},
        {"fx.transform.edge_feather", "Edge Feather", "Transform", "Edge Feather", F::Shape, 1, {pixels(0, "amount", "Amount", 60, 1000)}},
        {"fx.stylize.motion_tile", "Motion Tile", "Stylize", "Motion Tile", F::Shape, 2,
         {percent(5, "center_x", "Tile Center X", 50, -1000, 1000), percent(6, "center_y", "Tile Center Y", 50, -1000, 1000), percent(0, "tile_width", "Tile Width", 50, 1, 500), percent(1, "tile_height", "Tile Height", 50, 1, 500),
          percent(2, "output_width", "Output Width", 100), percent(3, "output_height", "Output Height", 100), tick(4, "mirror", "Mirror Edges", false), angle(7, 0, "phase", "Phase")}},
        {"fx.stylize.clone", "Clone", "Stylize", "Clone", F::Shape, 3,
         {plain(0, "copies", "Copies", 4, 0, 30), pixels(1, "offset_x", "Offset X", 60, 4000, -4000), pixels(2, "offset_y", "Offset Y", 30, 4000, -4000), percent(3, "scale", "Scale", 92, 1, 200), plain(4, "rotation", "Rotation", 0, -360, 360),
          percent(5, "decay", "Opacity", 80), tick(6, "on_top", "Copies on Top", false)}},
        {"fx.stylize.long_shadow", "Long Shadow", "Stylize", "Long Shadow", F::Shape, 4,
         {angle(0, 45), pixels(1, "length", "Length", 200, 4000), percent(2, "opacity", "Opacity", 60), percent(3, "fade", "Fade", 60), colour(black)}},
        {"fx.stylize.stroke", "Stroke", "Stylize", "Stroke", F::Shape, 5,
         {pixels(0, "width", "Width", 8, 200), pixels(1, "softness", "Softness", 1, 100), percent(2, "opacity", "Opacity", 100), tick(3, "inside", "Inside", false), tick(4, "only", "Stroke Only", false), colour(white)}},
        {"fx.stylize.color_emboss", "Color Emboss", "Stylize", "Color Emboss", F::Shape, 11, {angle(0, 45, "direction", "Direction"), pixels(1, "relief", "Relief", 2, 50), percent(2, "contrast", "Contrast", 100, 0, 1000), percent(3, "blend", "Blend", 100)}},
        {"fx.stylize.roughen_edges", "Roughen Edges", "Stylize", "Roughen Edges", F::Shape, 9,
         {pixels(0, "border", "Border", 10, 200), plain(1, "sharpness", "Edge Sharpness", 6, 0.5f, 50), pixels(2, "scale", "Scale", 60, 1000, 2), angle(3, 0, "evolution", "Evolution"), seed()}, 1.0f},
        {"fx.stylize.brush_strokes", "Brush Strokes", "Stylize", "Brush Strokes", F::Shape, 12, {pixels(0, "brush_size", "Brush Size", 6, 60), angle(1, 45, "angle", "Stroke Angle"), percent(2, "length", "Stroke Length", 250, 50, 1000), percent(3, "blend", "Blend With Original", 0)}},
        {"fx.distort.magnify", "Magnify", "Distort", "Magnify", F::Shape, 6,
         {choice(3, "shape", "Shape", {"Circle", "Square"}), centreX(), centreY(), percent(1, "magnification", "Magnification", 200, 10, 2000), pixels(0, "size", "Size", 200, 4000), pixels(2, "feather", "Feather", 2, 500), pixels(4, "border", "Border", 0, 200),
          percent(7, "opacity", "Opacity", 100), colour(white, 8, "color", "Border Color")}},
        {"fx.distort.turbulent_displace", "Turbulent Displace", "Distort", "Turbulent Displace", F::Shape, 7,
         {pixels(0, "amount", "Amount", 50, 1000), pixels(1, "size", "Size", 120, 4000, 2), angle(2, 0, "evolution", "Evolution"), plain(3, "speed", "Speed", 0, 0, 20), tick(4, "pin", "Pin Edges", true), seed()}, 0, 0, true},
        {"fx.distort.camera_shake", "Camera Shake", "Distort", "Camera Shake", F::Shape, 10,
         {pixels(0, "amplitude", "Amplitude", 30, 1000), plain(1, "frequency", "Frequency", 3, 0, 30), plain(2, "rotation", "Rotation", 1.5f, 0, 90), percent(3, "zoom", "Zoom", 105, 10, 400), seed()}, 0, 0, true},
        {"fx.transition.block_dissolve", "Block Dissolve", "Transition", "Block Dissolve", F::Shape, 8,
         {percent(0, "completion", "Transition Completion", 0), pixels(1, "block_width", "Block Width", 24, 1000, 1), pixels(2, "block_height", "Block Height", 24, 1000, 1), percent(3, "softness", "Soft Edges", 10), seed()}},
        // Immersive Video
        {"fx.vr.blur", "VR Blur", "Immersive Video", "VR Blur", F::Ball, 0, {plain(0, "blurriness", "Blurriness", 4, 0, 60)}},
        {"fx.vr.glow", "VR Glow", "Immersive Video", "VR Glow", F::Ball, 1, {plain(0, "radius", "Glow Radius", 6, 0, 60), percent(1, "brightness", "Glow Brightness", 100, 0, 500), percent(2, "threshold", "Luma Threshold", 45), colour(white, 8, "color", "Glow Color")}},
        {"fx.vr.sharpen", "VR Sharpen", "Immersive Video", "VR Sharpen", F::Ball, 2, {percent(1, "amount", "Sharpen Amount", 60, 0, 500), plain(0, "radius", "Radius", 0.6f, 0.05f, 10)}},
        {"fx.vr.denoise", "VR De-Noise", "Immersive Video", "VR De-Noise", F::Ball, 3, {percent(1, "level", "Noise Level", 30), plain(0, "radius", "Radius", 0.8f, 0.05f, 10)}},
        {"fx.vr.chromatic_aberrations", "VR Chromatic Aberrations", "Immersive Video", "VR Chromatic Aberrations", F::Ball, 4,
         {percent(5, "center_x", "Point of Interest X", 50), percent(6, "center_y", "Point of Interest Y", 50), plain(0, "red", "Chromatic Aberrations Red", 1, -20, 20), plain(1, "green", "Chromatic Aberrations Green", 0, -20, 20),
          plain(2, "blue", "Chromatic Aberrations Blue", -1, -20, 20), percent(4, "falloff", "Falloff Distance", 60)}},
        {"fx.vr.color_gradients", "VR Color Gradients", "Immersive Video", "VR Color Gradients", F::Ball, 5,
         {percent(5, "center_x", "Point X", 50), percent(6, "center_y", "Point Y", 25), colour(blue, 8, "color_1", "Color 1"), colour(warm, 11, "color_2", "Color 2"), percent(1, "opacity", "Gradient Opacity", 50), tick(2, "add", "Add to the Picture", false)}},
        {"fx.vr.digital_glitch", "VR Digital Glitch", "Immersive Video", "VR Digital Glitch", F::Ball, 6,
         {percent(0, "amplitude", "Master Amplitude", 50), percent(1, "complexity", "Distortion Complexity", 40), plain(2, "blocks", "Blocks", 24, 1, 200), percent(3, "colors", "Color Distortion", 50, 0, 200), tick(4, "moves", "Changes With Time", true), seed()}, 0, 0, true},
        {"fx.vr.fractal_noise", "VR Fractal Noise", "Immersive Video", "VR Fractal Noise", F::Ball, 7,
         {plain(0, "scale", "Scale", 5, 0.1f, 50), percent(1, "contrast", "Contrast", 60, 0, 400), percent(2, "brightness", "Brightness", 0, -100, 100), percent(3, "speed", "Speed", 10, 0, 500), percent(4, "opacity", "Opacity", 100), seed()}, 0, 0, true},
        {"fx.vr.rotate_sphere", "VR Rotate Sphere", "Immersive Video", "VR Rotate Sphere", F::Ball, 8, {angle(0, 0, "tilt", "Tilt (X axis)"), angle(1, 0, "pan", "Pan (Y axis)"), angle(2, 0, "roll", "Roll (Z axis)")}},
        {"fx.vr.plane_to_sphere", "VR Plane to Sphere", "Immersive Video", "VR Plane to Sphere", F::Ball, 9, {plain(0, "scale", "Scale (degrees)", 90, 1, 170), angle(1, 0, "tilt", "Tilt"), angle(2, 0, "pan", "Pan"), angle(3, 0, "roll", "Roll"), pixels(4, "feather", "Feather", 0, 500)}},
        {"fx.vr.projection", "VR Projection", "Immersive Video", "VR Projection", F::Ball, 10, {plain(0, "field_of_view", "Field of View", 90, 1, 170), angle(1, 0, "tilt", "Tilt"), angle(2, 0, "pan", "Pan"), angle(3, 0, "roll", "Roll")}},
    };
    return all;
}

class PictureEffect final : public Node {
public:
    explicit PictureEffect(const Entry& e) : Node(e.type, 1), m_entry(e) {
        for (const Setting& s : e.settings) {
            if (s.kind == S::Bool) addBool(s.key, s.label, s.def > 0.5f);
            else if (s.kind == S::Colour) addColor(s.key, s.label, s.colour).coded = true;
            else if (s.kind == S::Choice) addChoice(s.key, s.label, s.choices, int(s.def));
            else addFloat(s.key, s.label, s.def, s.least, s.most).unit = s.kind == S::Percent ? "%" : s.kind == S::Plain && s.least == -360 ? "°" : "";
        }
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (in.empty() || !in[0] || in[0]->empty()) return nullptr;
        const Image& src = *in[0];
        const int w = src.width(), h = src.height();
        const Numbers n = numbers(ctx, w, h);
        Image soft;
        if (const float r = softness(n); r > 0.05f) soft = ops::gaussianBlur(src, r);
        const float *pa = src.data(), *pb = soft.empty() ? pa : soft.data();
        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        float* to = out->data();
        JobSystem::instance().parallelFor(0, static_cast<std::size_t>(h), 4, [&](std::size_t y0, std::size_t y1) {
            Kernel k(n, pa, pb);  // the shared lines know no const, so each run has its own
            for (std::size_t y = y0; y < y1; ++y) {
                float* o = to + y * static_cast<std::size_t>(w) * 4;
                for (int x = 0; x < w; ++x, o += 4) {
                    const vec2 u((static_cast<float>(x) + 0.5f) / k.W, (static_cast<float>(y) + 0.5f) / k.H);
                    const vec4 c = m_entry.family == F::Blur ? k.blurs(n.mode, u, n.t) : m_entry.family == F::Light ? k.lights(n.mode, u, n.t) : m_entry.family == F::Shape ? k.shapes(n.mode, u, n.t) : k.balls(n.mode, u, n.t);
                    o[0] = c.x;
                    o[1] = c.y;
                    o[2] = c.z;
                    o[3] = c.w;
                }
            }
        });
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (in.empty() || !in[0]) return nullptr;
        const int w = in[0]->width(), h = in[0]->height();
        const Numbers n = numbers(ctx, w, h);
        gpu::TexturePtr soft;
        if (const float r = softness(n); r > 0.05f) soft = dev.gaussianBlur(*in[0], r);
        auto out = dev.create(w, h);
        static constexpr const char* kKernels[] = {"fx_blur", "fx_light", "fx_shape", "fx_ball"};
        dev.dispatch({kKernels[static_cast<std::size_t>(m_entry.family)], {out.get(), in[0], soft ? soft.get() : in[0]}, &n, sizeof n, {}, (w + 15) / 16, (h + 15) / 16});
        return out;
    }

private:
    float softness(const Numbers& n) const { return m_entry.softer * n.p[static_cast<std::size_t>(m_entry.softFrom)]; }
    Numbers numbers(const RenderContext& ctx, int w, int h) const {
        Numbers n;
        n.w = w;
        n.h = h;
        n.mode = m_entry.mode;
        n.t = m_entry.moves ? static_cast<float>(ctx.time.toDouble()) : 0;
        for (const Setting& s : m_entry.settings) {
            const auto slot = static_cast<std::size_t>(s.slot);
            if (s.kind == S::Colour) {
                const Color c = getColor(s.key, ctx.time);
                n.p[slot] = srgbToLinear(c.r);
                n.p[slot + 1] = srgbToLinear(c.g);
                n.p[slot + 2] = srgbToLinear(c.b);
            } else if (s.kind == S::Seed) {
                n.seed = static_cast<int>(getFloat(s.key, ctx.time));
            } else {
                const float v = getFloat(s.key, ctx.time);
                n.p[slot] = s.kind == S::Percent ? v / 100.0f : s.kind == S::Pixels ? v * ctx.quality : v;
            }
        }
        return n;
    }
    const Entry& m_entry;
};

}  // namespace picture

void registerPictureEffects(NodeRegistry& r) {
    for (const picture::Entry& e : picture::table())
        r.add(e.type, e.name, e.category, [&e] { return std::make_shared<picture::PictureEffect>(e); }, e.match);
}

}  // namespace qd
