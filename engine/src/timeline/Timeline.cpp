#include "qd/timeline/Timeline.h"

#include <algorithm>

namespace qd {

// ---------------------------------------------------------------- Clip
std::shared_ptr<Clip> Clip::clone() const {
    auto r = fromJson(toJson());
    if (!r) return nullptr;
    auto c = r.value();
    c->id = generateId();
    for (auto& e : c->effects) e->setId(generateId());
    return c;
}

Json Clip::toJson() const {
    Json j = Json::object();
    j["id"] = Json(id);
    j["name"] = name;
    j["kind"] = kind == Kind::Media ? "media" : kind == Kind::Linked ? "linked" : kind == Kind::Nested ? "nested" : "generator";
    j["start"] = timeToJson(start);
    j["duration"] = timeToJson(duration);
    j["sourceIn"] = timeToJson(sourceIn);
    j["enabled"] = enabled;
    if (kind == Kind::Media) {
        j["media"] = mediaPath;
        j["useVideo"] = useVideo;
        j["useAudio"] = useAudio;
    } else if (kind == Kind::Linked) {
        j["linkedPath"] = linkedPath;
        j["linkedSequence"] = Json(linkedSequence);
        j["useVideo"] = useVideo;
        j["useAudio"] = useAudio;
    } else if (kind == Kind::Nested) {
        j["nestedSequence"] = Json(nestedSequence);
        j["useVideo"] = useVideo;
        j["useAudio"] = useAudio;
    } else if (generator) {
        j["generator"] = generator->toJson();
    }
    if (speed != Rational(1)) j["speed"] = timeToJson(speed);
    if (reverse) j["reverse"] = true;
    if (!maintainPitch) j["maintainPitch"] = false;
    Json m = Json::object();
    m["position"] = motion.position.toJson();
    m["scale"] = motion.scale.toJson();
    m["rotation"] = motion.rotation.toJson();
    m["anchor"] = motion.anchor.toJson();
    m["opacity"] = motion.opacity.toJson();
    m["blend"] = blendModeName(motion.blend);
    j["motion"] = std::move(m);
    Json fx = Json::array();
    for (const auto& e : effects) fx.push(e->toJson());
    j["effects"] = std::move(fx);
    if (transitionIn) {
        Json t = Json::object();
        t["type"] = transitionIn->type;
        t["duration"] = timeToJson(transitionIn->duration);
        j["transitionIn"] = std::move(t);
    }
    j["volumeDb"] = volumeDb.toJson();
    j["pan"] = pan;
    if (!audioEffects.empty()) {
        Json af = Json::array();
        for (const auto& e : audioEffects) af.push(e->toJson());
        j["audioEffects"] = std::move(af);
    }
    return j;
}

Result<std::shared_ptr<Clip>> Clip::fromJson(const Json& j) {
    auto c = std::make_shared<Clip>();
    c->id = j.at("id").asU64(c->id);
    c->name = j.at("name").asString();
    const std::string kindStr = j.at("kind").asString();
    c->kind = kindStr == "generator" ? Kind::Generator
              : kindStr == "linked"  ? Kind::Linked
              : kindStr == "nested"  ? Kind::Nested
                                     : Kind::Media;
    c->nestedSequence = j.at("nestedSequence").asU64();
    if (j.contains("speed")) {
        c->speed = timeFromJson(j.at("speed"));
        if (c->speed <= Rational(0)) return makeError("clip speed must be positive");
    }
    c->reverse = j.at("reverse").asBool(false);
    c->maintainPitch = j.at("maintainPitch").asBool(true);
    c->linkedPath = j.at("linkedPath").asString();
    c->linkedSequence = j.at("linkedSequence").asU64();
    c->start = timeFromJson(j.at("start"));
    c->duration = timeFromJson(j.at("duration"));
    c->sourceIn = timeFromJson(j.at("sourceIn"));
    c->enabled = j.at("enabled").asBool(true);
    c->mediaPath = j.at("media").asString();
    c->useVideo = j.at("useVideo").asBool(true);
    c->useAudio = j.at("useAudio").asBool(true);
    if (j.contains("generator")) {
        auto g = NodeGraph::fromJson(j.at("generator"));
        if (!g) return g.error();
        c->generator = std::make_shared<NodeGraph>(std::move(g.value()));
    }
    const Json& m = j.at("motion");
    if (m.isObject()) {
        c->motion.position.fromJson(m.at("position"));
        c->motion.scale.fromJson(m.at("scale"));
        c->motion.rotation.fromJson(m.at("rotation"));
        c->motion.anchor.fromJson(m.at("anchor"));
        c->motion.opacity.fromJson(m.at("opacity"));
        c->motion.blend = blendModeFromName(m.at("blend").asString());
    }
    for (const auto& ej : j.at("effects").asArray()) {
        NodePtr n = nodeFromJson(ej);
        if (!n) return makeError("unknown effect type '" + ej.at("type").asString() + "'");
        c->effects.push_back(std::move(n));
    }
    if (j.contains("transitionIn")) {
        Transition t;
        t.type = j.at("transitionIn").at("type").asString();
        t.duration = timeFromJson(j.at("transitionIn").at("duration"));
        c->transitionIn = t;
    }
    if (j.contains("volumeDb")) c->volumeDb.fromJson(j.at("volumeDb"));
    c->pan = static_cast<float>(j.at("pan").asNumber());
    for (const auto& aj : j.at("audioEffects").asArray()) {
        auto fx = audioEffectFromJson(aj);
        if (!fx) return makeError("unknown audio effect '" + aj.at("type").asString() + "'");
        c->audioEffects.push_back(fx);
    }
    return c;
}

// ---------------------------------------------------------------- Track
void Track::sortClips() {
    std::stable_sort(clips.begin(), clips.end(), [](const ClipPtr& a, const ClipPtr& b) { return a->start < b->start; });
}

ClipPtr Track::clipAt(Time t) const {
    // Later clips win when overlapping (topmost in time order), mirrors most NLEs.
    ClipPtr found;
    for (const auto& c : clips) {
        if (c->start > t) break;
        if (c->contains(t)) found = c;
    }
    return found;
}

ClipPtr Track::clipBefore(const Clip& clip) const {
    ClipPtr prev;
    for (const auto& c : clips) {
        if (c->id != clip.id && c->start < clip.start) prev = c;
    }
    return prev;
}

ClipPtr Track::findClip(ObjectId cid) const {
    for (const auto& c : clips)
        if (c->id == cid) return c;
    return nullptr;
}

bool Track::overlaps(Time s, Time e, ObjectId ignore) const {
    for (const auto& c : clips) {
        if (c->id == ignore) continue;
        if (s < c->end() && c->start < e) return true;
    }
    return false;
}

Time Track::end() const {
    Time e;
    for (const auto& c : clips) e = std::max(e, c->end());
    return e;
}

Json Track::toJson() const {
    Json j = Json::object();
    j["id"] = Json(id);
    j["name"] = name;
    j["type"] = type == TrackType::Video ? "video" : "audio";
    j["muted"] = muted;
    j["locked"] = locked;
    j["solo"] = solo;
    j["volumeDb"] = volumeDb;
    j["pan"] = pan;
    if (!audioEffects.empty()) {
        Json af = Json::array();
        for (const auto& e : audioEffects) af.push(e->toJson());
        j["audioEffects"] = std::move(af);
    }
    Json cs = Json::array();
    for (const auto& c : clips) cs.push(c->toJson());
    j["clips"] = std::move(cs);
    return j;
}

Result<std::shared_ptr<Track>> Track::fromJson(const Json& j) {
    auto t = std::make_shared<Track>();
    t->id = j.at("id").asU64(t->id);
    t->name = j.at("name").asString();
    t->type = j.at("type").asString() == "audio" ? TrackType::Audio : TrackType::Video;
    t->muted = j.at("muted").asBool();
    t->locked = j.at("locked").asBool();
    t->solo = j.at("solo").asBool();
    t->volumeDb = static_cast<float>(j.at("volumeDb").asNumber());
    t->pan = static_cast<float>(j.at("pan").asNumber());
    for (const auto& aj : j.at("audioEffects").asArray())
        if (auto fx = audioEffectFromJson(aj)) t->audioEffects.push_back(fx);
    for (const auto& cj : j.at("clips").asArray()) {
        auto c = Clip::fromJson(cj);
        if (!c) return c.error();
        t->clips.push_back(c.value());
    }
    t->sortClips();
    return t;
}

// ---------------------------------------------------------------- Sequence
Time Sequence::duration() const {
    Time d;
    for (const auto& t : videoTracks) d = std::max(d, t->end());
    for (const auto& t : audioTracks) d = std::max(d, t->end());
    return d;
}

TrackPtr Sequence::findTrack(ObjectId tid) const {
    for (const auto& t : videoTracks) if (t->id == tid) return t;
    for (const auto& t : audioTracks) if (t->id == tid) return t;
    return nullptr;
}

std::pair<TrackPtr, ClipPtr> Sequence::findClip(ObjectId cid) const {
    for (const auto* list : {&videoTracks, &audioTracks})
        for (const auto& t : *list)
            if (auto c = t->findClip(cid)) return {t, c};
    return {nullptr, nullptr};
}

Json Sequence::toJson() const {
    Json j = Json::object();
    j["id"] = Json(id);
    j["name"] = name;
    j["width"] = width;
    j["height"] = height;
    j["fps"] = timeToJson(frameRate.fps);
    j["sampleRate"] = audioFormat.sampleRate;
    j["channels"] = audioFormat.channels;
    j["background"] = valueToJson(background);
    Json v = Json::array(), a = Json::array();
    for (const auto& t : videoTracks) v.push(t->toJson());
    for (const auto& t : audioTracks) a.push(t->toJson());
    j["videoTracks"] = std::move(v);
    j["audioTracks"] = std::move(a);
    return j;
}

Result<std::shared_ptr<Sequence>> Sequence::fromJson(const Json& j) {
    auto s = std::make_shared<Sequence>();
    s->id = j.at("id").asU64(s->id);
    s->name = j.at("name").asString();
    s->width = static_cast<int>(j.at("width").asInt(1920));
    s->height = static_cast<int>(j.at("height").asInt(1080));
    s->frameRate.fps = timeFromJson(j.at("fps"));
    if (s->frameRate.fps.num <= 0) s->frameRate.fps = Rational(30);
    s->audioFormat.sampleRate = static_cast<int>(j.at("sampleRate").asInt(48000));
    s->audioFormat.channels = static_cast<int>(j.at("channels").asInt(2));
    valueFromJson(j.at("background"), s->background);
    for (const auto& tj : j.at("videoTracks").asArray()) {
        auto t = Track::fromJson(tj);
        if (!t) return t.error();
        s->videoTracks.push_back(t.value());
    }
    for (const auto& tj : j.at("audioTracks").asArray()) {
        auto t = Track::fromJson(tj);
        if (!t) return t.error();
        s->audioTracks.push_back(t.value());
    }
    return s;
}

} // namespace qd
