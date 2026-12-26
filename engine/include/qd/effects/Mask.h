#pragma once
// Draft Core engine - masks on an effect: where in the picture it works.
//
// Any effect may carry a list of masks. Each says how much of every pixel is chosen; they join in order (added, taken
// away, or only where both agree), and the effect's result is shown as far as the choice goes. A mask is an outline -
// an ellipse, a rectangle, a drawn path, the edge of an object - that may move over time, or a colour or a brightness
// of the picture itself, which follows what it found without being tracked.
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "qd/anim/Keyframes.h"
#include "qd/color/Grade.h"
#include "qd/core/Id.h"
#include "qd/image/Image.h"

namespace qd::gpu { class Device; class Texture; using TexturePtr = std::shared_ptr<Texture>; }

namespace qd::mask {

// A point of an outline and the two handles that bend the lines beside it, as distances from it. In the picture's own
// pixels, from its top left corner.
struct Knot {
    Vec2 at, in, out;
};
struct Shape {
    std::vector<std::vector<Knot>> outlines;  // each closed by itself; an outline inside another is a hole
};
Shape ellipse(Vec2 centre, Vec2 radius);
Shape rectangle(Vec2 centre, Vec2 half);
std::string shapeText(const Shape& s);  // "x,y,inx,iny,outx,outy;x,y;...|next outline"
Shape shapeFrom(std::string_view text);  // nothing from a broken text
Shape moved(const Shape& s, const std::array<double, 6>& m);  // x' = m0 x + m1 y + m2, y' = m3 x + m4 y + m5

enum class Kind { Ellipse, Rectangle, Pen, Object, Hsl, Luma };
enum class Blend { Add, Subtract, Intersect };

struct Mask {
    ObjectId id = generateId();
    Kind kind = Kind::Ellipse;
    std::string name;
    bool enabled = true, inverted = false;
    Blend blend = Blend::Add;
    AnimatedProperty<Shape> shape;
    AnimatedProperty<float> feather{0.f}, expansion{0.f}, opacity{100.f};  // pixels, pixels, percent
    grade::Key key;                            // Hsl and Luma
    // The edge of a drawn mask or an object, Smooth as it is, or made harder: an S-curve (contrast, middle) or Levels.
    enum class Edge { Smooth, SCurve, Levels } edge = Edge::Smooth;
    float edgeContrast = 50, edgeMiddle = 50, edgeBlack = 0, edgeWhite = 100, edgeGamma = 1;
    float blur = 0, cleanBlack = 0, cleanWhite = 100;  // Hsl and Luma: the choice softened (pixels), and its ends cut off

    bool drawn() const { return kind != Kind::Hsl && kind != Kind::Luma; }
    void shiftKeyframes(Time by);
    void moveKeyframes(const std::function<Time(Time)>& to);
    Json toJson() const;
    static Mask fromJson(const Json& j);
};

// How much of each pixel an outline chooses, 0..1, w x h numbers. offset: where the picture starts inside the plane.
std::shared_ptr<const std::vector<float>> coverage(const Shape& s, int w, int h, float quality, float feather, float expansion, Vec2 offset = {});

// The whole choice of a list. `picture` is what the effect was given.
std::vector<float> choice(std::span<const Mask> masks, Time t, float quality, const Image& picture, Vec2 offset = {});
bool any(std::span<const Mask> masks);

// before, with the effect's result where the masks choose. Both of one size.
ImagePtr apply(std::span<const Mask> masks, Time t, float quality, const Image& before, const Image& after, Vec2 offset = {});
gpu::TexturePtr apply(gpu::Device& dev, std::span<const Mask> masks, Time t, float quality, gpu::Texture& before, gpu::Texture& after, Vec2 offset = {});

// Two outlines with the same points turn into one another; any others change at the keyframe.
Shape lerpValue(const Shape& a, const Shape& b, float t);
Json valueToJson(const Shape& v);
void valueFromJson(const Json& j, Shape& out);

}  // namespace qd::mask
