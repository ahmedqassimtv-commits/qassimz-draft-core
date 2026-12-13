#include "qd/render/TimelineView.h"

#include <algorithm>
#include <cmath>

#include "qd/image/BitmapFont.h"

namespace qd {

namespace {
// Colors are specified in sRGB (as designers pick them) and converted to linear.
Color srgb(int r, int g, int b, float a = 1.0f) {
    return {srgbToLinear(r / 255.f), srgbToLinear(g / 255.f), srgbToLinear(b / 255.f), a};
}
struct Theme {
    Color bg = srgb(24, 24, 28);
    Color header = srgb(32, 32, 38);
    Color ruler = srgb(36, 36, 42);
    Color rowA = srgb(28, 28, 33);
    Color rowB = srgb(30, 30, 36);
    Color line = srgb(52, 52, 60);
    Color tick = srgb(120, 120, 132);
    Color text = srgb(220, 220, 228);
    Color textDim = srgb(140, 140, 152);
    Color clipVideo = srgb(92, 84, 220);
    Color clipGenerator = srgb(22, 160, 133);
    Color clipAudio = srgb(46, 160, 90);
    Color selection = srgb(255, 196, 0);
    Color playhead = srgb(255, 72, 72);
    Color wave = srgb(200, 255, 210, 0.85f);
};
const Theme kTheme;

void fillRect(Image& img, int x, int y, int w, int h, Color c) {
    ops::drawRect(img, Vec2(float(x), float(y)), Vec2(float(w), float(h)), c);
}
void strokeRect(Image& img, int x, int y, int w, int h, Color c, int t = 1) {
    fillRect(img, x, y, w, t, c);
    fillRect(img, x, y + h - t, w, t, c);
    fillRect(img, x, y, t, h, c);
    fillRect(img, x + w - t, y, t, h, c);
}
Color scaleRgb(Color c, float k) { return {c.r * k, c.g * k, c.b * k, c.a}; }

std::string fitText(const std::string& s, int maxPx, int scale) {
    int maxChars = maxPx / (6 * scale);
    if (maxChars <= 0) return {};
    if (static_cast<int>(s.size()) <= maxChars) return s;
    return maxChars > 2 ? s.substr(0, static_cast<size_t>(maxChars - 2)) + ".." : s.substr(0, static_cast<size_t>(maxChars));
}
} // namespace

double TimelineView::timeToX(const TimelineViewState& st, Time t) const {
    return st.headerWidth + (t - st.viewStart).toDouble() * st.pixelsPerSecond;
}

Time TimelineView::xToTime(const TimelineViewState& st, double x) const {
    double secs = (x - st.headerWidth) / st.pixelsPerSecond;
    return st.viewStart + Rational(static_cast<int64_t>(std::llround(secs * 1000.0)), 1000);
}

std::vector<TimelineView::Row> TimelineView::layoutRows(const Sequence& seq, const TimelineViewState& st) const {
    std::vector<Row> rows;
    int y = st.rulerHeight;
    // Video tracks top-down from highest (Vn) to V1, like Premiere.
    for (auto it = seq.videoTracks.rbegin(); it != seq.videoTracks.rend(); ++it) {
        rows.push_back({*it, y, st.videoTrackHeight});
        y += st.videoTrackHeight;
    }
    y += 6; // separator between video and audio
    for (const auto& t : seq.audioTracks) {
        rows.push_back({t, y, st.audioTrackHeight});
        y += st.audioTrackHeight;
    }
    return rows;
}

Result<Image> TimelineView::render(const Sequence& seq, const TimelineViewState& st) {
    Image img = ops::solid(st.width, st.height, kTheme.bg);
    const auto rows = layoutRows(seq, st);
    const int contentX = st.headerWidth;

    // ---- track rows + headers
    int idx = 0;
    for (const auto& row : rows) {
        fillRect(img, contentX, row.y, st.width - contentX, row.h, (idx++ % 2) ? kTheme.rowB : kTheme.rowA);
        fillRect(img, 0, row.y, st.headerWidth, row.h, kTheme.header);
        fillRect(img, 0, row.y + row.h - 1, st.width, 1, kTheme.line);
        font::drawText(img, 10, row.y + row.h / 2 - 7, row.track->name, 2, row.track->muted ? kTheme.textDim : kTheme.text);
        if (row.track->muted) font::drawText(img, 52, row.y + row.h / 2 - 3, "M", 1, kTheme.playhead);
        if (row.track->locked) font::drawText(img, 64, row.y + row.h / 2 - 3, "L", 1, kTheme.selection);
    }
    fillRect(img, st.headerWidth - 1, 0, 1, st.height, kTheme.line);

    // ---- clips
    for (const auto& row : rows) {
        for (const auto& clip : row.track->clips) {
            int x0 = static_cast<int>(std::floor(timeToX(st, clip->start)));
            int x1 = static_cast<int>(std::ceil(timeToX(st, clip->end())));
            if (x1 < contentX || x0 > st.width) continue;
            int cx0 = std::max(x0, contentX), cx1 = std::min(x1, st.width);
            int y = row.y + 3, h = row.h - 7;
            const bool isAudioRow = row.track->type == TrackType::Audio;
            Color base = isAudioRow ? kTheme.clipAudio
                                    : (clip->kind == Clip::Kind::Generator ? kTheme.clipGenerator : kTheme.clipVideo);
            if (!clip->enabled) base = scaleRgb(base, 0.35f);
            fillRect(img, cx0, y, cx1 - cx0, h, scaleRgb(base, 0.55f));
            fillRect(img, cx0, y, cx1 - cx0, 14, base); // title bar

            // Thumbnail (first frame) for media video clips.
            if (st.showThumbnails && !isAudioRow) {
                // Poster frame: first frame after the transition-in (so we show this clip, not the mix).
                Time posterT = clip->start + (clip->transitionIn ? std::min(clip->transitionIn->duration, clip->duration - seq.frameRate.frameDuration()) : Time{});
                auto src = m_renderer.clipImage(seq, *row.track, *clip, posterT, 0.125f);
                if (src && src.value()) {
                    int th = h - 16;
                    int tw = static_cast<int>(th * static_cast<float>(seq.width) / seq.height);
                    if (tw > 0 && th > 0 && x0 + 2 + tw < cx1 && x0 + 2 >= contentX) {
                        Image thumb = ops::resize(*src.value(), tw, th);
                        ops::composite(img, thumb, Mat3::translate(Vec2(float(x0 + 2), float(y + 15))));
                    }
                }
            }

            // Waveform for anything with audio on audio rows (linked audio is shown on audio rows only).
            if (st.showWaveforms && isAudioRow && clip->kind == Clip::Kind::Media) {
                const int px = cx1 - cx0;
                const int sr = 8000;
                Time vs = xToTime(st, cx0), ve = xToTime(st, cx1);
                size_t frames = static_cast<size_t>(std::max(0.0, (ve - vs).toDouble() * sr));
                Sequence tmp; // render only this clip's audio through the real mixer path
                auto tr = std::make_shared<Track>();
                tr->type = TrackType::Audio;
                auto waveClip = clip->clone(); // waveform shows the media itself, before volume
                waveClip->volumeDb = AnimatedProperty<float>(0.0f);
                waveClip->pan = 0.0f;
                tr->clips.push_back(waveClip);
                tmp.audioTracks.push_back(tr);
                tmp.audioFormat = {sr, 1};
                auto ab = m_renderer.renderAudio(tmp, vs, frames);
                if (ab && frames > 0) {
                    const int mid = y + 14 + (h - 14) / 2, amp = (h - 18) / 2;
                    for (int i = 0; i < px; ++i) {
                        size_t a = frames * i / px, b = std::max(a + 1, frames * (i + 1) / px);
                        float peak = 0;
                        for (size_t k = a; k < b && k < frames; ++k) peak = std::max(peak, std::fabs(ab.value().data()[k]));
                        // Log (dB) display scale, -48 dB .. 0 dB, like professional NLE waveforms.
                        float db = peak > 1e-6f ? 20.0f * std::log10(peak) : -96.0f;
                        float norm = std::clamp((db + 48.0f) / 48.0f, 0.0f, 1.0f);
                        int hh = std::max(1, static_cast<int>(norm * amp));
                        fillRect(img, cx0 + i, mid - hh, 1, hh * 2, kTheme.wave);
                    }
                }
            }

            // Transition-in marker.
            if (clip->transitionIn) {
                int tw = static_cast<int>(clip->transitionIn->duration.toDouble() * st.pixelsPerSecond);
                for (int i = 0; i < tw && x0 + i < cx1; ++i) {
                    if (x0 + i < contentX) continue;
                    int hh = static_cast<int>(static_cast<float>(i) / std::max(1, tw) * (h - 14));
                    fillRect(img, x0 + i, y + 14 + (h - 14) - hh, 1, hh, srgb(255, 255, 255, 0.18f));
                }
            }
            if (!clip->effects.empty() && cx1 - 18 > cx0) font::drawText(img, cx1 - 14, y + 4, "FX", 1, kTheme.selection);
            font::drawText(img, cx0 + 4, y + 4, fitText(clip->name, cx1 - cx0 - 24, 1), 1, kTheme.text);
            strokeRect(img, cx0, y, cx1 - cx0, h, clip->id == st.selectedClip ? kTheme.selection : scaleRgb(base, 1.3f),
                       clip->id == st.selectedClip ? 2 : 1);
        }
    }

    // ---- ruler
    fillRect(img, 0, 0, st.width, st.rulerHeight, kTheme.ruler);
    fillRect(img, 0, st.rulerHeight - 1, st.width, 1, kTheme.line);
    // Choose a label step so labels are ~100px apart.
    const double steps[] = {0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600};
    double major = 1;
    for (double s : steps) { major = s; if (s * st.pixelsPerSecond >= 100) break; }
    const double minor = major / 5;
    const double tStart = st.viewStart.toDouble();
    const double tEnd = tStart + (st.width - contentX) / st.pixelsPerSecond;
    for (double t = std::floor(tStart / minor) * minor; t <= tEnd; t += minor) {
        int x = static_cast<int>(std::lround(contentX + (t - tStart) * st.pixelsPerSecond));
        if (x < contentX) continue;
        bool isMajor = std::fabs(std::remainder(t, major)) < minor * 0.01;
        fillRect(img, x, st.rulerHeight - (isMajor ? 12 : 6), 1, isMajor ? 12 : 6, kTheme.tick);
        if (isMajor) {
            Time tt(static_cast<int64_t>(std::llround(t * 1000)), 1000);
            font::drawText(img, x + 3, 5, toTimecode(tt, seq.frameRate), 1, kTheme.textDim);
        }
    }
    font::drawText(img, 8, 9, toTimecode(st.playhead, seq.frameRate), 1, kTheme.playhead);

    // ---- playhead
    int px = static_cast<int>(std::lround(timeToX(st, st.playhead)));
    if (px >= contentX && px < st.width) {
        fillRect(img, px, 0, 1, st.height, kTheme.playhead);
        fillRect(img, px - 5, 0, 11, 10, kTheme.playhead);
    }
    return img;
}

TimelineHit TimelineView::hitTest(const Sequence& seq, const TimelineViewState& st, int x, int y) const {
    TimelineHit hit;
    hit.time = xToTime(st, x);
    if (y < st.rulerHeight) { hit.part = TimelineHit::Part::Ruler; return hit; }
    for (const auto& row : layoutRows(seq, st)) {
        if (y < row.y || y >= row.y + row.h) continue;
        hit.trackId = row.track->id;
        if (x < st.headerWidth) { hit.part = TimelineHit::Part::TrackHeader; return hit; }
        hit.part = TimelineHit::Part::Empty;
        for (const auto& c : row.track->clips) {
            double x0 = timeToX(st, c->start), x1 = timeToX(st, c->end());
            if (x < x0 || x >= x1) continue;
            hit.clipId = c->id;
            const double edge = std::min(6.0, (x1 - x0) / 4);
            hit.part = x < x0 + edge ? TimelineHit::Part::ClipLeftEdge
                     : x >= x1 - edge ? TimelineHit::Part::ClipRightEdge
                                      : TimelineHit::Part::ClipBody;
        }
        return hit;
    }
    return hit;
}

} // namespace qd
