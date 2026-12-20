// Draft Core engine (EffectDraft Space) - frame blending and optical-flow in-betweens (see FrameInterp.h).
//
// Flow: coarse-to-fine dense Lucas-Kanade on luma. Each pyramid level runs a few warp/solve passes
// with a 7x7 window (integral images), a small Tikhonov term so flat areas stay still, and a box
// smoothing pass that carries motion from edges into flat interiors.
#include "qd/image/FrameInterp.h"

#include <algorithm>
#include <cmath>

#include "qd/core/JobSystem.h"
#include "qd/image/ImageOps.h"

namespace qd::interp {
namespace {

struct Gray {
    int w = 0, h = 0;
    std::vector<float> p;
    float at(int x, int y) const { return p[size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; }
    float sample(float x, float y) const {
        const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
        const float fx = x - x0, fy = y - y0;
        const float a = at(x0, y0), b = at(x0 + 1, y0), c = at(x0, y0 + 1), d = at(x0 + 1, y0 + 1);
        return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
    }
};

Gray toGray(const Image& img) {
    Gray g;
    g.w = img.width();
    g.h = img.height();
    g.p.resize(size_t(g.w) * g.h);
    for (int y = 0; y < g.h; ++y) {
        const float* r = img.row(y);
        for (int x = 0; x < g.w; ++x) g.p[size_t(y) * g.w + x] = 0.2126f * r[x * 4] + 0.7152f * r[x * 4 + 1] + 0.0722f * r[x * 4 + 2];
    }
    return g;
}

Gray half(const Gray& s) {
    Gray d;
    d.w = std::max(1, s.w / 2);
    d.h = std::max(1, s.h / 2);
    d.p.resize(size_t(d.w) * d.h);
    for (int y = 0; y < d.h; ++y)
        for (int x = 0; x < d.w; ++x)
            d.p[size_t(y) * d.w + x] = 0.25f * (s.at(2 * x, 2 * y) + s.at(2 * x + 1, 2 * y) + s.at(2 * x, 2 * y + 1) + s.at(2 * x + 1, 2 * y + 1));
    return d;
}

// Box sum of a w x h field over a (2r+1)^2 window, via an integral image.
void boxSum(const std::vector<float>& f, int w, int h, int r, std::vector<float>& out) {
    std::vector<double> I(size_t(w + 1) * (h + 1), 0.0);
    for (int y = 0; y < h; ++y) {
        double rowAcc = 0;
        for (int x = 0; x < w; ++x) {
            rowAcc += f[size_t(y) * w + x];
            I[size_t(y + 1) * (w + 1) + x + 1] = I[size_t(y) * (w + 1) + x + 1] + rowAcc;
        }
    }
    out.resize(f.size());
    for (int y = 0; y < h; ++y) {
        const int y0 = std::max(0, y - r), y1 = std::min(h, y + r + 1);
        for (int x = 0; x < w; ++x) {
            const int x0 = std::max(0, x - r), x1 = std::min(w, x + r + 1);
            out[size_t(y) * w + x] = static_cast<float>(I[size_t(y1) * (w + 1) + x1] - I[size_t(y0) * (w + 1) + x1] -
                                                        I[size_t(y1) * (w + 1) + x0] + I[size_t(y0) * (w + 1) + x0]);
        }
    }
}

void smooth(std::vector<float>& f, int w, int h, int r) {
    std::vector<float> s;
    boxSum(f, w, h, r, s);
    for (int y = 0; y < h; ++y) {
        const int ny = std::min(h, y + r + 1) - std::max(0, y - r);
        for (int x = 0; x < w; ++x) {
            const int nx = std::min(w, x + r + 1) - std::max(0, x - r);
            f[size_t(y) * w + x] = s[size_t(y) * w + x] / float(nx * ny);
        }
    }
}

// One pyramid level: refine (u, v) mapping a -> b.
void refine(const Gray& a, const Gray& b, std::vector<float>& u, std::vector<float>& v, int iterations) {
    const int w = a.w, h = a.h;
    const size_t n = size_t(w) * h;
    std::vector<float> ixx(n), ixy(n), iyy(n), ixt(n), iyt(n);
    std::vector<float> sxx, sxy, syy, sxt, syt;
    for (int it = 0; it < iterations; ++it) {
        JobSystem::instance().parallelFor(0, size_t(h), 8, [&](size_t y0, size_t y1) {
            for (size_t yy = y0; yy < y1; ++yy) {
                const int y = int(yy);
                for (int x = 0; x < w; ++x) {
                    const size_t i = size_t(y) * w + x;
                    const float wx = x + u[i], wy = y + v[i];
                    const float warped = b.sample(wx, wy);
                    const float gx = 0.5f * ((a.at(x + 1, y) - a.at(x - 1, y)) + (b.sample(wx + 1, wy) - b.sample(wx - 1, wy))) * 0.5f;
                    const float gy = 0.5f * ((a.at(x, y + 1) - a.at(x, y - 1)) + (b.sample(wx, wy + 1) - b.sample(wx, wy - 1))) * 0.5f;
                    const float gt = warped - a.p[i];
                    ixx[i] = gx * gx; ixy[i] = gx * gy; iyy[i] = gy * gy; ixt[i] = gx * gt; iyt[i] = gy * gt;
                }
            }
        });
        boxSum(ixx, w, h, 3, sxx); boxSum(ixy, w, h, 3, sxy); boxSum(iyy, w, h, 3, syy);
        boxSum(ixt, w, h, 3, sxt); boxSum(iyt, w, h, 3, syt);
        const float lambda = 1e-3f;
        for (size_t i = 0; i < n; ++i) {
            const float A = sxx[i] + lambda, B = sxy[i], C = syy[i] + lambda, D = sxt[i], E = syt[i];
            const float det = A * C - B * B;
            if (det <= 1e-12f) continue;
            const float du = std::clamp((-C * D + B * E) / det, -2.0f, 2.0f);
            const float dv = std::clamp((-A * E + B * D) / det, -2.0f, 2.0f);
            u[i] += du;
            v[i] += dv;
        }
        smooth(u, w, h, 2);
        smooth(v, w, h, 2);
    }
}

// Flow sampled at full-size pixel (x, y), in full-size pixels.
inline void flowAt(const Flow& f, float x, float y, float& ux, float& vy) {
    const float fx = x / f.scale, fy = y / f.scale;
    const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, f.width - 1), y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, f.height - 1);
    const int x1 = std::min(x0 + 1, f.width - 1), y1 = std::min(y0 + 1, f.height - 1);
    const float ax = std::clamp(fx - x0, 0.0f, 1.0f), ay = std::clamp(fy - y0, 0.0f, 1.0f);
    auto lerp2 = [&](const std::vector<float>& c) {
        const float a = c[size_t(y0) * f.width + x0], b = c[size_t(y0) * f.width + x1];
        const float d = c[size_t(y1) * f.width + x0], e = c[size_t(y1) * f.width + x1];
        return (a * (1 - ax) + b * ax) * (1 - ay) + (d * (1 - ax) + e * ax) * ay;
    };
    ux = lerp2(f.u) * f.scale;
    vy = lerp2(f.v) * f.scale;
}

inline void sampleRgba(const Image& img, float x, float y, float* out) {
    const int w = img.width(), h = img.height();
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const float fx = x - x0, fy = y - y0;
    auto px = [&](int xx, int yy) { return img.row(std::clamp(yy, 0, h - 1)) + std::clamp(xx, 0, w - 1) * 4; };
    const float *a = px(x0, y0), *b = px(x0 + 1, y0), *c = px(x0, y0 + 1), *d = px(x0 + 1, y0 + 1);
    for (int k = 0; k < 4; ++k) out[k] = (a[k] * (1 - fx) + b[k] * fx) * (1 - fy) + (c[k] * (1 - fx) + d[k] * fx) * fy;
}

} // namespace

Image blend(const Image& a, const Image& b, float t) {
    Image out(a.width(), a.height());
    const size_t n = size_t(a.width()) * a.height() * 4;
    const float* pa = a.row(0);
    const float* pb = b.row(0);
    float* po = out.row(0);
    for (size_t i = 0; i < n; ++i) po[i] = pa[i] + (pb[i] - pa[i]) * t;
    return out;
}

Flow computeFlow(const Image& from, const Image& to, int maxWidth) {
    Flow f;
    const int W = std::min(from.width(), std::max(16, maxWidth));
    const int H = std::max(1, static_cast<int>(std::lround(double(from.height()) * W / from.width())));
    const Image a = from.width() == W ? from : ops::resize(from, W, H);
    const Image b = to.width() == W ? to : ops::resize(to, W, H);
    std::vector<Gray> pa{toGray(a)}, pb{toGray(b)};
    while (pa.back().w >= 40 && pa.back().h >= 24 && pa.size() < 6) {
        pa.push_back(half(pa.back()));
        pb.push_back(half(pb.back()));
    }
    std::vector<float> u(size_t(pa.back().w) * pa.back().h, 0.0f), v = u;
    for (int lvl = int(pa.size()) - 1; lvl >= 0; --lvl) {
        const Gray& A = pa[size_t(lvl)];
        if (lvl != int(pa.size()) - 1) { // upsample the coarser flow
            const Gray& C = pa[size_t(lvl) + 1];
            std::vector<float> nu(size_t(A.w) * A.h), nv(nu.size());
            for (int y = 0; y < A.h; ++y)
                for (int x = 0; x < A.w; ++x) {
                    const int cx = std::min(C.w - 1, x / 2), cy = std::min(C.h - 1, y / 2);
                    nu[size_t(y) * A.w + x] = 2.0f * u[size_t(cy) * C.w + cx];
                    nv[size_t(y) * A.w + x] = 2.0f * v[size_t(cy) * C.w + cx];
                }
            u.swap(nu);
            v.swap(nv);
        }
        refine(A, pb[size_t(lvl)], u, v, lvl == 0 ? 3 : 5);
    }
    f.width = W;
    f.height = H;
    f.scale = float(from.width()) / float(W);
    f.u = std::move(u);
    f.v = std::move(v);
    return f;
}

FlowPair computeFlowPair(const Image& a, const Image& b) { return {computeFlow(a, b), computeFlow(b, a)}; }

Image opticalFlow(const Image& a, const Image& b, float t) { return warpInBetween(a, b, computeFlowPair(a, b), t); }

Image warpInBetween(const Image& a, const Image& b, const FlowPair& flow, float t) {
    const Flow& f01 = flow.f01;
    const Flow& f10 = flow.f10;
    Image out = Image::uninitialized(a.width(), a.height());
    const float c00 = -(1 - t) * t, c01 = t * t;           // F_t->0 = c00 F01 + c01 F10
    const float c10 = (1 - t) * (1 - t), c11 = -t * (1 - t); // F_t->1 = c10 F01 + c11 F10
    JobSystem::instance().parallelFor(0, size_t(a.height()), 8, [&](size_t y0, size_t y1) {
        for (size_t yy = y0; yy < y1; ++yy) {
            const int y = int(yy);
            float* o = out.row(y);
            for (int x = 0; x < a.width(); ++x) {
                float u01, v01, u10, v10;
                flowAt(f01, float(x), float(y), u01, v01);
                flowAt(f10, float(x), float(y), u10, v10);
                float pa[4], pb[4];
                sampleRgba(a, x + c00 * u01 + c01 * u10, y + c00 * v01 + c01 * v10, pa);
                sampleRgba(b, x + c10 * u01 + c11 * u10, y + c10 * v01 + c11 * v10, pb);
                for (int k = 0; k < 4; ++k) o[x * 4 + k] = (1 - t) * pa[k] + t * pb[k];
            }
        }
    });
    return out;
}

} // namespace qd::interp

#include "qd/gpu/Gpu.h"

namespace qd::interp {

Image warpInBetweenGpu(gpu::Device& dev, const Image& a, const Image& b, const FlowPair& flow, float t) {
    const Flow& f = flow.f01;
    Image packed(f.width, f.height);  // u01, v01, u10, v10 per flow pixel
    for (size_t i = 0; i < size_t(f.width) * f.height; ++i) {
        float* p = packed.data() + i * 4;
        p[0] = f.u[i]; p[1] = f.v[i]; p[2] = flow.f10.u[i]; p[3] = flow.f10.v[i];
    }
    auto ta = dev.upload(a), tb = dev.upload(b), tf = dev.upload(packed);
    auto out = dev.create(a.width(), a.height());
    struct { int w, h, fw, fh; float scale, t, c00, c01, c10, c11, pad0, pad1; } pc{
        a.width(), a.height(), f.width, f.height, f.scale, t, -(1 - t) * t, t * t, (1 - t) * (1 - t), -t * (1 - t), 0, 0};
    dev.dispatch({"flow_warp", {out.get(), ta.get(), tb.get(), tf.get()}, &pc, sizeof(pc), {}, (a.width() + 15) / 16,
                  (a.height() + 15) / 16});
    return dev.download(*out);
}

} // namespace qd::interp
