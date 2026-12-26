// DraftUI - Canvas on cairo and Pango, for looking at the interface on a developer's Linux machine and for finding texts
// that do not fit. Built only with QD_UI_PICTURES (tools/draftui/ui_pictures.cpp), never in a program that ships: Windows
// draws with Direct2D and DirectWrite (Canvas_win.cpp), whose letters are the same fonts at the same widths.
#include "Canvas_pictures.h"

#include <cairo/cairo.h>
#include <fontconfig/fontconfig.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <librsvg/rsvg.h>
#include <pango/pangocairo.h>
#include <pango/pangofc-fontmap.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <numbers>
#include <utility>

#include "draftui/Recolour.h"
#include "draftui/Assets.h"

namespace draftui {
namespace {

template <typename T>
struct Unref { void operator()(T* p) const { g_object_unref(p); } };
template <typename T>
using Object = std::unique_ptr<T, Unref<T>>;

struct Picture {
    cairo_surface_t* surface = nullptr;
    Picture() = default;
    explicit Picture(cairo_surface_t* s) : surface(s) {}
    Picture(Picture&& o) noexcept : surface(std::exchange(o.surface, nullptr)) {}
    Picture& operator=(Picture&& o) noexcept { std::swap(surface, o.surface); return *this; }
    ~Picture() { if (surface) cairo_surface_destroy(surface); }
};

Picture fromPixels(const std::uint8_t* rgba, int w, int h, int stride) {
    Picture p(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h));
    std::uint8_t* to = cairo_image_surface_get_data(p.surface);
    const int step = cairo_image_surface_get_stride(p.surface);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* s = rgba + y * stride + x * 4;
            std::uint8_t* d = to + y * step + x * 4;
            const unsigned a = s[3];
            d[0] = std::uint8_t(s[2] * a / 255), d[1] = std::uint8_t(s[1] * a / 255), d[2] = std::uint8_t(s[0] * a / 255), d[3] = std::uint8_t(a);
        }
    cairo_surface_mark_dirty(p.surface);
    return p;
}

}  // namespace

struct Canvas::Impl {
    int width = 0, height = 0;
    Scale scale;
    bool mirror = false;
    cairo_surface_t* surface = nullptr;
    cairo_t* cr = nullptr;
    Object<PangoFontMap> map;
    Object<PangoContext> context;
    std::map<std::string, Picture> files;
    struct Kept { std::uint64_t stamp = 0; int width = 0, height = 0; Picture picture; };
    std::map<std::string, Kept> kept;
    std::vector<PixelRect> clips;
    cairo_surface_t* piece = nullptr;  // keep()
    std::vector<float> moved;  // pushMoved: how much of each is seen
    // What Direct2D refuses at the end of a frame is refused here too, or it is first found out on Windows.
    bool open = false, strayed = false;
    TextLog log;

    ~Impl() {
        files.clear();
        kept.clear();
        if (piece) cairo_surface_destroy(piece);
        if (cr) cairo_destroy(cr);
        if (surface) cairo_surface_destroy(surface);
    }
    float mx(float x) const { return mirror ? float(width) / scale.factor() - x : x; }
    PixelRect box(const Rect& r) const {
        PixelRect p = scale.snap(r);
        if (mirror) p.x = width - p.x - p.w;
        return p;
    }
    void color(Color c) { strayed = strayed || !open; cairo_set_source_rgba(cr, c.r() / 255.0, c.g() / 255.0, c.b() / 255.0, c.a() / 255.0); }
    void round(const PixelRect& p, double radius, double inset = 0) {
        const double x = p.x + inset, y = p.y + inset, w = p.w - 2 * inset, h = p.h - 2 * inset;
        const double r = std::clamp(radius, 0.0, std::max(0.0, std::min(w, h) / 2)), q = std::numbers::pi / 2;
        cairo_new_sub_path(cr);
        cairo_arc(cr, x + w - r, y + r, r, -q, 0);
        cairo_arc(cr, x + w - r, y + h - r, r, 0, q);
        cairo_arc(cr, x + r, y + h - r, r, q, 2 * q);
        cairo_arc(cr, x + r, y + r, r, 2 * q, 3 * q);
        cairo_close_path(cr);
    }
    PixelRect clip() const { return clips.empty() ? PixelRect{0, 0, width, height} : clips.back(); }
    // Words under something opaque are not on the screen any more.
    void cover(const PixelRect& p, Color c) {
        if (c.a() < 250) return;
        const PixelRect k = clip();
        const int x0 = std::max(p.x, k.x), y0 = std::max(p.y, k.y), x1 = std::min(p.x + p.w, k.x + k.w), y1 = std::min(p.y + p.h, k.y + k.h);
        std::erase_if(log.texts, [&](const DrawnText& t) {
            const int cx = t.ink.x + t.ink.w / 2, cy = t.ink.y + t.ink.h / 2;
            return cx >= x0 && cx < x1 && cy >= y0 && cy < y1;
        });
    }
    void paint(const Picture& pic, const PixelRect& p, double k, double ox, double oy, double radius, double opacity) {
        cairo_save(cr);
        round(p, radius);
        cairo_clip(cr);
        cairo_translate(cr, p.x + ox, p.y + oy);
        cairo_scale(cr, k, k);
        cairo_set_source_surface(cr, pic.surface, 0, 0);
        cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
        cairo_paint_with_alpha(cr, std::clamp(opacity, 0.0, 1.0));
        cairo_restore(cr);
    }
    void photo(const Picture& pic, const Rect& r, float radius, float zoom, Point focus, float opacity) {
        const PixelRect p = box(r);
        const double w = cairo_image_surface_get_width(pic.surface), h = cairo_image_surface_get_height(pic.surface);
        if (w <= 0 || h <= 0 || p.w <= 0 || p.h <= 0) return;
        const double k = std::max(p.w / w, p.h / h) * std::max(1.0f, zoom);
        paint(pic, p, k, -(w * k - p.w) * focus.x, -(h * k - p.h) * focus.y, radius * scale.factor(), opacity);
        if (opacity >= 0.99f) cover(p, rgba(0xFF));
    }
    Color accent{0};  // setPictureAccent
    const Picture* file(const std::string& path, Color as = {0}) {
        auto [at, fresh] = files.try_emplace(as.a() ? path + "#" + std::to_string(as.rgba) : path);
        if (fresh) {
            const auto bytes = assets::read(path);
            GdkPixbufLoader* loader = gdk_pixbuf_loader_new();
            if (bytes && !bytes->empty() && gdk_pixbuf_loader_write(loader, bytes->data(), bytes->size(), nullptr) && gdk_pixbuf_loader_close(loader, nullptr)) {
                const Object<GdkPixbuf> plain(gdk_pixbuf_add_alpha(gdk_pixbuf_loader_get_pixbuf(loader), FALSE, 0, 0, 0));
                if (as.a())
                    for (int y = 0; y < gdk_pixbuf_get_height(plain.get()); ++y)
                        recolourAmber(gdk_pixbuf_get_pixels(plain.get()) + std::size_t(y) * std::size_t(gdk_pixbuf_get_rowstride(plain.get())), std::size_t(gdk_pixbuf_get_width(plain.get())), as, false);
                at->second = fromPixels(gdk_pixbuf_get_pixels(plain.get()), gdk_pixbuf_get_width(plain.get()), gdk_pixbuf_get_height(plain.get()), gdk_pixbuf_get_rowstride(plain.get()));
            } else {
                gdk_pixbuf_loader_close(loader, nullptr);
                std::fprintf(stderr, "no picture: %s\n", path.c_str());
            }
            g_object_unref(loader);
        }
        return at->second.surface ? &at->second : nullptr;
    }
    // Pango puts a letter's extra room half before and half after it.
    void even(PangoLayout* l, std::string_view s, const TextStyle& st) {
        TextStyle plain = st;
        plain.evenDigits = false;
        std::array<int, 10> wide{};
        for (int d = 0; d < 10; ++d) {
            const char c = char('0' + d);
            pango_layout_get_size(layout({&c, 1}, plain, -1).get(), &wide[std::size_t(d)], nullptr);
        }
        const int cell = *std::ranges::max_element(wide);
        PangoAttrList* list = pango_attr_list_new();
        for (std::size_t i = 0; i < s.size(); ++i)
            if (s[i] >= '0' && s[i] <= '9') {
                PangoAttribute* a = pango_attr_letter_spacing_new(cell - wide[std::size_t(s[i] - '0')]);
                a->start_index = guint(i), a->end_index = guint(i + 1);
                pango_attr_list_insert(list, a);
            }
        pango_layout_set_attributes(l, list);
        pango_attr_list_unref(list);
    }
    Object<PangoLayout> layout(std::string_view s, const TextStyle& st, double widthPx) {
        Object<PangoLayout> l(pango_layout_new(context.get()));
        PangoFontDescription* d = pango_font_description_new();
        // QD_UI_FONT=<family>, QD_UI_ARABIC=<family>, QD_UI_FONTS=<folder>: another typeface, to compare.
        const auto other = [](const char* name, std::string_view own) { const char* v = std::getenv(name); return v ? std::string(v) : std::string(own); };
        const std::string arabic = other("QD_UI_ARABIC", Fonts::arabic);
        const std::string family = st.family == Fonts::arabic ? arabic : other("QD_UI_FONT", st.family);
        pango_font_description_set_family(d, (family + "," + arabic).c_str());
        pango_font_description_set_weight(d, PangoWeight(int(st.weight)));
        pango_font_description_set_absolute_size(d, double(st.size) * scale.factor() * PANGO_SCALE);
        pango_layout_set_font_description(l.get(), d);
        pango_font_description_free(d);
        // Pango drops the extra room at the two ends of a line; a space of no width there keeps it.
        const std::string padded = st.evenDigits ? "\u200B" + std::string(s) + "\u200B" : std::string(s);
        pango_layout_set_text(l.get(), padded.data(), int(padded.size()));
        if (st.evenDigits) even(l.get(), padded, st);
        pango_layout_set_auto_dir(l.get(), FALSE);
        if (widthPx >= 0 && (st.wrap || st.ellipsis)) {
            pango_layout_set_width(l.get(), int(widthPx * PANGO_SCALE));
            if (st.wrap) pango_layout_set_wrap(l.get(), PANGO_WRAP_WORD_CHAR);
            else pango_layout_set_ellipsize(l.get(), PANGO_ELLIPSIZE_END);
        }
        return l;
    }
};

Canvas::Canvas(std::unique_ptr<Impl> impl) : m(std::move(impl)) {}
Canvas::~Canvas() = default;

qd::Result<std::unique_ptr<Canvas>> Canvas::create(int w, int h, Scale scale) {
    auto i = std::make_unique<Impl>();
    i->width = w, i->height = h, i->scale = scale;
    i->surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    i->cr = cairo_create(i->surface);
    return std::unique_ptr<Canvas>(new Canvas(std::move(i)));
}
qd::Result<std::unique_ptr<Canvas>> Canvas::createForWindow(void*, Scale, bool) { return qd::makeError("draftui: pictures only"); }
void Canvas::resize(int, int) {}
void Canvas::setScale(Scale s) { m->scale = s; }
void Canvas::setMirror(bool on) { m->mirror = on; }
bool Canvas::mirror() const { return m->mirror; }

qd::Result<void> Canvas::loadFonts(const std::string& folder) {
    FcConfig* config = FcInitLoadConfigAndFonts();  // the machine's own too, as Windows falls back to its own
    if (!FcConfigAppFontAddDir(config, reinterpret_cast<const FcChar8*>(folder.c_str()))) return qd::makeError("draftui: no font in " + folder);
    if (const char* more = std::getenv("QD_UI_FONTS")) FcConfigAppFontAddDir(config, reinterpret_cast<const FcChar8*>(more));
    m->map.reset(pango_cairo_font_map_new_for_font_type(CAIRO_FONT_TYPE_FT));
    pango_fc_font_map_set_config(PANGO_FC_FONT_MAP(m->map.get()), config);
    FcConfigDestroy(config);
    m->context.reset(pango_font_map_create_context(m->map.get()));
    cairo_font_options_t* o = cairo_font_options_create();
    cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_NONE);
    cairo_font_options_set_hint_metrics(o, CAIRO_HINT_METRICS_OFF);
    pango_cairo_context_set_font_options(m->context.get(), o);
    cairo_font_options_destroy(o);
    return {};
}
bool Canvas::hasFont(std::string_view) const { return m->context != nullptr; }
void Canvas::begin() {
    m->log = {};
    for (; !m->clips.empty(); m->clips.pop_back()) cairo_restore(m->cr);
    m->open = true;
    m->mirror = false;
    cairo_reset_clip(m->cr);
}
qd::Result<void> Canvas::end() {
    cairo_surface_flush(m->surface);
    const bool strayed = std::exchange(m->strayed, false), open = std::exchange(m->open, false);
    if (!open || strayed) return qd::makeError("draftui: something was drawn outside begin() and end()");
    if (!m->clips.empty()) return qd::makeError("draftui: a clip was pushed and never popped");
    return {};
}

void Canvas::clear(Color c) {
    m->color(c);
    cairo_paint(m->cr);
    m->log.texts.clear();
}
void Canvas::fillRect(const Rect& r, Color c) {
    const PixelRect p = m->box(r);
    m->color(c);
    cairo_rectangle(m->cr, p.x, p.y, p.w, p.h);
    cairo_fill(m->cr);
    m->cover(p, c);
}
void Canvas::fillRoundRect(const Rect& r, float radius, Color c) {
    const PixelRect p = m->box(r);
    m->color(c);
    m->round(p, radius * m->scale.factor());
    cairo_fill(m->cr);
    m->cover(p, c);
}
void Canvas::strokeRoundRect(const Rect& r, float radius, float width, Color c) {
    const double w = std::max(1.0f, width * m->scale.factor());
    m->color(c);
    m->round(m->box(r), std::max(0.0, double(radius * m->scale.factor()) - w / 2), w / 2);
    cairo_set_line_width(m->cr, w);
    cairo_stroke(m->cr);
}
void Canvas::strokeRect(const Rect& r, float width, Color c) {
    const PixelRect p = m->box(r);
    const int s = std::min({m->scale.stroke(width), p.w / 2, p.h / 2});
    if (s <= 0) return;
    m->color(c);
    cairo_rectangle(m->cr, p.x, p.y, p.w, s);
    cairo_rectangle(m->cr, p.x, p.y + p.h - s, p.w, s);
    cairo_rectangle(m->cr, p.x, p.y + s, s, p.h - 2 * s);
    cairo_rectangle(m->cr, p.x + p.w - s, p.y + s, s, p.h - 2 * s);
    cairo_fill(m->cr);
}
void Canvas::polyline(const std::vector<Point>& points, float width, Color c) {
    if (points.size() < 2) return;
    const float f = m->scale.factor();
    m->color(c);
    cairo_new_path(m->cr);
    for (const Point& p : points) cairo_line_to(m->cr, m->mx(p.x) * f, p.y * f);
    cairo_set_line_cap(m->cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(m->cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_width(m->cr, width * f);
    cairo_stroke(m->cr);
}
void Canvas::fillPolygon(const std::vector<Point>& points, Color c) {
    if (points.size() < 3) return;
    const float f = m->scale.factor();
    m->color(c);
    cairo_new_path(m->cr);
    for (const Point& p : points) cairo_line_to(m->cr, m->mx(p.x) * f, p.y * f);
    cairo_fill(m->cr);
}
void Canvas::line(Point a, Point b, float width, Color c) {
    const int w = m->scale.stroke(width);
    const int x0 = m->scale.edge(m->mx(a.x)), y0 = m->scale.edge(a.y), x1 = m->scale.edge(m->mx(b.x)), y1 = m->scale.edge(b.y);
    m->color(c);
    if (x0 == x1) cairo_rectangle(m->cr, x0, std::min(y0, y1), w, std::abs(y1 - y0)), cairo_fill(m->cr);
    else if (y0 == y1) cairo_rectangle(m->cr, std::min(x0, x1), y0, std::abs(x1 - x0), w), cairo_fill(m->cr);
    else {
        cairo_set_line_cap(m->cr, CAIRO_LINE_CAP_BUTT);
        cairo_set_line_width(m->cr, w);
        cairo_move_to(m->cr, x0, y0);
        cairo_line_to(m->cr, x1, y1);
        cairo_stroke(m->cr);
    }
}
void Canvas::fillFade(const Rect& r, float radius, Color top, Color bottom) {
    const PixelRect p = m->box(r);
    cairo_pattern_t* g = cairo_pattern_create_linear(0, p.y, 0, p.y + p.h);
    cairo_pattern_add_color_stop_rgba(g, 0, top.r() / 255.0, top.g() / 255.0, top.b() / 255.0, top.a() / 255.0);
    cairo_pattern_add_color_stop_rgba(g, 1, bottom.r() / 255.0, bottom.g() / 255.0, bottom.b() / 255.0, bottom.a() / 255.0);
    cairo_set_source(m->cr, g);
    m->round(p, radius * m->scale.factor());
    cairo_fill(m->cr);
    cairo_pattern_destroy(g);
}

void Canvas::drawImage(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r) {
    if (!rgba || width <= 0 || height <= 0) return;
    const PixelRect p = m->box(r);
    const double k = std::min(double(p.w) / width, double(p.h) / height);
    m->paint(fromPixels(rgba, width, height, stride), {int(p.x + (p.w - width * k) / 2), int(p.y + (p.h - height * k) / 2), int(width * k + 0.5), int(height * k + 0.5)}, k, 0, 0, 0, 1);
}
void Canvas::drawImage(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r, std::string_view slot, std::uint64_t stamp) {
    if (rgba && width > 0 && height > 0) m->kept[std::string(slot)] = {stamp, width, height, fromPixels(rgba, width, height, stride)};
    drawKept(r, slot, stamp);
}
bool Canvas::drawsFromCard() const { return false; }
bool Canvas::drawCard(void*, std::uint64_t, const Rect&) { return false; }
bool Canvas::drawKept(const Rect& r, std::string_view slot, std::uint64_t stamp) {
    const auto it = m->kept.find(std::string(slot));
    if (it == m->kept.end() || it->second.stamp != stamp) return false;
    const PixelRect p = m->box(r);
    const int width = it->second.width, height = it->second.height;
    const double k = std::min(double(p.w) / width, double(p.h) / height);
    m->paint(it->second.picture, {int(p.x + (p.w - width * k) / 2), int(p.y + (p.h - height * k) / 2), int(width * k + 0.5), int(height * k + 0.5)}, k, 0, 0, 0, 1);
    return true;
}
void Canvas::setPictureAccent(Color accent) { m->accent = accent; }
void Canvas::drawImageFile(const std::string& path, const Rect& r, float opacity) {
    const PixelRect p = m->box(r);
    if (const Picture* pic = m->file(path, m->accent)) {
        const double w = cairo_image_surface_get_width(pic->surface), h = cairo_image_surface_get_height(pic->surface);
        cairo_save(m->cr);
        cairo_rectangle(m->cr, p.x, p.y, p.w, p.h);
        cairo_clip(m->cr);
        cairo_translate(m->cr, p.x, p.y);
        cairo_scale(m->cr, p.w / w, p.h / h);
        cairo_set_source_surface(m->cr, pic->surface, 0, 0);
        cairo_paint_with_alpha(m->cr, std::clamp(opacity, 0.0f, 1.0f));
        cairo_restore(m->cr);
    } else {
        fillRect(r, rgba(0x2A2A2AFF));
    }
}
void Canvas::drawPhoto(const std::string& path, const Rect& r, float radius, float zoom, Point focus, float opacity) {
    if (const Picture* pic = m->file(path)) m->photo(*pic, r, radius, zoom, focus, opacity);
    else drawImageFile(path, r, opacity);
}
void Canvas::drawPhoto(const std::uint8_t* rgba, int width, int height, int stride, const Rect& r, float radius, float zoom, Point focus, float opacity,
                       std::string_view, std::uint64_t) {
    if (rgba && width > 0 && height > 0) m->photo(fromPixels(rgba, width, height, stride), r, radius, zoom, focus, opacity);
}

bool Canvas::drawSvg(const std::string& path, const Rect& r, Color c) {
    auto text = assets::readText(path);
    if (!text || text->empty()) {
        std::fprintf(stderr, "no icon: %s\n", path.c_str());
        return false;
    }
    char hex[16];
    std::snprintf(hex, sizeof hex, "#%02X%02X%02X", c.r(), c.g(), c.b());
    for (std::size_t at; (at = text->find("currentColor")) != std::string::npos;) text->replace(at, 12, hex);
    RsvgHandle* svg = rsvg_handle_new_from_data(reinterpret_cast<const guint8*>(text->data()), text->size(), nullptr);
    if (!svg) return false;
    const PixelRect p = m->box(r);
    const RsvgRectangle where{double(p.x), double(p.y), double(p.w), double(p.h)};
    cairo_push_group(m->cr);
    rsvg_handle_render_document(svg, m->cr, &where, nullptr);
    cairo_pop_group_to_source(m->cr);
    cairo_paint_with_alpha(m->cr, c.a() / 255.0);
    g_object_unref(svg);
    return true;
}

void Canvas::pushMoved(const Moved& how) {
    const PixelRect p = m->box(how.about);
    const double x = p.x + p.w / 2.0, y = p.y + p.h / 2.0, k = m->scale.factor(), side = m->mirror ? -1 : 1;
    cairo_save(m->cr);
    cairo_translate(m->cr, x + how.dx * k * side, y + how.dy * k);
    cairo_rotate(m->cr, how.turn * side * std::numbers::pi / 180);
    cairo_scale(m->cr, how.scale, how.scale);
    cairo_translate(m->cr, -x, -y);
    m->moved.push_back(how.opacity);
    if (how.opacity < 1) cairo_push_group(m->cr);
}
void Canvas::popMoved() {
    if (m->moved.empty()) return;
    if (m->moved.back() < 1) {
        cairo_pop_group_to_source(m->cr);
        cairo_paint_with_alpha(m->cr, std::max(0.f, m->moved.back()));
    }
    m->moved.pop_back();
    cairo_restore(m->cr);
}

bool Canvas::keep(const Rect& r) {
    const PixelRect p = m->box(r);
    if (m->piece) cairo_surface_destroy(std::exchange(m->piece, nullptr));
    if (p.w <= 0 || p.h <= 0) return false;
    m->piece = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, p.w, p.h);
    cairo_t* to = cairo_create(m->piece);
    cairo_set_source_surface(to, m->surface, -p.x, -p.y);
    cairo_paint(to);
    cairo_destroy(to);
    return true;
}
void Canvas::drawKept(const Rect& r) {
    if (!m->piece) return;
    const PixelRect p = m->box(r);
    const int w = cairo_image_surface_get_width(m->piece), h = cairo_image_surface_get_height(m->piece);
    cairo_save(m->cr);
    cairo_translate(m->cr, p.x, p.y);
    cairo_scale(m->cr, double(p.w) / w, double(p.h) / h);
    cairo_set_source_surface(m->cr, m->piece, 0, 0);
    cairo_paint(m->cr);
    cairo_restore(m->cr);
}

void Canvas::pushClip(const Rect& r) {
    m->strayed = m->strayed || !m->open;
    const PixelRect p = m->box(r), k = m->clip();
    const int x0 = std::max(p.x, k.x), y0 = std::max(p.y, k.y), x1 = std::min(p.x + p.w, k.x + k.w), y1 = std::min(p.y + p.h, k.y + k.h);
    m->clips.push_back({x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)});
    cairo_save(m->cr);
    cairo_rectangle(m->cr, p.x, p.y, p.w, p.h);
    cairo_clip(m->cr);
}
void Canvas::popClip() {
    if (m->clips.empty()) { m->strayed = true; return; }
    m->clips.pop_back();
    cairo_restore(m->cr);
}

qd::Result<void> Canvas::text(std::string_view utf8, const Rect& box, const TextStyle& style) {
    if (utf8.empty() || !m->context) return {};
    TextStyle st = style;
    if (m->mirror) st.align = style.align == Align::Leading ? Align::Trailing : style.align == Align::Trailing ? Align::Leading : Align::Center;
    st.fromRight = readsFromRight(utf8);
    const PixelRect p = m->box(box);
    pango_context_set_base_dir(m->context.get(), st.fromRight ? PANGO_DIRECTION_RTL : PANGO_DIRECTION_LTR);
    const auto l = m->layout(utf8, st, p.w);
    const bool right = st.align == Align::Trailing;
    pango_layout_set_alignment(l.get(), st.align == Align::Center ? PANGO_ALIGN_CENTER : right ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
    if (st.wrap && st.lineHeight > 0) {
        int one = 0;
        const auto probe = m->layout("Ag", st, -1);
        pango_layout_get_size(probe.get(), nullptr, &one);
        pango_layout_set_spacing(l.get(), int(st.lineHeight * m->scale.factor() * PANGO_SCALE) - one);
    }
    PangoRectangle ink, logical;
    pango_layout_get_pixel_extents(l.get(), &ink, &logical);
    double x = p.x;
    if (!(st.wrap || st.ellipsis)) x = st.align == Align::Center ? p.x + (p.w - logical.width) / 2.0 : right ? p.x + p.w - logical.width : p.x;
    const double lx = st.wrap || st.ellipsis ? x : x - logical.x;
    const double y = st.wrap ? p.y : p.y + (p.h - logical.height) / 2.0;
    m->color(st.color);
    cairo_move_to(m->cr, lx, y);
    pango_cairo_show_layout(m->cr, l.get());
    DrawnText t;
    t.text = std::string(utf8);
    t.box = p;
    t.ink = {int(std::lround(lx + ink.x)), int(std::lround(y + ink.y)), ink.width, ink.height};
    t.clip = m->clip();
    t.wrap = st.wrap;
    t.shortened = st.ellipsis && pango_layout_is_ellipsized(l.get());
    if (st.color.a() > 0 && t.clip.w > 0 && t.clip.h > 0) m->log.texts.push_back(std::move(t));
    return {};
}
float Canvas::measureText(std::string_view utf8, const TextStyle& style) {
    if (!m->context) return 0;
    const auto l = m->layout(utf8, style, -1);
    int w = 0;
    pango_layout_get_size(l.get(), &w, nullptr);
    return float(double(w) / PANGO_SCALE / m->scale.factor());
}

std::vector<Canvas::Letter> Canvas::letters(std::string_view utf8, const TextStyle& style) {
    if (!m->context || utf8.empty()) return {};
    TextStyle st = style;
    st.ellipsis = st.wrap = st.evenDigits = false;
    pango_context_set_base_dir(m->context.get(), readsFromRight(utf8) ? PANGO_DIRECTION_RTL : PANGO_DIRECTION_LTR);
    const auto l = m->layout(utf8, st, -1);
    PangoLayoutLine* line = pango_layout_get_line_readonly(l.get(), 0);
    if (!line) return {};
    std::vector<Letter> out;
    for (std::size_t i = 0; i < utf8.size();) {
        std::size_t next = i + 1;
        while (next < utf8.size() && (static_cast<unsigned char>(utf8[next]) & 0xC0) == 0x80) ++next;
        int first = 0, second = 0;
        pango_layout_line_index_to_x(line, int(i), FALSE, &first);
        pango_layout_line_index_to_x(line, int(i), TRUE, &second);
        const double unit = PANGO_SCALE * double(m->scale.factor());
        out.push_back({i, next, float(first / unit), float(second / unit)});
        i = next;
    }
    return out;
}

Scale Canvas::scale() const { return m->scale; }
int Canvas::widthPx() const { return m->width; }
int Canvas::heightPx() const { return m->height; }
Color Canvas::pixel(int x, int y) const {
    if (x < 0 || y < 0 || x >= m->width || y >= m->height) return {0};
    const std::uint8_t* p = cairo_image_surface_get_data(m->surface) + y * cairo_image_surface_get_stride(m->surface) + x * 4;
    return {(unsigned(p[2]) << 24) | (unsigned(p[1]) << 16) | (unsigned(p[0]) << 8) | p[3]};
}

const TextLog& Pictures::log(const Canvas& c) { return c.m->log; }
bool Pictures::save(const Canvas& c, const std::string& path) { return cairo_surface_write_to_png(c.m->surface, path.c_str()) == CAIRO_STATUS_SUCCESS; }

}  // namespace draftui
