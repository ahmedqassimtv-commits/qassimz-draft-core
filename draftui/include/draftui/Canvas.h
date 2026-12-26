#pragma once
// DraftUI - drawing surface: Direct2D for shapes, DirectWrite for text (Windows). A Canvas draws into a bitmap of
// its own, so components can be drawn and checked pixel by pixel in tests without a window; the window's swap
// chain uses the same calls. Coordinates are design pixels (Tokens.h); the Canvas applies its Scale and snaps
// rectangles to whole device pixels (Scale.h), so edges are sharp at 720p to 4K.
#include <cmath>
#include <memory>
#include <string>
#include <cstdint>
#include <string_view>
#include <vector>

#include "draftui/Scale.h"
#include "draftui/Tokens.h"
#include "qd/core/Result.h"

namespace draftui {

enum class Weight { Regular = 400, Medium = 500, SemiBold = 600, Bold = 700 };
enum class Align { Leading, Center, Trailing };

struct TextStyle {
    std::string_view family = Fonts::ui();
    float size = TypeSize::ui;  // design px
    Weight weight = Weight::Regular;
    Align align = Align::Leading;
    Color color = kDark.text;
    bool wrap = false;       // break lines at the box's width (top-aligned); otherwise one line, centred vertically
    float lineHeight = 0;    // design px between baselines when wrapping (0 = the font's own)
    bool ellipsis = false;   // a line too long for its box ends in "…" instead of being cut
    bool evenDigits = false; // every figure as wide as the widest, for numbers that change where they stand
    bool fromRight = false;  // the line reads from the right; Canvas::text sets it from the text (readsFromRight)
};

// A line reads the way its first letter does: "المشروع: Tour 20" starts at the right with the Arabic word, and its
// full stop, brackets and numbers fall where an Arabic reader looks for them. Digits and signs do not decide.
bool readsFromRight(std::string_view utf8);

class Canvas {
public:
    // A bitmap of widthPx x heightPx device pixels drawn at `scale`. Windows only; elsewhere an error.
    static qd::Result<std::unique_ptr<Canvas>> create(int widthPx, int heightPx, Scale scale);
    // Draws straight into a window (HWND) on the GPU when there is one; end() presents. pixel() reads nothing.
    // monitors: the window shows moving pictures, and can draw them from the graphics card (drawCard) where Windows and the
    // card allow it. Opening one takes longer, so a menu or a small window does without.
    static qd::Result<std::unique_ptr<Canvas>> createForWindow(void* hwnd, Scale scale, bool monitors = false);
    bool drawsFromCard() const;
    // The window's client area changed size (device px), or it moved to a monitor with another DPI.
    void resize(int widthPx, int heightPx);
    void setScale(Scale scale);
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    // Every .ttf / .otf in `folder` (UTF-8 path) becomes available to text() by its family name.
    qd::Result<void> loadFonts(const std::string& folder);
    bool hasFont(std::string_view family) const;

    void begin();
    qd::Result<void> end();  // finishes drawing; pixel() reads what was drawn

    // Right-to-left layout (board RTL-Rules): every rectangle and point is mirrored about the canvas's middle, and
    // text alignment swaps Leading and Trailing, so a screen written left to right is drawn right to left without a
    // second copy of it. Images keep their pixels and only their box moves: a face is never mirrored. The parts that
    // stay left to right by rule (time, the timeline, the ruler, the transport, numbers) turn it off around
    // themselves, the way QML does with LayoutMirroring.enabled: false.
    void setMirror(bool on);
    bool mirror() const;

    void clear(Color c);
    void fillRect(const Rect& r, Color c);
    void fillRoundRect(const Rect& r, float radius, Color c);
    // A rounded frame of `width` design px drawn inside r (the boards' inset rings: fields, outline buttons).
    void strokeRoundRect(const Rect& r, float radius, float width, Color c);
    struct Point { float x = 0, y = 0; };
    // An open line through `points` with round caps and joins (check marks).
    void polyline(const std::vector<Point>& points, float width, Color c);
    // A frame of `width` design px drawn inside r (selection frames, focus rings, panel borders).
    void strokeRect(const Rect& r, float width, Color c);
    // Text laid out in `box`, vertically centred; Arabic runs right to left by itself.
    qd::Result<void> text(std::string_view utf8, const Rect& box, const TextStyle& style);
    // RGBA8 pixels (a video frame, a thumbnail) fitted inside r with their aspect kept, centred.
    void drawImage(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r);
    // The same, for a picture that is drawn again in most paints: `slot` names the place it is shown in and `stamp` the
    // picture. The pixels are read and sent to the graphics card only when the stamp is another one than last time.
    void drawImage(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r, std::string_view slot, std::uint64_t stamp);
    // Draws what the slot holds when it is this stamp, and says whether it did: a picture that takes work to make (a
    // waveform) is made only when it is not. What no paint has asked for lately is let go.
    bool drawKept(const Rect& r, std::string_view slot, std::uint64_t stamp);
    // A picture that lies on the graphics card, by its Direct3D 11 shared handle, fitted inside r as drawImage fits it.
    // `serial` names the texture: it is opened once and kept while it is drawn. False: it could not be opened here.
    bool drawCard(void* handle, std::uint64_t serial, const Rect& r);
    void fillPolygon(const std::vector<Point>& points, Color c);
    // A PNG / JPEG file (UTF-8 path) stretched into r, decoded once and kept.
    void drawImageFile(const std::string& path, const Rect& r, float opacity = 1);
    // The accent those files are drawn in from now on: what is amber in them becomes this (Recolour.h). Alpha 0: as they are.
    void setPictureAccent(Color accent);
    // A photo that fills r whatever its shape (cut, never stretched), with rounded corners. `zoom` (1 = just filling) and
    // `focus` (0..1 of what is left over, 0.5 the middle) move by less than a pixel, so a slow travel does not shake.
    void drawPhoto(const std::string& path, const Rect& r, float radius, float zoom = 1, Point focus = {0.5f, 0.5f}, float opacity = 1);
    // The same from pixels (RGBA8), kept and stamped as drawImage keeps them.
    void drawPhoto(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r, float radius, float zoom, Point focus, float opacity,
                   std::string_view slot, std::uint64_t stamp);
    // r filled from `top` to `bottom`, for words over a picture.
    void fillFade(const Rect& r, float radius, Color top, Color bottom);
    void line(Point a, Point b, float width, Color c);  // whole-pixel line for vertical / horizontal rules
    // An icon of the design's set (an SVG file, UTF-8 path, drawn with "currentColor" = c) filling r. False when
    // the file cannot be read or Windows cannot draw SVG (before Windows 10 1703).
    bool drawSvg(const std::string& path, const Rect& r, Color c);
    void pushClip(const Rect& r);
    void popClip();
    // What is drawn until popMoved() is on its way: made larger or smaller and turned (degrees, with the clock) about the
    // middle of `about`, moved by dx and dy, and seen through. For things that move for a moment: they are drawn between
    // pixels, and what stands still is not. Layout, clips and mirroring stay those of the thing at rest.
    struct Moved {
        Rect about;
        float scale = 1, turn = 0, dx = 0, dy = 0, opacity = 1;
        bool still() const { return scale == 1 && turn == 0 && dx == 0 && dy == 0 && opacity >= 1; }
    };
    void pushMoved(const Moved& how);
    void popMoved();
    // What the canvas shows in `r` now, taken before anything is drawn over it, and drawn again later: what is closed can go
    // the way it came without being painted any more. One piece at a time; false when it cannot be taken.
    bool keep(const Rect& r);
    void drawKept(const Rect& r);
    // The width `utf8` takes in `style`, in design px (0 when it cannot be measured).
    float measureText(std::string_view utf8, const TextStyle& style);
    // Where each letter of one line stands, for a caret and a selection: its bytes [at, next) and the places of its first
    // and its second side, in design px from the left end of the line. In Arabic the first side is the right one.
    struct Letter {
        std::size_t at = 0, next = 0;
        float first = 0, second = 0;
    };
    std::vector<Letter> letters(std::string_view utf8, const TextStyle& style);

    Scale scale() const;
    // The place on whole device pixels nearest to a coordinate. For what moves by itself (a playhead): drawn between two
    // pixels it goes soft and sharp by turns as it goes.
    float onPixel(float design) const { return std::round(design * scale().factor()) / scale().factor(); }
    int widthPx() const;
    int heightPx() const;
    Color pixel(int x, int y) const;  // un-premultiplied colour of a device pixel

private:
    friend struct Pictures;  // src/Canvas_pictures.h
    struct Impl;
    explicit Canvas(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m;
};

}  // namespace draftui
