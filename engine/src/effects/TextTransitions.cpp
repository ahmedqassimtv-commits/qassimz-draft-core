// Draft Core engine (EffectDraft Suite) - transitions that look at what is in a picture with nothing behind it: the letters
// of a title come in one after another (Text Animator, Typewriter), and what stands in one place in the first picture goes
// to where it stands in the second (Motion Tween). The letters are found in the picture itself, as islands along its lines,
// so they work for every script: letters that are joined move as one.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <random>
#include <vector>

#include "qd/core/JobSystem.h"
#include "qd/graph/Node.h"
#include "qd/image/ImageOps.h"

namespace qd {
namespace {

struct Box {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // the last ones are outside
    int w() const { return x1 - x0; }
    int h() const { return y1 - y0; }
    bool empty() const { return x1 <= x0 || y1 <= y0; }
};
struct Part {
    Box at;
    int line = 0, word = 0;
};

constexpr float kThere = 0.02f;  // less than this is nothing

int whole(const Node& n, const char* key, Time at) { return static_cast<int>(std::lround(n.getFloat(key, at))); }

std::size_t index(int x, int y, int w) { return (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4; }

// The runs of `true`, those closer than `gap` taken as one.
std::vector<std::pair<int, int>> runs(const std::vector<char>& on, int gap) {
    std::vector<std::pair<int, int>> out;
    for (int i = 0; i < static_cast<int>(on.size()); ++i) {
        if (!on[static_cast<std::size_t>(i)]) continue;
        if (!out.empty() && i - out.back().second <= gap) out.back().second = i + 1;
        else out.emplace_back(i, i + 1);
    }
    return out;
}

Box within(const Image& m, Box b) {
    Box r{b.x1, b.y1, b.x0, b.y0};
    const float* d = m.data();
    for (int y = b.y0; y < b.y1; ++y)
        for (int x = b.x0; x < b.x1; ++x)
            if (d[index(x, y, m.width()) + 3] > kThere) r = {std::min(r.x0, x), std::min(r.y0, y), std::max(r.x1, x + 1), std::max(r.y1, y + 1)};
    return r;
}

// Lines from the top, and in each its islands from the left, in words.
std::vector<Part> partsOf(const Image& m) {
    const int w = m.width(), h = m.height();
    const float* d = m.data();
    std::vector<char> rows(static_cast<std::size_t>(h));
    JobSystem::instance().parallelFor(0, static_cast<std::size_t>(h), 32, [&](std::size_t from, std::size_t to) {
        for (std::size_t y = from; y < to; ++y)
            for (int x = 0; x < w && !rows[y]; ++x) rows[y] = d[index(x, static_cast<int>(y), w) + 3] > kThere;
    });
    auto lines = runs(rows, 0);
    int tallest = 0;
    for (const auto& [a, b] : lines) tallest = std::max(tallest, b - a);
    // Dots and marks above or below their letters are part of the line that is nearest.
    for (std::size_t i = 0; i < lines.size() && lines.size() > 1;) {
        if (lines[i].second - lines[i].first >= tallest * 0.45f) {
            ++i;
            continue;
        }
        const int up = i ? lines[i].first - lines[i - 1].second : 1 << 20, down = i + 1 < lines.size() ? lines[i + 1].first - lines[i].second : 1 << 20;
        if (std::min(up, down) > tallest * 0.35f) {
            ++i;
            continue;
        }
        if (up <= down) lines[i - 1].second = lines[i].second;
        else lines[i + 1].first = lines[i].first;
        lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
        if (i) --i;
    }
    std::vector<Part> out;
    int word = 0;
    for (std::size_t l = 0; l < lines.size(); ++l) {
        const auto [y0, y1] = lines[l];
        std::vector<char> columns(static_cast<std::size_t>(w));
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < w; ++x)
                if (d[index(x, y, w) + 3] > kThere) columns[static_cast<std::size_t>(x)] = 1;
        int last = -1;
        for (const auto& [x0, x1] : runs(columns, 0)) {
            if (last >= 0 && static_cast<float>(x0 - last) > 0.2f * static_cast<float>(y1 - y0)) ++word;
            out.push_back({{x0, y0, x1, y1}, static_cast<int>(l), word});
            last = x1;
        }
        ++word;
    }
    return out;
}

enum By { Character, Word, Line, All };
std::vector<Box> grouped(const std::vector<Part>& parts, By by, bool rightToLeft) {
    std::vector<Box> out;
    int last = -1;
    std::vector<int> lineOf;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const Part& p = parts[i];
        const int key = by == Character ? static_cast<int>(i) : by == Word ? p.word : by == Line ? p.line : 0;
        if (key != last) out.push_back(p.at), lineOf.push_back(p.line), last = key;
        else out.back() = {std::min(out.back().x0, p.at.x0), std::min(out.back().y0, p.at.y0), std::max(out.back().x1, p.at.x1), std::max(out.back().y1, p.at.y1)};
    }
    if (rightToLeft)  // each line is read from its other end
        for (std::size_t i = 0; i < out.size();) {
            std::size_t j = i;
            while (j < out.size() && lineOf[j] == lineOf[i]) ++j;
            std::reverse(out.begin() + static_cast<std::ptrdiff_t>(i), out.begin() + static_cast<std::ptrdiff_t>(j));
            i = j;
        }
    return out;
}

// `from` of `m` laid over `out` where its middle is (cx, cy), scaled, turned and faded.
struct Laid { float cx = 0, cy = 0, sx = 1, sy = 1, turn = 0, seen = 1; };
void lay(Image& out, const Image& m, const Box& from, const Laid& how) {
    if (from.empty() || how.seen <= 0.001f || how.sx <= 0.001f || how.sy <= 0.001f) return;
    const float c = std::cos(how.turn), s = std::sin(how.turn), hw = static_cast<float>(from.w()) / 2, hh = static_cast<float>(from.h()) / 2;
    const float rx = std::fabs(c) * hw * how.sx + std::fabs(s) * hh * how.sy + 1, ry = std::fabs(s) * hw * how.sx + std::fabs(c) * hh * how.sy + 1;
    const int x0 = std::max(0, static_cast<int>(std::floor(how.cx - rx))), x1 = std::min(out.width(), static_cast<int>(std::ceil(how.cx + rx)));
    const int y0 = std::max(0, static_cast<int>(std::floor(how.cy - ry))), y1 = std::min(out.height(), static_cast<int>(std::ceil(how.cy + ry)));
    if (x1 <= x0 || y1 <= y0) return;
    const float mx = static_cast<float>(from.x0) + hw, my = static_cast<float>(from.y0) + hh;
    const float* d = m.data();
    float* o = out.data();
    const auto at = [&](int x, int y) -> const float* {
        static constexpr std::array<float, 4> kNone{};
        return x < from.x0 || y < from.y0 || x >= from.x1 || y >= from.y1 ? kNone.data() : d + index(x, y, m.width());
    };
    JobSystem::instance().parallelFor(static_cast<std::size_t>(y0), static_cast<std::size_t>(y1), 16, [&](std::size_t a, std::size_t b) {
        for (std::size_t y = a; y < b; ++y)
            for (int x = x0; x < x1; ++x) {
                const float dx = static_cast<float>(x) + 0.5f - how.cx, dy = static_cast<float>(y) + 0.5f - how.cy;
                const float u = mx + (c * dx + s * dy) / how.sx - 0.5f, v = my + (-s * dx + c * dy) / how.sy - 0.5f;
                const float fu = std::floor(u), fv = std::floor(v), tu = u - fu, tv = v - fv;
                const int iu = static_cast<int>(fu), iv = static_cast<int>(fv);
                const float *p = at(iu, iv), *q = at(iu + 1, iv), *r = at(iu, iv + 1), *t = at(iu + 1, iv + 1);
                std::array<float, 4> got;
                for (std::size_t k = 0; k < 4; ++k) got[k] = ((p[k] * (1 - tu) + q[k] * tu) * (1 - tv) + (r[k] * (1 - tu) + t[k] * tu) * tv) * how.seen;
                if (got[3] <= 0) continue;
                float* to = o + index(x, static_cast<int>(y), out.width());
                for (std::size_t k = 0; k < 4; ++k) to[k] = got[k] + to[k] * (1 - got[3]);
            }
    });
}

float smooth(float t) { t = std::clamp(t, 0.0f, 1.0f); return t * t * (3 - 2 * t); }
float settle(float t) { t = 1 - std::clamp(t, 0.0f, 1.0f); return 1 - t * t * t; }
float overshoot(float t) { const float u = std::clamp(t, 0.0f, 1.0f) - 1; return 1 + 2.7f * u * u * u + 1.7f * u * u; }

bool blank(const std::vector<Part>& p) { return p.empty(); }

struct Pair { ConstImagePtr a, b; int w, h; };
Pair pictures(const RenderContext& ctx, std::span<const ConstImagePtr> in) {
    const ConstImagePtr& any = in[0] ? in[0] : in[1];
    const int w = any ? any->width() : ctx.outWidth(), h = any ? any->height() : ctx.outHeight();
    const auto same = [w, h](const ConstImagePtr& i) {
        if (!i) return std::make_shared<const Image>(w, h);
        return i->width() == w && i->height() == h ? i : std::make_shared<const Image>(ops::resize(*i, w, h));
    };
    return {same(in[0]), same(in[1]), w, h};
}

// ---------------------------------------------------------------- Text Animator
class TextAnimator final : public Node {
public:
    TextAnimator() : Node("transition.text_animator", 2) {
        addFloat("progress", "Progress", 0.5f, 0, 1);
        addChoice("by", "Animate By", {"Character", "Word", "Line", "All"}, 0);
        addChoice("style", "Style", {"Fade", "Slide Up", "Slide Down", "Slide Left", "Slide Right", "Scale", "Pop", "Spin", "Drop"}, 1);
        addChoice("order", "Order", {"First to Last", "Last to First", "From the Middle", "Random"}, 0);
        addChoice("reading", "Reading Direction", {"Left to Right", "Right to Left"}, 0);
        addFloat("amount", "Amount", 60, 0, 300);
        addFloat("overlap", "Overlap", 70, 0, 100);
        addFloat("seed", "Random Seed", 0, 0, 1000);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const Pair p = pictures(ctx, in);
        const float t = std::clamp(getFloat("progress", ctx.time), 0.0f, 1.0f);
        const auto goes = partsOf(*p.a), comes = partsOf(*p.b);
        auto out = std::make_shared<Image>(p.w, p.h);
        // With text on both sides the first has left by the time the second is half way in.
        const bool both = !blank(goes) && !blank(comes);
        draw(*out, *p.a, goes, 1 - (both ? std::min(1.0f, t / 0.6f) : t), false, ctx.time);
        draw(*out, *p.b, comes, both ? std::clamp((t - 0.4f) / 0.6f, 0.0f, 1.0f) : t, true, ctx.time);
        return out;
    }

private:
    void draw(Image& out, const Image& m, const std::vector<Part>& parts, float t, bool comes, Time at) const {
        if (parts.empty() || t <= 0) return;
        const auto boxes = grouped(parts, static_cast<By>(std::clamp(whole(*this, "by", at), 0, 3)), whole(*this, "reading", at) == 1);
        const std::size_t n = boxes.size();
        std::vector<float> turn(n);  // when each one's turn is, 0 first, 1 last
        const int order = whole(*this, "order", at);
        std::vector<std::size_t> dice(n);
        std::iota(dice.begin(), dice.end(), std::size_t(0));
        if (order == 3) {
            std::minstd_rand roll(static_cast<unsigned>(getFloat("seed", at)) * 7919u + 17u);
            for (std::size_t i = n; i > 1; --i) std::swap(dice[i - 1], dice[roll() % i]);
        }
        for (std::size_t i = 0; i < n; ++i) {
            const float k = n > 1 ? static_cast<float>(i) / static_cast<float>(n - 1) : 0.0f;
            turn[i] = order == 1 ? 1 - k : order == 2 ? std::fabs(k * 2 - 1) : order == 3 ? static_cast<float>(dice[i]) / static_cast<float>(std::max<std::size_t>(1, n - 1)) : k;
            if (!comes) turn[i] = 1 - turn[i];  // what came first goes first: its way is run backwards
        }
        // Each takes `each` of the whole; with no overlap one waits for the other to finish.
        const float overlap = getFloat("overlap", at) / 100, alone = 1 / static_cast<float>(n), each = alone + (1 - alone) * overlap * 0.85f;
        const float amount = getFloat("amount", at) / 100;
        const int style = whole(*this, "style", at);
        for (std::size_t i = 0; i < n; ++i) {
            const float q = std::clamp((t - turn[i] * (1 - each)) / each, 0.0f, 1.0f);
            if (q <= 0) continue;
            const Box& b = boxes[i];
            Laid how{static_cast<float>(b.x0 + b.x1) / 2, static_cast<float>(b.y0 + b.y1) / 2, 1, 1, 0, smooth(q * 1.6f)};
            const float left = (1 - settle(q)) * amount * static_cast<float>(b.h());
            switch (style) {
            case 1: how.cy += left; break;
            case 2: how.cy -= left; break;
            case 3: how.cx += left; break;
            case 4: how.cx -= left; break;
            case 5: how.sx = how.sy = 1 + (1 - settle(q)) * amount; break;
            case 6: how.sx = how.sy = std::max(0.0f, overshoot(q)); break;
            case 7: how.turn = (1 - settle(q)) * amount * 3.14159265f; how.sx = how.sy = settle(q); break;
            case 8: {  // it falls, and bounces once
                const float fall = q < 0.6f ? 1 - (q / 0.6f) * (q / 0.6f) : 0.18f * std::sin((q - 0.6f) / 0.4f * 3.14159265f);
                how.cy -= fall * amount * 2 * static_cast<float>(b.h());
                break;
            }
            default: break;
            }
            lay(out, m, b, how);
        }
    }
};

// ---------------------------------------------------------------- Typewriter
class Typewriter final : public Node {
public:
    Typewriter() : Node("transition.typewriter", 2) {
        addFloat("progress", "Progress", 0.5f, 0, 1);
        addChoice("by", "Type By", {"Character", "Word"}, 0);
        addChoice("reading", "Reading Direction", {"Left to Right", "Right to Left"}, 0);
        addBool("cursor", "Show Cursor", true);
        addColor("color", "Cursor Colour", Color{1, 1, 1, 1}).coded = true;
        addFloat("width", "Cursor Width", 8, 1, 60);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const Pair p = pictures(ctx, in);
        const float t = std::clamp(getFloat("progress", ctx.time), 0.0f, 1.0f);
        const auto goes = partsOf(*p.a), comes = partsOf(*p.b);
        auto out = std::make_shared<Image>(p.w, p.h);
        const bool both = !blank(goes) && !blank(comes);
        if (!blank(goes) && (!both || t < 0.4f)) type(*out, *p.a, goes, 1 - (both ? t / 0.4f : t), ctx.time);
        if (!blank(comes) && (!both || t >= 0.4f)) type(*out, *p.b, comes, both ? (t - 0.4f) / 0.6f : t, ctx.time);
        return out;
    }

private:
    void type(Image& out, const Image& m, const std::vector<Part>& parts, float t, Time at) const {
        const bool right = whole(*this, "reading", at) == 1;
        const auto boxes = grouped(parts, whole(*this, "by", at) == 1 ? Word : Character, right);
        const auto shown = std::min(boxes.size(), static_cast<std::size_t>(std::floor(t * static_cast<float>(boxes.size()) + 1e-3f)));
        for (std::size_t i = 0; i < shown; ++i) {
            const Box& b = boxes[i];
            lay(out, m, b, {static_cast<float>(b.x0 + b.x1) / 2, static_cast<float>(b.y0 + b.y1) / 2, 1, 1, 0, 1});
        }
        if (whole(*this, "cursor", at) == 0 || t <= 0 || t >= 1) return;
        const Box& by = boxes[std::min(shown, boxes.size() - 1)];  // where the next one will stand
        const float high = static_cast<float>(by.h()), wide = std::max(1.0f, high * getFloat("width", at) / 100), gap = high * 0.06f;
        const bool end = shown == boxes.size();
        const float x = (right != end) ? static_cast<float>(by.x1) + (end ? gap : -wide) : static_cast<float>(by.x0) - (end && right ? gap + wide : 0.0f);
        const Color c = getColor("color", at);
        const std::array<float, 3> ink{srgbToLinear(c.r), srgbToLinear(c.g), srgbToLinear(c.b)};
        for (int y = by.y0; y < by.y1; ++y)
            for (int px = std::max(0, static_cast<int>(std::floor(x))); px < std::min(out.width(), static_cast<int>(std::ceil(x + wide))); ++px) {
                const float cover = std::clamp(std::min(static_cast<float>(px + 1), x + wide) - std::max(static_cast<float>(px), x), 0.0f, 1.0f);
                float* o = out.data() + index(px, y, out.width());
                for (std::size_t k = 0; k < 3; ++k) o[k] = ink[k] * cover + o[k] * (1 - cover);
                o[3] = cover + o[3] * (1 - cover);
            }
    }
};

// ---------------------------------------------------------------- Motion Tween
class MotionTween final : public Node {
public:
    MotionTween() : Node("transition.motion_tween", 2) {
        addFloat("progress", "Progress", 0.5f, 0, 1);
        addFloat("bounce", "Bounce", 0, 0, 100);
        addFloat("fade", "Crossfade", 60, 1, 100);
    }
    ImagePtr process(const RenderContext& ctx, std::span<const ConstImagePtr> in) override {
        const Pair p = pictures(ctx, in);
        const float t = std::clamp(getFloat("progress", ctx.time), 0.0f, 1.0f), bounce = getFloat("bounce", ctx.time) / 100;
        const Box whole{0, 0, p.w, p.h}, a = within(*p.a, whole), b = within(*p.b, whole);
        auto out = std::make_shared<Image>(p.w, p.h);
        const float move = smooth(t) + (overshoot(t) - smooth(t)) * bounce, fade = std::max(0.01f, getFloat("fade", ctx.time) / 100);
        const float seen = smooth((t - (1 - fade) / 2) / fade);
        const auto one = [](const Image& m, const Box& from, const Box& to, float k, float alpha, Image& into) {
            if (from.empty()) return;
            const Box& goal = to.empty() ? from : to;
            const auto mid = [k](int x0, int x1, int y0, int y1) { return (static_cast<float>(x0 + x1) * (1 - k) + static_cast<float>(y0 + y1) * k) / 2; };
            const auto size = [k](int from0, int to0) { return std::max(0.01f, (static_cast<float>(from0) * (1 - k) + static_cast<float>(to0) * k) / static_cast<float>(from0)); };
            lay(into, m, from, {mid(from.x0, from.x1, goal.x0, goal.x1), mid(from.y0, from.y1, goal.y0, goal.y1), size(from.w(), goal.w()), size(from.h(), goal.h()), 0, alpha});
        };
        // The first stays whole under the second while there is a second, so that nothing shows through half way.
        one(*p.a, a, b, move, b.empty() ? 1 - seen : seen >= 1 ? 0.0f : 1.0f, *out);
        one(*p.b, b, a, 1 - move, seen, *out);
        return out;
    }
};

}  // namespace

void registerTextTransitions(NodeRegistry& r) {
    r.add("transition.motion_tween", "Motion Tween", "Smart Tools", [] { return std::make_shared<MotionTween>(); }, "Motion Tween", "transition");
    r.add("transition.text_animator", "Text Animator", "Text", [] { return std::make_shared<TextAnimator>(); }, "Text Animator", "transition");
    r.add("transition.typewriter", "Typewriter", "Text", [] { return std::make_shared<Typewriter>(); }, "Typewriter", "transition");
}

}  // namespace qd
