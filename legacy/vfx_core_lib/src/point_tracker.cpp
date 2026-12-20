#include "vfx/point_tracker.hpp"

#include "vfx/optical_flow.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vfx {
namespace {

constexpr double kPi = 3.14159265358979323846;

// Reference-patch coordinates to frame coordinates: rotate and scale about the
// patch centre, then translate. This is the smallest transform that carries
// position, size and angle, which is exactly what a point track has to deliver
// to a target. A similarity of (tx, ty, 1, 0) means "unchanged".
struct Similarity {
    double tx = 0.0;
    double ty = 0.0;
    double scale = 1.0;
    double rotation = 0.0;
};

Vec2 applySimilarity(const Similarity& sim, double u, double v) {
    const double c = std::cos(sim.rotation) * sim.scale;
    const double s = std::sin(sim.rotation) * sim.scale;
    return Vec2{sim.tx + c * u - s * v, sim.ty + s * u + c * v};
}

struct RefineOptions {
    int patchRadius = 6;
    int iterations = 20;
    bool estimateScale = true;
    bool estimateRotation = true;
    double minScale = 0.3;
    double maxScale = 3.5;
    double maxRotationRad = kPi * 0.5;
};

struct GrayPyramid {
    std::vector<std::vector<float>> levels;
    std::vector<int> width;
    std::vector<int> height;
    int levelCount() const { return static_cast<int>(levels.size()); }
};

float sampleGray(const std::vector<float>& img, int w, int h, double x, double y) {
    const double cx = std::max(0.0, std::min(static_cast<double>(w - 1), x));
    const double cy = std::max(0.0, std::min(static_cast<double>(h - 1), y));
    const int x0 = static_cast<int>(std::floor(cx));
    const int y0 = static_cast<int>(std::floor(cy));
    const int x1 = std::min(x0 + 1, w - 1);
    const int y1 = std::min(y0 + 1, h - 1);
    const double fx = cx - static_cast<double>(x0);
    const double fy = cy - static_cast<double>(y0);
    const size_t row0 = static_cast<size_t>(y0) * static_cast<size_t>(w);
    const size_t row1 = static_cast<size_t>(y1) * static_cast<size_t>(w);
    const double p00 = img[row0 + static_cast<size_t>(x0)];
    const double p10 = img[row0 + static_cast<size_t>(x1)];
    const double p01 = img[row1 + static_cast<size_t>(x0)];
    const double p11 = img[row1 + static_cast<size_t>(x1)];
    const double top = p00 + (p10 - p00) * fx;
    const double bot = p01 + (p11 - p01) * fx;
    return static_cast<float>(top + (bot - top) * fy);
}

// Half-resolution levels, each one a 2x2 average of the level above. Coarse
// levels let a fast zoom or a large rotation land in the right basin before the
// full-resolution pass refines it.
GrayPyramid buildPyramid(const ImageRGBAF& frame, int levels, int minSide) {
    GrayPyramid pyr;
    if (frame.empty()) return pyr;
    pyr.levels.push_back(frame.toGrayscale());
    pyr.width.push_back(frame.width());
    pyr.height.push_back(frame.height());
    const int wanted = std::max(1, levels);
    for (int l = 1; l < wanted; ++l) {
        const int pw = pyr.width.back();
        const int ph = pyr.height.back();
        const int w = pw / 2;
        const int h = ph / 2;
        if (w < minSide || h < minSide) break; // stop before a level too small to hold a patch
        std::vector<float> down(static_cast<size_t>(w) * static_cast<size_t>(h), 0.0f);
        const std::vector<float>& up = pyr.levels.back();
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t i00 = static_cast<size_t>(2 * y) * static_cast<size_t>(pw) + static_cast<size_t>(2 * x);
                down[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
                    0.25f * (up[i00] + up[i00 + 1] + up[i00 + static_cast<size_t>(pw)] +
                             up[i00 + static_cast<size_t>(pw) + 1]);
            }
        }
        pyr.levels.push_back(std::move(down));
        pyr.width.push_back(w);
        pyr.height.push_back(h);
    }
    return pyr;
}

// Gaussian elimination with partial pivoting on the 4x4 normal equations of the
// similarity update. Returns false when the patch has no gradient in some
// direction, which is the honest answer for a flat region.
bool solve4(double a[4][4], const double b[4], double out[4]) {
    double m[4][5];
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) m[i][j] = a[i][j];
        m[i][4] = b[i];
    }
    for (int col = 0; col < 4; ++col) {
        int pivot = col;
        for (int r = col + 1; r < 4; ++r) {
            if (std::abs(m[r][col]) > std::abs(m[pivot][col])) pivot = r;
        }
        if (std::abs(m[pivot][col]) < 1e-12) return false;
        if (pivot != col) {
            for (int j = col; j < 5; ++j) std::swap(m[pivot][j], m[col][j]);
        }
        const double d = m[col][col];
        for (int j = col; j < 5; ++j) m[col][j] /= d;
        for (int r = 0; r < 4; ++r) {
            if (r == col) continue;
            const double f = m[r][col];
            if (f == 0.0) continue;
            for (int j = col; j < 5; ++j) m[r][j] -= f * m[col][j];
        }
    }
    for (int i = 0; i < 4; ++i) out[i] = m[i][4];
    return true;
}

// One Gauss-Newton pass set at one pyramid level: minimise the intensity
// difference between the reference patch and the patch the current similarity
// estimate lands on, solving for translation, rotation and scale together.
bool refineAtLevel(const GrayPyramid& ref, const GrayPyramid& cur, double refX, double refY,
                   int level, const RefineOptions& opt, Similarity& sim) {
    const double q = static_cast<double>(1 << level);
    const std::vector<float>& curImg = cur.levels[static_cast<size_t>(level)];
    const std::vector<float>& refImg = ref.levels[static_cast<size_t>(level)];
    const int cw = cur.width[static_cast<size_t>(level)];
    const int ch = cur.height[static_cast<size_t>(level)];
    const int rw = ref.width[static_cast<size_t>(level)];
    const int rh = ref.height[static_cast<size_t>(level)];
    const int R = opt.patchRadius;
    // Sum of squared differences over the patch: the quantity the update is
    // trying to reduce, used below to reject a step that made the match worse.
    auto patchCost = [&](const Similarity& s) {
        const double cc = std::cos(s.rotation);
        const double ss = std::sin(s.rotation);
        double sum = 0.0;
        for (int v = -R; v <= R; ++v) {
            for (int u = -R; u <= R; ++u) {
                const double X = s.tx + s.scale * (cc * u - ss * v);
                const double Y = s.ty + s.scale * (ss * u + cc * v);
                const double r = sampleGray(curImg, cw, ch, X / q, Y / q) -
                                 sampleGray(refImg, rw, rh, (refX + u) / q, (refY + v) / q);
                sum += r * r;
            }
        }
        return sum;
    };

    for (int it = 0; it < opt.iterations; ++it) {
        const double c = std::cos(sim.rotation);
        const double s = std::sin(sim.rotation);
        double A[4][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}};
        double b[4] = {0.0, 0.0, 0.0, 0.0};

        for (int v = -R; v <= R; ++v) {
            for (int u = -R; u <= R; ++u) {
                const double X = sim.tx + sim.scale * (c * u - s * v);
                const double Y = sim.ty + sim.scale * (s * u + c * v);
                const double xl = X / q;
                const double yl = Y / q;
                const double gx = 0.5 * (sampleGray(curImg, cw, ch, xl + 1.0, yl) -
                                         sampleGray(curImg, cw, ch, xl - 1.0, yl));
                const double gy = 0.5 * (sampleGray(curImg, cw, ch, xl, yl + 1.0) -
                                         sampleGray(curImg, cw, ch, xl, yl - 1.0));
                const double r = sampleGray(curImg, cw, ch, xl, yl) -
                                 sampleGray(refImg, rw, rh, (refX + u) / q, (refY + v) / q);

                double J[4] = {gx / q, gy / q, 0.0, 0.0};
                if (opt.estimateRotation) {
                    J[2] = (gx * (-sim.scale * s * u - sim.scale * c * v) +
                            gy * (sim.scale * c * u - sim.scale * s * v)) / q;
                }
                if (opt.estimateScale) {
                    J[3] = (gx * (c * u - s * v) + gy * (s * u + c * v)) / q;
                }
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) A[i][j] += J[i] * J[j];
                    b[i] -= J[i] * r;
                }
            }
        }

        const double trace = A[0][0] + A[1][1] + A[2][2] + A[3][3];
        if (!(trace > 0.0)) return false;
        const double lambda = 1e-6 * trace + 1e-9;
        for (int i = 0; i < 4; ++i) A[i][i] += lambda;

        double d[4] = {0.0, 0.0, 0.0, 0.0};
        if (!solve4(A, b, d)) return false;

        // One linearised step can be far too long: on a weakly textured patch the
        // rotation and scale terms trade against each other, and a single solve
        // can throw the patch across the frame. Limit the step, then keep it only
        // if it actually reduced the difference.
        const double maxStep = 4.0 / q;
        d[0] = std::max(-maxStep, std::min(maxStep, d[0]));
        d[1] = std::max(-maxStep, std::min(maxStep, d[1]));
        if (opt.estimateRotation) d[2] = std::max(-0.15, std::min(0.15, d[2]));
        if (opt.estimateScale) d[3] = std::max(-0.10, std::min(0.10, d[3]));

        const double costBefore = patchCost(sim);
        bool accepted = false;
        for (double alpha = 1.0; alpha >= 0.125; alpha *= 0.5) {
            Similarity candidate = sim;
            candidate.tx += alpha * d[0];
            candidate.ty += alpha * d[1];
            if (opt.estimateRotation) candidate.rotation += alpha * d[2];
            if (opt.estimateScale) candidate.scale += alpha * d[3];
            candidate.scale = std::max(opt.minScale, std::min(opt.maxScale, candidate.scale));
            candidate.rotation = std::max(-opt.maxRotationRad, std::min(opt.maxRotationRad, candidate.rotation));
            if (patchCost(candidate) <= costBefore) {
                sim = candidate;
                accepted = true;
                break;
            }
        }
        if (!accepted) break; // at the local minimum this patch can reach

        const bool converged = std::abs(d[0]) < 0.01 && std::abs(d[1]) < 0.01 &&
                               (!opt.estimateRotation || std::abs(d[2]) < 1e-4) &&
                               (!opt.estimateScale || std::abs(d[3]) < 1e-4);
        if (converged) break;
    }
    return true;
}

bool refineSimilarity(const GrayPyramid& ref, const GrayPyramid& cur, const Vec2& refPos,
                      const RefineOptions& opt, Similarity& sim) {
    const int levels = std::min(ref.levelCount(), cur.levelCount());
    for (int level = levels - 1; level >= 0; --level) {
        if (!refineAtLevel(ref, cur, refPos.x, refPos.y, level, opt, sim)) return false;
    }
    return true;
}

bool patchInsideFrame(const Similarity& sim, int R, int w, int h) {
    const Vec2 corners[4] = {applySimilarity(sim, -R, -R), applySimilarity(sim, R, -R),
                             applySimilarity(sim, R, R), applySimilarity(sim, -R, R)};
    for (const Vec2& p : corners) {
        if (p.x < 0.0 || p.y < 0.0 || p.x > static_cast<double>(w - 1) || p.y > static_cast<double>(h - 1)) {
            return false;
        }
    }
    return true;
}

// Normalised cross-correlation between the reference patch and the patch the
// similarity lands on. This is the gate that decides whether a position is a
// match or a guess: a patch under an occluder correlates far below the floor.
double patchNcc(const GrayPyramid& ref, const GrayPyramid& cur, const Vec2& refPos, int R,
                const Similarity& sim) {
    const int rw = ref.width[0];
    const int rh = ref.height[0];
    const int cw = cur.width[0];
    const int ch = cur.height[0];
    const std::vector<float>& refImg = ref.levels[0];
    const std::vector<float>& curImg = cur.levels[0];

    double sa = 0.0, sb = 0.0, saa = 0.0, sbb = 0.0, sab = 0.0;
    int count = 0;
    for (int v = -R; v <= R; ++v) {
        for (int u = -R; u <= R; ++u) {
            const Vec2 p = applySimilarity(sim, u, v);
            if (p.x < 0.0 || p.y < 0.0 || p.x > static_cast<double>(cw - 1) || p.y > static_cast<double>(ch - 1)) {
                return -1.0;
            }
            const double a = sampleGray(refImg, rw, rh, refPos.x + u, refPos.y + v);
            const double b = sampleGray(curImg, cw, ch, p.x, p.y);
            sa += a;
            sb += b;
            saa += a * a;
            sbb += b * b;
            sab += a * b;
            ++count;
        }
    }
    if (count <= 0) return -1.0;
    const double n = static_cast<double>(count);
    const double num = n * sab - sa * sb;
    const double den = std::sqrt((n * saa - sa * sa) * (n * sbb - sb * sb));
    if (!(den > 1e-12)) return -1.0;
    return num / den;
}

double wrapAngle(double radians) {
    while (radians > kPi) radians -= 2.0 * kPi;
    while (radians < -kPi) radians += 2.0 * kPi;
    return radians;
}

// Ramer-Douglas-Peucker over the valid samples: keep the frames a straight line
// between the surrounding keys cannot reproduce inside the tolerances.
std::vector<int> chooseKeyFrames(const PointTrack& track, const std::vector<int>& validFrames,
                                 const KeyframeTrackOptions& opt) {
    const bool reduce = opt.positionTolerancePx > 0.0 || opt.scaleTolerance > 0.0 ||
                        opt.rotationToleranceDeg > 0.0;
    if (!reduce || validFrames.size() <= 2) return validFrames;

    auto errorAt = [&](int frame, int aFrame, int bFrame) {
        const PointTrackSample& s = track.samples[static_cast<size_t>(frame)];
        const PointTrackSample& a = track.samples[static_cast<size_t>(aFrame)];
        const PointTrackSample& b = track.samples[static_cast<size_t>(bFrame)];
        const double span = static_cast<double>(bFrame - aFrame);
        const double t = span > 0.0 ? static_cast<double>(frame - aFrame) / span : 0.0;
        double err = 0.0;
        if (opt.positionTolerancePx > 0.0) {
            const double ix = a.pos.x + (b.pos.x - a.pos.x) * t;
            const double iy = a.pos.y + (b.pos.y - a.pos.y) * t;
            err = std::max(err, std::hypot(s.pos.x - ix, s.pos.y - iy) / opt.positionTolerancePx);
        }
        if (opt.scaleTolerance > 0.0) {
            const double is = a.scale + (b.scale - a.scale) * t;
            err = std::max(err, std::abs(s.scale - is) / opt.scaleTolerance);
        }
        if (opt.rotationToleranceDeg > 0.0) {
            const double ia = a.rotationRad + (b.rotationRad - a.rotationRad) * t;
            const double degrees = std::abs(wrapAngle(s.rotationRad - ia)) * 180.0 / kPi;
            err = std::max(err, degrees / opt.rotationToleranceDeg);
        }
        return err;
    };

    std::vector<size_t> keep{0, validFrames.size() - 1};
    std::vector<std::pair<size_t, size_t>> pending{{0, validFrames.size() - 1}};
    while (!pending.empty()) {
        const std::pair<size_t, size_t> range = pending.back();
        pending.pop_back();
        if (range.second <= range.first + 1) continue;
        size_t worstIndex = range.first;
        double worstError = 0.0;
        for (size_t k = range.first + 1; k < range.second; ++k) {
            const double err = errorAt(validFrames[k], validFrames[range.first], validFrames[range.second]);
            if (err > worstError) {
                worstError = err;
                worstIndex = k;
            }
        }
        if (worstError > 1.0) {
            keep.push_back(worstIndex);
            pending.push_back({range.first, worstIndex});
            pending.push_back({worstIndex, range.second});
        }
    }
    std::sort(keep.begin(), keep.end());
    keep.erase(std::unique(keep.begin(), keep.end()), keep.end());

    std::vector<int> keys;
    keys.reserve(keep.size());
    for (size_t k : keep) keys.push_back(validFrames[k]);
    return keys;
}

} // namespace

int PointTrackResult::validTrackCount() const {
    int count = 0;
    for (const auto& t : tracks) {
        if (t.validCount > 0) ++count;
    }
    return count;
}

const PointTrack* PointTrackResult::findTrack(int id) const {
    for (const auto& t : tracks) {
        if (t.id == id) return &t;
    }
    return nullptr;
}

Vec2 TrackKeyframes::positionAt(double timeSec, LoopMode loopOut) const {
    return Vec2{x.evaluate(timeSec, loopOut), y.evaluate(timeSec, loopOut)};
}

double TrackKeyframes::scaleAt(double timeSec, LoopMode loopOut) const {
    return scale.evaluate(timeSec, loopOut);
}

double TrackKeyframes::rotationRadAt(double timeSec, LoopMode loopOut) const {
    return rotationDeg.evaluate(timeSec, loopOut) * kPi / 180.0;
}

std::vector<Vec2> PointTracker::detectPoints(const ImageRGBAF& frame, const TrackRegion& region,
                                             int maxPoints, int minDistance) {
    std::vector<Vec2> points;
    if (frame.empty() || maxPoints <= 0) return points;

    TrackRegion area = region;
    if (area.empty()) {
        area = TrackRegion{0, 0, frame.width(), frame.height()};
    }

    // Ask the existing Shi-Tomasi detector for more candidates than we need, so
    // the region filter still leaves enough to choose from, then keep the
    // strongest inside the region.
    const int wanted = std::max(maxPoints, 1);
    auto features = CameraTracker3D::detectFeatures(frame, wanted * 6, std::max(1, minDistance));
    std::sort(features.begin(), features.end(), [](const Feature2D& a, const Feature2D& b) {
        return a.score > b.score;
    });
    for (const auto& f : features) {
        if (static_cast<int>(points.size()) >= wanted) break;
        if (!area.contains(f.pos.x, f.pos.y)) continue;
        points.push_back(f.pos);
    }
    return points;
}

PointTrackResult PointTracker::trackSequence(const std::vector<ImageRGBAF>& frames,
                                             const std::vector<Vec2>& points,
                                             const PointTrackerParams& params) {
    PointTrackResult result;
    if (frames.empty() || points.empty()) return result;

    const int w = frames.front().width();
    const int h = frames.front().height();
    for (const auto& f : frames) {
        // Mixed frame sizes are a caller error: report no tracks rather than
        // track the first frame and pretend the rest were followed.
        if (f.width() != w || f.height() != h) return result;
    }

    const int n = static_cast<int>(frames.size());
    int ref = params.referenceFrame;
    if (ref < 0) ref = 0;
    if (ref >= n) ref = n - 1;

    result.frameCount = n;
    result.width = w;
    result.height = h;
    result.referenceFrame = ref;

    RefineOptions opt;
    opt.patchRadius = std::max(2, params.patchRadius);
    opt.iterations = std::max(1, params.iterationsPerLevel);
    opt.estimateScale = params.estimateScale;
    opt.estimateRotation = params.estimateRotation;
    opt.minScale = std::max(0.05, params.minScale);
    opt.maxScale = std::max(opt.minScale, params.maxScale);
    opt.maxRotationRad = std::max(0.0, params.maxRotationDeg) * kPi / 180.0;
    const int R = opt.patchRadius;

    const GrayPyramid refPyr = buildPyramid(frames[ref], params.pyramidLevels, R + 4);
    if (refPyr.levelCount() == 0) return result;

    result.tracks.resize(points.size());
    std::vector<Similarity> lastGood(points.size());
    for (size_t i = 0; i < points.size(); ++i) {
        PointTrack& t = result.tracks[i];
        t.id = static_cast<int>(i);
        t.referencePos = points[i];
        t.samples.resize(static_cast<size_t>(n));
        for (int f = 0; f < n; ++f) {
            t.samples[static_cast<size_t>(f)].frameIndex = f;
            t.samples[static_cast<size_t>(f)].pos = points[i];
        }
        lastGood[i] = Similarity{points[i].x, points[i].y, 1.0, 0.0};
        if (patchInsideFrame(lastGood[i], R, w, h)) {
            PointTrackSample& refSample = t.samples[static_cast<size_t>(ref)];
            refSample.valid = true;
            refSample.correlation = 1.0;
        }
    }

    auto runDirection = [&](int from, int step) {
        for (int f = from + step; f >= 0 && f < n; f += step) {
            const int prevFrame = f - step;
            const GrayPyramid curPyr = buildPyramid(frames[static_cast<size_t>(f)], params.pyramidLevels, R + 4);
            FlowField2D flow;
            bool flowReady = false;

            // Dense flow is only computed on a frame where some point lost its
            // match, so an easy shot pays nothing for it.
            auto predictFromFlow = [&](const Similarity& base, Similarity& out) {
                if (!params.useDenseFlowRecovery) return false;
                if (!flowReady) {
                    flow = OpticalFlow::computeDenseFlow(frames[static_cast<size_t>(prevFrame)],
                                                         frames[static_cast<size_t>(f)], 0.05f, 12);
                    flowReady = true;
                }
                if (flow.data.empty()) return false;
                const int fx = static_cast<int>(std::lround(base.tx));
                const int fy = static_cast<int>(std::lround(base.ty));
                if (fx < 0 || fy < 0 || fx >= flow.width || fy >= flow.height) return false;
                const FlowVec& v = flow.at(fx, fy);
                out = base;
                out.tx += static_cast<double>(v.u);
                out.ty += static_cast<double>(v.v);
                return true;
            };

            for (size_t i = 0; i < result.tracks.size(); ++i) {
                PointTrack& t = result.tracks[i];
                PointTrackSample& sample = t.samples[static_cast<size_t>(f)];
                Similarity best = lastGood[i];
                double bestNcc = -1.0;

                auto attempt = [&](const Similarity& start) {
                    Similarity guess = start;
                    if (!refineSimilarity(refPyr, curPyr, t.referencePos, opt, guess)) return;
                    const double ncc = patchInsideFrame(guess, R, w, h)
                                           ? patchNcc(refPyr, curPyr, t.referencePos, R, guess)
                                           : -1.0;
                    if (ncc > bestNcc) {
                        bestNcc = ncc;
                        best = guess;
                    }
                };

                attempt(lastGood[i]);

                if (bestNcc < params.minCorrelation) {
                    // Scale or rotation may have run away while the position is
                    // still recoverable on its own, so try translation alone.
                    RefineOptions translationOnly = opt;
                    translationOnly.estimateScale = false;
                    translationOnly.estimateRotation = false;
                    Similarity guess = lastGood[i];
                    if (refineSimilarity(refPyr, curPyr, t.referencePos, translationOnly, guess)) {
                        const double ncc = patchInsideFrame(guess, R, w, h)
                                               ? patchNcc(refPyr, curPyr, t.referencePos, R, guess)
                                               : -1.0;
                        if (ncc > bestNcc) {
                            bestNcc = ncc;
                            best = guess;
                        }
                    }
                }

                if (bestNcc < params.minCorrelation) {
                    Similarity flowGuess;
                    if (predictFromFlow(lastGood[i], flowGuess)) attempt(flowGuess);
                }

                if (bestNcc < params.minCorrelation) {
                    // Last resort: sweep integer offsets around the carried
                    // estimate and refine from the best correlation found. This
                    // is what recovers a point after a fast move the local
                    // gradient could not follow.
                    const int gridStep = std::max(1, params.searchRadius / 6);
                    Similarity gridBest = best;
                    double gridNcc = bestNcc;
                    for (int dy = -params.searchRadius; dy <= params.searchRadius; dy += gridStep) {
                        for (int dx = -params.searchRadius; dx <= params.searchRadius; dx += gridStep) {
                            Similarity g = lastGood[i];
                            g.tx += static_cast<double>(dx);
                            g.ty += static_cast<double>(dy);
                            if (!patchInsideFrame(g, R, w, h)) continue;
                            const double ncc = patchNcc(refPyr, curPyr, t.referencePos, R, g);
                            if (ncc > gridNcc) {
                                gridNcc = ncc;
                                gridBest = g;
                            }
                        }
                    }
                    if (gridNcc > bestNcc) attempt(gridBest);
                }

                sample.pos = Vec2{best.tx, best.ty};
                sample.scale = best.scale;
                sample.rotationRad = best.rotation;
                sample.correlation = std::max(0.0, bestNcc);
                sample.valid = bestNcc >= params.minCorrelation;
                if (sample.valid) lastGood[i] = best;
            }
        }
    };

    runDirection(ref, 1);
    runDirection(ref, -1);

    for (auto& t : result.tracks) {
        double sum = 0.0;
        int count = 0;
        t.firstValidFrame = -1;
        t.lastValidFrame = -1;
        for (int f = 0; f < n; ++f) {
            const PointTrackSample& s = t.samples[static_cast<size_t>(f)];
            if (!s.valid) continue;
            if (t.firstValidFrame < 0) t.firstValidFrame = f;
            t.lastValidFrame = f;
            sum += s.correlation;
            ++count;
        }
        t.validCount = count;
        t.meanCorrelation = count > 0 ? sum / static_cast<double>(count) : 0.0;
    }
    return result;
}

std::vector<TrackKeyframes> PointTracker::toKeyframeTracks(const PointTrackResult& result,
                                                           const KeyframeTrackOptions& options) {
    std::vector<TrackKeyframes> out;
    const double fps = options.fps > 0.0 ? options.fps : 24.0;

    for (const auto& track : result.tracks) {
        std::vector<int> validFrames;
        for (const auto& s : track.samples) {
            if (s.valid) validFrames.push_back(s.frameIndex);
        }
        if (validFrames.empty()) continue;

        TrackKeyframes kf;
        kf.trackId = track.id;
        kf.keyFrames = chooseKeyFrames(track, validFrames, options);
        for (int frame : kf.keyFrames) {
            const PointTrackSample& s = track.samples[static_cast<size_t>(frame)];
            const double time = static_cast<double>(frame) / fps;
            PropertyKey kx;
            kx.timeSec = time;
            kx.value = s.pos.x;
            kx.interp = options.interp;
            PropertyKey ky = kx;
            ky.value = s.pos.y;
            PropertyKey ks = kx;
            ks.value = s.scale;
            PropertyKey kr = kx;
            kr.value = s.rotationRad * 180.0 / kPi;
            kf.x.addKey(kx);
            kf.y.addKey(ky);
            kf.scale.addKey(ks);
            kf.rotationDeg.addKey(kr);
        }
        out.push_back(std::move(kf));
    }
    return out;
}

TargetAttachment PointTracker::attachTarget(const PointTrackResult& result, int trackId,
                                            const TrackerTarget& target) {
    TargetAttachment attachment;
    attachment.trackId = trackId;
    attachment.target = target;
    const PointTrack* track = result.findTrack(trackId);
    if (track == nullptr || result.frameCount <= 0) return attachment;

    attachment.samples.resize(static_cast<size_t>(result.frameCount));

    // Neighbours for the plane solve, nearest to the anchor first. Four points
    // are enough for a homography, and the nearest four are the ones most likely
    // to sit on the same surface as the target.
    std::vector<int> neighbourIds;
    if (target.usePlaneHomography) {
        std::vector<std::pair<double, int>> ranked;
        for (const auto& t : result.tracks) {
            if (t.id == trackId) continue;
            const double dx = t.referencePos.x - target.anchor.x;
            const double dy = t.referencePos.y - target.anchor.y;
            ranked.push_back({dx * dx + dy * dy, t.id});
        }
        std::sort(ranked.begin(), ranked.end());
        for (const auto& r : ranked) {
            if (neighbourIds.size() >= 4) break;
            neighbourIds.push_back(r.second);
        }
    }

    const double halfW = target.width * 0.5;
    const double halfH = target.height * 0.5;
    const double offsetX = target.anchor.x - track->referencePos.x;
    const double offsetY = target.anchor.y - track->referencePos.y;

    for (int f = 0; f < result.frameCount; ++f) {
        const PointTrackSample& ts = track->samples[static_cast<size_t>(f)];
        TargetSample out;
        out.frameIndex = f;
        out.correlation = ts.correlation;
        out.valid = ts.valid;

        // Carry the anchor through the same similarity the track moved by, so a
        // target that is not centred on the tracked point still follows it.
        const double cosR = std::cos(ts.rotationRad);
        const double sinR = std::sin(ts.rotationRad);
        const double scale = target.followScale ? ts.scale : 1.0;
        const double rotation = target.followRotation ? ts.rotationRad : 0.0;
        out.center = Vec2{ts.pos.x + (cosR * offsetX - sinR * offsetY) * ts.scale,
                          ts.pos.y + (sinR * offsetX + cosR * offsetY) * ts.scale};
        out.scale = scale;
        out.rotationRad = rotation;

        const double c = std::cos(rotation) * scale;
        const double s = std::sin(rotation) * scale;
        auto corner = [&](double dx, double dy) {
            return Vec2{out.center.x + c * dx - s * dy, out.center.y + s * dx + c * dy};
        };
        out.quad.tl = corner(-halfW, -halfH);
        out.quad.tr = corner(halfW, -halfH);
        out.quad.br = corner(halfW, halfH);
        out.quad.bl = corner(-halfW, halfH);

        if (target.usePlaneHomography && neighbourIds.size() == 4) {
            std::array<Vec2, 4> src{};
            std::array<Vec2, 4> dst{};
            bool havePlane = true;
            for (size_t k = 0; k < 4; ++k) {
                const PointTrack* n = result.findTrack(neighbourIds[k]);
                if (n == nullptr) {
                    havePlane = false;
                    break;
                }
                const PointTrackSample& ns = n->samples[static_cast<size_t>(f)];
                if (!ns.valid) {
                    havePlane = false;
                    break;
                }
                src[k] = n->referencePos;
                dst[k] = ns.pos;
            }
            if (havePlane) {
                std::array<double, 9> H{};
                if (PlanarTracker::computeHomography4Pt(src, dst, H)) {
                    // Map the target's reference-frame corners through the plane,
                    // which picks up perspective the similarity cannot express.
                    out.quad.tl = PlanarTracker::applyHomography(H, Vec2{target.anchor.x - halfW, target.anchor.y - halfH});
                    out.quad.tr = PlanarTracker::applyHomography(H, Vec2{target.anchor.x + halfW, target.anchor.y - halfH});
                    out.quad.br = PlanarTracker::applyHomography(H, Vec2{target.anchor.x + halfW, target.anchor.y + halfH});
                    out.quad.bl = PlanarTracker::applyHomography(H, Vec2{target.anchor.x - halfW, target.anchor.y + halfH});
                    const Vec2 centre = PlanarTracker::applyHomography(H, target.anchor);
                    out.center = centre;
                }
            }
        }

        attachment.samples[static_cast<size_t>(f)] = out;
    }
    return attachment;
}

ImageRGBAF PointTracker::renderAttachedTarget(const ImageRGBAF& frame, const ImageRGBAF& insert,
                                              const TargetSample& sample) {
    if (frame.empty() || insert.empty() || !sample.valid) return frame;
    return PlanarTracker::renderCornerPin(frame, insert, sample.quad);
}

} // namespace vfx
