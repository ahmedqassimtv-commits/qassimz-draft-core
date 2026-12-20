#pragma once

#include "vfx/camera_tracker_3d.hpp"
#include "vfx/image.hpp"
#include "vfx/keyframe_engine.hpp"
#include "vfx/planar_tracker.hpp"

#include <vector>

namespace vfx {

// A rectangular region of a frame, in pixels. Limits where points are picked
// and gives callers a way to say "track something in this part of the shot".
struct TrackRegion {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool empty() const { return width <= 0 || height <= 0; }
    bool contains(double px, double py) const {
        return px >= static_cast<double>(x) && py >= static_cast<double>(y) &&
               px < static_cast<double>(x + width) && py < static_cast<double>(y + height);
    }
};

struct PointTrackerParams {
    // Frame the picked points belong to. Frames before it are reported invalid.
    int referenceFrame = 0;
    // Half-size of the correlation template, in pixels.
    int patchRadius = 6;
    // How far a point may move in one frame before the tracker gives up on the
    // local match and falls back to a wider search.
    int searchRadius = 18;
    // Coarse-to-fine levels. Scale and rotation are estimated at half and
    // quarter resolution first, which is what keeps a fast zoom from locking
    // the match onto the wrong structure.
    int pyramidLevels = 3;
    int iterationsPerLevel = 20;
    // Normalised cross-correlation below this means the patch no longer matches
    // the reference (occlusion, leaving frame, feature destroyed): the sample is
    // marked invalid instead of reporting a confident wrong position.
    double minCorrelation = 0.80;
    bool estimateScale = true;
    bool estimateRotation = true;
    double minScale = 0.30;
    double maxScale = 3.50;
    double maxRotationDeg = 90.0;
    // When a point loses its match, ask the dense Horn-Schunck flow field where
    // it went and retry from there. Costs one flow field per frame that needs it.
    bool useDenseFlowRecovery = true;
};

struct PointTrackSample {
    int frameIndex = 0;
    // Tracked patch centre, in frame pixels.
    Vec2 pos;
    // Similarity of the patch relative to the reference frame: 1.0 and 0.0 mean
    // "unchanged", so a target can be attached with the right size and angle.
    double scale = 1.0;
    double rotationRad = 0.0;
    double correlation = 0.0;
    bool valid = false;
};

struct PointTrack {
    int id = -1;
    // Where the point was picked, on the reference frame.
    Vec2 referencePos;
    // One sample per frame of the sequence, indexed by frame.
    std::vector<PointTrackSample> samples;
    int validCount = 0;
    double meanCorrelation = 0.0;
    // First and last frame that produced a valid sample (-1 when none did).
    int firstValidFrame = -1;
    int lastValidFrame = -1;
};

struct PointTrackResult {
    int frameCount = 0;
    int width = 0;
    int height = 0;
    int referenceFrame = 0;
    std::vector<PointTrack> tracks;

    int validTrackCount() const;
    const PointTrack* findTrack(int id) const;
};

struct KeyframeTrackOptions {
    double fps = 24.0;
    // A key is dropped when linear interpolation between its neighbours stays
    // inside these bounds. All zero keeps every frame as a key, which is what a
    // point track normally exports; a tolerance is for a handoff to animation
    // where a smaller key list matters more than an exact path.
    double positionTolerancePx = 0.0;
    double scaleTolerance = 0.0;
    double rotationToleranceDeg = 0.0;
    InterpType interp = InterpType::Linear;
};

// One tracked point as animation channels, the shape the rest of the library
// consumes (AnimatedProperty is scalar, so x, y, scale and rotation are separate
// channels sharing one time base).
struct TrackKeyframes {
    int trackId = -1;
    AnimatedProperty x;
    AnimatedProperty y;
    AnimatedProperty scale;
    AnimatedProperty rotationDeg;
    std::vector<int> keyFrames;

    Vec2 positionAt(double timeSec, LoopMode loopOut = LoopMode::None) const;
    double scaleAt(double timeSec, LoopMode loopOut = LoopMode::None) const;
    double rotationRadAt(double timeSec, LoopMode loopOut = LoopMode::None) const;
};

// A target pinned to a track: an image region of the reference frame that should
// follow the tracked motion.
struct TrackerTarget {
    // Target centre on the reference frame, in pixels. It does not have to be
    // the tracked point itself: the offset is carried through the motion.
    Vec2 anchor;
    double width = 100.0;
    double height = 100.0;
    bool followScale = true;
    bool followRotation = true;
    // Take the four nearest tracked points around the anchor and map the target
    // through the plane they span, so a target on a surface picks up its
    // perspective as well as its position, scale and rotation. Falls back to the
    // similarity of the attached track when fewer than four points are valid or
    // the four are degenerate.
    bool usePlaneHomography = false;
};

struct TargetSample {
    int frameIndex = 0;
    Vec2 center;
    double scale = 1.0;
    double rotationRad = 0.0;
    // Target corners in frame pixels, ready for PlanarTracker::renderCornerPin.
    Quad2D quad;
    double correlation = 0.0;
    bool valid = false;
};

struct TargetAttachment {
    int trackId = -1;
    TrackerTarget target;
    std::vector<TargetSample> samples;
};

class PointTracker {
public:
    // Shi-Tomasi corners inside the region, strongest first. Uses the detector
    // the 3D tracker already ships rather than a second corner detector.
    static std::vector<Vec2> detectPoints(
        const ImageRGBAF& frame,
        const TrackRegion& region,
        int maxPoints,
        int minDistance = 12);

    // Tracks every picked point across the sequence. Each point is matched
    // against its own reference patch every frame (not chained frame to frame),
    // so an error cannot accumulate along the shot.
    static PointTrackResult trackSequence(
        const std::vector<ImageRGBAF>& frames,
        const std::vector<Vec2>& points,
        const PointTrackerParams& params = PointTrackerParams{});

    // Converts tracked samples into keyframed animation channels.
    static std::vector<TrackKeyframes> toKeyframeTracks(
        const PointTrackResult& result,
        const KeyframeTrackOptions& options = KeyframeTrackOptions{});

    // Pins a target to one track so it follows position, scale and rotation.
    static TargetAttachment attachTarget(
        const PointTrackResult& result,
        int trackId,
        const TrackerTarget& target);

    // Composites the insert image onto the frame through the target's quad.
    static ImageRGBAF renderAttachedTarget(
        const ImageRGBAF& frame,
        const ImageRGBAF& insert,
        const TargetSample& sample);
};

} // namespace vfx
