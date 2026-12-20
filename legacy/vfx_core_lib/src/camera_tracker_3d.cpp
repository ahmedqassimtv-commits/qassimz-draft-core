#include "vfx/camera_tracker_3d.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>

namespace vfx {

namespace {

constexpr double kPi = 3.14159265358979323846;

inline float sampleGrayBilinear(const std::vector<float>& g, int w, int h, float x, float y) {
    float fx = std::floor(x);
    float fy = std::floor(y);
    int x0 = std::max(0, std::min(w - 1, static_cast<int>(fx)));
    int y0 = std::max(0, std::min(h - 1, static_cast<int>(fy)));
    int x1 = std::max(0, std::min(w - 1, x0 + 1));
    int y1 = std::max(0, std::min(h - 1, y0 + 1));
    float tx = x - fx;
    float ty = y - fy;
    float a = g[static_cast<size_t>(y0) * w + x0] * (1.0f - tx) + g[static_cast<size_t>(y0) * w + x1] * tx;
    float b = g[static_cast<size_t>(y1) * w + x0] * (1.0f - tx) + g[static_cast<size_t>(y1) * w + x1] * tx;
    return a * (1.0f - ty) + b * ty;
}

Vec3 matMulVec(const Mat3& M, const Vec3& v) {
    return Vec3{
        M.m[0][0] * v.x + M.m[0][1] * v.y + M.m[0][2] * v.z,
        M.m[1][0] * v.x + M.m[1][1] * v.y + M.m[1][2] * v.z,
        M.m[2][0] * v.x + M.m[2][1] * v.y + M.m[2][2] * v.z};
}

Mat3 matMul(const Mat3& A, const Mat3& B) {
    Mat3 C;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            C.m[r][c] = A.m[r][0] * B.m[0][c] + A.m[r][1] * B.m[1][c] + A.m[r][2] * B.m[2][c];
        }
    }
    return C;
}

// Rodrigues rotation matrix from axis-angle vector (rx, ry, rz)
Mat3 rodrigues(double rx, double ry, double rz) {
    double theta = std::sqrt(rx * rx + ry * ry + rz * rz);
    Mat3 R;
    if (theta < 1e-10) return R;
    double kx = rx / theta, ky = ry / theta, kz = rz / theta;
    double c = std::cos(theta), s = std::sin(theta), v = 1.0 - c;
    R.m[0][0] = c + kx * kx * v;      R.m[0][1] = kx * ky * v - kz * s; R.m[0][2] = kx * kz * v + ky * s;
    R.m[1][0] = ky * kx * v + kz * s; R.m[1][1] = c + ky * ky * v;      R.m[1][2] = ky * kz * v - kx * s;
    R.m[2][0] = kz * kx * v - ky * s; R.m[2][1] = kz * ky * v + kx * s; R.m[2][2] = c + kz * kz * v;
    return R;
}

// Fit 2D similarity/affine transform (2x3) from 3 correspondences for RANSAC
bool fitAffine2D(const Vec2 a[3], const Vec2 b[3], double M[2][3]) {
    // Solve [ax ay 1] * [m00 m01 m02]^T = bx
    double det = a[0].x * (a[1].y - a[2].y) - a[0].y * (a[1].x - a[2].x) + (a[1].x * a[2].y - a[2].x * a[1].y);
    if (std::abs(det) < 1e-6) return false;
    double invDet = 1.0 / det;

    double inv[3][3] = {
        {(a[1].y - a[2].y) * invDet, (a[2].y - a[0].y) * invDet, (a[0].y - a[1].y) * invDet},
        {(a[2].x - a[1].x) * invDet, (a[0].x - a[2].x) * invDet, (a[1].x - a[0].x) * invDet},
        {(a[1].x * a[2].y - a[2].x * a[1].y) * invDet,
         (a[2].x * a[0].y - a[0].x * a[2].y) * invDet,
         (a[0].x * a[1].y - a[1].x * a[0].y) * invDet}};

    for (int i = 0; i < 3; ++i) {
        M[0][i] = inv[i][0] * b[0].x + inv[i][1] * b[1].x + inv[i][2] * b[2].x;
        M[1][i] = inv[i][0] * b[0].y + inv[i][1] * b[1].y + inv[i][2] * b[2].y;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Dense linear algebra for the 3D solve. Fixed small sizes only, so the tracker
// needs no external matrix dependency.
// ---------------------------------------------------------------------------

// Cyclic Jacobi eigen-decomposition of a symmetric n x n matrix (row-major).
// evals are the eigenvalues, evecs holds the eigenvectors as columns.
void jacobiEigen(std::vector<double> A, int n, std::vector<double>& evals,
                 std::vector<double>& evecs) {
    evecs.assign(static_cast<size_t>(n) * static_cast<size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) evecs[static_cast<size_t>(i) * n + i] = 1.0;
    for (int sweep = 0; sweep < 80; ++sweep) {
        double off = 0.0;
        for (int p = 0; p < n; ++p)
            for (int q = p + 1; q < n; ++q) {
                const double a = A[static_cast<size_t>(p) * n + q];
                off += a * a;
            }
        if (off < 1e-26) break;
        for (int p = 0; p < n; ++p) {
            for (int q = p + 1; q < n; ++q) {
                const double apq = A[static_cast<size_t>(p) * n + q];
                if (std::abs(apq) < 1e-30) continue;
                const double app = A[static_cast<size_t>(p) * n + p];
                const double aqq = A[static_cast<size_t>(q) * n + q];
                const double theta = 0.5 * (aqq - app) / apq;
                const double t = (theta >= 0.0 ? 1.0 : -1.0) /
                                 (std::abs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0);
                const double s = t * c;
                for (int k = 0; k < n; ++k) {
                    const double akp = A[static_cast<size_t>(k) * n + p];
                    const double akq = A[static_cast<size_t>(k) * n + q];
                    A[static_cast<size_t>(k) * n + p] = c * akp - s * akq;
                    A[static_cast<size_t>(k) * n + q] = s * akp + c * akq;
                }
                for (int k = 0; k < n; ++k) {
                    const double apk = A[static_cast<size_t>(p) * n + k];
                    const double aqk = A[static_cast<size_t>(q) * n + k];
                    A[static_cast<size_t>(p) * n + k] = c * apk - s * aqk;
                    A[static_cast<size_t>(q) * n + k] = s * apk + c * aqk;
                }
                for (int k = 0; k < n; ++k) {
                    const double vkp = evecs[static_cast<size_t>(k) * n + p];
                    const double vkq = evecs[static_cast<size_t>(k) * n + q];
                    evecs[static_cast<size_t>(k) * n + p] = c * vkp - s * vkq;
                    evecs[static_cast<size_t>(k) * n + q] = s * vkp + c * vkq;
                }
            }
        }
    }
    evals.assign(static_cast<size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) evals[i] = A[static_cast<size_t>(i) * n + i];
}

// Eigenvector belonging to the smallest eigenvalue of a symmetric n x n matrix.
std::vector<double> smallestEigenvector(const std::vector<double>& M, int n) {
    std::vector<double> evals, evecs;
    jacobiEigen(M, n, evals, evecs);
    int best = 0;
    for (int i = 1; i < n; ++i)
        if (evals[i] < evals[best]) best = i;
    std::vector<double> v(static_cast<size_t>(n), 0.0);
    double norm = 0.0;
    for (int k = 0; k < n; ++k) {
        v[k] = evecs[static_cast<size_t>(k) * n + best];
        norm += v[k] * v[k];
    }
    norm = std::sqrt(norm);
    if (norm > 1e-12)
        for (double& x : v) x /= norm;
    return v;
}

double det3(const Mat3& M) {
    return M.m[0][0] * (M.m[1][1] * M.m[2][2] - M.m[1][2] * M.m[2][1])
         - M.m[0][1] * (M.m[1][0] * M.m[2][2] - M.m[1][2] * M.m[2][0])
         + M.m[0][2] * (M.m[1][0] * M.m[2][1] - M.m[1][1] * M.m[2][0]);
}

Mat3 transpose3(const Mat3& M) {
    Mat3 T;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) T.m[r][c] = M.m[c][r];
    return T;
}

bool inv3(const double M[3][3], double out[3][3]) {
    const double det = M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1])
                     - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0])
                     + M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
    if (std::abs(det) < 1e-14) return false;
    const double d = 1.0 / det;
    out[0][0] = (M[1][1] * M[2][2] - M[1][2] * M[2][1]) * d;
    out[0][1] = (M[0][2] * M[2][1] - M[0][1] * M[2][2]) * d;
    out[0][2] = (M[0][1] * M[1][2] - M[0][2] * M[1][1]) * d;
    out[1][0] = (M[1][2] * M[2][0] - M[1][0] * M[2][2]) * d;
    out[1][1] = (M[0][0] * M[2][2] - M[0][2] * M[2][0]) * d;
    out[1][2] = (M[0][2] * M[1][0] - M[0][0] * M[1][2]) * d;
    out[2][0] = (M[1][0] * M[2][1] - M[1][1] * M[2][0]) * d;
    out[2][1] = (M[0][1] * M[2][0] - M[0][0] * M[2][1]) * d;
    out[2][2] = (M[0][0] * M[1][1] - M[0][1] * M[1][0]) * d;
    return true;
}

// Thin 3x3 SVD: M = U diag(S) V^T, singular values sorted descending.
void svd3(const double M[3][3], Mat3& U, double S[3], Mat3& V) {
    std::vector<double> mtm(9, 0.0);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            double sum = 0.0;
            for (int k = 0; k < 3; ++k) sum += M[k][i] * M[k][j];
            mtm[static_cast<size_t>(i) * 3 + j] = sum;
        }
    std::vector<double> evals, evecs;
    jacobiEigen(mtm, 3, evals, evecs);
    int order[3] = {0, 1, 2};
    std::sort(order, order + 3, [&evals](int a, int b) { return evals[a] > evals[b]; });
    for (int c = 0; c < 3; ++c) {
        S[c] = std::sqrt(std::max(0.0, evals[order[c]]));
        for (int r = 0; r < 3; ++r) V.m[r][c] = evecs[static_cast<size_t>(r) * 3 + order[c]];
    }
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) U.m[r][c] = 0.0;
    for (int c = 0; c < 3; ++c) {
        if (S[c] < 1e-13) continue;
        for (int r = 0; r < 3; ++r)
            U.m[r][c] = (M[r][0] * V.m[0][c] + M[r][1] * V.m[1][c] + M[r][2] * V.m[2][c]) / S[c];
    }
    if (S[2] < 1e-13) {
        // Rank-deficient: complete the basis from the two valid columns.
        U.m[0][2] = U.m[1][0] * U.m[2][1] - U.m[2][0] * U.m[1][1];
        U.m[1][2] = U.m[2][0] * U.m[0][1] - U.m[0][0] * U.m[2][1];
        U.m[2][2] = U.m[0][0] * U.m[1][1] - U.m[1][0] * U.m[0][1];
        S[2] = 0.0;
    }
}

// Nearest rotation matrix to M (orthonormal, determinant +1).
Mat3 orthonormalizeRotation(const Mat3& M) {
    Mat3 U, V;
    double S[3];
    svd3(M.m, U, S, V);
    Mat3 R = matMul(U, transpose3(V));
    if (det3(R) < 0.0)
        for (int r = 0; r < 3; ++r) R.m[r][2] = -R.m[r][2];
    return R;
}

// Normalized DLT homography from a subset of correspondences.
bool fitHomographyDLT(const std::vector<Vec2>& a, const std::vector<Vec2>& b,
                      const std::vector<char>& use, double H[3][3]) {
    auto normalize = [](const std::vector<Vec2>& pts, const std::vector<char>& mask,
                        double T[3][3], std::vector<Vec2>& out) {
        double mx = 0.0, my = 0.0;
        size_t n = 0;
        for (size_t i = 0; i < pts.size(); ++i)
            if (mask[i]) { mx += pts[i].x; my += pts[i].y; ++n; }
        if (n < 4) return false;
        mx /= static_cast<double>(n);
        my /= static_cast<double>(n);
        double mean = 0.0;
        for (size_t i = 0; i < pts.size(); ++i)
            if (mask[i]) mean += std::hypot(pts[i].x - mx, pts[i].y - my);
        mean /= static_cast<double>(n);
        if (mean < 1e-9) return false;
        const double s = std::sqrt(2.0) / mean;
        T[0][0] = s; T[0][1] = 0.0; T[0][2] = -s * mx;
        T[1][0] = 0.0; T[1][1] = s; T[1][2] = -s * my;
        T[2][0] = 0.0; T[2][1] = 0.0; T[2][2] = 1.0;
        out.assign(pts.size(), Vec2{});
        for (size_t i = 0; i < pts.size(); ++i) {
            out[i].x = s * (pts[i].x - mx);
            out[i].y = s * (pts[i].y - my);
        }
        return true;
    };

    double Ta[3][3], Tb[3][3];
    std::vector<Vec2> na, nb;
    if (!normalize(a, use, Ta, na) || !normalize(b, use, Tb, nb)) return false;

    std::vector<double> ata(81, 0.0);
    for (size_t i = 0; i < a.size(); ++i) {
        if (!use[i]) continue;
        const double x = na[i].x, y = na[i].y, u = nb[i].x, v = nb[i].y;
        const double r1[9] = {-x, -y, -1.0, 0.0, 0.0, 0.0, u * x, u * y, u};
        const double r2[9] = {0.0, 0.0, 0.0, -x, -y, -1.0, v * x, v * y, v};
        for (int p = 0; p < 9; ++p)
            for (int q = 0; q < 9; ++q) ata[p * 9 + q] += r1[p] * r1[q] + r2[p] * r2[q];
    }
    const std::vector<double> h = smallestEigenvector(ata, 9);
    const double Hn[3][3] = {{h[0], h[1], h[2]}, {h[3], h[4], h[5]}, {h[6], h[7], h[8]}};
    double TbInv[3][3];
    if (!inv3(Tb, TbInv)) return false;
    double tmp[3][3];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            tmp[r][c] = 0.0;
            for (int k = 0; k < 3; ++k) tmp[r][c] += TbInv[r][k] * Hn[k][c];
        }
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            H[r][c] = 0.0;
            for (int k = 0; k < 3; ++k) H[r][c] += tmp[r][k] * Ta[k][c];
        }
    const double scale = (std::abs(H[2][2]) > 1e-12) ? H[2][2] : 1.0;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) H[r][c] /= scale;
    return true;
}

// Essential matrix from correspondences already converted to normalized camera
// coordinates, using the linear 8-point constraint on a subset.
bool essentialFromCorrespondences(const std::vector<Vec2>& n1, const std::vector<Vec2>& n2,
                                  const std::vector<char>& use, double E[3][3]) {
    std::vector<double> ata(81, 0.0);
    size_t used = 0;
    for (size_t i = 0; i < n1.size(); ++i) {
        if (!use[i]) continue;
        ++used;
        const double x1 = n1[i].x, y1 = n1[i].y, x2 = n2[i].x, y2 = n2[i].y;
        const double r[9] = {x2 * x1, x2 * y1, x2, y2 * x1, y2 * y1, y2, x1, y1, 1.0};
        for (int p = 0; p < 9; ++p)
            for (int q = 0; q < 9; ++q) ata[p * 9 + q] += r[p] * r[q];
    }
    if (used < 8) return false;
    const std::vector<double> e = smallestEigenvector(ata, 9);
    const double Eraw[3][3] = {{e[0], e[1], e[2]}, {e[3], e[4], e[5]}, {e[6], e[7], e[8]}};
    // Project onto the essential manifold: two equal singular values, the third zero.
    Mat3 U, V;
    double S[3];
    svd3(Eraw, U, S, V);
    const double s = 0.5 * (S[0] + S[1]);
    if (s < 1e-15) return false;
    Mat3 D;
    D.m[0][0] = s;
    D.m[1][1] = s;
    D.m[2][2] = 0.0;
    const Mat3 Em = matMul(matMul(U, D), transpose3(V));
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) E[r][c] = Em.m[r][c];
    return true;
}

double sampsonDistance(const double E[3][3], const Vec2& x1, const Vec2& x2) {
    const double ex1[3] = {E[0][0] * x1.x + E[0][1] * x1.y + E[0][2],
                           E[1][0] * x1.x + E[1][1] * x1.y + E[1][2],
                           E[2][0] * x1.x + E[2][1] * x1.y + E[2][2]};
    const double etx2[3] = {E[0][0] * x2.x + E[1][0] * x2.y + E[2][0],
                            E[0][1] * x2.x + E[1][1] * x2.y + E[2][1],
                            E[0][2] * x2.x + E[1][2] * x2.y + E[2][2]};
    const double num = x2.x * ex1[0] + x2.y * ex1[1] + ex1[2];
    const double den = ex1[0] * ex1[0] + ex1[1] * ex1[1] + etx2[0] * etx2[0] + etx2[1] * etx2[1];
    return std::abs(num) / std::sqrt(std::max(1e-12, den));
}

// The four (R, t) candidates carried by an essential matrix.
void decomposeEssential(const double E[3][3], Mat3 R[2], Vec3 t[2]) {
    Mat3 U, V;
    double S[3];
    svd3(E, U, S, V);
    if (det3(U) < 0.0)
        for (int r = 0; r < 3; ++r) U.m[r][2] = -U.m[r][2];
    if (det3(V) < 0.0)
        for (int r = 0; r < 3; ++r) V.m[r][2] = -V.m[r][2];
    Mat3 W;
    W.m[0][0] = 0.0; W.m[0][1] = -1.0; W.m[0][2] = 0.0;
    W.m[1][0] = 1.0; W.m[1][1] = 0.0;  W.m[1][2] = 0.0;
    W.m[2][0] = 0.0; W.m[2][1] = 0.0;  W.m[2][2] = 1.0;
    const Mat3 Vt = transpose3(V);
    R[0] = matMul(matMul(U, W), Vt);
    R[1] = matMul(matMul(U, transpose3(W)), Vt);
    t[0] = Vec3{U.m[0][2], U.m[1][2], U.m[2][2]};
    t[1] = Vec3{-U.m[0][2], -U.m[1][2], -U.m[2][2]};
}

// Linear two-view triangulation with camera 1 at the origin.
bool triangulateTwoView(const Vec2& x1, const Vec2& x2, const Mat3& R, const Vec3& t, Vec3& out) {
    const double P1[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    const double P2[3][4] = {{R.m[0][0], R.m[0][1], R.m[0][2], t.x},
                             {R.m[1][0], R.m[1][1], R.m[1][2], t.y},
                             {R.m[2][0], R.m[2][1], R.m[2][2], t.z}};
    std::vector<double> ata(16, 0.0);
    double rows[4][4];
    for (int c = 0; c < 4; ++c) {
        rows[0][c] = x1.x * P1[2][c] - P1[0][c];
        rows[1][c] = x1.y * P1[2][c] - P1[1][c];
        rows[2][c] = x2.x * P2[2][c] - P2[0][c];
        rows[3][c] = x2.y * P2[2][c] - P2[1][c];
    }
    for (int r = 0; r < 4; ++r)
        for (int p = 0; p < 4; ++p)
            for (int q = 0; q < 4; ++q) ata[p * 4 + q] += rows[r][p] * rows[r][q];
    const std::vector<double> X = smallestEigenvector(ata, 4);
    if (std::abs(X[3]) < 1e-12) return false;
    out = Vec3{X[0] / X[3], X[1] / X[3], X[2] / X[3]};
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}

// Least-squares 3D point from all its observations (multi-view linear DLT).
Vec3 triangulateMultiView(const std::vector<CameraPose>& poses,
                          const std::vector<std::pair<int, Vec2>>& obs) {
    std::vector<double> ata(16, 0.0);
    for (const auto& o : obs) {
        const CameraPose& pose = poses[static_cast<size_t>(o.first)];
        // Projection matrix P = K [R | -R C] with K = diag(f, f, 1) about (cx, cy).
        double P[3][4];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) P[r][c] = pose.rotation.m[r][c];
        const Vec3 rc = matMulVec(pose.rotation, pose.position);
        P[0][3] = -rc.x;
        P[1][3] = -rc.y;
        P[2][3] = -rc.z;
        // Fold the intrinsics in: row0 = f*row0 + cx*row2, row1 = f*row1 + cy*row2.
        double Q[3][4];
        for (int c = 0; c < 4; ++c) {
            Q[0][c] = pose.focalLengthPx * P[0][c] + pose.cx * P[2][c];
            Q[1][c] = pose.focalLengthPx * P[1][c] + pose.cy * P[2][c];
            Q[2][c] = P[2][c];
        }
        double rows[2][4];
        for (int c = 0; c < 4; ++c) {
            rows[0][c] = o.second.x * Q[2][c] - Q[0][c];
            rows[1][c] = o.second.y * Q[2][c] - Q[1][c];
        }
        for (int r = 0; r < 2; ++r)
            for (int p = 0; p < 4; ++p)
                for (int q = 0; q < 4; ++q) ata[p * 4 + q] += rows[r][p] * rows[r][q];
    }
    const std::vector<double> X = smallestEigenvector(ata, 4);
    if (std::abs(X[3]) < 1e-12) return Vec3{0, 0, 0};
    return Vec3{X[0] / X[3], X[1] / X[3], X[2] / X[3]};
}

// Gaussian elimination with partial pivoting; b receives the solution.
bool solveLinearN(std::vector<double> A, int n, std::vector<double>& b) {
    for (int col = 0; col < n; ++col) {
        int piv = col;
        for (int r = col + 1; r < n; ++r)
            if (std::abs(A[static_cast<size_t>(r) * n + col]) > std::abs(A[static_cast<size_t>(piv) * n + col])) piv = r;
        if (std::abs(A[static_cast<size_t>(piv) * n + col]) < 1e-14) return false;
        if (piv != col) {
            for (int c = 0; c < n; ++c) std::swap(A[static_cast<size_t>(col) * n + c], A[static_cast<size_t>(piv) * n + c]);
            std::swap(b[col], b[piv]);
        }
        const double d = A[static_cast<size_t>(col) * n + col];
        for (int c = col; c < n; ++c) A[static_cast<size_t>(col) * n + c] /= d;
        b[col] /= d;
        for (int r = 0; r < n; ++r) {
            if (r == col) continue;
            const double f = A[static_cast<size_t>(r) * n + col];
            if (f == 0.0) continue;
            for (int c = col; c < n; ++c) A[static_cast<size_t>(r) * n + c] -= f * A[static_cast<size_t>(col) * n + c];
            b[r] -= f * b[col];
        }
    }
    return true;
}

// Gauss-Newton refinement of one 3D point against all of its observations.
void refinePointGN(Vec3& X, const std::vector<CameraPose>& poses,
                   const std::vector<std::pair<int, Vec2>>& obs, int iterations) {
    const double kStep = 1e-5;
    for (int it = 0; it < iterations; ++it) {
        double H[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
        std::vector<double> g(3, 0.0);
        for (const auto& o : obs) {
            const CameraPose& pose = poses[static_cast<size_t>(o.first)];
            const Vec2 p0 = CameraTracker3D::projectPoint(pose, X);
            const double rx = p0.x - o.second.x, ry = p0.y - o.second.y;
            double J[3][2];
            for (int k = 0; k < 3; ++k) {
                Vec3 probe = X;
                if (k == 0) probe.x += kStep;
                if (k == 1) probe.y += kStep;
                if (k == 2) probe.z += kStep;
                const Vec2 p1 = CameraTracker3D::projectPoint(pose, probe);
                J[k][0] = (p1.x - p0.x) / kStep;
                J[k][1] = (p1.y - p0.y) / kStep;
            }
            for (int a = 0; a < 3; ++a) {
                g[a] += J[a][0] * rx + J[a][1] * ry;
                for (int b = 0; b < 3; ++b) H[a * 3 + b] += J[a][0] * J[b][0] + J[a][1] * J[b][1];
            }
        }
        for (int a = 0; a < 3; ++a) H[a * 3 + a] += 1e-6 * (H[a * 3 + a] + 1e-9);
        std::vector<double> rhs(3);
        for (int a = 0; a < 3; ++a) rhs[a] = -g[a];
        std::vector<double> A(H, H + 9);
        if (!solveLinearN(A, 3, rhs)) return;
        X.x += rhs[0]; X.y += rhs[1]; X.z += rhs[2];
        if (!std::isfinite(X.x) || !std::isfinite(X.y) || !std::isfinite(X.z)) { X = Vec3{0, 0, 0}; return; }
        if (std::abs(rhs[0]) + std::abs(rhs[1]) + std::abs(rhs[2]) < 1e-8) break;
    }
}

// Gauss-Newton refinement of a camera pose (6 DOF) against known 3D points.
void refinePoseGN(CameraPose& pose, const std::vector<Vec3>& pts,
                  const std::vector<Vec2>& obs, int iterations) {
    const double kStep = 1e-5;
    for (int it = 0; it < iterations; ++it) {
        std::vector<double> H(36, 0.0), g(6, 0.0);
        for (size_t i = 0; i < pts.size(); ++i) {
            const Vec2 p0 = CameraTracker3D::projectPoint(pose, pts[i]);
            const double rx = p0.x - obs[i].x, ry = p0.y - obs[i].y;
            double J[6][2];
            for (int k = 0; k < 3; ++k) {
                CameraPose probe = pose;
                double w[3] = {0.0, 0.0, 0.0};
                w[k] = kStep;
                probe.rotation = matMul(rodrigues(w[0], w[1], w[2]), pose.rotation);
                const Vec2 p1 = CameraTracker3D::projectPoint(probe, pts[i]);
                J[k][0] = (p1.x - p0.x) / kStep;
                J[k][1] = (p1.y - p0.y) / kStep;
            }
            for (int k = 0; k < 3; ++k) {
                CameraPose probe = pose;
                if (k == 0) probe.position.x += kStep;
                if (k == 1) probe.position.y += kStep;
                if (k == 2) probe.position.z += kStep;
                const Vec2 p1 = CameraTracker3D::projectPoint(probe, pts[i]);
                J[3 + k][0] = (p1.x - p0.x) / kStep;
                J[3 + k][1] = (p1.y - p0.y) / kStep;
            }
            for (int a = 0; a < 6; ++a) {
                g[a] += J[a][0] * rx + J[a][1] * ry;
                for (int b = 0; b < 6; ++b) H[static_cast<size_t>(a) * 6 + b] += J[a][0] * J[b][0] + J[a][1] * J[b][1];
            }
        }
        for (int a = 0; a < 6; ++a) H[static_cast<size_t>(a) * 6 + a] += 1e-6 * (H[static_cast<size_t>(a) * 6 + a] + 1e-9);
        std::vector<double> rhs(6);
        for (int a = 0; a < 6; ++a) rhs[a] = -g[a];
        if (!solveLinearN(H, 6, rhs)) return;
        pose.rotation = orthonormalizeRotation(matMul(rodrigues(rhs[0], rhs[1], rhs[2]), pose.rotation));
        pose.position.x += rhs[3];
        pose.position.y += rhs[4];
        pose.position.z += rhs[5];
        double step = 0.0;
        for (double v : rhs) step += std::abs(v);
        if (step < 1e-8) break;
    }
}

void mul3x3(const double A[3][3], const double B[3][3], double out[3][3]) {
    double tmp[3][3];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            tmp[r][c] = 0.0;
            for (int k = 0; k < 3; ++k) tmp[r][c] += A[r][k] * B[k][c];
        }
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) out[r][c] = tmp[r][c];
}

double vecNorm(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

} // namespace

Vec2 CameraTracker3D::projectPoint(const CameraPose& pose, const Vec3& worldPt) {
    Vec3 rel{worldPt.x - pose.position.x, worldPt.y - pose.position.y, worldPt.z - pose.position.z};
    Vec3 cam = matMulVec(pose.rotation, rel);
    double z = std::max(1e-4, cam.z);
    return Vec2{
        pose.focalLengthPx * (cam.x / z) + pose.cx,
        pose.focalLengthPx * (cam.y / z) + pose.cy};
}

std::vector<Feature2D> CameraTracker3D::detectFeatures(
    const ImageRGBAF& frame, int maxFeatures, int minDistance) {
    std::vector<Feature2D> result;
    if (frame.width() < 8 || frame.height() < 8) return result;

    const int w = frame.width();
    const int h = frame.height();
    std::vector<float> gray = frame.toGrayscale();

    // Compute Sobel gradients
    std::vector<float> ix(static_cast<size_t>(w) * h, 0.0f);
    std::vector<float> iy(static_cast<size_t>(w) * h, 0.0f);
    for (int y = 1; y < h - 1; ++y) {
        for (int x = 1; x < w - 1; ++x) {
            float gx = -gray[(y - 1) * w + (x - 1)] + gray[(y - 1) * w + (x + 1)]
                       - 2.0f * gray[y * w + (x - 1)] + 2.0f * gray[y * w + (x + 1)]
                       - gray[(y + 1) * w + (x - 1)] + gray[(y + 1) * w + (x + 1)];
            float gy = -gray[(y - 1) * w + (x - 1)] - 2.0f * gray[(y - 1) * w + x] - gray[(y - 1) * w + (x + 1)]
                       + gray[(y + 1) * w + (x - 1)] + 2.0f * gray[(y + 1) * w + x] + gray[(y + 1) * w + (x + 1)];
            ix[static_cast<size_t>(y) * w + x] = gx * 0.125f;
            iy[static_cast<size_t>(y) * w + x] = gy * 0.125f;
        }
    }

    // Shi-Tomasi minimum eigenvalue over 3x3 structure tensor
    std::vector<Feature2D> candidates;
    const int border = 4;
    for (int y = border; y < h - border; ++y) {
        for (int x = border; x < w - border; ++x) {
            double sxx = 0.0, syy = 0.0, sxy = 0.0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    size_t idx = static_cast<size_t>(y + dy) * w + (x + dx);
                    double gx = ix[idx];
                    double gy = iy[idx];
                    sxx += gx * gx;
                    syy += gy * gy;
                    sxy += gx * gy;
                }
            }
            double trace = sxx + syy;
            double disc = std::sqrt(std::max(0.0, (sxx - syy) * (sxx - syy) + 4.0 * sxy * sxy));
            double minEig = 0.5 * (trace - disc);
            if (minEig > 1e-4) {
                Feature2D f;
                f.pos = Vec2{static_cast<double>(x), static_cast<double>(y)};
                f.score = minEig;
                candidates.push_back(f);
            }
        }
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Feature2D& a, const Feature2D& b) { return a.score > b.score; });

    const double minDistSq = static_cast<double>(minDistance) * static_cast<double>(minDistance);
    int nextId = 0;
    for (const auto& c : candidates) {
        bool tooClose = false;
        for (const auto& kept : result) {
            double dx = c.pos.x - kept.pos.x;
            double dy = c.pos.y - kept.pos.y;
            if (dx * dx + dy * dy < minDistSq) {
                tooClose = true;
                break;
            }
        }
        if (!tooClose) {
            Feature2D kept = c;
            kept.id = nextId++;
            result.push_back(kept);
            if (static_cast<int>(result.size()) >= maxFeatures) break;
        }
    }
    return result;
}

std::vector<Feature2D> CameraTracker3D::trackFeaturesLK(
    const ImageRGBAF& prevFrame,
    const ImageRGBAF& currFrame,
    const std::vector<Feature2D>& prevFeatures,
    int windowRadius,
    int iterations) {
    std::vector<Feature2D> nextFeatures = prevFeatures;
    if (prevFrame.width() != currFrame.width() || prevFrame.height() != currFrame.height()) {
        for (auto& f : nextFeatures) f.valid = false;
        return nextFeatures;
    }

    const int w = prevFrame.width();
    const int h = prevFrame.height();
    std::vector<float> gPrev = prevFrame.toGrayscale();
    std::vector<float> gCurr = currFrame.toGrayscale();

    for (auto& feat : nextFeatures) {
        if (!feat.valid) continue;
        double px = feat.pos.x;
        double py = feat.pos.y;
        if (px < windowRadius + 2 || py < windowRadius + 2 ||
            px >= w - windowRadius - 2 || py >= h - windowRadius - 2) {
            feat.valid = false;
            continue;
        }

        // Precompute spatial gradient matrix G over window in prevFrame
        double gxx = 0.0, gyy = 0.0, gxy = 0.0;
        std::vector<float> patchI, patchGx, patchGy;
        int side = 2 * windowRadius + 1;
        patchI.reserve(static_cast<size_t>(side) * side);
        patchGx.reserve(static_cast<size_t>(side) * side);
        patchGy.reserve(static_cast<size_t>(side) * side);

        for (int dy = -windowRadius; dy <= windowRadius; ++dy) {
            for (int dx = -windowRadius; dx <= windowRadius; ++dx) {
                float sx = static_cast<float>(px + dx);
                float sy = static_cast<float>(py + dy);
                float val = sampleGrayBilinear(gPrev, w, h, sx, sy);
                float gx = 0.5f * (sampleGrayBilinear(gPrev, w, h, sx + 1.0f, sy) -
                                   sampleGrayBilinear(gPrev, w, h, sx - 1.0f, sy));
                float gy = 0.5f * (sampleGrayBilinear(gPrev, w, h, sx, sy + 1.0f) -
                                   sampleGrayBilinear(gPrev, w, h, sx, sy - 1.0f));
                patchI.push_back(val);
                patchGx.push_back(gx);
                patchGy.push_back(gy);
                gxx += gx * gx;
                gyy += gy * gy;
                gxy += gx * gy;
            }
        }

        double det = gxx * gyy - gxy * gxy;
        if (det < 1e-6) {
            feat.valid = false;
            continue;
        }
        double invDet = 1.0 / det;

        double vx = 0.0, vy = 0.0;
        bool ok = true;
        for (int it = 0; it < iterations; ++it) {
            double bx = 0.0, by = 0.0;
            size_t idx = 0;
            for (int dy = -windowRadius; dy <= windowRadius; ++dy) {
                for (int dx = -windowRadius; dx <= windowRadius; ++dx) {
                    float cx = static_cast<float>(px + vx + dx);
                    float cy = static_cast<float>(py + vy + dy);
                    if (cx < 1.0f || cy < 1.0f || cx >= w - 1.0f || cy >= h - 1.0f) {
                        ok = false;
                        break;
                    }
                    float itDiff = patchI[idx] - sampleGrayBilinear(gCurr, w, h, cx, cy);
                    bx += itDiff * patchGx[idx];
                    by += itDiff * patchGy[idx];
                    ++idx;
                }
                if (!ok) break;
            }
            if (!ok) break;

            double stepX = (gyy * bx - gxy * by) * invDet;
            double stepY = (-gxy * bx + gxx * by) * invDet;
            vx += stepX;
            vy += stepY;
            if (stepX * stepX + stepY * stepY < 1e-5) break;
        }

        if (!ok || std::abs(vx) > w * 0.25 || std::abs(vy) > h * 0.25) {
            feat.valid = false;
        } else {
            feat.pos.x = px + vx;
            feat.pos.y = py + vy;
        }
    }

    return nextFeatures;
}

RansacResult CameraTracker3D::ransacFilterMatches(
    const std::vector<Vec2>& ptsA,
    const std::vector<Vec2>& ptsB,
    int maxTrials,
    double thresholdPx) {
    RansacResult res;
    size_t n = std::min(ptsA.size(), ptsB.size());
    res.inliers.assign(n, false);
    if (n < 3) {
        res.outlierCount = static_cast<int>(n);
        return res;
    }

    std::mt19937 rng(42);
    std::uniform_int_distribution<size_t> dist(0, n - 1);
    const double threshSq = thresholdPx * thresholdPx;

    int bestInliers = -1;
    std::vector<bool> bestMask(n, false);

    for (int trial = 0; trial < maxTrials; ++trial) {
        res.trialsRun = trial + 1;
        size_t i0 = dist(rng), i1 = dist(rng), i2 = dist(rng);
        if (i0 == i1 || i1 == i2 || i0 == i2) continue;

        Vec2 sa[3] = {ptsA[i0], ptsA[i1], ptsA[i2]};
        Vec2 sb[3] = {ptsB[i0], ptsB[i1], ptsB[i2]};
        double M[2][3];
        if (!fitAffine2D(sa, sb, M)) continue;

        int count = 0;
        std::vector<bool> mask(n, false);
        for (size_t i = 0; i < n; ++i) {
            double px = M[0][0] * ptsA[i].x + M[0][1] * ptsA[i].y + M[0][2];
            double py = M[1][0] * ptsA[i].x + M[1][1] * ptsA[i].y + M[1][2];
            double dx = px - ptsB[i].x;
            double dy = py - ptsB[i].y;
            if (dx * dx + dy * dy <= threshSq) {
                mask[i] = true;
                ++count;
            }
        }

        if (count > bestInliers) {
            bestInliers = count;
            bestMask = std::move(mask);
            if (bestInliers == static_cast<int>(n)) break;
        }
    }

    res.inliers = std::move(bestMask);
    res.inlierCount = std::max(0, bestInliers);
    res.outlierCount = static_cast<int>(n) - res.inlierCount;
    return res;
}

TrackerSolveResult CameraTracker3D::solveSequence(
    const std::vector<ImageRGBAF>& frames,
    const Tracker3DParams& params,
    ProgressCallback onProgress,
    std::atomic<bool>* cancelFlag) {
    TrackerSolveResult out;
    if (frames.size() < 2) {
        out.errorMessage = "Need at least 2 frames for 3D camera tracking.";
        return out;
    }

    const int w = frames[0].width();
    const int h = frames[0].height();
    const double cx = w * 0.5;
    const double cy = h * 0.5;

    // Calibration comes first: without a focal length every reconstructed
    // distance would be an invention, so an uncalibrated solve refuses.
    double focalPx = 0.0;
    if (params.focalLengthPx > 0.0) {
        focalPx = params.focalLengthPx;
        out.calibration = CalibrationSource::ExplicitFocalLength;
    } else if (params.specifiedHorizontalFovDeg > 0.0) {
        const double fovRad = params.specifiedHorizontalFovDeg * (kPi / 180.0);
        if (fovRad >= kPi) {
            out.errorMessage = "specifiedHorizontalFovDeg must be below 180 degrees.";
            return out;
        }
        focalPx = (w * 0.5) / std::tan(fovRad * 0.5);
        out.calibration = CalibrationSource::SpecifiedFov;
    } else if (params.assumeDefaultFov) {
        focalPx = (w * 0.5) / std::tan(25.0 * kPi / 180.0);
        out.calibration = CalibrationSource::AssumedDefaultFov;
        out.assumptions.push_back(
            "No lens calibration was supplied: focal length assumed from a 50 deg horizontal "
            "field of view, so every distance is in that assumed scale.");
    } else {
        out.errorMessage =
            "Camera calibration required: set Tracker3DParams::focalLengthPx (pixels) or "
            "specifiedHorizontalFovDeg, or set assumeDefaultFov = true to accept a 50 deg "
            "horizontal field of view. A monocular solve cannot recover metric scale without a "
            "focal length, so it will not guess one.";
        return out;
    }
    out.focalLengthPx = focalPx;
    out.assumptions.push_back(
        "Monocular reconstruction: translation is recovered only up to scale. Camera positions "
        "and 3D points are in units where the first inter-frame baseline is 1.0.");

    // ---- Step 1: 2D feature detection + Lucas-Kanade tracking
    std::vector<std::vector<Feature2D>> frameTracks(frames.size());
    frameTracks[0] = detectFeatures(frames[0], params.maxFeatures, params.minFeatureDistance);
    if (frameTracks[0].size() < 4) {
        out.errorMessage = "Insufficient trackable features detected in frame 0.";
        return out;
    }
    for (size_t f = 1; f < frames.size(); ++f) {
        if (cancelFlag && cancelFlag->load()) {
            out.errorMessage = "3D Camera Tracker analysis canceled.";
            return out;
        }
        frameTracks[f] = trackFeaturesLK(
            frames[f - 1], frames[f], frameTracks[f - 1],
            params.lkWindowRadius, params.lkIterations);
        if (onProgress) {
            onProgress(1, static_cast<double>(f) / static_cast<double>(frames.size() - 1),
                       "Analyzing in background (step 1 of 2)");
        }
    }

    // Classify the shot before solving, so the reported method is the one the
    // poses below are actually solved with. Low residual flow variance over the
    // whole sequence means the camera only rotated (tripod pan); a spread of
    // flow directions means translation and parallax.
    SolveMethod appliedMethod = params.solveMethod;
    if (appliedMethod == SolveMethod::AutoDetect) {
        double accumParallax = 0.0;
        size_t pairs = 0;
        for (size_t f = 1; f < frames.size(); ++f) {
            std::vector<Vec2> prev, curr;
            for (size_t i = 0; i < frameTracks[f].size(); ++i) {
                if (frameTracks[f - 1][i].valid && frameTracks[f][i].valid) {
                    prev.push_back(frameTracks[f - 1][i].pos);
                    curr.push_back(frameTracks[f][i].pos);
                }
            }
            if (prev.size() < 3) continue;
            double mx = 0.0, my = 0.0;
            for (size_t i = 0; i < prev.size(); ++i) {
                mx += curr[i].x - prev[i].x;
                my += curr[i].y - prev[i].y;
            }
            mx /= static_cast<double>(prev.size());
            my /= static_cast<double>(prev.size());
            double var = 0.0;
            for (size_t i = 0; i < prev.size(); ++i) {
                const double ex = (curr[i].x - prev[i].x) - mx;
                const double ey = (curr[i].y - prev[i].y) - my;
                var += ex * ex + ey * ey;
            }
            accumParallax += std::sqrt(var / static_cast<double>(prev.size()));
            ++pairs;
        }
        const double avgVar = (pairs > 0) ? accumParallax / static_cast<double>(pairs) : 0.0;
        appliedMethod = (avgVar < 0.15) ? SolveMethod::TripodPan : SolveMethod::Typical;
    }

    // ---- Step 2: relative pose per frame pair
    out.cameraPoses.assign(frames.size(), CameraPose{});
    out.cameraPoses[0] = CameraPose{Mat3{}, Vec3{0.0, 0.0, 0.0}, focalPx, cx, cy, true};

    const double K[3][3] = {{focalPx, 0.0, cx}, {0.0, focalPx, cy}, {0.0, 0.0, 1.0}};
    const double Kinv[3][3] = {{1.0 / focalPx, 0.0, -cx / focalPx},
                               {0.0, 1.0 / focalPx, -cy / focalPx},
                               {0.0, 0.0, 1.0}};
    auto toNormalized = [&](const Vec2& p) {
        return Vec2{(p.x - cx) / focalPx, (p.y - cy) / focalPx};
    };
    auto rotationFromHomography = [&](const double H[3][3], Mat3& Rrel) {
        double KH[3][3], Hn[3][3];
        mul3x3(Kinv, H, KH);
        mul3x3(KH, K, Hn);
        Mat3 M;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) M.m[r][c] = Hn[r][c];
        Rrel = orthonormalizeRotation(M);
    };

    size_t solvedPairs = 0;
    bool usedRotationFallback = false;

    for (size_t f = 1; f < frames.size(); ++f) {
        if (cancelFlag && cancelFlag->load()) {
            out.errorMessage = "3D Camera Tracker analysis canceled.";
            return out;
        }

        std::vector<Vec2> ptsPrev, ptsCurr;
        for (size_t i = 0; i < frameTracks[f].size(); ++i) {
            if (frameTracks[f - 1][i].valid && frameTracks[f][i].valid) {
                ptsPrev.push_back(frameTracks[f - 1][i].pos);
                ptsCurr.push_back(frameTracks[f][i].pos);
            }
        }

        Mat3 Rrel;
        Vec3 trel{0.0, 0.0, 0.0};
        bool solved = false;

        if (ptsPrev.size() >= 4) {
            const RansacResult ransac = ransacFilterMatches(
                ptsPrev, ptsCurr, params.ransacTrials, params.ransacThresholdPx);
            std::vector<char> mask(ptsPrev.size(), 0);
            size_t inlierCount = 0;
            for (size_t i = 0; i < ptsPrev.size(); ++i) {
                if (i < ransac.inliers.size() && ransac.inliers[i]) {
                    mask[i] = 1;
                    ++inlierCount;
                }
            }

            if (appliedMethod == SolveMethod::TripodPan) {
                double H[3][3];
                if (inlierCount >= 4 && fitHomographyDLT(ptsPrev, ptsCurr, mask, H)) {
                    rotationFromHomography(H, Rrel);
                    solved = true;
                }
            } else if (inlierCount >= 8) {
                // Parallax: essential matrix over normalized coordinates.
                std::vector<Vec2> n1(ptsPrev.size()), n2(ptsCurr.size());
                for (size_t i = 0; i < ptsPrev.size(); ++i) {
                    n1[i] = toNormalized(ptsPrev[i]);
                    n2[i] = toNormalized(ptsCurr[i]);
                }
                std::vector<size_t> pool;
                for (size_t i = 0; i < mask.size(); ++i)
                    if (mask[i]) pool.push_back(i);

                const double thresholdNorm = params.ransacThresholdPx / focalPx;
                std::mt19937 rng(static_cast<unsigned>(20260607u + f));
                std::vector<char> use(n1.size(), 0);
                std::vector<char> bestMask(n1.size(), 0);
                double bestE[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
                int bestCount = -1;
                const int trials = std::max(64, params.ransacTrials);
                for (int trial = 0; trial < trials; ++trial) {
                    std::vector<size_t> bag = pool;
                    std::vector<size_t> sample;
                    for (int k = 0; k < 8 && !bag.empty(); ++k) {
                        std::uniform_int_distribution<size_t> dist(0, bag.size() - 1);
                        const size_t pick = dist(rng);
                        sample.push_back(bag[pick]);
                        bag[pick] = bag.back();
                        bag.pop_back();
                    }
                    if (sample.size() < 8) break;
                    std::fill(use.begin(), use.end(), 0);
                    for (size_t s : sample) use[s] = 1;
                    double E[3][3];
                    if (!essentialFromCorrespondences(n1, n2, use, E)) continue;
                    std::vector<char> inl(n1.size(), 0);
                    int count = 0;
                    for (size_t i : pool) {
                        if (sampsonDistance(E, n1[i], n2[i]) < thresholdNorm) {
                            inl[i] = 1;
                            ++count;
                        }
                    }
                    if (count > bestCount) {
                        bestCount = count;
                        bestMask = inl;
                        for (int r = 0; r < 3; ++r)
                            for (int c = 0; c < 3; ++c) bestE[r][c] = E[r][c];
                    }
                }

                if (bestCount >= 8 && essentialFromCorrespondences(n1, n2, bestMask, bestE)) {
                    Mat3 Rcand[2];
                    Vec3 tcand[2];
                    decomposeEssential(bestE, Rcand, tcand);
                    int bestCombo = -1;
                    double bestScore = -1.0;
                    for (int c = 0; c < 4; ++c) {
                        const Mat3& R = Rcand[c / 2];
                        const Vec3& t = tcand[c % 2];
                        double score = 0.0;
                        for (size_t i : pool) {
                            if (!bestMask[i]) continue;
                            Vec3 X;
                            if (!triangulateTwoView(n1[i], n2[i], R, t, X)) continue;
                            const Vec3 x2 = matMulVec(R, X);
                            const double z2 = x2.z + t.z;
                            if (X.z > 1e-6 && z2 > 1e-6) score += 1.0;
                        }
                        if (score > bestScore) {
                            bestScore = score;
                            bestCombo = c;
                        }
                    }
                    if (bestCombo >= 0 && bestScore > 0.0) {
                        Rrel = Rcand[bestCombo / 2];
                        trel = tcand[bestCombo % 2];
                        const double n = vecNorm(trel);
                        if (n > 1e-9) {
                            trel.x /= n;
                            trel.y /= n;
                            trel.z /= n;
                        }
                        solved = true;
                    }
                }
            }

            if (!solved && inlierCount >= 4) {
                // Too little parallax for a full pose: keep the rotation the
                // homography carries and no translation, and say so.
                double H[3][3];
                if (fitHomographyDLT(ptsPrev, ptsCurr, mask, H)) {
                    rotationFromHomography(H, Rrel);
                    solved = true;
                    usedRotationFallback = true;
                }
            }
        }

        CameraPose pose = out.cameraPoses[f - 1];
        if (solved) {
            pose.rotation = matMul(Rrel, pose.rotation);
            const Vec3 rt = matMulVec(transpose3(pose.rotation), trel);
            pose.position.x -= rt.x;
            pose.position.y -= rt.y;
            pose.position.z -= rt.z;
            ++solvedPairs;
        }
        pose.valid = true;
        out.cameraPoses[f] = pose;

        if (onProgress) {
            onProgress(2, static_cast<double>(f) / static_cast<double>(frames.size() - 1),
                       "Solving Camera (step 2 of 2)");
        }
    }

    out.methodUsed = appliedMethod;
    if (usedRotationFallback) {
        out.assumptions.push_back(
            "At least one frame pair carried too little parallax for a full pose solve; those "
            "frames were solved as rotation only, with no translation.");
    }

    double maxBaseline = 0.0;
    for (size_t f = 1; f < out.cameraPoses.size(); ++f)
        maxBaseline = std::max(maxBaseline, vecNorm(out.cameraPoses[f].position));

    if (maxBaseline < 1e-9) {
        // Pure rotation: depth is unobservable, so report the rotation residual
        // instead of inventing 3D points at a made-up depth.
        out.assumptions.push_back(
            "Rotation-only sequence: camera translation and scene depth cannot be recovered from "
            "these frames, so no 3D track points were reconstructed.");
        double total = 0.0;
        int count = 0;
        for (size_t i = 0; i < frameTracks[0].size(); ++i) {
            if (!frameTracks[0][i].valid) continue;
            const Vec2 n0 = toNormalized(frameTracks[0][i].pos);
            for (size_t f = 1; f < frames.size(); ++f) {
                if (!frameTracks[f][i].valid) continue;
                const Vec3 ray = matMulVec(out.cameraPoses[f].rotation, Vec3{n0.x, n0.y, 1.0});
                if (ray.z <= 1e-6) continue;
                const double px = focalPx * (ray.x / ray.z) + cx;
                const double py = focalPx * (ray.y / ray.z) + cy;
                total += std::hypot(px - frameTracks[f][i].pos.x, py - frameTracks[f][i].pos.y);
                ++count;
            }
        }
        out.averageErrorPixels = (count > 0) ? total / static_cast<double>(count) : 0.0;
        out.success = solvedPairs > 0;
        if (!out.success) out.errorMessage = "No frame pair could be solved.";
        return out;
    }

    // ---- Step 3: triangulate the tracks, then refine points and poses
    std::vector<TrackPoint3D> tracks;
    for (size_t i = 0; i < frameTracks[0].size(); ++i) {
        TrackPoint3D tp;
        tp.id = frameTracks[0][i].id;
        for (size_t f = 0; f < frames.size(); ++f) {
            if (frameTracks[f][i].valid) {
                tp.observations.push_back({static_cast<int>(f), frameTracks[f][i].pos});
            }
        }
        if (tp.observations.size() < 2) continue;
        tracks.push_back(std::move(tp));
    }

    if (tracks.empty()) {
        out.errorMessage = "No feature was tracked across two frames; nothing to triangulate.";
        return out;
    }

    for (auto& tp : tracks) tp.worldPos = triangulateMultiView(out.cameraPoses, tp.observations);

    auto poseError = [&](size_t f, const std::vector<Vec3>& pts, const std::vector<Vec2>& obs) {
        double sum = 0.0;
        for (size_t i = 0; i < pts.size(); ++i) {
            const Vec2 p = projectPoint(out.cameraPoses[f], pts[i]);
            sum += std::hypot(p.x - obs[i].x, p.y - obs[i].y);
        }
        return pts.empty() ? 0.0 : sum / static_cast<double>(pts.size());
    };

    // Alternating point and pose refinement with the gauge fixed at frame 0.
    for (int round = 0; round < 4; ++round) {
        for (auto& tp : tracks) refinePointGN(tp.worldPos, out.cameraPoses, tp.observations, 4);

        for (size_t f = 1; f < out.cameraPoses.size(); ++f) {
            std::vector<Vec3> pts;
            std::vector<Vec2> obs;
            for (const auto& tp : tracks) {
                for (const auto& o : tp.observations) {
                    if (static_cast<size_t>(o.first) == f) {
                        pts.push_back(tp.worldPos);
                        obs.push_back(o.second);
                    }
                }
            }
            if (pts.size() < 6) continue;
            const CameraPose original = out.cameraPoses[f];
            const double before = poseError(f, pts, obs);
            CameraPose candidate = original;
            refinePoseGN(candidate, pts, obs, 3);
            out.cameraPoses[f] = candidate;
            if (poseError(f, pts, obs) > before) out.cameraPoses[f] = original;
        }
    }

    double totalErr = 0.0;
    int totalObs = 0;
    for (auto& tp : tracks) {
        double err = 0.0;
        for (const auto& o : tp.observations) {
            const Vec2 proj = projectPoint(out.cameraPoses[static_cast<size_t>(o.first)], tp.worldPos);
            err += std::hypot(proj.x - o.second.x, proj.y - o.second.y);
        }
        tp.reprojectionErrorPx = err / static_cast<double>(tp.observations.size());
        totalErr += err;
        totalObs += static_cast<int>(tp.observations.size());
        out.trackPoints.push_back(std::move(tp));
    }
    out.averageErrorPixels = (totalObs > 0) ? (totalErr / static_cast<double>(totalObs)) : 0.0;
    out.success = !out.trackPoints.empty() && solvedPairs > 0;
    if (!out.success && out.errorMessage.empty()) {
        out.errorMessage = "The 3D solve did not converge on any frame pair.";
    }
    return out;
}

Plane3D CameraTracker3D::fitGroundPlane(const std::vector<Vec3>& points) {
    Plane3D plane;
    if (points.size() < 3) return plane;

    // Centroid
    Vec3 c{0, 0, 0};
    for (const auto& p : points) {
        c.x += p.x; c.y += p.y; c.z += p.z;
    }
    double invN = 1.0 / static_cast<double>(points.size());
    c.x *= invN; c.y *= invN; c.z *= invN;
    plane.origin = c;

    // Exact cross-product normal for 3 points, or averaged cross-products around centroid for >3 points
    Vec3 accum{0, 0, 0};
    for (size_t i = 0; i + 1 < points.size(); ++i) {
        Vec3 u{points[i].x - c.x, points[i].y - c.y, points[i].z - c.z};
        Vec3 v{points[i + 1].x - c.x, points[i + 1].y - c.y, points[i + 1].z - c.z};
        accum.x += u.y * v.z - u.z * v.y;
        accum.y += u.z * v.x - u.x * v.z;
        accum.z += u.x * v.y - u.y * v.x;
    }
    double len = std::sqrt(accum.x * accum.x + accum.y * accum.y + accum.z * accum.z);
    if (len < 1e-9) return plane;
    plane.normal = Vec3{accum.x / len, accum.y / len, accum.z / len};
    plane.valid = true;
    return plane;
}

// ── AsyncTrackerJobManager ───────────────────────────────────────────────────

AsyncTrackerJobManager::~AsyncTrackerJobManager() {
    std::vector<std::shared_ptr<JobRecord>> records;
    {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        for (auto& kv : jobs_) {
            kv.second->cancelRequested.store(true);
            records.push_back(kv.second);
        }
    }
    for (auto& rec : records) {
        if (rec->worker.joinable()) rec->worker.join();
    }
}

AsyncTrackerJobManager::JobId AsyncTrackerJobManager::createJob(
    std::vector<ImageRGBAF> frames, Tracker3DParams params) {
    auto rec = std::make_shared<JobRecord>();
    JobId id = 0;
    {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        id = nextId_++;
        rec->status = TrackingJobStatus{TrackingJobState::Running, 0.0, "Starting analysis"};
        jobs_[id] = rec;
    }

    rec->worker = std::thread([rec, frames = std::move(frames), params]() {
        auto progressCb = [rec](int, double p, const std::string& msg) {
            std::lock_guard<std::mutex> lock(rec->mtx);
            rec->status.progress01 = p;
            rec->status.message = msg;
        };

        TrackerSolveResult res = CameraTracker3D::solveSequence(
            frames, params, progressCb, &rec->cancelRequested);

        std::lock_guard<std::mutex> lock(rec->mtx);
        rec->result = std::move(res);
        if (rec->cancelRequested.load()) {
            rec->status.state = TrackingJobState::Cancelled;
            rec->status.message = "Cancelled";
        } else if (rec->result.success) {
            rec->status.state = TrackingJobState::Completed;
            rec->status.progress01 = 1.0;
            rec->status.message = "Camera Tracking finished";
        } else {
            rec->status.state = TrackingJobState::Failed;
            rec->status.message = rec->result.errorMessage;
        }
    });

    return id;
}

TrackingJobStatus AsyncTrackerJobManager::getJobStatus(JobId id) const {
    std::shared_ptr<JobRecord> rec;
    {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        auto it = jobs_.find(id);
        if (it == jobs_.end()) return TrackingJobStatus{TrackingJobState::Failed, 0.0, "Unknown job"};
        rec = it->second;
    }
    std::lock_guard<std::mutex> lock(rec->mtx);
    return rec->status;
}

bool AsyncTrackerJobManager::cancelJob(JobId id) {
    std::shared_ptr<JobRecord> rec;
    {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        auto it = jobs_.find(id);
        if (it == jobs_.end()) return false;
        rec = it->second;
    }
    rec->cancelRequested.store(true);
    return true;
}

bool AsyncTrackerJobManager::getJobResult(JobId id, TrackerSolveResult& outResult) const {
    std::shared_ptr<JobRecord> rec;
    {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        auto it = jobs_.find(id);
        if (it == jobs_.end()) return false;
        rec = it->second;
    }
    std::lock_guard<std::mutex> lock(rec->mtx);
    if (rec->status.state != TrackingJobState::Completed) return false;
    outResult = rec->result;
    return true;
}

} // namespace vfx
