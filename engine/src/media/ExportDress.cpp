// Draft Core engine (EffectDraft Suite) - what the Export page puts on for one file alone: another frame, another rate, a
// look, a picture, words or a timecode over it, a length to meet, a loudness to arrive at. The sequence is left as it is
// and becomes one clip of another sequence, in a copy of the project that lives as long as the export.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>

#include "qd/audio/AudioEffects.h"
#include "qd/graph/Node.h"
#include "qd/media/ExportQueue.h"
#include "qd/render/Analysis.h"
#include "qd/render/Renderer.h"

namespace qd {
namespace {
double number(const Json& j, const char* key, double rest, double least, double most) {
    const double v = j.at(key).asNumber(rest);
    return std::isfinite(v) ? std::clamp(v, least, most) : rest;
}
// One of nine places in the frame, by rows, moved by x and y: where the middle of something w x h large comes to lie.
Vec2 placeOf(const Json& j, const Sequence& s, float w, float h) {
    const int at = static_cast<int>(number(j, "place", 4, 0, 8));
    const float W = static_cast<float>(s.width), H = static_cast<float>(s.height), edge = 0.04f * H;
    const float x[] = {edge + w / 2, W / 2, W - edge - w / 2}, y[] = {edge + h / 2, H / 2, H - edge - h / 2};
    return {x[at % 3] + static_cast<float>(number(j, "x", 0, -20000, 20000)), y[at / 3] + static_cast<float>(number(j, "y", 0, -20000, 20000))};
}
std::shared_ptr<Clip> over(Sequence& s, const std::string& name, Time length) {
    auto t = std::make_shared<Track>();
    t->name = name;
    auto c = std::make_shared<Clip>();
    c->name = name;
    c->duration = length;
    c->useAudio = false;
    t->clips.push_back(c);
    s.videoTracks.push_back(t);
    return c;
}
// Which file is seen on top, from when to when: the parts of [from, to) of a sequence.
struct Part {
    Time from, to;
    ClipPtr clip;
};
std::vector<Part> filesOnTop(const Sequence& s, Time from, Time to) {
    std::vector<Time> edges{from, to};
    for (const TrackPtr& t : s.videoTracks)
        if (!t->muted)
            for (const ClipPtr& c : t->clips)
                for (const Time at : {c->start, c->end()})
                    if (at > from && at < to) edges.push_back(at);
    std::ranges::sort(edges);
    std::vector<Part> parts;
    for (std::size_t i = 0; i + 1 < edges.size(); ++i) {
        if (edges[i] == edges[i + 1]) continue;
        ClipPtr top;
        for (const TrackPtr& t : s.videoTracks)
            if (!t->muted)
                if (const ClipPtr c = t->clipAt(edges[i]); c && c->enabled && c->kind == Clip::Kind::Media) top = c;
        if (!parts.empty() && parts.back().clip == top) parts.back().to = edges[i + 1];
        else parts.push_back({edges[i], edges[i + 1], top});
    }
    return parts;
}
NodePtr effect(const char* type) { return NodeRegistry::instance().create(type); }
}  // namespace

Result<ObjectId> dressForExport(Project& project, const ExportJobRequest& req, bool* whole) {
    *whole = false;
    const Json& x = req.extras;
    const SequencePtr base = project.findSequence(req.sequenceId);
    if (!base) return makeError("sequence not found");
    if (!x.isObject()) return base->id;
    if (x.at("useProxies").asBool(false)) project.media.setUseProxies(true);
    if (const ObjectId only = x.at("onlyTrack").asU64(0)) {
        if (!base->findTrack(only)) return makeError("the audio track is not there any more");
        for (const TrackPtr& t : base->audioTracks) t->solo = t->id == only;
        base->touch();
    }
    if (x.at("noCaptions").asBool(false)) {
        for (const TrackPtr& t : base->videoTracks) t->muted = t->muted || t->name.starts_with("Subtitle") || t->name.starts_with("Caption");
        base->touch();
    }
    bool any = false;
    for (const char* key : {"width", "fps", "reframe", "look", "sdr", "limiter", "image", "text", "timecode", "tuner", "loudness"}) any = any || x.contains(key);
    if (!any) return base->id;

    const Time from = Rational(std::llround(std::max(0.0, req.from) * 1e6), 1'000'000);
    const Time to = req.to > req.from ? Rational(std::llround(req.to * 1e6), 1'000'000) : base->duration();
    if (to <= from) return makeError("there is nothing in the range");
    FrameRate rate = base->frameRate;
    if (const Json& f = x.at("fps"); f.isArray() && f.size() == 2) {
        const int64_t num = f.asArray()[0].asInt(0), den = f.asArray()[1].asInt(0);
        if (num <= 0 || den <= 0 || num > 240 * den) return makeError("the frame rate is not one a file can have");
        rate = FrameRate{Rational(num, den)};
    }
    const int width = static_cast<int>(x.at("width").asInt(base->width)), height = static_cast<int>(x.at("height").asInt(base->height));
    if (width < 16 || height < 16 || width > 16384 || height > 16384 || width % 2 || height % 2) return makeError("the frame size takes even numbers from 16 to 16384");

    // How fast it has to go to be as long as it was asked to be.
    Rational speed(1);
    if (const Json& tuner = x.at("tuner"); tuner.isObject()) {
        const double wanted = number(tuner, "seconds", 0, 0, 1e6), now = (to - from).toDouble();
        if (wanted > 0) {
            if (wanted < now * 0.5 || wanted > now * 2) return makeError("Time Tuner can make it half as long or twice as long at most");
            speed = Rational(std::llround(now / wanted * 1e6), 1'000'000);
        }
    }
    const Time length = rate.timeOfFrame(std::max<int64_t>(1, rate.frameAt((to - from) / speed + rate.timeOfFrame(1) / Rational(2))));

    const SequencePtr dress = project.addSequence(base->name, width, height, rate);
    dress->audioFormat = base->audioFormat;
    dress->multichannel = base->multichannel;
    dress->background = Color{0, 0, 0, 1};
    const auto nested = [&](bool picture) {
        auto t = std::make_shared<Track>();
        t->type = picture ? TrackType::Video : TrackType::Audio;
        t->name = picture ? "V1" : "A1";
        // Every channel of the sequence inside goes through as it is.
        if (const auto kind = base->mixFormat(); kind == audio::MixFormat::Surround) t->sound = audio::TrackSound::Surround;
        else if (kind == audio::MixFormat::Multichannel) t->sound = audio::TrackSound::Adaptive;
        auto c = std::make_shared<Clip>();
        c->kind = Clip::Kind::Nested;
        c->nestedSequence = base->id;
        c->name = base->name;
        c->sourceIn = from;
        c->duration = length;
        c->speed = speed;
        c->useVideo = picture;
        c->useAudio = !picture;
        t->clips.push_back(c);
        (picture ? dress->videoTracks : dress->audioTracks).push_back(t);
        return c;
    };
    const auto film = nested(true), sound = nested(false);
    film->frameInterpolation = static_cast<FrameInterpolation>(std::clamp<int64_t>(x.at("interpolation").asInt(0), 0, 2));
    // At 1 the whole of it is in the frame.
    const float sx = static_cast<float>(width) / static_cast<float>(base->width), sy = static_cast<float>(height) / static_cast<float>(base->height), fit = std::min(sx, sy);
    const std::string scaling = x.at("scaling").isString() ? x.at("scaling").asString() : "fit";
    if (scaling == "fill" || x.at("reframe").asBool(false)) film->motion.scale = Vec2{std::max(sx, sy) / fit, std::max(sx, sy) / fit};
    else if (scaling == "stretch") film->motion.scale = Vec2{sx / fit, sy / fit};
    if (x.at("reframe").asBool(false))
        if (auto n = effect("fx.transform.auto_reframe")) {  // what the picture is about is kept in the narrower frame
            const float shapes[] = {9.0f / 16, 1, 4.0f / 5, 16.0f / 9}, shape = static_cast<float>(width) / static_cast<float>(height);
            int best = 0;
            for (int i = 1; i < 4; ++i)
                if (std::fabs(shapes[i] - shape) < std::fabs(shapes[best] - shape)) best = i;
            n->setFloat("aspect", static_cast<float>(best + 1));
            film->effects.push_back(std::move(n));
        }
    if (const Json& look = x.at("look"); look.isObject() && !look.at("path").asString().empty()) {
        if (auto lut = effect("fx.color.lut")) {
            lut->setName(look.at("path").asString());
            lut->setFloat("intensity", static_cast<float>(number(look, "amount", 100, 0, 100) / 100));
            film->effects.push_back(std::move(lut));
        }
    }
    if (const Json& sdr = x.at("sdr"); sdr.isObject())
        if (auto n = effect("fx.video.sdr_conform")) {
            n->setFloat("brightness", static_cast<float>(number(sdr, "brightness", 100, 0, 400)));
            n->setFloat("contrast", static_cast<float>(number(sdr, "contrast", 100, 0, 200)));
            n->setFloat("soft_knee", static_cast<float>(number(sdr, "knee", 50, 0, 100)));
            film->effects.push_back(std::move(n));
        }
    if (const Json& limits = x.at("limiter"); limits.isObject())
        if (auto n = effect("fx.color.video_limiter")) {
            n->setFloat("least", static_cast<float>(number(limits, "least", 0, 0, 40)));
            n->setFloat("most", static_cast<float>(number(limits, "most", 100, 60, 110)));
            film->effects.push_back(std::move(n));
        }
    if (const Json& image = x.at("image"); image.isObject() && !image.at("path").asString().empty()) {
        const std::string path = image.at("path").asString();
        const auto info = project.media.probe(path);
        if (!info) return makeError("the overlay image could not be read: " + info.error().message);
        const auto c = over(*dress, "Image Overlay", length);
        c->kind = Clip::Kind::Media;
        c->mediaPath = path;
        const float iw = static_cast<float>(std::max(1, info.value().width)), ih = static_cast<float>(std::max(1, info.value().height));
        // Its size is a part of the frame's height; at 1 it would fill the frame.
        const float full = std::min(static_cast<float>(width) / iw, static_cast<float>(height) / ih), part = static_cast<float>(number(image, "size", 20, 1, 400) / 100);
        const float k = image.at("absolute").asBool(false) ? part : part * static_cast<float>(height) / ih;  // of its own points, or of the frame
        c->motion.scale = Vec2{k / full, k / full};
        const Vec2 at = placeOf(image, *dress, iw * k, ih * k);
        c->motion.position = Vec2{at.x - static_cast<float>(width) / 2, at.y - static_cast<float>(height) / 2};  // from the middle
        c->motion.opacity = static_cast<float>(number(image, "opacity", 100, 0, 100) / 100);
    }
    // Words over the picture: the same all along, or the name of the file that is seen, for as long as it is seen.
    const auto put = [&](const Json& words, const std::string& said, Time at, Time lasts) -> bool {
        const auto c = over(*dress, "Text Overlay", lasts);
        c->start = at;
        c->kind = Clip::Kind::Generator;
        auto n = effect("fx.generate.text");
        if (!n) return false;
        const float size = static_cast<float>(number(words, "size", 5, 0.5, 50) / 100) * static_cast<float>(height);
        n->setString("text", said);
        if (words.at("font").isString() && !words.at("font").asString().empty()) n->setString("font", words.at("font").asString());
        n->setFloat("size", std::clamp(size, 4.0f, 600.0f));
        n->setFloat("opacity", static_cast<float>(number(words, "opacity", 100, 0, 100) / 100));
        RenderContext ctx;
        ctx.width = width;
        ctx.height = height;
        float w = 0, h = size;
        if (const auto box = n->drawnBox(ctx)) w = (*box)[2] - (*box)[0], h = (*box)[3] - (*box)[1];
        n->param("position").v2 = placeOf(words, *dress, w, h);
        c->generator = std::make_shared<NodeGraph>();
        c->generator->add(n);
        c->generator->setOutput(n->id());
        return true;
    };
    // Where in the finished file a moment of the sequence comes.
    const auto placed = [&](Time t) { return std::min(length, rate.timeOfFrame(rate.frameAt((t - from) / speed + rate.timeOfFrame(1) / Rational(2)))); };
    if (const Json& words = x.at("text"); words.isObject()) {
        const auto told = [&words](const std::string& name) {
            std::string all;
            for (const std::string& one : {words.at("text").asString(), name, words.at("suffix").asString()})
                if (!one.empty()) all += (all.empty() ? "" : " ") + one;
            return all;
        };
        const int64_t format = std::clamp<int64_t>(words.at("format").asInt(0), 0, 3);  // 1 the file's name, 2 without what comes after the dot, 3 the name of the file being made
        const auto nameOf = [](const std::string& path, bool whole) {
            const auto p = std::filesystem::path(std::u8string(path.begin(), path.end()));
            const auto name = (whole ? p.filename() : p.stem()).u8string();
            return std::string(name.begin(), name.end());
        };
        if (format == 1 || format == 2) {
            for (const Part& part : filesOnTop(*base, from, to))
                if (const Time a = placed(part.from), z = placed(part.to); part.clip && z > a)
                    if (!put(words, told(nameOf(part.clip->mediaPath, format == 1)), a, z - a)) return makeError("the text cannot be drawn here");
        } else if (const std::string all = told(format == 3 ? nameOf(req.path, true) : ""); !all.empty()) {
            if (!put(words, all, Time{}, length)) return makeError("the text cannot be drawn here");
        }
    }
    if (const Json& tc = x.at("timecode"); tc.isObject()) {
        const auto label = [&]() -> NodePtr {
            auto n = effect("fx.video.timecode");
            if (!n) return n;
            const float size = static_cast<float>(number(tc, "size", 15, 1, 100));
            n->setFloat("size", size);
            n->setFloat("opacity", static_cast<float>(number(tc, "opacity", 60, 0, 100)));
            n->param("position").v2 = placeOf(tc, *dress, size / 100 * static_cast<float>(height) * 3.2f, size / 100 * static_cast<float>(height) * 0.5f);
            n->setFloat("source", 2);
            n->setFloat("field_symbol", 0);
            n->setFloat("format", static_cast<float>(number(tc, "format", 0, 0, 3)));
            const double fps = rate.fps.toDouble();
            const double shown[] = {24, 25, -1, 29.97, 30, 50, 60};
            int best = 1;
            for (int i = 0; i < 7; ++i)
                if (std::fabs(shown[i] - fps) < std::fabs(shown[best] - fps)) best = i;
            n->setFloat("time_display", static_cast<float>(best));
            return n;
        };
        if (auto n = label()) {
            const double later = std::round(number(tc, "offset", 0, -1e7, 1e7));
            if (tc.at("source").asString() == "media") {  // of the file that is seen, while it is
                for (const Part& part : filesOnTop(*base, from, to)) {
                    const Time a = placed(part.from), z = placed(part.to);
                    if (!part.clip || z <= a) continue;
                    const auto c = over(*dress, "Timecode Overlay", z - a);
                    c->start = a;
                    c->kind = Clip::Kind::Adjustment;
                    const NodePtr own = label();
                    own->setFloat("source", 1);
                    const auto frameAt = [&](Time t) { return static_cast<double>(rate.frameAt(part.clip->sourceTime(t))) + later; };
                    const double first = frameAt(part.from), last = frameAt(part.to) - static_cast<double>(rate.frameAt(z - a));
                    own->setFloat("offset", static_cast<float>(first));
                    if (std::fabs(last - first) > 1.5) own->param("offset").f.setKeyframe(Time{}, static_cast<float>(first)), own->param("offset").f.setKeyframe(z - a, static_cast<float>(last));  // faster or slower than it was shot
                    c->effects.push_back(std::move(own));
                }
            } else {
                n->setFloat("offset", static_cast<float>(static_cast<double>(rate.frameAt(from)) + later));
                dress->grade->clips.front()->effects.push_back(std::move(n));
            }
        }
    }
    dress->touch();
    if (const Json& loud = x.at("loudness"); loud.isObject()) {
        const double target = number(loud, "target", -23, -60, 0), peak = number(loud, "peak", -1, -20, 0);
        Renderer renderer(project);
        const auto now = measureLoudness(renderer, *dress);
        if (!now) return now.error();
        if (std::isfinite(now.value().integrated)) {
            sound->volumeDb = static_cast<float>(std::clamp(target - now.value().integrated, -60.0, 40.0));
            if (auto limit = AudioEffectRegistry::instance().create("afx.hard_limiter")) {
                limit->set("ceiling", static_cast<float>(peak));
                limit->set("truePeak", 1);
                dress->mix->audioEffects.push_back(std::move(limit));
            }
            dress->touch();
        }
    }
    *whole = true;
    return dress->id;
}

}  // namespace qd
