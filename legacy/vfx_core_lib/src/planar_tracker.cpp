#include "vfx/planar_tracker.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

namespace {

// Solves 8x8 linear system Ax = b via Gaussian elimination with partial pivoting
bool solve8x8(double A[8][9], double x[8]) {
    for (int col = 0; col < 8; ++col) {
        int pivot = col;
        for (int r = col + 1; r < 8; ++r) {
            if (std::abs(A[r][col]) > std::abs(A[pivot][col])) pivot = r;
        }
        if (std::abs(A[pivot][col]) < 1e-10) return false;
        if (pivot != col) {
            for (int c = col; c <= 8; ++c) std::swap(A[col][c], A[pivot][c]);
        }
        double div = A[col][col];
        for (int c = col; c <= 8; ++c) A[col][c] /= div;
        for (int r = 0; r < 8; ++r) {
            if (r == col) continue;
            double f = A[r][col];
            for (int c = col; c <= 8; ++c) A[r][c] -= f * A[col][c];
        }
    }
    for (int i = 0; i < 8; ++i) x[i] = A[i][8];
    return true;
}

bool pointInQuad(const Quad2D& q, double px, double py) {
    Vec2 pts[4] = {q.tl, q.tr, q.br, q.bl};
    int pos = 0, neg = 0;
    for (int i = 0; i < 4; ++i) {
        const auto& a = pts[i];
        const auto& b = pts[(i + 1) % 4];
        double cross = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
        if (cross >= 0) ++pos;
        if (cross <= 0) ++neg;
    }
    return (pos == 4 || neg == 4);
}


// ---- homography estimation helpers -----------------------------------------
// All 3x3 matrices are stored row-major in std::array<double,9>.

// Hartley normalization: translate the centroid to the origin and scale so the
// mean distance to the origin is sqrt(2). Returns T (p_norm = T * p) and Tinv.
bool buildNormalization(const std::vector<Vec2>& pts,
                        std::array<double, 9>& T,
                        std::array<double, 9>& Tinv) {
    if (pts.empty()) return false;
    double cx = 0.0, cy = 0.0;
    for (const auto& p : pts) { cx += p.x; cy += p.y; }
    cx /= static_cast<double>(pts.size());
    cy /= static_cast<double>(pts.size());
    double meanDist = 0.0;
    for (const auto& p : pts) {
        meanDist += std::sqrt((p.x - cx) * (p.x - cx) + (p.y - cy) * (p.y - cy));
    }
    meanDist /= static_cast<double>(pts.size());
    if (!(meanDist > 1e-12)) return false;
    const double s = std::sqrt(2.0) / meanDist;
    T = {s, 0.0, -s * cx, 0.0, s, -s * cy, 0.0, 0.0, 1.0};
    Tinv = {1.0 / s, 0.0, cx, 0.0, 1.0 / s, cy, 0.0, 0.0, 1.0};
    return true;
}

// 3x3 multiply, row-major.
std::array<double, 9> mul3(const std::array<double, 9>& a, const std::array<double, 9>& b) {
    std::array<double, 9> r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            double s = 0.0;
            for (int k = 0; k < 3; ++k) s += a[3 * i + k] * b[3 * k + j];
            r[3 * i + j] = s;
        }
    return r;
}

// Solves the 8x8 system A x = b (A augmented with b in column 8).
bool solve8(double A[8][9], double x[8]) {
    for (int col = 0; col < 8; ++col) {
        int pivot = col;
        for (int r = col + 1; r < 8; ++r) {
            if (std::abs(A[r][col]) > std::abs(A[pivot][col])) pivot = r;
        }
        if (std::abs(A[pivot][col]) < 1e-12) return false;
        if (pivot != col) {
            for (int c = col; c <= 8; ++c) std::swap(A[col][c], A[pivot][c]);
        }
        const double div = A[col][col];
        for (int c = col; c <= 8; ++c) A[col][c] /= div;
        for (int r = 0; r < 8; ++r) {
            if (r == col) continue;
            const double f = A[r][col];
            if (f == 0.0) continue;
            for (int c = col; c <= 8; ++c) A[r][c] -= f * A[col][c];
        }
    }
    for (int i = 0; i < 8; ++i) x[i] = A[i][8];
    return true;
}

// Least-squares homography from >=4 correspondences: normalize, solve the DLT
// normal equations, then denormalize. Returns false when the system is singular.
bool fitHomography(const std::vector<Vec2>& src, const std::vector<Vec2>& dst,
                   std::array<double, 9>& H) {
    const size_t n = std::min(src.size(), dst.size());
    if (n < 4) return false;
    if (n == 4) {
        std::array<Vec2, 4> s4{src[0], src[1], src[2], src[3]};
        std::array<Vec2, 4> d4{dst[0], dst[1], dst[2], dst[3]};
        return PlanarTracker::computeHomography4Pt(s4, d4, H);
    }

    std::array<double, 9> Ts{}, Tsi{}, Td{}, Tdi{};
    if (!buildNormalization(src, Ts, Tsi)) return false;
    if (!buildNormalization(dst, Td, Tdi)) return false;

    // Normal equations for the 8 unknowns h0..h7 (h8 = 1).
    double AtA[8][9] = {};
    for (size_t i = 0; i < n; ++i) {
        const double x = Ts[0] * src[i].x + Ts[1] * src[i].y + Ts[2];
        const double y = Ts[3] * src[i].x + Ts[4] * src[i].y + Ts[5];
        const double u = Td[0] * dst[i].x + Td[1] * dst[i].y + Td[2];
        const double v = Td[3] * dst[i].x + Td[4] * dst[i].y + Td[5];
        const double rows[2][8] = {
            {x, y, 1.0, 0.0, 0.0, 0.0, -u * x, -u * y},
            {0.0, 0.0, 0.0, x, y, 1.0, -v * x, -v * y}};
        const double rhs[2] = {u, v};
        for (int r = 0; r < 2; ++r) {
            for (int a = 0; a < 8; ++a) {
                for (int b = 0; b < 8; ++b) AtA[a][b] += rows[r][a] * rows[r][b];
                AtA[a][8] += rows[r][a] * rhs[r];
            }
        }
    }
    double hn[8] = {};
    if (!solve8(AtA, hn)) return false;

    std::array<double, 9> Hn{};
    for (int i = 0; i < 8; ++i) Hn[i] = hn[i];
    Hn[8] = 1.0;
    H = mul3(Tdi, mul3(Hn, Ts));
    const double scale = (std::abs(H[8]) > 1e-12) ? H[8] : 1.0;
    for (auto& v : H) v /= scale;
    return true;
}

// Gauss-Newton refinement of h0..h7 against the forward reprojection error.
bool refineHomography(const std::vector<Vec2>& src, const std::vector<Vec2>& dst,
                      std::array<double, 9>& H, int iterations = 8) {
    const size_t n = std::min(src.size(), dst.size());
    if (n < 4) return false;
    double p[8];
    for (int i = 0; i < 8; ++i) p[i] = H[i];

    double prevCost = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const Vec2 q = PlanarTracker::applyHomography(H, src[i]);
        prevCost += (q.x - dst[i].x) * (q.x - dst[i].x) + (q.y - dst[i].y) * (q.y - dst[i].y);
    }

    for (int it = 0; it < iterations; ++it) {
        double JtJ[8][9] = {};
        double cost = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const double x = src[i].x, y = src[i].y;
            const double w = p[6] * x + p[7] * y + 1.0;
            if (std::abs(w) < 1e-12) return prevCost < 1e12;
            const double u = (p[0] * x + p[1] * y + p[2]) / w;
            const double v = (p[3] * x + p[4] * y + p[5]) / w;
            const double r[2] = {u - dst[i].x, v - dst[i].y};
            cost += r[0] * r[0] + r[1] * r[1];
            const double Ju[8] = {x / w, y / w, 1.0 / w, 0, 0, 0, -u * x / w, -u * y / w};
            const double Jv[8] = {0, 0, 0, x / w, y / w, 1.0 / w, -v * x / w, -v * y / w};
            for (int a = 0; a < 8; ++a) {
                for (int b = 0; b < 8; ++b) JtJ[a][b] += Ju[a] * Ju[b] + Jv[a] * Jv[b];
                JtJ[a][8] -= Ju[a] * r[0] + Jv[a] * r[1];
            }
        }
        // Light Levenberg damping keeps the normal equations solvable.
        for (int a = 0; a < 8; ++a) JtJ[a][a] *= 1.0 + 1e-9;
        double dp[8] = {};
        if (!solve8(JtJ, dp)) break;
        double stepNorm = 0.0;
        for (int a = 0; a < 8; ++a) stepNorm += dp[a] * dp[a];
        for (int a = 0; a < 8; ++a) p[a] += dp[a];
        if (cost <= prevCost) prevCost = cost;
        if (stepNorm < 1e-16) break;
    }
    for (int i = 0; i < 8; ++i) H[i] = p[i];
    H[8] = 1.0;
    return true;
}

// Rejects a homography that maps the quad to something non-physical.
bool plausibleQuad(const Quad2D& before, const Quad2D& after) {
    auto area = [](const Quad2D& q) {
        const Vec2 pts[4] = {q.tl, q.tr, q.br, q.bl};
        double a = 0.0;
        for (int i = 0; i < 4; ++i) {
            const Vec2& p = pts[i];
            const Vec2& n = pts[(i + 1) % 4];
            a += p.x * n.y - n.x * p.y;
        }
        return std::abs(a) * 0.5;
    };
    const Vec2* corners[4] = {&after.tl, &after.tr, &after.br, &after.bl};
    for (int i = 0; i < 4; ++i) {
        if (!std::isfinite(corners[i]->x) || !std::isfinite(corners[i]->y)) return false;
        if (std::abs(corners[i]->x) > 1e6 || std::abs(corners[i]->y) > 1e6) return false;
    }
    const double a0 = area(before), a1 = area(after);
    if (!(a0 > 1e-6) || !(a1 > 1e-6)) return false;
    const double ratio = a1 / a0;
    return ratio > 0.25 && ratio < 4.0;
}

} // namespace

bool PlanarTracker::computeHomography4Pt(
    const std::array<Vec2, 4>& s,
    const std::array<Vec2, 4>& d,
    std::array<double, 9>& outH) {
    double A[8][9] = {};
    for (int i = 0; i < 4; ++i) {
        double x = s[i].x, y = s[i].y;
        double u = d[i].x, v = d[i].y;
        int r0 = 2 * i;
        int r1 = 2 * i + 1;
        A[r0][0] = x; A[r0][1] = y; A[r0][2] = 1; A[r0][6] = -u * x; A[r0][7] = -u * y; A[r0][8] = u;
        A[r1][3] = x; A[r1][4] = y; A[r1][5] = 1; A[r1][6] = -v * x; A[r1][7] = -v * y; A[r1][8] = v;
    }
    double h[8] = {};
    if (!solve8x8(A, h)) return false;
    for (int i = 0; i < 8; ++i) outH[i] = h[i];
    outH[8] = 1.0;
    return true;
}

Vec2 PlanarTracker::applyHomography(const std::array<double, 9>& H, const Vec2& pt) {
    double w = H[6] * pt.x + H[7] * pt.y + H[8];
    if (std::abs(w) < 1e-9) return pt;
    return Vec2{
        (H[0] * pt.x + H[1] * pt.y + H[2]) / w,
        (H[3] * pt.x + H[4] * pt.y + H[5]) / w};
}

std::vector<Quad2D> PlanarTracker::trackPlanarQuad(
    const std::vector<ImageRGBAF>& frames, const Quad2D& initialQuad) {
    std::vector<Quad2D> quads;
    if (frames.empty()) return quads;
    quads.push_back(initialQuad);
    if (frames.size() == 1) return quads;

    // Seed feature points inside initialQuad
    auto allFeats = CameraTracker3D::detectFeatures(frames[0], 120, 6);
    std::vector<Feature2D> active;
    for (const auto& f : allFeats) {
        if (pointInQuad(initialQuad, f.pos.x, f.pos.y)) active.push_back(f);
    }
    // Ensure at least the 4 quad corners are tracked
    if (active.size() < 4) {
        active.push_back(Feature2D{1000, initialQuad.tl, 1.0, true});
        active.push_back(Feature2D{1001, initialQuad.tr, 1.0, true});
        active.push_back(Feature2D{1002, initialQuad.br, 1.0, true});
        active.push_back(Feature2D{1003, initialQuad.bl, 1.0, true});
    }

    Quad2D curQuad = initialQuad;
    for (size_t f = 1; f < frames.size(); ++f) {
        auto tracked = CameraTracker3D::trackFeaturesLK(frames[f - 1], frames[f], active, 5, 12);
        std::vector<Vec2> prevPts, currPts;
        for (size_t i = 0; i < tracked.size(); ++i) {
            if (active[i].valid && tracked[i].valid) {
                prevPts.push_back(active[i].pos);
                currPts.push_back(tracked[i].pos);
            }
        }

        auto ransac = CameraTracker3D::ransacFilterMatches(prevPts, currPts, 200, 2.5);
        std::vector<Vec2> inA, inB;
        for (size_t i = 0; i < prevPts.size() && i < ransac.inliers.size(); ++i) {
            if (!ransac.inliers[i]) continue;
            inA.push_back(prevPts[i]);
            inB.push_back(currPts[i]);
        }

        // A planar surface under a moving camera is a homography, not a shift:
        // fit one from the inlier correspondences, refine it, and keep the
        // translation path only for the degenerate case where that fails.
        std::array<double, 9> H{};
        Quad2D candidate = curQuad;
        bool solved = false;
        if (inA.size() >= 4 && fitHomography(inA, inB, H)) {
            if (refineHomography(inA, inB, H)) {
                Quad2D warped;
                warped.tl = applyHomography(H, curQuad.tl);
                warped.tr = applyHomography(H, curQuad.tr);
                warped.br = applyHomography(H, curQuad.br);
                warped.bl = applyHomography(H, curQuad.bl);
                if (plausibleQuad(curQuad, warped)) {
                    candidate = warped;
                    solved = true;
                }
            }
        }
        if (!solved) {
            double dx = 0.0, dy = 0.0;
            size_t used = 0;
            for (size_t i = 0; i < inA.size(); ++i) {
                dx += inB[i].x - inA[i].x;
                dy += inB[i].y - inA[i].y;
                ++used;
            }
            if (used > 0) {
                dx /= static_cast<double>(used);
                dy /= static_cast<double>(used);
                candidate.tl.x += dx; candidate.tl.y += dy;
                candidate.tr.x += dx; candidate.tr.y += dy;
                candidate.br.x += dx; candidate.br.y += dy;
                candidate.bl.x += dx; candidate.bl.y += dy;
            }
        }
        curQuad = candidate;
        quads.push_back(curQuad);
        active = std::move(tracked);
    }
    return quads;
}

ImageRGBAF PlanarTracker::renderCornerPin(
    const ImageRGBAF& baseFrame, const ImageRGBAF& insertImg, const Quad2D& q) {
    if (baseFrame.empty() || insertImg.empty()) return baseFrame;
    ImageRGBAF out = baseFrame;

    std::array<Vec2, 4> dstQuad = {q.tl, q.tr, q.br, q.bl};
    std::array<Vec2, 4> srcRect = {
        Vec2{0, 0},
        Vec2{static_cast<double>(insertImg.width() - 1), 0},
        Vec2{static_cast<double>(insertImg.width() - 1), static_cast<double>(insertImg.height() - 1)},
        Vec2{0, static_cast<double>(insertImg.height() - 1)}};

    std::array<double, 9> invH{};
    if (!computeHomography4Pt(dstQuad, srcRect, invH)) return out;

    int minX = std::max(0, static_cast<int>(std::floor(std::min({q.tl.x, q.tr.x, q.br.x, q.bl.x}))));
    int maxX = std::min(baseFrame.width() - 1, static_cast<int>(std::ceil(std::max({q.tl.x, q.tr.x, q.br.x, q.bl.x}))));
    int minY = std::max(0, static_cast<int>(std::floor(std::min({q.tl.y, q.tr.y, q.br.y, q.bl.y}))));
    int maxY = std::min(baseFrame.height() - 1, static_cast<int>(std::ceil(std::max({q.tl.y, q.tr.y, q.br.y, q.bl.y}))));

    for (int y = minY; y <= maxY; ++y) {
        for (int x = minX; x <= maxX; ++x) {
            if (!pointInQuad(q, x, y)) continue;
            Vec2 sp = applyHomography(invH, Vec2{static_cast<double>(x), static_cast<double>(y)});
            PixelF ins = insertImg.sampleBilinear(static_cast<float>(sp.x), static_cast<float>(sp.y), true);
            PixelF bg = out.at(x, y);
            float a = clamp01(ins.a);
            out.at(x, y) = PixelF{
                ins.r * a + bg.r * (1.0f - a),
                ins.g * a + bg.g * (1.0f - a),
                ins.b * a + bg.b * (1.0f - a),
                std::max(bg.a, a)};
        }
    }
    return out;
}

} // namespace vfx
