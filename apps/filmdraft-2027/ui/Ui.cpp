// FilmDraft Pro 2027 - drawing helpers: text in ZT Nature, the design's SVG icons, hit areas and their hover,
// buttons and dropdowns as on the boards (C-Button, C-Field, C-ToolButton).
#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

Color Editor::T(Color c) const {
    if (!m_colors) return c;
    const std::size_t at = (c.rgba * 2654435761u) >> 23;  // asked for thousands of times a paint, about a hundred colours
    if (!m_tonedKnown[at] || m_toned[at].first != c.rgba) {
        m_toned[at] = {c.rgba, m_colors(c)};
        m_tonedKnown[at] = true;
    }
    return m_toned[at].second;
}

// The accent as a word: amber cannot be read on a light ground, so there the word is a deeper one.
Color Editor::readable(Color c) const {
    return m_words.a() && (c.rgba | 0xFFu) == C::accent.rgba ? Color{(m_words.rgba & 0xFFFFFF00u) | c.a()} : T(c);
}

Color Editor::accentColorForTests() const { return T(C::accent); }
Color Editor::gutter() const { return m_theme == "light" ? C::gutterLight : C::gutter; }

void Editor::text(std::string_view s, const Rect& r, float size, const Ink& c, int weight, int align, bool mono) {
    if (!m_c || s.empty()) return;
    // Arabic interface: the boards' own wording, in the Arabic font, with the board's +2 px for Arabic body text.
    // A string the mirrored boards do not show keeps its English and its font, so nothing is invented here.
    const std::string shown = m_arabic && !own(s) ? arabicShown(s) : std::string(s);
    const bool ar = m_arabic && hasArabic(shown);
    TextStyle t;
    t.family = ar && m_arabicFont ? Fonts::arabic : (mono ? Fonts::numbers() : Fonts::ui());
    t.evenDigits = mono && Fonts::evenDigits(shown);
    if (ar) t.lineHeight = size + 2;
    t.size = size;
    t.color = c.t <= 0 ? readable(c.rest) : c.t >= 1 ? readable(c.there) : draftui::blend(readable(c.rest), readable(c.there), c.t);
    t.weight = weight >= 650 ? Weight::Bold : weight >= 550 ? Weight::SemiBold : weight >= 450 ? Weight::Medium : Weight::Regular;
    t.align = align == 1 ? Align::Center : align == 2 ? Align::Trailing : Align::Leading;
    t.ellipsis = true;
    // The room Arabic needs above and below its letters is given by the canvas itself (Canvas::text), so every screen,
    // dialog, menu and tooltip gets it without asking.
    (void)m_c->text(shown, r, t);
}

// A name somebody typed is theirs: a project called "Look" is not the word "Look" of the interface.
bool Editor::own(std::string_view s) const {
    return m_own || s == m_projectName || s == m_seqName || (m_editText && s == *m_editText);
}

void Editor::ownText(std::string_view s, const Rect& r, float size, const Ink& c, int weight, int align, bool mono) {
    m_own = true;
    text(s, r, size, c, weight, align, mono);
    m_own = false;
}

float Editor::measure(std::string_view s, float size, int weight, bool mono) {
    if (!m_c) return 0;
    const std::string shown = m_arabic && !own(s) ? arabicShown(s) : std::string(s);
    const bool ar = m_arabic && hasArabic(shown);
    TextStyle t;
    t.family = ar && m_arabicFont ? Fonts::arabic : (mono ? Fonts::numbers() : Fonts::ui());
    t.evenDigits = mono && Fonts::evenDigits(shown);
    t.size = size;
    t.weight = weight >= 650 ? Weight::Bold : weight >= 550 ? Weight::SemiBold : weight >= 450 ? Weight::Medium : Weight::Regular;
    return m_c->measureText(shown, t);
}

void Editor::iconOnLabel(std::string_view name, float x, const Rect& labelBox, float size, const Ink& c) {
    // The label's ink centre is the centre of the box it was given, because Canvas::text centres the ink in that box.
    const float centre = labelBox.y + labelBox.h / 2.0f;
    icon(name, {x, centre - size / 2.0f, size, size}, c);
}

void Editor::icon(std::string_view name, const Rect& r, const Ink& c) {
    if (!m_c) return;
    // A mirrored interface reads from the right, so a drawing that points along the reading points the other way: the
    // arrows change places, and a list, a sort, an undo have a drawing of their own. Time's own signs (play, step, go
    // to In) are drawn in panels that are not mirrored, and stay.
    if (m_rtl && m_mirrored) {
        if (name == "chevron-right") name = "chevron-left";
        else if (name == "chevron-left") name = "chevron-right";
        else if (name == "list") name = "list-rtl";
        else if (name == "sort") name = "sort-rtl";
        else if (name == "undo") name = "undo-rtl";
        else if (name == "reset") name = "reset-rtl";
    }
    m_c->drawSvg(m_paths.icons + "/" + std::string(name) + ".svg", r, T(c));
}

Editor::Hit& Editor::hit(const Rect& r, std::string id, Cursor cursor) {
    Hit h;
    h.r = r;
    h.id = std::move(id);
    h.cursor = cursor;
    h.mirrored = m_mirrored;
    m_nextHits.push_back(std::move(h));
    return m_nextHits.back();
}

bool Editor::iconButton(const std::string& id, std::string_view iconName, const Rect& r, float iconSize, const Ink& c,
                        std::function<void()> action, bool on, Color onFill) {
    const bool h = hot(id);
    const float t = over(id);
    const Pressed press(*this, id, r);
    if (on && onFill.a()) m_c->fillRoundRect(r, 3, T(onFill));
    else hoverGround(id, r, 3, C::hoverFill);
    const float ix = r.x + (r.w - iconSize) / 2, iy = r.y + (r.h - iconSize) / 2;
    icon(iconName, {ix, iy, iconSize, iconSize}, !on && t > 0 ? Ink(T(c), T(C::textStrong), t) : c);
    auto& ht = hit(r, id, Cursor::Arrow);
    ht.gives = true;
    ht.down = [action = std::move(action)](const Mouse&) { if (action) action(); };
    return h;
}

void Editor::fieldBox(const std::string& id, const Rect& r, bool editing, bool round) {
    const float corner = round ? r.h / 2 : controlSize(r.h).radius;
    m_c->fillRoundRect(r, corner, T(ControlInk::field));
    m_c->strokeRoundRect(r, corner, kFieldBorder, T(editing ? Ink(C::accent) : lit(id, ControlInk::borderOver, ControlInk::border)));
}

float Editor::pickerWidth(std::string_view shown, float height) {
    const ControlSize& z = controlSize(height);
    return std::ceil(measure(shown, z.font)) + 2 * z.edge + z.gap + kChevron + 1;
}

Editor::Hit& Editor::picker(const std::string& id, const Rect& r, std::string_view shown, bool can, float lead) {
    const ControlSize& z = controlSize(r.h);
    const Ink ink = can ? lit(id, ControlInk::inkOver, ControlInk::ink) : Ink(C::textOff);
    {
        const Pressed press(*this, id, r);
        m_c->fillRoundRect(r, z.radius, T(can ? lit(id, ControlInk::groundOver, ControlInk::ground) : Ink(ControlInk::ground)));
        text(shown, {r.x + z.edge + lead, r.y + (r.h - z.line) / 2, r.w - 2 * z.edge - lead - z.gap - kChevron, z.line}, z.font, ink);
        icon("chevron-down", {r.right() - z.edge - kChevron, r.y + (r.h - kChevron) / 2, kChevron, kChevron}, ink);
    }
    auto& h = hit(r, id);
    h.gives = true;
    h.round = z.radius;
    return h;
}

void Editor::dropdown(const std::string& id, const Rect& r, std::string_view label, std::function<void()> open) {
    picker(id, r, label).down = [open = std::move(open)](const Mouse&) { if (open) open(); };
}

// However many edits a drag makes on its way, it is one step to undo. A press that already changes something opens the
// step first, so the press and the drag after it are undone together.
void Editor::beginStep() {
    if (m_dragStep || !m_project) return;
    m_dragStep = m_project;
    qd_history_group(m_project, 1, nullptr);
}

void Editor::endStep() {
    if (m_dragStep && m_dragStep == m_project) qd_history_group(m_project, 0, nullptr);
    m_dragStep = nullptr;
}

void Editor::startDrag(std::function<void(const Mouse&)> move, std::function<void(const Mouse&)> up, Cursor cursor) {
    m_drag = Drag{std::move(move), std::move(up), cursor};
    m_drag->mirrored = m_handlesMirrored;
    static constexpr std::string_view kValues[] = {"prop:", "lum:", "ec:", "es:", "cp:", "cm:", "sw:", "acm:", "mix:", "trk:", "tr:", "eg:", "exp:", "scope", "colour:", "pref:", "pgm:hand", "pgm:side", "pgm:turn", "pgm:anchor", "gl:"};
    // (A knob of the Color page reads its way in the first moves of the hand, so it is told of each.)
    m_drag->paced = !m_pressed.starts_with("cm:knob:") && std::ranges::any_of(kValues, [this](std::string_view of) { return m_pressed.starts_with(of); });
    beginStep();
    m_host.capture(true);
    m_host.setCursor(cursor);
}

void Editor::dragNow() {
    if (!m_drag || !std::exchange(m_drag->due, false) || !m_drag->move) return;
    const auto move = m_drag->move;  // what it does can end the drag
    move(mouseIn(m_drag->mirrored));
}

std::string Editor::menu(const std::vector<draftui::MenuItem>& items, float x, float y) {
    return m_handlesMirrored ? m_host.popupMenu(items, m_w - x, y, kMenuToTheLeft) : m_host.popupMenu(items, x, y, -1);
}

}  // namespace fd
