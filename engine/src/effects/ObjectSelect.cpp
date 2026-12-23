#include "qd/effects/ObjectSelect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <numeric>

#include "qd/image/FrameInterp.h"
#include "qd/image/ImageOps.h"

namespace qd::object {
namespace {

using V3 = std::array<float, 3>;

// A small copy in code values, where a step looks as large in the dark as in the light.
struct Small {
    int w = 0, h = 0;
    std::vector<V3> px;
};
Small small(const Image& in, int size) {
    const float k = std::min(1.f, float(size) / float(std::max(in.width(), in.height())));
    const int w = std::max(8, int(std::lround(float(in.width()) * k))), h = std::max(8, int(std::lround(float(in.height()) * k)));
    const Image s = w == in.width() && h == in.height() ? in : ops::resize(in, w, h);
    Small o{w, h, std::vector<V3>(std::size_t(w) * std::size_t(h))};
    const float* p = s.data();
    for (std::size_t i = 0; i < o.px.size(); ++i)
        for (std::size_t c = 0; c < 3; ++c) o.px[i][c] = linearToSrgb(std::clamp(p[i * 4 + c], 0.f, 1.f));
    return o;
}

// ---------------------------------------------------------------- colours
struct Colours {
    static constexpr std::size_t kCount = 5;
    struct One {
        double weight = 0;
        std::array<double, 3> mean{};
        std::array<double, 6> inverse{};  // of the covariance: xx xy xz yy yz zz
        double log = 0;                   // -log(weight) + half the log of the determinant
    };
    std::array<One, kCount> one;

    double cost(const V3& c, std::size_t i) const {
        const One& g = one[i];
        if (g.weight <= 0) return 1e9;
        const double x = c[0] - g.mean[0], y = c[1] - g.mean[1], z = c[2] - g.mean[2];
        const auto& v = g.inverse;
        return g.log + 0.5 * (x * (v[0] * x + 2 * v[1] * y + 2 * v[2] * z) + y * (v[3] * y + 2 * v[4] * z) + v[5] * z * z);
    }
    double cost(const V3& c) const {
        double sum = 0, best = 1e9;
        std::array<double, kCount> each;
        for (std::size_t i = 0; i < kCount; ++i) best = std::min(best, each[i] = cost(c, i));
        for (const double e : each) sum += std::exp(best - e);
        return best - std::log(std::max(sum, 1e-300));
    }
    std::size_t nearest(const V3& c) const {
        std::size_t at = 0;
        for (std::size_t i = 1; i < kCount; ++i)
            if (cost(c, i) < cost(c, at)) at = i;
        return at;
    }
    void learn(const std::vector<V3>& px, const std::vector<std::size_t>& of) {
        for (std::size_t g = 0; g < kCount; ++g) {
            double n = 0, m[3]{}, s[6]{};
            for (std::size_t i = 0; i < px.size(); ++i)
                if (of[i] == g) {
                    ++n;
                    for (std::size_t c = 0; c < 3; ++c) m[c] += px[i][c];
                }
            One& o = one[g] = {};
            if (n < 4) continue;
            for (std::size_t c = 0; c < 3; ++c) o.mean[c] = m[c] / n;
            for (std::size_t i = 0; i < px.size(); ++i)
                if (of[i] == g) {
                    const double x = px[i][0] - o.mean[0], y = px[i][1] - o.mean[1], z = px[i][2] - o.mean[2];
                    s[0] += x * x, s[1] += x * y, s[2] += x * z, s[3] += y * y, s[4] += y * z, s[5] += z * z;
                }
            for (double& v : s) v /= n;
            s[0] += 4e-4, s[3] += 4e-4, s[5] += 4e-4;  // grain, so that one flat colour is not a needle
            const double a = s[3] * s[5] - s[4] * s[4], b = s[2] * s[4] - s[1] * s[5], c = s[1] * s[4] - s[2] * s[3], det = s[0] * a + s[1] * b + s[2] * c;
            o.inverse = {a / det, b / det, c / det, (s[0] * s[5] - s[2] * s[2]) / det, (s[1] * s[2] - s[0] * s[4]) / det, (s[0] * s[3] - s[1] * s[1]) / det};
            o.weight = n / double(px.size());
            o.log = -std::log(o.weight) + 0.5 * std::log(det);
        }
    }
    explicit Colours(const std::vector<V3>& px) {
        if (px.empty()) return;
        // Farthest first, then a few rounds of k-means.
        std::array<V3, kCount> at{};
        at[0] = px[px.size() / 2];
        for (std::size_t g = 1; g < kCount; ++g) {
            float far = -1;
            for (std::size_t i = 0; i < px.size(); i += std::max<std::size_t>(1, px.size() / 4000)) {
                float d = 1e9f;
                for (std::size_t k = 0; k < g; ++k) d = std::min(d, apart(px[i], at[k]));
                if (d > far) far = d, at[g] = px[i];
            }
        }
        std::vector<std::size_t> of(px.size());
        for (int round = 0; round < 6; ++round) {
            std::array<std::array<double, 4>, kCount> sum{};
            for (std::size_t i = 0; i < px.size(); ++i) {
                std::size_t b = 0;
                for (std::size_t g = 1; g < kCount; ++g)
                    if (apart(px[i], at[g]) < apart(px[i], at[b])) b = g;
                of[i] = b;
                for (std::size_t c = 0; c < 3; ++c) sum[b][c] += px[i][c];
                ++sum[b][3];
            }
            for (std::size_t g = 0; g < kCount; ++g)
                if (sum[g][3] > 0)
                    for (std::size_t c = 0; c < 3; ++c) at[g][c] = float(sum[g][c] / sum[g][3]);
        }
        learn(px, of);
    }
    void relearn(const std::vector<V3>& px) {
        if (px.size() < 8) return;
        std::vector<std::size_t> of(px.size());
        for (std::size_t i = 0; i < px.size(); ++i) of[i] = nearest(px[i]);
        learn(px, of);
    }
    static float apart(const V3& a, const V3& b) { return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]); }
};

// ---------------------------------------------------------------- the cheapest cut of a grid (Boykov-Kolmogorov)
// Two trees grow from the two ends over pipes with room left; where they meet, what fits is sent, and the branches that
// lost their pipe look for another parent.
class Cut {
public:
    static constexpr int kSides = 8;
    static constexpr int kDx[kSides] = {1, -1, 0, 0, 1, -1, 1, -1}, kDy[kSides] = {0, 0, 1, -1, 1, -1, -1, 1};  // i and i ^ 1 are opposite
    Cut(int w, int h) : m_w(w), m_h(h), m_n(std::size_t(w) * std::size_t(h)), m_cap(m_n * kSides), m_end(m_n), m_parent(m_n, kNone), m_tree(m_n), m_stamp(m_n), m_far(m_n), m_waits(m_n) {}
    void side(std::size_t i, int s, float c) { m_cap[i * kSides + std::size_t(s)] = c; }
    void ends(std::size_t i, float toObject, float toRest) { m_end[i] = toObject - toRest; }  // what both ends share flows at once

    // True where a pixel stays with the object.
    std::vector<char> solve() {
        for (std::size_t i = 0; i < m_n; ++i)
            if (m_end[i] != 0) m_tree[i] = m_end[i] > 0 ? 1 : 2, m_parent[i] = kRoot, m_far[i] = 1, wait(i);
        while (!m_active.empty()) {
            const std::size_t i = m_active.front();
            if (!m_tree[i]) { m_active.pop_front(), m_waits[i] = 0; continue; }
            std::size_t a = 0, b = 0;
            int s = -1;
            for (int k = 0; k < kSides && s < 0; ++k) {
                std::size_t j;
                if (!step(i, k, j) || (m_tree[i] == 1 ? cap(i, k) : cap(j, k ^ 1)) <= 0) continue;
                if (!m_tree[j]) {
                    m_tree[j] = m_tree[i], m_parent[j] = std::int8_t(k ^ 1), m_stamp[j] = m_stamp[i], m_far[j] = m_far[i] + 1;
                    wait(j);
                } else if (m_tree[j] != m_tree[i]) {
                    s = m_tree[i] == 1 ? k : k ^ 1, a = m_tree[i] == 1 ? i : j, b = m_tree[i] == 1 ? j : i;
                } else if (m_stamp[j] <= m_stamp[i] && m_far[j] > m_far[i] + 1 && m_parent[j] != kRoot) {
                    m_parent[j] = std::int8_t(k ^ 1), m_stamp[j] = m_stamp[i], m_far[j] = m_far[i] + 1;
                }
            }
            if (s < 0) { m_active.pop_front(), m_waits[i] = 0; continue; }
            ++m_time;
            send(a, b, s);
            adopt();
        }
        std::vector<char> in(m_n);
        for (std::size_t i = 0; i < m_n; ++i) in[i] = m_tree[i] == 1;
        return in;
    }

private:
    static constexpr std::int8_t kNone = -1, kRoot = -2;
    float& cap(std::size_t i, int s) { return m_cap[i * kSides + std::size_t(s)]; }
    bool step(std::size_t i, int s, std::size_t& to) const {
        const int x = int(i % std::size_t(m_w)) + kDx[s], y = int(i / std::size_t(m_w)) + kDy[s];
        if (x < 0 || y < 0 || x >= m_w || y >= m_h) return false;
        to = std::size_t(y) * std::size_t(m_w) + std::size_t(x);
        return true;
    }
    void wait(std::size_t i) {
        if (!m_waits[i]) m_waits[i] = 1, m_active.push_back(i);
    }
    void send(std::size_t a, std::size_t b, int s) {
        float fits = cap(a, s);
        const auto along = [&](std::size_t i, bool from, auto&& each) {  // the pipes between i and its end
            while (m_parent[i] != kRoot) {
                std::size_t up = 0;
                const int k = m_parent[i];
                step(i, k, up);
                each(from ? cap(up, k ^ 1) : cap(i, k), from ? cap(i, k) : cap(up, k ^ 1), i);
                i = up;
            }
            return i;
        };
        const auto measure = [&](float& c, float&, std::size_t) { fits = std::min(fits, c); };
        const std::size_t ra = along(a, true, measure), rb = along(b, false, measure);
        fits = std::min({fits, m_end[ra], -m_end[rb]});
        cap(a, s) -= fits, cap(b, s ^ 1) += fits;
        const auto flow = [&](float& c, float& back, std::size_t i) {
            c -= fits, back += fits;
            if (c <= 1e-7f) c = 0, orphan(i);
        };
        along(a, true, flow), along(b, false, flow);
        m_end[ra] -= fits, m_end[rb] += fits;
        if (m_end[ra] <= 1e-7f) m_end[ra] = 0, orphan(ra);
        if (-m_end[rb] <= 1e-7f) m_end[rb] = 0, orphan(rb);
    }
    // Not cut from its parent until the walk that found it is over: marked now, looked after in adopt().
    void orphan(std::size_t i) { m_orphans.push_back(i); }
    void adopt() {
        for (const std::size_t i : m_orphans) m_parent[i] = kNone;
        while (!m_orphans.empty()) {
            const std::size_t i = m_orphans.front();
            m_orphans.pop_front();
            int best = -1, far = std::numeric_limits<int>::max();
            for (int k = 0; k < kSides; ++k) {
                std::size_t j;
                if (!step(i, k, j) || m_tree[j] != m_tree[i] || m_parent[j] == kNone || (m_tree[i] == 1 ? cap(j, k ^ 1) : cap(i, k)) <= 0) continue;
                const int d = depth(j);
                if (d < far) far = d, best = k;
            }
            if (best >= 0) {
                m_parent[i] = std::int8_t(best), m_stamp[i] = m_time, m_far[i] = far + 1;
                continue;
            }
            for (int k = 0; k < kSides; ++k) {
                std::size_t j;
                if (!step(i, k, j) || m_tree[j] != m_tree[i]) continue;
                if ((m_tree[i] == 1 ? cap(j, k ^ 1) : cap(i, k)) > 0) wait(j);
                if (m_parent[j] == (k ^ 1)) m_parent[j] = kNone, m_orphans.push_back(j);
            }
            m_tree[i] = 0;
        }
    }
    // Steps to the end, or "never" when the way up is broken.
    int depth(std::size_t i) {
        int d = 0;
        std::size_t at = i;
        while (m_stamp[at] != m_time) {
            if (m_parent[at] == kNone) return std::numeric_limits<int>::max();
            ++d;
            if (m_parent[at] == kRoot) {
                m_stamp[at] = m_time, m_far[at] = 1;
                --d;
                break;
            }
            step(at, m_parent[at], at);
        }
        const int all = d + m_far[at];
        for (std::size_t j = i; m_stamp[j] != m_time; --d) {
            m_stamp[j] = m_time, m_far[j] = d + m_far[at];
            step(j, m_parent[j], j);
        }
        return all;
    }

    int m_w, m_h;
    std::size_t m_n;
    std::vector<float> m_cap, m_end;
    std::vector<std::int8_t> m_parent;
    std::vector<char> m_tree;
    std::vector<int> m_stamp, m_far;
    std::vector<char> m_waits;
    std::deque<std::size_t> m_active, m_orphans;
    int m_time = 0;
};

// ---------------------------------------------------------------- the boundary
enum : char { Rest, MaybeRest, MaybeObject, Object };

std::vector<char> cutOnce(const Small& s, const std::vector<char>& known, const Colours& object, const Colours& rest) {
    const std::size_t w = std::size_t(s.w);
    double sum = 0;
    std::size_t n = 0;
    for (int y = 0; y + 1 < s.h; ++y)
        for (int x = 0; x + 1 < s.w; ++x, n += 2) {
            const std::size_t i = std::size_t(y) * w + std::size_t(x);
            sum += Colours::apart(s.px[i], s.px[i + 1]) + Colours::apart(s.px[i], s.px[i + w]);
        }
    const double beta = 1 / std::max(2 * sum / double(std::max<std::size_t>(n, 1)), 1e-6);
    constexpr float kEdge = 50, kSure = 1e4f;
    Cut cut(s.w, s.h);
    for (std::size_t i = 0; i < s.px.size(); ++i) {
        const int x = int(i % w), y = int(i / w);
        for (int k = 0; k < Cut::kSides; ++k) {
            const int tx = x + Cut::kDx[k], ty = y + Cut::kDy[k];
            if (tx < 0 || ty < 0 || tx >= s.w || ty >= s.h) continue;
            const float d = Colours::apart(s.px[i], s.px[std::size_t(ty) * w + std::size_t(tx)]);
            cut.side(i, k, (k < 4 ? kEdge : kEdge * 0.7071f) * float(std::exp(-beta * d)));
        }
        if (known[i] == Rest) cut.ends(i, 0, kSure);
        else if (known[i] == Object) cut.ends(i, kSure, 0);
        else cut.ends(i, float(std::clamp(rest.cost(s.px[i]), -20., 60.)) + 20, float(std::clamp(object.cost(s.px[i]), -20., 60.)) + 20);
    }
    return cut.solve();
}

std::vector<char> grab(const Small& s, std::vector<char> known, int rounds) {
    const auto of = [&](bool object) {
        std::vector<V3> px;
        for (std::size_t i = 0; i < known.size(); ++i)
            if ((known[i] >= MaybeObject) == object) px.push_back(s.px[i]);
        return px;
    };
    Colours object(of(true)), rest(of(false));
    std::vector<char> in(known.size());
    for (int r = 0; r < rounds; ++r) {
        if (r) object.relearn(of(true)), rest.relearn(of(false));
        in = cutOnce(s, known, object, rest);
        bool changed = false;
        for (std::size_t i = 0; i < known.size(); ++i)
            if (known[i] == MaybeRest || known[i] == MaybeObject) {
                const char now = in[i] ? MaybeObject : MaybeRest;
                changed = changed || now != known[i];
                known[i] = now;
            }
        if (!changed) break;
    }
    return in;
}

// Pieces smaller than a share of the largest go; so do holes of that size.
void tidy(std::vector<char>& in, int w, int h) {
    for (const char what : {char(1), char(0)}) {
        std::vector<int> piece(in.size(), -1);
        std::vector<std::size_t> sizes, queue;
        for (std::size_t i = 0; i < in.size(); ++i) {
            if (in[i] != what || piece[i] >= 0) continue;
            const int id = int(sizes.size());
            queue.assign(1, i);
            piece[i] = id;
            for (std::size_t q = 0; q < queue.size(); ++q) {
                const int x = int(queue[q] % std::size_t(w)), y = int(queue[q] / std::size_t(w));
                for (int k = 0; k < 4; ++k) {
                    const int tx = x + Cut::kDx[k], ty = y + Cut::kDy[k];
                    if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
                    const std::size_t j = std::size_t(ty) * std::size_t(w) + std::size_t(tx);
                    if (in[j] == what && piece[j] < 0) piece[j] = id, queue.push_back(j);
                }
            }
            sizes.push_back(queue.size());
        }
        if (sizes.empty()) continue;
        const std::size_t most = *std::max_element(sizes.begin(), sizes.end()), least = what ? std::max<std::size_t>(most / 20, 12) : std::max<std::size_t>(in.size() / 1500, 12);
        for (std::size_t i = 0; i < in.size(); ++i)
            if (piece[i] >= 0 && sizes[std::size_t(piece[i])] < least && sizes[std::size_t(piece[i])] != (what ? most : 0)) in[i] = char(!what);
    }
}

Matte softened(const std::vector<char>& in, int w, int h) {
    Matte m{w, h, std::vector<float>(in.size())};
    static constexpr float k[3] = {0.25f, 0.5f, 0.25f};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float v = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    v += k[dy + 1] * k[dx + 1] * float(in[std::size_t(std::clamp(y + dy, 0, h - 1)) * std::size_t(w) + std::size_t(std::clamp(x + dx, 0, w - 1))]);
            m.at[std::size_t(y) * std::size_t(w) + std::size_t(x)] = v;
        }
    return m;
}

float read(const Matte& m, float x, float y) {
    x = std::clamp(x - 0.5f, 0.f, float(m.w - 1)), y = std::clamp(y - 0.5f, 0.f, float(m.h - 1));
    const int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, m.w - 1), y1 = std::min(y0 + 1, m.h - 1);
    const auto p = [&](int px, int py) { return m.at[std::size_t(py) * std::size_t(m.w) + std::size_t(px)]; };
    const float fx = x - float(x0), fy = y - float(y0);
    return lerp(lerp(p(x0, y0), p(x1, y0), fx), lerp(p(x0, y1), p(x1, y1), fx), fy);
}
Matte resized(const Matte& m, int w, int h) {
    if (m.w == w && m.h == h) return m;
    Matte o{w, h, std::vector<float>(std::size_t(w) * std::size_t(h))};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) o.at[std::size_t(y) * std::size_t(w) + std::size_t(x)] = read(m, (float(x) + 0.5f) * float(m.w) / float(w), (float(y) + 0.5f) * float(m.h) / float(h));
    return o;
}

// Where the matte is sure within `reach` pixels: 1 inside, 0 outside, and the band around its edge.
std::vector<char> around(const Matte& m, int inner, int outer) {
    const std::size_t w = std::size_t(m.w);
    std::vector<char> known(m.at.size());
    const auto most = [&](int reach, bool high) {  // the largest (smallest) value within reach, in two passes
        std::vector<float> a = m.at, b(a.size());
        for (int pass = 0; pass < 2; ++pass) {
            for (int y = 0; y < m.h; ++y)
                for (int x = 0; x < m.w; ++x) {
                    float v = high ? 0.f : 1.f;
                    for (int d = -reach; d <= reach; ++d) {
                        const int tx = pass ? x : std::clamp(x + d, 0, m.w - 1), ty = pass ? std::clamp(y + d, 0, m.h - 1) : y;
                        const float u = a[std::size_t(ty) * w + std::size_t(tx)];
                        v = high ? std::max(v, u) : std::min(v, u);
                    }
                    b[std::size_t(y) * w + std::size_t(x)] = v;
                }
            a.swap(b);
        }
        return a;
    };
    const auto low = most(inner, false), high = most(outer, true);
    for (std::size_t i = 0; i < known.size(); ++i) known[i] = low[i] > 0.5f ? Object : high[i] < 0.5f ? Rest : m.at[i] > 0.5f ? MaybeObject : MaybeRest;
    return known;
}

}  // namespace

// ---------------------------------------------------------------- finding
Matte find(const Image& picture, float scale, const Hint& hint, const Matte& before, int size) {
    if (picture.empty() || hint.around.empty()) return before;
    const Small s = small(picture, size);
    const float k = float(s.w) / (float(picture.width()) * scale);  // picture pixels to the small copy's
    std::vector<Vec2> line;
    for (const Vec2 p : hint.around) line.push_back(p * k);
    const bool click = line.size() == 1;
    if (line.size() == 2) line = {line[0], {line[1].x, line[0].y}, line[1], {line[0].x, line[1].y}};
    const auto inside = [&](float x, float y) {
        if (click) return std::hypot(x - line[0].x, y - line[0].y) <= std::max(3.f, 0.03f * float(std::min(s.w, s.h)));
        bool in = false;
        for (std::size_t i = 0, j = line.size() - 1; i < line.size(); j = i++)
            if ((line[i].y > y) != (line[j].y > y) && x < (line[j].x - line[i].x) * (y - line[i].y) / (line[j].y - line[i].y) + line[i].x) in = !in;
        return in;
    };
    const std::size_t n = s.px.size(), w = std::size_t(s.w);
    std::vector<char> shown(n);
    for (std::size_t i = 0; i < n; ++i) shown[i] = inside(float(i % w) + 0.5f, float(i / w) + 0.5f);

    std::vector<char> known(n);
    if (before.empty()) {
        if (!hint.take) return before;
        if (!click) {
            for (std::size_t i = 0; i < n; ++i) known[i] = shown[i] ? MaybeObject : Rest;
        } else {
            // What looks like the place clicked is the first guess, the rim of the picture the first guess at the rest.
            for (std::size_t i = 0; i < n; ++i) {
                const float x = float(i % w) / float(s.w), y = float(i / w) / float(s.h), rim = std::min({x, y, 1 - x});
                known[i] = shown[i] ? Object : rim < 0.03f ? MaybeRest : MaybeObject;
            }
            std::vector<V3> seed;
            for (std::size_t i = 0; i < n; ++i)
                if (shown[i]) seed.push_back(s.px[i]);
            const Colours like(seed);
            std::vector<double> cost(n);
            for (std::size_t i = 0; i < n; ++i) cost[i] = like.cost(s.px[i]) + 10 * std::hypot(double(i % w) - line[0].x, double(i / w) - line[0].y) / double(std::min(s.w, s.h));
            std::vector<double> order = cost;
            std::nth_element(order.begin(), order.begin() + std::ptrdiff_t(n * 3 / 10), order.end());
            for (std::size_t i = 0; i < n; ++i)
                if (known[i] == MaybeObject && cost[i] > order[n * 3 / 10]) known[i] = MaybeRest;
        }
    } else {
        // Refined: what was shown is looked at again, everything else stays as it is.
        const Matte was = resized(before, s.w, s.h);
        for (std::size_t i = 0; i < n; ++i) {
            const bool in = was.at[i] > 0.5f;
            known[i] = !shown[i] ? (in ? Object : Rest) : click ? (hint.take ? Object : Rest) : hint.take ? (in ? Object : MaybeObject) : (in ? MaybeRest : Rest);
        }
        if (click) {  // and what is like it near the click
            const float reach = 0.18f * float(std::min(s.w, s.h));
            for (std::size_t i = 0; i < n; ++i)
                if (!shown[i] && (was.at[i] > 0.5f) != hint.take && std::hypot(float(i % w) - line[0].x, float(i / w) - line[0].y) < reach) known[i] = hint.take ? MaybeRest : MaybeObject;
        }
    }
    auto in = grab(s, known, before.empty() ? 6 : 2);
    if (!before.empty() && !click)  // what was taken out by hand is out, whatever its colour
        for (std::size_t i = 0; i < n; ++i)
            if (shown[i] && !hint.take) in[i] = 0;
    tidy(in, s.w, s.h);
    return softened(in, s.w, s.h);
}

Matte follow(const Image& was, const Image& now, const Matte& before, int size) {
    if (before.empty() || was.empty() || now.empty()) return before;
    const Small s = small(now, size);
    const interp::Flow back = interp::computeFlow(now, was, std::min(size, 480));  // where each place of now came from
    const Matte old = resized(before, s.w, s.h);
    Matte guess{s.w, s.h, std::vector<float>(old.at.size())};
    if (back.width < 1 || back.height < 1) return before;
    const float to = back.scale * float(s.w) / float(now.width());
    for (int y = 0; y < s.h; ++y)
        for (int x = 0; x < s.w; ++x) {
            const std::size_t f = std::size_t(std::min(y * back.height / s.h, back.height - 1)) * std::size_t(back.width) + std::size_t(std::min(x * back.width / s.w, back.width - 1));
            guess.at[std::size_t(y) * std::size_t(s.w) + std::size_t(x)] = read(old, float(x) + 0.5f + back.u[f] * to, float(y) + 0.5f + back.v[f] * to);
        }
    const int band = std::max(2, std::max(s.w, s.h) / 90);
    auto known = around(guess, band, band);
    if (std::none_of(known.begin(), known.end(), [](char k) { return k >= MaybeObject; })) return guess;  // it left the picture
    auto in = grab(s, known, 1);
    tidy(in, s.w, s.h);
    return softened(in, s.w, s.h);
}

// ---------------------------------------------------------------- outlines
mask::Shape outline(const Matte& m, float w, float h) {
    // Marching squares at one half, on the matte with an empty rim so that every line closes.
    mask::Shape out;
    if (m.empty()) return out;
    const int gw = m.w + 1, gh = m.h + 1;
    const auto v = [&](int x, int y) { return x < 1 || y < 1 || x > m.w || y > m.h ? 0.f : m.at[std::size_t(y - 1) * std::size_t(m.w) + std::size_t(x - 1)]; };
    // Edges are numbered: 2 * cell for the one that runs right from the cell's corner, + 1 for the one that runs down.
    const auto edge = [&](int x, int y, int down) { return std::size_t(2) * (std::size_t(y) * std::size_t(gw + 1) + std::size_t(x)) + std::size_t(down); };
    constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> next(edge(gw, gh, 1) + 1, kNone);
    for (int y = 0; y < gh; ++y)
        for (int x = 0; x < gw; ++x) {
            const float a = v(x, y), b = v(x + 1, y), c = v(x + 1, y + 1), d = v(x, y + 1);
            const int k = (a > 0.5f) | (b > 0.5f) << 1 | (c > 0.5f) << 2 | (d > 0.5f) << 3;
            const std::size_t top = edge(x, y, 0), right = edge(x + 1, y, 1), bottom = edge(x, y + 1, 0), left = edge(x, y, 1);
            const auto go = [&](std::size_t from, std::size_t to) { next[from] = to; };  // the object on the right hand
            switch (k) {
                case 1: go(left, top); break;
                case 2: go(top, right); break;
                case 3: go(left, right); break;
                case 4: go(right, bottom); break;
                case 5: go(left, top), go(right, bottom); break;
                case 6: go(top, bottom); break;
                case 7: go(left, bottom); break;
                case 8: go(bottom, left); break;
                case 9: go(bottom, top); break;
                case 10: go(top, right), go(bottom, left); break;
                case 11: go(bottom, right); break;
                case 12: go(right, left); break;
                case 13: go(right, top); break;
                case 14: go(top, left); break;
                default: break;
            }
        }
    const float sx = w / float(m.w), sy = h / float(m.h);
    const auto place = [&](std::size_t e) {
        const int x = int(e / 2 % std::size_t(gw + 1)), y = int(e / 2 / std::size_t(gw + 1)), down = int(e & 1);
        const float a = v(x, y), b = down ? v(x, y + 1) : v(x + 1, y), t = std::clamp((0.5f - a) / (b - a), 0.f, 1.f);
        return Vec2{std::clamp((float(x) + (down ? 0 : t) - 0.5f), 0.f, float(m.w)) * sx, std::clamp((float(y) + (down ? t : 0) - 0.5f), 0.f, float(m.h)) * sy};
    };
    const float slack = 0.45f * std::max(sx, sy);
    for (std::size_t e = 0; e < next.size(); ++e) {
        if (next[e] == kNone) continue;
        std::vector<Vec2> line;
        for (std::size_t at = e; next[at] != kNone;) {
            line.push_back(place(at));
            const std::size_t to = next[at];
            next[at] = kNone;
            at = to;
        }
        if (line.size() < 8) continue;
        // Fewer points, none of them further from the line than it can be seen (Douglas-Peucker).
        std::vector<char> keep(line.size());
        std::size_t far = 0;
        for (std::size_t i = 0; i < line.size(); ++i)
            if ((line[i] - line[0]).length() > (line[far] - line[0]).length()) far = i;
        keep[0] = keep[far] = 1;
        std::vector<std::pair<std::size_t, std::size_t>> spans{{0, far}, {far, line.size()}};
        while (!spans.empty()) {
            const auto [a, b] = spans.back();
            spans.pop_back();
            const Vec2 p = line[a], q = line[b % line.size()], d = q - p;
            const float n = std::max(d.length(), 1e-6f);
            float worst = slack;
            std::size_t at = 0;
            for (std::size_t i = a + 1; i < b; ++i)
                if (const float o = std::fabs((line[i].x - p.x) * d.y - (line[i].y - p.y) * d.x) / n; o > worst) worst = o, at = i;
            if (at) keep[at] = 1, spans.emplace_back(a, at), spans.emplace_back(at, b);
        }
        std::vector<mask::Knot> knots;
        for (std::size_t i = 0; i < line.size(); ++i)
            if (keep[i]) knots.push_back({line[i], {}, {}});
        const std::size_t count = knots.size();
        if (count < 3) continue;
        for (std::size_t i = 0; i < count; ++i) {  // rounded through its points, except where it really turns
            const Vec2 a = knots[(i + count - 1) % count].at, p = knots[i].at, b = knots[(i + 1) % count].at;
            const Vec2 u = p - a, z = b - p;
            const float lu = u.length(), lz = z.length();
            if (lu < 1e-3f || lz < 1e-3f || (u.x * z.x + u.y * z.y) < 0.3f * lu * lz) continue;
            const Vec2 t = (b - a) * (1 / std::max((b - a).length(), 1e-6f));
            knots[i].in = t * (-lu / 3), knots[i].out = t * (lz / 3);
        }
        out.outlines.push_back(std::move(knots));
    }
    return out;
}

Matte matteOf(const mask::Shape& s, float w, float h, int size) {
    const float k = std::min(1.f, float(size) / std::max(w, h));
    const int mw = std::max(8, int(std::lround(w * k))), mh = std::max(8, int(std::lround(h * k)));
    return {mw, mh, *mask::coverage(s, mw, mh, float(mw) / w, 0, 0)};
}

// ---------------------------------------------------------------- following a drawn mask
std::optional<std::array<double, 6>> motion(const Image& was, const Image& now, const mask::Shape& s, float scale, Moves what, int size) {
    if (was.empty() || now.empty()) return std::nullopt;
    const float w = float(was.width()) * scale, h = float(was.height()) * scale;
    const Matte in = matteOf(s, w, h, size);
    const Small px = small(was, size);
    const interp::Flow there = interp::computeFlow(was, now, std::min(size, 480)), back = interp::computeFlow(now, was, std::min(size, 480));
    if (there.width < 2 || in.w != px.w || in.h != px.h) return std::nullopt;
    struct Seen { double x, y, u, v, trust; };
    std::vector<Seen> seen;
    const auto at = [](const interp::Flow& f, double x, double y) {  // whole-picture fractions
        const std::size_t i = std::size_t(std::clamp(int(y * f.height), 0, f.height - 1)) * std::size_t(f.width) + std::size_t(std::clamp(int(x * f.width), 0, f.width - 1));
        return std::pair{double(f.u[i]) * f.scale, double(f.v[i]) * f.scale};
    };
    const int step = std::max(1, px.w / 160);
    for (int y = 1; y + 1 < px.h; y += step)
        for (int x = 1; x + 1 < px.w; x += step) {
            const std::size_t i = std::size_t(y) * std::size_t(px.w) + std::size_t(x);
            if (in.at[i] < 0.5f) continue;
            // Only where the picture has detail both ways can its motion be read.
            const float gx = std::sqrt(Colours::apart(px.px[i + 1], px.px[i - 1])), gy = std::sqrt(Colours::apart(px.px[i + std::size_t(px.w)], px.px[i - std::size_t(px.w)]));
            const double detail = gx + gy;
            if (detail < 0.02) continue;
            const double fx = (x + 0.5) / px.w, fy = (y + 0.5) / px.h;
            const auto [u, v] = at(there, fx, fy);
            const auto [ru, rv] = at(back, fx + u / was.width(), fy + v / was.height());
            const double off = std::hypot(u + ru, v + rv);
            if (off > 0.02 * was.width()) continue;  // it went behind something, or came from there
            seen.push_back({fx * w, fy * h, u * scale, v * scale, std::min(detail, 0.3) / (1 + off)});
        }
    if (seen.size() < 6) return std::nullopt;
    // A turn and a scale about the middle and a shift, fitted again and again with less weight on what does not agree.
    double a = 0, b = 0, tx = 0, ty = 0, cx = 0, cy = 0;
    std::vector<double> trust(seen.size(), 1);
    for (int round = 0; round < 12; ++round) {
        double n = 0, mx = 0, my = 0, mu = 0, mv = 0;
        for (std::size_t i = 0; i < seen.size(); ++i) {
            const double k = trust[i] * seen[i].trust;
            n += k, mx += k * seen[i].x, my += k * seen[i].y, mu += k * seen[i].u, mv += k * seen[i].v;
        }
        if (n < 1e-9) return std::nullopt;
        cx = mx / n, cy = my / n, tx = mu / n, ty = mv / n;
        double xx = 0, sa = 0, sb = 0;
        if (what == Moves::PositionScaleRotation)
            for (std::size_t i = 0; i < seen.size(); ++i) {
                const double k = trust[i] * seen[i].trust, x = seen[i].x - cx, y = seen[i].y - cy, u = seen[i].u - tx, v = seen[i].v - ty;
                xx += k * (x * x + y * y), sa += k * (x * u + y * v), sb += k * (x * v - y * u);
            }
        a = xx > 1e-6 ? sa / xx : 0, b = xx > 1e-6 ? sb / xx : 0;
        std::vector<double> off(seen.size());
        for (std::size_t i = 0; i < seen.size(); ++i) {
            const double x = seen[i].x - cx, y = seen[i].y - cy;
            off[i] = std::hypot(a * x - b * y + tx - seen[i].u, b * x + a * y + ty - seen[i].v);
        }
        std::vector<double> order = off;
        std::nth_element(order.begin(), order.begin() + std::ptrdiff_t(order.size() / 2), order.end());
        const double usual = std::max(order[order.size() / 2] * 1.5, 0.15 * scale);
        for (std::size_t i = 0; i < seen.size(); ++i) trust[i] = 1 / (1 + (off[i] / usual) * (off[i] / usual));
    }
    return std::array<double, 6>{1 + a, -b, tx - a * cx + b * cy, b, 1 + a, ty - b * cx - a * cy};
}

}  // namespace qd::object
