#pragma once
// Draft Core engine (EffectDraft Suite) - editing data model (Premiere-style NLE timeline).
//
//   Project
//     └─ Sequence (resolution, frame rate, audio format)
//          ├─ Video tracks (bottom -> top composited)
//          │     └─ Clips: media | generator graph | Draft Link | nested sequence,
//          │               speed/reverse, effects chain, motion, opacity, blend
//          └─ Audio tracks
//                └─ Clips: media audio, volume (dB, animated), pan
#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "qd/anim/Keyframes.h"
#include "qd/audio/AudioEffects.h"
#include "qd/audio/Channels.h"
#include "qd/audio/Remix.h"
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
    // What is taken off each side of the source, percent of it: left, top, right, bottom. After the effects, before the place.
    std::array<AnimatedProperty<float>, 4> crop{AnimatedProperty<float>{0.0f}, AnimatedProperty<float>{0.0f}, AnimatedProperty<float>{0.0f}, AnimatedProperty<float>{0.0f}};
    AnimatedProperty<float> antiFlicker{0.0f};  // 0..1: lines one pixel thin are softened up and down, so they do not blink as they move
    static constexpr std::array<const char*, 4> kCropNames{"cropLeft", "cropTop", "cropRight", "cropBottom"};
    bool cropped(Time at) const { return std::ranges::any_of(crop, [at](const auto& c) { return c.valueAt(at) > 0; }); }
    // The side a name means, or nullptr; the softening goes with them.
    AnimatedProperty<float>* cropSide(std::string_view name) {
        if (name == "antiFlicker") return &antiFlicker;
        const auto it = std::ranges::find(kCropNames, name);
        return it == kCropNames.end() ? nullptr : &crop[std::size_t(it - kCropNames.begin())];
    }
    BlendMode blend = BlendMode::Normal;
};

// Time remapping (Premiere's Time Remapping, After Effects' Time Remap): speed keyframes along a clip.
// Each key's speed holds until the next key, or ramps linearly to it when `ramp` is set. Speed 0 is a
// freeze frame, negative speed plays backwards. Source position = integral of speed: exact Rational on
// hold segments; ramps (a quadratic) are evaluated in double and rounded to 1/2^20 s.
struct SpeedKey {
    Time at;           // clip-local timeline time
    Rational speed{1};
    bool ramp = false; // goes over to the next key's speed
    float bend = 0;    // of a ramp: 0 straight .. 1 leaving the one speed and reaching the other gently; as long either way
};
struct TimeRemapCurve {
    std::vector<SpeedKey> keys; // sorted by `at`; keys[0].at == 0 (normalize() enforces it)

    bool empty() const { return keys.empty(); }
    void normalize();                 // sort, merge duplicates, make the first key start at 0
    void straighten(Time local);      // the bent ramp `local` lies inside of, as eight straight ones: for a cut there
    Rational speedAt(Time local) const;
    Time offsetAt(Time local) const;  // source advance from the clip start: integral of speed over [0, local]
    // Same in double seconds, for per-sample audio (no Rational per sample).
    double offsetSeconds(double local) const;
    double speedSeconds(double local) const;
    // Source range touched over [0, duration] (min/max of offsetAt): for media bounds checks.
    std::pair<Time, Time> extent(Time duration) const;
    // The part covering [l0, l1), re-based so l0 becomes 0 (trim / razor).
    TimeRemapCurve slice(Time l0, Time l1) const;
    // After Effects style: (timeline time, source offset) pairs, linear in between -> hold segments.
    static TimeRemapCurve fromSourceKeys(const std::vector<std::pair<Time, Time>>& timelineToSource);
    Json toJson() const;
    static TimeRemapCurve fromJson(const Json& j);
};

// How a clip shows source times that fall between source frames (slow motion, odd frame rates).
enum class FrameInterpolation { Sampling, Blending, OpticalFlow };

struct Transition {
    std::string type = "transition.dissolve"; // node type with 2 inputs + "progress"
    Time duration{1, 2};
    // How much of it is over before the cut: nothing starts at the cut, half is centred on it, all of it ends there. Both
    // clips play on under it, past the cut, from what their files hold there. Only where two clips touch.
    Time before{};
    // Its own settings, by the keys of its node; those not here are as the node comes.
    Json settings;
    // How far along it stands at its beginning and at its end, how gently it leaves the one and comes to the other
    // (0 straight .. 100), and whether it runs the other way.
    float from = 0, to = 1, easeOut = 0, easeIn = 0;
    bool reverse = false;
    double progressAt(double along) const;  // `along` 0..1 in time
    uint64_t signature() const;             // of everything but the time
    void lookToJson(Json& j) const;
    void lookFromJson(const Json& j);
};

// Markers (Premiere): on the sequence, or on a clip (then `time` is in source media time, so they stay on
// their frame through trims and slips). duration 0 = a point marker.
struct Marker {
    enum class Type { Comment, Chapter, Segmentation, WebLink };
    ObjectId id = generateId();
    Time time;
    Time duration;
    std::string name, comment;
    std::string color = "green";  // Premiere's: green red purple orange yellow white blue cyan
    Type type = Type::Comment;
    std::string url;              // web link markers
    Json toJson() const;
    static Result<Marker> fromJson(const Json& j);
};
const char* markerTypeName(Marker::Type t);  // "comment" | "chapter" | "segmentation" | "weblink"
bool validMarkerColor(const std::string& c);

class Clip {
public:
    // Adjustment: no source of its own. Its effects are applied to the composite of the video tracks below it,
    // inside its own time range (Premiere's adjustment layer).
    enum class Kind { Media, Generator, Linked, Nested, Adjustment };
    // A clip used as an adjustment layer (Premiere's Clip > Adjustment Layer): what it is when it is not. Its own picture
    // is not shown then, its effects work on what lies below, and it keeps its source for the way back.
    std::optional<Kind> adjustsAs;

    ObjectId id = generateId();
    std::string name;
    Kind kind = Kind::Media;

    // Placement on the timeline.
    Time start;      // timeline position
    Time duration;   // length on the timeline
    Time sourceIn;   // media time that plays at `start`
    Time keepIn, keepOut;  // Restrict Trims to Subclip: the part of the media its edges stay in; keepOut 0 = all of it

    // Music that was remixed: the clip then plays this new sound, made of pieces of its file, and sourceIn is a time in it.
    struct Remix {
        std::vector<audio::RemixPiece> pieces;
        double seconds = 0;             // how long the new sound is
        Time in, length, inside, until;  // the clip as it was: sourceIn, duration, keepIn, keepOut
        double wanted = 0;
        float segments = 0.5f, variations = 0.5f;
        double sourceAt(double t) const;  // the time in the file of a time in the new sound
    };
    std::optional<Remix> remix;

    // Media clips.
    std::string mediaPath;
    bool useVideo = true;
    bool useAudio = true;

    // Generator clips (titles, shapes, solids, procedural backgrounds).
    std::shared_ptr<NodeGraph> generator;
    // Optional Essential Graphics template metadata & slot state (preserves editable slots across save/load).
    std::string templateId;
    Json templateState;

    // Linked clips ("Draft Link", like Dynamic Link): a live reference to a sequence/composition
    // inside another document (.qdmotion inside .qdmovie and vice versa). Edits in the other app
    // show up here on the next render - nothing is pre-rendered or copied.
    std::string linkedPath;      // document path
    ObjectId linkedSequence = 0; // sequence/composition id inside that document (0 = first)

    // Nested clips (Premiere's "Nest"): another sequence of the same project, rendered as one clip.
    ObjectId nestedSequence = 0;

    // Speed / direction (Premiere's Speed/Duration) for media, linked and nested clips.
    // The source advances `speed` seconds per timeline second; the clip uses
    // [sourceIn, sourceIn + duration * speed) of its source. Reverse plays that range backwards.
    Rational speed{1};
    bool reverse = false;
    bool maintainPitch = true; // speed != 1: time-stretch audio (WSOLA) instead of varispeed
    // Keyframed speed. When set it replaces speed/reverse; audio follows the curve as varispeed
    // (pitch moves with speed, silence while frozen).
    TimeRemapCurve timeRemap;
    FrameInterpolation frameInterpolation = FrameInterpolation::Sampling;
    // Frame Hold Options (Premiere): the picture stays on one frame for the whole clip. frameHold = the source
    // time held (media, linked and nested clips; for a generator its clip-local time); frameHoldLocal = the
    // clip-local time of that frame. holdFilters also stops effects and motion at frameHoldLocal. Audio plays on.
    std::optional<Time> frameHold;
    Time frameHoldLocal;
    bool holdFilters = false;

    // Video
    ClipMotion motion;
    std::vector<NodePtr> effects; // chain of single-input nodes, applied in clip-local time
    std::optional<Transition> transitionIn;   // at its start, with the clip that touches it there or from nothing
    std::optional<Transition> transitionOut;  // at its end, to nothing; the next clip's own has the cut when they touch
    // How long the clip takes to come up from nothing and to go back to it: its picture's opacity, its sound's level.
    Time fadeIn, fadeOut;
    // How much of the clip there is at a clip-local time, 0..1. Two fades longer than the clip share it.
    float fadeAt(Time local) const;
    bool enabled = true;
    // Clips with the same non-zero group are linked (Premiere's video + audio of one file): with linked
    // selection on, they move, trim, split and delete together.
    ObjectId linkGroup = 0;
    int label = 0;       // the clip's own colour, 1..16; 0 = none of its own
    ObjectId group = 0;  // clips picked up together (Clip > Group); 0 = none
    std::vector<Marker> markers;  // clip markers, in source time

    // Audio
    AnimatedProperty<float> volumeDb{0.0f};
    float pan = 0.0f;
    // Audio Channels: which channel of the file is heard on which side, before anything else is done to the sound.
    enum class Channels { AsRecorded, LeftOnBoth, RightOnBoth, Swapped, Mono };
    Channels channels = Channels::AsRecorded;
    int soundKind = -1;  // what it was said to be (Essential Sound): 0 dialogue, 1 music, 2 an effect, 3 a place; -1 nothing
    std::vector<AudioEffectPtr> audioEffects; // clip audio effects, applied before volume/pan

    Time end() const { return start + duration; }
    bool contains(Time t) const { return t >= start && t < end(); }
    Time localTime(Time t) const { return t - start; }
    // The clip-local time effects, motion and a generator are evaluated at (Frame Hold with Hold filters: fixed).
    Time effectTime(Time t) const { return frameHold && holdFilters ? frameHoldLocal : localTime(t); }
    bool hasTimeRemap() const { return reverse || speed != Rational(1) || !timeRemap.empty(); }
    Time sourceSpan() const { return timeRemap.empty() ? duration * speed : timeRemap.offsetAt(duration); }
    // Source time at timeline time t (continuous mapping; reverse maps start -> end of the range).
    Time sourceTime(Time t) const {
        if (!timeRemap.empty()) return sourceIn + timeRemap.offsetAt(t - start);
        return reverse ? sourceIn + (duration - (t - start)) * speed : sourceIn + (t - start) * speed;
    }
    // Source time of the picture shown for the timeline frame [t, t + frameDuration).
    // Reverse shows the first moment of the source interval that frame covers.
    Time sourceFrameTime(Time t, Time frameDuration) const {
        if (frameHold) return *frameHold;
        if (!timeRemap.empty() || !reverse) return sourceTime(t);
        const Time s = sourceIn + (duration - (t - start) - frameDuration) * speed;
        return s < sourceIn && t < end() ? sourceIn : s;
    }
    // sourceIn of the part of this clip that covers timeline-local [l0, l1) (trim / razor).
    Time sourceInFor(Time l0, Time l1) const {
        if (!timeRemap.empty()) return sourceIn + timeRemap.offsetAt(l0);
        return reverse ? sourceIn + (duration - l1) * speed : sourceIn + l0 * speed;
    }

    // Keyframes are counted from the clip's start. When the start moves over the material (a trim, a cut), they are
    // moved the other way, so each stays on the frame it was put on; those left outside come back with the material.
    void shiftKeyframes(Time by);
    // Responsive Design: the seconds at its start and at its end that keep their time when the clip gets longer or shorter;
    // only what lies between them is stretched.
    double intro = 0, outro = 0;
    void respond(Time from, Time to);
    void moveKeyframes(const std::function<Time(Time)>& to);
    void scaleKeyframes(double by, double later = 0);  // each as far into the clip, times `by`, and `later` seconds after that

    std::shared_ptr<Clip> clone() const; // deep copy with a new id (effects/generator via JSON)
    Json toJson() const;
    static Result<std::shared_ptr<Clip>> fromJson(const Json& j);
};

using ClipPtr = std::shared_ptr<Clip>;

// A copy of a track's sound that also goes to a submix (Audio Track Mixer).
struct Send {
    ObjectId to = 0;
    float volumeDb = 0.0f, pan = 0.0f;
    bool muted = false;
    bool preFader = false;  // before the track's volume and pan, or after them
};

// What a strip of the mixer does with the keyframes of its volume and pan. Off plays the still value; Read plays the
// keyframes. The other three also write them while the sequence plays, and play them as Read does.
enum class Automation { Off, Read, Latch, Touch, Write };

class Track {
public:
    ObjectId id = generateId();
    std::string name;
    TrackType type = TrackType::Video;
    bool muted = false;   // audio mute / video "eye" off
    bool locked = false;
    std::vector<ClipPtr> clips; // kept sorted by start
    std::vector<AudioEffectPtr> audioEffects; // track effects (Audio Track Mixer inserts)
    AnimatedProperty<float> volumeDb = 0.0f, pan = 0.0f;  // over the sequence's time
    Automation automation = Automation::Read;
    std::optional<float> heldVolumeDb, heldPan;  // while a hand is on it as it plays; not part of the project
    float volumeAt(Time t) const { return levelAt(volumeDb, heldVolumeDb, t); }
    float panAt(Time t) const { return levelAt(pan, heldPan, t); }
    // Audio tracks: what the track holds, set when it is made. In a 5.1 mix it also stands between front and rear, sends a
    // share of its middle to the centre speaker, and feeds the low-frequency channel; in a multichannel mix `routes` says
    // which channels each of its own goes to (audio::Place).
    audio::TrackSound sound = audio::TrackSound::Standard;
    std::vector<std::uint32_t> routes;
    static constexpr float kNoLfe = -96.0f;
    AnimatedProperty<float> panDepth = 0.0f, panCenter = 0.0f, panLfe = kNoLfe;  // -1 front .. 1 rear; 0..1; dB
    std::optional<float> heldDepth, heldCenter, heldLfe;
    float depthAt(Time t) const { return levelAt(panDepth, heldDepth, t); }
    float centerAt(Time t) const { return levelAt(panCenter, heldCenter, t); }
    float lfeAt(Time t) const { return levelAt(panLfe, heldLfe, t); }
    // A level by its name; null for a name that is none.
    struct Level {
        AnimatedProperty<float>* line = nullptr;
        std::optional<float>* held = nullptr;
        float least = -1, most = 1, fine = 0.01f;  // what it can be, and how far a thinned line of it may be off
        explicit operator bool() const { return line != nullptr; }
        float in(double v) const { return static_cast<float>(std::clamp(v, double(least), double(most))); }
    };
    static constexpr std::array<const char*, 5> kLevels{"volume", "pan", "depth", "center", "lfe"};
    Level level(std::string_view name);
    ObjectId output = 0;      // the submix it plays into; 0: the mix
    std::vector<Send> sends;
    bool solo = false;
    int label = 0;  // the track's colour, 1..16; 0 = none
    // Sync lock (Premiere): ripple edits, inserts and extracts elsewhere shift this track too, so it stays
    // in sync. Locked tracks are never changed.
    bool syncLocked = true;

    void sortClips();
    ClipPtr clipAt(Time t) const;
    ClipPtr clipBefore(const Clip& c) const; // previous clip on this track
    ClipPtr touching(const Clip& c, bool after) const;  // the clip that ends where this one starts, or starts where it ends
    // Where the transition at a clip's start stands: [from, to).
    struct Span { Time from, to; };
    Span transitionSpan(const Clip& c) const;
    // The transition at `t`: what goes, what comes (either may be nothing), and how far it is.
    struct Joint {
        ClipPtr from, to;
        const Transition* how = nullptr;
        double progress = 0;
    };
    std::optional<Joint> transitionAt(Time t) const;
    ClipPtr findClip(ObjectId id) const;
    bool overlaps(Time start, Time end, ObjectId ignore = 0) const;
    Time end() const;

    Json toJson() const;
    static Result<std::shared_ptr<Track>> fromJson(const Json& j);
    // What the Audio Track Mixer sets: the part of the track that is not its clips.
    void mixerToJson(Json& j) const;
    void mixerFromJson(const Json& j);

private:
    float levelAt(const AnimatedProperty<float>& level, const std::optional<float>& held, Time t) const {
        return held ? *held : automation == Automation::Off ? level.staticValue() : level.valueAt(t);
    }
};

using TrackPtr = std::shared_ptr<Track>;

class Sequence {
public:
    Sequence();
    ObjectId id = generateId();
    std::string name = "Sequence 01";
    int width = 1920, height = 1080;
    FrameRate frameRate{Rational(30, 1)};
    AudioFormat audioFormat;
    // What it is mixed to, chosen when it is made: one channel is mono, two are stereo and six are 5.1, unless they were
    // asked for as channels without places.
    bool multichannel = false;
    audio::MixFormat mixFormat() const {
        using enum audio::MixFormat;
        const int n = audioFormat.channels;
        return multichannel ? Multichannel : n == 1 ? Mono : n == 2 ? Stereo : n == 6 ? Surround : Multichannel;
    }
    Color background{0, 0, 0, 1};
    std::vector<TrackPtr> videoTracks; // index 0 = bottom (V1)
    std::vector<TrackPtr> audioTracks; // A1, A2...

    std::vector<Marker> markers;  // sequence markers, sorted by time

    // The grade of the sequence: effects over the finished frame, above every track. Kept as an adjustment clip as long
    // as time on a track of its own that no list of tracks shows, so what works on a clip's effects works on these.
    TrackPtr grade;
    const Clip& gradeClip() const { return *grade->clips.front(); }

    // The effects of whole files (Project::sources, the same for every sequence of a project): a clip for each file that has
    // some, from its first moment on, so that a time in it is a time in the file. findClip knows them too.
    TrackPtr sources;
    const Clip* sourceOf(const Clip& shown) const;  // the one of the file `shown` is of; null when it has no effects

    // The Audio Track Mixer beyond the audio tracks: submixes, which tracks and other submixes play into, and the mix
    // that everything ends in. They hold no clips.
    static constexpr std::size_t kMaxSends = 5;
    std::vector<TrackPtr> submixes;
    TrackPtr mix;
    TrackPtr findStrip(ObjectId id) const;  // a track, a submix or the mix
    TrackPtr findSubmix(ObjectId id) const;
    // Whether sound put into `from` comes out of `to`, by outputs and sends.
    bool reaches(ObjectId from, ObjectId to) const;
    // Every submix after the ones that play into it.
    std::vector<TrackPtr> submixOrder() const;

    // The pictures of [from, to) on their own: the video tracks with copies of the clips there and of their neighbours, so
    // a frame can be drawn while the timeline is being edited. Same ids and revision. Null when a clip there shows
    // another sequence, which a copy of this one does not hold.
    std::shared_ptr<const Sequence> picturesOf(Time from, Time to) const;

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
