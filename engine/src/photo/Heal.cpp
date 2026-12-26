// Mending a part of a picture from the rest of it: pixels brought from another place take on the light of where they come
// to (mend), that place is found by itself (likePlace), or the hole is made again out of many small pieces (remade).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "qd/core/JobSystem.h"
#include "qd/photo/Paint.h"

namespace qd::photo {
namespace {
inline uint8_t to8(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f); }

struct Dice {  // the same hole is always mended the same way
    uint32_t s = 0x9E3779B9u;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    int below(int n) { return n > 0 ? static_cast<int>(next() % static_cast<uint32_t>(n)) : 0; }
};

// `v` (w x h, three values) is known where `hole` is 0; the rest becomes the smoothest surface through what is known.
void smoothOver(std::vector<float>& v, const std::vector<uint8_t>& hole, int w, int h) {
    // First roughly, by ever smaller copies of what is known...
    struct Level { int w, h; std::vector<float> v; std::vector<float> n; };
    std::vector<Level> levels(1);
    levels[0] = {w, h, std::vector<float>(static_cast<size_t>(w) * h * 3), std::vector<float>(static_cast<size_t>(w) * h)};
    for (size_t i = 0; i < hole.size(); ++i) if (!hole[i]) { levels[0].n[i] = 1; for (size_t c = 0; c < 3; ++c) levels[0].v[i * 3 + c] = v[i * 3 + c]; }
    while (levels.back().w > 1 || levels.back().h > 1) {
        const Level& a = levels.back();
        Level b{(a.w + 1) / 2, (a.h + 1) / 2, {}, {}};
        b.v.assign(static_cast<size_t>(b.w) * b.h * 3, 0);
        b.n.assign(static_cast<size_t>(b.w) * b.h, 0);
        for (int y = 0; y < a.h; ++y)
            for (int x = 0; x < a.w; ++x) {
                const size_t i = static_cast<size_t>(y) * a.w + x, o = static_cast<size_t>(y / 2) * b.w + x / 2;
                if (a.n[i] <= 0) continue;
                b.n[o] += a.n[i];
                for (size_t c = 0; c < 3; ++c) b.v[o * 3 + c] += a.v[i * 3 + c];
            }
        levels.push_back(std::move(b));
    }
    for (Level& l : levels) for (size_t i = 0; i < l.n.size(); ++i) if (l.n[i] > 0) for (size_t c = 0; c < 3; ++c) l.v[i * 3 + c] /= l.n[i];
    for (size_t k = levels.size() - 1; k-- > 0;) {
        Level& a = levels[k];
        const Level& b = levels[k + 1];
        for (int y = 0; y < a.h; ++y)
            for (int x = 0; x < a.w; ++x) {
                const size_t i = static_cast<size_t>(y) * a.w + x;
                if (a.n[i] > 0) continue;
                const float fx = std::clamp((static_cast<float>(x) + 0.5f) / 2 - 0.5f, 0.0f, static_cast<float>(b.w - 1)), fy = std::clamp((static_cast<float>(y) + 0.5f) / 2 - 0.5f, 0.0f, static_cast<float>(b.h - 1));
                const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy), x1 = std::min(b.w - 1, x0 + 1), y1 = std::min(b.h - 1, y0 + 1);
                const float p = fx - static_cast<float>(x0), q = fy - static_cast<float>(y0);
                for (size_t c = 0; c < 3; ++c) {
                    const auto at = [&](int i0, int j0) { return b.v[(static_cast<size_t>(j0) * b.w + i0) * 3 + c]; };
                    a.v[i * 3 + c] = (at(x0, y0) * (1 - p) + at(x1, y0) * p) * (1 - q) + (at(x0, y1) * (1 - p) + at(x1, y1) * p) * q;
                }
            }
    }
    for (size_t i = 0; i < hole.size(); ++i) if (hole[i]) for (size_t c = 0; c < 3; ++c) v[i * 3 + c] = levels[0].v[i * 3 + c];
    // ...then exactly: every pixel the mean of its four neighbours.
    const int turns = std::clamp(std::max(w, h) / 2, 30, 160);
    const float over = 1.7f;
    for (int t = 0; t < turns; ++t)
        for (int half = 0; half < 2; ++half)
            for (int y = 0; y < h; ++y)
                for (int x = (y + half) & 1; x < w; x += 2) {
                    const size_t i = static_cast<size_t>(y) * w + x;
                    if (!hole[i]) continue;
                    const size_t l = x > 0 ? i - 1 : i, r = x + 1 < w ? i + 1 : i, u = y > 0 ? i - w : i, d = y + 1 < h ? i + w : i;
                    for (size_t c = 0; c < 3; ++c) { float& o = v[i * 3 + c]; o += ((v[l * 3 + c] + v[r * 3 + c] + v[u * 3 + c] + v[d * 3 + c]) / 4 - o) * over; }
                }
}
}  // namespace

void mend(Raster& on, const Rect& area, std::span<const uint8_t> cover, int byX, int byY) {
    if (area.empty() || on.channels() != 4) return;
    constexpr int pad = 2;
    const Rect r{area.x - pad, area.y - pad, area.w + 2 * pad, area.h + 2 * pad};
    std::vector<uint8_t> to = on.read(r), from = on.read({r.x + byX, r.y + byY, r.w, r.h});
    const size_t n = static_cast<size_t>(r.w) * r.h;
    std::vector<uint8_t> hole(n), part(n);
    for (int y = 0; y < area.h; ++y)
        for (int x = 0; x < area.w; ++x) { const uint8_t c = cover[static_cast<size_t>(y) * area.w + x]; const size_t i = static_cast<size_t>(y + pad) * r.w + x + pad; part[i] = c; hole[i] = c > 0; }
    // How much lighter or darker each channel is here than there, known round the hole and spread smoothly over it.
    std::vector<float> apart(n * 3);
    for (size_t i = 0; i < n; ++i) {
        if (!to[i * 4 + 3] || !from[i * 4 + 3]) { if (!hole[i]) hole[i] = 2; continue; }
        for (size_t c = 0; c < 3; ++c) apart[i * 3 + c] = static_cast<float>(to[i * 4 + c]) - from[i * 4 + c];
    }
    smoothOver(apart, hole, r.w, r.h);
    for (size_t i = 0; i < n; ++i) {
        if (!part[i] || !from[i * 4 + 3]) continue;
        const float a = part[i] / 255.0f;
        uint8_t* o = to.data() + i * 4;
        for (size_t c = 0; c < 3; ++c) { const float want = std::clamp(from[i * 4 + c] + apart[i * 3 + c], 0.0f, 255.0f); o[c] = o[3] ? to8(o[c] + (want - o[c]) * a) : to8(want); }
        o[3] = std::max(o[3], to8(255 * a * from[i * 4 + 3] / 255.0f));
    }
    on.write(r, to.data());
}

std::optional<std::array<int, 2>> likePlace(const Raster& on, const Rect& area, std::span<const uint8_t> cover, const Rect& within) {
    if (area.empty()) return std::nullopt;
    constexpr int pad = 5;
    // The ring of pixels round the hole that both places must agree on.
    const Rect r{area.x - pad, area.y - pad, area.w + 2 * pad, area.h + 2 * pad};
    const auto covered = [&](int x, int y) { x -= pad; y -= pad; return x >= 0 && y >= 0 && x < area.w && y < area.h && cover[static_cast<size_t>(y) * area.w + x] > 0; };
    const int far = std::clamp(std::max(area.w, area.h) * 3, 48, 900);
    const Rect window = intersect({r.x - far, r.y - far, r.w + 2 * far, r.h + 2 * far}, within);
    if (window.empty()) return std::nullopt;
    const std::vector<uint8_t> px = on.read(window);
    const auto at = [&](int x, int y) -> const uint8_t* { return x >= window.x && y >= window.y && x < window.right() && y < window.bottom() ? px.data() + (static_cast<size_t>(y - window.y) * window.w + (x - window.x)) * 4 : nullptr; };
    std::vector<std::array<int, 2>> ring;
    std::vector<std::array<int, 2>> inner;
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            if (covered(x, y)) { inner.push_back({x, y}); continue; }
            bool near = false;
            for (int j = -pad; j <= pad && !near; ++j) for (int i = -pad; i <= pad && !near; ++i) near = covered(x + i, y + j);
            if (const uint8_t* p = at(r.x + x, r.y + y); near && p && p[3]) ring.push_back({x, y});
        }
    if (ring.empty()) return std::nullopt;
    const auto thin = [](std::vector<std::array<int, 2>>& v, size_t most) { if (v.size() <= most) return; std::vector<std::array<int, 2>> out; for (size_t i = 0; i < most; ++i) out.push_back(v[i * v.size() / most]); v = std::move(out); };
    thin(ring, 260);
    thin(inner, 60);
    const auto cost = [&](int dx, int dy, float best) {
        for (const auto& [x, y] : inner) { const uint8_t* p = at(r.x + x + dx, r.y + y + dy); if (!p || !p[3] || covered(x + dx, y + dy)) return std::numeric_limits<float>::max(); }
        float sum = 0;
        for (const auto& [x, y] : ring) {
            const uint8_t *a = at(r.x + x, r.y + y), *b = at(r.x + x + dx, r.y + y + dy);
            if (!b || !b[3] || covered(x + dx, y + dy)) return std::numeric_limits<float>::max();
            for (int c = 0; c < 3; ++c) { const float d = static_cast<float>(a[c]) - b[c]; sum += d * d; }
            if (sum > best) return sum;
        }
        return sum + std::hypot(static_cast<float>(dx), static_cast<float>(dy)) * static_cast<float>(ring.size()) * 0.02f;  // of two alike, the nearer
    };
    float best = std::numeric_limits<float>::max();
    std::array<int, 2> where{};
    const int step = std::max(2, far / 28);
    for (int dy = -far; dy <= far; dy += step) for (int dx = -far; dx <= far; dx += step) if (const float c = cost(dx, dy, best); c < best) { best = c; where = {dx, dy}; }
    if (best == std::numeric_limits<float>::max()) return std::nullopt;
    for (int s = step / 2; s >= 1; s /= 2)
        for (bool moved = true; moved;) {
            moved = false;
            for (const auto& [i, j] : {std::pair{-s, 0}, {s, 0}, {0, -s}, {0, s}, {-s, -s}, {s, s}, {-s, s}, {s, -s}})
                if (const float c = cost(where[0] + i, where[1] + j, best); c < best) { best = c; where = {where[0] + i, where[1] + j}; moved = true; }
        }
    return where;
}

// ---------------------------------------------------------------- the hole made again from pieces

namespace {
constexpr int kReach = 3;  // a piece is 7 x 7
struct Page {
    int w = 0, h = 0;
    std::vector<float> rgb;
    std::vector<uint8_t> hole, whole;  // to be made; and may be the middle of a piece that is taken
    std::vector<float> trust;          // what was there counts fully, what is being made the less the deeper it lies
};
Page smaller(const Page& a) {
    Page b;
    b.w = (a.w + 1) / 2;
    b.h = (a.h + 1) / 2;
    b.rgb.assign(static_cast<size_t>(b.w) * b.h * 3, 0);
    b.hole.assign(static_cast<size_t>(b.w) * b.h, 0);
    for (int y = 0; y < b.h; ++y)
        for (int x = 0; x < b.w; ++x) {
            const size_t o = static_cast<size_t>(y) * b.w + x;
            float n = 0;
            int holes = 0;
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 2; ++i) {
                    const int ax = std::min(a.w - 1, 2 * x + i), ay = std::min(a.h - 1, 2 * y + j);
                    const size_t q = static_cast<size_t>(ay) * a.w + ax;
                    if (a.hole[q]) { ++holes; continue; }
                    ++n;
                    for (size_t c = 0; c < 3; ++c) b.rgb[o * 3 + c] += a.rgb[q * 3 + c];
                }
            if (n > 0) for (size_t c = 0; c < 3; ++c) b.rgb[o * 3 + c] /= n;
            b.hole[o] = holes >= 2;
        }
    return b;
}
void findWhole(Page& p, const std::vector<uint8_t>* clear) {
    p.whole.assign(p.hole.size(), 0);
    // How many pixels that cannot be taken lie in each piece, by running sums.
    std::vector<int> sum(static_cast<size_t>(p.w + 1) * (p.h + 1));
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) { const size_t i = static_cast<size_t>(y) * p.w + x; sum[static_cast<size_t>(y + 1) * (p.w + 1) + x + 1] = (p.hole[i] || (clear && (*clear)[i])) + sum[static_cast<size_t>(y) * (p.w + 1) + x + 1] + sum[static_cast<size_t>(y + 1) * (p.w + 1) + x] - sum[static_cast<size_t>(y) * (p.w + 1) + x]; }
    for (int y = kReach; y < p.h - kReach; ++y)
        for (int x = kReach; x < p.w - kReach; ++x) {
            const auto at = [&](int i, int j) { return sum[static_cast<size_t>(j) * (p.w + 1) + i]; };
            p.whole[static_cast<size_t>(y) * p.w + x] = at(x + kReach + 1, y + kReach + 1) - at(x - kReach, y + kReach + 1) - at(x + kReach + 1, y - kReach) + at(x - kReach, y - kReach) == 0;
        }
}
using Spot = std::array<int, 2>;
void findTrust(Page& p) {
    std::vector<int> deep(p.hole.size());
    const auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= p.w || y >= p.h ? 1 << 20 : deep[static_cast<size_t>(y) * p.w + x]; };
    for (int y = 0; y < p.h; ++y) for (int x = 0; x < p.w; ++x) { const size_t i = static_cast<size_t>(y) * p.w + x; deep[i] = p.hole[i] ? std::min({at(x - 1, y), at(x, y - 1), at(x - 1, y - 1), at(x + 1, y - 1)}) + 1 : 0; }
    for (int y = p.h - 1; y >= 0; --y) for (int x = p.w - 1; x >= 0; --x) { const size_t i = static_cast<size_t>(y) * p.w + x; if (p.hole[i]) deep[i] = std::min(deep[i], std::min({at(x + 1, y), at(x, y + 1), at(x + 1, y + 1), at(x - 1, y + 1)}) + 1); }
    p.trust.resize(deep.size());
    for (size_t i = 0; i < deep.size(); ++i) p.trust[i] = std::max(0.05f, std::pow(0.8f, static_cast<float>(std::min(deep[i], 40))));
}
float unlike(const Page& p, int ax, int ay, const Spot& b, float best) {
    // Ground is near ground and sky beside sky: of places alike, the one that lies about as high is meant.
    float sum = (std::fabs(static_cast<float>(b[1] - ay)) * 2 + std::fabs(static_cast<float>(b[0] - ax)) * 0.5f) / static_cast<float>(p.h) * 14000;
    for (int j = -kReach; j <= kReach; ++j) {
        const int y = std::clamp(ay + j, 0, p.h - 1);
        const float* q = p.rgb.data() + (static_cast<size_t>(b[1] + j) * p.w + (b[0] - kReach)) * 3;
        for (int i = -kReach; i <= kReach; ++i, q += 3) {
            const size_t o = static_cast<size_t>(y) * p.w + std::clamp(ax + i, 0, p.w - 1);
            const float* a = p.rgb.data() + o * 3;
            const float d0 = a[0] - q[0], d1 = a[1] - q[1], d2 = a[2] - q[2];
            sum += (d0 * d0 + d1 * d1 + d2 * d2) * p.trust[o];
        }
        if (sum >= best) return sum;
    }
    return sum;
}
}  // namespace

bool remade(Raster& on, const Rect& whole_, std::span<const uint8_t> given, const Rect& within) {
    const Rect area = intersect(whole_, within);
    if (area.empty() || on.channels() != 4) return false;
    std::vector<uint8_t> cover(static_cast<size_t>(area.w) * area.h);
    for (int y = 0; y < area.h; ++y) std::copy_n(given.data() + static_cast<size_t>(area.y - whole_.y + y) * whole_.w + (area.x - whole_.x), area.w, cover.data() + static_cast<size_t>(y) * area.w);
    const int pad = std::clamp(std::max(area.w, area.h), 60, 700);
    const Rect r = intersect({area.x - pad, area.y - pad, area.w + 2 * pad, area.h + 2 * pad}, within);
    const std::vector<uint8_t> px = on.read(r);
    Page full;
    full.w = r.w;
    full.h = r.h;
    const size_t n = static_cast<size_t>(r.w) * r.h;
    full.rgb.resize(n * 3);
    full.hole.assign(n, 0);
    std::vector<uint8_t> clear(n);
    size_t missing = 0;
    for (size_t i = 0; i < n; ++i) { for (size_t c = 0; c < 3; ++c) full.rgb[i * 3 + c] = px[i * 4 + c]; clear[i] = px[i * 4 + 3] < 250; }
    for (int y = 0; y < area.h; ++y)
        for (int x = 0; x < area.w; ++x) {
            const int qx = area.x + x - r.x, qy = area.y + y - r.y;
            if (!cover[static_cast<size_t>(y) * area.w + x] || qx < 0 || qy < 0 || qx >= r.w || qy >= r.h) continue;
            full.hole[static_cast<size_t>(qy) * r.w + qx] = 1;
            ++missing;
        }
    if (!missing) return false;

    std::vector<Page> levels{std::move(full)};
    while (levels.size() < 9 && std::min(levels.back().w, levels.back().h) > 40) {
        Page next = smaller(levels.back());
        findWhole(next, nullptr);
        if (std::ranges::count(next.whole, uint8_t{1}) < 60) break;
        const bool more = std::ranges::count(next.hole, uint8_t{1}) > 30;
        levels.push_back(std::move(next));
        if (!more) break;
    }
    Dice dice;
    std::vector<Spot> from;  // for each pixel near the hole, the middle of the piece most like what is round it
    int pw = 0, ph = 0;
    std::vector<Spot> origin;  // which pixel each one of the hole was, at the full size
    for (size_t k = levels.size(); k-- > 0;) {
        Page& p = levels[k];
        findWhole(p, k == 0 ? &clear : nullptr);
        findTrust(p);
        if (k == 0) origin.assign(p.hole.size(), Spot{-1, -1});
        std::vector<Spot> sources;
        for (int y = 0; y < p.h; ++y) for (int x = 0; x < p.w; ++x) if (p.whole[static_cast<size_t>(y) * p.w + x]) sources.push_back({x, y});
        if (sources.empty()) return false;
        const auto whole = [&](const Spot& s) { return s[0] >= 0 && s[1] >= 0 && s[0] < p.w && s[1] < p.h && p.whole[static_cast<size_t>(s[1]) * p.w + s[0]]; };
        const auto any = [&] { return sources[static_cast<size_t>(dice.below(static_cast<int>(sources.size())))]; };
        // The pixels whose piece reaches into the hole.
        std::vector<Spot> list;
        for (int y = 0; y < p.h; ++y)
            for (int x = 0; x < p.w; ++x) {
                bool near = false;
                for (int j = -kReach; j <= kReach && !near; ++j) for (int i = -kReach; i <= kReach && !near; ++i) { const int qx = x + i, qy = y + j; near = qx >= 0 && qy >= 0 && qx < p.w && qy < p.h && p.hole[static_cast<size_t>(qy) * p.w + qx]; }
                if (near) list.push_back({x, y});
            }
        std::vector<Spot> now(p.hole.size(), Spot{-1, -1});
        std::vector<float> cost(p.hole.size(), std::numeric_limits<float>::max());
        const bool first = from.empty();
        for (const Spot& t : list) {
            Spot s = any();
            if (!first) { const Spot& was = from[static_cast<size_t>(std::min(ph - 1, t[1] / 2)) * pw + std::min(pw - 1, t[0] / 2)]; const Spot up{was[0] * 2 + t[0] % 2, was[1] * 2 + t[1] % 2}; if (was[0] >= 0 && whole(up)) s = up; }
            now[static_cast<size_t>(t[1]) * p.w + t[0]] = s;
        }
        if (first) {
            // From the rim inwards, ring by ring, each pixel from the place most like what is known round it by then.
            const std::vector<float> full_ = p.trust;
            for (size_t i = 0; i < p.hole.size(); ++i) if (p.hole[i]) p.trust[i] = 0;
            std::vector<uint8_t> left = p.hole;
            for (bool more = true; more;) {
                more = false;
                std::vector<std::pair<size_t, Spot>> ring;
                for (int y = 0; y < p.h; ++y)
                    for (int x = 0; x < p.w; ++x) {
                        const size_t i = static_cast<size_t>(y) * p.w + x;
                        if (!left[i]) continue;
                        const auto known = [&](int qx, int qy) { return qx >= 0 && qy >= 0 && qx < p.w && qy < p.h && !left[static_cast<size_t>(qy) * p.w + qx]; };
                        if (!known(x - 1, y) && !known(x + 1, y) && !known(x, y - 1) && !known(x, y + 1)) continue;
                        float best = std::numeric_limits<float>::max();
                        Spot place = sources[0];
                        const size_t skip = sources.size() / 6000 + 1;
                        for (size_t q = 0; q < sources.size(); q += skip) if (const float c = unlike(p, x, y, sources[q], best); c < best) { best = c; place = sources[q]; }
                        ring.emplace_back(i, place);
                    }
                for (const auto& [i, s] : ring) {
                    const size_t q = static_cast<size_t>(s[1]) * p.w + s[0];
                    for (size_t c = 0; c < 3; ++c) p.rgb[i * 3 + c] = p.rgb[q * 3 + c];
                    p.trust[i] = full_[i];
                    left[i] = 0;
                    now[i] = s;
                    more = true;
                }
            }
            p.trust = full_;
        }
        // Each pixel is one that was there, from the piece that suits it best: a mean of many would melt into fog, and fog
        // is then most like the smoothest place in the picture.
        const auto vote = [&] {
            std::vector<float> made(p.rgb), least(p.hole.size(), std::numeric_limits<float>::max());
            for (const Spot& t : list) {
                const size_t ti = static_cast<size_t>(t[1]) * p.w + t[0];
                const Spot s = now[ti];
                if (s[0] < 0) continue;
                const float d = cost[ti] == std::numeric_limits<float>::max() ? 1e6f : cost[ti] / 49;
                for (int j = -kReach; j <= kReach; ++j)
                    for (int i = -kReach; i <= kReach; ++i) {
                        const int x = t[0] + i, y = t[1] + j;
                        if (x < 0 || y < 0 || x >= p.w || y >= p.h) continue;
                        const size_t o = static_cast<size_t>(y) * p.w + x;
                        if (!p.hole[o]) continue;
                        const float at = d + static_cast<float>(i * i + j * j) * 6;
                        if (at >= least[o]) continue;
                        least[o] = at;
                        if (k == 0) origin[o] = {s[0] + i, s[1] + j};
                        const size_t q = static_cast<size_t>(s[1] + j) * p.w + (s[0] + i);
                        for (size_t c = 0; c < 3; ++c) made[o * 3 + c] = p.rgb[q * 3 + c];
                    }
            }
            p.rgb = std::move(made);
        };
        if (!first) vote();
        const int turns = k == 0 ? (missing > 120000 ? 1 : 2) : k == 1 ? 4 : 8;
        for (int t = 0; t < turns; ++t) {
            for (const Spot& at : list) { const size_t i = static_cast<size_t>(at[1]) * p.w + at[0]; cost[i] = unlike(p, at[0], at[1], now[i], std::numeric_limits<float>::max()); }
            for (int pass = 0; pass < 2; ++pass) {
                const int way = pass ? 1 : -1;
                for (size_t m = 0; m < list.size(); ++m) {
                    const Spot at = pass ? list[list.size() - 1 - m] : list[m];
                    const size_t i = static_cast<size_t>(at[1]) * p.w + at[0];
                    const auto attempt = [&](const Spot& s) { if (!whole(s) || s == now[i]) return; if (const float c = unlike(p, at[0], at[1], s, cost[i]); c < cost[i]) { cost[i] = c; now[i] = s; } };
                    for (const Spot& side : {Spot{way, 0}, Spot{0, way}}) {  // what suits the pixel beside it may suit it too
                        const int x = at[0] + side[0], y = at[1] + side[1];
                        if (x < 0 || y < 0 || x >= p.w || y >= p.h) continue;
                        if (const Spot& s = now[static_cast<size_t>(y) * p.w + x]; s[0] >= 0) attempt({s[0] - side[0], s[1] - side[1]});
                    }
                    attempt(any());
                    for (int reach = std::max(p.w, p.h) / 2; reach > 1; reach /= 3) attempt({now[i][0] + dice.below(2 * reach + 1) - reach, now[i][1] + dice.below(2 * reach + 1) - reach});
                }
            }
            vote();
        }
        from = std::move(now);
        pw = p.w;
        ph = p.h;
    }
    // The pieces keep what goes on inside them and give up their own light, so that no edge shows where two meet.
    Page& done = levels[0];
    {
        const std::vector<float> was = done.rgb;
        struct Tie { size_t i; std::array<size_t, 4> beside; int n; std::array<float, 3> want; };  // want: what the steps to those beside it add up to
        std::vector<Tie> ties;
        for (int y = 0; y < done.h; ++y)
            for (int x = 0; x < done.w; ++x) {
                const size_t i = static_cast<size_t>(y) * done.w + x;
                if (!done.hole[i] || origin[i][0] < 0) continue;
                Tie t{i, {}, 0, {}};
                for (const auto& [dx, dy] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) {
                    const int bx = x + dx, by = y + dy;
                    if (bx < 0 || by < 0 || bx >= done.w || by >= done.h) continue;
                    const size_t q = static_cast<size_t>(by) * done.w + bx;
                    if (!done.hole[q] && clear[q]) continue;
                    std::array<float, 3> d{};
                    int known = 0;
                    const auto step = [&](const Spot& s, int ex, int ey, float sign) {  // the same step where the piece came from
                        const int ax = s[0] + ex, ay = s[1] + ey;
                        if (s[0] < 0 || ax < 0 || ay < 0 || ax >= done.w || ay >= done.h) return;
                        const size_t m = static_cast<size_t>(s[1]) * done.w + s[0], o = static_cast<size_t>(ay) * done.w + ax;
                        if (done.hole[m] || done.hole[o] || clear[m] || clear[o]) return;
                        for (size_t c = 0; c < 3; ++c) d[c] += (was[m * 3 + c] - was[o * 3 + c]) * sign;
                        ++known;
                    };
                    step(origin[i], dx, dy, 1);
                    if (done.hole[q]) step(origin[q], -dx, -dy, -1);
                    if (known) for (float& v : d) v /= static_cast<float>(known);
                    // Where the rim is another thing altogether, not the same in another light, its colour stays out.
                    if (!done.hole[q]) { float off = 0; for (size_t c = 0; c < 3; ++c) off = std::max(off, std::fabs(was[i * 3 + c] - d[c] - was[q * 3 + c])); if (off > 24) continue; }
                    t.beside[static_cast<size_t>(t.n++)] = q;
                    for (size_t c = 0; c < 3; ++c) t.want[c] += d[c];
                }
                if (t.n) ties.push_back(t);
            }
        for (int k = 0; k < 140; ++k)
            for (size_t m = 0; m < ties.size(); ++m) {
                const Tie& t = ties[k % 2 ? ties.size() - 1 - m : m];
                for (size_t c = 0; c < 3; ++c) {
                    float around = t.want[c];
                    for (int n_ = 0; n_ < t.n; ++n_) around += done.rgb[t.beside[static_cast<size_t>(n_)] * 3 + c];
                    float& o = done.rgb[t.i * 3 + c];
                    o += (around / static_cast<float>(t.n) - o) * 1.5f;
                }
            }
    }
    std::vector<uint8_t> out = on.read(area);
    for (int y = 0; y < area.h; ++y)
        for (int x = 0; x < area.w; ++x) {
            const int qx = area.x + x - r.x, qy = area.y + y - r.y;
            const uint8_t c = cover[static_cast<size_t>(y) * area.w + x];
            if (!c || qx < 0 || qy < 0 || qx >= r.w || qy >= r.h) continue;
            uint8_t* o = out.data() + (static_cast<size_t>(y) * area.w + x) * 4;
            const float a = c / 255.0f;
            for (size_t k = 0; k < 3; ++k) { const float v = done.rgb[(static_cast<size_t>(qy) * r.w + qx) * 3 + k]; o[k] = o[3] ? to8(o[k] + (v - o[k]) * a) : to8(v); }
            o[3] = std::max(o[3], c);
        }
    on.write(area, out.data());
    return true;
}

} // namespace qd::photo
