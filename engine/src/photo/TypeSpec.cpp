// Text as it is written and dressed, without a font in sight: the web module has this too.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <numbers>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "qd/photo/Type.h"

namespace qd::photo {
namespace {
bool leads(char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }
size_t byteAt(std::string_view s, size_t letter) {
    size_t i = 0;
    for (; i < s.size(); ++i) if (leads(s[i]) && letter-- == 0) break;
    return i;
}
void tidy(TextSpec& s) {  // spans that say what the text says anyway go, and alike ones that touch become one
    std::erase_if(s.spans, [&](const TextSpan& p) { return p.end <= p.begin || p.look == static_cast<const TextLook&>(s); });
    for (size_t i = 1; i < s.spans.size();)
        if (s.spans[i - 1].end == s.spans[i].begin && s.spans[i - 1].look == s.spans[i].look) { s.spans[i - 1].end = s.spans[i].end; s.spans.erase(s.spans.begin() + static_cast<std::ptrdiff_t>(i)); } else ++i;
}
}  // namespace

size_t lettersOf(std::string_view s) { return static_cast<size_t>(std::ranges::count_if(s, leads)); }

const TextLook& lookAt(const TextSpec& s, size_t letter) {
    const auto it = std::ranges::find_if(s.spans, [&](const TextSpan& p) { return letter >= p.begin && letter < p.end; });
    return it == s.spans.end() ? s : it->look;
}

void typeOver(TextSpec& s, size_t from, size_t to, std::string_view utf8) {
    const size_t all = lettersOf(s.text), came = lettersOf(utf8);
    from = std::min(from, all);
    to = std::clamp(to, from, all);
    TextLook look = from == to ? lookAt(s, from ? from - 1 : 0) : lookAt(s, from);
    look.glyph = 0;
    const size_t a = byteAt(s.text, from), b = byteAt(s.text, to);
    // The paragraphs a line break makes, or takes away, keep their settings in step.
    if (!s.paras.empty()) {
        const auto breaks = [](std::string_view t) { return static_cast<size_t>(std::ranges::count(t, '\n')); };
        const size_t at = breaks(std::string_view(s.text).substr(0, a)), gone = breaks(std::string_view(s.text).substr(a, b - a)), made = breaks(utf8);
        const TextPara here = s.paras[std::min(at, s.paras.size() - 1)];
        for (size_t k = 0; k < gone && at + 1 < s.paras.size(); ++k) s.paras.erase(s.paras.begin() + static_cast<std::ptrdiff_t>(at) + 1);
        if (at < s.paras.size()) s.paras.insert(s.paras.begin() + static_cast<std::ptrdiff_t>(at) + 1, made, here);
    }
    s.text.replace(a, b - a, utf8);
    std::vector<TextSpan> next;
    for (const TextSpan& p : s.spans) {
        if (p.begin < from) next.push_back({p.begin, std::min(p.end, from), p.look});
        if (p.end > to) next.push_back({std::max(p.begin, to) - to + from + came, p.end - to + from + came, p.look});
    }
    if (came) next.push_back({from, from + came, look});
    std::ranges::sort(next, {}, &TextSpan::begin);
    s.spans = std::move(next);
    tidy(s);
}

void dress(TextSpec& s, size_t from, size_t to, const std::function<void(TextLook&)>& change) {
    const size_t all = lettersOf(s.text);
    from = std::min(from, all);
    to = std::min(to, all);
    if (from >= to || (from == 0 && to == all)) {  // the whole of it
        change(s);
        for (TextSpan& p : s.spans) change(p.look);
        tidy(s);
        return;
    }
    std::vector<TextSpan> next;
    size_t at = 0;
    const auto put = [&](size_t a, size_t b, const TextLook& look) {  // cut where the change begins and ends
        for (const auto& [x, y] : {std::pair{a, std::min(b, from)}, std::pair{std::max(a, from), std::min(b, to)}, std::pair{std::max(a, to), b}}) {
            if (x >= y) continue;
            TextSpan p{x, y, look};
            if (x >= from && y <= to) change(p.look);
            next.push_back(std::move(p));
        }
    };
    for (const TextSpan& p : s.spans) { put(at, p.begin, s); put(p.begin, p.end, p.look); at = p.end; }
    put(at, all, s);
    s.spans = std::move(next);
    tidy(s);
}

Point bent(const TextWarp& warp, Point p, float bx, float by, float bw, float bh) {
    if (warp.style == "none" || bw <= 0 || bh <= 0) return p;
    constexpr float pi = std::numbers::pi_v<float>;
    // In a box from -1 to 1 both ways; bent top to bottom, the two change places first and after.
    float u = (p.x - bx) / bw * 2 - 1, v = (p.y - by) / bh * 2 - 1, tall = bh / bw;
    if (warp.upright) { std::swap(u, v); tall = 1 / tall; }
    const float b = std::clamp(warp.bend, -1.0f, 1.0f), dome = std::max(0.0f, 1 - u * u), side = std::max(0.0f, 1 - v * v);  // what hangs out of the box goes on straight
    float x = u, y = v;
    const std::string& s = warp.style;
    if (s == "arc") {  // along a circle, a half of it at 1: the edge inside keeps its two ends, the one outside grows longer
        if (std::fabs(b) > 1e-3f) {
            const float turn = std::fabs(b) * pi / 2, in = 1 / std::sin(turn), a = u * turn, d = in + (1 - (b > 0 ? v : -v)) * tall;
            x = std::sin(a) * d;
            y = 1 + (std::cos(turn) * in - std::cos(a) * d) / tall;
            if (b < 0) y = -y;
        }
    } else if (s == "arcLower") y = v + (v + 1) / 2 * b * dome;
    else if (s == "arcUpper") y = v - (1 - v) / 2 * b * dome;
    else if (s == "arch") y = v - b * (dome - 0.5f);
    else if (s == "bulge") y = v * (1 + b * dome);
    else if (s == "shellLower") { y = v + (v + 1) / 2 * b * dome; x = u * (1 + (v + 1) / 2 * b * 0.35f); }
    else if (s == "shellUpper") { y = v - (1 - v) / 2 * b * dome; x = u * (1 + (1 - v) / 2 * b * 0.35f); }
    else if (s == "flag") y = v - b * 0.7f * std::sin(u * pi);
    else if (s == "wave") y = v - b * 0.7f * std::sin(u * pi) * side;
    else if (s == "fish") y = v * (1 + b * std::sin((u + 1) * 0.75f * pi));
    else if (s == "rise") y = v - b * std::sin(u * pi / 2);
    else if (s == "fisheye") { const float r = std::min(1.0f, std::hypot(u, v)), k = r > 0 ? 1 + b * (1 - r) * 0.9f : 1.0f; x = u * k; y = v * k; }
    else if (s == "inflate") { x = u * (1 + b * 0.45f * side); y = v * (1 + b * 0.45f * dome); }
    else if (s == "squeeze") { x = u * (1 - b * 0.45f * side); y = v * (1 + b * 0.45f * dome * 0.6f); }
    else if (s == "twist") { const float r = std::hypot(u, v * tall), a = b * pi * std::max(0.0f, 1 - r) * 0.8f, c = std::cos(a), q = std::sin(a); x = u * c - v * tall * q; y = (u * q + v * tall * c) / tall; }
    // Perspective: one side nearer than the other.
    const float h = 1 + warp.across * x, k = 1 + warp.down * y;
    y *= std::max(0.0f, h);
    x *= std::max(0.0f, k);
    if (warp.upright) std::swap(x, y);
    return {bx + (x + 1) / 2 * bw, by + (y + 1) / 2 * bh};
}

} // namespace qd::photo
