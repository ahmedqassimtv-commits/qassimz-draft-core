// FilmDraft Pro 2027 - typing in a field: the caret, the selection, the clipboard and the keys, the same in every field.
// Places are taken from the letters as they are drawn, so Arabic, English and both in one line behave alike.
#include <algorithm>
#include <cmath>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;

namespace {
using Letters = std::vector<Canvas::Letter>;

bool inner(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
std::size_t before(const std::string& s, std::size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && inner(s[i])) --i;
    return i;
}
std::size_t after(const std::string& s, std::size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && inner(s[i])) ++i;
    return i;
}
// What a word is made of: letters of any script and figures. Space and the ASCII signs part them.
bool wordAt(const std::string& s, std::size_t i) {
    const auto c = static_cast<unsigned char>(s[i]);
    return c >= 0x80 || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}
std::size_t wordBefore(const std::string& s, std::size_t i) {
    while (i > 0 && !wordAt(s, before(s, i))) i = before(s, i);
    while (i > 0 && wordAt(s, before(s, i))) i = before(s, i);
    return i;
}
std::size_t wordAfter(const std::string& s, std::size_t i) {
    while (i < s.size() && wordAt(s, i)) i = after(s, i);
    while (i < s.size() && !wordAt(s, i)) i = after(s, i);
    return i;
}
std::string utf8(std::uint32_t cp) {
    std::string o;
    if (cp < 0x80) o += char(cp);
    else if (cp < 0x800) { o += char(0xC0 | (cp >> 6)); o += char(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += char(0xE0 | (cp >> 12)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F)); }
    else { o += char(0xF0 | (cp >> 18)); o += char(0x80 | ((cp >> 12) & 0x3F)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F)); }
    return o;
}
float widthOf(const Letters& l) {
    float w = 0;
    for (const auto& x : l) w = std::max({w, x.first, x.second});
    return w;
}
float placeOf(const Letters& l, std::size_t at) {
    for (const auto& x : l)
        if (at <= x.at) return x.first;
    return l.empty() ? 0 : l.back().second;
}
std::size_t byteAt(const Letters& l, float x) {
    if (l.empty()) return 0;
    const Canvas::Letter* best = nullptr;
    float far = 1e9f;
    for (const auto& c : l) {
        const auto [a, b] = std::minmax(c.first, c.second);
        if (const float d = x < a ? a - x : x > b ? x - b : 0; d < far) far = d, best = &c;
    }
    return std::fabs(x - best->first) <= std::fabs(x - best->second) ? best->at : best->next;
}
}  // namespace

std::pair<std::size_t, std::size_t> Editor::selected() const {
    const std::size_t end = m_editText ? m_editText->size() : 0, caret = std::min(m_caret, end);
    if (m_editId.empty() || m_selection.id != m_editId || m_selection.caret != m_caret) return {caret, caret};
    return std::minmax(std::min(m_selection.anchor, end), std::size_t(caret));
}

void Editor::moveCaret(std::size_t to, bool extend) {
    if (!extend || m_selection.id != m_editId || m_selection.caret != m_caret) m_selection = {m_editId, extend ? m_caret : to, to};
    m_selection.caret = m_caret = to;
}

void Editor::typeInto(const std::string& id, std::string& value) {
    m_editId = id;
    m_editText = &value;
    m_caret = value.size();
    m_selection = {id, 0, m_caret};
    m_host.invalidate();
}

void Editor::typeWhenOpen(const std::string& id, const std::string& value) {
    m_editId = id;
    m_editText = nullptr;  // the field sets it when it is drawn
    m_caret = value.size();
    m_selection = {id, 0, m_caret};
}

bool Editor::eraseSelected() {
    const auto [a, b] = selected();
    if (a == b || !m_editText) return false;
    m_editText->erase(a, b - a);
    moveCaret(a, false);
    return true;
}

void Editor::insertText(const std::string& s) {
    if (!m_editText) return;
    eraseSelected();
    m_caret = std::min(m_caret, m_editText->size());
    m_editText->insert(m_caret, s);
    moveCaret(m_caret + s.size(), false);
    wordsChanged();
    m_host.invalidate();
}

bool Editor::character(std::uint32_t cp) {
    if (m_editId.empty() || !m_editText) return false;
    if (cp >= 0x20 && cp != 0x7F) insertText(utf8(cp));  // control characters come as keys
    return true;
}

// The keys of a field. False: not one of them (Enter, Tab, Escape are for the dialog or the panel).
bool Editor::fieldKey(int vk, unsigned mods) {
    if (m_editId.empty() || !m_editText) return false;
    std::string& t = *m_editText;
    m_caret = std::min(m_caret, t.size());
    const auto [a, b] = selected();
    const bool shift = mods & ModShift, word = mods & ModCtrl, some = a != b;
    const auto back = [&] { return word ? wordBefore(t, m_caret) : before(t, m_caret); };
    const auto on = [&] { return word ? wordAfter(t, m_caret) : after(t, m_caret); };
    switch (vk) {
    case KeyLeft:
    case KeyRight: {
        const bool forward = (vk == KeyRight) != readsFromRight(t);  // the arrow points where the caret goes
        if (some && !shift && !word) moveCaret(forward ? b : a, false);
        else moveCaret(forward ? on() : back(), shift);
        break;
    }
    case KeyHome: moveCaret(0, shift); break;
    case KeyEnd: moveCaret(t.size(), shift); break;
    case KeyBack:
    case KeyDelete:
        if (!eraseSelected()) {
            const std::size_t to = vk == KeyBack ? back() : on();
            const std::size_t from = std::min(to, m_caret);
            t.erase(from, std::max(to, m_caret) - from);
            moveCaret(from, false);
        }
        break;
    case 'A':
        if (!word) return false;
        typeInto(std::string(m_editId), t);
        break;
    case 'C':
    case 'X':
        if (!word) return false;
        if (some && m_editId != "acct:password") {  // a password is not given out
            m_host.copyText(t.substr(a, b - a));
            if (vk == 'X') eraseSelected();
        }
        break;
    case 'V': {
        if (!word) return false;
        std::string s = m_host.clipboardText();
        std::erase(s, '\r');
        while (!s.empty() && s.back() == '\n') s.pop_back();
        for (char& c : s)
            if (static_cast<unsigned char>(c) < 0x20) c = ' ';  // a field is one line
        if (!s.empty()) insertText(s);
        break;
    }
    default: return false;
    }
    m_host.invalidate();
    return true;
}

void Editor::fieldLine(const std::string& id, std::string& value, const Rect& room, const Rect& press, float size, Color colour, bool secret) {
    const bool editing = m_editId == id;
    std::string dots;
    if (secret)
        for (std::size_t i = 0; i < value.size(); i = after(value, i)) dots += "\u2022";
    const std::string& shown = secret ? dots : value;
    // From a byte of the value to one of what is shown, and back.
    const auto toShown = [&value, secret](std::size_t at) { return secret ? 3 * std::size_t(std::count_if(value.begin(), value.begin() + std::ptrdiff_t(at), [](char c) { return !inner(c); })) : at; };

    TextStyle st;
    st.size = size;
    st.color = T(colour);
    st.weight = Weight::Regular;
    if (m_arabic && m_arabicFont && hasArabic(shown)) st.family = Fonts::arabic;
    const bool mirrored = m_c->mirror();
    std::shared_ptr<Letters> letters;
    if (editing || hot(id)) letters = std::make_shared<Letters>(m_c->letters(shown, st));
    const float w = letters ? widthOf(*letters) : 0;
    if (!editing) {
        ownText(shown, room, size, colour);
    } else {
        if (m_editText != &value) m_editText = &value;
        m_caret = std::min(m_caret, value.size());
        if (std::exchange(m_scrolledId, id) != id) m_fieldScroll = 0;
        // Along the field from its own start side, before scrolling.
        const auto along = [&](float x) { return mirrored ? w - x : x; };
        const float caret = along(placeOf(*letters, toShown(m_caret)));
        m_fieldScroll = std::clamp(m_fieldScroll, caret - room.w + 2, std::max(caret, caret - room.w + 2));
        m_fieldScroll = std::clamp(m_fieldScroll, 0.f, std::max(0.f, w + 2 - room.w));
        const float x0 = m_fieldStart = room.x - m_fieldScroll;
        m_c->pushClip({room.x - 1, press.y, room.w + 2, press.h});
        if (const auto [a, b] = selected(); a != b)
            for (const auto& l : *letters)
                if (l.at >= toShown(a) && l.at < toShown(b)) {
                    const std::pair<float, float> side = std::minmax(along(l.first), along(l.second));  // by value: they are temporaries
                    m_c->fillRect({x0 + side.first, room.y - 1, side.second - side.first, room.h + 2}, T(C::accentSoft));
                }
        // In a box of its own width, held at the side it begins on, so it stands where the letters were measured.
        st.align = readsFromRight(shown) != mirrored ? Align::Trailing : Align::Leading;
        if (!shown.empty()) (void)m_c->text(shown, {x0, room.y, w, room.h}, st);
        m_c->fillRect({x0 + caret, room.y, 1, room.h}, T(C::accent));
        m_c->popClip();
    }
    const auto place = [this, letters, mirrored, w, room, value0 = value, secret, scroll = editing ? m_fieldScroll : 0.f](const Mouse& m) {
        if (!letters || letters->empty()) return m_editText ? m_editText->size() : value0.size();
        const float along = m.x - room.x + scroll;
        std::size_t at = byteAt(*letters, mirrored ? w - along : along);
        if (!secret) return at;
        std::size_t byte = 0;
        for (at /= 3; at > 0; --at) byte = after(value0, byte);
        return byte;
    };
    auto& h = hit(press, id, Cursor::IBeam);
    h.down = [this, id, &value, place](const Mouse& m) {
        const bool here = m_editId == id;
        m_editId = id;
        m_editText = &value;
        moveCaret(std::min(place(m), value.size()), here && (m.mods & ModShift));
        startDrag([this, id, &value, place](const Mouse& mm) {
            if (m_editId == id) moveCaret(std::min(place(mm), value.size()), true);
        }, [](const Mouse&) {}, Cursor::IBeam);
    };
    h.dbl = [this, id, &value, place](const Mouse& m) {  // the word under it
        m_editId = id;
        m_editText = &value;
        const std::size_t at = std::min(place(m), value.size());
        std::size_t from = at, to = at;
        while (from > 0 && wordAt(value, before(value, from))) from = before(value, from);
        while (to < value.size() && wordAt(value, to)) to = after(value, to);
        moveCaret(from, false);
        moveCaret(to, true);
    };
}

}  // namespace fd
