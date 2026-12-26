// DraftUI - the Canvas draws with Direct2D and DirectWrite, which exist on Windows only.
#include "draftui/Canvas.h"

namespace draftui {

struct Canvas::Impl {
    bool mirror = false;
};

Canvas::Canvas(std::unique_ptr<Impl> impl) : m(std::move(impl)) {}
Canvas::~Canvas() = default;

qd::Result<std::unique_ptr<Canvas>> Canvas::create(int, int, Scale) {
    return qd::makeError("draftui: the canvas needs Windows (Direct2D and DirectWrite)");
}
qd::Result<std::unique_ptr<Canvas>> Canvas::createForWindow(void*, Scale, bool) {
    return qd::makeError("draftui: the canvas needs Windows (Direct2D and DirectWrite)");
}
void Canvas::resize(int, int) {}
void Canvas::setScale(Scale) {}
void Canvas::setMirror(bool on) { m->mirror = on; }
bool Canvas::mirror() const { return m->mirror; }
void Canvas::drawImage(const std::uint8_t*, int, int, int, const Rect&) {}
void Canvas::fillPolygon(const std::vector<Point>&, Color) {}
void Canvas::setPictureAccent(Color) {}
void Canvas::drawImageFile(const std::string&, const Rect&, float) {}
void Canvas::drawImage(const std::uint8_t*, int, int, int, const Rect&, std::string_view, std::uint64_t) {}
bool Canvas::drawsFromCard() const { return false; }
bool Canvas::drawCard(void*, std::uint64_t, const Rect&) { return false; }
bool Canvas::drawKept(const Rect&, std::string_view, std::uint64_t) { return false; }
void Canvas::drawPhoto(const std::uint8_t*, int, int, int, const Rect&, float, float, Point, float, std::string_view, std::uint64_t) {}
void Canvas::drawPhoto(const std::string&, const Rect&, float, float, Point, float) {}
void Canvas::fillFade(const Rect&, float, Color, Color) {}
void Canvas::line(Point, Point, float, Color) {}
bool Canvas::drawSvg(const std::string&, const Rect&, Color) { return false; }
void Canvas::pushClip(const Rect&) {}
void Canvas::popClip() {}
void Canvas::pushMoved(const Moved&) {}
void Canvas::popMoved() {}
bool Canvas::keep(const Rect&) { return false; }
void Canvas::drawKept(const Rect&) {}
qd::Result<void> Canvas::loadFonts(const std::string&) { return qd::makeError("draftui: Windows only"); }
bool Canvas::hasFont(std::string_view) const { return false; }
void Canvas::begin() {}
qd::Result<void> Canvas::end() { return qd::makeError("draftui: Windows only"); }
void Canvas::clear(Color) {}
void Canvas::fillRect(const Rect&, Color) {}
void Canvas::fillRoundRect(const Rect&, float, Color) {}
void Canvas::strokeRect(const Rect&, float, Color) {}
void Canvas::strokeRoundRect(const Rect&, float, float, Color) {}
void Canvas::polyline(const std::vector<Point>&, float, Color) {}
float Canvas::measureText(std::string_view, const TextStyle&) { return 0; }
std::vector<Canvas::Letter> Canvas::letters(std::string_view, const TextStyle&) { return {}; }
qd::Result<void> Canvas::text(std::string_view, const Rect&, const TextStyle&) {
    return qd::makeError("draftui: Windows only");
}
Scale Canvas::scale() const { return {}; }
int Canvas::widthPx() const { return 0; }
int Canvas::heightPx() const { return 0; }
Color Canvas::pixel(int, int) const { return {0}; }

}  // namespace draftui
