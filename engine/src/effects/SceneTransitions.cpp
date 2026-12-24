// Draft Core engine (EffectDraft Suite) - the transitions of engine/shaders/tr_wipe, tr_move and tr_light. Those files are
// included here as they are, inside a struct in which vec2, vec3 and vec4 behave as GLSL's do, so the processor and the
// graphics card run the same lines. What is in this file is the table: each transition's name, its family and its numbers.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "qd/core/JobSystem.h"
#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"

namespace qd {
namespace scene {

// ---------------------------------------------------------------- as much of GLSL as the transitions are written in
using uint = std::uint32_t;
struct vec2 {
    float x = 0, y = 0;
    vec2() = default;
    explicit vec2(float v) : x(v), y(v) {}
    vec2(float a, float b) : x(a), y(b) {}
};
struct vec3 {
    float x = 0, y = 0, z = 0;
    vec3() = default;
    explicit vec3(float v) : x(v), y(v), z(v) {}
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
};
struct vec4 {
    float x = 0, y = 0, z = 0, w = 0;
    vec4() = default;
    explicit vec4(float v) : x(v), y(v), z(v), w(v) {}
    vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    vec4(vec3 v, float d) : x(v.x), y(v.y), z(v.z), w(d) {}
};
inline vec2 operator+(vec2 a, vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline vec2 operator-(vec2 a, vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline vec2 operator*(vec2 a, float k) { return {a.x * k, a.y * k}; }
inline vec2 operator/(vec2 a, float k) { return {a.x / k, a.y / k}; }
inline vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline vec3 operator-(vec3 a, vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline vec3 operator*(vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline vec3 operator/(vec3 a, float k) { return {a.x / k, a.y / k, a.z / k}; }
inline vec4 operator+(vec4 a, vec4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline vec4 operator*(vec4 a, float k) { return {a.x * k, a.y * k, a.z * k, a.w * k}; }
inline vec4 operator/(vec4 a, float k) { return {a.x / k, a.y / k, a.z / k, a.w / k}; }
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline vec3 cross(vec3 a, vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(vec2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
inline vec3 normalize(vec3 a) { return a / std::sqrt(dot(a, a)); }
inline float sin(float v) { return std::sin(v); }
inline float cos(float v) { return std::cos(v); }
inline float tan(float v) { return std::tan(v); }
inline float asin(float v) { return std::asin(v); }
inline float acos(float v) { return std::acos(v); }
inline float atan(float y, float x) { return std::atan2(y, x); }
inline float exp(float v) { return std::exp(v); }
inline float pow(float a, float b) { return std::pow(a, b); }
inline float sqrt(float v) { return std::sqrt(v); }
inline float floor(float v) { return std::floor(v); }
inline float fract(float v) { return v - std::floor(v); }
inline float abs(float v) { return std::fabs(v); }
inline float min(float a, float b) { return b < a ? b : a; }
inline float max(float a, float b) { return a < b ? b : a; }
inline int min(int a, int b) { return b < a ? b : a; }
inline int max(int a, int b) { return a < b ? b : a; }
inline float clamp(float v, float a, float b) { return min(max(v, a), b); }
inline int clamp(int v, int a, int b) { return min(max(v, a), b); }
inline float mix(float a, float b, float k) { return a + (b - a) * k; }
inline vec3 mix(vec3 a, vec3 b, float k) { return a + (b - a) * k; }
inline vec4 mix(vec4 a, vec4 b, float k) { return {mix(a.x, b.x, k), mix(a.y, b.y, k), mix(a.z, b.z, k), mix(a.w, b.w, k)}; }

struct Numbers {
    int w = 0, h = 0, mode = 0, seed = 0;
    float t = 0;
    std::array<float, 12> p{};
};

// One transition at work on two pictures of w x h.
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
#include "../../shaders/tr_wipe.glsl"
#include "../../shaders/tr_move.glsl"
#include "../../shaders/tr_light.glsl"
#undef P
#undef SEED
#undef OUT2
};

// ---------------------------------------------------------------- the table
enum class Family { Wipe, Move, Light };
struct Setting {
    enum Kind { Percent, Plain, Bool, Shape, Colour, Seed } kind;
    int slot;
    const char* key;
    const char* label;
    float def, least, most;
    Color colour{};
};
struct Entry {
    const char* type;
    const char* name;
    const char* category;
    const char* match;  // the name another program gives it, for projects that come in
    Family family;
    int mode;
    std::vector<Setting> settings;
};

using S = Setting;
S angle(float def) { return {S::Plain, 0, "angle", "Direction", def, -360, 360, {}}; }
S soft(float def) { return {S::Percent, 1, "softness", "Edge Softness", def, 0, 100, {}}; }
S amount(float def, const char* label = "Amount") { return {S::Percent, 1, "amount", label, def, 0, 100, {}}; }
S strength(float def, const char* label) { return {S::Percent, 6, "strength", label, def, 0, 100, {}}; }
S count(float def, float least, float most, const char* label) { return {S::Plain, 2, "count", label, def, least, most, {}}; }
S reverse() { return {S::Bool, 5, "invert", "Reverse", 0, 0, 1, {}}; }
S shape() { return {S::Shape, 7, "shape", "Shape", 0, 0, 3, {}}; }
S seed() { return {S::Seed, 0, "seed", "Random Seed", 0, 0, 1000, {}}; }
S colour(Color c, const char* label = "Colour") { return {S::Colour, 8, "color", label, 0, 0, 0, c}; }
S blur(float def) { return strength(def, "Motion Blur"); }
S bounce(float def) { return {S::Percent, 3, "bounce", "Bounce", def, 0, 100, {}}; }
#define CENTRE S{S::Percent, 3, "center_x", "Center X", 50, 0, 100, {}}, S{S::Percent, 4, "center_y", "Center Y", 50, 0, 100, {}}

const std::vector<Entry>& table() {
    static const Color black{0, 0, 0, 1}, white{1, 1, 1, 1}, paper{0.92f, 0.9f, 0.86f, 1}, warm{1, 0.72f, 0.42f, 1}, fire{1, 0.42f, 0.1f, 1};
    using F = Family;
    static const std::vector<Entry> all{
        // Animation
        {"transition.block_motion", "Block Motion", "Animation", "Cube Spin", F::Move, 0, {angle(0), amount(70, "Lighting"), colour(black, "Background")}},
        {"transition.flip_motion", "Flip Motion", "Animation", "Flip Over", F::Move, 1, {angle(0), amount(70, "Lighting"), colour(black, "Background")}},
        {"transition.fold_motion", "Fold Motion", "Animation", "Fold Up", F::Move, 4, {angle(0), amount(70, "Lighting")}},
        {"transition.pop_motion", "Pop Motion", "Animation", "Pop Motion", F::Move, 9, {bounce(50)}},
        {"transition.pull_motion", "Pull Motion", "Animation", "Pull Motion", F::Move, 8, {amount(50)}},
        {"transition.spin_motion", "Spin Motion", "Animation", "Spin Motion", F::Move, 10, {angle(0), amount(40, "Zoom"), blur(60)}},
        {"transition.spring_motion", "Spring Motion", "Animation", "Spring Motion", F::Move, 11, {angle(0), bounce(60), colour(black, "Background")}},
        {"transition.travel_motion", "Travel Motion", "Animation", "Travel Motion", F::Move, 12, {angle(0), amount(50, "Zoom"), colour(black, "Background")}},
        // Dissolve
        {"transition.non_additive_dissolve", "Non-Additive Dissolve", "Dissolve", "Non-Additive Dissolve", F::Light, 26, {}},
        {"transition.blur_dissolve", "Blur Dissolve", "Dissolve", "Blur Dissolve", F::Light, 0, {amount(50)}},
        {"transition.burn_alpha", "Burn Alpha", "Dissolve", "Burn Alpha", F::Wipe, 26, {soft(2), count(3, 1, 20, "Detail"), reverse(), colour(fire), seed()}},
        {"transition.dip_color", "Dip to Color", "Dissolve", "Dip to Color", F::Light, 32, {amount(0, "Blur"), colour(warm)}},
        {"transition.luma_fade", "Luma Fade", "Dissolve", "Gradient Wipe", F::Wipe, 20, {soft(30), reverse()}},
        {"transition.mosaic", "Mosaic", "Dissolve", "Mosaic", F::Light, 25, {amount(50)}},
        // Grunge & Distort
        {"transition.chaos", "Chaos", "Grunge & Distort", "Chaos", F::Light, 15, {amount(60), count(12, 2, 60, "Pieces"), seed()}},
        {"transition.earthquake", "Earthquake", "Grunge & Distort", "Earthquake", F::Light, 16, {amount(60), seed()}},
        {"transition.flicker", "Flicker", "Grunge & Distort", "Flicker", F::Light, 17, {amount(70), colour(white), seed()}},
        {"transition.glass", "Glass", "Grunge & Distort", "Glass", F::Light, 18, {angle(0), amount(60), count(8, 1, 40, "Blocks")}},
        {"transition.glitch", "Glitch", "Grunge & Distort", "Glitch", F::Light, 19, {amount(60), seed()}},
        {"transition.grunge", "Grunge", "Grunge & Distort", "Grunge", F::Light, 20, {amount(70), seed()}},
        {"transition.kaleidoscope", "Kaleidoscope", "Grunge & Distort", "Kaleidoscope", F::Light, 21, {amount(80), count(6, 3, 24, "Mirrors"), CENTRE}},
        {"transition.liquid_distortion", "Liquid Distortion", "Grunge & Distort", "Liquid Distortion", F::Light, 22, {amount(60), count(3, 1, 12, "Detail"), seed()}},
        {"transition.tv_power", "TV Power", "Grunge & Distort", "TV Power", F::Light, 23, {amount(80, "Brightness")}},
        {"transition.vhs_damage", "VHS Damage", "Grunge & Distort", "VHS Damage", F::Light, 24, {amount(70), seed()}},
        // Immersive Video
        {"transition.vr_chroma_leaks", "VR Chroma Leaks", "Immersive Video", "VR Chroma Leaks", F::Light, 27, {amount(45), seed()}},
        {"transition.vr_gradient_wipe", "VR Gradient Wipe", "Immersive Video", "VR Gradient Wipe", F::Wipe, 20, {soft(20), reverse()}},
        {"transition.vr_iris_wipe", "VR Iris Wipe", "Immersive Video", "VR Iris Wipe", F::Wipe, 28, {soft(5), CENTRE, reverse()}},
        {"transition.vr_light_leaks", "VR Light Leaks", "Immersive Video", "VR Light Leaks", F::Light, 28, {amount(45), seed()}},
        {"transition.vr_light_rays", "VR Light Rays", "Immersive Video", "VR Light Rays", F::Light, 29, {amount(70), CENTRE, colour(white), seed()}},
        {"transition.vr_mobius_zoom", "VR Mobius Zoom", "Immersive Video", "VR Mobius Zoom", F::Light, 30, {CENTRE}},
        {"transition.vr_random_blocks", "VR Random Blocks", "Immersive Video", "VR Random Blocks", F::Wipe, 29, {soft(5), count(12, 2, 60, "Blocks"), seed()}},
        {"transition.vr_spherical_blur", "VR Spherical Blur", "Immersive Video", "VR Spherical Blur", F::Light, 31, {amount(60)}},
        // Iris
        {"transition.iris_box", "Iris Box", "Iris", "Iris Box", F::Wipe, 4, {soft(0), CENTRE, reverse()}},
        {"transition.iris_cross", "Iris Cross", "Iris", "Iris Cross", F::Wipe, 5, {soft(0), CENTRE, reverse()}},
        {"transition.iris_diamond", "Iris Diamond", "Iris", "Iris Diamond", F::Wipe, 6, {soft(0), CENTRE, reverse()}},
        // Lights & Blurs
        {"transition.burn_chroma", "Burn Chroma", "Lights & Blurs", "Burn Chroma", F::Light, 5, {angle(0), amount(70), count(3, 1, 20, "Detail"), seed()}},
        {"transition.chroma_leaks", "Chroma Leaks", "Lights & Blurs", "Chroma Leaks", F::Light, 6, {amount(55), seed()}},
        {"transition.directional_blur", "Directional Blur", "Lights & Blurs", "Directional Blur", F::Light, 2, {angle(0), amount(60)}},
        {"transition.flare", "Flare", "Lights & Blurs", "Flare", F::Light, 8, {amount(70), colour(warm)}},
        {"transition.flash", "Flash", "Lights & Blurs", "Flash", F::Light, 9, {amount(80), colour(white)}},
        {"transition.glow", "Glow", "Lights & Blurs", "Glow", F::Light, 10, {amount(70)}},
        {"transition.lens_blur", "Lens Blur", "Lights & Blurs", "Lens Blur", F::Light, 1, {amount(50)}},
        {"transition.light_leak", "Light Leak", "Lights & Blurs", "Light Leak", F::Light, 7, {amount(70), seed()}},
        {"transition.light_sweep", "Light Sweep", "Lights & Blurs", "Light Sweep", F::Light, 11, {angle(20), amount(70), colour(warm)}},
        {"transition.phosphor", "Phosphor", "Lights & Blurs", "Phosphor", F::Light, 12, {amount(80), colour(Color(0.35f, 1, 0.55f, 1))}},
        {"transition.radial_blur", "Radial Blur", "Lights & Blurs", "Radial Blur", F::Light, 3, {amount(60), CENTRE}},
        {"transition.ray", "Ray", "Lights & Blurs", "Ray", F::Light, 13, {amount(70), count(24, 2, 80, "Rays"), CENTRE, colour(warm), seed()}},
        {"transition.solarize", "Solarize", "Lights & Blurs", "Solarize", F::Light, 14, {amount(100)}},
        {"transition.stripe", "Stripe", "Lights & Blurs", "Stripe", F::Wipe, 25, {angle(30), soft(2), count(8, 1, 40, "Stripes"), strength(30, "Glow"), colour(warm)}},
        {"transition.zoom_blur", "Zoom Blur", "Lights & Blurs", "Zoom Blur", F::Light, 4, {amount(60), CENTRE}},
        // Slide
        {"transition.roll_3d", "3D Roll", "Slide", "3D Roll", F::Move, 28, {angle(90), amount(70, "Lighting"), colour(black, "Background")}},
        {"transition.band_slide", "Band Slide", "Slide", "Band Slide", F::Move, 15, {angle(0), count(7, 1, 40, "Bands")}},
        {"transition.center_split", "Center Split", "Slide", "Center Split", F::Move, 14, {}},
        {"transition.film_roll", "Film Roll", "Slide", "Film Roll", F::Move, 19, {angle(90), count(4, 1, 20, "Frames")}},
        {"transition.roll", "Roll", "Slide", "Roll", F::Move, 18, {angle(90), amount(80, "Curve")}},
        {"transition.split", "Split", "Slide", "Split", F::Move, 13, {angle(0)}},
        {"transition.stretch", "Stretch", "Slide", "Stretch", F::Move, 17, {angle(0), amount(60)}},
        {"transition.whip", "Whip", "Slide", "Whip", F::Move, 16, {angle(0), count(1, 1, 6, "Turns"), blur(70)}},
        // Smart Tools
        {"transition.motion_camera", "Motion Camera", "Smart Tools", "Motion Camera", F::Move, 24,
         {angle(0), amount(50, "Zoom"), S{S::Percent, 3, "turn", "Turn", 30, 0, 100, {}}, blur(60)}},
        {"transition.shape_dissolve", "Shape Dissolve", "Smart Tools", "Shape Dissolve", F::Wipe, 23, {angle(0), soft(3), count(9, 1, 60, "Rows"), shape(), reverse()}},
        {"transition.shape_flow", "Shape Flow", "Smart Tools", "Shape Flow", F::Wipe, 24, {angle(0), CENTRE, shape(), colour(warm)}},
        // Transformers
        {"transition.spin_3d", "3D Spin", "Transformers", "3D Spin", F::Move, 2, {angle(0), amount(50, "Distance"), count(1, 1, 6, "Turns"), colour(black, "Background")}},
        {"transition.spinback_3d", "3D Spinback", "Transformers", "3D Spinback", F::Move, 3, {angle(0), amount(70, "Lighting"), colour(black, "Background")}},
        {"transition.frame", "Frame", "Transformers", "Frame", F::Move, 21, {angle(0), amount(50, "Border"), colour(white, "Border Colour")}},
        {"transition.louver", "Louver", "Transformers", "Venetian Blinds", F::Wipe, 12, {angle(90), soft(0), count(8, 1, 60, "Blinds"), reverse()}},
        {"transition.mirror", "Mirror", "Transformers", "Mirror", F::Move, 22, {angle(0), blur(50)}},
        {"transition.page_peel", "Page Peel", "Transformers", "Page Peel", F::Move, 5, {angle(35), amount(40, "Curl"), colour(paper, "Back of the Page")}},
        {"transition.page_turn", "Page Turn", "Transformers", "Page Turn", F::Move, 6, {angle(35), amount(40, "Curl")}},
        {"transition.slice", "Slice", "Transformers", "Slice", F::Move, 20, {angle(0), count(8, 1, 60, "Slices"), S{S::Bool, 5, "alternate", "Alternate Sides", 1, 0, 1, {}}}},
        {"transition.wave", "Wave", "Transformers", "Wave", F::Move, 23, {angle(0), amount(50), count(3, 1, 20, "Waves")}},
        // Wipe
        {"transition.band_wipe", "Band Wipe", "Wipe", "Band Wipe", F::Wipe, 9, {angle(0), soft(0), count(7, 1, 40, "Bands"), reverse()}},
        {"transition.checker_wipe", "Checker Wipe", "Wipe", "Checker Wipe", F::Wipe, 10, {soft(0), count(8, 1, 60, "Squares"), reverse()}},
        {"transition.checkerboard", "Checkerboard", "Wipe", "CheckerBoard", F::Wipe, 11, {soft(0), count(8, 1, 60, "Squares"), reverse()}},
        {"transition.clock_wipe", "Clock Wipe", "Wipe", "Clock Wipe", F::Wipe, 0, {angle(0), soft(0), CENTRE, reverse()}},
        {"transition.inset", "Inset", "Wipe", "Inset", F::Wipe, 7, {angle(0), soft(0), reverse()}},
        {"transition.linear_wipe", "Linear Wipe", "Wipe", "Linear Wipe", F::Wipe, 1, {angle(0), soft(5), reverse()}},
        {"transition.neon_wipe", "Neon Wipe", "Wipe", "Neon Wipe", F::Wipe, 21, {angle(20), soft(0), reverse(), strength(50, "Glow"), colour(Color(1, 0.2f, 0.8f, 1))}},
        {"transition.paint_splatter", "Paint Splatter", "Wipe", "Paint Splatter", F::Wipe, 19, {soft(1), count(5, 2, 30, "Drops"), seed()}},
        {"transition.panel_wipe", "Panel Wipe", "Wipe", "Panel Wipe", F::Wipe, 27, {angle(0), soft(0), count(6, 1, 30, "Panels"), strength(50, "Refraction"), reverse()}},
        {"transition.pinwheel", "Pinwheel", "Wipe", "Pinwheel", F::Wipe, 15, {angle(0), soft(0), count(8, 1, 40, "Wedges"), CENTRE, reverse()}},
        {"transition.plateau_wipe", "Plateau Wipe", "Wipe", "Plateau Wipe", F::Move, 7, {colour(black, "Background")}},
        {"transition.radial_wipe", "Radial Wipe", "Wipe", "Radial Wipe", F::Wipe, 2, {angle(0), soft(5), count(0, 0, 12, "Sides"), CENTRE, reverse()}},
        {"transition.random_blocks", "Random Blocks", "Wipe", "Random Blocks", F::Wipe, 16, {soft(0), count(12, 2, 80, "Rows"), seed()}},
        {"transition.random_wipe", "Random Wipe", "Wipe", "Random Wipe", F::Wipe, 17, {angle(90), soft(0), count(14, 2, 80, "Rows"), seed()}},
        {"transition.soft_wipe", "Soft Wipe", "Wipe", "Soft Wipe", F::Wipe, 22, {angle(0), soft(25), reverse(), strength(50, "Blur")}},
        {"transition.spiral_boxes", "Spiral Boxes", "Wipe", "Spiral Boxes", F::Wipe, 18, {soft(0), count(10, 2, 40, "Rows"), reverse()}},
        {"transition.star_wipe", "Star Wipe", "Wipe", "Star Wipe", F::Wipe, 3, {angle(0), soft(0), count(5, 3, 20, "Points"), CENTRE, reverse()}},
        {"transition.stretch_wipe", "Stretch Wipe", "Wipe", "Stretch Wipe", F::Move, 26, {angle(0), amount(60)}},
        {"transition.wedge_wipe", "Wedge Wipe", "Wipe", "Wedge Wipe", F::Wipe, 13, {soft(0), CENTRE, reverse()}},
        {"transition.zigzag_blocks", "Zig-Zag Blocks", "Wipe", "Zig-Zag Blocks", F::Wipe, 14, {soft(0), count(8, 2, 40, "Rows"), reverse()}},
    };
    return all;
}
#undef CENTRE

class SceneTransition final : public Node {
public:
    explicit SceneTransition(const Entry& e) : Node(e.type, 2), m_entry(e) {
        addFloat("progress", "Progress", 0.5f, 0, 1);
        for (const Setting& s : e.settings) {
            if (s.kind == S::Bool) addBool(s.key, s.label, s.def > 0.5f);
            else if (s.kind == S::Colour) addColor(s.key, s.label, s.colour);
            else if (s.kind == S::Shape) addChoice(s.key, s.label, {"Circle", "Square", "Diamond", "Triangle"}, 0);
            else addFloat(s.key, s.label, s.def, s.least, s.most);
        }
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const ConstImagePtr& any = in[0] ? in[0] : in[1];
        const int w = any ? any->width() : ctx.outWidth(), h = any ? any->height() : ctx.outHeight();
        const auto same = [w, h](const ConstImagePtr& i) {
            if (!i) return std::make_shared<const Image>(w, h);
            return i->width() == w && i->height() == h ? i : std::make_shared<const Image>(ops::resize(*i, w, h));
        };
        const ConstImagePtr a = same(in[0]), b = same(in[1]);
        const Numbers n = numbers(ctx.time, w, h);
        const float *pa = a->data(), *pb = b->data();
        auto out = std::make_shared<Image>(Image::uninitialized(w, h));
        float* to = out->data();
        JobSystem::instance().parallelFor(0, static_cast<std::size_t>(h), 4, [&](std::size_t y0, std::size_t y1) {
            Kernel k(n, pa, pb);  // the shared lines know no const, so each run has its own
            for (std::size_t y = y0; y < y1; ++y) {
                float* o = to + y * static_cast<std::size_t>(w) * 4;
                for (int x = 0; x < w; ++x, o += 4) {
                    const vec2 u((static_cast<float>(x) + 0.5f) / k.W, (static_cast<float>(y) + 0.5f) / k.H);
                    const vec4 c = m_entry.family == Family::Wipe ? k.wipe(n.mode, u, n.t) : m_entry.family == Family::Move ? k.move(n.mode, u, n.t) : k.light(n.mode, u, n.t);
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
        if (!in[0] || !in[1] || in[0]->width() != in[1]->width() || in[0]->height() != in[1]->height()) return nullptr;
        const int w = in[0]->width(), h = in[0]->height();
        const Numbers n = numbers(ctx.time, w, h);
        auto out = dev.create(w, h);
        dev.dispatch({m_entry.family == Family::Wipe ? "tr_wipe" : m_entry.family == Family::Move ? "tr_move" : "tr_light",
                      {out.get(), in[0], in[1]}, &n, sizeof n, {}, (w + 15) / 16, (h + 15) / 16});
        return out;
    }

private:
    Numbers numbers(Time at, int w, int h) const {
        Numbers n;
        n.w = w;
        n.h = h;
        n.mode = m_entry.mode;
        n.t = clamp01(getFloat("progress", at));
        for (const Setting& s : m_entry.settings) {
            const auto slot = static_cast<std::size_t>(s.slot);
            if (s.kind == S::Colour) {
                const Color c = getColor(s.key, at);
                n.p[slot] = srgbToLinear(c.r);
                n.p[slot + 1] = srgbToLinear(c.g);
                n.p[slot + 2] = srgbToLinear(c.b);
            } else if (s.kind == S::Seed) {
                n.seed = static_cast<int>(getFloat(s.key, at));
            } else {
                const float v = getFloat(s.key, at);
                n.p[slot] = s.kind == S::Percent ? v / 100.0f : v;
            }
        }
        return n;
    }
    const Entry& m_entry;
};

}  // namespace scene

void registerSceneTransitions(NodeRegistry& r) {
    for (const scene::Entry& e : scene::table())
        r.add(e.type, e.name, e.category, [&e] { return std::make_shared<scene::SceneTransition>(e); }, e.match, "transition");
}

}  // namespace qd
