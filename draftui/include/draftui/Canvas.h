#pragma once
// DraftUI - drawing surface: Direct2D for shapes, DirectWrite for text (Windows). A Canvas draws into a bitmap of
// its own, so components can be drawn and checked pixel by pixel in tests without a window; the window's swap
// chain uses the same calls. Coordinates are design pixels (Tokens.h); the Canvas applies its Scale and snaps
// rectangles to whole device pixels (Scale.h), so edges are sharp at 720p to 4K.
#include <memory>
#include <string>
#include <string_view>

#include "draftui/Scale.h"
#include "draftui/Tokens.h"
#include "qd/core/Result.h"

namespace draftui {

enum class Weight { Regular = 400, Medium = 500, SemiBold = 600, Bold = 700 };
enum class Align { Leading, Center, Trailing };

struct TextStyle {
    std::string_view family = Fonts::ui;
    float size = TypeSize::ui;  // design px
    Weight weight = Weight::Regular;
    Align align = Align::Leading;
    Color color = kDark.text;
};

class Canvas {
public:
    // A bitmap of widthPx x heightPx device pixels drawn at `scale`. Windows only; elsewhere an error.
    static qd::Result<std::unique_ptr<Canvas>> create(int widthPx, int heightPx, Scale scale);
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    // Every .ttf / .otf in `folder` (UTF-8 path) becomes available to text() by its family name.
    qd::Result<void> loadFonts(const std::string& folder);
    bool hasFont(std::string_view family) const;

    void begin();
    qd::Result<void> end();  // finishes drawing; pixel() reads what was drawn

    void clear(Color c);
    void fillRect(const Rect& r, Color c);
    void fillRoundRect(const Rect& r, float radius, Color c);
    // A frame of `width` design px drawn inside r (selection frames, focus rings, panel borders).
    void strokeRect(const Rect& r, float width, Color c);
    // Text laid out in `box`, vertically centred; Arabic runs right to left by itself.
    qd::Result<void> text(std::string_view utf8, const Rect& box, const TextStyle& style);

    Scale scale() const;
    int widthPx() const;
    int heightPx() const;
    Color pixel(int x, int y) const;  // un-premultiplied colour of a device pixel

private:
    struct Impl;
    explicit Canvas(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m;
};

}  // namespace draftui
