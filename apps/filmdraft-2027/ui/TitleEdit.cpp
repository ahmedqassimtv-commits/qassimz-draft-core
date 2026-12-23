// FilmDraft Pro 2027 - the Title tool (board TitleEdit): the program's frame with the title over it, the title's box
// and its handles, the four tools and the title's own settings.
//
// A title is one graphic of four nodes in one generator clip's graph, chained so each draws over the one before it:
// the dark plate, the amber bar, the role line and the name. That is the board's own lower third, and it is the shape
// the engine can draw today: the Text node styles one line, so the name's 22 px white and the role's 13 px amber are
// two nodes rather than two styles in one. The four move and scale as one object.
//
// The frame drawn here is the program's own composited frame, so the words on it are the engine's render.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Editor.h"
#include "Style.h"

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
// The board (TitleEdit, 760 x 560), in card-local px: the picture, the tool row, and the sample title's own numbers.
constexpr float kPicX = 18, kPicY = 46, kPicW = 724, kPicH = 407.25f;
constexpr float kRowY = 466.25f;  // the timecode, the four tools and the hint
constexpr float kToolX0 = 114.8f, kToolStep = 30, kToolSize = 14;
constexpr float kHandle = 7;  // the board's white handles
const char* kToolIcon[4] = {"select", "type", "rect", "pen"};
const char* kToolName[4] = {"Select", "Type", "Box", "Pen"};

// The board's sample title, in card px: the plate, the amber bar, the name and the role.
constexpr float kPlateX = 110.88f, kPlateY = 339.22f, kPlateW = 151.36f, kPlateH = 54;
constexpr float kBarX = 98.14f, kBarY = 339.22f, kBarW = 19.46f, kBarH = 54;
constexpr float kNameX = 122.88f, kNameY = 345.22f, kNameH = 27, kNameSize = 22;
constexpr float kRoleX = 122.88f, kRoleY = 372.22f, kRoleH = 15, kRoleSize = 13;

qd_id idOf(const Json& j) { return j.isString() ? std::strtoull(j.asString().c_str(), nullptr, 10) : qd_id(j.asNumber()); }

const Json* paramOf(const Json& node, const char* key) {
    if (!node.isObject() || !node.at("params").isArray()) return nullptr;
    for (const auto& p : node.at("params").asArray())
        if (p.at("key").asString() == key) return &p;
    return nullptr;
}

const Json* nodeOf(const Json& clipInfo, const char* type) {
    if (!clipInfo.isObject() || !clipInfo.at("generator").isArray()) return nullptr;
    for (const auto& n : clipInfo.at("generator").asArray())
        if (n.at("type").asString() == type) return &n;
    return nullptr;
}

double num(const Json& node, const char* key, double fallback) {
    const Json* p = paramOf(node, key);
    return p && p->at("value").isNumber() ? p->at("value").asNumber() : fallback;
}

// The plate a name and a role need, never narrower than `least`: the lines by their letters at Barlow's average
// width (SemiBold, and Regular a little narrower), and the board's 12 px of its 22 px name on both sides.
double titlePlateWidth(double least, const std::string& name, double nameSize, const std::string& role, double roleSize) {
    const auto wide = [](const std::string& s, double size) {
        return double(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; })) * size * 0.525;
    };
    return std::max(least, std::max(wide(name, nameSize), wide(role, roleSize) * 0.88) + 2 * 12.0 / 22.0 * nameSize);
}

std::string str(const Json& node, const char* key, const std::string& fallback) {
    const Json* p = paramOf(node, key);
    return p && p->at("value").isString() ? p->at("value").asString() : fallback;
}

std::pair<double, double> vec(const Json& node, const char* key, std::pair<double, double> fallback) {
    const Json* p = paramOf(node, key);
    if (!p || !p->at("value").isArray() || p->at("value").asArray().size() < 2) return fallback;
    return {p->at("value").asArray()[0].asNumber(), p->at("value").asArray()[1].asNumber()};
}

// A number as a graph parameter: the animated property's own object, never a bare number (a bare one is not read).
Json animatedNum(double v) {
    Json o = Json::object();
    o["value"] = Json(v);
    return o;
}
// The board's colours are sRGB ("#F0A34A"); the engine's colour parameters are linear, so a board colour is
// converted before it is written - passing the sRGB numbers straight through drew the amber bar and the plate
// washed out, which is what the first picture of this screen showed.
double srgbToLinear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }

Json animatedValue(Json v) {
    Json o = Json::object();
    o["value"] = std::move(v);
    return o;
}
Json animatedVec(double x, double y) {
    Json a = Json::array();
    a.push(x);
    a.push(y);
    return animatedValue(std::move(a));
}
Json animatedColor(double r, double g, double b, double a) {
    Json c = Json::array();
    c.push(r);
    c.push(g);
    c.push(b);
    c.push(a);
    return animatedValue(std::move(c));
}

// hh:mm:ss:ff, as the monitor's footer prints it.
std::string tcOf(double seconds, double fps) {
    const int f = std::max(1, int(std::lround(fps > 0 ? fps : 25)));
    const long long frames = std::llround(std::max(0.0, seconds) * (fps > 0 ? fps : 25));
    char b[64];
    std::snprintf(b, sizeof b, "%02lld:%02lld:%02lld:%02lld", frames / (3600LL * f), frames / (60LL * f) % 60, frames / f % 60,
                  frames % f);
    return b;
}
}  // namespace

// The board's sample lower third as one graphic: plate, bar, role and name, chained bottom to top. Everything is
// placed from the board's own card px, mapped into the sequence's frame, so a title starts where the board shows one.
qd_id Editor::addTitleGraphic(const std::string& name, const std::string& role) {
    if (!m_project || !m_seq) return 0;
    int w = 1920, h = 1080;
    std::tie(w, h) = sequenceSize();
    if (w <= 0 || h <= 0) {
        w = 1920;
        h = 1080;
    }
    const auto fx = [w](float cardX) { return (double(cardX) - kPicX) / kPicW * double(w); };
    const auto fy = [h](float cardY) { return (double(cardY) - kPicY) / kPicH * double(h); };
    const auto fs = [w](float cardPx) { return double(cardPx) / kPicW * double(w); };

    const double nameSize = fs(kNameSize), roleSize = fs(kRoleSize);
    const double plateX = fx(kPlateX), plateY = fy(kPlateY), plateH = fs(kPlateH);
    const double barX = fx(kBarX), barY = fy(kBarY), barW = fs(kBarW), barH = fs(kBarH);
    // A text node is placed by its middle, and the board's two lines are centred in the plate, so both are placed on
    // the plate's centre. A longer line than the board's takes a wider plate instead of running over its edges.
    const double plateW = titlePlateWidth(fs(kPlateW), name, nameSize, role, roleSize);
    const double lineCx = plateX + plateW / 2.0;
    const double nameCy = fy(kNameY) + fs(kNameH) / 2.0, roleCy = fy(kRoleY) + fs(kRoleH) / 2.0;

    // The four nodes. The name is first in the array on purpose: the Text panel lists a graphic by the first Text
    // node it holds, and a title is listed by its name, not by its role line.
    const auto node = [](const char* type, const char* id, Json params) {
        Json n = Json::object();
        n["type"] = type;
        n["id"] = id;
        n["params"] = std::move(params);
        return n;
    };
    Json nameParams = Json::object();
    nameParams["text"] = name;
    nameParams["size"] = animatedNum(nameSize);
    nameParams["weight"] = animatedNum(3);  // SemiBold, as the board's 600
    nameParams["fill"] = animatedColor(1, 1, 1, 1);
    nameParams["align"] = animatedNum(0);      // centred, as the board's two lines are in the plate
    nameParams["direction"] = animatedNum(0);  // as its own first letter reads: an Arabic name is written from the right
    nameParams["font"] = std::string("Barlow");  // the board's; without one the engine takes its own default
    nameParams["position"] = animatedVec(lineCx, nameCy);
    nameParams["max_width"] = animatedNum(plateW * 1.2);

    Json plateParams = Json::object();
    plateParams["position"] = animatedVec(plateX, plateY);
    plateParams["size"] = animatedVec(plateW, plateH);
    plateParams["color"] = animatedColor(srgbToLinear(0x1C / 255.0), srgbToLinear(0x12 / 255.0),
                                         srgbToLinear(0x06 / 255.0), 0.70);  // the board's #1C1206B3

    Json barParams = Json::object();
    barParams["position"] = animatedVec(barX, barY);
    barParams["size"] = animatedVec(barW, barH);
    barParams["color"] = animatedColor(srgbToLinear(0xF0 / 255.0), srgbToLinear(0xA3 / 255.0),
                                        srgbToLinear(0x4A / 255.0), 1.0);  // the board's #F0A34A

    Json roleParams = Json::object();
    roleParams["text"] = role;
    roleParams["size"] = animatedNum(roleSize);
    roleParams["weight"] = animatedNum(1);
    roleParams["fill"] = animatedColor(srgbToLinear(0xF0 / 255.0), srgbToLinear(0xA3 / 255.0),
                                        srgbToLinear(0x4A / 255.0), 1.0);  // the board's #F0A34A
    roleParams["align"] = animatedNum(0);
    roleParams["direction"] = animatedNum(0);
    roleParams["font"] = std::string("Barlow");
    roleParams["position"] = animatedVec(lineCx, roleCy);
    roleParams["max_width"] = animatedNum(plateW * 1.2);

    // The engine keeps a graph's nodes by id, so the ids carry the order the panel and the render read them in: the
    // name is 1 (the Text panel lists a graphic by the first Text node it holds, and a title is listed by its name),
    // and the chain runs plate 2 -> bar 3 -> role 4 -> name 1, so the name is drawn last, over the other three.
    Json nodes = Json::array();
    nodes.push(node("fx.generate.text", "1", std::move(nameParams)));
    nodes.push(node("shape.rect", "2", std::move(plateParams)));
    nodes.push(node("shape.rect", "3", std::move(barParams)));
    nodes.push(node("fx.generate.text", "4", std::move(roleParams)));

    Json graph = Json::object();
    graph["nodes"] = std::move(nodes);
    Json conns = Json::array();
    for (const auto& [from, to] : {std::pair<const char*, const char*>{"2", "3"}, {"3", "4"}, {"4", "1"}}) {
        Json c = Json::object();
        c["from"] = from;
        c["to"] = to;
        c["input"] = 0;
        conns.push(std::move(c));
    }
    graph["connections"] = std::move(conns);
    graph["output"] = "1";  // the name, the last node of the chain
    qd_id track = 0;
    for (std::size_t i = 0; i < m_tracks.size(); ++i) {
        if (!m_tracks[i].video || m_tracks[i].locked) continue;
        const bool busy = std::any_of(m_clips.begin(), m_clips.end(), [&](const ClipView& c) {
            return c.track == i && c.start < m_position + 5.0 && c.start + c.duration > m_position;
        });
        if (!busy) track = m_tracks[i].id;
    }
    if (!track) track = qd_track_add(m_project, m_seq, QD_TRACK_VIDEO);
    if (!track) return 0;
    m_titleTrack = track;
    const qd_id clip = qd_clip_add_generator(m_project, m_seq, track, graph.dump().c_str(), m_position, 5.0, "Title");
    if (!clip) {
        m_host.ask("Title", std::string("The title was not added:\n") + qd_last_error(), 1);
        return 0;
    }
    m_selected = {clip};
    edited();
    return clip;
}

// Reads the graphic's four nodes into m_title.
void Editor::refreshTitleLayer() {
    m_title = TitleState{};
    if (!m_project || !m_seq || !m_titleClip) return;
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) +
                          "\",\"clip\":\"" + std::to_string(m_titleClip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
    if (!r) return;
    const Json& ci = r.value().at("result");
    if (!ci.isObject() || !ci.at("generator").isArray()) return;
    struct Line {
        qd_id id = 0;
        double x = 0, y = 0, size = 0, width = 0;
        std::string text;
    };
    std::vector<Line> lines;
    for (const auto& n : ci.at("generator").asArray()) {
        const std::string type = n.at("type").asString();
        const qd_id id = idOf(n.at("id"));
        if (type == "shape.rect") {
            const auto pos = vec(n, "position", {0, 0});
            const auto size = vec(n, "size", {0, 0});
            const bool isBar = m_title.bar != 0 ? id == m_title.bar : (m_title.plate != 0);
            if (!isBar && m_title.plate == 0) {
                m_title.plate = id;
                m_title.plateX = pos.first;
                m_title.plateY = pos.second;
                m_title.plateW = size.first;
                m_title.plateH = size.second;
            } else {
                m_title.bar = id;
                m_title.barX = pos.first;
                m_title.barY = pos.second;
                m_title.barW = size.first;
                m_title.barH = size.second;
            }
        } else if (type == "fx.generate.text") {
            const auto pos = vec(n, "position", {0, 0});
            lines.push_back({id, pos.first, pos.second, num(n, "size", 0), num(n, "max_width", 0), str(n, "text", "")});
        }
    }
    // The larger line is the name and the smaller one the role: a title is set that way, and it is what tells the two
    // apart without depending on the order the engine happens to list them in.
    if (lines.size() >= 2 && lines[1].size > lines[0].size) std::swap(lines[0], lines[1]);
    if (!lines.empty()) {
        m_title.name = lines[0].id;
        m_title.nameX = lines[0].x;
        m_title.nameY = lines[0].y;
        m_title.nameSize = lines[0].size;
        m_title.nameW = lines[0].width;
        m_title.nameText = lines[0].text;
    }
    if (lines.size() >= 2) {
        m_title.role = lines[1].id;
        m_title.roleX = lines[1].x;
        m_title.roleY = lines[1].y;
        m_title.roleSize = lines[1].size;
        m_title.roleW = lines[1].width;
        m_title.roleText = lines[1].text;
    }
    m_title.ok = m_title.name != 0 && m_title.plate != 0;
}

// Opens the Title tool on a title graphic.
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
    d.text["text"] = m_title.nameText;
    d.text["role"] = m_title.roleText;
    m_dialog = d;
    m_editId.clear();
    m_editText = nullptr;
    m_host.invalidate();
}

// The words in the box while they are being typed, and the graphic's own words otherwise.
std::string Editor::titleTextNow() const {
    if (m_dialog && m_dialog->kind == "title-edit") {
        const auto it = m_dialog->text.find("text");
        if (it != m_dialog->text.end()) return it->second;
    }
    return m_title.nameText;
}

std::string Editor::titleRoleNow() const {
    if (m_dialog && m_dialog->kind == "title-edit") {
        const auto it = m_dialog->text.find("role");
        if (it != m_dialog->text.end()) return it->second;
    }
    return m_title.roleText;
}

void Editor::commitTitleText() {
    if (!m_project || !m_titleClip || !m_title.ok) return;
    const std::string n = titleTextNow(), r = titleRoleNow();
    bool changed = false;
    if (n != m_title.nameText &&
        qd_effect_set_string(m_project, m_seq, m_titleClip, m_title.name, "text", n.c_str())) {
        m_title.nameText = n;
        changed = true;
    }
    if (m_title.role && r != m_title.roleText &&
        qd_effect_set_string(m_project, m_seq, m_titleClip, m_title.role, "text", r.c_str())) {
        m_title.roleText = r;
        changed = true;
    }
    // The plate grows with a line it can no longer hold, and both lines stay in its middle.
    const double wide = titlePlateWidth(m_title.plateW, m_title.nameText, m_title.nameSize, m_title.roleText, m_title.roleSize);
    if (changed && m_title.plate && wide > m_title.plateW + 0.5) {
        const double by = (wide - m_title.plateW) / 2;
        const double size[2] = {wide, m_title.plateH};
        const double namePos[2] = {m_title.nameX + by, m_title.nameY}, rolePos[2] = {m_title.roleX + by, m_title.roleY};
        qd_effect_set(m_project, m_seq, m_titleClip, m_title.plate, "size", size, 2, -1);
        qd_effect_set(m_project, m_seq, m_titleClip, m_title.name, "position", namePos, 2, -1);
        if (m_title.role) qd_effect_set(m_project, m_seq, m_titleClip, m_title.role, "position", rolePos, 2, -1);
        setTitleWidth(wide * 1.2);
        refreshTitleLayer();
    }
    if (changed) edited();
}

// The graphic's box in card px: the union of the plate and the bar.
Rect Editor::titleGroupBox(const Rect& picture) const {
    const float sc = picture.w / float(std::max(1, m_seqW));
    const float x0 = picture.x + float(std::min(m_title.plateX, m_title.bar ? m_title.barX : m_title.plateX)) * sc;
    const float y0 = picture.y + float(std::min(m_title.plateY, m_title.bar ? m_title.barY : m_title.plateY)) * sc;
    const float x1 = picture.x + float(std::max(m_title.plateX + m_title.plateW,
                                                m_title.bar ? m_title.barX + m_title.barW : m_title.plateX + m_title.plateW)) * sc;
    const float y1 = picture.y + float(std::max(m_title.plateY + m_title.plateH,
                                                m_title.bar ? m_title.barY + m_title.barH : m_title.plateY + m_title.plateH)) * sc;
    return {x0, y0, x1 - x0, y1 - y0};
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

    // The graphic's box: the plate and the bar, in preview px. The words inside it are the engine's own render, so
    // nothing is drawn over them.
    m_titleScale = fit.w / float(std::max(1, m_seqW));
    const Rect block = m_title.ok ? titleGroupBox(fit) : Rect{};
    m_titleBlock = block;
    if (m_title.ok && block.w > 1) {
        m_c->strokeRect(block, 1, rgba(0xFFFFFFCC));
        // The eight handles: a corner scales the whole graphic about its centre, the left and right edges set the
        // text box width of both lines, and the top and bottom edges have nothing to write.
        const float hx[3] = {block.x, block.x + block.w / 2, block.right()};
        const float hy[3] = {block.y, block.y + block.h / 2, block.bottom()};
        static const char* kHandleId[9] = {"tl", "tc", "tr", "ml", "mr", "bl", "bc", "br", ""};
        int hi = 0;
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                const bool middle = row == 1 && col == 1;
                if (!middle) {
                    const Rect hr{hx[col] - kHandle / 2, hy[row] - kHandle / 2, kHandle, kHandle};
                    m_c->fillRect(hr, T(C::white));
                    auto& h = hit(hr, std::string("te:h:") + kHandleId[hi]);
                    if (row == 1) {
                        h.cursor = Cursor::SizeWE;
                        h.down = [this](const Mouse& m) { startTitleResize(m, true); };
                    } else if (col == 1) {
                        h.cursor = Cursor::SizeNS;
                        h.tip = "Box height";
                        h.tipWhy = "a title's height follows its two lines; the engine's Text node has no box height to "
                                   "set, so this handle has nothing to write";
                    } else {
                        h.cursor = Cursor::SizeNS;
                        h.down = [this](const Mouse& m) { startTitleResize(m, false); };
                    }
                }
                ++hi;
            }
        }
        // The box: drag to move the whole graphic, double-click a line to type it (the name above, the role below).
        auto& body = hit(block, "te:box", Cursor::Move);
        const Rect upper{block.x, block.y, block.w, block.h / 2};
        body.down = [this](const Mouse& m) { startTitleMove(m); };
        body.dbl = [this, upper](const Mouse& m) {
            const bool nameLine = m.y <= upper.bottom();
            m_editId = nameLine ? "te:text" : "te:role";
            m_editText = nameLine ? &m_dialog->text["text"] : &m_dialog->text["role"];
            m_caret = m_editText->size();
            m_host.invalidate();
        };
    }

    // Footer row: the timecode, the four tools (the active one on the board's amber pill), and the tool's hint.
    text(tcOf(m_position, m_fps), {x0 + 18, y0 + kRowY, 90, 14}, 12, C::accent, 400, 0, true);
    for (int i = 0; i < 4; ++i) {
        const float tx = x0 + kToolX0 + kToolStep * float(i);
        const Rect ir{tx, y0 + kRowY, kToolSize, kToolSize};
        const bool on = m_titleTool == i;
        if (on) m_c->fillRoundRect({tx - 6, y0 + kRowY - 5, 26, 24}, 4, T(C::accent));
        const bool usable = i != 3;  // the Pen has no engine behind it: the engine has no path or brush node
        icon(kToolIcon[i], ir, usable ? (on ? C::onAccent : C::text) : C::textOff);
        auto& h = hit({tx - 6, y0 + kRowY - 5, 26, 24}, std::string("te:tool:") + std::to_string(i));
        h.tip = std::string(kToolName[i]) + " tool";
        if (usable) {
            h.down = [this, i](const Mouse&) {
                m_titleTool = i;
                m_host.invalidate();
            };
        } else {
            h.tipWhy = "the engine has no path or brush node, so this tool would draw nothing";
        }
    }
    // The hint: the board's own sentence for the Type tool (the tool the board shows selected). The other tools say
    // their name only, because the board does not draw their sentence.
    const std::string hint = m_titleTool == 1 ? std::string("Type tool · click to type, drag to make a paragraph box")
                                              : std::string(kToolName[m_titleTool]) + " tool";
    const float hw = measure(hint, 11.5f);
    text(hint, {x0 + card.w - 18 - hw, y0 + kRowY, hw + 2, 14}, 11.5f, C::textMuted);

    if (m_dialog && m_dialog->text.count("text") == 0) m_dialog->text["text"] = m_title.nameText;
}

void Editor::startTitleMove(const Mouse& m) {
    if (!m_title.ok) return;
    m_titleDrag = {m.x, m.y, 0, 0, 0, m_titleScale};
    const TitleState before = m_title;
    startDrag(
        [this, before](const Mouse& mm) {
            const float sc = m_titleScale > 0 ? m_titleScale : 1;
            const double dx = (mm.x - m_titleDrag.mx) / sc, dy = (mm.y - m_titleDrag.my) / sc;
            moveTitleGroup(before, dx, dy);
        },
        [this](const Mouse&) { edited(); }, Cursor::Move);
}

void Editor::startTitleResize(const Mouse& m, bool width) {
    if (!m_title.ok) return;
    m_titleDrag = {m.x, m.y, 0, 0, 0, m_titleScale};
    const TitleState before = m_title;
    const double cx = before.plateX + before.plateW / 2, cy = before.plateY + before.plateH / 2;
    const double r0 = std::hypot((double(m.x) - (before.plateX) * m_titleScale), (double(m.y) - (before.plateY) * m_titleScale));
    startDrag(
        [this, before, width, cx, cy, r0](const Mouse& mm) {
            const float sc = m_titleScale > 0 ? m_titleScale : 1;
            if (width) {
                setTitleWidth(std::abs(double(mm.x) - (before.plateX) * sc) / sc * 2);
                return;
            }
            const double r = std::hypot(double(mm.x) - before.plateX * sc, double(mm.y) - before.plateY * sc);
            if (r0 > 0.5) scaleTitleGroup(before, cx, cy, std::clamp(r / r0, 0.05, 20.0));
        },
        [this](const Mouse&) { edited(); }, width ? Cursor::SizeWE : Cursor::SizeNS);
}

// Every node of the graphic moves by the same amount, so its parts keep their spacing.
void Editor::moveTitleGroup(const TitleState& from, double dx, double dy) {
    if (!m_project || !m_titleClip) return;
    const auto move = [&](qd_id node, double x, double y) {
        if (!node) return;
        double pos[2] = {x + dx, y + dy};
        qd_effect_set(m_project, m_seq, m_titleClip, node, "position", pos, 2, -1);
    };
    move(from.plate, from.plateX, from.plateY);
    move(from.bar, from.barX, from.barY);
    move(from.name, from.nameX, from.nameY);
    move(from.role, from.roleX, from.roleY);
    refreshTitleLayer();
    m_host.invalidate();
}

// Every part scales about the graphic's centre: positions move away from the centre, sizes grow by the same ratio.
void Editor::scaleTitleGroup(const TitleState& from, double cx, double cy, double k) {
    if (!m_project || !m_titleClip) return;
    const auto place = [&](qd_id node, double x, double y) {
        if (!node) return;
        double pos[2] = {cx + (x - cx) * k, cy + (y - cy) * k};
        qd_effect_set(m_project, m_seq, m_titleClip, node, "position", pos, 2, -1);
    };
    const auto resize = [&](qd_id node, double w, double h) {
        if (!node) return;
        double s[2] = {w * k, h * k};
        qd_effect_set(m_project, m_seq, m_titleClip, node, "size", s, 2, -1);
    };
    const auto setSize = [&](qd_id node, double v) {
        if (!node) return;
        double s = v * k;
        qd_effect_set(m_project, m_seq, m_titleClip, node, "size", &s, 1, -1);
    };
    place(from.plate, from.plateX, from.plateY);
    resize(from.plate, from.plateW, from.plateH);
    place(from.bar, from.barX, from.barY);
    resize(from.bar, from.barW, from.barH);
    place(from.name, from.nameX, from.nameY);
    setSize(from.name, from.nameSize);
    place(from.role, from.roleX, from.roleY);
    setSize(from.role, from.roleSize);
    refreshTitleLayer();
    m_host.invalidate();
}

void Editor::setTitleWidth(double width) {
    if (!m_project || !m_title.ok || width <= 1) return;
    double w = width;
    if (m_title.name && qd_effect_set(m_project, m_seq, m_titleClip, m_title.name, "max_width", &w, 1, -1))
        m_title.nameW = w;
    if (m_title.role) qd_effect_set(m_project, m_seq, m_titleClip, m_title.role, "max_width", &w, 1, -1);
    m_host.invalidate();
}

std::string Editor::titleDumpForTests() const {
    if (!m_project || !m_titleClip) return "(no clip)";
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) +
                          "\",\"clip\":\"" + std::to_string(m_titleClip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    return qd_bridge_call(m_project, q.c_str(), "project.read");
}

// A parameter of one of the graphic's nodes, as the engine reports it, or -1.
double Editor::titleNumForTests(const char* key) const {
    if (!m_project || !m_titleClip) return -1;
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) +
                          "\",\"clip\":\"" + std::to_string(m_titleClip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
    if (!r) return -1;
    const Json* n = nodeOf(r.value().at("result"), "fx.generate.text");
    if (!n) return -1;
    const std::string k = key;
    if (k == "position.x" || k == "position.y") {
        const auto p = vec(*n, "position", {-1, -1});
        return k == "position.x" ? p.first : p.second;
    }
    return num(*n, key, -1);
}

// The plate's rectangle as the engine reports it: x, y, w, h.
std::vector<double> Editor::titlePlateForTests() const {
    std::vector<double> out;
    if (!m_project || !m_titleClip) return out;
    const std::string q = "{\"id\":1,\"method\":\"clip.get\",\"params\":{\"sequence\":\"" + std::to_string(m_seq) +
                          "\",\"clip\":\"" + std::to_string(m_titleClip) + "\",\"time\":" + std::to_string(m_position) + "}}";
    auto r = Json::parse(qd_bridge_call(m_project, q.c_str(), "project.read"));
    if (!r) return out;
    const Json* n = nodeOf(r.value().at("result"), "shape.rect");
    if (!n) return out;
    const auto p = vec(*n, "position", {-1, -1});
    const auto s = vec(*n, "size", {-1, -1});
    out = {p.first, p.second, s.first, s.second};
    return out;
}

}  // namespace fd
