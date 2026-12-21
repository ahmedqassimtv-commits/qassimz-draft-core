// FilmDraft Pro 2027 - the Title tool (board TitleEdit): the program's frame with the text layer over it, the
// layer's box and its handles, the four tools and the layer's own settings. The layer is the engine's Text
// generator (fx.generate.text), so the box and the handles move and size the parameters the engine really has:
// position, scale and the text box width. The frame drawn here is the program's own composited frame, so the words
// are the engine's render, not a second drawing of them.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
// The board (TitleEdit, 760 x 560), in card-local px.
constexpr float kPicX = 18, kPicY = 46, kPicW = 724, kPicH = 407.25f;
constexpr float kRowY = 466.25f;  // the timecode, the four tools and the hint
constexpr float kToolX0 = 114.8f, kToolStep = 30, kToolSize = 14;
constexpr float kHandle = 7;  // the board's white handles
const char* kToolIcon[4] = {"select", "type", "rect", "pen"};
const char* kToolName[4] = {"Select", "Type", "Box", "Pen"};

qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }

const Json* paramOf(const Json& node, const char* key) {
    if (!node.isObject() || !node.at("params").isArray()) return nullptr;
    for (const auto& p : node.at("params").asArray())
        if (p.at("key").asString() == key) return &p;
    return nullptr;
}

// The clip's Text generator node (the same test Graphics.cpp makes: a generator clip whose graph holds one).
const Json* textNode(const Json& clipInfo) {
    if (!clipInfo.isObject() || !clipInfo.at("generator").isArray()) return nullptr;
    for (const auto& n : clipInfo.at("generator").asArray())
        if (n.at("type").asString() == "fx.generate.text") return &n;
    return nullptr;
}

double num(const Json& node, const char* key, double fallback) {
    const Json* p = paramOf(node, key);
    return p && p->at("value").isNumber() ? p->at("value").asNumber() : fallback;
}

std::string str(const Json& node, const char* key, const std::string& fallback) {
    const Json* p = paramOf(node, key);
    return p && p->at("value").isString() ? p->at("value").asString() : fallback;
}

// hh:mm:ss:ff, as the monitor's footer and the Text panel print it.
std::string tcOf(double seconds, double fps) {
    const int f = std::max(1, int(std::lround(fps > 0 ? fps : 25)));
    const long long frames = std::llround(std::max(0.0, seconds) * (fps > 0 ? fps : 25));
    char b[64];
    std::snprintf(b, sizeof b, "%02lld:%02lld:%02lld:%02lld", frames / (3600LL * f), frames / (60LL * f) % 60, frames / f % 60,
                  frames % f);
    return b;
}
}  // namespace

// Reads the layer's Text node into m_title (its words, size, position, text box width, scale and look).
void Editor::refreshTitleLayer() {
    m_title = TitleState{};
    if (!m_project || !m_seq || !m_titleClip) return;
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) +
                          "\",\"clip\":\"" + std::to_string(m_titleClip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
    if (!r) return;
    const Json& ci = r.value().at("result");
    const Json* n = textNode(ci);
    if (!n) return;
    m_title.ok = true;
    m_title.node = idOf(n->at("id"));
    m_title.text = str(*n, "text", "");
    m_title.size = num(*n, "size", 54);
    m_title.scale = num(*n, "scale", 1);
    m_title.maxWidth = num(*n, "max_width", 0);
    m_title.lineSpacing = num(*n, "line_spacing", 1.25);
    m_title.weight = int(std::lround(num(*n, "weight", 1)));
    if (const Json* p = paramOf(*n, "position"); p && p->at("value").isArray() && p->at("value").asArray().size() >= 2) {
        m_title.x = p->at("value").asArray()[0].asNumber();
        m_title.y = p->at("value").asArray()[1].asNumber();
    }
}

// Opens the Title tool on a text layer (double-click in the Text panel, or New Layer > Text).
void Editor::openTitleTool(qd_id clip) {
    if (!m_project || !clip) return;
    Dialog d;
    d.kind = "title-edit";
    d.w = 760;
    d.h = 560;
    d.openedAt = std::chrono::steady_clock::now();
    animatingFor(motion::openMs);
    m_titleClip = clip;
    m_titleTool = 1;  // the board's amber pill is behind the Type tool, and its hint is the Type tool's
    refreshTitleLayer();
    m_selected = {clip};
    d.text["text"] = m_title.text;
    m_dialog = d;
    m_editId.clear();
    m_editText = nullptr;
    m_host.invalidate();
}

// The words in the box while they are being typed, and the layer's own words otherwise.
std::string Editor::titleTextNow() const {
    if (m_dialog && m_dialog->kind == "title-edit") {
        const auto it = m_dialog->text.find("text");
        if (it != m_dialog->text.end()) return it->second;
    }
    return m_title.text;
}

void Editor::commitTitleText() {
    if (!m_project || !m_titleClip || !m_title.ok) return;
    const std::string t = titleTextNow();
    if (t == m_title.text) return;
    if (qd_effect_set_string(m_project, m_seq, m_titleClip, m_title.node, "text", t.c_str())) {
        m_title.text = t;
        edited();
    }
}

void Editor::paintTitleEdit(const Rect& card) {
    const float x0 = card.x, y0 = card.y;
    // The card: #111111 behind, #1E1E1E inside it with the board's 1 px amber ring.
    m_c->fillRect(card, T(C::pasteboard));
    m_c->fillRoundRect({x0 + 4, y0 + 4, card.w - 8, card.h - 8}, 4, T(C::panel));
    m_c->strokeRoundRect({x0 + 4, y0 + 4, card.w - 8, card.h - 8}, 4, 1, T(C::accent));

    // Header: "Program: <sequence>" and the panel's menu icon 6 px after the words (the board's 6 px gap).
    const std::string seq = timelineName();
    const std::string prog = "Program: " + (seq.empty() ? std::string("(no sequence)") : seq);
    const float pw = measure(prog, 12);
    text(prog, {x0 + 14, y0 + 12, pw + 2, 14}, 12, C::textStrong);
    m_c->fillRect({x0 + 14, y0 + 30, pw, 1}, T(C::accent));
    icon("menu", {x0 + 20 + pw, y0 + 12.5f, 13, 13}, C::textMuted);

    // The picture: the program's frame at the sequence's aspect, inside the board's 724 x 407.25.
    const Rect pic{x0 + kPicX, y0 + kPicY, kPicW, kPicH};
    m_c->fillRect(pic, T(C::black));
    const double aspect = double(m_seqW) / std::max(1, m_seqH);
    Rect fit = pic;
    if (float(pic.w / aspect) <= pic.h) {
        fit.h = float(pic.w / aspect);
        fit.y = pic.y + (pic.h - fit.h) / 2;
    } else {
        fit.w = float(pic.h * aspect);
        fit.x = pic.x + (pic.w - fit.w) / 2;
    }
    if (m_pb) {
        int w = 0, h = 0;
        if (m_frame.empty() && qd_playback_frame(m_pb, nullptr, 0, &w, &h) >= 0 && w > 0 && h > 0) {
            m_frame.assign(std::size_t(w) * std::size_t(h) * 4, 0);
            m_frameW = w;
            m_frameH = h;
            m_frameIndex = qd_playback_frame(m_pb, m_frame.data(), w * 4, &w, &h);
        }
        if (!m_frame.empty() && m_frameW > 0 && m_frameH > 0)
            m_c->drawImage(m_frame.data(), m_frameW, m_frameH, m_frameW * 4, fit);
    }
    // The board's two guides: the title-safe area (5 % in) and the text box (10 % in).
    const auto guide = [&](float f, Color c) {
        const float gx = fit.w * f, gy = fit.h * f;
        m_c->strokeRect({fit.x + gx, fit.y + gy, fit.w - 2 * gx, fit.h - 2 * gy}, 1, c);
    };
    guide(0.05f, rgba(0xFFFFFF4D));
    guide(0.10f, rgba(0xFFFFFF33));

    // Where the layer's words sit: the engine's position in sequence px, mapped into the picture.
    const float sc = fit.w / float(std::max(1, m_seqW));
    const std::string words = titleTextNow();
    const float size = float(m_title.size * m_title.scale * sc);
    const float wrap = m_title.maxWidth > 0 ? float(m_title.maxWidth * sc) : fit.w * 0.8f;
    std::vector<std::string> lines;
    {
        std::string line;
        std::size_t i = 0;
        while (i <= words.size()) {
            const std::size_t nl = words.find('\n', i);
            const std::string para = words.substr(i, nl == std::string::npos ? std::string::npos : nl - i);
            std::string cur;
            std::size_t w0 = 0;
            while (w0 <= para.size()) {
                const std::size_t sp = para.find(' ', w0);
                const std::string word = para.substr(w0, sp == std::string::npos ? std::string::npos : sp - w0);
                const std::string tryLine = cur.empty() ? word : cur + " " + word;
                if (!cur.empty() && size > 0 && measure(tryLine, size) > wrap) {
                    lines.push_back(cur);
                    cur = word;
                } else {
                    cur = tryLine;
                }
                if (sp == std::string::npos) break;
                w0 = sp + 1;
            }
            lines.push_back(cur);
            if (nl == std::string::npos) break;
            i = nl + 1;
        }
    }
    float blockW = 0;
    for (const auto& l : lines) blockW = std::max(blockW, measure(l, size));
    const float lineH = size * float(m_title.lineSpacing);
    const float blockH = std::max(lineH, lineH * float(lines.size()));
    const float cx = fit.x + float(m_title.x) * sc, cy = fit.y + float(m_title.y) * sc;
    // 4 px of air around the words, so the handles sit beside them instead of on top of them.
    constexpr float kAir = 4;
    const Rect block{cx - blockW / 2 - kAir, cy - blockH / 2 - kAir, blockW + 2 * kAir, blockH + 2 * kAir};
    m_titleBlock = block;
    m_titleScale = sc;

    // The box and its eight handles, as on the board: white 7 x 7 squares on the box's corners and mid edges.
    m_c->strokeRect(block, 1, rgba(0xFFFFFFCC));
    const float hx[3] = {block.x, block.x + block.w / 2, block.right()};
    const float hy[3] = {block.y, block.y + block.h / 2, block.bottom()};
    static const char* kHandleId[9] = {"tl", "tc", "tr", "ml", "mr", "bl", "bc", "br", ""};
    int hi = 0;
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            const bool mid = row == 1 && col == 1;
            if (!mid) {
                const Rect hr{hx[col] - kHandle / 2, hy[row] - kHandle / 2, kHandle, kHandle};
                m_c->fillRect(hr, T(C::white));
                // A corner scales the words; the left and right edges set the text box width. The top and bottom
                // edges would set a box height, which the engine's Text node does not have, so they say so.
                const std::string id = std::string("te:h:") + kHandleId[hi];
                auto& h = hit(hr, id);
                if (row == 1) {
                    h.cursor = Cursor::SizeWE;
                    h.down = [this](const Mouse& m) { startTitleResize(m, true); };
                } else if (col == 1) {
                    h.cursor = Cursor::SizeNS;
                    h.tip = "Box height";
                    h.tipWhy = "the engine's Text node has no box height: its words wrap to the text box width and its "
                               "height follows the lines";
                } else {
                    h.cursor = Cursor::SizeNS;
                    h.down = [this](const Mouse& m) { startTitleResize(m, false); };
                }
            }
            ++hi;
        }
    }

    // The box itself: drag to move the words, double-click to type them.
    auto& body = hit(block, "te:box", Cursor::Move);
    body.down = [this](const Mouse& m) { startTitleMove(m); };
    body.dbl = [this](const Mouse&) {
        m_editId = "te:text";
        m_editText = &m_dialog->text["text"];
        m_caret = m_editText->size();
        m_host.invalidate();
    };
    if (m_titleTool == 1) {  // the Type tool: click into the box and type
        body.down = [this](const Mouse& m) {
            m_editId = "te:text";
            m_editText = &m_dialog->text["text"];
            if (m_caret > m_editText->size()) m_caret = m_editText->size();
            startTitleMove(m);
        };
    }

    // The picture takes a drag with the Type or Box tool: it makes the text box there.
    auto& frame = hit(fit, "te:pic");
    frame.down = [this, fit](const Mouse& m) {
        if (m_titleTool != 1 && m_titleTool != 2) return;
        const float sc0 = fit.w / float(std::max(1, m_seqW));
        const double sx = (m.x - fit.x) / sc0, sy = (m.y - fit.y) / sc0;
        m_titleDrag = {m.x, m.y, sx, sy, m_title.maxWidth, sc0};
        startDrag(
            [this, fit](const Mouse& mm) {
                const float s = fit.w / float(std::max(1, m_seqW));
                const double x1 = (mm.x - fit.x) / s, y1 = (mm.y - fit.y) / s;
                setTitleBox(std::min(m_titleDrag.x, x1), std::min(m_titleDrag.y, y1), std::abs(x1 - m_titleDrag.x),
                            std::abs(y1 - m_titleDrag.y));
            },
            [this](const Mouse&) { edited(); }, Cursor::IBeam);
    };

    // Footer row: the timecode, the four tools (the active one on the board's amber pill), and the tool's hint.
    text(tcOf(m_position, m_fps), {x0 + 18, y0 + kRowY, 90, 14}, 12, C::accent, 400, 0, true);
    for (int i = 0; i < 4; ++i) {
        const float tx = x0 + kToolX0 + kToolStep * float(i);
        const Rect ir{tx, y0 + kRowY, kToolSize, kToolSize};
        const bool on = m_titleTool == i;
        if (on) m_c->fillRoundRect({tx - 6, y0 + kRowY - 5, 26, 24}, 4, T(C::accent));
        const bool usable = i != 3;  // the Pen has no engine behind it: the engine has no shape or path generator
        icon(kToolIcon[i], ir, usable ? (on ? C::onAccent : C::text) : C::textOff);
        auto& h = hit({tx - 6, y0 + kRowY - 5, 26, 24}, std::string("te:tool:") + std::to_string(i));
        h.tip = std::string(kToolName[i]) + " tool";
        if (usable) {
            h.down = [this, i](const Mouse&) {
                m_titleTool = i;
                m_host.invalidate();
            };
        } else {
            h.tipWhy = "the engine has no shape or path generator, so this tool would draw nothing";
        }
    }
    // The hint: the board's own sentence for the Type tool (the tool the board shows selected). The other tools say
    // their name only, because the board does not draw their sentence.
    std::string hint;
    if (m_titleTool == 1) hint = "Type tool · click to type, drag to make a paragraph box";
    else hint = std::string(kToolName[m_titleTool]) + " tool";
    const float hw = measure(hint, 11.5f);
    text(hint, {x0 + card.w - 18 - hw, y0 + kRowY, hw + 2, 14}, 11.5f, C::textMuted);

    // Escape closes; the box's words commit on Enter (acceptDialog) or when the tool closes.
    if (m_dialog && m_dialog->text.count("text") == 0) m_dialog->text["text"] = m_title.text;
}

void Editor::startTitleMove(const Mouse& m) {
    if (!m_title.ok) return;
    m_titleDrag = {m.x, m.y, m_title.x, m_title.y, m_title.maxWidth, m_titleScale};
    const double x0 = m_title.x, y0 = m_title.y;
    startDrag(
        [this, x0, y0](const Mouse& mm) {
            const float sc = m_titleScale > 0 ? m_titleScale : 1;
            setTitlePosition(x0 + (mm.x - m_titleDrag.mx) / sc, y0 + (mm.y - m_titleDrag.my) / sc);
        },
        [this](const Mouse&) { edited(); }, Cursor::Move);
}

void Editor::startTitleResize(const Mouse& m, bool width) {
    if (!m_title.ok) return;
    m_titleDrag = {m.x, m.y, m_title.x, m_title.y, m_title.maxWidth, m_titleScale};
    const double w0 = m_title.maxWidth, s0 = m_title.scale;
    const double cx = m_title.x, cy = m_title.y;
    const double r0 = std::hypot(double(m.x) - cx * m_titleScale, double(m.y) - cy * m_titleScale);
    startDrag(
        [this, width, w0, s0, cx, cy, r0](const Mouse& mm) {
            const float sc = m_titleScale > 0 ? m_titleScale : 1;
            if (width) {  // the text box grows about the layer's position, which is the box's centre
                setTitleWidth(std::abs(double(mm.x) - cx * sc) / sc * 2);
                return;
            }
            const double r = std::hypot(double(mm.x) - cx * sc, double(mm.y) - cy * sc);
            if (r0 > 0.5) setTitleScale(std::clamp(s0 * (r / r0), 0.05, 10.0));
        },
        [this](const Mouse&) { edited(); }, width ? Cursor::SizeWE : Cursor::SizeNS);
}

// The box's left/top/width/height in sequence px: position is the box's centre, and the width is the text box.
void Editor::setTitleBox(double left, double top, double width, double height) {
    if (!m_project || !m_title.ok) return;
    double pos[2] = {left + width / 2, top + height / 2};
    if (qd_effect_set(m_project, m_seq, m_titleClip, m_title.node, "position", pos, 2, -1)) {
        m_title.x = pos[0];
        m_title.y = pos[1];
    }
    if (width > 1) {
        double w = width;
        if (qd_effect_set(m_project, m_seq, m_titleClip, m_title.node, "max_width", &w, 1, -1)) m_title.maxWidth = w;
    }
    m_host.invalidate();
}

std::string Editor::titleDumpForTests() const {
    if (!m_project || !m_titleClip) return "(no clip)";
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) +
                          "\",\"clip\":\"" + std::to_string(m_titleClip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    return qd_bridge_call(m_project, q.c_str(), "project.read");
}

// A Text parameter as the engine reports it (position.x / position.y, max_width, scale, size), or -1.
double Editor::titleNumForTests(const char* key) const {
    if (!m_project || !m_titleClip) return -1;
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) +
                          "\",\"clip\":\"" + std::to_string(m_titleClip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
    if (!r) return -1;
    const Json* n = textNode(r.value().at("result"));
    if (!n) return -1;
    const std::string k = key;
    if (k == "position.x" || k == "position.y") {
        const Json* p = paramOf(*n, "position");
        if (!p || !p->at("value").isArray() || p->at("value").asArray().size() < 2) return -1;
        return p->at("value").asArray()[k == "position.x" ? 0 : 1].asNumber();
    }
    return num(*n, key, -1);
}

void Editor::setTitleWidth(double width) {
    if (!m_project || !m_title.ok || width <= 1) return;
    double w = width;
    if (qd_effect_set(m_project, m_seq, m_titleClip, m_title.node, "max_width", &w, 1, -1)) {
        m_title.maxWidth = w;
        m_host.invalidate();
    }
}

void Editor::setTitlePosition(double x, double y) {
    if (!m_project || !m_title.ok) return;
    double pos[2] = {x, y};
    if (qd_effect_set(m_project, m_seq, m_titleClip, m_title.node, "position", pos, 2, -1)) {
        m_title.x = x;
        m_title.y = y;
        m_host.invalidate();
    }
}

void Editor::setTitleScale(double s) {
    if (!m_project || !m_title.ok) return;
    double v = s;
    if (qd_effect_set(m_project, m_seq, m_titleClip, m_title.node, "scale", &v, 1, -1)) {
        m_title.scale = v;
        m_host.invalidate();
    }
}

}  // namespace fd
