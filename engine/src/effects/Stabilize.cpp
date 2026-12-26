// Draft Core engine (EffectDraft Suite) - see Stabilize.h.
//
// The steps are read from the dense motion between two frames (Draft Core's own, FrameInterp): one perspective move is
// fitted to it with less and less weight on what does not agree, so a person walking through does not carry the camera
// along. The smoothing is a weighted line through the neighbouring frames, each brought into this frame's place; a line
// and not a mean, so a steady pan is left alone up to the first and the last frame.
#include "qd/effects/Stabilize.h"
#include "qd/core/JobSystem.h"
#include "qd/image/FrameInterp.h"
#include "qd/image/ImageOps.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <optional>
#include <sstream>

namespace qd::stabilize {
namespace {

using Point = std::array<double, 2>;

Matrix after(const Matrix& b, const Matrix& a) {  // first a, then b
    Matrix m{};
    for (std::size_t r = 0; r < 3; ++r)
        for (std::size_t c = 0; c < 3; ++c) m[r * 3 + c] = b[r * 3] * a[c] + b[r * 3 + 1] * a[3 + c] + b[r * 3 + 2] * a[6 + c];
    if (const double last = m[8]; std::fabs(last) > 1e-9)
        for (double& v : m) v /= last;
    return m;
}

Matrix back(const Matrix& m) {
    const double a = m[4] * m[8] - m[5] * m[7], b = m[5] * m[6] - m[3] * m[8], c = m[3] * m[7] - m[4] * m[6], all = m[0] * a + m[1] * b + m[2] * c;
    if (std::fabs(all) < 1e-12) return kStill;
    Matrix o{a, m[2] * m[7] - m[1] * m[8], m[1] * m[5] - m[2] * m[4], b, m[0] * m[8] - m[2] * m[6], m[2] * m[3] - m[0] * m[5], c, m[1] * m[6] - m[0] * m[7], m[0] * m[4] - m[1] * m[3]};
    const double last = std::fabs(o[8]) > 1e-12 ? o[8] : all;
    for (double& v : o) v /= last;
    return o;
}

Point put(const Matrix& m, const Point& p) {
    const double w = m[6] * p[0] + m[7] * p[1] + m[8], k = 1 / (std::fabs(w) < 1e-6 ? 1e-6 : w);
    return {(m[0] * p[0] + m[1] * p[1] + m[2]) * k, (m[3] * p[0] + m[4] * p[1] + m[5]) * k};
}

struct Seen { double x, y, u, v, trust; };  // a place, where it went, how far that is believed

// The turn, scale and shift nearest to what the points did.
Matrix similar(const std::vector<Seen>& seen, const std::vector<double>& trust) {
    double n = 0, mx = 0, my = 0, mu = 0, mv = 0;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const double k = trust[i] * seen[i].trust;
        n += k, mx += k * seen[i].x, my += k * seen[i].y, mu += k * seen[i].u, mv += k * seen[i].v;
    }
    if (n < 1e-9) return kStill;
    mx /= n, my /= n, mu /= n, mv /= n;
    double xx = 0, sa = 0, sb = 0;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const double k = trust[i] * seen[i].trust, x = seen[i].x - mx, y = seen[i].y - my, u = seen[i].u - mu, v = seen[i].v - mv;
        xx += k * (x * x + y * y), sa += k * (x * u + y * v), sb += k * (x * v - y * u);
    }
    const double a = xx > 1e-9 ? sa / xx : 1, b = xx > 1e-9 ? sb / xx : 0;
    return {a, -b, mu - a * mx + b * my, b, a, mv - b * mx - a * my, 0, 0, 1};
}

// The perspective move nearest to what the points did, held a little towards no perspective.
std::optional<Matrix> leaning(const std::vector<Seen>& seen, const std::vector<double>& trust) {
    double m[8][9]{};
    double n = 0;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const double k = trust[i] * seen[i].trust;
        const auto& s = seen[i];
        n += k;
        const double one[9]{s.x, s.y, 1, 0, 0, 0, -s.x * s.u, -s.y * s.u, s.u}, two[9]{0, 0, 0, s.x, s.y, 1, -s.x * s.v, -s.y * s.v, s.v};
        for (int r = 0; r < 8; ++r)
            for (int c = 0; c < 9; ++c) m[r][c] += k * (one[r] * one[c] + two[r] * two[c]);
    }
    if (n < 1e-9) return std::nullopt;
    m[6][6] += 1e-4 * n, m[7][7] += 1e-4 * n;
    for (int c = 0; c < 8; ++c) {
        int best = c;
        for (int r = c + 1; r < 8; ++r)
            if (std::fabs(m[r][c]) > std::fabs(m[best][c])) best = r;
        if (std::fabs(m[best][c]) < 1e-12 * n) return std::nullopt;
        if (best != c) std::swap_ranges(m[c], m[c] + 9, m[best]);
        for (int r = 0; r < 8; ++r) {
            if (r == c) continue;
            const double f = m[r][c] / m[c][c];
            for (int k = c; k < 9; ++k) m[r][k] -= f * m[c][k];
        }
    }
    Matrix h = kStill;
    for (int r = 0; r < 8; ++r) h[std::size_t(r)] = m[r][8] / m[r][r];
    return h;
}

// Less weight on what a move does not explain; how far off is usual is taken from the points themselves.
double believe(const std::vector<Seen>& seen, const Matrix& m, double least, std::vector<double>& trust, double wider = 1) {
    std::vector<double> off(seen.size());
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const Point p = put(m, {seen[i].x, seen[i].y});
        off[i] = std::hypot(p[0] - seen[i].u, p[1] - seen[i].v);
    }
    std::vector<double> order = off;
    std::nth_element(order.begin(), order.begin() + std::ptrdiff_t(order.size() / 2), order.end());
    const double middle = order[order.size() / 2], usual = std::max(middle * 1.5, least) * wider;
    for (std::size_t i = 0; i < seen.size(); ++i) trust[i] = 1 / (1 + (off[i] / usual) * (off[i] / usual));
    return middle;
}

// What a method can take out: Position a shift alone, the next one the turn and the scale too.
Matrix allowed(const Matrix& m, Method how, double shape) {
    if (how == Method::Perspective || how == Method::Subspace) return m;
    std::vector<Seen> seen;
    for (int y = -1; y <= 1; ++y)
        for (int x = -2; x <= 2; ++x) {
            const Point p{x * 0.2, y * 0.4 * shape}, q = put(m, p);
            seen.push_back({p[0], p[1], q[0], q[1], 1});
        }
    const Matrix s = similar(seen, std::vector<double>(seen.size(), 1));
    if (how == Method::PositionScaleRotation) return s;
    return {1, 0, s[2], 0, 1, s[5], 0, 0, 1};
}

constexpr float kPartUnit = 1.f / 8192;  // of the picture's width; what is lost to it is carried to the next step
constexpr char kLetters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr std::size_t kStepBytes = 8 * 4 + 1 + 2 * kAcross * kDown;

void write(std::string& out, const std::vector<unsigned char>& in) {
    out.reserve(out.size() + in.size() * 4 / 3 + 4);
    for (std::size_t i = 0; i < in.size(); i += 3) {
        const std::uint32_t v = std::uint32_t(in[i]) << 16 | (i + 1 < in.size() ? std::uint32_t(in[i + 1]) << 8 : 0) | (i + 2 < in.size() ? std::uint32_t(in[i + 2]) : 0);
        for (int k = 18; k >= 0; k -= 6) out += kLetters[(v >> k) & 63];
    }
}

std::optional<std::vector<unsigned char>> bytes(std::string_view in, std::size_t count) {
    if (in.size() != (count + 2) / 3 * 4) return std::nullopt;
    std::array<int, 256> value;
    value.fill(-1);
    for (int i = 0; i < 64; ++i) value[std::size_t(kLetters[i])] = i;
    std::vector<unsigned char> out;
    out.reserve(count + 2);
    for (std::size_t i = 0; i < in.size(); i += 4) {
        std::uint32_t v = 0;
        for (std::size_t k = 0; k < 4; ++k) {
            const int d = value[static_cast<unsigned char>(in[i + k])];
            if (d < 0) return std::nullopt;
            v = v << 6 | std::uint32_t(d);
        }
        for (const int k : {16, 8, 0}) out.push_back(static_cast<unsigned char>(v >> k & 255));
    }
    out.resize(count);
    return out;
}

// Row by row the mean of itself and its neighbours, across or down.
Parts softened(const Parts& p, bool across, bool down) {
    Parts o{};
    for (int y = 0; y < kDown; ++y)
        for (int x = 0; x < kAcross; ++x) {
            float n = 0;
            auto& to = o[std::size_t(y * kAcross + x)];
            for (int dy = down ? -1 : 0; dy <= (down ? 1 : 0); ++dy)
                for (int dx = across ? -1 : 0; dx <= (across ? 1 : 0); ++dx) {
                    const int xx = x + dx, yy = y + dy;
                    if (xx < 0 || yy < 0 || xx >= kAcross || yy >= kDown) continue;
                    const float k = float((2 - std::abs(dx)) * (2 - std::abs(dy)));
                    const auto& from = p[std::size_t(yy * kAcross + xx)];
                    to[0] += k * from[0], to[1] += k * from[1], n += k;
                }
            to[0] /= n, to[1] /= n;
        }
    return o;
}

// What of the parts a method and the ripple setting take out: a rolling shutter bends the picture row by row, so Enhanced
// keeps the rows apart, and Automatic only what neighbouring rows agree on.
std::optional<Parts> kept(const Parts& p, const Settings& s) {
    if (s.method == Method::Subspace) return s.ripple ? p : softened(softened(p, false, true), false, true);
    if (s.method != Method::Perspective || !s.ripple) return std::nullopt;
    Parts rows{};
    for (int y = 0; y < kDown; ++y) {
        std::array<float, 2> mean{};
        for (int x = 0; x < kAcross; ++x)
            for (std::size_t k = 0; k < 2; ++k) mean[k] += p[std::size_t(y * kAcross + x)][k] / float(kAcross);
        for (int x = 0; x < kAcross; ++x) rows[std::size_t(y * kAcross + x)] = mean;
    }
    return rows;
}

// How much larger the picture has to be for this frame to leave no edge of the picture empty.
double filling(const Fix& f, const Matrix& way, double shape, double margin) {
    constexpr int around[8][2]{{-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}};
    std::array<Point, 8> edge;
    for (std::size_t i = 0; i < 8; ++i) {
        Point p{around[i][0] * 0.5, around[i][1] * 0.5 * shape};
        if (f.bent) {
            const auto d = partsAt(f.parts, float(p[0] + 0.5), float(p[1] / shape + 0.5));
            p[0] += d[0], p[1] += d[1];
        }
        edge[i] = put(way, p);
    }
    const double keep = std::max(0.05, 1 - 2 * margin);
    double most = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        const Point a = edge[i], b = edge[(i + 1) % 8];
        const double nx = b[1] - a[1], ny = a[0] - b[0], far = nx * a[0] + ny * a[1];
        const double reach = (std::fabs(nx) * 0.5 + std::fabs(ny) * 0.5 * shape) * keep;
        if (far <= 1e-6) return 100;  // the middle of the picture itself is empty
        most = std::max(most, reach / far);
    }
    return std::min(most, 100.0);
}

}  // namespace

std::array<float, 2> partsAt(const Parts& p, float across, float down) {
    const float fx = std::clamp(across * kAcross - 0.5f, 0.f, float(kAcross - 1)), fy = std::clamp(down * kDown - 0.5f, 0.f, float(kDown - 1));
    const int x = std::min(int(fx), kAcross - 2), y = std::min(int(fy), kDown - 2);
    const float ax = fx - float(x), ay = fy - float(y);
    const auto at = [&](int xx, int yy) -> const std::array<float, 2>& { return p[std::size_t(yy * kAcross + xx)]; };
    std::array<float, 2> o{};
    for (std::size_t k = 0; k < 2; ++k)
        o[k] = (at(x, y)[k] * (1 - ax) + at(x + 1, y)[k] * ax) * (1 - ay) + (at(x, y + 1)[k] * (1 - ax) + at(x + 1, y + 1)[k] * ax) * ay;
    return o;
}

Step between(const Image& one, const Image& next, bool detailed) {
    Step step;
    if (one.empty() || next.empty() || one.width() != next.width() || one.height() != next.height()) return step;
    const int w = std::min(one.width(), detailed ? 640 : 320), h = std::max(1, int(std::lround(double(one.height()) * w / one.width())));
    const Image a = one.width() == w ? one : ops::resize(one, w, h), b = next.width() == w ? next : ops::resize(next, w, h);
    const interp::Flow flow = interp::computeFlow(a, b, w);
    if (flow.width != w || flow.height != h || w < 16 || h < 12) return step;
    const auto light = [](const Image& i, int x, int y) {
        const Color c = i.pixel(std::clamp(x, 0, i.width() - 1), std::clamp(y, 0, i.height() - 1));
        return double(linearToSrgb(std::max(0.f, 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b)));
    };
    const int every = std::max(1, w / (detailed ? 96 : 64));
    std::vector<Seen> seen;
    double unlike = 0, looked = 0;
    for (int y = every / 2 + 1; y + 1 < h; y += every)
        for (int x = every / 2 + 1; x + 1 < w; x += every) {
            const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
            const double u = flow.u[i], v = flow.v[i], tx = x + 0.5 + u, ty = y + 0.5 + v;
            if (tx < 1 || ty < 1 || tx > w - 1 || ty > h - 1) continue;  // it left the picture: where to is a guess
            unlike += std::fabs(light(b, int(tx), int(ty)) - light(a, x, y)), looked += 1;
            // Motion can only be read where the picture has detail both ways.
            const double gx = std::fabs(light(a, x + 1, y) - light(a, x - 1, y)), gy = std::fabs(light(a, x, y + 1) - light(a, x, y - 1)), detail = std::min(gx, gy) + 0.25 * std::max(gx, gy);
            if (detail < 0.01) continue;
            seen.push_back({(x + 0.5 - w * 0.5) / w, (y + 0.5 - h * 0.5) / w, (tx - w * 0.5) / w, (ty - h * 0.5) / w, std::min(detail, 0.2)});
        }
    if (seen.size() < 24) return step;  // a blank picture did not move as far as anybody can tell
    const double least = 0.15 / w;
    std::vector<double> trust(seen.size(), 1);
    Matrix m = kStill;
    double off = 0;
    for (int round = 0; round < 10; ++round) m = similar(seen, trust), off = believe(seen, m, least, trust);
    if (looked > 0 && unlike / looked > 0.1 && off > 0.01) {
        step.cut = true;
        return step;
    }
    for (int round = 0; round < 4; ++round)
        if (const auto lean = leaning(seen, trust)) m = *lean, believe(seen, m, least, trust);
    step.all = m;
    // What is left over, part by part. What moves on its own in front of the camera is far from the move and counts little.
    believe(seen, m, least, trust, 2);
    std::array<double, kAcross * kDown> n{};
    std::array<Point, kAcross * kDown> sum{};
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const auto& s = seen[i];
        const int px = std::clamp(int((s.x + 0.5) * kAcross), 0, kAcross - 1), py = std::clamp(int((s.y * w / h + 0.5) * kDown), 0, kDown - 1);
        const std::size_t part = std::size_t(py * kAcross + px);
        const Point q = put(m, {s.x, s.y});
        const double k = trust[i] * s.trust;
        sum[part][0] += k * (s.u - q[0]), sum[part][1] += k * (s.v - q[1]), n[part] += k;
    }
    Parts parts{};
    for (std::size_t i = 0; i < parts.size(); ++i)
        for (std::size_t k = 0; k < 2; ++k) parts[i][k] = std::clamp(float(sum[i][k] / (n[i] + 0.15)), -0.015f, 0.015f);
    step.parts = softened(parts, true, false);
    return step;
}

std::string text(const Track& t) {
    std::vector<unsigned char> raw;
    raw.reserve(t.steps.size() * kStepBytes);
    std::array<std::array<float, 2>, kAcross * kDown> lost{};
    for (const Step& s : t.steps) {
        for (std::size_t i = 0; i < 8; ++i) {
            const auto v = std::bit_cast<std::uint32_t>(float(s.all[i]));
            for (int k = 0; k < 32; k += 8) raw.push_back(static_cast<unsigned char>(v >> k & 255));
        }
        raw.push_back(s.cut ? 1 : 0);
        for (std::size_t i = 0; i < s.parts.size(); ++i)
            for (std::size_t k = 0; k < 2; ++k) {
                const float want = s.parts[i][k] + lost[i][k];
                const int q = std::clamp(int(std::lround(want / kPartUnit)), -127, 127);
                lost[i][k] = std::clamp(want - float(q) * kPartUnit, -kPartUnit, kPartUnit);
                raw.push_back(static_cast<unsigned char>(q + 128));
            }
    }
    std::string out = "1 " + std::to_string(t.rate.num) + " " + std::to_string(t.rate.den) + " " + std::to_string(t.first) + " " + std::to_string(std::lround(t.shape * 1e6)) + " " +
                      (t.detailed ? "1 " : "0 ") + std::to_string(t.steps.size()) + " ";
    write(out, raw);
    return out;
}

Result<Track> read(const std::string& from) {
    std::istringstream in(from.substr(0, 160));
    Track t;
    int kind = 0, detailed = 0;
    long long num = 0, den = 0, first = 0, shape = 0, count = 0;
    if (!(in >> kind >> num >> den >> first >> shape >> detailed >> count) || kind != 1 || num <= 0 || den <= 0 || shape <= 0 || count < 1 || count > 4'000'000) return makeError("this is not a stabilizer's analysis");
    std::size_t at = 0;
    for (int spaces = 0; at < from.size() && spaces < 7; ++at) spaces += from[at] == ' ';
    const auto raw = bytes(std::string_view(from).substr(at), std::size_t(count) * kStepBytes);
    if (!raw) return makeError("a stabilizer's analysis is damaged");
    t.rate = Rational(num, den), t.first = first, t.shape = float(double(shape) * 1e-6), t.detailed = detailed != 0;
    t.steps.resize(std::size_t(count));
    const unsigned char* p = raw->data();
    for (Step& s : t.steps) {
        for (std::size_t i = 0; i < 8; ++i, p += 4) {
            const float v = std::bit_cast<float>(std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24);
            if (!std::isfinite(v) || std::fabs(v) > 100) return makeError("a stabilizer's analysis is damaged");
            s.all[i] = double(v);
        }
        s.cut = *p++ != 0;
        for (auto& part : s.parts)
            for (float& v : part) v = float(int(*p++) - 128) * kPartUnit;
    }
    return t;
}

Solved solve(const Track& t, const Settings& s) {
    Solved out;
    out.rate = t.rate, out.first = t.first, out.shape = t.shape;
    const std::size_t n = t.frames();
    out.frames.resize(n);
    if (t.steps.empty()) return out;
    std::vector<Matrix> go(n - 1), come(n - 1);
    // How far each part has wandered from the picture as a whole, added up from the first frame.
    std::vector<Parts> way(n);
    bool bent = false;
    std::vector<std::size_t> from(n), to(n);  // the shot each frame is in
    for (std::size_t i = 0; i + 1 < n; ++i) {
        const Step& step = t.steps[i];
        go[i] = step.cut ? kStill : allowed(step.all, s.method, t.shape);
        come[i] = back(go[i]);
        const auto parts = kept(step.parts, s);
        bent = bent || parts;
        way[i + 1] = way[i];
        if (parts && !step.cut)
            for (std::size_t k = 0; k < parts->size(); ++k) way[i + 1][k][0] += (*parts)[k][0], way[i + 1][k][1] += (*parts)[k][1];
        from[i + 1] = step.cut ? i + 1 : from[i];
    }
    to[n - 1] = n - 1;
    for (std::size_t i = n - 1; i-- > 0;) to[i] = t.steps[i].cut ? i : to[i + 1];
    std::vector<Matrix> ways(n, kStill);
    if (s.still) {  // every frame to the middle one of its shot
        for (std::size_t a = 0; a < n; a = to[a] + 1) {
            const std::size_t mid = (a + to[a]) / 2;
            for (std::size_t k = mid; k > a; --k) ways[k - 1] = after(ways[k], go[k - 1]);
            for (std::size_t k = mid; k < to[a]; ++k) ways[k + 1] = after(ways[k], come[k]);
            for (std::size_t k = a; k <= to[a] && bent; ++k)
                for (std::size_t v = 0; v < way[k].size(); ++v)
                    for (std::size_t c = 0; c < 2; ++c) out.frames[k].parts[v][c] = way[mid][v][c] - way[k][v][c];
        }
    } else {
        const double wide = std::clamp(double(s.smoothness), 0.0, 20.0) * t.rate.toDouble();
        const std::ptrdiff_t reach = wide < 0.3 ? 0 : std::min<std::ptrdiff_t>(std::ptrdiff_t(std::ceil(wide * 2.5)), 2000);
        JobSystem::instance().parallelFor(0, n, 16, [&](std::size_t k0, std::size_t k1) {
            struct Near { std::ptrdiff_t by; Matrix m; };
            std::vector<Near> near;
            for (std::size_t k = k0; k < k1 && reach > 0; ++k) {
                near.assign(1, {0, kStill});
                const auto usable = [](const Matrix& m) { return std::fabs(m[6]) < 0.5 && std::fabs(m[7]) < 0.5 && std::isfinite(m[0] + m[2] + m[5]); };
                Matrix m = kStill;
                for (std::size_t j = k; j < to[k] && std::ptrdiff_t(j + 1 - k) <= reach; ++j) {
                    m = after(go[j], m);
                    if (!usable(m)) break;
                    near.push_back({std::ptrdiff_t(j + 1 - k), m});
                }
                m = kStill;
                for (std::size_t j = k; j > from[k] && std::ptrdiff_t(k - j + 1) <= reach; --j) {
                    m = after(come[j - 1], m);
                    if (!usable(m)) break;
                    near.push_back({-std::ptrdiff_t(k - j + 1), m});
                }
                const auto weight = [&](std::ptrdiff_t d) { return std::exp(-0.5 * double(d * d) / (wide * wide)); };
                double s0 = 0, s1 = 0, s2 = 0;
                for (const auto& x : near) {
                    const double g = weight(x.by), d = double(x.by);
                    s0 += g, s1 += g * d, s2 += g * d * d;
                }
                const double all = s0 * s2 - s1 * s1;
                if (near.size() < 3 || all < 1e-9) continue;
                Matrix mean{};
                Fix& fix = out.frames[k];
                for (const auto& x : near) {
                    const double g = weight(x.by) * (s2 - s1 * double(x.by)) / all;
                    for (std::size_t i = 0; i < 9; ++i) mean[i] += g * x.m[i];
                    if (!bent) continue;
                    const Parts& there = way[std::size_t(std::ptrdiff_t(k) + x.by)];
                    for (std::size_t v = 0; v < there.size(); ++v)
                        for (std::size_t c = 0; c < 2; ++c) fix.parts[v][c] += float(g) * (there[v][c] - way[k][v][c]);
                }
                if (const double last = mean[8]; std::fabs(last) > 1e-6) {
                    for (double& v : mean) v /= last;
                    ways[k] = mean;
                }
            }
        });
    }
    double needed = 1;
    for (std::size_t k = 0; k < n; ++k) {
        Fix& f = out.frames[k];
        f.bent = bent;
        for (auto& p : f.parts)
            for (float& v : p) v = std::clamp(v, -0.04f, 0.04f);
        if (s.preserveScale) {  // the camera's own way in and out stays
            const Matrix like = allowed(ways[k], Method::PositionScaleRotation, double(t.shape));
            const double grown = std::hypot(like[0], like[3]);
            if (grown > 1e-3) ways[k] = after({1 / grown, 0, 0, 0, 1 / grown, 0, 0, 0, 1}, ways[k]);
        }
        needed = std::max(needed, filling(f, ways[k], double(t.shape), double(s.margin)));
    }
    out.needed = float(needed);
    out.scale = std::max(0.01f, s.extraScale) * (s.framing == Framing::CropAutoScale ? std::min(out.needed, std::max(1.f, s.maxScale)) : 1.f);
    const double less = 1 / double(out.scale);
    for (std::size_t k = 0; k < n; ++k) out.frames[k].from = after(back(ways[k]), {less, 0, 0, 0, less, 0, 0, 0, 1});
    return out;
}

bool Solved::at(Time media, bool between, Fix& out) const {
    const FrameRate fps{rate};
    const std::int64_t frame = fps.frameAt(media), i = frame - first;
    if (i < 0 || i >= std::int64_t(frames.size())) return false;
    out = frames[std::size_t(i)];
    const double part = between ? ((media - fps.timeOfFrame(frame)) / fps.frameDuration()).toDouble() : 0;
    if (part < 1e-3 || i + 1 >= std::int64_t(frames.size())) return true;
    const Fix& b = frames[std::size_t(i + 1)];
    for (std::size_t k = 0; k < 9; ++k) out.from[k] += part * (b.from[k] - out.from[k]);
    for (std::size_t v = 0; v < out.parts.size(); ++v)
        for (std::size_t c = 0; c < 2; ++c) out.parts[v][c] += float(part) * (b.parts[v][c] - out.parts[v][c]);
    return true;
}

}  // namespace qd::stabilize
