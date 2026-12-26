// Draft Core engine (EffectDraft Suite) - text title generator and colour-space effects.
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <format>
#include <optional>
#include <sstream>

#include "qd/graph/Remembered.h"
#include "qd/color/ColorManagement.h"
#include "qd/core/Log.h"
#include "qd/gpu/Gpu.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"
#include "qd/text/Spans.h"
#include "qd/text/Text.h"

namespace qd {
namespace {

constexpr int kWeights[] = {300, 400, 500, 600, 700, 900};

// Title / Essential Graphics text: Arabic-first, any script, animatable.
class TextNode final : public Node {
public:
    TextNode() : Node("fx.generate.text", 1) {
        addString("text", "Text", "FilmDraft Pro 2027");
        addString("font", "Font", "Noto Sans Arabic");
        addString("looks", "Words", "");  // words that look different from the rest (qd/text/Spans.h)
        addString("kerning", "Kerning", "");  // "3:-40;7:25": after the fourth letter 40 thousandths of the size less, and so on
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
        addChoice("valign", "Vertical Alignment", {"Middle", "Top", "Bottom"}, 0);  // which part of the words stands at the position
        addChoice("direction", "Direction", {"Auto", "Right-to-Left", "Left-to-Right"}, 0);
        addFloat("max_width", "Text Box Width", 0, 0, 8000);
        addFloat("line_spacing", "Line Spacing", 1.25f, 0.5f, 4);
        addFloat("tracking", "Tracking", 0, -20, 200);
        addFloat("tab", "Tab Width", 0, 0, 2000);
        addFloat("tsume", "Tsume", 0, 0, 100);
        addFloat("reveal", "Typewriter Reveal", 1, 0, 1);
        addBool("italic", "Italic", false);
        addBool("faux_bold", "Faux Bold", false);
        addChoice("caps", "Capitals", {"As Typed", "All Caps", "Small Caps"}, 0);
        addChoice("script", "Script", {"Normal", "Superscript", "Subscript"}, 0);
        addBool("underline", "Underline", false);
        addBool("strikethrough", "Strikethrough", false);
        addFloat("baseline", "Baseline Shift", 0, -500, 500);
        addBool("vertical", "Vertical Text", false);
        addChoice("fill_type", "Fill Type", {"Solid", "Linear Gradient", "Radial Gradient"}, 0);
        addColor("fill_2", "Second Fill Color", {0.94f, 0.64f, 0.29f, 1});
        addFloat("fill_angle", "Gradient Angle", 90, -360, 360);
        addChoice("stroke_position", "Stroke Position", {"Outer", "Center", "Inner"}, 0);
        addFloat("stroke_2_width", "Second Stroke Width", 0, 0, 60);
        addColor("stroke_2", "Second Stroke", {1, 1, 1, 1});
        addFloat("background_opacity", "Background Opacity", 0, 0, 100);
        addColor("background", "Background", {0, 0, 0, 1});
        addFloat("background_size", "Background Size", 24, 0, 500);
        addFloat("background_radius", "Background Radius", 0, 0, 500);
        addBool("roll", "Roll", false);
        addBool("roll_from_below", "Start Offscreen", true);
        addBool("roll_past_top", "End Offscreen", true);
        addFloat("roll_wait", "Preroll", 0, 0, 60);
        addFloat("roll_rest", "Postroll", 0, 0, 60);
        addFloat("roll_ease_in", "Ease In", 0, 0, 60);
        addFloat("roll_ease_out", "Ease Out", 0, 0, 60);
        addBool("mask", "Mask with Text", false);
        addString("style", "Style", "");
        addString("pin_to", "Pin To", "");  // another layer's id, or "frame"; what its edges were then:
        addFloat("pin_edges", "Pinned Edges", 0, 0, 15);
        addVec2("pin_from", "Pinned From", {0, 0});
        addVec2("pin_upto", "Pinned Up To", {0, 0});
    }

    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        ImagePtr out = in[0] ? std::make_shared<Image>(*in[0]) : std::make_shared<Image>(ctx.outWidth(), ctx.outHeight());
        const bool cuts = in[0] && getFloat("mask", ctx.time) > 0.5f;  // what lies below is seen through the letters
        ImagePtr letters_ = cuts ? std::make_shared<Image>(out->width(), out->height()) : out;
        if (const auto drawn = letters(ctx, out->width(), out->height()))
            ops::composite(*letters_, drawn->image, drawn->place, getFloat("opacity", ctx.time));
        if (cuts) seenThrough(*out, *letters_);
        return out;
    }

    std::optional<std::array<float, 4>> drawnBox(const RenderContext& ctx) override {
        const text::TextStyle st = style(ctx);
        const auto block = st.text.empty() ? nullptr : measured(keyOf(st), st);
        if (!block) return std::nullopt;
        const float s = getFloat("scale", ctx.time);
        const Vec2 half(float(block->width - 2 * block->pad) * 0.5f, float(block->height - 2 * block->pad) * 0.5f);
        const Mat3 place = Mat3::translate(standing(ctx, float(block->height - 2 * block->pad))) * Mat3::rotate(degToRad(getFloat("rotation", ctx.time))) * Mat3::scale({s, s});
        std::array<float, 4> box{1e30f, 1e30f, -1e30f, -1e30f};
        for (const Vec2 corner : {Vec2(-half.x, -half.y), Vec2(half.x, -half.y), Vec2(-half.x, half.y), half}) {
            const Vec2 at = place.apply(corner);
            box = {std::min(box[0], at.x), std::min(box[1], at.y), std::max(box[2], at.x), std::max(box[3], at.y)};
        }
        return box;
    }

    std::vector<std::array<float, 8>> letterSpots(const RenderContext& ctx) override {
        text::TextStyle st = style(ctx);
        const bool empty = st.text.empty();
        if (empty) st.text = " ";  // the caret of a text with nothing in it stands where its first letter will
        const auto block = measured(keyOf(st), st);
        const auto laid = text::layout(st);
        if (!block || !laid) return {};
        const float s = getFloat("scale", ctx.time);
        const Vec2 half(float(block->width - 2 * block->pad) * 0.5f, float(block->height - 2 * block->pad) * 0.5f);
        const Mat3 place = Mat3::translate(standing(ctx, float(block->height - 2 * block->pad))) * Mat3::rotate(degToRad(getFloat("rotation", ctx.time))) * Mat3::scale({s, s});
        std::vector<std::array<float, 8>> out;
        out.reserve(laid.value().spots.size());
        for (const text::Spot& o : laid.value().spots) {
            const Vec2 a = place.apply(o.first[0] - half), b = place.apply(o.first[1] - half), c = place.apply(o.second[0] - half), d = place.apply(o.second[1] - half);
            out.push_back({a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y});
            if (empty) break;
        }
        return out;
    }

    bool supportsGpu() const override { return true; }

    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (in[0] && getFloat("mask", ctx.time) > 0.5f) return nullptr;
        gpu::TexturePtr out = in[0] ? dev.copy(*in[0]) : dev.create(ctx.outWidth(), ctx.outHeight());
        if (const auto drawn = letters(ctx, out->width(), out->height())) {
            const auto glyphs = dev.upload(drawn->image);
            dev.composite(*out, *glyphs, drawn->place, getFloat("opacity", ctx.time), BlendMode::Normal);
        }
        return out;
    }

private:
    struct Raster {
        Image image;
        Vec2 origin;  // where the layout begins in it
    };
    struct Placed {
        const Image& image;
        Mat3 place;                          // picture -> frame
        std::shared_ptr<const Raster> held;  // keeps `image`
    };

    // Where the middle of the words is. Credits that roll go up through the frame over the whole clip, whatever its length.
    Vec2 standing(const RenderContext& ctx, float height) const {
        Vec2 at = pxv("position", ctx) + Vec2{ctx.pinned[0] + ctx.pinned[2], ctx.pinned[1] + ctx.pinned[3]} * (ctx.quality * 0.5f);
        const double length = ctx.clipLength.toDouble();
        if (const int part = int(std::lround(getFloat("valign", ctx.time))); part && height > 0) at.y += (part == 1 ? 0.5f : -0.5f) * height * getFloat("scale", ctx.time);
        if (getFloat("roll", ctx.time) < 0.5f || length <= 0) return at;
        height *= getFloat("scale", ctx.time);
        const float frame = float(ctx.outHeight()), rest = at.y;
        const float from = getFloat("roll_from_below", ctx.time) > 0.5f ? frame + height / 2 : rest, to = getFloat("roll_past_top", ctx.time) > 0.5f ? -height / 2 : rest - std::max(0.0f, height - frame);
        const double wait = getFloat("roll_wait", ctx.time), run = std::max(1e-3, length - wait - double(getFloat("roll_rest", ctx.time)));
        const double t = std::clamp((ctx.time.toDouble() - wait) / run, 0.0, 1.0);
        double a = std::clamp(getFloat("roll_ease_in", ctx.time) / run, 0.0, 1.0), b = std::clamp(getFloat("roll_ease_out", ctx.time) / run, 0.0, 1.0);
        if (a + b > 1) a /= a + b, b = 1 - a;
        // Even speed between a part that gathers it and a part that loses it.
        const double top = 1 / (1 - a / 2 - b / 2);
        const double k = t < a ? top * t * t / (2 * a) : t > 1 - b ? 1 - top * (1 - t) * (1 - t) / (2 * b) : top * (t - a / 2);
        at.y = from + (to - from) * float(k);
        return at;
    }

    static void seenThrough(Image& below, const Image& cut) {
        float* d = below.data();
        const float* c = cut.data();
        for (size_t i = 0, n = size_t(below.width()) * size_t(below.height()); i < n; ++i, d += 4, c += 4)
            for (int k = 0; k < 4; ++k) d[k] *= c[3];
    }

    // The letters, and where they go. A block much bigger than the frame - rolling credits, or huge letters - is drawn only
    // where the frame shows it: all of it could be gigabytes, and more than a graphics card takes in one piece.
    std::optional<Placed> letters(const RenderContext& ctx, int frameW, int frameH) {
        text::TextStyle st = style(ctx);
        if (st.text.empty()) return std::nullopt;
        const Time t = ctx.time;
        const float s = getFloat("scale", t);
        const double most = std::max(4.0e6, 2.0 * frameW * frameH);

        std::string look = keyOf(st);
        auto block = measured(look, st);
        if (!block) return std::nullopt;
        const Mat3 turn = Mat3::translate(standing(ctx, float(block->height - 2 * block->pad))) * Mat3::rotate(degToRad(getFloat("rotation", t)));
        std::optional<text::Part> part;
        float enlarge = 1.0f;  // letters drawn smaller than asked, and by how much
        if (double(block->width) * block->height > most) {
            part = shown(*block, turn * Mat3::scale({s, s}), frameW, frameH);
            if (!part) return std::nullopt;  // none of it is in the frame
            const double area = double(part->x1 - part->x0) * (part->y1 - part->y0);
            if (area > most) {  // a huge block shown tiny: smaller letters look the same
                const float k = float(std::sqrt(most / area));
                enlarge = 1.0f / k;
                for (float* v : {&st.size, &st.strokeWidth, &st.shadowOffset.x, &st.shadowOffset.y, &st.shadowBlur, &st.maxWidth, &st.tracking, &st.tab, &st.baseline, &st.stroke2Width, &st.behindRoom, &st.behindRadius}) *v *= k;
                for (text::Span& o : st.spans) o.raise *= k;
                look = keyOf(st);
                block = measured(look, st);
                if (!block) return std::nullopt;
                part = shown(*block, turn * Mat3::scale({s * enlarge, s * enlarge}), frameW, frameH);
                if (!part) return std::nullopt;
            }
        }
        std::string key = look;
        if (part) key += std::format("|{},{},{},{}", part->x0, part->y0, part->x1, part->y1);
        // Drawn again only when the look changes (position, scale, rotation and opacity animate for free).
        auto raster = m_raster.get(key, [&]() -> std::shared_ptr<const Raster> {
            Vec2 origin;
            auto r = text::render(st, &origin, part ? &*part : nullptr);
            if (r) return std::make_shared<const Raster>(Raster{std::move(r.value()), origin});
            QD_WARN("text: {}", r.error().message);
            return nullptr;
        });
        if (!raster) return std::nullopt;
        const Vec2 centre(raster->origin.x - float(block->pad) + float(block->width) * 0.5f,
                          raster->origin.y - float(block->pad) + float(block->height) * 0.5f);
        const Image& image = raster->image;
        return Placed{image, turn * Mat3::scale({s * enlarge, s * enlarge}) * Mat3::translate(centre * -1.0f), std::move(raster)};
    }

    std::shared_ptr<const text::Block> measured(const std::string& look, const text::TextStyle& st) {
        return m_block.get(look, [&]() -> std::shared_ptr<const text::Block> {
            auto b = text::measure(st);
            if (b) return std::make_shared<const text::Block>(b.value());
            QD_WARN("text: {}", b.error().message);
            return nullptr;
        });
    }

    // The part of a block that lands in the frame. Its edges move in steps, so a slow roll does not redraw it every frame.
    static std::optional<text::Part> shown(const text::Block& b, const Mat3& place, int frameW, int frameH) {
        Mat3 back;
        if (!place.inverse(back)) return std::nullopt;
        const Vec2 centre(float(b.width) * 0.5f, float(b.height) * 0.5f);
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (const Vec2 corner : {Vec2(-1, -1), Vec2(float(frameW + 1), -1), Vec2(-1, float(frameH + 1)), Vec2(float(frameW + 1), float(frameH + 1))}) {
            const Vec2 p = back.apply(corner) + centre;
            x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
        }
        if (!(x1 > 0 && y1 > 0 && x0 < float(b.width) && y0 < float(b.height))) return std::nullopt;
        const auto down = [](float v) { return int(std::floor(std::max(v - 2.0f, 0.0f) / 256.0f)) * 256; };
        const auto up = [](float v, int most) { return int(std::min(std::ceil((v + 2.0f) / 256.0f) * 256.0f, float(most))); };
        return text::Part{down(x0), down(y0), up(x1, b.width), up(y1, b.height)};
    }

    text::TextStyle style(const RenderContext& ctx) {
        const Time t = ctx.time;
        text::TextStyle st;
        st.text = getString("text");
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
        st.kern = text::kernFrom(getString("kerning"));
        if (const std::string& looks = getString("looks"); !looks.empty()) {
            const float whole = std::max(0.01f, getFloat("size", t));
            for (const text::Look& l : text::looksFrom(looks)) {
                text::Span o;
                o.from = l.from, o.to = l.to;
                if (l.is.contains("font")) o.family = l.is.at("font").asString();
                if (l.is.contains("weight")) o.weight = kWeights[std::clamp(int(std::lround(l.is.at("weight").asNumber())), 0, 5)];
                if (l.is.contains("italic")) o.italic = l.is.at("italic").asNumber() > 0.5 ? 1 : 0;
                if (l.is.contains("underline")) o.underline = l.is.at("underline").asNumber() > 0.5 ? 1 : 0;
                if (l.is.contains("strikethrough")) o.strike = l.is.at("strikethrough").asNumber() > 0.5 ? 1 : 0;
                if (l.is.contains("size")) o.times = std::clamp(float(l.is.at("size").asNumber()) / whole, 0.01f, 100.0f);
                if (l.is.contains("baseline")) o.raise = float(l.is.at("baseline").asNumber()) * ctx.quality;
                if (l.is.contains("fill") && l.is.at("fill").isArray() && l.is.at("fill").size() > 3) {
                    const auto& c = l.is.at("fill").asArray();
                    o.fill = Color(float(c[0].asNumber()), float(c[1].asNumber()), float(c[2].asNumber()), float(c[3].asNumber()));
                }
                st.spans.push_back(std::move(o));
            }
        }
        st.tab = px("tab", ctx);
        st.tsume = getFloat("tsume", t) / 100;
        st.reveal = getFloat("reveal", t);
        const auto pick = [&](const char* key) { return std::clamp(int(std::lround(getFloat(key, t))), 0, 2); };
        const auto on = [&](const char* key) { return getFloat(key, t) > 0.5f; };
        st.italic = on("italic");
        st.bolder = on("faux_bold");
        st.caps = static_cast<text::TextStyle::Caps>(pick("caps"));
        st.script = static_cast<text::TextStyle::Script>(pick("script"));
        st.underline = on("underline");
        st.strike = on("strikethrough");
        st.baseline = px("baseline", ctx);
        st.vertical = on("vertical");
        st.paint = static_cast<text::TextStyle::Paint>(pick("fill_type"));
        st.fill2 = getColor("fill_2", t);
        st.paintAngle = getFloat("fill_angle", t);
        st.strokeAt = static_cast<text::TextStyle::StrokeAt>(pick("stroke_position"));
        st.stroke2Width = px("stroke_2_width", ctx);
        st.stroke2 = getColor("stroke_2", t);
        st.behind = getColor("background", t);
        st.behind.a *= std::clamp(getFloat("background_opacity", t) / 100, 0.0f, 1.0f);
        st.behindRoom = px("background_size", ctx);
        st.behindRadius = px("background_radius", ctx);

        return st;
    }

    static std::string keyOf(const text::TextStyle& st) {
        const auto colour = [](const Color& c) { return std::format("{},{},{},{}", c.r, c.g, c.b, c.a); };
        std::string words;
        for (const text::Span& o : st.spans) words += std::format("|{}-{}:{},{},{},{},{},{}", o.from, o.to, o.family, o.weight, o.italic, o.times, o.raise, o.fill ? colour(*o.fill) : "");
        return words + std::format("{}|{}|{}|{}|{}|{}|{}|{}|{},{}|{}|{}{}|{}|{}|{}|{}", st.text, st.family, st.weight, st.size, colour(st.fill),
                           st.strokeWidth, colour(st.stroke), colour(st.shadow), st.shadowOffset.x, st.shadowOffset.y, st.shadowBlur,
                           int(st.align), int(st.direction), st.maxWidth, st.lineSpacing, st.tracking, st.reveal) +
               std::format("|{}{}{}{}{}{}{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}", int(st.italic), int(st.bolder), int(st.caps), int(st.script), int(st.underline), int(st.strike), int(st.vertical),
                           st.baseline, int(st.paint), st.paint == text::TextStyle::Paint::Solid ? "" : colour(st.fill2), st.paintAngle, int(st.strokeAt), st.stroke2Width, st.stroke2Width > 0 ? colour(st.stroke2) : "",
                           st.behind.a > 0 ? colour(st.behind) : "", st.behindRoom, st.behindRadius) +
               std::format("|{}|{}|{}", st.tab, st.tsume, text::kernText(st.kern));
    }

    Remembered<text::Block> m_block;
    Remembered<Raster> m_raster;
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


// Builds a semi-transparent black pill with crisp white text for burn-in overlays (Clip Name, Timecode).
std::shared_ptr<Image> renderBurnInLabel(const std::string& label, float fontSize, float bgOpacity, bool fieldDot) {
    text::TextStyle st;
    st.text = label.empty() ? " " : label;
    st.family = "Noto Sans";
    st.weight = 600;
    st.size = std::max(4.0f, fontSize);
    st.fill = {1.0f, 1.0f, 1.0f, 1.0f};
    st.align = text::Align::Start;
    auto r = text::render(st);
    if (!r) {
        QD_WARN("burn-in text: {}", r.error().message);
        return nullptr;
    }
    const Image& txt = r.value();
    const int padX = std::max(2, static_cast<int>(std::lround(st.size * 0.35f)));
    const int padY = std::max(2, static_cast<int>(std::lround(st.size * 0.22f)));
    const int dotSpace = fieldDot ? std::max(4, static_cast<int>(std::lround(st.size * 0.55f))) : 0;
    const int bw = txt.width() + padX * 2 + dotSpace;
    const int bh = txt.height() + padY * 2;
    auto box = std::make_shared<Image>(bw, bh);
    const float bgA = clamp01(bgOpacity);
    if (bgA > 1e-4f) ops::drawRect(*box, {0.0f, 0.0f}, {static_cast<float>(bw), static_cast<float>(bh)}, {0.0f, 0.0f, 0.0f, bgA});
    if (fieldDot) {
        const float dr = std::max(1.5f, st.size * 0.14f);
        ops::drawCircle(*box, {static_cast<float>(padX) + dr, static_cast<float>(bh) * 0.5f}, dr, {1.0f, 1.0f, 1.0f, 1.0f});
    }
    ops::composite(*box, txt, Mat3::translate({static_cast<float>(padX + dotSpace), static_cast<float>(padY)}), 1.0f);
    return box;
}

std::string formatTimecodeString(int64_t frame, int fmt, int dispIdx) {
    if (frame < 0) frame = 0;
    if (fmt == 1) return std::to_string(frame);
    if (fmt == 2) return std::to_string(frame / 40) + "+" + (frame % 40 < 10 ? "0" : "") + std::to_string(frame % 40);
    if (fmt == 3) return std::to_string(frame / 16) + "+" + (frame % 16 < 10 ? "0" : "") + std::to_string(frame % 16);

    static constexpr int kFps[7] = {24, 25, 30, 30, 30, 50, 60};
    const int idx = std::clamp(dispIdx, 0, 6);
    const bool drop = (idx == 2);
    const int fps = kFps[idx];
    int64_t f = frame;
    if (drop) {
        // Standard SMPTE 29.97 drop-frame: drop 2 frame numbers per minute except every 10th minute.
        constexpr int64_t kFramesPer10Min = 17982;
        constexpr int64_t kFramesPerMin = 1798;
        const int64_t d = f / kFramesPer10Min;
        const int64_t m = f % kFramesPer10Min;
        f += 18 * d + (m >= 2 ? 2 * ((m - 2) / kFramesPerMin) : 0);
    }
    const int64_t ff = f % fps;
    const int64_t totalSec = f / fps;
    const int64_t ss = totalSec % 60;
    const int64_t mm = (totalSec / 60) % 60;
    const int64_t hh = totalSec / 3600;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld%c%02lld", static_cast<long long>(hh),
                  static_cast<long long>(mm), static_cast<long long>(ss), drop ? ';' : ':',
                  static_cast<long long>(ff));
    return buf;
}

FrameRate timecodeDisplayRate(int dispIdx) {
    switch (std::clamp(dispIdx, 0, 6)) {
        case 0: return FrameRate{Rational(24)};
        case 1: return FrameRate{Rational(25)};
        case 2:
        case 3: return FrameRate{Rational(30000, 1001)};
        case 4: return FrameRate{Rational(30)};
        case 5: return FrameRate{Rational(50)};
        default: return FrameRate{Rational(60)};
    }
}

class ClipNameFx final : public Node {
public:
    ClipNameFx() : Node("fx.video.clip_name", 1) {
        addVec2("position", "Position", {960.0f, 980.0f});
        addChoice("alignment", "Alignment", {"Left", "Centre", "Right"}, 1);
        addFloat("size", "Size", 12.0f, 0.0f, 100.0f);
        addFloat("opacity", "Opacity", 60.0f, 0.0f, 100.0f);
        addChoice("display", "Display", {"Sequence Clip Name", "Project Clip Name", "File Name", "Sequence Name"}, 0);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        auto out = std::make_shared<Image>(*in[0]);
        const auto overlay = overlayFor(ctx);
        if (!overlay) return out;
        ops::composite(*out, *overlay, placement(ctx, *overlay), 1.0f);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        auto out = dev.copy(*in[0]);
        const auto overlay = overlayFor(ctx);
        if (!overlay) return out;
        auto tex = dev.upload(*overlay);
        dev.composite(*out, *tex, placement(ctx, *overlay), 1.0f, BlendMode::Normal);
        return out;
    }

private:
    std::shared_ptr<const Image> overlayFor(const RenderContext& ctx) {
        const int disp = std::clamp(static_cast<int>(std::lround(getFloat("display", ctx.time))), 0, 3);
        std::string label;
        if (disp == 2) label = !ctx.mediaFileName.empty() ? ctx.mediaFileName : (!ctx.clipName.empty() ? ctx.clipName : "Clip");
        else if (disp == 3) label = !ctx.sequenceName.empty() ? ctx.sequenceName : "Sequence";
        else label = !ctx.clipName.empty() ? ctx.clipName : "Clip";

        const float fontSize = std::max(4.0f, getFloat("size", ctx.time) * 3.5f * ctx.quality);
        const float bgOp = clamp01(getFloat("opacity", ctx.time) / 100.0f);
        std::ostringstream key;
        key << label << '|' << fontSize << '|' << bgOp;
        return m_image.get(key.str(), [&] { return renderBurnInLabel(label, fontSize, bgOp, false); });
    }
    Mat3 placement(const RenderContext& ctx, const Image& overlay) const {
        const Vec2 pos = pxv("position", ctx);
        const int al = std::clamp(static_cast<int>(std::lround(getFloat("alignment", ctx.time))), 0, 2);
        const float ax = al == 0 ? 0.0f : (al == 2 ? static_cast<float>(overlay.width()) : overlay.width() * 0.5f);
        const float ay = overlay.height() * 0.5f;
        return Mat3::translate({pos.x - ax, pos.y - ay});
    }

    Remembered<Image> m_image;
};

class TimecodeFx final : public Node {
public:
    TimecodeFx() : Node("fx.video.timecode", 1) {
        addVec2("position", "Position", {960.0f, 980.0f});
        addFloat("size", "Size", 15.0f, 0.0f, 100.0f);
        addFloat("opacity", "Opacity", 60.0f, 0.0f, 100.0f);
        addBool("field_symbol", "Field Symbol", true);
        addChoice("format", "Format", {"SMPTE", "Frames", "Feet + Frames 16mm", "Feet + Frames 35mm"}, 0);
        addChoice("source", "Timecode Source", {"Media", "Clip", "Generate"}, 0);
        addChoice("time_display", "Time Display", {"24", "25", "29.97 Drop", "29.97 Non-Drop", "30", "50", "60"}, 1);
        addFloat("offset", "Offset", 0.0f, -100000.0f, 100000.0f);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        if (!in[0]) return nullptr;
        auto out = std::make_shared<Image>(*in[0]);
        const auto overlay = overlayFor(ctx);
        if (!overlay) return out;
        ops::composite(*out, *overlay, placement(ctx, *overlay), 1.0f);
        return out;
    }
    bool supportsGpu() const override { return true; }
    gpu::TexturePtr processGpu(gpu::Device& dev, const RenderContext& ctx, std::span<gpu::Texture* const> in) override {
        if (!in[0]) return nullptr;
        auto out = dev.copy(*in[0]);
        const auto overlay = overlayFor(ctx);
        if (!overlay) return out;
        auto tex = dev.upload(*overlay);
        dev.composite(*out, *tex, placement(ctx, *overlay), 1.0f, BlendMode::Normal);
        return out;
    }

private:
    std::shared_ptr<const Image> overlayFor(const RenderContext& ctx) {
        const int srcMode = std::clamp(static_cast<int>(std::lround(getFloat("source", ctx.time))), 0, 2);
        const int dispIdx = std::clamp(static_cast<int>(std::lround(getFloat("time_display", ctx.time))), 0, 6);
        const int fmt = std::clamp(static_cast<int>(std::lround(getFloat("format", ctx.time))), 0, 3);
        const bool hasMeta = !ctx.clipName.empty() || !ctx.sequenceName.empty() || !ctx.mediaFileName.empty();
        Time baseTime = ctx.time;
        if (srcMode == 0 && (hasMeta || ctx.mediaTime != Time(0))) baseTime = ctx.mediaTime;
        else if (srcMode == 2 && (hasMeta || ctx.sequenceTime != Time(0))) baseTime = ctx.sequenceTime;

        const FrameRate dispRate = timecodeDisplayRate(dispIdx);
        const int64_t frame = dispRate.frameAt(baseTime) + static_cast<int64_t>(std::llround(getFloat("offset", ctx.time)));
        const std::string label = formatTimecodeString(frame, fmt, dispIdx);
        const float fontSize = std::max(4.0f, getFloat("size", ctx.time) * 3.5f * ctx.quality);
        const float bgOp = clamp01(getFloat("opacity", ctx.time) / 100.0f);
        const bool fieldDot = getFloat("field_symbol", ctx.time) > 0.5f;
        std::ostringstream key;
        key << label << '|' << fontSize << '|' << bgOp << '|' << (fieldDot ? 1 : 0);
        return m_image.get(key.str(), [&] { return renderBurnInLabel(label, fontSize, bgOp, fieldDot); });
    }
    Mat3 placement(const RenderContext& ctx, const Image& overlay) const {
        const Vec2 pos = pxv("position", ctx);
        return Mat3::translate({pos.x - overlay.width() * 0.5f, pos.y - overlay.height() * 0.5f});
    }

    Remembered<Image> m_image;
};

template <typename T> NodeRegistry::Factory make() { return [] { return std::make_shared<T>(); }; }

} // namespace

void registerTextColorEffects(NodeRegistry& r) {
    r.add("fx.generate.text", "Text (Arabic-ready)", "Generate", make<TextNode>(), "Text", "generator");
    r.add("fx.color.cst", "Color Space Transform", "Color Correction", make<ColorSpaceTransformFx>(), "Color Space Transform");
    r.add("fx.video.clip_name", "Clip Name", "Video", make<ClipNameFx>(), "Clip Name");
    r.add("fx.video.timecode", "Timecode", "Video", make<TimecodeFx>(), "Timecode");
}

} // namespace qd
