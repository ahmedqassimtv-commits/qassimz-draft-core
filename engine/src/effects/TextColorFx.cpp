// Draft Core engine (Qassimz Draft) - text title generator and colour-space effects.
#include <cmath>
#include <sstream>

#include "qd/color/ColorManagement.h"
#include "qd/core/Log.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"
#include "qd/text/Text.h"

namespace qd {
namespace {

constexpr int kWeights[] = {300, 400, 500, 600, 700, 900};

// Title / Essential Graphics text: Arabic-first, any script, animatable.
class TextNode final : public Node {
public:
    TextNode() : Node("fx.generate.text", 1) {
        addString("text", "Text", "Qassimz Draft");
        addString("font", "Font", "Noto Sans Arabic");
        addChoice("weight", "Weight", {"Light", "Regular", "Medium", "SemiBold", "Bold", "Black"}, 1);
        addFloat("size", "Font Size", 96, 4, 600);
        addColor("fill", "Fill", {1, 1, 1, 1});
        addFloat("stroke_width", "Stroke Width", 0, 0, 60);
        addColor("stroke", "Stroke", {0, 0, 0, 1});
        addColor("shadow", "Shadow", {0, 0, 0, 0.6f});
        addVec2("shadow_offset", "Shadow Offset", {0, 0});
        addFloat("shadow_blur", "Shadow Blur", 0, 0, 100);
        addVec2("position", "Position", {960, 540});
        addFloat("scale", "Scale", 1, 0, 10);
        addFloat("rotation", "Rotation", 0, -360, 360);
        addFloat("opacity", "Opacity", 1, 0, 1);
        addChoice("align", "Alignment", {"Center", "Start", "End"}, 0);
        addChoice("direction", "Direction", {"Auto", "Right-to-Left", "Left-to-Right"}, 0);
        addFloat("max_width", "Text Box Width", 0, 0, 8000);
        addFloat("line_spacing", "Line Spacing", 1.25f, 0.5f, 4);
        addFloat("tracking", "Tracking", 0, -20, 200);
        addFloat("reveal", "Typewriter Reveal", 1, 0, 1);
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        ImagePtr out = in[0] ? std::make_shared<Image>(*in[0]) : std::make_shared<Image>(ctx.outWidth(), ctx.outHeight());
        const Time t = ctx.time;
        text::TextStyle st;
        st.text = getString("text");
        if (st.text.empty()) return out;
        st.family = getString("font");
        st.weight = kWeights[std::clamp(int(std::lround(getFloat("weight", t))), 0, 5)];
        st.size = px("size", ctx);
        st.fill = getColor("fill", t);
        st.strokeWidth = px("stroke_width", ctx);
        st.stroke = getColor("stroke", t);
        st.shadow = getColor("shadow", t);
        st.shadowOffset = pxv("shadow_offset", ctx);
        st.shadowBlur = px("shadow_blur", ctx);
        const int al = int(std::lround(getFloat("align", t)));
        st.align = al == 1 ? text::Align::Start : al == 2 ? text::Align::End : text::Align::Center;
        const int dir = int(std::lround(getFloat("direction", t)));
        st.direction = dir == 1 ? text::Direction::RTL : dir == 2 ? text::Direction::LTR : text::Direction::Auto;
        st.maxWidth = px("max_width", ctx);
        st.lineSpacing = getFloat("line_spacing", t);
        st.tracking = px("tracking", ctx);
        st.reveal = getFloat("reveal", t);

        // Re-rasterise only when the look changes (position/scale/rotation/opacity animate for free).
        std::ostringstream key;
        key << st.text << '|' << st.family << '|' << st.weight << '|' << st.size << '|' << st.fill.r << ',' << st.fill.g << ','
            << st.fill.b << ',' << st.fill.a << '|' << st.strokeWidth << '|' << st.stroke.r << ',' << st.stroke.g << ','
            << st.stroke.b << ',' << st.stroke.a << '|' << st.shadow.r << ',' << st.shadow.g << ',' << st.shadow.b << ','
            << st.shadow.a << '|' << st.shadowOffset.x << ',' << st.shadowOffset.y << '|' << st.shadowBlur << '|' << al << dir
            << '|' << st.maxWidth << '|' << st.lineSpacing << '|' << st.tracking << '|' << st.reveal;
        if (key.str() != m_key) {
            auto r = text::render(st);
            if (!r) {
                QD_WARN("text: {}", r.error().message);
                return out;
            }
            m_image = std::make_shared<Image>(std::move(r.value()));
            m_key = key.str();
        }
        const Vec2 c(m_image->width() * 0.5f, m_image->height() * 0.5f);
        const float s = getFloat("scale", t);
        const Mat3 xf = Mat3::translate(pxv("position", ctx)) * Mat3::rotate(degToRad(getFloat("rotation", t))) *
                        Mat3::scale({s, s}) * Mat3::translate(c * -1.0f);
        ops::composite(*out, *m_image, xf, getFloat("opacity", t));
        return out;
    }

private:
    std::string m_key;
    std::shared_ptr<Image> m_image;
};

std::vector<std::string> spaceNames() {
    std::vector<std::string> v;
    for (const auto& c : color::colorSpaces()) v.push_back(c.name);
    return v;
}

// Color Space Transform: camera log / HDR / wide gamut <-> display, with tone mapping.
class ColorSpaceTransformFx final : public Node {
public:
    ColorSpaceTransformFx() : Node("fx.color.cst", 1) {
        addChoice("input", "Input Color Space", spaceNames(), 13);  // S-Log3 / S-Gamut3.Cine
        addChoice("output", "Output Color Space", spaceNames(), 0); // sRGB / Rec.709
        addChoice("tonemap", "Tone Mapping", {"None", "Reinhard", "Filmic"}, 2);
        addFloat("exposure", "Exposure (stops)", 0, -6, 6);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        auto out = std::make_shared<Image>(*in[0]);
        const auto& cs = color::colorSpaces();
        auto pick = [&](const char* k) {
            return &cs[std::clamp<size_t>(size_t(std::lround(getFloat(k, ctx.time))), 0, cs.size() - 1)];
        };
        const int tm = int(std::lround(getFloat("tonemap", ctx.time)));
        color::transform(*out, *pick("input"), *pick("output"),
                         tm == 1 ? color::ToneMap::Reinhard : tm == 2 ? color::ToneMap::Filmic : color::ToneMap::None,
                         getFloat("exposure", ctx.time));
        return out;
    }
};

template <typename T> NodeRegistry::Factory make() { return [] { return std::make_shared<T>(); }; }

} // namespace

void registerTextColorEffects(NodeRegistry& r) {
    r.add("fx.generate.text", "Text (Arabic-ready)", "Generate", make<TextNode>(), "Text", "generator");
    r.add("fx.color.cst", "Color Space Transform", "Color Correction", make<ColorSpaceTransformFx>(), "Color Space Transform");
}

} // namespace qd
