#include "qd/effects/Mask.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <list>
#include <mutex>

#include "qd/core/JobSystem.h"
#include "qd/gpu/Gpu.h"
#include "qd/image/ImageOps.h"
#include "qd/photo/Geometry.h"

namespace qd::mask {
namespace {

constexpr const char* kKinds[] = {"ellipse", "rectangle", "pen", "object", "hsl", "luma"};
constexpr const char* kBlends[] = {"add", "subtract", "intersect"};
template <std::size_t N>
int indexOf(const char* const (&names)[N], const std::string& s) {
    for (std::size_t i = 0; i < N; ++i)
        if (s == names[i]) return int(i);
    return 0;
}

float smooth(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3 - 2 * x);
}

// An outline as straight pieces, short enough that none is seen.
photo::Contour flat(const std::vector<Knot>& knots, float k, Vec2 offset) {
    photo::Contour out;
    const std::size_t n = knots.size();
    for (std::size_t i = 0; i < n; ++i) {
        const Knot &a = knots[i], &b = knots[(i + 1) % n];
        const Vec2 p0 = a.at, p1 = a.at + a.out, p2 = b.at + b.in, p3 = b.at;
        const bool straight = a.out.x == 0 && a.out.y == 0 && b.in.x == 0 && b.in.y == 0;
        const float length = ((p1 - p0).length() + (p2 - p1).length() + (p3 - p2).length()) * k;
        const int pieces = straight ? 1 : std::clamp(int(std::sqrt(length) * 1.5f), 4, 96);
        for (int s = 0; s < pieces; ++s) {
            const float t = float(s) / float(pieces), u = 1 - t;
            const Vec2 p = p0 * (u * u * u) + p1 * (3 * u * u * t) + p2 * (3 * u * t * t) + p3 * (t * t * t);
            out.push_back({p.x * k + offset.x, p.y * k + offset.y});
        }
    }
    return out;
}

// Squared distance to the nearest marked cell along one line, given squared distances across it (Felzenszwalb).
void nearest(const float* f, float* d, int n, std::vector<int>& v, std::vector<float>& z) {
    v.resize(std::size_t(n));
    z.resize(std::size_t(n) + 1);
    constexpr float kFar = 1e12f;
    int k = -1;
    for (int q = 0; q < n; ++q) {
        if (f[q] >= kFar) continue;
        float s = -kFar;
        while (k >= 0) {
            const int p = v[std::size_t(k)];
            s = ((f[q] + float(q) * float(q)) - (f[p] + float(p) * float(p))) / float(2 * (q - p));
            if (s > z[std::size_t(k)]) break;
            --k;
        }
        if (k < 0) s = -kFar;
        v[std::size_t(++k)] = q;
        z[std::size_t(k)] = s;
        z[std::size_t(k) + 1] = kFar;
    }
    if (k < 0) {
        std::fill_n(d, n, kFar);
        return;
    }
    for (int q = 0, j = 0; q < n; ++q) {
        while (z[std::size_t(j) + 1] < float(q)) ++j;
        const int p = v[std::size_t(j)];
        d[q] = float(q - p) * float(q - p) + f[p];
    }
}

// Distance from every cell to the nearest one that `inside` marks (or, with want = false, does not).
std::vector<float> distance(const std::vector<float>& cover, int w, int h, bool want) {
    std::vector<float> d(cover.size());
    constexpr float kFar = 1e12f;
    JobSystem::instance().parallelFor(0, std::size_t(w), 32, [&](std::size_t x0, std::size_t x1) {
        std::vector<float> f(static_cast<std::size_t>(h)), g(f.size()), z;
        std::vector<int> v;
        for (std::size_t x = x0; x < x1; ++x) {
            for (int y = 0; y < h; ++y) f[std::size_t(y)] = (cover[std::size_t(y) * std::size_t(w) + x] >= 0.5f) == want ? 0.f : kFar;
            nearest(f.data(), g.data(), h, v, z);
            for (int y = 0; y < h; ++y) d[std::size_t(y) * std::size_t(w) + x] = g[std::size_t(y)];
        }
    });
    JobSystem::instance().parallelFor(0, std::size_t(h), 32, [&](std::size_t y0, std::size_t y1) {
        std::vector<float> g(static_cast<std::size_t>(w)), z;
        std::vector<int> v;
        for (std::size_t y = y0; y < y1; ++y) {
            float* row = d.data() + y * std::size_t(w);
            nearest(row, g.data(), w, v, z);
            for (int x = 0; x < w; ++x) row[x] = std::sqrt(g[std::size_t(x)]);
        }
    });
    return d;
}

std::shared_ptr<const std::vector<float>> draw(const Shape& s, int w, int h, float quality, float feather, float expansion, Vec2 offset) {
    if (const int less = std::min(int(feather * quality / 12), 16); less > 1) {
        // An edge this soft looks the same drawn smaller, and the ground round the picture stays a small one.
        const int sw = (w + less - 1) / less + 1, sh = (h + less - 1) / less + 1;
        const auto low = draw(s, sw, sh, quality / float(less), feather, expansion, offset * (1.f / float(less)));
        auto out = std::make_shared<std::vector<float>>(std::size_t(w) * std::size_t(h));
        JobSystem::instance().parallelFor(0, std::size_t(h), 32, [&](std::size_t y0, std::size_t y1) {
            for (std::size_t y = y0; y < y1; ++y) {
                const float fy = std::max((float(y) + 0.5f) / float(less) - 0.5f, 0.f);
                const std::size_t a = std::size_t(fy) * std::size_t(sw), b = std::min(std::size_t(fy) + 1, std::size_t(sh) - 1) * std::size_t(sw);
                for (int x = 0; x < w; ++x) {
                    const float fx = std::max((float(x) + 0.5f) / float(less) - 0.5f, 0.f), tx = fx - std::floor(fx);
                    const std::size_t i = std::size_t(fx), j = std::min(i + 1, std::size_t(sw) - 1);
                    (*out)[y * std::size_t(w) + std::size_t(x)] = lerp(lerp((*low)[a + i], (*low)[a + j], tx), lerp((*low)[b + i], (*low)[b + j], tx), fy - std::floor(fy));
                }
            }
        });
        return out;
    }
    std::vector<photo::Contour> lines;
    for (const auto& o : s.outlines)
        if (o.size() > 2) lines.push_back(flat(o, quality, offset));
    auto out = std::make_shared<std::vector<float>>(std::size_t(w) * std::size_t(h), 0.f);
    if (lines.empty()) return out;
    // The outline may leave the picture: its edge out there still counts for what is near it.
    const float reach = std::fabs(expansion) * quality + feather * quality / 2;
    const int pad = std::min(int(std::ceil(reach)) + 2, 2 * std::max(w, h)), pw = w + 2 * pad, ph = h + 2 * pad;
    if (reach < 0.05f) {
        const auto bytes = photo::cover(lines, {0, 0, w, h}, photo::Rule::EvenOdd).read({0, 0, w, h});
        for (std::size_t i = 0; i < out->size(); ++i) (*out)[i] = float(bytes[i]) / 255.f;
        return out;
    }
    const auto bytes = photo::cover(lines, {-pad, -pad, pw, ph}, photo::Rule::EvenOdd).read({-pad, -pad, pw, ph});
    std::vector<float> c(bytes.size());
    for (std::size_t i = 0; i < c.size(); ++i) c[i] = float(bytes[i]) / 255.f;
    const auto in = distance(c, pw, ph, false), away = distance(c, pw, ph, true);
    const float wide = std::max(feather * quality, 1.f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::size_t i = std::size_t(y + pad) * std::size_t(pw) + std::size_t(x + pad);
            // On the edge itself the cover says where inside the pixel it runs.
            const float to = c[i] > 0 && c[i] < 1 ? c[i] - 0.5f : c[i] >= 0.5f ? in[i] - 0.5f : 0.5f - away[i];
            (*out)[std::size_t(y) * std::size_t(w) + std::size_t(x)] = feather > 0 ? smooth((to + expansion * quality) / wide + 0.5f) : std::clamp(to + expansion * quality + 0.5f, 0.f, 1.f);
        }
    return out;
}

// The last few drawn outlines: a mask that stands still is drawn once, not once a frame.
struct Drawn {
    std::string what;
    std::shared_ptr<const std::vector<float>> plane;
};
std::mutex g_drawnLock;
std::list<Drawn> g_drawn;
constexpr std::size_t kDrawnBytes = 96u << 20;

void keyParams(const Mask& m, float p[16]) {
    grade::Key k = m.key;
    k.invert = false;  // the mask turns the whole choice round, after it is cleaned
    grade::pack(k, 0, p);
}

}  // namespace

// ---------------------------------------------------------------- outlines
Shape ellipse(Vec2 c, Vec2 r) {
    const Vec2 k = r * 0.5522848f;
    return {{{{{c.x, c.y - r.y}, {-k.x, 0}, {k.x, 0}}, {{c.x + r.x, c.y}, {0, -k.y}, {0, k.y}}, {{c.x, c.y + r.y}, {k.x, 0}, {-k.x, 0}}, {{c.x - r.x, c.y}, {0, k.y}, {0, -k.y}}}}};
}
Shape rectangle(Vec2 c, Vec2 h) {
    return {{{{{c.x - h.x, c.y - h.y}, {}, {}}, {{c.x + h.x, c.y - h.y}, {}, {}}, {{c.x + h.x, c.y + h.y}, {}, {}}, {{c.x - h.x, c.y + h.y}, {}, {}}}}};
}

std::string shapeText(const Shape& s) {
    std::string out;
    const auto put = [&](float v) {
        char b[32];
        const float r = std::round(v * 100) / 100;
        const auto e = std::to_chars(b, b + sizeof b, r == 0 ? 0.f : r);
        out.append(b, e.ptr);
    };
    for (std::size_t o = 0; o < s.outlines.size(); ++o) {
        if (o) out += '|';
        for (std::size_t i = 0; i < s.outlines[o].size(); ++i) {
            const Knot& k = s.outlines[o][i];
            if (i) out += ';';
            put(k.at.x), out += ',', put(k.at.y);
            if (k.in.x != 0 || k.in.y != 0 || k.out.x != 0 || k.out.y != 0)
                for (const float v : {k.in.x, k.in.y, k.out.x, k.out.y}) out += ',', put(v);
        }
    }
    return out;
}

Shape shapeFrom(std::string_view text) {
    Shape s;
    const char *at = text.data(), *end = at + text.size();
    if (at == end) return s;
    s.outlines.emplace_back();
    while (at < end) {
        std::array<float, 6> v{};
        std::size_t n = 0;
        while (n < v.size()) {
            const auto r = std::from_chars(at, end, v[n]);
            if (r.ec != std::errc{} || !std::isfinite(v[n]) || std::fabs(v[n]) > 1e6f) return {};
            ++n;
            at = r.ptr;
            if (at == end || *at != ',') break;
            ++at;
        }
        if (n != 2 && n != 6) return {};
        s.outlines.back().push_back({{v[0], v[1]}, {v[2], v[3]}, {v[4], v[5]}});
        if (at == end) break;
        if (*at == '|') s.outlines.emplace_back();
        else if (*at != ';') return {};
        ++at;
    }
    return s;
}

Shape moved(const Shape& s, const std::array<double, 6>& m) {
    Shape o = s;
    const auto turn = [&](Vec2 v) { return Vec2{float(m[0] * v.x + m[1] * v.y), float(m[3] * v.x + m[4] * v.y)}; };
    for (auto& line : o.outlines)
        for (Knot& k : line) k = {turn(k.at) + Vec2{float(m[2]), float(m[5])}, turn(k.in), turn(k.out)};
    return o;
}

// ---------------------------------------------------------------- a mask
void Mask::shiftKeyframes(Time by) {
    shape.shiftKeyframes(by);
    feather.shiftKeyframes(by);
    expansion.shiftKeyframes(by);
    opacity.shiftKeyframes(by);
}

void Mask::moveKeyframes(const std::function<Time(Time)>& to) {
    shape.moveKeyframes(to);
    feather.moveKeyframes(to);
    expansion.moveKeyframes(to);
    opacity.moveKeyframes(to);
}

Json Mask::toJson() const {
    Json j = Json::object();
    j["id"] = Json(id);
    j["kind"] = kKinds[int(kind)];
    j["name"] = name;
    j["enabled"] = enabled;
    j["inverted"] = inverted;
    j["blend"] = kBlends[int(blend)];
    j["opacity"] = opacity.toJson();
    if (drawn()) {
        j["shape"] = shape.toJson();
        j["feather"] = feather.toJson();
        j["expansion"] = expansion.toJson();
        if (edge != Edge::Smooth) {
            Json e = Json::object();
            e["method"] = edge == Edge::SCurve ? "scurve" : "levels";
            e["contrast"] = edgeContrast, e["middle"] = edgeMiddle, e["black"] = edgeBlack, e["white"] = edgeWhite, e["gamma"] = edgeGamma;
            j["edge"] = std::move(e);
        }
        return j;
    }
    Json k = Json::object();
    k["hue"] = key.hue, k["hueRange"] = key.hueRange, k["hueSoft"] = key.hueSoft;
    k["satLow"] = key.satLow, k["satHigh"] = key.satHigh, k["satSoft"] = key.satSoft;
    k["lumaLow"] = key.lumaLow, k["lumaHigh"] = key.lumaHigh, k["lumaSoft"] = key.lumaSoft;
    k["blur"] = blur, k["cleanBlack"] = cleanBlack, k["cleanWhite"] = cleanWhite;
    j["key"] = std::move(k);
    return j;
}

Mask Mask::fromJson(const Json& j) {
    Mask m;
    if (j.contains("id")) m.id = j.at("id").asU64(m.id);
    m.kind = Kind(indexOf(kKinds, j.at("kind").asString()));
    m.name = j.at("name").asString();
    m.enabled = j.at("enabled").asBool(true);
    m.inverted = j.at("inverted").asBool(false);
    m.blend = Blend(indexOf(kBlends, j.at("blend").asString()));
    if (j.contains("opacity")) m.opacity.fromJson(j.at("opacity"));
    if (m.drawn()) {
        m.shape.fromJson(j.at("shape"));
        if (j.contains("feather")) m.feather.fromJson(j.at("feather"));
        if (j.contains("expansion")) m.expansion.fromJson(j.at("expansion"));
        if (const Json& e = j.at("edge"); e.isObject()) {
            const auto num = [&](const char* n, float rest, float lo, float hi) { return e.at(n).isNumber() ? std::clamp(float(e.at(n).asNumber()), lo, hi) : rest; };
            m.edge = e.at("method").asString() == "scurve" ? Edge::SCurve : e.at("method").asString() == "levels" ? Edge::Levels : Edge::Smooth;
            m.edgeContrast = num("contrast", 50, 0, 100), m.edgeMiddle = num("middle", 50, 1, 99);
            m.edgeBlack = num("black", 0, 0, 100), m.edgeWhite = num("white", 100, 0, 100), m.edgeGamma = num("gamma", 1, 0.1f, 10);
        }
        return m;
    }
    const Json& k = j.at("key");
    const auto read = [&](const char* n, float& to, float lo, float hi) {
        if (k.at(n).isNumber()) to = std::clamp(float(k.at(n).asNumber()), lo, hi);
    };
    read("hue", m.key.hue, 0, 360), read("hueRange", m.key.hueRange, 0, 180), read("hueSoft", m.key.hueSoft, 0, 180);
    read("satLow", m.key.satLow, 0, 100), read("satHigh", m.key.satHigh, 0, 100), read("satSoft", m.key.satSoft, 0, 100);
    read("lumaLow", m.key.lumaLow, 0, 100), read("lumaHigh", m.key.lumaHigh, 0, 100), read("lumaSoft", m.key.lumaSoft, 0, 100);
    read("blur", m.blur, 0, 200), read("cleanBlack", m.cleanBlack, 0, 100), read("cleanWhite", m.cleanWhite, 0, 100);
    return m;
}

bool any(std::span<const Mask> masks) {
    return std::any_of(masks.begin(), masks.end(), [](const Mask& m) { return m.enabled; });
}

// ---------------------------------------------------------------- the choice
std::shared_ptr<const std::vector<float>> coverage(const Shape& s, int w, int h, float quality, float feather, float expansion, Vec2 offset) {
    feather = std::clamp(feather, 0.f, 2000.f), expansion = std::clamp(expansion, -1000.f, 1000.f);
    std::string what = shapeText(s);
    for (const float v : {float(w), float(h), quality, feather, expansion, offset.x, offset.y}) what += ' ' + std::to_string(v);
    {
        std::lock_guard lock(g_drawnLock);
        for (auto it = g_drawn.begin(); it != g_drawn.end(); ++it)
            if (it->what == what) {
                g_drawn.splice(g_drawn.begin(), g_drawn, it);
                return g_drawn.front().plane;
            }
    }
    auto plane = draw(s, w, h, quality, feather, expansion, offset);
    std::lock_guard lock(g_drawnLock);
    g_drawn.push_front({std::move(what), plane});
    std::size_t held = 0;
    for (auto it = g_drawn.begin(); it != g_drawn.end();) {
        held += it->plane->size() * sizeof(float);
        it = held > kDrawnBytes && it != g_drawn.begin() ? g_drawn.erase(it) : std::next(it);
    }
    return plane;
}

namespace {
// What an outline chooses, with its edge as the mask asks for it.
std::shared_ptr<const std::vector<float>> edged(std::shared_ptr<const std::vector<float>> plane, const Mask& m) {
    if (m.edge == Mask::Edge::Smooth || !plane) return plane;
    auto out = std::make_shared<std::vector<float>>(*plane);
    if (m.edge == Mask::Edge::Levels) {
        const float low = m.edgeBlack / 100, over = std::max(m.edgeWhite / 100 - low, 1e-3f), power = 1 / m.edgeGamma;
        for (float& v : *out) v = std::pow(std::clamp((v - low) / over, 0.f, 1.f), power);
    } else {
        const float k = 1 + m.edgeContrast / 100 * 39, mid = m.edgeMiddle / 100;
        const auto s = [&](float v) { return 1 / (1 + std::exp(-k * (v - mid))); };
        const float a = s(0), b = s(1);
        for (float& v : *out) v = std::clamp((s(v) - a) / (b - a), 0.f, 1.f);
    }
    return out;
}
}  // namespace

std::vector<float> choice(std::span<const Mask> masks, Time t, float quality, const Image& picture, Vec2 offset) {
    const int w = picture.width(), h = picture.height();
    const std::size_t n = picture.pixelCount();
    std::vector<float> acc;
    for (const Mask& m : masks) {
        if (!m.enabled) continue;
        if (acc.empty()) acc.assign(n, m.blend == Blend::Add ? 0.f : 1.f);  // a first mask that takes away takes from everything
        const float strong = std::clamp(m.opacity.valueAt(t) / 100, 0.f, 1.f);
        std::shared_ptr<const std::vector<float>> plane;
        if (m.drawn()) {
            plane = edged(coverage(m.shape.valueAt(t), w, h, quality, m.feather.valueAt(t), m.expansion.valueAt(t), offset), m);
        } else {
            float p[16];
            keyParams(m, p);
            auto k = std::make_shared<std::vector<float>>(n);
            const float* px = picture.data();
            JobSystem::instance().parallelFor(0, n, 16384, [&](std::size_t a, std::size_t b) {
                for (std::size_t i = a; i < b; ++i) {
                    const float* c = px + i * 4;
                    (*k)[i] = c[3] > 1e-6f ? grade::key(p, {c[0] / c[3], c[1] / c[3], c[2] / c[3]}) : 0.f;
                }
            });
            if (const float r = m.blur * quality; r > 0.1f) {
                Image soft = Image::uninitialized(w, h);
                float* s = soft.data();
                for (std::size_t i = 0; i < n; ++i) s[i * 4] = s[i * 4 + 1] = s[i * 4 + 2] = (*k)[i], s[i * 4 + 3] = 1;
                soft = ops::gaussianBlur(soft, r);
                const float* o = std::as_const(soft).data();
                for (std::size_t i = 0; i < n; ++i) (*k)[i] = std::clamp(o[i * 4], 0.f, 1.f);
            }
            const float low = m.cleanBlack / 100, high = m.cleanWhite / 100;
            if (low > 0 || high < 1)
                for (float& v : *k) v = std::clamp((v - low) / std::max(high - low, 1e-3f), 0.f, 1.f);
            plane = std::move(k);
        }
        for (std::size_t i = 0; i < n; ++i) {
            const float v = (m.inverted ? 1 - (*plane)[i] : (*plane)[i]) * strong;
            acc[i] = m.blend == Blend::Subtract ? acc[i] * (1 - v) : m.blend == Blend::Intersect ? acc[i] * v : acc[i] + v - acc[i] * v;
        }
    }
    if (acc.empty()) acc.assign(n, 1.f);
    return acc;
}

ImagePtr apply(std::span<const Mask> masks, Time t, float quality, const Image& before, const Image& after, Vec2 offset) {
    const auto k = choice(masks, t, quality, before, offset);
    auto out = std::make_shared<Image>(Image::uninitialized(before.width(), before.height()));
    float* o = out->data();
    const float *a = before.data(), *b = after.data();
    JobSystem::instance().parallelFor(0, k.size(), 16384, [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i)
            for (std::size_t c = i * 4; c < i * 4 + 4; ++c) o[c] = a[c] + (b[c] - a[c]) * k[i];
    });
    return out;
}

gpu::TexturePtr apply(gpu::Device& dev, std::span<const Mask> masks, Time t, float quality, gpu::Texture& before, gpu::Texture& after, Vec2 offset) {
    const int w = before.width(), h = before.height();
    const std::size_t bytes = std::size_t(w) * std::size_t(h) * sizeof(float);
    struct Push { int w, h, mode, from, blend, invert; float opacity, low, high, pad; float p[16]; };
    const int gw = (w + 15) / 16, gh = (h + 15) / 16;
    const auto run = [&](std::vector<gpu::Texture*> tex, const Push& pc) { dev.dispatch({"mask", std::move(tex), &pc, sizeof pc, {}, gw, gh}); };
    auto acc = dev.createBytes(bytes);
    bool first = true;
    for (const Mask& m : masks) {
        if (!m.enabled) continue;
        if (first) run({acc.get()}, {w, h, 3, 0, 0, 0, m.blend == Blend::Add ? 0.f : 1.f, 0, 0, 0, {}});
        first = false;
        Push pc{w, h, 0, 0, int(m.blend), m.inverted ? 1 : 0, std::clamp(m.opacity.valueAt(t) / 100, 0.f, 1.f), 0, 1, 0, {}};
        if (m.drawn()) {
            const auto plane = edged(coverage(m.shape.valueAt(t), w, h, quality, m.feather.valueAt(t), m.expansion.valueAt(t), offset), m);
            auto tex = dev.uploadBytes(plane->data(), bytes);
            run({acc.get(), tex.get()}, pc);
            continue;
        }
        keyParams(m, pc.p);
        pc.low = m.cleanBlack / 100, pc.high = m.cleanWhite / 100;
        if (const float r = m.blur * quality; r > 0.1f) {
            auto k = dev.create(w, h);
            Push key = pc;
            key.mode = 2;
            run({k.get(), &before}, key);
            k = dev.gaussianBlur(*k, r);
            pc.from = 2;
            run({acc.get(), k.get()}, pc);
        } else {
            pc.from = 1;
            run({acc.get(), &before}, pc);
        }
    }
    auto out = dev.create(w, h);
    if (first) run({acc.get()}, {w, h, 3, 0, 0, 0, 1.f, 0, 0, 0, {}});
    run({out.get(), &before, &after, acc.get()}, {w, h, 1, 0, 0, 0, 0, 0, 0, 0, {}});
    return out;
}

Shape lerpValue(const Shape& a, const Shape& b, float t) {
    if (a.outlines.size() != b.outlines.size()) return a;
    Shape o = a;
    for (std::size_t i = 0; i < o.outlines.size(); ++i) {
        if (a.outlines[i].size() != b.outlines[i].size()) return a;
        for (std::size_t k = 0; k < o.outlines[i].size(); ++k) {
            const Knot &p = a.outlines[i][k], &q = b.outlines[i][k];
            o.outlines[i][k] = {lerp(p.at, q.at, t), lerp(p.in, q.in, t), lerp(p.out, q.out, t)};
        }
    }
    return o;
}
Json valueToJson(const Shape& v) { return Json(shapeText(v)); }
void valueFromJson(const Json& j, Shape& out) { out = shapeFrom(j.asString()); }

}  // namespace qd::mask
