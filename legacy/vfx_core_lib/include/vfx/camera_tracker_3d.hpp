#pragma once

#include "vfx/image.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace vfx {

struct Vec2 {
    double x = 0.0;
    double y = 0.0;
};

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct Mat3 {
    double m[3][3] = {
        {1, 0, 0},
        {0, 1, 0},
        {0, 0, 1}};
};

enum class ShotType {
    FixedAngleOfView,
    VariableZoom,
    SpecifyAngleOfView
};

enum class SolveMethod {
    AutoDetect,
    Typical,
    MostlyFlatScene,
    TripodPan
};

// How the solve learned the focal length it used.
enum class CalibrationSource {
    None,                 // No usable calibration; the solve refused to run.
    ExplicitFocalLength,  // Tracker3DParams::focalLengthPx
    SpecifiedFov,         // Tracker3DParams::specifiedHorizontalFovDeg
    AssumedDefaultFov     // assumeDefaultFov: a 50 deg default, not a measurement
};

struct Tracker3DParams {
    ShotType shotType = ShotType::FixedAngleOfView;
    SolveMethod solveMethod = SolveMethod::AutoDetect;
    // Horizontal field of view of the lens, in degrees. Used when focalLengthPx
    // is 0. Leave at 0 (the default) if the lens is unknown: the solve then
    // refuses rather than inventing a focal length and a metric scale.
    double specifiedHorizontalFovDeg = 0.0;
    // Focal length in pixels for the frame width passed in. Overrides
    // specifiedHorizontalFovDeg when greater than 0.
    double focalLengthPx = 0.0;
    // Accept a 50 deg horizontal field of view when no calibration is given.
    // Off by default: a guessed focal length puts every distance in a scale
    // nothing in the footage supports.
    bool assumeDefaultFov = false;
    int maxFeatures = 200;
    int minFeatureDistance = 12;
    int lkWindowRadius = 5;
    int lkIterations = 12;
    int ransacTrials = 200;
    double ransacThresholdPx = 2.5;
};

struct Feature2D {
    int id = -1;
    Vec2 pos;
    double score = 0.0;
    bool valid = true;
};

struct CameraPose {
    Mat3 rotation;       // World-to-camera rotation
    // Camera centre in world space. A monocular solve has no metric scale:
    // positions are in units where the first inter-frame baseline is 1.0.
    Vec3 position;
    double focalLengthPx = 800.0;
    double cx = 0.0;
    double cy = 0.0;
    bool valid = false;
};

struct TrackPoint3D {
    int id = -1;
    // Same arbitrary-scale world units as CameraPose::position. Left empty for
    // a rotation-only shot, where scene depth cannot be recovered.
    Vec3 worldPos;
    double reprojectionErrorPx = 0.0;
    std::vector<std::pair<int, Vec2>> observations; // (frameIndex, 2D pixel)
};

struct Plane3D {
    Vec3 origin;
    Vec3 normal{0.0, 1.0, 0.0};
    bool valid = false;
};

struct RansacResult {
    std::vector<bool> inliers;
    int inlierCount = 0;
    int outlierCount = 0;
    int trialsRun = 0;
};

struct TrackerSolveResult {
    bool success = false;
    std::string errorMessage;
    SolveMethod methodUsed = SolveMethod::Typical;
    // Which focal length the solve used, and what it had to assume. A rotation
    // only shot reports success with empty trackPoints, because the 3D points
    // genuinely cannot be recovered from a pure rotation.
    CalibrationSource calibration = CalibrationSource::None;
    double focalLengthPx = 0.0;
    std::vector<std::string> assumptions;
    double averageErrorPixels = 0.0;
    std::vector<CameraPose> cameraPoses;
    std::vector<TrackPoint3D> trackPoints;
};

class CameraTracker3D {
public:
    using ProgressCallback = std::function<void(int step, double progress01, const std::string& status)>;

    // Shi-Tomasi minimum-eigenvalue corner detector
    static std::vector<Feature2D> detectFeatures(
        const ImageRGBAF& frame, int maxFeatures = 200, int minDistance = 12);

    // Iterative Lucas-Kanade optical flow tracker
    static std::vector<Feature2D> trackFeaturesLK(
        const ImageRGBAF& prevFrame,
        const ImageRGBAF& currFrame,
        const std::vector<Feature2D>& prevFeatures,
        int windowRadius = 5,
        int iterations = 12);

    // RANSAC outlier rejection on 2D point correspondences
    static RansacResult ransacFilterMatches(
        const std::vector<Vec2>& ptsA,
        const std::vector<Vec2>& ptsB,
        int maxTrials = 200,
        double thresholdPx = 2.5);

    // Full 2-step sequence pipeline: Step 1 (2D LK tracking) + Step 2 (3D camera & point solve)
    static TrackerSolveResult solveSequence(
        const std::vector<ImageRGBAF>& frames,
        const Tracker3DParams& params,
        ProgressCallback onProgress = nullptr,
        std::atomic<bool>* cancelFlag = nullptr);

    // Fits a 3D ground plane (centroid + normal) from >= 3 selected 3D points
    static Plane3D fitGroundPlane(const std::vector<Vec3>& points);

    // Projects a 3D world point through a CameraPose to 2D pixel coordinates
    static Vec2 projectPoint(const CameraPose& pose, const Vec3& worldPt);
};

// Asynchronous background job manager (client/worker lifecycle)
enum class TrackingJobState {
    Pending,
    Running,
    Completed,
    Cancelled,
    Failed
};

struct TrackingJobStatus {
    TrackingJobState state = TrackingJobState::Pending;
    double progress01 = 0.0;
    std::string message;
};

class AsyncTrackerJobManager {
public:
    using JobId = uint64_t;

    AsyncTrackerJobManager() = default;
    ~AsyncTrackerJobManager();

    JobId createJob(std::vector<ImageRGBAF> frames, Tracker3DParams params);
    TrackingJobStatus getJobStatus(JobId id) const;
    bool cancelJob(JobId id);
    bool getJobResult(JobId id, TrackerSolveResult& outResult) const;

private:
    struct JobRecord {
        std::atomic<bool> cancelRequested{false};
        mutable std::mutex mtx;
        TrackingJobStatus status;
        TrackerSolveResult result;
        std::thread worker;
    };

    mutable std::mutex jobsMutex_;
    JobId nextId_ = 1;
    std::unordered_map<JobId, std::shared_ptr<JobRecord>> jobs_;
};

} // namespace vfx
