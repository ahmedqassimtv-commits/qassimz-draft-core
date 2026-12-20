#pragma once
// Draft Core engine (EffectDraft Space) - timeline panel rendering + hit testing.
// The engine owns timeline drawing (like the program monitor) so every app built on
// the engine shows identical, GPU-friendly timelines. The UI only forwards input
// events and calls hitTest() to know what is under the mouse.
#include "qd/render/Renderer.h"

namespace qd {

struct TimelineViewState {
    int width = 1600, height = 420;
    Time viewStart{};                 // left edge time
    double pixelsPerSecond = 80.0;    // zoom
    Time playhead{};
    int headerWidth = 96;             // track header column
    int rulerHeight = 30;
    int videoTrackHeight = 64;
    int audioTrackHeight = 44;
    ObjectId selectedClip = 0;
    bool showThumbnails = true;
    bool showWaveforms = true;
};

struct TimelineHit {
    enum class Part { None, Ruler, TrackHeader, ClipBody, ClipLeftEdge, ClipRightEdge, Empty } part = Part::None;
    ObjectId trackId = 0;
    ObjectId clipId = 0;
    Time time{};
};

class TimelineView {
public:
    explicit TimelineView(Renderer& renderer) : m_renderer(renderer) {}

    Result<Image> render(const Sequence& seq, const TimelineViewState& st);
    TimelineHit hitTest(const Sequence& seq, const TimelineViewState& st, int x, int y) const;

    double timeToX(const TimelineViewState& st, Time t) const;
    Time xToTime(const TimelineViewState& st, double x) const;

private:
    struct Row { TrackPtr track; int y; int h; };
    std::vector<Row> layoutRows(const Sequence& seq, const TimelineViewState& st) const;

    Renderer& m_renderer;
};

} // namespace qd
