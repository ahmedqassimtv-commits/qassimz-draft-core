#include "qd/timeline/Timeline.h"

#include <algorithm>
#include <cmath>

namespace qd {

// ---------------------------------------------------------------- Clip
const char* markerTypeName(Marker::Type t) {
    switch (t) {
    case Marker::Type::Chapter: return "chapter";
    case Marker::Type::Segmentation: return "segmentation";
    case Marker::Type::WebLink: return "weblink";
    default: return "comment";
    }
}

bool validMarkerColor(const std::string& c) {
    for (const char* k : {"green", "red", "purple", "orange", "yellow", "white", "blue", "cyan"})
        if (c == k) return true;
    return false;
}

Json Marker::toJson() const {
    Json j = Json::object();
    j["id"] = Json(id);
    j["time"] = timeToJson(time);
    if (duration != Time{}) j["duration"] = timeToJson(duration);
    if (!name.empty()) j["name"] = name;
    if (!comment.empty()) j["comment"] = comment;
    j["color"] = color;
    j["type"] = markerTypeName(type);
    if (!url.empty()) j["url"] = url;
    return j;
}

Result<Marker> Marker::fromJson(const Json& j) {
    Marker m;
    m.id = j.at("id").asU64(m.id);
    m.time = timeFromJson(j.at("time"));
    if (j.contains("duration")) m.duration = timeFromJson(j.at("duration"));
    if (m.duration < Time{}) return makeError("marker duration cannot be negative");
    m.name = j.at("name").isString() ? j.at("name").asString() : std::string();
    m.comment = j.at("comment").isString() ? j.at("comment").asString() : std::string();
    if (j.at("color").isString()) m.color = j.at("color").asString();
    if (!validMarkerColor(m.color)) return makeError("unknown marker colour: " + m.color);
    const std::string t = j.at("type").isString() ? j.at("type").asString() : "comment";
    m.type = t == "chapter" ? Marker::Type::Chapter : t == "segmentation" ? Marker::Type::Segmentation
           : t == "weblink" ? Marker::Type::WebLink : Marker::Type::Comment;
    m.url = j.at("url").isString() ? j.at("url").asString() : std::string();
    return m;
}

namespace {
Json markersToJson(const std::vector<Marker>& ms) {
    Json a = Json::array();
    for (const auto& m : ms) a.push(m.toJson());
    return a;
}
Result<std::vector<Marker>> markersFromJson(const Json& j) {
    std::vector<Marker> out;
    if (!j.isArray()) return out;
    for (const auto& mj : j.asArray()) {
        auto m = Marker::fromJson(mj);
        if (!m) return m.error();
        out.push_back(m.value());
    }
    std::stable_sort(out.begin(), out.end(), [](const Marker& a, const Marker& b) { return a.time < b.time; });
    return out;
}
} // namespace

void Clip::shiftKeyframes(Time by) {
    if (by == Time{}) return;
    motion.position.shiftKeyframes(by);
    motion.scale.shiftKeyframes(by);
    motion.rotation.shiftKeyframes(by);
    motion.anchor.shiftKeyframes(by);
    motion.opacity.shiftKeyframes(by);
    for (auto& side : motion.crop) side.shiftKeyframes(by);
    motion.antiFlicker.shiftKeyframes(by);
    volumeDb.shiftKeyframes(by);
    for (const auto& e : effects) {
        for (const auto& [key, unused] : e->params()) {
            Param& p = e->param(key);
            p.f.shiftKeyframes(by);
            p.v2.shiftKeyframes(by);
            p.c.shiftKeyframes(by);
        }
        for (auto& m : e->masks()) m.shiftKeyframes(by);
    }
    for (const auto& e : audioEffects)
        for (const auto& [key, unused] : e->params()) e->param(key).value.shiftKeyframes(by);
}

void Clip::scaleKeyframes(double by, double later) {
    if (!(by > 0) || (by == 1 && later == 0)) return;
    moveKeyframes([by, later](Time t) { return Rational(std::llround((t.toDouble() * by + later) * 1e6), 1'000'000); });
}

void Clip::moveKeyframes(const std::function<Time(Time)>& to) {
    motion.position.moveKeyframes(to);
    motion.scale.moveKeyframes(to);
    motion.rotation.moveKeyframes(to);
    motion.anchor.moveKeyframes(to);
    motion.opacity.moveKeyframes(to);
    for (auto& side : motion.crop) side.moveKeyframes(to);
    motion.antiFlicker.moveKeyframes(to);
    volumeDb.moveKeyframes(to);
    const auto node = [&to](Node& n) {
        for (const auto& [key, unused] : n.params()) {
            Param& p = n.param(key);
            p.f.moveKeyframes(to);
            p.v2.moveKeyframes(to);
            p.c.moveKeyframes(to);
        }
        for (auto& m : n.masks()) m.moveKeyframes(to);
    };
    for (const auto& e : effects) node(*e);
    if (generator)
        for (const auto& [id, n] : generator->nodes()) node(*n);
    for (const auto& e : audioEffects)
        for (const auto& [key, unused] : e->params()) e->param(key).value.moveKeyframes(to);
}

void Clip::respond(Time from, Time to) {
    if (from == to || (intro <= 0 && outro <= 0) || !(to > Time{})) return;
    const double was = from.toDouble(), now = to.toDouble(), a = std::min(intro, was), z = std::min(outro, was - a), middle = was - a - z;
    const double stretch = middle > 1e-6 ? std::max(0.0, now - a - z) / middle : 1;
    moveKeyframes([=](Time at) {
        const double t = at.toDouble();
        const double there = t <= a ? t : t >= was - z ? t + now - was : a + (t - a) * stretch;
        return Rational(std::llround(std::max(0.0, there) * 1e6), 1'000'000);
    });
}

float Clip::fadeAt(Time local) const {
    double in = std::max(0.0, fadeIn.toDouble()), out = std::max(0.0, fadeOut.toDouble());
    const double length = duration.toDouble(), at = local.toDouble();
    if (in + out > length && in + out > 0) {
        const double k = length / (in + out);
        in *= k;
        out *= k;
    }
    double v = 1;
    if (in > 0) v = std::min(v, at / in);
    if (out > 0) v = std::min(v, (length - at) / out);
    return static_cast<float>(std::clamp(v, 0.0, 1.0));
}

std::shared_ptr<Clip> Clip::clone() const {
    auto r = fromJson(toJson());
    if (!r) return nullptr;
    auto c = r.value();
    c->id = generateId();
    for (auto& e : c->effects) e->setId(generateId());
    return c;
}

// ---------------------------------------------------------------- time remapping
namespace {
// Ramp integrals are quadratic: evaluate in double and keep 1/2^20 s resolution (well below a sample).
Time timeFromSeconds(double s) {
    constexpr int64_t kDen = int64_t(1) << 20;
    return Rational(static_cast<int64_t>(std::llround(s * double(kDen))), kDen);
}
} // namespace

// How far a ramp has come at u (0..1) of its length, and the sum of that from its beginning. The sum over all of it is a half
// whatever the bend: bending a ramp plays the same frames.
static double rampAt(double u, double bend) { return (1 - bend) * u + bend * u * u * (3 - 2 * u); }
static double rampSum(double u, double bend) { return (1 - bend) * u * u / 2 + bend * u * u * u * (1 - u / 2); }

void TimeRemapCurve::straighten(Time local) {
    for (std::size_t i = 0; i + 1 < keys.size(); ++i) {
        if (!keys[i].ramp || keys[i].bend <= 0 || local <= keys[i].at || local >= keys[i + 1].at) continue;
        const SpeedKey from = keys[i];
        const Time length = keys[i + 1].at - from.at;
        const double s0 = from.speed.toDouble(), s1 = keys[i + 1].speed.toDouble();
        keys[i].bend = 0;
        for (int k = 1; k < 8; ++k)
            keys.insert(keys.begin() + std::ptrdiff_t(i) + k, SpeedKey{from.at + length * Rational(k, 8), Rational(std::llround((s0 + (s1 - s0) * rampAt(k / 8.0, from.bend)) * 1e6), 1000000), true, 0});
        return;
    }
}

void TimeRemapCurve::normalize() {
    if (keys.empty()) return;
    std::stable_sort(keys.begin(), keys.end(), [](const SpeedKey& a, const SpeedKey& b) { return a.at < b.at; });
    std::vector<SpeedKey> out;
    for (const auto& k : keys) {
        if (!out.empty() && out.back().at == k.at) out.back() = k; // later key at the same time wins
        else out.push_back(k);
    }
    if (out.front().at > Time{}) out.insert(out.begin(), SpeedKey{Time{}, out.front().speed, false});
    while (out.size() > 1 && out[1].at <= Time{}) out.erase(out.begin()); // keys before 0: keep the last
    out.front().at = Time{};
    out.back().ramp = false; // nothing to ramp to
    keys = std::move(out);
}

Rational TimeRemapCurve::speedAt(Time l) const {
    if (keys.empty()) return Rational(1);
    size_t i = 0;
    while (i + 1 < keys.size() && keys[i + 1].at <= l) ++i;
    const SpeedKey& k = keys[i];
    if (!k.ramp || i + 1 >= keys.size() || l <= k.at) return k.speed;
    const SpeedKey& n = keys[i + 1];
    const double u = rampAt(((l - k.at) / (n.at - k.at)).toDouble(), k.bend);
    const double v = k.speed.toDouble() + (n.speed.toDouble() - k.speed.toDouble()) * u;
    return Rational(static_cast<int64_t>(std::llround(v * 1e6)), 1000000);
}

Time TimeRemapCurve::offsetAt(Time l) const {
    if (keys.empty()) return l;
    if (l < Time{}) return l * keys.front().speed; // before the clip start (head trim): first speed continues
    Time acc{};
    for (size_t i = 0; i < keys.size(); ++i) {
        const SpeedKey& k = keys[i];
        if (l <= k.at) break;
        const bool last = i + 1 >= keys.size();
        const Time segEnd = last ? l : std::min(l, keys[i + 1].at);
        const Time len = segEnd - k.at;
        if (!k.ramp || last) {
            acc += len * k.speed; // exact
        } else {
            const Time full = keys[i + 1].at - k.at;
            const double x = len.toDouble(), f = full.toDouble();
            const double s0 = k.speed.toDouble(), s1 = keys[i + 1].speed.toDouble();
            acc += timeFromSeconds(x * s0 + (s1 - s0) * f * rampSum(x / f, k.bend));
        }
        if (segEnd == l) break;
    }
    return acc;
}

double TimeRemapCurve::speedSeconds(double l) const {
    if (keys.empty()) return 1.0;
    size_t i = 0;
    while (i + 1 < keys.size() && keys[i + 1].at.toDouble() <= l) ++i;
    const SpeedKey& k = keys[i];
    if (!k.ramp || i + 1 >= keys.size() || l <= k.at.toDouble()) return k.speed.toDouble();
    const double a = k.at.toDouble(), b = keys[i + 1].at.toDouble();
    return k.speed.toDouble() + (keys[i + 1].speed.toDouble() - k.speed.toDouble()) * rampAt((l - a) / (b - a), k.bend);
}

double TimeRemapCurve::offsetSeconds(double l) const {
    if (keys.empty()) return l;
    if (l < 0) return l * keys.front().speed.toDouble();
    double acc = 0;
    for (size_t i = 0; i < keys.size(); ++i) {
        const double a = keys[i].at.toDouble();
        if (l <= a) break;
        const bool last = i + 1 >= keys.size();
        const double b = last ? l : std::min(l, keys[i + 1].at.toDouble());
        const double x = b - a, s0 = keys[i].speed.toDouble();
        if (!keys[i].ramp || last) acc += x * s0;
        else {
            const double f = keys[i + 1].at.toDouble() - a, s1 = keys[i + 1].speed.toDouble();
            acc += x * s0 + (s1 - s0) * f * rampSum(x / f, keys[i].bend);
        }
        if (b == l) break;
    }
    return acc;
}

std::pair<Time, Time> TimeRemapCurve::extent(Time duration) const {
    Time lo = offsetAt(Time{}), hi = lo;
    auto see = [&](Time l) {
        const Time o = offsetAt(l);
        lo = std::min(lo, o);
        hi = std::max(hi, o);
    };
    for (size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].at > duration) break;
        see(keys[i].at);
        // A ramp through speed 0 turns around inside the segment.
        if (keys[i].ramp && i + 1 < keys.size()) {
            const double s0 = keys[i].speed.toDouble(), s1 = keys[i + 1].speed.toDouble();
            if ((s0 < 0) != (s1 < 0)) {
                double u = 0, above = 1;  // where the ramp stands at nothing
                for (int k = 0; k < 40; ++k) (rampAt((u + above) / 2, keys[i].bend) < s0 / (s0 - s1) ? u : above) = (u + above) / 2;
                const Time z = keys[i].at + timeFromSeconds((keys[i + 1].at - keys[i].at).toDouble() * u);
                if (z < duration) see(z);
            }
        }
    }
    see(duration);
    return {lo, hi};
}

TimeRemapCurve TimeRemapCurve::slice(Time l0, Time l1) const {
    TimeRemapCurve out;
    if (keys.empty()) return out;
    if (std::ranges::any_of(keys, [](const SpeedKey& k) { return k.ramp && k.bend > 0; })) {
        TimeRemapCurve plain = *this;
        plain.straighten(l0), plain.straighten(l1);
        if (plain.keys.size() != keys.size()) return plain.slice(l0, l1);
    }
    // Start key: the speed in effect at l0, still ramping toward the next key if it was.
    size_t i = 0;
    while (i + 1 < keys.size() && keys[i + 1].at <= l0) ++i;
    SpeedKey first{Time{}, speedAt(l0), keys[i].ramp && i + 1 < keys.size() && keys[i + 1].at > l0};
    out.keys.push_back(first);
    for (size_t j = i + 1; j < keys.size(); ++j) {
        if (keys[j].at >= l1) {
            // Ramping into a key beyond the cut: end on the speed reached at l1.
            if (out.keys.back().ramp) out.keys.push_back(SpeedKey{l1 - l0, speedAt(l1), false});
            break;
        }
        SpeedKey k = keys[j];
        k.at = k.at - l0;
        out.keys.push_back(k);
    }
    out.normalize();
    return out;
}

TimeRemapCurve TimeRemapCurve::fromSourceKeys(const std::vector<std::pair<Time, Time>>& p) {
    TimeRemapCurve c;
    for (size_t i = 0; i + 1 < p.size(); ++i) {
        const Time dt = p[i + 1].first - p[i].first;
        if (dt <= Time{}) continue;
        c.keys.push_back(SpeedKey{p[i].first - p.front().first, (p[i + 1].second - p[i].second) / dt, false});
    }
    if (!c.keys.empty()) c.keys.push_back(SpeedKey{p.back().first - p.front().first, c.keys.back().speed, false});
    c.normalize();
    return c;
}

Json TimeRemapCurve::toJson() const {
    Json a = Json::array();
    for (const auto& k : keys) {
        Json o = Json::object();
        o["at"] = timeToJson(k.at);
        o["speed"] = timeToJson(k.speed);
        if (k.ramp) o["ramp"] = true;
        if (k.ramp && k.bend > 0) o["bend"] = double(k.bend);
        a.push(std::move(o));
    }
    return a;
}

TimeRemapCurve TimeRemapCurve::fromJson(const Json& j) {
    TimeRemapCurve c;
    if (!j.isArray()) return c;
    for (const auto& o : j.asArray()) c.keys.push_back(SpeedKey{timeFromJson(o.at("at")), timeFromJson(o.at("speed")), o.at("ramp").asBool(false), std::clamp(float(o.at("bend").asNumber(0)), 0.0f, 1.0f)});
    c.normalize();
    return c;
}

namespace {
const char* kindName(Clip::Kind k) {
    switch (k) {
    case Clip::Kind::Media: return "media";
    case Clip::Kind::Linked: return "linked";
    case Clip::Kind::Nested: return "nested";
    case Clip::Kind::Adjustment: return "adjustment";
    case Clip::Kind::Generator: break;
    }
    return "generator";
}
Clip::Kind kindFrom(const std::string& name) {
    return name == "generator" ? Clip::Kind::Generator : name == "linked" ? Clip::Kind::Linked : name == "nested" ? Clip::Kind::Nested
         : name == "adjustment" ? Clip::Kind::Adjustment : Clip::Kind::Media;
}
}  // namespace

double Clip::Remix::sourceAt(double t) const {
    auto it = std::ranges::upper_bound(pieces, t, {}, &audio::RemixPiece::at);
    if (it != pieces.begin()) --it;
    return it == pieces.end() ? t : it->from + t - it->at;
}

Json Clip::toJson() const {
    Json j = Json::object();
    j["id"] = Json(id);
    j["name"] = name;
    j["kind"] = kindName(kind);
    const Kind source = kind == Kind::Adjustment ? adjustsAs.value_or(kind) : kind;  // whose fields are written
    if (source != kind) j["adjustsAs"] = kindName(source);
    j["start"] = timeToJson(start);
    j["duration"] = timeToJson(duration);
    j["sourceIn"] = timeToJson(sourceIn);
    j["enabled"] = enabled;
    if (linkGroup) j["link"] = Json(linkGroup);
    if (group) j["group"] = Json(group);
    if (label) j["label"] = label;
    if (remix) {
        Json r = Json::object(), pieces = Json::array();
        for (const auto& p : remix->pieces) {
            Json one = Json::array();
            one.push(p.at), one.push(p.from);
            pieces.push(std::move(one));
        }
        r["pieces"] = std::move(pieces), r["seconds"] = remix->seconds, r["wanted"] = remix->wanted;
        r["in"] = timeToJson(remix->in), r["length"] = timeToJson(remix->length), r["inside"] = timeToJson(remix->inside), r["until"] = timeToJson(remix->until);
        r["segments"] = double(remix->segments), r["variations"] = double(remix->variations);
        j["remix"] = std::move(r);
    }
    if (keepOut > Time{}) j["keepIn"] = timeToJson(keepIn), j["keepOut"] = timeToJson(keepOut);
    if (!markers.empty()) j["markers"] = markersToJson(markers);
    if (source == Kind::Media) {
        j["media"] = mediaPath;
        j["useVideo"] = useVideo;
        j["useAudio"] = useAudio;
    } else if (source == Kind::Linked) {
        j["linkedPath"] = linkedPath;
        j["linkedSequence"] = Json(linkedSequence);
        j["useVideo"] = useVideo;
        j["useAudio"] = useAudio;
    } else if (source == Kind::Nested) {
        j["nestedSequence"] = Json(nestedSequence);
        j["useVideo"] = useVideo;
        j["useAudio"] = useAudio;
    } else if (generator) {
        j["generator"] = generator->toJson();
        if (!templateId.empty()) j["templateId"] = templateId;
        if (templateState.isObject()) j["templateState"] = templateState;
    }
    if (speed != Rational(1)) j["speed"] = timeToJson(speed);
    if (reverse) j["reverse"] = true;
    if (!maintainPitch) j["maintainPitch"] = false;
    if (!timeRemap.empty()) j["timeRemap"] = timeRemap.toJson();
    if (frameInterpolation != FrameInterpolation::Sampling)
        j["frameInterpolation"] = frameInterpolation == FrameInterpolation::Blending ? "blend" : "flow";
    if (frameHold) {
        Json h = Json::object();
        h["source"] = timeToJson(*frameHold);
        h["local"] = timeToJson(frameHoldLocal);
        if (holdFilters) h["filters"] = true;
        j["frameHold"] = std::move(h);
    }
    Json m = Json::object();
    m["position"] = motion.position.toJson();
    m["scale"] = motion.scale.toJson();
    m["rotation"] = motion.rotation.toJson();
    m["anchor"] = motion.anchor.toJson();
    m["opacity"] = motion.opacity.toJson();
    for (std::size_t i = 0; i < motion.crop.size(); ++i)
        if (motion.crop[i].isAnimated() || motion.crop[i].staticValue() != 0) m[ClipMotion::kCropNames[i]] = motion.crop[i].toJson();
    if (motion.antiFlicker.isAnimated() || motion.antiFlicker.staticValue() != 0) m["antiFlicker"] = motion.antiFlicker.toJson();
    m["blend"] = blendModeName(motion.blend);
    j["motion"] = std::move(m);
    Json fx = Json::array();
    for (const auto& e : effects) fx.push(e->toJson());
    j["effects"] = std::move(fx);
    if (transitionIn) {
        Json t = Json::object();
        t["type"] = transitionIn->type;
        t["duration"] = timeToJson(transitionIn->duration);
        if (transitionIn->before > Time{}) t["before"] = timeToJson(transitionIn->before);
        transitionIn->lookToJson(t);
        j["transitionIn"] = std::move(t);
    }
    if (transitionOut) {
        Json t = Json::object();
        t["type"] = transitionOut->type;
        t["duration"] = timeToJson(transitionOut->duration);
        transitionOut->lookToJson(t);
        j["transitionOut"] = std::move(t);
    }
    if (fadeIn > Time{}) j["fadeIn"] = timeToJson(fadeIn);
    if (fadeOut > Time{}) j["fadeOut"] = timeToJson(fadeOut);
    if (intro > 0) j["intro"] = intro;
    if (outro > 0) j["outro"] = outro;
    j["volumeDb"] = volumeDb.toJson();
    j["pan"] = pan;
    if (soundKind >= 0) j["soundKind"] = soundKind;
    if (channels != Channels::AsRecorded) j["channels"] = static_cast<int64_t>(channels);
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
    c->kind = kindFrom(j.at("kind").asString());
    if (c->kind == Kind::Adjustment && j.contains("adjustsAs"))
        if (const Kind own = kindFrom(j.at("adjustsAs").asString()); own != Kind::Adjustment) c->adjustsAs = own;
    c->nestedSequence = j.at("nestedSequence").asU64();
    c->linkGroup = j.at("link").asU64();
    c->group = j.at("group").asU64();
    c->label = std::clamp(int(j.at("label").asNumber(0)), 0, 16);
    if (auto ms = markersFromJson(j.at("markers")); ms) c->markers = ms.value();
    else return ms.error();
    if (j.contains("speed")) {
        c->speed = timeFromJson(j.at("speed"));
        if (c->speed <= Rational(0)) return makeError("clip speed must be positive");
    }
    c->reverse = j.at("reverse").asBool(false);
    c->maintainPitch = j.at("maintainPitch").asBool(true);
    c->timeRemap = TimeRemapCurve::fromJson(j.at("timeRemap"));
    const std::string fi = j.at("frameInterpolation").asString();
    c->frameInterpolation = fi == "blend" ? FrameInterpolation::Blending
                            : fi == "flow" ? FrameInterpolation::OpticalFlow
                                           : FrameInterpolation::Sampling;
    if (const Json& h = j.at("frameHold"); h.isObject()) {
        c->frameHold = timeFromJson(h.at("source"));
        c->frameHoldLocal = timeFromJson(h.at("local"));
        c->holdFilters = h.at("filters").asBool(false);
    }
    c->linkedPath = j.at("linkedPath").asString();
    c->linkedSequence = j.at("linkedSequence").asU64();
    c->start = timeFromJson(j.at("start"));
    c->duration = timeFromJson(j.at("duration"));
    c->sourceIn = timeFromJson(j.at("sourceIn"));
    if (const Json& r = j.at("remix"); r.isObject()) {
        Remix m;
        for (const Json& p : r.at("pieces").asArray())
            if (p.size() == 2 && m.pieces.size() < 20000) {
                const double at = p.asArray()[0].asNumber(), from = p.asArray()[1].asNumber();
                if (at >= 0 && at < 1e6 && from >= 0 && from < 1e6) m.pieces.push_back({at, from});
            }
        std::ranges::sort(m.pieces, {}, &audio::RemixPiece::at);
        m.seconds = r.at("seconds").asNumber(), m.wanted = r.at("wanted").asNumber();
        m.in = timeFromJson(r.at("in")), m.length = timeFromJson(r.at("length")), m.inside = timeFromJson(r.at("inside")), m.until = timeFromJson(r.at("until"));
        m.segments = float(r.at("segments").asNumber(0.5)), m.variations = float(r.at("variations").asNumber(0.5));
        if (!m.pieces.empty() && m.seconds > 0 && m.seconds < 1e6) c->remix = std::move(m);
    }
    if (j.contains("keepOut")) c->keepIn = timeFromJson(j.at("keepIn")), c->keepOut = timeFromJson(j.at("keepOut"));
    c->enabled = j.at("enabled").asBool(true);
    c->mediaPath = j.at("media").asString();
    c->intro = std::max(0.0, j.at("intro").asNumber(0));
    c->outro = std::max(0.0, j.at("outro").asNumber(0));
    c->useVideo = j.at("useVideo").asBool(true);
    c->useAudio = j.at("useAudio").asBool(true);
    if (j.contains("generator")) {
        auto g = NodeGraph::fromJson(j.at("generator"));
        if (!g) return g.error();
        c->generator = std::make_shared<NodeGraph>(std::move(g.value()));
    }
    c->templateId = j.at("templateId").asString();
    if (j.contains("templateState") && j.at("templateState").isObject()) c->templateState = j.at("templateState");
    const Json& m = j.at("motion");
    if (m.isObject()) {
        c->motion.position.fromJson(m.at("position"));
        c->motion.scale.fromJson(m.at("scale"));
        c->motion.rotation.fromJson(m.at("rotation"));
        c->motion.anchor.fromJson(m.at("anchor"));
        c->motion.opacity.fromJson(m.at("opacity"));
        for (std::size_t i = 0; i < c->motion.crop.size(); ++i)
            if (m.contains(ClipMotion::kCropNames[i])) c->motion.crop[i].fromJson(m.at(ClipMotion::kCropNames[i]));
        if (m.contains("antiFlicker")) c->motion.antiFlicker.fromJson(m.at("antiFlicker"));
        c->motion.blend = blendModeFromName(m.at("blend").asString());
    }
    for (const auto& ej : j.at("effects").asArray()) {
        NodePtr n = nodeFromJson(ej);
        if (!n) return makeError("unknown effect type '" + ej.at("type").asString() + "'");
        c->effects.push_back(std::move(n));
    }
    if (j.contains("transitionOut")) {
        Transition t;
        t.type = j.at("transitionOut").at("type").asString();
        t.duration = timeFromJson(j.at("transitionOut").at("duration"));
        t.lookFromJson(j.at("transitionOut"));
        c->transitionOut = t;
    }
    if (j.contains("transitionIn")) {
        Transition t;
        t.type = j.at("transitionIn").at("type").asString();
        t.duration = timeFromJson(j.at("transitionIn").at("duration"));
        t.lookFromJson(j.at("transitionIn"));
        if (j.at("transitionIn").contains("before")) t.before = timeFromJson(j.at("transitionIn").at("before"));
        c->transitionIn = t;
    }
    if (j.contains("fadeIn")) c->fadeIn = timeFromJson(j.at("fadeIn"));
    if (j.contains("fadeOut")) c->fadeOut = timeFromJson(j.at("fadeOut"));
    if (j.contains("volumeDb")) c->volumeDb.fromJson(j.at("volumeDb"));
    c->pan = static_cast<float>(j.at("pan").asNumber());
    c->soundKind = static_cast<int>(std::clamp<int64_t>(j.at("soundKind").asInt(-1), -1, 3));
    if (j.contains("channels")) c->channels = static_cast<Channels>(std::clamp<int64_t>(j.at("channels").asInt(0), 0, 4));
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

ClipPtr Track::touching(const Clip& clip, bool after) const {
    for (const auto& c : clips)
        if (c->id != clip.id && (after ? c->start == clip.end() : c->end() == clip.start)) return c;
    return nullptr;
}

Track::Span Track::transitionSpan(const Clip& c) const {
    if (!c.transitionIn || c.transitionIn->duration <= Time{}) return {c.start, c.start};
    const Transition& how = *c.transitionIn;
    const ClipPtr prev = how.before > Time{} ? touching(c, false) : nullptr;
    const Time before = prev ? std::min({how.before, how.duration, prev->duration}) : Time{};
    return {c.start - before, std::min(c.start - before + how.duration, c.end())};
}

double Transition::progressAt(double along) const {
    double t = std::clamp(along, 0.0, 1.0);
    if (easeOut > 0 || easeIn > 0) {
        // The line from corner to corner, bent by a handle at each end: x is the time, y how far it has come.
        const double x1 = std::clamp(easeOut / 100.0, 0.0, 1.0), x2 = 1 - std::clamp(easeIn / 100.0, 0.0, 1.0);
        double lo = 0, hi = 1, s = t;
        for (int i = 0; i < 40; ++i) {
            s = (lo + hi) / 2;
            const double x = 3 * (1 - s) * (1 - s) * s * x1 + 3 * (1 - s) * s * s * x2 + s * s * s;
            (x < t ? lo : hi) = s;
        }
        t = 3 * (1 - s) * s * s + s * s * s;
        if (along <= 0) t = 0;
        if (along >= 1) t = 1;
    }
    return std::clamp(from + (to - from) * (reverse ? 1 - t : t), 0.0, 1.0);
}

uint64_t Transition::signature() const {
    uint64_t h = 14695981039346656037ull;
    for (const char c : settings.isObject() ? type + settings.dump(0) : type) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    return h;
}

void Transition::lookToJson(Json& j) const {
    if (settings.isObject() && settings.size() > 0) j["settings"] = settings;
    if (from != 0) j["from"] = from;
    if (to != 1) j["to"] = to;
    if (easeOut != 0) j["easeOut"] = easeOut;
    if (easeIn != 0) j["easeIn"] = easeIn;
    if (reverse) j["reverse"] = true;
}

void Transition::lookFromJson(const Json& j) {
    const auto number = [&j](const char* key, double rest, double least, double most) {
        const double v = j.at(key).asNumber(rest);
        return static_cast<float>(std::isfinite(v) ? std::clamp(v, least, most) : rest);
    };
    if (j.at("settings").isObject()) settings = j.at("settings");
    from = number("from", from, 0, 1);
    to = number("to", to, 0, 1);
    easeOut = number("easeOut", easeOut, 0, 100);
    easeIn = number("easeIn", easeIn, 0, 100);
    reverse = j.at("reverse").asBool(reverse);
}

std::optional<Track::Joint> Track::transitionAt(Time t) const {
    const ClipPtr c = clipAt(t);
    if (!c) return std::nullopt;
    const auto along = [t](Span s, const Transition& how) { return how.progressAt(((t - s.from) / how.duration).toDouble()); };
    if (c->transitionIn)
        if (const Span s = transitionSpan(*c); t < s.to) return Joint{touching(*c, false), c, &*c->transitionIn, along(s, *c->transitionIn)};
    const ClipPtr next = touching(*c, true);
    if (next && next->transitionIn) {
        if (const Span s = transitionSpan(*next); t >= s.from && s.from < s.to) return Joint{c, next, &*next->transitionIn, along(s, *next->transitionIn)};
    } else if (c->transitionOut && c->transitionOut->duration > Time{}) {
        const Time from = std::max(c->start, c->end() - c->transitionOut->duration);
        if (t >= from) return Joint{c, nullptr, &*c->transitionOut, along({from, c->end()}, *c->transitionOut)};
    }
    return std::nullopt;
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
    j["locked"] = locked;
    if (!syncLocked) j["syncLocked"] = false;
    if (label) j["label"] = label;
    mixerToJson(j);
    Json cs = Json::array();
    for (const auto& c : clips) cs.push(c->toJson());
    j["clips"] = std::move(cs);
    return j;
}

namespace {
constexpr const char* kAutomation[] = {"off", "read", "latch", "touch", "write"};
constexpr const char* kTrackSounds[] = {"standard", "mono", "surround", "adaptive"};

// A level that has no keyframes is a plain number, as it always was in the file.
Json levelToJson(const AnimatedProperty<float>& level) { return level.isAnimated() ? level.toJson() : Json(double(level.staticValue())); }
AnimatedProperty<float> levelFromJson(const Json& j) {
    AnimatedProperty<float> level = 0.0f;
    if (j.isObject()) level.fromJson(j);
    else level.set(static_cast<float>(j.asNumber()));
    return level;
}
}  // namespace

Track::Level Track::level(std::string_view name) {
    if (name == "volume") return {&volumeDb, &heldVolumeDb, -96, 15, 0.1f};
    if (name == "pan") return {&pan, &heldPan};
    if (name == "depth") return {&panDepth, &heldDepth};
    if (name == "center") return {&panCenter, &heldCenter, 0, 1};
    if (name == "lfe") return {&panLfe, &heldLfe, kNoLfe, 15, 0.1f};
    return {};
}

void Track::mixerToJson(Json& j) const {
    j["muted"] = muted;
    j["solo"] = solo;
    j["volumeDb"] = levelToJson(volumeDb);
    j["pan"] = levelToJson(pan);
    if (automation != Automation::Read) j["automation"] = kAutomation[static_cast<int>(automation)];
    if (sound != audio::TrackSound::Standard) j["sound"] = kTrackSounds[static_cast<int>(sound)];
    if (!routes.empty()) {
        Json list = Json::array();
        for (const std::uint32_t bits : routes) list.push(Json(static_cast<uint64_t>(bits)));
        j["routes"] = std::move(list);
    }
    const auto away = [](const AnimatedProperty<float>& level, float home) { return level.isAnimated() || level.staticValue() != home; };
    if (away(panDepth, 0)) j["panDepth"] = levelToJson(panDepth);
    if (away(panCenter, 0)) j["panCenter"] = levelToJson(panCenter);
    if (away(panLfe, kNoLfe)) j["panLfe"] = levelToJson(panLfe);
    if (output) j["output"] = Json(output);
    if (!sends.empty()) {
        Json list = Json::array();
        for (const Send& s : sends) {
            Json one = Json::object();
            one["to"] = Json(s.to);
            one["volumeDb"] = double(s.volumeDb);
            one["pan"] = double(s.pan);
            if (s.muted) one["muted"] = true;
            if (s.preFader) one["preFader"] = true;
            list.push(std::move(one));
        }
        j["sends"] = std::move(list);
    }
    if (!audioEffects.empty()) {
        Json af = Json::array();
        for (const auto& e : audioEffects) af.push(e->toJson());
        j["audioEffects"] = std::move(af);
    }
}

void Track::mixerFromJson(const Json& j) {
    muted = j.at("muted").asBool();
    solo = j.at("solo").asBool();
    volumeDb = levelFromJson(j.at("volumeDb"));
    pan = levelFromJson(j.at("pan"));
    automation = Automation::Read;
    for (int i = 0; i < int(std::size(kAutomation)); ++i)
        if (j.at("automation").isString() && j.at("automation").asString() == kAutomation[i]) automation = static_cast<Automation>(i);
    sound = audio::TrackSound::Standard;
    for (int i = 0; i < int(std::size(kTrackSounds)); ++i)
        if (j.at("sound").isString() && j.at("sound").asString() == kTrackSounds[i]) sound = static_cast<audio::TrackSound>(i);
    routes.clear();
    for (const Json& bits : j.at("routes").asArray())
        if (routes.size() < std::size_t(audio::kMostChannels)) routes.push_back(static_cast<std::uint32_t>(bits.asU64(0)));
    panDepth = levelFromJson(j.at("panDepth"));
    panCenter = levelFromJson(j.at("panCenter"));
    panLfe = j.contains("panLfe") ? levelFromJson(j.at("panLfe")) : AnimatedProperty<float>(kNoLfe);
    output = j.at("output").asU64(0);
    sends.clear();
    for (const Json& one : j.at("sends").asArray()) {
        if (sends.size() == Sequence::kMaxSends) break;
        sends.push_back({one.at("to").asU64(0), static_cast<float>(one.at("volumeDb").asNumber()), static_cast<float>(one.at("pan").asNumber()),
                         one.at("muted").asBool(), one.at("preFader").asBool()});
    }
    audioEffects.clear();
    for (const auto& aj : j.at("audioEffects").asArray())
        if (auto fx = audioEffectFromJson(aj)) audioEffects.push_back(fx);
}

Result<std::shared_ptr<Track>> Track::fromJson(const Json& j) {
    auto t = std::make_shared<Track>();
    t->syncLocked = j.at("syncLocked").asBool(true);
    t->label = std::clamp(int(j.at("label").asNumber(0)), 0, 16);
    t->id = j.at("id").asU64(t->id);
    t->name = j.at("name").asString();
    t->type = j.at("type").asString() == "audio" ? TrackType::Audio : TrackType::Video;
    t->locked = j.at("locked").asBool();
    t->mixerFromJson(j);
    for (const auto& cj : j.at("clips").asArray()) {
        auto c = Clip::fromJson(cj);
        if (!c) return c.error();
        t->clips.push_back(c.value());
    }
    t->sortClips();
    return t;
}

// ---------------------------------------------------------------- Sequence
std::shared_ptr<const Sequence> Sequence::picturesOf(Time from, Time to) const {
    const auto copied = [](const TrackPtr& track, auto&& wanted) -> TrackPtr {
        auto out = std::make_shared<Track>(*track);
        out->clips.clear();
        out->audioEffects.clear();
        for (std::size_t i = 0; i < track->clips.size(); ++i) {
            if (!wanted(track->clips, i)) continue;
            const Clip& c = *track->clips[i];
            if (c.kind == Clip::Kind::Nested || c.kind == Clip::Kind::Linked) return nullptr;
            auto one = Clip::fromJson(c.toJson());
            if (!one) return nullptr;
            one.value()->id = c.id;
            for (std::size_t e = 0; e < c.effects.size() && e < one.value()->effects.size(); ++e) one.value()->effects[e]->setId(c.effects[e]->id());
            out->clips.push_back(std::move(one.value()));
        }
        return out;
    };
    const auto near = [&](const std::vector<ClipPtr>& clips, std::size_t i) {
        const auto there = [&](const Clip& c) { return c.start < to && c.end() > from; };
        return there(*clips[i]) || (i > 0 && there(*clips[i - 1])) || (i + 1 < clips.size() && there(*clips[i + 1]));  // a transition shows its neighbour
    };
    auto out = std::make_shared<Sequence>(*this);
    out->audioTracks.clear();
    out->submixes.clear();
    out->markers.clear();
    for (TrackPtr& track : out->videoTracks)
        if (!(track = copied(track, near))) return nullptr;
    out->grade = copied(grade, [](const auto&, std::size_t) { return true; });
    if (sources) out->sources = copied(sources, [](const auto&, std::size_t) { return true; });
    return out->grade ? out : nullptr;
}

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

TrackPtr Sequence::findSubmix(ObjectId tid) const {
    for (const auto& t : submixes) if (t->id == tid) return t;
    return nullptr;
}

TrackPtr Sequence::findStrip(ObjectId tid) const {
    if (auto t = findTrack(tid)) return t;
    if (mix->id == tid) return mix;
    return findSubmix(tid);
}

bool Sequence::reaches(ObjectId from, ObjectId to) const {
    std::vector<ObjectId> ahead{from}, seen;
    while (!ahead.empty()) {
        const ObjectId at = ahead.back();
        ahead.pop_back();
        if (at == to) return true;
        if (std::find(seen.begin(), seen.end(), at) != seen.end()) continue;
        seen.push_back(at);
        const TrackPtr t = findStrip(at);
        if (!t) continue;
        if (t->output) ahead.push_back(t->output);
        for (const Send& s : t->sends) ahead.push_back(s.to);
    }
    return false;
}

std::vector<TrackPtr> Sequence::submixOrder() const {
    std::vector<TrackPtr> order, waiting = submixes;
    const auto feeds = [](const Track& a, ObjectId b) {
        return a.output == b || std::any_of(a.sends.begin(), a.sends.end(), [b](const Send& s) { return s.to == b; });
    };
    while (!waiting.empty()) {
        auto next = std::find_if(waiting.begin(), waiting.end(), [&](const TrackPtr& t) {
            return std::none_of(waiting.begin(), waiting.end(), [&](const TrackPtr& other) { return other != t && feeds(*other, t->id); });
        });
        if (next == waiting.end()) next = waiting.begin();  // a ring in a damaged file: it still plays
        order.push_back(*next);
        waiting.erase(next);
    }
    return order;
}

Sequence::Sequence() : grade(std::make_shared<Track>()), mix(std::make_shared<Track>()) {
    mix->name = "Mix";
    mix->type = TrackType::Audio;
    auto c = std::make_shared<Clip>();
    c->kind = Clip::Kind::Adjustment;
    c->name = "Sequence";
    c->duration = Time(1000000);
    grade->clips.push_back(std::move(c));
}

std::pair<TrackPtr, ClipPtr> Sequence::findClip(ObjectId cid) const {
    for (const auto* list : {&videoTracks, &audioTracks})
        for (const auto& t : *list)
            if (auto c = t->findClip(cid)) return {t, c};
    if (auto c = grade->findClip(cid)) return {grade, c};
    if (sources)
        if (auto c = sources->findClip(cid)) return {sources, c};
    return {nullptr, nullptr};
}

const Clip* Sequence::sourceOf(const Clip& shown) const {
    if (!sources || shown.kind != Clip::Kind::Media) return nullptr;
    for (const ClipPtr& c : sources->clips)
        if (c->mediaPath == shown.mediaPath) return c->effects.empty() ? nullptr : c.get();
    return nullptr;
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
    if (multichannel) j["multichannel"] = true;
    j["background"] = valueToJson(background);
    Json v = Json::array(), a = Json::array();
    for (const auto& t : videoTracks) v.push(t->toJson());
    for (const auto& t : audioTracks) a.push(t->toJson());
    j["videoTracks"] = std::move(v);
    j["audioTracks"] = std::move(a);
    if (!submixes.empty()) {
        Json list = Json::array();
        for (const auto& t : submixes) {
            Json one = Json::object();
            one["id"] = Json(t->id);
            one["name"] = t->name;
            if (t->label) one["label"] = t->label;
            t->mixerToJson(one);
            list.push(std::move(one));
        }
        j["submixes"] = std::move(list);
    }
    Json master = Json::object();
    master["id"] = Json(mix->id);
    mix->mixerToJson(master);
    j["mix"] = std::move(master);
    if (!markers.empty()) j["markers"] = markersToJson(markers);
    if (!gradeClip().effects.empty()) {
        Json g = Json::array();
        for (const auto& e : gradeClip().effects) g.push(e->toJson());
        j["grade"] = std::move(g);
    }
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
    if (s->audioFormat.channels < 1 || s->audioFormat.channels > audio::kMostChannels) s->audioFormat.channels = 2;
    s->multichannel = j.at("multichannel").asBool(false);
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
    for (const Json& one : j.at("submixes").asArray()) {
        auto t = std::make_shared<Track>();
        t->type = TrackType::Audio;
        t->id = one.at("id").asU64(t->id);
        t->name = one.at("name").asString();
        t->label = std::clamp(int(one.at("label").asNumber(0)), 0, 16);
        t->mixerFromJson(one);
        s->submixes.push_back(std::move(t));
    }
    if (j.at("mix").isObject()) {
        s->mix->id = j.at("mix").at("id").asU64(s->mix->id);
        s->mix->mixerFromJson(j.at("mix"));
    }
    auto ms = markersFromJson(j.at("markers"));
    if (!ms) return ms.error();
    s->markers = ms.value();
    for (const auto& e : j.at("grade").asArray())
        if (auto n = nodeFromJson(e)) s->grade->clips.front()->effects.push_back(std::move(n));
    return s;
}

} // namespace qd
