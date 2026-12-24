// Draft Core engine (EffectDraft Suite) - interchange: FCP7 XML, FCPXML, CMX 3600 EDL, OTIO, .prproj.
#include "qd/interop/Interchange.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

#include "qd/audio/AudioEffects.h"
#include "qd/core/Log.h"
#include "qd/graph/Node.h"
#include "qd/graph/NodeGraph.h"
#include "qd/interop/Xml.h"
#include "qd/media/Media.h"
#include "qcore/base/input_limits.hpp"
#include "qcore/interchange/formats.hpp"

namespace qd::interchange {

namespace fs = std::filesystem;
using xml::Element;

// ============================================================================================
// Shared helpers
// ============================================================================================
namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
constexpr double kMaxImportNumber = 1e8;

// A frame rate read from a file: 1 to 1000 frames per second with a numerator and denominator of at most 240000
// (119.88 fps is 120000/1001). Anything else is not a real rate and reads as 25. Together with kMaxImportNumber
// this keeps every exact time built from a file well inside 64-bit arithmetic.
Rational validRate(Rational r) {
    constexpr int64_t kMaxTerm = 240000;
    if (r.num <= 0 || r.den <= 0 || r.num > kMaxTerm || r.den > kMaxTerm) return Rational(25);
    if (r < Rational(1) || r > Rational(1000)) return Rational(25);
    return r;
}
// The same for a rate given as a number: NTSC rates snap to their exact fractions.
Rational rateFromDouble(double f) {
    if (!std::isfinite(f) || f < 1 || f > 1000) return Rational(25);
    if (std::abs(f - 29.97) < 0.01) return Rational(30000, 1001);
    if (std::abs(f - 23.976) < 0.01) return Rational(24000, 1001);
    if (std::abs(f - 59.94) < 0.01) return Rational(60000, 1001);
    if (std::abs(f - 119.88) < 0.01) return Rational(120000, 1001);
    return validRate(Rational(int64_t(std::llround(f))));
}

double num(const std::string& s, double def = 0) {
    if (s.empty()) return def;
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    // Every number in an interchange file is a count of frames, seconds, a rate or a size. Anything beyond
    // kMaxImportNumber (31 years of seconds, 1 billion frames) is not a real edit: it is read as missing, which
    // also keeps the exact Rational arithmetic built on these numbers far from 64-bit overflow.
    if (end == s.c_str() || !std::isfinite(v) || std::fabs(v) > kMaxImportNumber) return def;
    return v;
}
int64_t inum(const std::string& s, int64_t def = 0) { return int64_t(std::llround(num(s, double(def)))); }

Rational fromSeconds(double s, Rational fps) {  // snapped to the frame grid
    if (!std::isfinite(s) || std::fabs(s) > kMaxImportNumber || fps.num <= 0) return Rational(0);
    const Rational fd = fps.inverse();
    return Rational(int64_t(std::llround(s / fd.toDouble()))) * fd;
}

// UTF-8 std::string <-> fs::path without going through the Windows ANSI code page.
// Bytes that are not valid UTF-8 become U+FFFD: on Windows a path is converted to UTF-16 and invalid UTF-8 throws
// there, so a damaged name in a file someone else made must not reach fs::path as it is.
std::u8string validUtf8(const std::string& s) {
    std::u8string out;
    out.reserve(s.size());
    const auto* p = reinterpret_cast<const unsigned char*>(s.data());
    const size_t n = s.size();
    for (size_t i = 0; i < n;) {
        const unsigned char c = p[i];
        size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        bool ok = len > 0 && i + len <= n;
        uint32_t cp = len == 1 ? c : len == 2 ? (c & 0x1Fu) : len == 3 ? (c & 0x0Fu) : (c & 0x07u);
        for (size_t k = 1; ok && k < len; ++k) {
            ok = (p[i + k] & 0xC0) == 0x80;
            cp = (cp << 6) | (p[i + k] & 0x3Fu);
        }
        // Overlong forms, surrogates and values past U+10FFFF are invalid too.
        ok = ok && !(len == 2 && cp < 0x80) && !(len == 3 && cp < 0x800) && !(len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) &&
             !(cp >= 0xD800 && cp <= 0xDFFF);
        if (ok) {
            out.append(reinterpret_cast<const char8_t*>(p + i), len);
            i += len;
        } else {
            out += u8"\uFFFD";
            ++i;
        }
    }
    return out;
}
fs::path utf8Path(const std::string& s) { return fs::path(validUtf8(s)); }
std::string utf8String(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}

std::string resolveMediaPath(const std::string& p, const std::string& baseDir) {
    if (p.empty()) return p;
    // Absolute paths are kept exactly as written: they may come from another OS (a Mac's /Volumes/...
    // inside a Premiere XML opened on Windows) and must still match when the media is relinked.
    const bool rooted = p[0] == '/' || p[0] == '\\' || (p.size() > 1 && p[1] == ':');
    if (rooted || baseDir.empty()) return p;
    return utf8String((utf8Path(baseDir) / utf8Path(p)).lexically_normal());
}

void noteMedia(ImportReport& rep, const std::string& path) {
    std::error_code ec;  // a name the file system refuses (too long, bad characters) is simply missing media
    if (!path.empty() && !fs::exists(utf8Path(path), ec) &&
        std::find(rep.missingMedia.begin(), rep.missingMedia.end(), path) == rep.missingMedia.end())
        rep.missingMedia.push_back(path);
}

TrackPtr trackAt(Sequence& seq, TrackType type, size_t index) {
    auto& list = type == TrackType::Video ? seq.videoTracks : seq.audioTracks;
    while (list.size() <= index) {
        auto t = std::make_shared<Track>();
        t->type = type;
        t->name = (type == TrackType::Video ? "V" : "A") + std::to_string(list.size() + 1);
        list.push_back(t);
    }
    return list[index];
}

// Puts a clip on the requested track, or the next one up that is free at that time.
void place(Sequence& seq, TrackType type, size_t index, const ClipPtr& c) {
    for (size_t i = index;; ++i) {
        TrackPtr t = trackAt(seq, type, i);
        if (!t->overlaps(c->start, c->end())) {
            t->clips.push_back(c);
            std::sort(t->clips.begin(), t->clips.end(), [](const ClipPtr& a, const ClipPtr& b) { return a->start < b->start; });
            return;
        }
    }
}

ClipPtr mediaClip(const std::string& path, const std::string& name, Time start, Time dur, Time srcIn) {
    auto c = std::make_shared<Clip>();
    c->kind = Clip::Kind::Media;
    c->mediaPath = path;
    c->name = name.empty() ? fs::path(path).filename().string() : name;
    c->start = start;
    c->duration = dur;
    c->sourceIn = srcIn;
    return c;
}

ClipPtr generatorClip(NodePtr node, const std::string& name, Time start, Time dur) {
    auto c = std::make_shared<Clip>();
    c->kind = Clip::Kind::Generator;
    c->name = name;
    c->start = start;
    c->duration = dur;
    auto g = std::make_shared<NodeGraph>();
    g->setOutput(g->add(std::move(node)));
    c->generator = g;
    return c;
}

std::string matchAdobe(const std::string& name, const std::function<void(const std::function<bool(const std::string&, const std::string&, const std::string&)>&)>& each) {
    std::string n = name;
    // Premiere match names: "AE.ADBE Gaussian Blur 2" -> "Gaussian Blur"
    for (const char* pre : {"AE.ADBE ", "ADBE ", "AE."})
        if (n.rfind(pre, 0) == 0) n = n.substr(std::strlen(pre));
    while (!n.empty() && (std::isdigit(static_cast<unsigned char>(n.back())) || n.back() == ' ')) n.pop_back();
    // Premiere's newer versions of an effect end in " New" ("AE.ADBE Cross Dissolve New").
    if (n.size() > 4 && n.ends_with(" New")) n.resize(n.size() - 4);
    const std::string ln = lower(n), lfull = lower(name);
    std::string found;
    each([&](const std::string& type, const std::string& /*display*/, const std::string& adobe) {
        const std::string la = lower(adobe);
        if (!adobe.empty() && (la == lfull || la == ln)) { found = type; return true; }
        return false;
    });
    if (found.empty())
        each([&](const std::string& type, const std::string& display, const std::string&) {
            if (lower(display) == ln || lower(display) == lfull) { found = type; return true; }
            return false;
        });
    return found;
}

// Map a parameter (by Adobe name or id) onto one of the node's params.
Param* matchParam(Node& n, const std::string& adobeName, const std::string& adobeId) {
    const std::string a = lower(adobeName), b = lower(adobeId);
    for (const auto& [key, p] : n.params()) {
        const std::string lk = lower(key), ll = lower(p.label);
        if (ll == a || lk == a || lk == b || ll == b) return &n.param(key);
    }
    return nullptr;
}

const char* transitionAdobeName(const std::string& type) {
    for (const auto& e : NodeRegistry::instance().entries())
        if (e.type == type && !e.adobeMatch.empty()) return e.adobeMatch.c_str();
    return "Cross Dissolve";
}
const std::string* adobeNameOf(const std::string& type) {
    for (const auto& e : NodeRegistry::instance().entries())
        if (e.type == type) return e.adobeMatch.empty() ? &e.displayName : &e.adobeMatch;
    return nullptr;
}

// What a media file holds, read once per export. A file that is not on this machine reports `known = false`.
struct Streams {
    bool known = false;
    bool video = false, audio = false;
    int channels = 0, sampleRate = 0, width = 0, height = 0;
    Rational fps;
    Time duration;
};
class StreamCache {
public:
    const Streams& of(const std::string& path) {
        auto [it, added] = m_cache.try_emplace(path);
        if (!added) return it->second;
        std::error_code ec;
        if (!fs::exists(utf8Path(path), ec)) return it->second;
        auto reader = openMediaReader(path);
        if (!reader) return it->second;
        const MediaInfo& info = reader.value()->info();
        it->second = Streams{true, info.hasVideo, info.hasAudio, info.channels, info.sampleRate, info.width,
                             info.height, info.frameRate.fps, info.duration};
        return it->second;
    }
private:
    std::map<std::string, Streams> m_cache;
};

std::vector<const Clip*> sortedClips(const Track& t) {
    std::vector<const Clip*> v;
    for (const auto& c : t.clips) v.push_back(c.get());
    std::sort(v.begin(), v.end(), [](const Clip* a, const Clip* b) { return a->start < b->start; });
    return v;
}

} // namespace

std::string videoEffectForAdobe(const std::string& name) {
    return matchAdobe(name, [](const auto& f) {
        for (const auto& e : NodeRegistry::instance().entries())
            if (e.kind != "transition" && f(e.type, e.displayName, e.adobeMatch)) return;
    });
}
std::string transitionForAdobe(const std::string& name) {
    std::string t = matchAdobe(name, [](const auto& f) {
        for (const auto& e : NodeRegistry::instance().entries())
            if (e.kind == "transition" && f(e.type, e.displayName, e.adobeMatch)) return;
    });
    return t;
}
std::string audioEffectForAdobe(const std::string& name) {
    return matchAdobe(name, [](const auto& f) {
        for (const auto& e : AudioEffectRegistry::instance().entries())
            if (f(e.type, e.displayName, e.adobeMatch)) return;
    });
}

// A media path made absolute for a file URL. A Windows path ("C:\\..." or "C:/...") is already absolute even on a
// system that does not know drive letters, where fs::absolute would put the working directory in front of it.
namespace {
std::string absoluteMediaPath(const std::string& path) {
    const bool windowsDrive = path.size() > 2 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':' &&
                              (path[2] == '/' || path[2] == '\\');
    const bool uncPath = path.size() > 1 && path[0] == '\\' && path[1] == '\\';
    if (windowsDrive || uncPath) return path;
    return fs::absolute(utf8Path(path)).string();
}
} // namespace

std::string pathToFileUrl(const std::string& path, bool localhost) {
    std::string p = path;
    std::replace(p.begin(), p.end(), '\\', '/');
    if (p.size() > 1 && p[1] == ':') p = "/" + p;  // C:/... -> /C:/...
    std::string out = localhost ? "file://localhost" : "file://";
    static const char* hex = "0123456789ABCDEF";
    for (unsigned char c : p) {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':') out += char(c);
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}

std::string fileUrlToPath(const std::string& url) {
    std::string u = url;
    if (u.rfind("file://localhost", 0) == 0) u = u.substr(16);
    else if (u.rfind("file://", 0) == 0) u = u.substr(7);
    else if (u.rfind("file:", 0) == 0) u = u.substr(5);
    std::string out;
    for (size_t i = 0; i < u.size(); ++i) {
        if (u[i] == '%' && i + 2 < u.size()) {
            out += char(std::strtol(u.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else {
            out += u[i];
        }
    }
    if (out.size() > 2 && out[0] == '/' && out[2] == ':') out = out.substr(1);  // /C:/x -> C:/x
    return out;
}

// ============================================================================================
// Final Cut Pro 7 XML (xmeml) - what Premiere Pro exports and imports
// ============================================================================================
namespace {

Rational xmemlRate(const Element* rate) {
    if (!rate) return Rational(25);
    const int64_t tb = std::max<int64_t>(1, inum(rate->childText("timebase"), 25));
    const bool ntsc = lower(rate->childText("ntsc")) == "true";
    return validRate(ntsc ? Rational(tb * 1000, 1001) : Rational(tb));
}

void collectSequences(const Element* e, std::vector<const Element*>& out) {
    for (const auto& c : e->children) {
        if (c->name == "sequence") out.push_back(c.get());
        else if (c->name != "clipitem" && c->name != "media") collectSequences(c.get(), out);
    }
}
void collectFiles(const Element* e, std::map<std::string, const Element*>& files) {
    for (const auto& c : e->children) {
        if (c->name == "file" && !c->children.empty()) files[c->attrOr("id")] = c.get();
        collectFiles(c.get(), files);
    }
}

float paramValue(const Element* p) { return float(num(p->childText("value"))); }

template <typename F>
void forKeyframes(const Element* p, Rational fd, F&& f) {
    for (const Element* k : p->childrenNamed("keyframe")) f(Rational(inum(k->childText("when"))) * fd, float(num(k->childText("value"))));
}

void applyXmemlFilters(const Element* item, Clip& clip, bool video, const Sequence& seq, Rational fd, ImportReport& rep) {
    for (const Element* filter : item->childrenNamed("filter")) {
        const Element* fx = filter->child("effect");
        if (!fx) continue;
        const std::string name = fx->childText("name"), id = fx->childText("effectid");
        if (lower(filter->childText("enabled", "TRUE")) == "false") continue;
        const auto params = fx->childrenNamed("parameter");
        auto find = [&](const char* pid) -> const Element* {
            for (const Element* p : params)
                if (lower(p->childText("parameterid")) == pid || lower(p->childText("name")) == pid) return p;
            return nullptr;
        };
        if (name == "Basic Motion" || id == "basic") {
            if (const Element* p = find("scale")) {
                forKeyframes(p, fd, [&](Time t, float v) { clip.motion.scale.setKeyframe(t, {v / 100, v / 100}); });
                clip.motion.scale.set({paramValue(p) / 100, paramValue(p) / 100});
            }
            if (const Element* p = find("rotation")) clip.motion.rotation.set(paramValue(p));
            if (const Element* p = find("center"))
                if (const Element* v = p->child("value"))
                    clip.motion.position.set({float(num(v->childText("horiz"))) * seq.width, float(num(v->childText("vert"))) * seq.height});
            ++rep.effectsMapped;
            continue;
        }
        if (name == "Opacity" || id == "opacity") {
            if (const Element* p = find("opacity")) {
                clip.motion.opacity.set(paramValue(p) / 100);
                forKeyframes(p, fd, [&](Time t, float v) { clip.motion.opacity.setKeyframe(t, v / 100); });
            }
            ++rep.effectsMapped;
            continue;
        }
        if (name == "Audio Levels" || id == "audiolevels") {
            if (const Element* p = find("level")) {
                auto db = [](float g) { return g > 1e-6f ? 20.0f * std::log10(g) : -96.0f; };
                clip.volumeDb.set(db(paramValue(p)));
                forKeyframes(p, fd, [&](Time t, float v) { clip.volumeDb.setKeyframe(t, db(v)); });
            }
            ++rep.effectsMapped;
            continue;
        }
        if (name == "Audio Pan" || id == "audiopan") {
            if (const Element* p = find("level")) { float v = paramValue(p); clip.pan = std::clamp(std::abs(v) > 1 ? v / 100 : v, -1.0f, 1.0f); }
            ++rep.effectsMapped;
            continue;
        }
        if (video) {
            const std::string type = videoEffectForAdobe(name);
            NodePtr node = type.empty() ? nullptr : NodeRegistry::instance().create(type);
            if (!node) {
                ++rep.effectsUnmapped;
                rep.warnings.push_back("clip '" + clip.name + "': effect '" + name + "' has no equivalent yet");
                continue;
            }
            for (const Element* p : params) {
                Param* prm = matchParam(*node, p->childText("name"), p->childText("parameterid"));
                if (!prm || (prm->type != Param::Type::Float && prm->type != Param::Type::Choice && prm->type != Param::Type::Bool)) continue;
                prm->f.set(paramValue(p));
                forKeyframes(p, fd, [&](Time t, float v) { prm->f.setKeyframe(t, v); });
            }
            clip.effects.push_back(node);
            ++rep.effectsMapped;
        } else {
            const std::string type = audioEffectForAdobe(name);
            auto afx = type.empty() ? nullptr : AudioEffectRegistry::instance().create(type);
            if (!afx) {
                ++rep.effectsUnmapped;
                rep.warnings.push_back("clip '" + clip.name + "': audio effect '" + name + "' has no equivalent yet");
                continue;
            }
            clip.audioEffects.push_back(afx);
            ++rep.effectsMapped;
        }
    }
}

// Links between clipitems (<link><linkclipref>): clips that list the same set of linked items become one link group.
struct XmemlLinks {
    std::map<std::string, ClipPtr> byId;          // clipitem id -> the clip made from it
    std::map<std::string, std::string> keyOf;     // clipitem id -> its group key (the smallest id it links to)
    void apply() {
        std::map<std::string, ObjectId> groups;
        for (const auto& [id, key] : keyOf) {
            auto clip = byId.find(id);
            if (clip == byId.end()) continue;
            auto [g, added] = groups.try_emplace(key, 0);
            if (added) g->second = generateId();
            clip->second->linkGroup = g->second;
        }
    }
};

void importXmemlTrack(const Element* track, Sequence& seq, TrackType type, size_t index, Rational fps,
                      const std::map<std::string, const Element*>& files, const std::string& baseDir, ImportReport& rep,
                      XmemlLinks& links) {
    const Rational fd = fps.inverse();
    TrackPtr tr = trackAt(seq, type, index);
    tr->muted = lower(track->childText("enabled", "TRUE")) == "false";
    tr->locked = lower(track->childText("locked", "FALSE")) == "true";
    struct Pending { int64_t cut; int64_t dur; std::string type; int64_t start; };
    std::optional<Pending> pending;
    int64_t prevEnd = 0;
    auto cutOf = [](const Element* ti) {
        const int64_t s = inum(ti->childText("start")), e = inum(ti->childText("end"));
        const std::string align = lower(ti->childText("alignment", "center"));
        return (align == "start" || align == "start-black") ? s : (align == "end" || align == "end-black") ? e : (s + e) / 2;
    };
    for (size_t idx = 0; idx < track->children.size(); ++idx) {
        const auto& item = track->children[idx];
        if (item->name == "transitionitem") {
            const int64_t s = inum(item->childText("start")), e = inum(item->childText("end"));
            const int64_t cut = cutOf(item.get());
            const Element* tfx = item->path("effect");
            std::string name = tfx ? tfx->childText("name", tfx->childText("effectid")) : "Cross Dissolve";
            std::string tt = name.empty() ? "transition.dissolve" : transitionForAdobe(name);
            if (tt.empty()) {
                rep.warnings.push_back("transition '" + name + "' replaced by Cross Dissolve");
                tt = "transition.dissolve";
            }
            pending = Pending{cut, e - s, tt, s};
            continue;
        }
        if (item->name != "clipitem" && item->name != "generatoritem") continue;
        int64_t s = inum(item->childText("start"), -1), e = inum(item->childText("end"), -1);
        int64_t in = inum(item->childText("in"), 0);
        const int64_t out = inum(item->childText("out"), 0);
        // start/end = -1 next to a transition: in/out include the media under the transition, so the
        // clip runs from the transition's start (incoming) or to its end (outgoing). We cut at the
        // transition's edit point instead and move the in-point accordingly.
        if (s < 0) {
            if (pending) { in += pending->cut - pending->start; s = pending->cut; }
            else s = prevEnd;
        }
        if (e < 0) {
            const Element* next = nullptr;
            for (size_t k = idx + 1; k < track->children.size() && !next; ++k)
                if (track->children[k]->name == "transitionitem") next = track->children[k].get();
                else if (track->children[k]->name == "clipitem" || track->children[k]->name == "generatoritem") break;
            e = next ? cutOf(next) : s + std::max<int64_t>(1, out - in);
        }
        if (e <= s) continue;
        const std::string name = item->childText("name");
        ClipPtr clip;
        if (item->name == "generatoritem") {
            const Element* fx = item->child("effect");
            const std::string gname = fx ? fx->childText("name") : "";
            NodePtr node;
            if (lower(gname).find("text") != std::string::npos) {
                node = NodeRegistry::instance().create("fx.generate.text");
                for (const Element* p : fx->childrenNamed("parameter"))
                    if (lower(p->childText("parameterid")) == "str" || lower(p->childText("name")) == "text")
                        node->setString("text", p->childText("value"));
                node->setVec2("position", {seq.width * 0.5f, seq.height * 0.5f});
            } else if (lower(gname).find("color") != std::string::npos || lower(gname).find("matte") != std::string::npos) {
                node = NodeRegistry::instance().create("source.solid");
            } else {
                rep.warnings.push_back("generator '" + gname + "' not supported; skipped");
                prevEnd = e;
                continue;
            }
            clip = generatorClip(node, name.empty() ? gname : name, Rational(s) * fd, Rational(e - s) * fd);
        } else {
            std::string path;
            if (const Element* f = item->child("file")) {
                const Element* def = f->children.empty() ? (files.count(f->attrOr("id")) ? files.at(f->attrOr("id")) : nullptr) : f;
                if (def) {
                    const std::string url = def->childText("pathurl");
                    path = url.empty() ? def->childText("name") : resolveMediaPath(fileUrlToPath(url), baseDir);
                }
            }
            if (path.empty()) {
                rep.warnings.push_back("clip '" + name + "' has no media file; skipped");
                prevEnd = e;
                continue;
            }
            noteMedia(rep, path);
            clip = mediaClip(path, name, Rational(s) * fd, Rational(e - s) * fd, Rational(in) * fd);
            clip->useAudio = type == TrackType::Audio;  // xmeml lists the audio of A/V clips on audio tracks
            clip->useVideo = type == TrackType::Video;
        }
        clip->enabled = lower(item->childText("enabled", "TRUE")) != "false";
        if (pending && pending->cut == s) {
            clip->transitionIn = Transition{pending->type, Rational(std::max<int64_t>(1, pending->dur)) * fd};
            ++rep.transitions;
        }
        pending.reset();
        applyXmemlFilters(item.get(), *clip, type == TrackType::Video, seq, fd, rep);
        if (type == TrackType::Audio)
            if (const Element* st = item->child("sourcetrack");
                st && inum(st->childText("trackindex"), 1) > 1 && !track->attr("totalExplodedTrackCount"))
                rep.warnings.push_back("audio channel " + st->childText("trackindex") + " of '" + name +
                                       "' plays all the file's channels (choosing a source channel is not supported yet)");
        if (const std::string id = item->attrOr("id"); !id.empty()) {
            std::string key;
            for (const Element* l : item->childrenNamed("link"))
                if (const std::string ref = l->childText("linkclipref"); !ref.empty() && (key.empty() || ref < key)) key = ref;
            if (!key.empty()) {
                links.byId[id] = clip;
                links.keyOf[id] = key;
            }
        }
        place(seq, type, index, clip);
        ++rep.clips;
        prevEnd = e;
    }
}

} // namespace

Result<ProjectPtr> importFcp7Xml(const std::string& text, const std::string& baseDir, ImportReport& rep) {
    auto doc = xml::parse(text);
    if (!doc) return doc.error();
    const Element* root = doc.value().root.get();
    if (root->name != "xmeml") return makeError("not a Final Cut Pro XML file (no <xmeml>)");
    std::vector<const Element*> seqs;
    collectSequences(root, seqs);
    if (seqs.empty()) return makeError("XML contains no sequence");
    std::map<std::string, const Element*> files;
    collectFiles(root, files);
    auto project = std::make_shared<Project>();
    for (const Element* se : seqs) {
        const Rational fps = xmemlRate(se->child("rate"));
        int w = 1920, h = 1080;
        if (const Element* sc = se->path("media/video/format/samplecharacteristics")) {
            w = int(inum(sc->childText("width"), 1920));
            h = int(inum(sc->childText("height"), 1080));
        }
        auto seq = project->addSequence(se->childText("name", "Sequence"), w, h, FrameRate{fps});
        XmemlLinks links;
        if (const Element* v = se->path("media/video")) {
            size_t i = 0;
            for (const Element* t : v->childrenNamed("track"))
                importXmemlTrack(t, *seq, TrackType::Video, i++, fps, files, baseDir, rep, links);
        }
        if (const Element* a = se->path("media/audio")) {
            size_t i = 0;
            for (const Element* t : a->childrenNamed("track")) {
                // Premiere writes one stereo (or 5.1...) track as several xmeml tracks holding the same clips, one
                // per channel: the first carries the track, the others are the same clips again and are skipped.
                if (inum(t->attrOr("totalExplodedTrackCount"), 1) > 1 && inum(t->attrOr("currentExplodedTrackIndex"), 0) > 0)
                    continue;
                importXmemlTrack(t, *seq, TrackType::Audio, i++, fps, files, baseDir, rep, links);
            }
        }
        links.apply();
        // Sequence markers: <marker><name/><comment/><in/><out/></marker> (out -1 or missing = no duration).
        for (const Element* me : se->childrenNamed("marker")) {
            Marker mk;
            const int64_t in = inum(me->childText("in"), -1), out = inum(me->childText("out"), -1);
            if (in < 0) {
                rep.warnings.push_back("marker '" + me->childText("name") + "' has no position; skipped");
                continue;
            }
            mk.time = Rational(in) / fps;
            if (out > in) mk.duration = Rational(out - in) / fps;
            mk.name = me->childText("name");
            mk.comment = me->childText("comment");
            seq->markers.push_back(std::move(mk));
        }
        std::ranges::sort(seq->markers, {}, &Marker::time);
        ++rep.sequences;
    }
    if (project->name == "Untitled" && !project->sequences.empty()) project->name = project->sequences.front()->name;
    return project;
}

namespace {

void xmemlRateEl(Element& parent, Rational fps) {
    Element& r = parent.add("rate");
    const bool ntsc = fps.den == 1001;
    r.addText("timebase", std::to_string(ntsc ? int64_t(std::llround(fps.toDouble())) : int64_t(std::llround(fps.toDouble()))));
    r.addText("ntsc", ntsc ? "TRUE" : "FALSE");
}

int64_t frames(Time t, Rational fps) { return int64_t(std::llround((t * fps).toDouble())); }

void xmemlParam(Element& fx, const std::string& id, const std::string& name, float value, const AnimatedProperty<float>* anim,
                Rational fps, float scale = 1) {
    Element& p = fx.add("parameter");
    p.set("authoringApp", "PremierePro");
    p.addText("parameterid", id);
    p.addText("name", name);
    p.addText("value", std::to_string(value * scale));
    if (anim)
        for (const auto& k : anim->keyframes()) {
            Element& kf = p.add("keyframe");
            kf.addText("when", std::to_string(frames(k.time, fps)));
            kf.addText("value", std::to_string(k.value * scale));
        }
}

void xmemlFilters(Element& item, const Clip& c, const Sequence& seq, Rational fps, bool video) {
    if (video) {
        const Vec2 sc = c.motion.scale.staticValue(), pos = c.motion.position.staticValue();
        if (sc.x != 1 || c.motion.scale.isAnimated() || c.motion.rotation.staticValue() != 0 || pos.x != 0 || pos.y != 0) {
            Element& fx = item.add("filter").add("effect");
            fx.addText("name", "Basic Motion");
            fx.addText("effectid", "basic");
            fx.addText("effectcategory", "motion");
            fx.addText("effecttype", "motion");
            fx.addText("mediatype", "video");
            Element& p = fx.add("parameter");
            p.addText("parameterid", "scale");
            p.addText("name", "Scale");
            p.addText("value", std::to_string(sc.x * 100));
            for (const auto& k : c.motion.scale.keyframes()) {
                Element& kf = p.add("keyframe");
                kf.addText("when", std::to_string(frames(k.time, fps)));
                kf.addText("value", std::to_string(k.value.x * 100));
            }
            xmemlParam(fx, "rotation", "Rotation", c.motion.rotation.staticValue(), nullptr, fps);
            Element& cp = fx.add("parameter");
            cp.addText("parameterid", "center");
            cp.addText("name", "Center");
            Element& v = cp.add("value");
            v.addText("horiz", std::to_string(pos.x / float(seq.width)));
            v.addText("vert", std::to_string(pos.y / float(seq.height)));
        }
        if (c.motion.opacity.staticValue() != 1 || c.motion.opacity.isAnimated()) {
            Element& fx = item.add("filter").add("effect");
            fx.addText("name", "Opacity");
            fx.addText("effectid", "opacity");
            fx.addText("effectcategory", "motion");
            fx.addText("effecttype", "motion");
            fx.addText("mediatype", "video");
            xmemlParam(fx, "opacity", "opacity", c.motion.opacity.staticValue(), &c.motion.opacity, fps, 100);
        }
        for (const auto& n : c.effects) {
            const std::string* an = adobeNameOf(n->typeName());
            Element& filter = item.add("filter");
            if (!n->enabled()) filter.addText("enabled", "FALSE");
            Element& fx = filter.add("effect");
            fx.addText("name", an ? *an : n->typeName());
            fx.addText("effectid", an ? *an : n->typeName());
            fx.addText("effectcategory", "FilmDraft Pro 2027");
            fx.addText("effecttype", "filter");
            fx.addText("mediatype", "video");
            for (const auto& [key, p] : n->params())
                if (p.type == Param::Type::Float || p.type == Param::Type::Choice || p.type == Param::Type::Bool)
                    xmemlParam(fx, key, p.label, p.f.staticValue(), &p.f, fps);
        }
    } else {
        const float db = c.volumeDb.staticValue();
        if (db != 0 || c.volumeDb.isAnimated()) {
            Element& fx = item.add("filter").add("effect");
            fx.addText("name", "Audio Levels");
            fx.addText("effectid", "audiolevels");
            fx.addText("effectcategory", "audiolevels");
            fx.addText("effecttype", "audiolevels");
            fx.addText("mediatype", "audio");
            Element& p = fx.add("parameter");
            p.addText("parameterid", "level");
            p.addText("name", "Level");
            p.addText("value", std::to_string(std::pow(10.0f, db / 20.0f)));
            for (const auto& k : c.volumeDb.keyframes()) {
                Element& kf = p.add("keyframe");
                kf.addText("when", std::to_string(frames(k.time, fps)));
                kf.addText("value", std::to_string(std::pow(10.0f, k.value / 20.0f)));
            }
        }
        for (const auto& a : c.audioEffects) {
            std::string name = a->type();
            for (const auto& e : AudioEffectRegistry::instance().entries())
                if (e.type == a->type()) name = e.adobeMatch.empty() ? e.displayName : e.adobeMatch;
            Element& fx = item.add("filter").add("effect");
            fx.addText("name", name);
            fx.addText("effectid", name);
            fx.addText("effecttype", "filter");
            fx.addText("mediatype", "audio");
        }
    }
}

} // namespace

std::string exportFcp7Xml(const Sequence& seq) {
    const Rational fps = seq.frameRate.fps;
    StreamCache streams;
    Element root;
    root.name = "xmeml";
    root.set("version", "4");
    Element& s = root.add("sequence");
    s.set("id", "sequence-1");
    s.addText("name", seq.name);
    s.addText("duration", std::to_string(frames(seq.duration(), fps)));
    xmemlRateEl(s, fps);
    Element& media = s.add("media");
    Element& video = media.add("video");
    Element& sc = video.add("format").add("samplecharacteristics");
    xmemlRateEl(sc, fps);
    sc.addText("width", std::to_string(seq.width));
    sc.addText("height", std::to_string(seq.height));
    sc.addText("anamorphic", "FALSE");
    sc.addText("pixelaspectratio", "square");
    sc.addText("fielddominance", "none");

    // ---- plan: the xmeml tracks, in order. Audio of A/V clips on video tracks goes to audio tracks (that's how
    // xmeml models it). A stereo audio track is written the way Premiere writes it: two xmeml tracks marked
    // premiereTrackType="Stereo", each holding the same clips with sourcetrack 1 and 2. A track whose clips are all
    // known to be mono is one track (premiereTrackType="Stereo", totalExplodedTrackCount="1") of mono clips.
    struct XTrack { const Track* track; bool video; int exploded; int explodedCount; };
    std::vector<XTrack> vplan, aplan;
    for (const auto& t : seq.videoTracks) vplan.push_back({t.get(), true, 0, 1});
    std::vector<TrackPtr> atracks = seq.audioTracks;
    for (const auto& vt : seq.videoTracks) {
        auto t = std::make_shared<Track>();
        t->type = TrackType::Audio;
        for (const auto& c : vt->clips)
            if (c->kind == Clip::Kind::Media && c->useAudio) t->clips.push_back(c);
        if (!t->clips.empty()) atracks.push_back(t);
    }
    for (const auto& t : atracks) {
        bool allMono = true, anyMedia = false;
        for (const auto& c : t->clips) {
            if (c->kind != Clip::Kind::Media) continue;
            anyMedia = true;
            const Streams& st = streams.of(c->mediaPath);
            if (!(st.known && st.channels == 1)) allMono = false;
        }
        const int count = (anyMedia && !allMono) ? 2 : 1;
        for (int e = 0; e < count; ++e) aplan.push_back({t.get(), false, e, count});
    }

    // ---- ids and positions of every clipitem, so links can name them
    struct XItem { std::string id; bool video; int track; int index; int group; };
    std::map<std::tuple<const Clip*, bool, int>, XItem> items;
    std::map<ObjectId, std::vector<XItem>> linked;
    int clipNo = 0;
    auto assign = [&](const std::vector<XTrack>& plan) {
        for (size_t ti = 0; ti < plan.size(); ++ti) {
            int index = 0;
            for (const Clip* c : sortedClips(*plan[ti].track)) {
                if (c->kind != Clip::Kind::Media) continue;
                XItem it{"clipitem-" + std::to_string(++clipNo), plan[ti].video, int(ti) + 1, ++index, 1};
                items.emplace(std::tuple{c, plan[ti].video, plan[ti].exploded}, it);
                if (c->linkGroup != 0) linked[c->linkGroup].push_back(it);
            }
        }
    };
    assign(vplan);
    assign(aplan);

    std::map<std::string, std::string> fileIds;
    int generatorNo = 0;
    auto writeTrack = [&](Element& parent, const XTrack& xt) {
        const bool vid = xt.video;
        const bool stereo = !vid && xt.explodedCount == 2;
        Element& te = parent.add("track");
        if (!vid) {
            // Premiere's sequence audio tracks are stereo: a track of mono files is a stereo track with one exploded
            // track (Premiere 2025 drops a track marked "Mono" on import; its own export writes this form).
            te.set("premiereTrackType", "Stereo");
            te.set("currentExplodedTrackIndex", std::to_string(xt.exploded));
            te.set("totalExplodedTrackCount", stereo ? "2" : "1");
        }
        for (const Clip* c : sortedClips(*xt.track)) {
            if (c->transitionIn) {
                Element& ti = te.add("transitionitem");
                ti.addText("start", std::to_string(frames(c->start, fps)));
                ti.addText("end", std::to_string(frames(c->start + c->transitionIn->duration, fps)));
                ti.addText("alignment", "start");
                xmemlRateEl(ti, fps);
                Element& fx = ti.add("effect");
                fx.addText("name", transitionAdobeName(c->transitionIn->type));
                fx.addText("effectid", transitionAdobeName(c->transitionIn->type));
                fx.addText("effectcategory", "Dissolve");
                fx.addText("effecttype", "transition");
                fx.addText("mediatype", vid ? "video" : "audio");
            }
            if (c->kind == Clip::Kind::Generator) {
                NodePtr text;
                if (c->generator)
                    for (const auto& [id, n] : c->generator->nodes())
                        if (n->typeName() == "fx.generate.text") text = n;
                if (!text || !vid) continue;
                Element& gi = te.add("generatoritem");
                gi.set("id", "generator-" + std::to_string(++generatorNo));
                gi.addText("name", c->name.empty() ? "Text" : c->name);
                gi.addText("enabled", c->enabled ? "TRUE" : "FALSE");
                gi.addText("duration", std::to_string(frames(c->duration, fps)));
                xmemlRateEl(gi, fps);
                gi.addText("start", std::to_string(frames(c->start, fps)));
                gi.addText("end", std::to_string(frames(c->end(), fps)));
                gi.addText("in", "0");
                gi.addText("out", std::to_string(frames(c->duration, fps)));
                Element& fx = gi.add("effect");
                fx.addText("name", "Text");
                fx.addText("effectid", "Text");
                fx.addText("effectcategory", "Text");
                fx.addText("effecttype", "generator");
                fx.addText("mediatype", "video");
                Element& p = fx.add("parameter");
                p.addText("parameterid", "str");
                p.addText("name", "Text");
                p.addText("value", text->getString("text"));
                continue;
            }
            if (c->kind != Clip::Kind::Media) continue;
            const XItem& me = items.at(std::tuple{c, vid, xt.exploded});
            Element& ci = te.add("clipitem");
            ci.set("id", me.id);
            if (!vid) ci.set("premiereChannelType", stereo ? "stereo" : "mono");
            ci.addText("name", c->name);
            ci.addText("enabled", c->enabled ? "TRUE" : "FALSE");
            ci.addText("duration", std::to_string(frames(c->sourceIn + c->duration, fps)));
            xmemlRateEl(ci, fps);
            ci.addText("start", std::to_string(frames(c->start, fps)));
            ci.addText("end", std::to_string(frames(c->end(), fps)));
            ci.addText("in", std::to_string(frames(c->sourceIn, fps)));
            ci.addText("out", std::to_string(frames(c->sourceIn + c->duration, fps)));
            Element& f = ci.add("file");
            auto it = fileIds.find(c->mediaPath);
            if (it != fileIds.end()) {
                f.set("id", it->second);
            } else {
                const std::string id = "file-" + std::to_string(fileIds.size() + 1);
                fileIds[c->mediaPath] = id;
                f.set("id", id);
                f.addText("name", fs::path(c->mediaPath).filename().string());
                f.addText("pathurl", pathToFileUrl(absoluteMediaPath(c->mediaPath), true));
                xmemlRateEl(f, fps);
                const Streams& st = streams.of(c->mediaPath);
                Element& m = f.add("media");
                if (!st.known || st.video) {
                    Element& vsc = m.add("video").add("samplecharacteristics");
                    if (st.known && st.width > 0) {
                        vsc.addText("width", std::to_string(st.width));
                        vsc.addText("height", std::to_string(st.height));
                    }
                }
                if (!st.known || st.audio) {
                    Element& a = m.add("audio");
                    Element& asc = a.add("samplecharacteristics");
                    asc.addText("depth", "16");
                    asc.addText("samplerate", std::to_string(st.known && st.sampleRate > 0 ? st.sampleRate : 48000));
                    a.addText("channelcount", std::to_string(st.known && st.channels > 0 ? st.channels : 2));
                }
            }
            if (!vid) {
                Element& src = ci.add("sourcetrack");
                src.addText("mediatype", "audio");
                src.addText("trackindex", std::to_string(xt.exploded + 1));
            }
            if (c->linkGroup != 0) {
                for (const XItem& other : linked[c->linkGroup]) {
                    Element& l = ci.add("link");
                    l.addText("linkclipref", other.id);
                    l.addText("mediatype", other.video ? "video" : "audio");
                    l.addText("trackindex", std::to_string(other.track));
                    l.addText("clipindex", std::to_string(other.index));
                    if (!other.video) l.addText("groupindex", std::to_string(other.group));
                }
            }
            xmemlFilters(ci, *c, seq, fps, vid);
        }
        te.addText("enabled", xt.track->muted ? "FALSE" : "TRUE");
        te.addText("locked", xt.track->locked ? "TRUE" : "FALSE");
        if (stereo) te.addText("outputchannelindex", std::to_string(xt.exploded + 1));
    };
    for (const XTrack& xt : vplan) writeTrack(video, xt);
    Element& audio = media.add("audio");
    audio.addText("numOutputChannels", "2");
    Element& af = audio.add("format").add("samplecharacteristics");
    af.addText("depth", "16");
    af.addText("samplerate", std::to_string(seq.audioFormat.sampleRate > 0 ? seq.audioFormat.sampleRate : 48000));
    for (const XTrack& xt : aplan) writeTrack(audio, xt);
    for (const Marker& mk : seq.markers) {
        Element& me = s.add("marker");
        me.addText("comment", mk.comment);
        me.addText("name", mk.name);
        me.addText("in", std::to_string(frames(mk.time, fps)));
        me.addText("out", mk.duration > Rational(0) ? std::to_string(frames(mk.time + mk.duration, fps)) : "-1");
    }
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE xmeml>\n" + xml::write(root, false);
}

// ============================================================================================
// FCPXML (Final Cut Pro X / Resolve)
// ============================================================================================
namespace {

Rational fcpTime(const std::string& s) {
    if (s.empty()) return Rational(0);
    std::string t = s;
    if (!t.empty() && t.back() == 's') t.pop_back();
    const size_t slash = t.find('/');
    if (slash == std::string::npos) {
        const double v = num(t);
        if (v == std::floor(v)) return Rational(int64_t(v));
        return Rational(int64_t(std::llround(v * 1000000)), 1000000);
    }
    const int64_t n = inum(t.substr(0, slash)), d = std::max<int64_t>(1, inum(t.substr(slash + 1), 1));
    return Rational(n, d);
}
std::string fcpTimeStr(Rational t) {
    return t.den == 1 ? std::to_string(t.num) + "s" : std::to_string(t.num) + "/" + std::to_string(t.den) + "s";
}

struct FcpAsset { std::string path; Rational start; bool video = true, audio = true; };
struct FcpCtx {
    std::map<std::string, FcpAsset> assets;
    std::map<std::string, std::string> effects;  // id -> name
    std::map<std::string, Rational> formatRate;
    std::map<std::string, std::pair<int, int>> formatSize;
    std::string baseDir;
};

void fcpAdjust(const Element* item, Clip& c, const Sequence& seq) {
    if (const Element* at = item->child("adjust-transform")) {
        std::istringstream pos(at->attrOr("position", "0 0")), sc(at->attrOr("scale", "1 1"));
        float px = 0, py = 0, sx = 1, sy = 1;
        pos >> px >> py;
        sc >> sx >> sy;
        // FCP: position in % of frame height, Y up; rotation counter-clockwise.
        c.motion.position.set({px / 100.0f * seq.height, -py / 100.0f * seq.height});
        c.motion.scale.set({sx, sy});
        c.motion.rotation.set(-float(num(at->attrOr("rotation", "0"))));
    }
    if (const Element* ac = item->child("adjust-blend")) c.motion.opacity.set(float(num(ac->attrOr("amount", "1"), 1)));
    if (const Element* av = item->child("adjust-volume")) {
        std::string a = av->attrOr("amount", "0dB");
        c.volumeDb.set(float(num(a)));
    }
}

void fcpFilters(const Element* item, Clip& c, const FcpCtx& ctx, ImportReport& rep) {
    for (const Element* f : item->childrenNamed("filter-video")) {
        auto it = ctx.effects.find(f->attrOr("ref"));
        const std::string name = f->attrOr("name", it != ctx.effects.end() ? it->second : "");
        const std::string type = videoEffectForAdobe(name);
        NodePtr node = type.empty() ? nullptr : NodeRegistry::instance().create(type);
        if (!node) {
            ++rep.effectsUnmapped;
            rep.warnings.push_back("clip '" + c.name + "': effect '" + name + "' has no equivalent yet");
            continue;
        }
        for (const Element* p : f->childrenNamed("param"))
            if (Param* prm = matchParam(*node, p->attrOr("name"), p->attrOr("key")))
                if (prm->type == Param::Type::Float) prm->f.set(float(num(p->attrOr("value"))));
        c.effects.push_back(node);
        ++rep.effectsMapped;
    }
}

void fcpWalk(const Element* container, Rational containerPos, Rational containerStart, int lane, Sequence& seq, const FcpCtx& ctx,
             ImportReport& rep, bool isSpine);

void fcpItem(const Element* it, Rational timelinePos, int lane, Sequence& seq, const FcpCtx& ctx, ImportReport& rep,
             std::optional<Transition>& pendingTr) {
    const Rational start = fcpTime(it->attrOr("start", "0s")), dur = fcpTime(it->attrOr("duration", "0s"));
    const std::string& n = it->name;
    ClipPtr clip;
    bool audioOnly = lane < 0;
    if (n == "asset-clip" || n == "clip" || n == "video" || n == "audio") {
        std::string ref = it->attrOr("ref");
        Rational inner = start;
        if (n == "clip") {  // container: media is in a child <video>/<audio>/<asset-clip> (possibly inside a <gap>)
            std::function<bool(const Element*, Rational)> find = [&](const Element* e, Rational t) {
                for (const char* k : {"video", "asset-clip", "audio"})
                    if (const Element* m = e->child(k); m && m->attr("ref")) {
                        ref = m->attrOr("ref");
                        inner = t + fcpTime(m->attrOr("start", "0s")) - fcpTime(m->attrOr("offset", "0s"));
                        if (std::string(k) == "audio") audioOnly = true;
                        return true;
                    }
                for (const auto& c : e->children)
                    if ((c->name == "gap" || c->name == "spine") &&
                        find(c.get(), t + fcpTime(c->attrOr("start", "0s")) - fcpTime(c->attrOr("offset", "0s"))))
                        return true;
                return false;
            };
            find(it, start);
        }
        if (n == "audio") audioOnly = true;
        auto a = ctx.assets.find(ref);
        if (a == ctx.assets.end()) {
            rep.warnings.push_back("clip '" + it->attrOr("name") + "' references unknown media '" + ref + "'");
        } else if (dur > Rational(0)) {
            noteMedia(rep, a->second.path);
            clip = mediaClip(a->second.path, it->attrOr("name"), timelinePos, dur, inner - a->second.start);
            if (!a->second.video) audioOnly = true;
            clip->useVideo = !audioOnly;
            clip->useAudio = a->second.audio && (audioOnly || lane == 0);
            if (audioOnly && lane == 0) lane = -1;
        }
    } else if (n == "title") {
        NodePtr node = NodeRegistry::instance().create("fx.generate.text");
        std::string text;
        if (const Element* te = it->child("text"))
            for (const Element* ts : te->childrenNamed("text-style")) text += ts->text;
        node->setString("text", text);
        node->setVec2("position", {seq.width * 0.5f, seq.height * 0.5f});
        if (const Element* def = it->child("text-style-def"))
            if (const Element* ts = def->child("text-style")) {
                if (const std::string* f = ts->attr("font")) node->setString("font", *f);
                node->setFloat("size", float(num(ts->attrOr("fontSize", "63"), 63)) * seq.height / 1080.0f);
                std::istringstream col(ts->attrOr("fontColor", "1 1 1 1"));
                Color c(1, 1, 1, 1);
                col >> c.r >> c.g >> c.b >> c.a;
                node->setColor("fill", Color(srgbToLinear(c.r), srgbToLinear(c.g), srgbToLinear(c.b), c.a));
                if (ts->attrOr("bold") == "1") node->setFloat("weight", 4);
            }
        clip = generatorClip(node, it->attrOr("name", "Title"), timelinePos, dur);
    } else if (n == "ref-clip" || n == "sync-clip" || n == "mc-clip") {
        rep.warnings.push_back(n + " '" + it->attrOr("name") + "' (compound/multicam) is not supported yet; left as a gap");
    }
    if (clip) {
        clip->enabled = it->attrOr("enabled", "1") != "0";
        fcpAdjust(it, *clip, seq);
        fcpFilters(it, *clip, ctx, rep);
        if (pendingTr) {
            clip->transitionIn = pendingTr;
            ++rep.transitions;
        }
        place(seq, lane < 0 ? TrackType::Audio : TrackType::Video, size_t(lane < 0 ? -lane - 1 : lane), clip);
        ++rep.clips;
    }
    pendingTr.reset();
    // Connected clips and nested storylines.
    fcpWalk(it, timelinePos, start, lane, seq, ctx, rep, false);
}

void fcpWalk(const Element* container, Rational containerPos, Rational containerStart, int lane, Sequence& seq, const FcpCtx& ctx,
             ImportReport& rep, bool isSpine) {
    std::optional<Transition> pendingTr;
    static const std::set<std::string> kinds = {"asset-clip", "clip", "video", "audio", "title", "gap", "ref-clip", "sync-clip", "mc-clip"};
    for (const auto& c : container->children) {
        if (c->name == "spine") {  // secondary storyline
            const int l = int(inum(c->attrOr("lane", "0")));
            fcpWalk(c.get(), containerPos + fcpTime(c->attrOr("offset", "0s")) - containerStart, Rational(0), lane + l, seq, ctx, rep, true);
            continue;
        }
        if (c->name == "transition") {
            std::string tt = transitionForAdobe(c->attrOr("name", "Cross Dissolve"));
            if (tt.empty()) tt = "transition.dissolve";
            pendingTr = Transition{tt, fcpTime(c->attrOr("duration", "1s"))};
            continue;
        }
        if (!kinds.count(c->name)) continue;
        const bool connected = !isSpine;
        if (connected && !c->attr("lane")) continue;  // e.g. the <video> inside a <clip> container
        const int l = connected ? int(inum(c->attrOr("lane", "0"))) : lane;
        const Rational pos = containerPos + fcpTime(c->attrOr("offset", "0s")) - containerStart;
        if (c->name == "gap") {
            pendingTr.reset();
            fcpWalk(c.get(), pos, fcpTime(c->attrOr("start", "0s")), l, seq, ctx, rep, false);
            continue;
        }
        fcpItem(c.get(), pos, l, seq, ctx, rep, pendingTr);
    }
}

void findSequences(const Element* e, std::vector<std::pair<std::string, const Element*>>& out, const std::string& projectName) {
    for (const auto& c : e->children) {
        if (c->name == "sequence") out.push_back({projectName, c.get()});
        else findSequences(c.get(), out, c->name == "project" ? c->attrOr("name", projectName) : projectName);
    }
}

} // namespace

Result<ProjectPtr> importFcpxml(const std::string& text, const std::string& baseDir, ImportReport& rep) {
    auto doc = xml::parse(text);
    if (!doc) return doc.error();
    const Element* root = doc.value().root.get();
    if (root->name != "fcpxml") return makeError("not an FCPXML file (no <fcpxml>)");
    FcpCtx ctx;
    ctx.baseDir = baseDir;
    if (const Element* res = root->child("resources")) {
        for (const auto& r : res->children) {
            const std::string id = r->attrOr("id");
            if (r->name == "format") {
                const Rational fd = fcpTime(r->attrOr("frameDuration", "1/25s"));
                ctx.formatRate[id] = fd.num > 0 ? validRate(fd.inverse()) : Rational(25);
                ctx.formatSize[id] = {int(inum(r->attrOr("width", "1920"))), int(inum(r->attrOr("height", "1080")))};
            } else if (r->name == "asset") {
                FcpAsset a;
                std::string src = r->attrOr("src");
                if (const Element* mr = r->child("media-rep")) src = mr->attrOr("src", src);
                a.path = resolveMediaPath(fileUrlToPath(src), baseDir);
                a.start = fcpTime(r->attrOr("start", "0s"));
                a.video = r->attrOr("hasVideo", "1") == "1";
                a.audio = r->attrOr("hasAudio", "0") == "1";
                ctx.assets[id] = a;
            } else if (r->name == "effect") {
                ctx.effects[id] = r->attrOr("name");
            }
        }
    }
    std::vector<std::pair<std::string, const Element*>> seqs;
    findSequences(root, seqs, "Sequence");
    if (seqs.empty()) return makeError("FCPXML contains no sequence");
    auto project = std::make_shared<Project>();
    for (auto& [name, se] : seqs) {
        const std::string fmt = se->attrOr("format");
        const Rational fps = ctx.formatRate.count(fmt) ? ctx.formatRate[fmt] : Rational(25);
        auto [w, h] = ctx.formatSize.count(fmt) ? ctx.formatSize[fmt] : std::pair<int, int>{1920, 1080};
        auto seq = project->addSequence(name, w, h, FrameRate{fps});
        if (const Element* spine = se->child("spine"))
            fcpWalk(spine, Rational(0), fcpTime(se->attrOr("tcStart", "0s")), 0, *seq, ctx, rep, true);
        if (seq->videoTracks.empty()) trackAt(*seq, TrackType::Video, 0);
        ++rep.sequences;
    }
    project->name = seqs.front().first;
    return project;
}

std::string exportFcpxml(const Sequence& seq) {
    if (!seq.markers.empty())
        QD_INFO("FCPXML export: {} sequence marker(s) not written (FCPXML keeps markers on clips, not on the sequence)", seq.markers.size());
    const Rational fps = seq.frameRate.fps, fd = fps.inverse();
    Element root;
    root.name = "fcpxml";
    root.set("version", "1.10");
    Element& res = root.add("resources");
    res.add("format").set("id", "r1").set("frameDuration", fcpTimeStr(fd)).set("width", std::to_string(seq.width))
        .set("height", std::to_string(seq.height)).set("colorSpace", "1-1-1 (Rec. 709)");
    std::map<std::string, std::string> assetIds;
    std::map<std::string, Rational> assetLen;
    std::map<std::string, bool> assetVideo;
    auto allTracks = seq.videoTracks;
    allTracks.insert(allTracks.end(), seq.audioTracks.begin(), seq.audioTracks.end());
    bool hasTitles = false;
    for (const auto& t : allTracks)
        for (const auto& c : t->clips) {
            if (c->kind == Clip::Kind::Generator) hasTitles = true;
            if (c->kind != Clip::Kind::Media) continue;
            assetLen[c->mediaPath] = std::max(assetLen[c->mediaPath], c->sourceIn + c->duration);
            assetVideo[c->mediaPath] = assetVideo[c->mediaPath] || c->useVideo;
        }
    int rid = 2;
    for (auto& [path, len] : assetLen) {
        const std::string id = "r" + std::to_string(rid++);
        assetIds[path] = id;
        Element& a = res.add("asset");
        a.set("id", id).set("name", fs::path(path).stem().string()).set("start", "0s").set("duration", fcpTimeStr(len))
            .set("hasVideo", assetVideo[path] ? "1" : "0").set("hasAudio", "1").set("format", "r1").set("audioSources", "1").set("audioChannels", "2");
        a.add("media-rep").set("kind", "original-media").set("src", pathToFileUrl(absoluteMediaPath(path)));
    }
    const std::string titleId = "r" + std::to_string(rid++);
    if (hasTitles)
        res.add("effect").set("id", titleId).set("name", "Basic Title")
            .set("uid", ".../Titles.localized/Bumper:Opener.localized/Basic Title.localized/Basic Title.moti");

    Element& sq = root.add("library").add("event").set("name", "FilmDraft Pro 2027").add("project").set("name", seq.name)
                      .add("sequence");
    sq.set("format", "r1").set("duration", fcpTimeStr(seq.duration())).set("tcStart", "0s").set("tcFormat", "NDF")
        .set("audioLayout", "stereo").set("audioRate", "48k");
    Element& spine = sq.add("spine");

    int styleNo = 0;
    auto writeClip = [&](Element& parent, const Clip& c, Rational offset, int lane) -> Element* {
        Element* e = nullptr;
        if (c.kind == Clip::Kind::Media) {
            e = &parent.add("asset-clip");
            e->set("ref", assetIds[c.mediaPath]).set("name", c.name).set("start", fcpTimeStr(c.sourceIn));
            if (!c.useVideo) e->set("audioRole", "dialogue");
        } else if (c.kind == Clip::Kind::Generator) {
            NodePtr text;
            if (c.generator)
                for (const auto& [id, n] : c.generator->nodes())
                    if (n->typeName() == "fx.generate.text") text = n;
            if (!text) return nullptr;
            e = &parent.add("title");
            e->set("ref", titleId).set("name", c.name.empty() ? "Title" : c.name).set("start", "0s");
            const std::string sid = "ts" + std::to_string(++styleNo);
            e->add("text").addText("text-style", text->getString("text")).set("ref", sid);
            const Color fc = text->getColor("fill", Rational(0));
            char col[96];
            std::snprintf(col, sizeof col, "%.4f %.4f %.4f %.4f", linearToSrgb(fc.r), linearToSrgb(fc.g), linearToSrgb(fc.b), fc.a);
            e->add("text-style-def").set("id", sid).add("text-style").set("font", text->getString("font"))
                .set("fontSize", std::to_string(text->getFloat("size", Rational(0)) * 1080.0f / float(seq.height)))
                .set("fontColor", col).set("alignment", "center");
        } else {
            return nullptr;
        }
        e->set("offset", fcpTimeStr(offset)).set("duration", fcpTimeStr(c.duration));
        if (lane != 0) e->set("lane", std::to_string(lane));
        if (!c.enabled) e->set("enabled", "0");
        const Vec2 p = c.motion.position.staticValue(), s = c.motion.scale.staticValue();
        if (p.x != 0 || p.y != 0 || s.x != 1 || s.y != 1 || c.motion.rotation.staticValue() != 0) {
            char pos[64], sc[64];
            std::snprintf(pos, sizeof pos, "%g %g", p.x / seq.height * 100.0f, -p.y / seq.height * 100.0f);
            std::snprintf(sc, sizeof sc, "%g %g", s.x, s.y);
            e->add("adjust-transform").set("position", pos).set("scale", sc)
                .set("rotation", std::to_string(-c.motion.rotation.staticValue()));
        }
        if (c.motion.opacity.staticValue() != 1) e->add("adjust-blend").set("amount", std::to_string(c.motion.opacity.staticValue()));
        if (c.volumeDb.staticValue() != 0) e->add("adjust-volume").set("amount", std::to_string(c.volumeDb.staticValue()) + "dB");
        for (const auto& n : c.effects) {
            const std::string* an = adobeNameOf(n->typeName());
            Element& f = e->add("filter-video");
            f.set("name", an ? *an : n->typeName());
            for (const auto& [key, prm] : n->params())
                if (prm.type == Param::Type::Float) f.add("param").set("name", prm.label).set("key", key).set("value", std::to_string(prm.f.staticValue()));
        }
        return e;
    };

    // Primary storyline = V1 with gaps; every spine element remembers its range for connected clips.
    struct SpineEl { Element* el; Rational pos, start, end; };
    std::vector<SpineEl> spineEls;
    Rational cursor(0);
    const Rational total = seq.duration();
    auto addGap = [&](Rational from, Rational to) {
        Element& g = spine.add("gap");
        g.set("name", "Gap").set("offset", fcpTimeStr(from)).set("start", "0s").set("duration", fcpTimeStr(to - from));
        spineEls.push_back({&g, from, Rational(0), to});
    };
    if (!seq.videoTracks.empty())
        for (const Clip* c : sortedClips(*seq.videoTracks[0])) {
            if (c->start > cursor) addGap(cursor, c->start);
            if (c->transitionIn)
                spine.add("transition").set("name", transitionAdobeName(c->transitionIn->type)).set("offset", fcpTimeStr(c->start))
                    .set("duration", fcpTimeStr(c->transitionIn->duration));
            Element* e = writeClip(spine, *c, c->start, 0);
            if (!e) { addGap(c->start, c->end()); cursor = c->end(); continue; }
            spineEls.push_back({e, c->start, c->kind == Clip::Kind::Media ? c->sourceIn : Rational(0), c->end()});
            cursor = c->end();
        }
    if (cursor < total || spineEls.empty()) addGap(cursor, std::max(total, cursor + fd));

    auto connect = [&](const Clip& c, int lane) {
        for (auto& s : spineEls)
            if (c.start >= s.pos && c.start < s.end) {
                writeClip(*s.el, c, s.start + (c.start - s.pos), lane);
                return;
            }
    };
    for (size_t i = 1; i < seq.videoTracks.size(); ++i)
        for (const Clip* c : sortedClips(*seq.videoTracks[i])) connect(*c, int(i));
    for (size_t i = 0; i < seq.audioTracks.size(); ++i)
        for (const Clip* c : sortedClips(*seq.audioTracks[i])) connect(*c, -int(i) - 1);
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE fcpxml>\n" + xml::write(root, false);
}

// ============================================================================================
// CMX 3600 EDL
// ============================================================================================
namespace {

bool isDropRate(Rational fps) { return fps.den == 1001 && (fps.num == 30000 || fps.num == 60000); }

int64_t tcToFrames(const std::string& tc, Rational fps) {
    int h = 0, m = 0, s = 0, f = 0;
    char sep = ':';
    if (std::sscanf(tc.c_str(), "%d:%d:%d%c%d", &h, &m, &s, &sep, &f) != 5) return -1;
    // Timecode fields have fixed ranges; anything outside them is not a timecode.
    if (h < 0 || h > 99 || m < 0 || m > 59 || s < 0 || s > 59 || f < 0 || f > 999) return -1;
    const int base = int(std::lround(fps.toDouble()));
    if (base <= 0) return -1;  // a rate below half a frame per second has no timecode
    int64_t total = ((int64_t(h) * 60 + m) * 60 + s) * base + f;
    if (sep == ';' || (sep == '.' && isDropRate(fps))) {
        const int drop = base == 60 ? 4 : 2;
        const int64_t mins = int64_t(h) * 60 + m;
        total -= drop * (mins - mins / 10);
    }
    return total;
}

std::string framesToTc(int64_t fr, Rational fps) {
    const int base = int(std::lround(fps.toDouble()));
    if (base <= 0) return "00:00:00:00";
    const bool drop = isDropRate(fps);
    if (drop) {
        const int d = base == 60 ? 4 : 2;
        const int64_t per10 = int64_t(base) * 600 - d * 9, perMin = int64_t(base) * 60 - d;
        const int64_t tens = fr / per10, rem = fr % per10;
        fr += d * 9 * tens + (rem > d ? d * ((rem - d) / perMin) : 0);
    }
    const int f = int(fr % base);
    int64_t s = fr / base;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02d:%02d:%02d%c%02d", int(s / 3600), int((s / 60) % 60), int(s % 60), drop ? ';' : ':', f);
    return buf;
}

} // namespace

Result<ProjectPtr> importEdl(const std::string& text, FrameRate rate, ImportReport& rep) {
    std::istringstream in(text);
    std::string line, title = "EDL";
    Rational fps = validRate(rate.fps);
    if (size_t qr = text.find("QD RATE:"); qr != std::string::npos) {  // our own exports carry the exact rate
        std::string r = xml::trim(text.substr(qr + 8, text.find('\n', qr) - qr - 8));
        size_t sl = r.find('/');
        fps = validRate(sl == std::string::npos ? Rational(inum(r, 25)) : Rational(inum(r.substr(0, sl)), std::max<int64_t>(1, inum(r.substr(sl + 1)))));
    }
    struct Ev { std::string reel, track, trans; int64_t tdur = 0, si = 0, so = 0, ri = 0, ro = 0; std::string clipName, source; };
    std::vector<Ev> events;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = xml::trim(line);
        if (t.empty()) continue;
        if (t.rfind("TITLE:", 0) == 0) { title = xml::trim(t.substr(6)); continue; }
        if (t.rfind("FCM:", 0) == 0) {
            if (t.find("NON") == std::string::npos && t.find("DROP") != std::string::npos && fps.den == 1 && text.find("QD RATE:") == std::string::npos)
                fps = Rational(30000, 1001);
            continue;
        }
        if (t[0] == '*') {
            if (events.empty()) continue;
            auto val = [&](const char* key) { size_t p = t.find(key); return p == std::string::npos ? std::string() : xml::trim(t.substr(p + std::strlen(key))); };
            if (t.find("FROM CLIP NAME:") != std::string::npos) {
                if (events.back().trans == "C") events.back().clipName = val("FROM CLIP NAME:");  // dissolves: name the incoming clip
            } else if (t.find("TO CLIP NAME:") != std::string::npos) {
                events.back().clipName = val("TO CLIP NAME:");
            }
            if (t.find("SOURCE FILE:") != std::string::npos) events.back().source = val("SOURCE FILE:");
            continue;
        }
        if (!std::isdigit(static_cast<unsigned char>(t[0]))) {
            if (t.rfind("M2", 0) == 0) rep.warnings.push_back("speed change (M2) ignored: " + t);
            continue;
        }
        std::istringstream ls(t);
        std::vector<std::string> tok;
        for (std::string w; ls >> w;) tok.push_back(w);
        if (tok.size() < 8) continue;
        Ev e;
        e.reel = tok[1];
        e.track = tok[2];
        e.trans = tok[3];
        size_t k = 4;
        if (e.trans != "C" && tok.size() >= 9) e.tdur = inum(tok[k++]);
        e.si = tcToFrames(tok[k], fps);
        e.so = tcToFrames(tok[k + 1], fps);
        e.ri = tcToFrames(tok[k + 2], fps);
        e.ro = tcToFrames(tok[k + 3], fps);
        if (e.si < 0 || e.so < 0 || e.ri < 0 || e.ro < 0) { rep.warnings.push_back("bad timecode: " + t); continue; }
        events.push_back(e);
    }
    if (events.empty()) return makeError("EDL has no events");
    int64_t minRec = events.front().ri;
    for (auto& e : events) minRec = std::min(minRec, e.ri);
    // Record times usually start at 01:00:00:00: subtract the whole hour the edit starts in.
    const std::string firstTc = framesToTc(minRec, fps);
    const int64_t recBase = tcToFrames(firstTc.substr(0, 2) + ":00:00" + (isDropRate(fps) ? ";" : ":") + "00", fps);
    const Rational fd = fps.inverse();

    auto project = std::make_shared<Project>();
    project->name = title;
    auto seq = project->addSequence(title, 1920, 1080, FrameRate{fps});
    for (const Ev& e : events) {
        if (e.ro <= e.ri) continue;  // zero-length "from" side of a dissolve
        std::string path = !e.source.empty() ? e.source : !e.clipName.empty() ? e.clipName : e.reel;
        noteMedia(rep, path);
        const std::string tr = e.track;
        const bool hasV = tr.find('V') != std::string::npos || tr == "B";
        const bool hasA = tr.find('A') != std::string::npos || tr == "B";
        int aIdx = 0;
        if (tr.size() >= 2 && tr[0] == 'A' && std::isdigit(static_cast<unsigned char>(tr[1]))) aIdx = std::max(0, tr[1] - '1');
        auto make = [&]() {
            auto c = mediaClip(path, e.clipName, Rational(e.ri - recBase) * fd, Rational(e.ro - e.ri) * fd, Rational(e.si) * fd);
            if (e.trans == "D" || (e.trans.size() > 1 && e.trans[0] == 'W')) {
                c->transitionIn = Transition{e.trans == "D" ? "transition.dissolve" : "transition.wipe", Rational(std::max<int64_t>(1, e.tdur)) * fd};
                if (e.trans[0] == 'W') rep.warnings.push_back("wipe " + e.trans + " mapped to a linear wipe");
                ++rep.transitions;
            }
            return c;
        };
        if (hasV) {
            auto c = make();
            c->useAudio = false;
            place(*seq, TrackType::Video, 0, c);
            ++rep.clips;
        }
        if (hasA) {
            auto c = make();
            c->useVideo = false;
            place(*seq, TrackType::Audio, size_t(aIdx), c);
            ++rep.clips;
        }
    }
    rep.sequences = 1;
    return project;
}

std::string exportEdl(const Sequence& seq) {
    if (!seq.markers.empty())
        QD_INFO("EDL export: {} sequence marker(s) not written (CMX 3600 has no markers)", seq.markers.size());
    const Rational fps = seq.frameRate.fps;
    const int64_t recBase = tcToFrames(isDropRate(fps) ? "01:00:00;00" : "01:00:00:00", fps);
    std::ostringstream o;
    o << "TITLE: " << seq.name << "\n";
    o << "FCM: " << (isDropRate(fps) ? "DROP FRAME" : "NON-DROP FRAME") << "\n\n";
    bool rateWritten = false;
    std::string notes;
    int ev = 0;
    auto line = [&](const std::string& track, const std::string& trans, int64_t tdur, int64_t si, int64_t so, int64_t ri, int64_t ro) {
        char buf[160];
        if (trans == "C")
            std::snprintf(buf, sizeof buf, "%03d  AX       %-5s C        %s %s %s %s\n", ev, track.c_str(), framesToTc(si, fps).c_str(),
                          framesToTc(so, fps).c_str(), framesToTc(ri + recBase, fps).c_str(), framesToTc(ro + recBase, fps).c_str());
        else
            std::snprintf(buf, sizeof buf, "%03d  AX       %-5s %-4s %03lld %s %s %s %s\n", ev, track.c_str(), trans.c_str(), (long long)tdur,
                          framesToTc(si, fps).c_str(), framesToTc(so, fps).c_str(), framesToTc(ri + recBase, fps).c_str(),
                          framesToTc(ro + recBase, fps).c_str());
        o << buf;
    };
    auto emit = [&](const Track& t, const std::string& trackCode, bool video) {
        const Clip* prev = nullptr;
        for (const Clip* c : sortedClips(t)) {
            if (c->kind != Clip::Kind::Media || (video && !c->useVideo)) { prev = nullptr; continue; }
            ++ev;
            const int64_t si = frames(c->sourceIn, fps), so = frames(c->sourceIn + c->duration, fps);
            const int64_t ri = frames(c->start, fps), ro = frames(c->end(), fps);
            if (c->transitionIn && prev && prev->end() == c->start) {
                const int64_t pso = frames(prev->sourceIn + prev->duration, fps);
                line(trackCode, "C", 0, pso, pso, ri, ri);
                const bool wipe = c->transitionIn->type.find("wipe") != std::string::npos;
                line(trackCode, wipe ? "W001" : "D", frames(c->transitionIn->duration, fps), si, so, ri, ro);
                o << "* FROM CLIP NAME: " << prev->name << "\n* TO CLIP NAME: " << c->name << "\n";
            } else {
                line(trackCode, "C", 0, si, so, ri, ro);
                o << "* FROM CLIP NAME: " << c->name << "\n";
            }
            o << "* SOURCE FILE: " << c->mediaPath << "\n";
            if (!rateWritten) {  // comments must belong to an event in CMX 3600
                o << "* QD RATE: " << fps.num << "/" << fps.den << "\n";
                rateWritten = true;
            }
            o << "\n";
            prev = c;
        }
    };
    if (!seq.videoTracks.empty()) emit(*seq.videoTracks[0], "V", true);
    for (size_t i = 1; i < seq.videoTracks.size(); ++i)
        if (!seq.videoTracks[i]->clips.empty())
            notes += "* NOTE: video track V" + std::to_string(i + 1) + " is not representable in CMX 3600 (single video track)\n";
    for (size_t i = 0; i < seq.audioTracks.size() && i < 4; ++i) emit(*seq.audioTracks[i], i == 0 ? "A" : "A" + std::to_string(i + 1), false);
    std::string out = o.str();
    if (!notes.empty() && ev > 0) {  // attach to the last event
        while (!out.empty() && out.back() == '\n') out.pop_back();
        out += "\n" + notes + "\n";
    }
    return out;
}

// ============================================================================================
// OpenTimelineIO (.otio JSON)
// ============================================================================================
namespace {

Json rt(Time t, Rational fps) {
    Json j = Json::object();
    j["OTIO_SCHEMA"] = "RationalTime.1";
    j["rate"] = fps.toDouble();
    j["value"] = (t * fps).toDouble();
    return j;
}
Json range(Time start, Time dur, Rational fps) {
    Json j = Json::object();
    j["OTIO_SCHEMA"] = "TimeRange.1";
    j["start_time"] = rt(start, fps);
    j["duration"] = rt(dur, fps);
    return j;
}
Rational rtValue(const Json& j, Rational fps) {
    const double rate = j.at("rate").asNumber(fps.toDouble()), value = j.at("value").asNumber(0);
    return fromSeconds(rate > 0 ? value / rate : 0, fps);
}

} // namespace

std::string exportOtio(const Sequence& seq) {
    const Rational fps = seq.frameRate.fps;
    Json tl = Json::object();
    tl["OTIO_SCHEMA"] = "Timeline.1";
    tl["name"] = seq.name;
    Json meta = Json::object();
    Json qd = Json::object();
    qd["width"] = seq.width;
    qd["height"] = seq.height;
    meta["qassimz_draft"] = qd;
    tl["metadata"] = meta;
    tl["global_start_time"] = nullptr;
    Json stack = Json::object();
    stack["OTIO_SCHEMA"] = "Stack.1";
    stack["name"] = "tracks";
    Json children = Json::array();
    auto track = [&](const Track& t, const char* kind) {
        Json tj = Json::object();
        tj["OTIO_SCHEMA"] = "Track.1";
        tj["name"] = t.name;
        tj["kind"] = kind;
        tj["enabled"] = !t.muted;
        Json items = Json::array();
        Rational cursor(0);
        for (const Clip* c : sortedClips(t)) {
            if (c->start > cursor) {
                Json g = Json::object();
                g["OTIO_SCHEMA"] = "Gap.1";
                g["source_range"] = range(Rational(0), c->start - cursor, fps);
                items.push(std::move(g));
            }
            if (c->transitionIn) {
                Json tr = Json::object();
                tr["OTIO_SCHEMA"] = "Transition.1";
                tr["transition_type"] = c->transitionIn->type == "transition.dissolve" ? "SMPTE_Dissolve" : "Custom_Transition";
                Json tm = Json::object();
                tm["qassimz_type"] = c->transitionIn->type;
                tr["metadata"] = tm;
                tr["in_offset"] = rt(Rational(0), fps);
                tr["out_offset"] = rt(c->transitionIn->duration, fps);
                items.push(std::move(tr));
            }
            Json cj = Json::object();
            cj["OTIO_SCHEMA"] = "Clip.2";
            cj["name"] = c->name;
            cj["enabled"] = c->enabled;
            cj["source_range"] = range(c->kind == Clip::Kind::Media ? c->sourceIn : Rational(0), c->duration, fps);
            Json refs = Json::object();
            Json ref = Json::object();
            if (c->kind == Clip::Kind::Media) {
                ref["OTIO_SCHEMA"] = "ExternalReference.1";
                ref["target_url"] = pathToFileUrl(absoluteMediaPath(c->mediaPath));
            } else {
                ref["OTIO_SCHEMA"] = "GeneratorReference.1";
                ref["generator_kind"] = c->kind == Clip::Kind::Generator ? "qassimz_generator"
                                      : c->kind == Clip::Kind::Nested  ? "qassimz_nested_sequence"
                                                                       : "qassimz_draft_link";
                Json p = Json::object();
                if (c->generator) {
                    Json nodes = Json::array();
                    for (const auto& [id, n] : c->generator->nodes()) nodes.push(n->toJson());
                    p["nodes"] = nodes;
                }
                if (c->kind == Clip::Kind::Linked) p["linked_path"] = c->linkedPath;
                if (c->kind == Clip::Kind::Nested) p["nested_sequence"] = Json(c->nestedSequence);
                ref["parameters"] = p;
            }
            refs["DEFAULT_MEDIA"] = ref;
            cj["media_references"] = refs;
            cj["active_media_reference_key"] = "DEFAULT_MEDIA";
            Json effects = Json::array();
            for (const auto& n : c->effects) {
                Json e = Json::object();
                e["OTIO_SCHEMA"] = "Effect.1";
                const std::string* an = adobeNameOf(n->typeName());
                e["effect_name"] = an ? *an : n->typeName();
                Json em = Json::object();
                em["qassimz_node"] = n->toJson();
                e["metadata"] = em;
                effects.push(std::move(e));
            }
            cj["effects"] = effects;
            Json cm = Json::object();
            Json q = Json::object();
            q["opacity"] = c->motion.opacity.staticValue();
            q["volume_db"] = c->volumeDb.staticValue();
            q["use_video"] = c->useVideo;
            q["use_audio"] = c->useAudio;
            const Vec2 mp = c->motion.position.staticValue(), ms = c->motion.scale.staticValue();
            q["position"] = Json(Json::Array{Json(mp.x), Json(mp.y)});
            q["scale"] = Json(Json::Array{Json(ms.x), Json(ms.y)});
            q["rotation"] = c->motion.rotation.staticValue();
            cm["qassimz_draft"] = q;
            cj["metadata"] = cm;
            items.push(std::move(cj));
            cursor = c->end();
        }
        tj["children"] = items;
        children.push(std::move(tj));
    };
    for (const auto& t : seq.videoTracks) track(*t, "Video");
    for (const auto& t : seq.audioTracks) track(*t, "Audio");
    stack["children"] = children;
    // Sequence markers on the tracks stack, as OTIO's Marker.2 (name, comment, colour, marked range).
    Json markers = Json::array();
    for (const Marker& mk : seq.markers) {
        Json mj = Json::object();
        mj["OTIO_SCHEMA"] = "Marker.2";
        mj["name"] = mk.name;
        mj["comment"] = mk.comment;
        std::string colour = mk.color;
        std::ranges::transform(colour, colour.begin(), [](unsigned char ch) { return char(std::toupper(ch)); });
        mj["color"] = colour;
        mj["marked_range"] = range(mk.time, mk.duration, fps);
        mj["metadata"] = Json::object();
        markers.push(std::move(mj));
    }
    stack["markers"] = markers;
    tl["tracks"] = stack;
    return tl.dump(2);
}

Result<ProjectPtr> importOtio(const std::string& text, ImportReport& rep) {
    auto pj = Json::parse(text);
    if (!pj) return pj.error();
    const Json& tl = pj.value();
    const std::string schema = tl.at("OTIO_SCHEMA").asString();
    if (schema.rfind("Timeline.", 0) != 0) return makeError("not an OpenTimelineIO timeline (OTIO_SCHEMA=" + schema + ")");
    // Frame rate: first RationalTime we find.
    Rational fps(25);
    std::function<bool(const Json&)> findRate = [&](const Json& j) {
        if (j.isObject()) {
            if (j.at("OTIO_SCHEMA").asString().rfind("RationalTime", 0) == 0) {
                const double r = j.at("rate").asNumber(25);
                fps = rateFromDouble(r);
                return true;
            }
            for (const auto& [k, v] : j.asObject())
                if (findRate(v)) return true;
        } else if (j.isArray()) {
            for (const auto& v : j.asArray())
                if (findRate(v)) return true;
        }
        return false;
    };
    findRate(tl.at("tracks"));
    int w = 1920, h = 1080;
    if (tl.at("metadata").contains("qassimz_draft")) {
        w = int(tl.at("metadata").at("qassimz_draft").at("width").asInt(1920));
        h = int(tl.at("metadata").at("qassimz_draft").at("height").asInt(1080));
    }
    auto project = std::make_shared<Project>();
    project->name = tl.at("name").asString().empty() ? "OTIO" : tl.at("name").asString();
    auto seq = project->addSequence(project->name, w, h, FrameRate{fps});
    size_t vIdx = 0, aIdx = 0;
    for (const Json& tj : tl.at("tracks").at("children").asArray()) {
        if (tj.at("OTIO_SCHEMA").asString().rfind("Track.", 0) != 0) {
            rep.warnings.push_back("nested stack not supported yet; skipped");
            continue;
        }
        const bool audio = tj.at("kind").asString() == "Audio";
        const size_t index = audio ? aIdx++ : vIdx++;
        TrackPtr track = trackAt(*seq, audio ? TrackType::Audio : TrackType::Video, index);
        track->name = tj.at("name").asString().empty() ? track->name : tj.at("name").asString();
        track->muted = !tj.at("enabled").asBool(true);
        Rational cursor(0);
        std::optional<Transition> pending;
        for (const Json& it : tj.at("children").asArray()) {
            const std::string s = it.at("OTIO_SCHEMA").asString();
            if (s.rfind("Transition.", 0) == 0) {
                std::string type = "transition.dissolve";
                if (it.at("metadata").contains("qassimz_type")) type = it.at("metadata").at("qassimz_type").asString();
                const Rational d = rtValue(it.at("in_offset"), fps) + rtValue(it.at("out_offset"), fps);
                pending = Transition{type, d > Rational(0) ? d : fps.inverse()};
                continue;
            }
            const Json& sr = it.at("source_range");
            const Rational st = sr.isObject() ? rtValue(sr.at("start_time"), fps) : Rational(0);
            const Rational dur = sr.isObject() ? rtValue(sr.at("duration"), fps) : Rational(0);
            if (s.rfind("Gap.", 0) == 0) { cursor = cursor + dur; pending.reset(); continue; }
            if (s.rfind("Clip.", 0) != 0) {
                rep.warnings.push_back(s + " not supported; left as a gap");
                cursor = cursor + dur;
                continue;
            }
            const Json* ref = nullptr;
            if (it.contains("media_references")) {
                const std::string key = it.at("active_media_reference_key").asString().empty() ? "DEFAULT_MEDIA" : it.at("active_media_reference_key").asString();
                if (it.at("media_references").contains(key)) ref = &it.at("media_references").at(key);
            } else if (it.contains("media_reference")) {
                ref = &it.at("media_reference");
            }
            ClipPtr clip;
            const std::string rs = ref ? ref->at("OTIO_SCHEMA").asString() : "";
            if (rs.rfind("ExternalReference", 0) == 0) {
                const std::string path = fileUrlToPath(ref->at("target_url").asString());
                noteMedia(rep, path);
                clip = mediaClip(path, it.at("name").asString(), cursor, dur, st);
            } else if (rs.rfind("GeneratorReference", 0) == 0 && ref->at("parameters").contains("nodes")) {
                auto g = std::make_shared<NodeGraph>();
                for (const Json& nj : ref->at("parameters").at("nodes").asArray())
                    if (NodePtr n = nodeFromJson(nj)) g->setOutput(g->add(n));
                clip = std::make_shared<Clip>();
                clip->kind = Clip::Kind::Generator;
                clip->name = it.at("name").asString();
                clip->start = cursor;
                clip->duration = dur;
                clip->generator = g;
            } else {
                rep.warnings.push_back("clip '" + it.at("name").asString() + "' has no usable media reference; left as a gap");
            }
            if (clip && dur > Rational(0)) {
                clip->enabled = it.at("enabled").asBool(true);
                if (it.at("metadata").contains("qassimz_draft")) {
                    const Json& q = it.at("metadata").at("qassimz_draft");
                    clip->motion.opacity.set(float(q.at("opacity").asNumber(1)));
                    clip->volumeDb.set(float(q.at("volume_db").asNumber(0)));
                    clip->useVideo = q.at("use_video").asBool(true);
                    clip->useAudio = q.at("use_audio").asBool(true);
                    auto v2 = [&](const char* k, Vec2 def) {
                        if (!q.contains(k) || q.at(k).size() < 2) return def;
                        return Vec2{float(q.at(k).asArray()[0].asNumber()), float(q.at(k).asArray()[1].asNumber())};
                    };
                    clip->motion.position.set(v2("position", {0, 0}));
                    clip->motion.scale.set(v2("scale", {1, 1}));
                    clip->motion.rotation.set(float(q.at("rotation").asNumber(0)));
                } else {
                    clip->useVideo = !audio;
                    clip->useAudio = audio;
                }
                if (it.contains("effects"))
                    for (const Json& e : it.at("effects").asArray()) {
                        NodePtr n;
                        if (e.at("metadata").contains("qassimz_node")) n = nodeFromJson(e.at("metadata").at("qassimz_node"));
                        else {
                            const std::string t = videoEffectForAdobe(e.at("effect_name").asString());
                            if (!t.empty()) n = NodeRegistry::instance().create(t);
                        }
                        if (n) { clip->effects.push_back(n); ++rep.effectsMapped; }
                        else { ++rep.effectsUnmapped; rep.warnings.push_back("effect '" + e.at("effect_name").asString() + "' has no equivalent yet"); }
                    }
                if (pending) { clip->transitionIn = pending; ++rep.transitions; }
                track->clips.push_back(clip);
                ++rep.clips;
            }
            pending.reset();
            cursor = cursor + dur;
        }
    }
    // Markers on the tracks stack (and on the timeline itself, where some tools put them).
    for (const Json* holder : {&tl.at("tracks"), &tl})
        if (holder->isObject() && holder->contains("markers") && holder->at("markers").isArray())
            for (const Json& mj : holder->at("markers").asArray()) {
                const Json& mr = mj.at("marked_range");
                if (!mr.isObject()) continue;
                Marker mk;
                mk.time = rtValue(mr.at("start_time"), fps);
                mk.duration = rtValue(mr.at("duration"), fps);
                mk.name = mj.at("name").asString();
                mk.comment = mj.at("comment").asString();
                std::string colour = mj.at("color").asString();
                std::ranges::transform(colour, colour.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
                if (!colour.empty()) mk.color = colour;
                seq->markers.push_back(std::move(mk));
            }
    std::ranges::sort(seq->markers, {}, &Marker::time);
    rep.sequences = 1;
    return project;
}

// ============================================================================================
// Premiere Pro project (.prproj) - best effort
// ============================================================================================
// A .prproj is gzip-compressed XML: a flat list of objects with ObjectID / ObjectUID attributes
// that reference each other through ObjectRef / ObjectURef. Times are "ticks" (254016000000/s).
// The format is undocumented; this reader follows the structure seen in real projects and
// tolerates extra wrapper levels. Unknown things are reported, not guessed.
namespace {

constexpr double kTicks = 254016000000.0;
// Premiere times are integer ticks: kept exact (254016000000 ticks per second divides evenly by every
// broadcast frame duration), never through floating-point seconds.
Time prTime(const std::string& text) {
    if (text.empty()) return Time{};
    char* end = nullptr;
    const long long ticks = std::strtoll(text.c_str(), &end, 10);
    // Beyond a million seconds (11 days) a time is not a real edit, and exact arithmetic on it could overflow.
    constexpr long long kMaxTicks = 254016000000LL * 1000000;
    if (ticks > kMaxTicks || ticks < -kMaxTicks) return Rational(0);
    return Rational(static_cast<int64_t>(ticks), 254016000000LL);
}

struct PrIndex {
    std::map<std::string, const Element*> byId, byUid;
    void scan(const Element* e) {
        if (const std::string* id = e->attr("ObjectID")) byId[*id] = e;
        if (const std::string* u = e->attr("ObjectUID")) byUid[*u] = e;
        for (const auto& c : e->children) scan(c.get());
    }
    const Element* deref(const Element* e) const {
        for (int guard = 0; e && guard < 4; ++guard) {
            if (const std::string* r = e->attr("ObjectRef")) { auto it = byId.find(*r); e = it == byId.end() ? nullptr : it->second; }
            else if (const std::string* u = e->attr("ObjectURef")) { auto it = byUid.find(*u); e = it == byUid.end() ? nullptr : it->second; }
            else break;
        }
        return e;
    }
    // Child by name (allowing one wrapper level), then follow references.
    const Element* step(const Element* e, std::string_view name) const {
        if (!e) return nullptr;
        const Element* c = e->child(name);
        if (!c)
            for (const auto& w : e->children)
                if ((c = w->child(name))) break;
        return deref(c);
    }
    const Element* dig(const Element* e, std::initializer_list<std::string_view> names) const {
        for (auto n : names) e = step(e, n);
        return e;
    }
    // All children named `name` under `e` (dereferenced).
    std::vector<const Element*> list(const Element* e, std::string_view name) const {
        std::vector<const Element*> out;
        if (!e) return out;
        for (const Element* c : e->childrenNamed(name))
            if (const Element* d = deref(c)) out.push_back(d);
        return out;
    }
};

std::string firstText(const PrIndex& ix, const Element* e, std::initializer_list<std::string_view> path) {
    const Element* t = ix.dig(e, path);
    return t ? xml::trim(t->text) : std::string();
}

// ---- Premiere's two intrinsic video components, Motion (id 1) and Opacity (id 2) ----------------------------
// A clip's own motion and opacity live in those components, not in an effect, so they are read into the clip instead
// of being skipped with the other intrinsic filters. The numbers are the ones Premiere writes: Position and Anchor
// Point are fractions of the frame with 0.5 at the centre, Scale and Opacity are percentages.
std::map<int, const Element*> intrinsicParams(const Element* compCore, const PrIndex& ix) {
    std::map<int, const Element*> out;
    for (const Element* prm : ix.list(ix.dig(compCore, {"Params"}), "Param")) {
        std::string pid = prm->childText("ParameterID");
        if (pid.empty()) {
            if (const std::string* a = prm->attr("ParameterID"); a != nullptr) pid = *a;
        }
        if (!pid.empty()) out[std::atoi(pid.c_str())] = prm;
    }
    return out;
}

// A parameter's number: CurrentValue when Premiere wrote one, otherwise the value field of StartKeyframe
// ("<time>,<value>,...").
bool paramNumber(const Element* prm, double& out) {
    std::string text = prm->childText("CurrentValue");
    if (text.empty()) {
        const std::string sk = prm->childText("StartKeyframe");
        const size_t a = sk.find(',');
        const size_t b = a == std::string::npos ? a : sk.find(',', a + 1);
        if (a != std::string::npos && b != std::string::npos) text = sk.substr(a + 1, b - a - 1);
    }
    if (text.empty()) return false;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str()) return false;
    out = v;
    return true;
}

// A PointComponentParam's pair: "<time>,<x>:<y>,...".
bool paramPoint(const Element* prm, double& x, double& y) {
    const std::string sk = prm->childText("StartKeyframe");
    const size_t comma = sk.find(',');
    if (comma == std::string::npos) return false;
    const std::string rest = sk.substr(comma + 1);
    const size_t colon = rest.find(':');
    if (colon == std::string::npos) return false;
    char* end = nullptr;
    const double fx = std::strtod(rest.c_str(), &end);
    if (end == rest.c_str()) return false;
    const double fy = std::strtod(rest.c_str() + colon + 1, &end);
    if (end == rest.c_str() + colon + 1) return false;
    x = fx;
    y = fy;
    return true;
}

// The source frame size of a media file, which turns Premiere's Scale (a percentage of the source) into the engine's
// (a multiplier of the fit-to-frame scale). {0, 0} when the file is not here or has no video.
std::pair<int, int> probeSourceSize(const std::string& path, std::map<std::string, std::pair<int, int>>& cache) {
    if (auto it = cache.find(path); it != cache.end()) return it->second;
    std::pair<int, int> size{0, 0};
    if (auto reader = openMediaReader(path)) {
        const MediaInfo& info = reader.value()->info();
        if (info.hasVideo) size = {info.width, info.height};
    }
    cache.emplace(path, size);
    return size;
}

void readIntrinsicMotion(const Element* compCore, const PrIndex& ix, Clip& c, int frameW, int frameH,
                         const std::string& path, std::map<std::string, std::pair<int, int>>& sizes, ImportReport& rep) {
    const std::map<int, const Element*> ps = intrinsicParams(compCore, ix);
    auto at = [&ps](int id) { return ps.find(id) == ps.end() ? nullptr : ps.find(id)->second; };
    const double fw = frameW > 0 ? frameW : 1920.0, fh = frameH > 0 ? frameH : 1080.0;
    double x = 0, y = 0, v = 0;
    if (const Element* p = at(1); p != nullptr && paramPoint(p, x, y))
        c.motion.position.set({float((x - 0.5) * fw), float((y - 0.5) * fh)});
    if (const Element* p = at(2); p != nullptr && paramNumber(p, v)) {
        double sx = v / 100.0, sy = sx;
        if (const Element* q = at(3); q != nullptr && paramNumber(q, v)) sy = v / 100.0;
        // Premiere's "Uniform Scale" checkbox (parameter 4) makes Scale Width a leftover: read one value for both.
        if (const Element* u = at(4); u != nullptr && u->childText("StartKeyframe").find("true") != std::string::npos)
            sy = sx;
        // The engine's scale is a multiplier of the fit-to-frame scale; Premiere's is of the source's own pixels.
        const auto src = probeSourceSize(path, sizes);
        if (src.first > 0 && src.second > 0) {
            const double fit = std::min(fw / src.first, fh / src.second);
            if (fit > 0) {
                sx /= fit;
                sy /= fit;
            }
        } else if (std::abs(sx - 1.0) > 1e-6 || std::abs(sy - 1.0) > 1e-6) {
            rep.warnings.push_back("clip '" + c.name +
                                   "': its scale is read as Premiere wrote it, and the media is not here to check the "
                                   "source size against the frame");
        }
        c.motion.scale.set({float(sx), float(sy)});
    }
    if (const Element* p = at(5); p != nullptr && paramNumber(p, v)) c.motion.rotation.set(float(v));
    if (const Element* p = at(6); p != nullptr && paramPoint(p, x, y))
        c.motion.anchor.set({float((x - 0.5) * fw), float((y - 0.5) * fh)});
}

void readIntrinsicOpacity(const Element* compCore, const PrIndex& ix, Clip& c) {
    const std::map<int, const Element*> ps = intrinsicParams(compCore, ix);
    const auto it = ps.find(1);
    double v = 0;
    if (it != ps.end() && paramNumber(it->second, v)) c.motion.opacity.set(float(v / 100.0));
    // Blend mode: only Normal's Premiere number is known here, so a blend other than Normal is left as Normal.
}

} // namespace

namespace {
Result<ProjectPtr> importPremiereDoc(const Element* root, ImportReport& rep);
}

Result<ProjectPtr> importPremiereProject(const std::string& text, ImportReport& rep) {
    auto doc = xml::parse(text);
    if (!doc) return doc.error();
    return importPremiereDoc(doc.value().root.get(), rep);
}

namespace {
Result<ProjectPtr> importPremiereDoc(const Element* root, ImportReport& rep) {
    if (root->name != "PremiereData") return makeError("not a Premiere Pro project (no <PremiereData>)");
    PrIndex ix;
    ix.scan(root);
    auto project = std::make_shared<Project>();
    project->name = "Premiere Project";
    for (const auto& objPtr : root->children) {
        const Element* se = objPtr.get();
        if (se->name != "Sequence" || !se->child("TrackGroups")) continue;
        const std::string name = se->childText("Name", "Sequence");
        int w = 1920, h = 1080;
        Rational fps(25);
        SequencePtr seq;
        std::map<const Element*, ClipPtr> clipOfItem;  // track item object -> the clip made from it (for links)
        std::map<std::string, std::pair<int, int>> sourceSizes;  // media path -> source frame size, probed once
        for (const Element* tg : se->child("TrackGroups")->childrenNamed("TrackGroup")) {
            const Element* group = ix.deref(tg->child("Second"));
            if (!group) continue;
            const bool video = group->name == "VideoTrackGroup";
            if (!video && group->name != "AudioTrackGroup") continue;
            const Element* inner = ix.step(group, "TrackGroup");
            if (video && inner) {
                const std::string rect = inner->childText("FrameRect", group->childText("FrameRect"));
                int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                if (std::sscanf(rect.c_str(), "%d,%d,%d,%d", &x0, &y0, &x1, &y1) == 4 && x1 > x0) { w = x1 - x0; h = y1 - y0; }
                // Ticks per frame (254016000000 / fps) are far above kMaxImportNumber, so they are read on their own.
                const double tpf = std::strtod(inner->childText("FrameRate", "0").c_str(), nullptr);
                if (std::isfinite(tpf) && tpf >= kTicks / 1000 && tpf <= kTicks) {  // 1 to 1000 frames per second
                    const double f = kTicks / tpf;
                    fps = rateFromDouble(f);
                }
            }
            if (!seq) seq = project->addSequence(name, w, h, FrameRate{fps});
            const Element* tracks = ix.step(inner ? inner : group, "Tracks");
            if (!tracks) continue;
            size_t index = 0;
            for (const Element* track : ix.list(tracks, "Track")) {
                const Element* clipTrack = ix.step(track, "ClipTrack");
                const Element* items = ix.dig(clipTrack ? clipTrack : track, {"ClipItems", "TrackItems"});
                for (const Element* ti : ix.list(items, "TrackItem")) {
                    const Element* cti = ix.step(ti, "ClipTrackItem");
                    const Element* base = ix.step(cti, "TrackItem");
                    if (prTime(firstText(ix, base, {"End"})) <= prTime(firstText(ix, base, {"Start"}))) continue;
                    const Element* sub = ix.step(cti, "SubClip");
                    const Element* clipObj = ix.step(sub, "Clip");
                    const Element* clipCore = ix.step(clipObj, "Clip");
                    const Element* media = ix.dig(clipCore ? clipCore : clipObj, {"Source", "MediaSource", "Media"});
                    std::string path = media ? media->childText("ActualMediaFilePath", media->childText("FilePath")) : "";
                    const std::string clipName = sub ? sub->childText("Name") : "";
                    if (path.empty()) {
                        rep.warnings.push_back("item '" + clipName + "' has no media path (graphic/nested sequence?); skipped");
                        continue;
                    }
                    noteMedia(rep, path);
                    const Time startTime = prTime(firstText(ix, base, {"Start"}));
                    const Time endTime = prTime(firstText(ix, base, {"End"}));
                    auto c = mediaClip(path, clipName, startTime, endTime - startTime,
                                       prTime(firstText(ix, clipCore ? clipCore : clipObj, {"InPoint"})));
                    c->useVideo = video;
                    c->useAudio = !video;
                    // Effects: ComponentOwner/Components -> component chain.
                    const Element* comps = ix.dig(cti, {"ComponentOwner", "Components"});
                    const Element* chain = ix.dig(comps, {"ComponentChain", "Components"});
                    for (const Element* comp : ix.list(chain, "Component")) {
                        const Element* core = ix.step(comp, "Component");
                        const std::string match = comp->childText("MatchName", core ? core->childText("MatchName") : "");
                        std::string disp = comp->childText("DisplayName", core ? core->childText("DisplayName") : "");
                        // Premiere's own clip volume is an audio filter with no display name, marked Intrinsic and
                        // named "Internal Volume Mono/Stereo/..." (FilterMatchName).
                        const std::string filterMatch = comp->childText("FilterMatchName");
                        // Motion and Opacity are the two intrinsic components every clip carries: their parameters
                        // are the clip's own motion, so they are read into the clip instead of skipped.
                        if (match == "AE.ADBE Motion" || disp == "Motion") {
                            readIntrinsicMotion(core ? core : comp, ix, *c, w, h, path, sourceSizes, rep);
                            continue;
                        }
                        if (match == "AE.ADBE Opacity" || disp == "Opacity") {
                            readIntrinsicOpacity(core ? core : comp, ix, *c);
                            continue;
                        }
                        const bool intrinsic = (core && lower(core->childText("Intrinsic")) == "true") ||
                                               filterMatch.starts_with("Internal ");
                        if (intrinsic || disp == "Volume" || disp == "Channel Volume" || disp == "Panner")
                            continue;  // other intrinsic filters: their parameters are not read yet
                        if (disp.empty()) disp = filterMatch;
                        const std::string type = video ? videoEffectForAdobe(match.empty() ? disp : match) : audioEffectForAdobe(disp);
                        if (video) {
                            NodePtr n = type.empty() ? nullptr : NodeRegistry::instance().create(type);
                            if (!n && !disp.empty()) n = NodeRegistry::instance().create(videoEffectForAdobe(disp));
                            if (n) {
                                // Values: each parameter's CurrentValue, or the value in its StartKeyframe
                                // ("<time>,<value>,..."). Animated ones keep their first value and are reported.
                                for (const Element* prmEl : ix.list(ix.dig(core ? core : comp, {"Params"}), "Param")) {
                                    Param* prm = matchParam(*n, prmEl->childText("Name"), prmEl->childText("ParameterID"));
                                    if (!prm || prm->type != Param::Type::Float) continue;
                                    std::string text = prmEl->childText("CurrentValue");
                                    if (text.empty()) {
                                        const std::string sk = prmEl->childText("StartKeyframe");
                                        const size_t a = sk.find(','), b = a == std::string::npos ? a : sk.find(',', a + 1);
                                        if (b != std::string::npos) text = sk.substr(a + 1, b - a - 1);
                                    }
                                    char* endp = nullptr;
                                    const double v = std::strtod(text.c_str(), &endp);
                                    if (!text.empty() && endp != text.c_str() && std::isfinite(v)) prm->f.set(float(v));
                                    if (lower(prmEl->childText("IsTimeVarying")) == "true")
                                        rep.warnings.push_back("effect '" + disp + "': keyframes of '" + prmEl->childText("Name") +
                                                               "' are not read yet; its first value was used");
                                }
                                c->effects.push_back(n);
                                ++rep.effectsMapped;
                            }
                            else { ++rep.effectsUnmapped; rep.warnings.push_back("effect '" + (disp.empty() ? match : disp) + "' has no equivalent yet"); }
                        } else {
                            auto a = type.empty() ? nullptr : AudioEffectRegistry::instance().create(type);
                            if (a) { c->audioEffects.push_back(a); ++rep.effectsMapped; }
                            else { ++rep.effectsUnmapped; rep.warnings.push_back("audio effect '" + disp + "' has no equivalent yet"); }
                        }
                    }
                    place(*seq, video ? TrackType::Video : TrackType::Audio, index, c);
                    clipOfItem[ti] = c;
                    ++rep.clips;
                }
                // Transitions: ClipTrack/TransitionItems -> Video/AudioTransitionTrackItem. Ours belong to the clip
                // that arrives at the cut and start there, so a centred one keeps its length and moves to the cut;
                // one with no clip arriving (a fade out at a clip's tail) has no equivalent yet.
                const Element* trItems = ix.dig(clipTrack ? clipTrack : track, {"TransitionItems", "TrackItems"});
                for (const Element* tio : ix.list(trItems, "TrackItem")) {
                    const Element* tti = ix.step(tio, "TransitionTrackItem");
                    const Element* span = ix.step(tti, "TrackItem");
                    if (!tti || !span) continue;
                    const Time tStart = prTime(firstText(ix, span, {"Start"})), tEnd = prTime(firstText(ix, span, {"End"}));
                    if (tEnd <= tStart) continue;
                    const std::string display = tti->childText("DisplayName"), match = tti->childText("MatchName");
                    const Time cut = tStart + prTime(tti->childText("Alignment", "0"));
                    const auto& list = video ? seq->videoTracks : seq->audioTracks;
                    ClipPtr incoming;
                    if (index < list.size())
                        for (const ClipPtr& c : list[index]->clips)
                            if (c->start == cut) incoming = c;
                    if (!incoming) {
                        rep.warnings.push_back("transition '" + display + "' with no clip after it (a fade out) has no equivalent yet; skipped");
                        continue;
                    }
                    std::string type = transitionForAdobe(match.empty() ? display : match);
                    if (type.empty()) type = transitionForAdobe(display);
                    if (type.empty()) {
                        rep.warnings.push_back("transition '" + display + "' has no equivalent yet; a dissolve was used");
                        type = "transition.dissolve";
                    }
                    incoming->transitionIn = Transition{type, tEnd - tStart};
                    ++rep.transitions;
                }
                ++index;
            }
        }
        // Links (the video and audio of one shot): Sequence/PersistentGroupContainer/LinkContainer/Links -> Link
        // objects, each listing its track items under TrackItemGroup/TrackItems.
        const Element* links = ix.dig(se, {"PersistentGroupContainer", "LinkContainer", "Links"});
        for (const Element* link : ix.list(links, "Link")) {
            std::vector<ClipPtr> members;
            for (const Element* item : ix.list(ix.dig(link, {"TrackItemGroup", "TrackItems"}), "TrackItem"))
                if (auto it = clipOfItem.find(item); it != clipOfItem.end()) members.push_back(it->second);
            if (members.size() < 2) continue;
            const ObjectId group = generateId();
            for (const ClipPtr& m : members) m->linkGroup = group;
        }
        if (seq) ++rep.sequences;
    }
    if (project->sequences.empty()) return makeError("no sequences found in the Premiere project");
    rep.warnings.push_back("Premiere .prproj: sequences, tracks, clips and effects are read; check titles, nests and keyframes");
    return project;
}
} // namespace

// ============================================================================================
// .prproj through qcore-interchange (stage 5 of the qassimz-core merge)
// ============================================================================================
// Reading: qcore's reader checks the gzip container (CRC-32 and ISIZE) and the 64 MiB limit before any XML is
// parsed, and refuses a damaged or oversized file; our importer then maps the verified XML (effects by Adobe
// name), and qcore's model adds what ours does not read (sequence markers) and its list of what was not carried.
// Writing: a fresh .prproj from qcore's writer, from the sequence converted to qcore's exact integer ticks.
namespace {
constexpr int64_t kPrTicks = qcore::interchange::kTicksPerSecond;

int64_t toPrTicks(Time t) {
    const int64_t q = kPrTicks / t.den, r = kPrTicks % t.den;
    return t.num * q + (t.num * r) / t.den;
}
Time fromPrTicks(int64_t ticks) { return Rational(ticks, kPrTicks); }

Result<ProjectPtr> importPrprojFile(const std::string& path, ImportReport& rep) {
    std::error_code ec;
    const auto size = fs::file_size(utf8Path(path), ec);
    if (ec) return makeError("file not found: " + path);
    if (size > qcore::interchange::kMaxPrprojUncompressedBytes) return makeError("Premiere project larger than 64 MiB: " + path);
    std::ifstream in(utf8Path(path), std::ios::binary);
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), {}};
    auto model = qcore::interchange::read_prproj(bytes);
    if (!model.has_value()) return makeError("Premiere project refused: " + model.error().message);
    const auto& m = model.value();
    auto doc = xml::parse(m.preserved_prproj_xml);
    if (!doc) return doc.error();
    auto project = importPremiereDoc(doc.value().root.get(), rep);
    if (!project) return project;
    for (const auto& qs : m.sequences)
        for (const auto& seq : project.value()->sequences) {
            if (seq->name != qs.name || !seq->markers.empty()) continue;
            for (const auto& qm : qs.markers) {
                Marker mk;
                mk.time = fromPrTicks(qm.position_ticks);
                mk.duration = fromPrTicks(qm.duration_ticks);
                mk.name = qm.name;
                mk.comment = qm.comment;
                seq->markers.push_back(std::move(mk));
            }
            std::ranges::sort(seq->markers, [](const Marker& a, const Marker& b) { return a.time < b.time; });
            break;
        }
    for (const auto& d : m.report.dropped)
        rep.warnings.push_back("not carried over: " + d.kind + (d.location.empty() ? "" : " at " + d.location) +
                               (d.detail.empty() ? "" : " (" + d.detail + ")"));
    return project;
}

} // namespace

namespace {

// What exportPrproj() cannot put in a Premiere project. The writer it drives carries media (path, size, rate,
// channels), tracks, clips with in/out and link groups, the values of the effects it has a Premiere form for, the
// incoming transition and the sequence's markers. Everything else in a sequence is either written as something
// else or left out, and the two cases are not the same size:
//
//  - a fatal loss changes what the edit is. A speed change that comes back as a plain clip, an effect whose
//    animation is flattened to one value, a title that disappears, a mix that comes back at unity: the file would
//    open in Premiere and be wrong. The export stops and names it, and writes nothing.
//  - a notice is content that is left out and would be missed, but does not change the meaning of the rest (a
//    clip marker, keyframed motion written as its first value, a blend mode other than Normal, an effect this writer
//    has no Premiere form for). It is reported and the export goes ahead, because the project around it is still the
//    edit.
//
// Both are reported through PrprojExportOptions::losses, so a caller can show them; only the fatal ones stop the
// file.
class PrprojLosses {
public:
    void fatal(const std::string& kind, const std::string& where, const std::string& detail = {}) {
        record(m_fatal, kind, where, detail);
    }
    void notice(const std::string& kind, const std::string& where, const std::string& detail = {}) {
        record(m_notice, kind, where, detail);
    }
    bool hasFatal() const { return !m_fatal.empty(); }
    bool any() const { return hasFatal() || !m_notice.empty(); }

    // One line per kind of loss, fatal first. Ordered by kind, so the same sequence always reads the same way.
    std::vector<std::string> lines() const {
        std::vector<std::string> out;
        for (const auto& [kind, place] : m_fatal) out.push_back(describe(kind, place));
        for (const auto& [kind, place] : m_notice) out.push_back(describe(kind, place));
        return out;
    }

    std::string fatalMessage() const {
        std::string s =
            "Premiere project export stopped: this sequence holds content the .prproj writer cannot carry, and "
            "writing it without that content would produce a project that does not match the edit. Nothing was "
            "written.";
        for (const auto& [kind, place] : m_fatal) s += "\n  - " + describe(kind, place);
        return s;
    }

private:
    struct Place {
        std::string where;   // the first place it occurs
        std::string detail;  // what it is there
        int count = 0;
    };
    static void record(std::map<std::string, Place>& into, const std::string& kind, const std::string& where,
                       const std::string& detail) {
        Place& p = into[kind];
        if (p.count++ == 0) {
            p.where = where;
            p.detail = detail;
        }
    }
    static std::string describe(const std::string& kind, const Place& p) {
        std::string s = kind;
        if (!p.where.empty()) {
            s += " (" + p.where;
            if (p.count > 1) s += ", and " + std::to_string(p.count - 1) + " more place(s)";
            s += ")";
        }
        if (!p.detail.empty()) s += ": " + p.detail;
        return s;
    }
    std::map<std::string, Place> m_fatal, m_notice;
};

std::string formatDb(float db) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%+.1f dB", double(db));
    return buf;
}

// "V2 clip 'Shot A'": where a loss is, in the words Premiere uses for the timeline.
std::string clipPlace(const char* trackKind, size_t index, const Clip& c) {
    std::string s = std::string(trackKind) + std::to_string(index + 1) + " clip '";
    s += c.name.empty() ? std::string("(unnamed)") : c.name;
    return s + "'";
}

void scanClipForPrproj(const Clip& c, const std::string& place, PrprojLosses& out) {
    if (c.kind != Clip::Kind::Media) {
        const char* what = c.kind == Clip::Kind::Generator ? "generator/title clip"
                           : c.kind == Clip::Kind::Nested  ? "nested sequence clip"
                                                            : "Draft Link clip";
        out.fatal(std::string(what) + " has no Premiere form in this writer and would be left out", place);
    }
    if (c.kind == Clip::Kind::Media && c.mediaPath.empty())
        out.fatal("clip names no media file and would be left out", place);
    if (c.hasTimeRemap()) {
        std::string detail;
        if (!c.timeRemap.empty()) detail = "speed is keyframed";
        else if (c.reverse) detail = "the clip is reversed";
        else {
            char buf[32];
            std::snprintf(buf, sizeof buf, "speed %.4g", c.speed.toDouble());
            detail = buf;
        }
        out.fatal(
            "speed change or time remap is not written; the clip would come back as a plain clip at its source "
            "rate, with the wrong length",
            place, detail);
    }
    // Effect parameters. The writer has a Premiere form for a fixed set of effects and writes only their numeric
    // values, so an animated parameter arrives as one value and the animation is gone.
    for (const NodePtr& fx : c.effects) {
        if (!fx) continue;
        const std::string* adobe = adobeNameOf(fx->typeName());
        if (adobe == nullptr || adobe->empty()) {
            out.notice("effect with no Premiere name is left out", place, fx->typeName());
            continue;
        }
        for (const auto& [key, prm] : fx->params())
            if (prm.f.isAnimated() || prm.v2.isAnimated() || prm.c.isAnimated())
                out.fatal("keyframed effect parameter would be written as one static value and the animation lost",
                          place, *adobe + " / " + prm.label);
    }
    // Audio the writer does not model at all.
    if (!c.audioEffects.empty())
        out.fatal("clip audio effect is not written; the sound would come back unprocessed", place,
                  std::to_string(c.audioEffects.size()) + " effect(s)");
    if (c.volumeDb.isAnimated())
        out.fatal("keyframed clip level would be written as one static value", place);
    else if (c.volumeDb.staticValue() != 0.0f)
        out.fatal("clip level is not written; the sound would come back at unity", place,
                  formatDb(c.volumeDb.staticValue()));
    if (c.pan != 0.0f) out.fatal("clip pan is not written", place);
    // Content the writer leaves out that does not change the meaning of the rest. Motion and opacity are written now,
    // so only what cannot be is reported: their animation, and a blend mode other than Normal.
    if (c.motion.position.isAnimated() || c.motion.scale.isAnimated() || c.motion.rotation.isAnimated() ||
        c.motion.anchor.isAnimated() || c.motion.opacity.isAnimated())
        out.notice("keyframed motion or opacity is written as its first value, and the animation is lost", place);
    if (c.motion.blend != BlendMode::Normal)
        out.notice("clip blend mode is written as Normal", place, blendModeName(c.motion.blend));
    if (!c.markers.empty())
        out.notice("clip marker is not written", place, std::to_string(c.markers.size()) + " marker(s)");
    if (!c.enabled) out.notice("a disabled clip is written as an enabled one", place);
}

void scanSequenceForPrproj(const Sequence& seq, PrprojLosses& out) {
    auto scanTracks = [&out](const std::vector<TrackPtr>& tracks, const char* trackKind) {
        for (size_t i = 0; i < tracks.size(); ++i) {
            const Track& t = *tracks[i];
            const std::string where = std::string(trackKind) + std::to_string(i + 1) + " track";
            for (const ClipPtr& c : t.clips) scanClipForPrproj(*c, clipPlace(trackKind, i, *c), out);
            if (!t.audioEffects.empty())
                out.fatal("audio track effect is not written; the mix would come back unprocessed", where,
                          std::to_string(t.audioEffects.size()) + " effect(s)");
            if (t.volumeDb.isAnimated() || t.volumeDb.staticValue() != 0.0f)
                out.fatal("track level is not written; the mix would come back at unity", where, formatDb(t.volumeDb.valueAt(Time{})));
            if (t.pan.isAnimated() || t.pan.staticValue() != 0.0f) out.fatal("track pan is not written", where);
            if (t.output || !t.sends.empty()) out.fatal("a track's output or send to a submix is not written", where);
            if (t.muted) out.notice("a muted track is written unmuted", where);
            if (t.solo) out.notice("a soloed track is written without solo", where);
        }
    };
    scanTracks(seq.videoTracks, "V");
    scanTracks(seq.audioTracks, "A");
    if (!seq.mix->audioEffects.empty() || seq.mix->volumeDb.isAnimated() || seq.mix->volumeDb.staticValue() != 0.0f || seq.mix->pan.staticValue() != 0.0f)
        out.fatal("the mix track's effects and level are not written", "Mix");
}

} // namespace

Result<std::vector<uint8_t>> exportPrproj(const Sequence& seq, const PrprojExportOptions& options) {
    namespace qi = qcore::interchange;
    PrprojLosses losses;
    scanSequenceForPrproj(seq, losses);
    // Refuse before doing the work: a fatal loss means the file would not be the edit.
    if (losses.hasFatal() && !options.allowLossy) {
        if (options.losses != nullptr) *options.losses = losses.lines();
        return makeError(losses.fatalMessage());
    }
    qi::timeline_project out;
    out.name = seq.name;
    out.source_format = "prproj";
    std::map<std::string, std::string> mediaIds;  // path -> id
    // What each file holds: Premiere builds a master clip per stream, so a file with no audio must not get one.
    // Read from the file when it is on this machine; otherwise from how the timeline uses it (any video use =
    // video, any audio use = audio), with the channel count left unknown (the writer then assumes stereo).
    std::map<std::string, std::pair<bool, bool>> used;  // path -> {used as video, used as audio}
    for (const auto* tracks : {&seq.videoTracks, &seq.audioTracks})
        for (const TrackPtr& t : *tracks)
            for (const ClipPtr& c : t->clips)
                if (c->kind == Clip::Kind::Media && !c->mediaPath.empty()) {
                    auto& u = used[c->mediaPath];
                    u.first = u.first || (t->type == TrackType::Video && c->useVideo);
                    u.second = u.second || (t->type == TrackType::Audio || c->useAudio);
                }
    auto mediaFor = [&](const Clip& c) -> std::string {
        auto [it, added] = mediaIds.try_emplace(c.mediaPath, "media-" + std::to_string(mediaIds.size() + 1));
        if (added) {
            qi::media_ref mr;
            mr.id = it->second;
            mr.name = utf8String(utf8Path(c.mediaPath).filename());
            mr.path = c.mediaPath;
            std::error_code ec;
            if (fs::exists(utf8Path(c.mediaPath), ec)) {
                if (auto reader = openMediaReader(c.mediaPath)) {
                    const MediaInfo& info = reader.value()->info();
                    mr.has_video = info.hasVideo;
                    mr.has_audio = info.hasAudio;
                    mr.audio_channels = static_cast<std::uint32_t>(std::max(0, info.channels));
                    mr.audio_sample_rate = static_cast<std::uint32_t>(std::max(0, info.sampleRate));
                    mr.width = static_cast<std::uint32_t>(std::max(0, info.width));
                    mr.height = static_cast<std::uint32_t>(std::max(0, info.height));
                    if (info.frameRate.fps.num > 0 && info.frameRate.fps.den > 0)
                        mr.video_frame_ticks = toPrTicks(info.frameRate.fps.inverse());
                    mr.duration_ticks = toPrTicks(info.duration);
                }
            } else {
                mr.has_video = used[c.mediaPath].first;
                mr.has_audio = used[c.mediaPath].second;
            }
            out.media.push_back(std::move(mr));
        }
        auto& mr = *std::ranges::find(out.media, it->second, &qi::media_ref::id);
        mr.duration_ticks = std::max(mr.duration_ticks, toPrTicks(c.sourceIn + c.duration * c.speed));
        return it->second;
    };
    std::map<ObjectId, std::uint32_t> linkGroups;  // the engine's link groups, numbered 1, 2, ... for the file
    qi::sequence qs;
    qs.id = "sequence-1";
    qs.name = seq.name;
    qs.fps = {seq.frameRate.fps.num, seq.frameRate.fps.den};
    qs.frame_width = static_cast<std::uint32_t>(std::max(1, seq.width));
    qs.frame_height = static_cast<std::uint32_t>(std::max(1, seq.height));
    int clipNo = 0;
    auto addTracks = [&](const std::vector<TrackPtr>& tracks, qi::track_kind kind) {
        for (size_t i = 0; i < tracks.size(); ++i) {
            qi::track qt;
            qt.kind = kind;
            qt.index = static_cast<std::uint32_t>(i);
            qt.name = tracks[i]->name;
            qt.id = (kind == qi::track_kind::video ? "V" : "A") + std::to_string(i + 1);
            for (const ClipPtr& c : tracks[i]->clips) {
                if (c->kind != Clip::Kind::Media || c->mediaPath.empty()) continue;  // reported by scanSequenceForPrproj
                qi::clip_item ci;
                ci.id = "clip-" + std::to_string(++clipNo);
                ci.name = c->name;
                ci.media_id = mediaFor(*c);
                ci.start_ticks = toPrTicks(c->start);
                ci.end_ticks = toPrTicks(c->end());
                ci.in_ticks = toPrTicks(c->sourceIn);
                ci.out_ticks = toPrTicks(c->sourceIn + c->duration * c->speed);
                if (c->linkGroup != 0)
                    ci.link_group = linkGroups.try_emplace(c->linkGroup, std::uint32_t(linkGroups.size() + 1)).first->second;
                // Motion and opacity, in the units the writer turns into Premiere's Motion (component 1) and
                // Opacity (component 2). Animation is written as its first value; scanClipForPrproj has reported it.
                if (kind == qi::track_kind::video) {
                    // An animated property is written as its value at the clip's start (its first keyframe), which is
                    // what scanClipForPrproj has already reported as a loss of the animation.
                    auto first = [](const auto& p) {
                        return p.isAnimated() ? p.valueAt(Rational(0)) : p.staticValue();
                    };
                    ci.motion.pos_x = first(c->motion.position).x;
                    ci.motion.pos_y = first(c->motion.position).y;
                    ci.motion.scale_x = first(c->motion.scale).x;
                    ci.motion.scale_y = first(c->motion.scale).y;
                    ci.motion.rotation = first(c->motion.rotation);
                    ci.motion.anchor_x = first(c->motion.anchor).x;
                    ci.motion.anchor_y = first(c->motion.anchor).y;
                    ci.motion.opacity = first(c->motion.opacity);
                    // Normal is the only blend mode whose Premiere number is known (18, measured); any other one has
                    // already been reported, and a guessed number would change the look of the clip.
                    ci.motion.blend = 18;
                    ci.motion.animated = c->motion.position.isAnimated() || c->motion.scale.isAnimated() ||
                                         c->motion.rotation.isAnimated() || c->motion.anchor.isAnimated() ||
                                         c->motion.opacity.isAnimated();
                }
                // Video effects, by their Adobe name, with their numeric values (the writer puts the ones whose
                // Premiere form it knows into that form).
                if (kind == qi::track_kind::video)
                    for (const NodePtr& fx : c->effects) {
                        const std::string* adobe = fx ? adobeNameOf(fx->typeName()) : nullptr;
                        if (!adobe || adobe->empty()) continue;
                        qi::effect_ref er;
                        er.name = *adobe;
                        er.enabled = fx->enabled();
                        for (const auto& [key, prm] : fx->params())
                            if (prm.type == Param::Type::Float)
                                er.numeric_params.push_back({prm.label, double(prm.f.staticValue()), {}});
                        ci.effects.push_back(std::move(er));
                    }
                if (c->transitionIn) {
                    // Ours start at the cut and run into the clip (Premiere: Alignment 0).
                    qi::transition_ref tr;
                    tr.name = transitionAdobeName(c->transitionIn->type);
                    tr.start_ticks = toPrTicks(c->start);
                    tr.duration_ticks = toPrTicks(c->transitionIn->duration);
                    tr.cut_offset_ticks = 0;
                    qt.transitions.push_back(std::move(tr));
                }
                qt.clips.push_back(std::move(ci));
            }
            qs.tracks.push_back(std::move(qt));
        }
    };
    addTracks(seq.videoTracks, qi::track_kind::video);
    addTracks(seq.audioTracks, qi::track_kind::audio);
    for (const Marker& mk : seq.markers)
        qs.markers.push_back({mk.name, toPrTicks(mk.time), toPrTicks(mk.duration), mk.comment});
    qs.duration_ticks = toPrTicks(seq.duration());
    out.sequences.push_back(std::move(qs));
    qi::bin all;
    all.id = "bin-1";
    all.name = seq.name;
    for (const auto& mr : out.media) all.item_ids.push_back(mr.id);
    out.bins.push_back(std::move(all));
    qi::import_report written;
    auto bytes = qi::write_prproj(out, written);
    if (!bytes.has_value()) return makeError("Premiere project export failed: " + bytes.error().message);
    // The writer's own account of what it could not write, on top of what the sequence scan found.
    for (const auto& d : written.dropped)
        losses.notice("the writer left out " + d.kind, d.location, d.detail);
    if (options.losses != nullptr) *options.losses = losses.lines();
    if (losses.any())
        for (const std::string& line : losses.lines()) QD_WARN("prproj export: {}", line);
    return std::move(bytes).take_value();
}

// ============================================================================================
// File entry points
// ============================================================================================
Format formatFromPath(const std::string& path) {
    const std::string ext = lower(fs::path(path).extension().string());
    if (ext == ".xml") return Format::FCP7Xml;
    if (ext == ".fcpxml") return Format::FCPXML;
    if (ext == ".edl") return Format::EDL;
    if (ext == ".otio") return Format::OTIO;
    if (ext == ".prproj") return Format::PremiereProject;
    return Format::Auto;
}

const char* formatName(Format f) {
    switch (f) {
    case Format::FCP7Xml: return "Final Cut Pro 7 XML (Premiere)";
    case Format::FCPXML: return "FCPXML";
    case Format::EDL: return "CMX 3600 EDL";
    case Format::OTIO: return "OpenTimelineIO";
    case Format::PremiereProject: return "Premiere Pro project";
    case Format::Auto: return "auto";
    }
    return "?";
}

Result<ProjectPtr> importFile(const std::string& path, ImportReport* report, Format format) {
    ImportReport local;
    ImportReport& rep = report ? *report : local;
    if (format == Format::Auto) format = formatFromPath(path);
    const std::string base = fs::path(path).parent_path().string();
    if (format == Format::PremiereProject) return importPrprojFile(path, rep);
    std::error_code ec;
    if (!fs::exists(utf8Path(path), ec)) return makeError("file not found: " + path);
    // The door: one limit for every interchange file, checked against the file's own size before anything is read.
    std::string text;
    std::string readError;
    if (!qcore::base::read_file_whole(path, qcore::base::kMaxInterchangeBytes, text, readError))
        return makeError(readError);
    if (format == Format::FCP7Xml) {
        if (text.find("<fcpxml") != std::string::npos) return importFcpxml(text, base, rep);
        return importFcp7Xml(text, base, rep);
    }
    if (format == Format::FCPXML) return importFcpxml(text, base, rep);
    if (format == Format::EDL) return importEdl(text, FrameRate{Rational(25)}, rep);
    if (format == Format::OTIO) return importOtio(text, rep);
    return makeError("unknown interchange format: " + path);
}

Result<void> exportSequence(const Project&, const Sequence& seq, const std::string& path, Format format,
                            const PrprojExportOptions& prproj) {
    if (format == Format::Auto) format = formatFromPath(path);
    std::string out;
    if (format == Format::PremiereProject) {
        auto bytes = exportPrproj(seq, prproj);
        if (!bytes) return bytes.error();
        out.assign(bytes.value().begin(), bytes.value().end());
    } else switch (format) {
    case Format::FCP7Xml: out = exportFcp7Xml(seq); break;
    case Format::FCPXML: out = exportFcpxml(seq); break;
    case Format::EDL: out = exportEdl(seq); break;
    case Format::OTIO: out = exportOtio(seq); break;
    default: return makeError("cannot export to this format: " + path);
    }
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) return makeError("cannot write " + path);
        f << out;
        if (!f) return makeError("write failed " + path);
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) return makeError(ec.message());
    return {};
}

} // namespace qd::interchange
