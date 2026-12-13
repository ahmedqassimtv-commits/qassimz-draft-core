#pragma once
// Draft Core engine (Qassimz Draft) - editing data model (Premiere-style NLE timeline).
//
//   Project
//     └─ Sequence (resolution, frame rate, audio format)
//          ├─ Video tracks (bottom -> top composited)
//          │     └─ Clips: media | generator graph,  effects chain, motion, opacity, blend
//          └─ Audio tracks
//                └─ Clips: media audio, volume (dB, animated), pan
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "qd/anim/Keyframes.h"
#include "qd/audio/AudioEffects.h"
#include "qd/core/Id.h"
#include "qd/graph/NodeGraph.h"
#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"

namespace qd {

enum class TrackType { Video, Audio };

struct ClipMotion {
    AnimatedProperty<Vec2> position{Vec2{0, 0}}; // offset from frame center, pixels
    AnimatedProperty<Vec2> scale{Vec2{1, 1}};    // multiplied with fit-to-frame scale
    AnimatedProperty<float> rotation{0.0f};      // degrees
    AnimatedProperty<Vec2> anchor{Vec2{0, 0}};   // offset from source center, pixels
    AnimatedProperty<float> opacity{1.0f};
    BlendMode blend = BlendMode::Normal;
};

struct Transition {
    std::string type = "transition.dissolve"; // node type with 2 inputs + "progress"
    Time duration{1, 2};
};

class Clip {
public:
    enum class Kind { Media, Generator, Linked };

    ObjectId id = generateId();
    std::string name;
    Kind kind = Kind::Media;

    // Placement on the timeline.
    Time start;      // timeline position
    Time duration;   // length on the timeline
    Time sourceIn;   // media time that plays at `start`

    // Media clips.
    std::string mediaPath;
    bool useVideo = true;
    bool useAudio = true;

    // Generator clips (titles, shapes, solids, procedural backgrounds).
    std::shared_ptr<NodeGraph> generator;

    // Linked clips ("Draft Link", like Dynamic Link): a live reference to a sequence/composition
    // inside another document (.qdmotion inside .qdmovie and vice versa). Edits in the other app
    // show up here on the next render - nothing is pre-rendered or copied.
    std::string linkedPath;      // document path
    ObjectId linkedSequence = 0; // sequence/composition id inside that document (0 = first)

    // Video
    ClipMotion motion;
    std::vector<NodePtr> effects; // chain of single-input nodes, applied in clip-local time
    std::optional<Transition> transitionIn;
    bool enabled = true;

    // Audio
    AnimatedProperty<float> volumeDb{0.0f};
    float pan = 0.0f;
    std::vector<AudioEffectPtr> audioEffects; // clip audio effects, applied before volume/pan

    Time end() const { return start + duration; }
    bool contains(Time t) const { return t >= start && t < end(); }
    Time localTime(Time t) const { return t - start; }
    Time sourceTime(Time t) const { return sourceIn + (t - start); }

    std::shared_ptr<Clip> clone() const; // deep copy with a new id (effects/generator via JSON)
    Json toJson() const;
    static Result<std::shared_ptr<Clip>> fromJson(const Json& j);
};

using ClipPtr = std::shared_ptr<Clip>;

class Track {
public:
    ObjectId id = generateId();
    std::string name;
    TrackType type = TrackType::Video;
    bool muted = false;   // audio mute / video "eye" off
    bool locked = false;
    std::vector<ClipPtr> clips; // kept sorted by start
    std::vector<AudioEffectPtr> audioEffects; // track effects (Audio Track Mixer inserts)
    float volumeDb = 0.0f;
    float pan = 0.0f;
    bool solo = false;

    void sortClips();
    ClipPtr clipAt(Time t) const;
    ClipPtr clipBefore(const Clip& c) const; // previous clip on this track
    ClipPtr findClip(ObjectId id) const;
    bool overlaps(Time start, Time end, ObjectId ignore = 0) const;
    Time end() const;

    Json toJson() const;
    static Result<std::shared_ptr<Track>> fromJson(const Json& j);
};

using TrackPtr = std::shared_ptr<Track>;

class Sequence {
public:
    ObjectId id = generateId();
    std::string name = "Sequence 01";
    int width = 1920, height = 1080;
    FrameRate frameRate{Rational(30, 1)};
    AudioFormat audioFormat;
    Color background{0, 0, 0, 1};
    std::vector<TrackPtr> videoTracks; // index 0 = bottom (V1)
    std::vector<TrackPtr> audioTracks; // A1, A2...

    // Incremented on every change; render caches key on it.
    uint64_t revision = 1;
    void touch() { ++revision; }

    Time duration() const;
    TrackPtr findTrack(ObjectId id) const;
    // Returns {track, clip} for a clip id.
    std::pair<TrackPtr, ClipPtr> findClip(ObjectId id) const;

    Json toJson() const;
    static Result<std::shared_ptr<Sequence>> fromJson(const Json& j);
};

using SequencePtr = std::shared_ptr<Sequence>;

} // namespace qd
