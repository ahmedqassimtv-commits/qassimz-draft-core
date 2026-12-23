#include "vfx/stabilizer.hpp"
#include "vfx/camera_tracker_3d.hpp"
#include "vfx/distort.hpp"

#include <algorithm>
#include <cmath>

namespace vfx {

std::vector<ImageRGBAF> VideoStabilizer::stabilizeSequence(
    const std::vector<ImageRGBAF>& frames, const StabilizerParams& params) {
    if (frames.size() < 2) return frames;
    const size_t n = frames.size();

    // 1. Estimate cumulative 2D camera trajectory via LK + RANSAC
    std::vector<Motion2D> traj(n);
    for (size_t f = 1; f < n; ++f) {
        auto feats = CameraTracker3D::detectFeatures(frames[f - 1], 100, 10);
        auto tracked = CameraTracker3D::trackFeaturesLK(frames[f - 1], frames[f], feats, 5, 10);
        std::vector<Vec2> a, b;
        for (size_t i = 0; i < tracked.size(); ++i) {
            if (feats[i].valid && tracked[i].valid) {
                a.push_back(feats[i].pos);
                b.push_back(tracked[i].pos);
            }
        }
        auto ransac = CameraTracker3D::ransacFilterMatches(a, b, 120, 2.0);
        double dx = 0.0, dy = 0.0, dAngle = 0.0;
        if (ransac.inlierCount > 0) {
            double cax = 0.0, cay = 0.0, cbx = 0.0, cby = 0.0;
            size_t used = 0;
            for (size_t i = 0; i < a.size(); ++i) {
                if (!ransac.inliers[i]) continue;
                cax += a[i].x; cay += a[i].y;
                cbx += b[i].x; cby += b[i].y;
                ++used;
            }
            if (used > 0) {
                cax /= static_cast<double>(used); cay /= static_cast<double>(used);
                cbx /= static_cast<double>(used); cby /= static_cast<double>(used);
                dx = cbx - cax;
                dy = cby - cay;
                // In-plane rotation by least squares on the centred
                // correspondences (the 2D Procrustes solution).
                double num = 0.0, den = 0.0;
                for (size_t i = 0; i < a.size(); ++i) {
                    if (!ransac.inliers[i]) continue;
                    const double ax = a[i].x - cax, ay = a[i].y - cay;
                    const double bx = b[i].x - cbx, by = b[i].y - cby;
                    num += ax * by - ay * bx;
                    den += ax * bx + ay * by;
                }
                if (std::abs(den) > 1e-9 || std::abs(num) > 1e-9) {
                    dAngle = std::atan2(num, den);
                }
            }
        }
        traj[f].dx = traj[f - 1].dx + dx;
        traj[f].dy = traj[f - 1].dy + dy;
        traj[f].dAngleRad = traj[f - 1].dAngleRad + dAngle;
    }

    // 2. Smooth trajectory with temporal Gaussian filter
    int r = std::max(1, params.smoothingRadiusFrames);
    double sigma = std::max(1.0, r * 0.5);
    std::vector<Motion2D> smooth(n);
    double maxShiftX = 0.0, maxShiftY = 0.0, maxAngle = 0.0;

    for (size_t f = 0; f < n; ++f) {
        double wSum = 0.0, sx = 0.0, sy = 0.0, sa = 0.0;
        for (int k = -r; k <= r; ++k) {
            int idx = std::max(0, std::min(static_cast<int>(n) - 1, static_cast<int>(f) + k));
            double wt = std::exp(-(k * k) / (2.0 * sigma * sigma));
            sx += traj[idx].dx * wt;
            sy += traj[idx].dy * wt;
            sa += traj[idx].dAngleRad * wt;
            wSum += wt;
        }
        smooth[f].dx = sx / wSum;
        smooth[f].dy = sy / wSum;
        smooth[f].dAngleRad = sa / wSum;
        maxShiftX = std::max(maxShiftX, std::abs(smooth[f].dx - traj[f].dx));
        maxShiftY = std::max(maxShiftY, std::abs(smooth[f].dy - traj[f].dy));
        maxAngle = std::max(maxAngle, std::abs(smooth[f].dAngleRad - traj[f].dAngleRad));
    }

    // 3. Apply inverse shake compensation + optional auto-scale to hide borders
    float autoScale = 1.0f;
    if (params.autoScaleBorders && !frames[0].empty()) {
        float sx = 1.0f + 2.0f * static_cast<float>(maxShiftX) / std::max(1, frames[0].width());
        float sy = 1.0f + 2.0f * static_cast<float>(maxShiftY) / std::max(1, frames[0].height());
        // A rotation of theta pushes the frame corners out by |cos|+|sin|.
        float sRot = static_cast<float>(std::abs(std::cos(maxAngle)) + std::abs(std::sin(maxAngle)));
        autoScale = std::min(params.maxAutoScale, std::max({sx, sy, sRot}));
    }

    std::vector<ImageRGBAF> out(n);
    for (size_t f = 0; f < n; ++f) {
        double corrX = smooth[f].dx - traj[f].dx;
        double corrY = smooth[f].dy - traj[f].dy;
        Transform2DParams tp;
        tp.positionX = 0.5f + static_cast<float>(corrX) / std::max(1, frames[f].width());
        tp.positionY = 0.5f + static_cast<float>(corrY) / std::max(1, frames[f].height());
        tp.scaleX = autoScale;
        tp.scaleY = autoScale;
        tp.rotationDeg = static_cast<float>((smooth[f].dAngleRad - traj[f].dAngleRad) * 180.0 / 3.14159265358979323846);
        out[f] = Distort::transform2D(frames[f], tp);
    }
    return out;
}

} // namespace vfx
