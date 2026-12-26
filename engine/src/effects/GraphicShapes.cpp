// Draft Core engine (EffectDraft Suite) - a layer of a graphic that is a shape: a rectangle, an ellipse, a polygon, a star or
// an outline drawn with the pen, filled with a colour or on the way between two, with a line round it and a shadow, over
// the layers below or as the opening they are seen through.
#include <algorithm>
#include <cmath>
#include <mutex>
#include <vector>

#include "qd/effects/Mask.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"

namespace qd {
namespace {
constexpr float kRound = 0.5522847498f;  // how long a handle has to be for a quarter of a circle

class ShapeNode final : public Node {
public:
    ShapeNode() : Node("shape.draw", 1) {
        addChoice("kind", "Shape", {"Rectangle", "Ellipse", "Polygon", "Star", "Path"}, 0);
        addVec2("position", "Position", {960, 540});  // of its middle
        addVec2("size", "Size", {480, 270});
        addFloat("rotation", "Rotation", 0, -360, 360);
        addFloat("opacity", "Opacity", 1, 0, 1);
        addFloat("radius", "Corner Radius", 0, 0, 2000);
        addFloat("sides", "Sides", 5, 3, 60);
        addFloat("inner", "Inner Radius", 50, 1, 100);
        addChoice("fill_type", "Fill Type", {"Solid", "Linear Gradient", "Radial Gradient"}, 0);
        addColor("fill", "Fill", {0.87f, 0.37f, 0.07f, 1});
        addColor("fill_2", "Second Fill Color", {1, 1, 1, 1});
        addFloat("fill_angle", "Gradient Angle", 90, -360, 360);
        addFloat("stroke_width", "Stroke Width", 0, 0, 200);
        addColor("stroke", "Stroke", {1, 1, 1, 1});
        addChoice("stroke_position", "Stroke Position", {"Outer", "Center", "Inner"}, 0);
        addColor("shadow", "Shadow", {0, 0, 0, 0});
        addVec2("shadow_offset", "Shadow Offset", {6, 6});
        addFloat("shadow_blur", "Shadow Blur", 12, 0, 200);
        addBool("mask", "Mask with Shape", false);
        addBool("invert", "Invert", false);
        addString("picture", "Picture", "");  // a file that fills it instead of a colour
        addString("path", "Path", "");  // of a Path: an outline, from its middle, in pixels
        addString("pin_to", "Pin To", "");  // another layer's id, or "frame"; what its edges were then:
        addFloat("pin_edges", "Pinned Edges", 0, 0, 15);
        addVec2("pin_from", "Pinned From", {0, 0});
        addVec2("pin_upto", "Pinned Up To", {0, 0});
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        auto out = in[0] ? std::make_shared<Image>(*in[0]) : std::make_shared<Image>(ctx.outWidth(), ctx.outHeight());
        const Time t = ctx.time;
        const int w = out->width(), h = out->height();
        const auto shape = outline(ctx);
        if (shape.outlines.empty()) return out;
        const float opacity = std::clamp(getFloat("opacity", t), 0.0f, 1.0f), q = ctx.quality;
        const auto body = mask::coverage(shape, w, h, q, 0, 0);
        if (getFloat("mask", t) > 0.5f) {
            const bool invert = getFloat("invert", t) > 0.5f;
            float* d = out->data();
            for (const float c : *body) {
                const float k = 1 - opacity + opacity * (invert ? 1 - c : c);
                for (int i = 0; i < 4; ++i) *d++ *= k;
            }
            return out;
        }
        if (const Color dark = getColor("shadow", t); dark.a > 0) {
            const Vec2 by = getVec2("shadow_offset", t);
            const auto soft = mask::coverage(mask::moved(shape, {1, 0, by.x, 0, 1, by.y}), w, h, q, getFloat("shadow_blur", t), 0);
            lay(*out, *soft, opacity, [&](size_t) { return dark; });
        }
        const float line = getFloat("stroke_width", t);
        const int where = std::clamp(int(std::lround(getFloat("stroke_position", t))), 0, 2);
        if (line > 0 && where == 0) {
            const Color ink = getColor("stroke", t);
            lay(*out, *mask::coverage(shape, w, h, q, 0, line), opacity, [&](size_t) { return ink; });
        }
        const int paint = std::clamp(int(std::lround(getFloat("fill_type", t))), 0, 2);
        const Color one = getColor("fill", t), two = getColor("fill_2", t);
        const auto [middle, size] = placed(ctx);
        const Vec2 mid = middle * q, half = size * (q * 0.5f);
        const float turn = (getFloat("fill_angle", t) + getFloat("rotation", t)) * 3.14159265f / 180, ux = std::cos(turn), uy = std::sin(turn);
        const float reach = std::max(1.0f, paint == 2 ? std::max(half.x, half.y) : std::abs(ux) * half.x + std::abs(uy) * half.y);
        if (const ConstImagePtr face = picture()) {
            const float a = getFloat("rotation", t) * 3.14159265f / 180, cs = std::cos(a), sn = std::sin(a);
            const float pw = float(face->width()), ph = float(face->height());
            lay(*out, *body, opacity, [&](size_t i) {
                const float x = float(i % size_t(w)) + 0.5f - mid.x, y = float(i / size_t(w)) + 0.5f - mid.y;
                const float u = ((x * cs + y * sn) / std::max(half.x, 0.5f) * 0.5f + 0.5f) * pw - 0.5f, v = ((y * cs - x * sn) / std::max(half.y, 0.5f) * 0.5f + 0.5f) * ph - 0.5f;
                const int x0 = int(std::floor(u)), y0 = int(std::floor(v));
                const float fx = u - float(x0), fy = v - float(y0);
                Color c(0, 0, 0, 0);
                for (int k = 0; k < 4; ++k) {
                    const Color p = face->pixel(std::clamp(x0 + k % 2, 0, face->width() - 1), std::clamp(y0 + k / 2, 0, face->height() - 1));
                    const float weight = (k % 2 ? fx : 1 - fx) * (k / 2 ? fy : 1 - fy);
                    c.r += p.r * weight, c.g += p.g * weight, c.b += p.b * weight, c.a += p.a * weight;
                }
                if (c.a > 1e-6f) c.r /= c.a, c.g /= c.a, c.b /= c.a;
                return c;
            });
        } else lay(*out, *body, opacity, [&](size_t i) {
            if (paint == 0) return one;
            const float x = float(i % size_t(w)) + 0.5f - mid.x, y = float(i / size_t(w)) + 0.5f - mid.y;
            const float k = std::clamp(paint == 2 ? std::hypot(x, y) / reach : (x * ux + y * uy) / reach * 0.5f + 0.5f, 0.0f, 1.0f);
            return Color(one.r + (two.r - one.r) * k, one.g + (two.g - one.g) * k, one.b + (two.b - one.b) * k, one.a + (two.a - one.a) * k);
        });
        if (line > 0 && where > 0) {
            const Color ink = getColor("stroke", t);
            std::vector<float> ring = *mask::coverage(shape, w, h, q, 0, where == 1 ? line / 2 : 0);
            const auto inside = mask::coverage(shape, w, h, q, 0, where == 1 ? -line / 2 : -line);
            for (size_t i = 0; i < ring.size(); ++i) ring[i] = std::max(0.0f, ring[i] - (*inside)[i]);
            lay(*out, ring, opacity, [&](size_t) { return ink; });
        }
        return out;
    }

    std::optional<std::array<float, 4>> drawnBox(const RenderContext& ctx) override {
        std::array<float, 4> box{1e30f, 1e30f, -1e30f, -1e30f};
        for (const auto& line : outline(ctx).outlines)
            for (const auto& k : line) box = {std::min(box[0], k.at.x), std::min(box[1], k.at.y), std::max(box[2], k.at.x), std::max(box[3], k.at.y)};
        if (box[2] < box[0]) return std::nullopt;
        for (float& v : box) v *= ctx.quality;
        return box;
    }

private:
    // The file's picture, read once; made no larger than it is drawn, so that a small one is not taken from every pixel of a
    // photograph again and again.
    ConstImagePtr picture() {
        const std::string path = getString("picture");
        if (path.empty()) return nullptr;
        const std::lock_guard lock(m_lock);
        if (m_from != path) {
            m_from = path;
            m_picture = nullptr;
            if (auto reader = openMediaReader(path); reader && reader.value()->info().hasVideo)
                if (auto got = reader.value()->videoFrameAt(Time{}, 1920, 1080)) m_picture = got.value();
        }
        return m_picture;
    }
    std::mutex m_lock;
    std::string m_from;
    ConstImagePtr m_picture;

    template <typename F>
    static void lay(Image& to, const std::vector<float>& cover, float opacity, F colour) {
        float* d = to.data();
        for (size_t i = 0; i < cover.size(); ++i, d += 4) {
            if (cover[i] <= 0) continue;
            const Color c = colour(i);
            const float a = c.a * cover[i] * opacity, k = 1 - a;
            d[0] = c.r * a + d[0] * k, d[1] = c.g * a + d[1] * k, d[2] = c.b * a + d[2] * k, d[3] = a + d[3] * k;
        }
    }

    // In the frame's own pixels.
    struct Place { Vec2 middle, size; };
    Place placed(const RenderContext& ctx) const {
        const auto& by = ctx.pinned;
        const Vec2 size = getVec2("size", ctx.time) + Vec2{by[2] - by[0], by[3] - by[1]};
        return {getVec2("position", ctx.time) + Vec2{by[0] + by[2], by[1] + by[3]} * 0.5f, {std::max(size.x, 0.0f), std::max(size.y, 0.0f)}};
    }

    mask::Shape outline(const RenderContext& ctx) const {
        const Time t = ctx.time;
        const auto [mid, size] = placed(ctx);
        const Vec2 half = size * 0.5f;
        const float turn = getFloat("rotation", t) * 3.14159265f / 180, c = std::cos(turn), s = std::sin(turn);
        mask::Shape made;
        switch (std::clamp(int(std::lround(getFloat("kind", t))), 0, 4)) {
        case 1: made = mask::ellipse({0, 0}, half); break;
        case 2:
        case 3: {
            const bool star = getFloat("kind", t) > 2.5f;
            const int n = std::clamp(int(std::lround(getFloat("sides", t))), 3, 60) * (star ? 2 : 1);
            const float in = std::clamp(getFloat("inner", t) / 100, 0.01f, 1.0f);
            std::vector<mask::Knot> line;
            for (int i = 0; i < n; ++i) {
                const float a = 2 * 3.14159265f * float(i) / float(n) - 3.14159265f / 2, k = star && i % 2 ? in : 1;
                line.push_back({{std::cos(a) * half.x * k, std::sin(a) * half.y * k}, {}, {}});
            }
            made.outlines.push_back(std::move(line));
            break;
        }
        case 4: {
            made = mask::shapeFrom(getString("path"));
            // It was drawn at its size; pulled larger or smaller, it goes along.
            float w = 0, h = 0;
            for (const auto& line : made.outlines)
                for (const auto& k : line) w = std::max(w, std::abs(k.at.x)), h = std::max(h, std::abs(k.at.y));
            if (w > 0 && h > 0) made = mask::moved(made, {half.x / w, 0, 0, 0, half.y / h, 0});
            break;
        }
        default: {
            const float r = std::clamp(getFloat("radius", t), 0.0f, std::max(0.0f, std::min(std::abs(half.x), std::abs(half.y))));
            if (r <= 0) {
                made = mask::rectangle({0, 0}, half);
                break;
            }
            const float x = half.x, y = half.y, k = r * kRound;
            made.outlines.push_back({{{-x + r, -y}, {-k, 0}, {}}, {{x - r, -y}, {}, {k, 0}}, {{x, -y + r}, {0, -k}, {}}, {{x, y - r}, {}, {0, k}},
                                     {{x - r, y}, {k, 0}, {}}, {{-x + r, y}, {}, {-k, 0}}, {{-x, y - r}, {0, k}, {}}, {{-x, -y + r}, {}, {0, -k}}});
        }
        }
        return mask::moved(made, {c, -s, mid.x, s, c, mid.y});
    }
};
}  // namespace

void registerGraphicShapes(NodeRegistry& r) {
    r.add("shape.draw", "Shape", "Shape", [] { return std::make_shared<ShapeNode>(); }, "", "generator");
}
}  // namespace qd
