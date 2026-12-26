// EffectDraft Suite - C ABI implementation. The only translation unit whose symbols are exported.
#include "qd/effects/Stabilize.h"
#include "qd/core/Loading.h"
#include "qd/audio/Spectrum.h"
#include "qd/audio/Pauses.h"
#include "qd/audio/RoomTone.h"
#include "qd/media/ExportSelfCheck.h"
#include "qassimz/draft.h"

#include <array>
#include <algorithm>
#include <cstdlib>
#include <atomic>
#include <cmath>
#include <numeric>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "qd/effects/PixelOps.h"
#include "qd/gpu/Gpu.h"
#include "qd/image/ImageOps.h"
#include "qd/ui/DesignTokens.h"
#include "qd/core/Log.h"
#include "qd/core/MemoryBudget.h"
#include "qd/core/SafeFile.h"
#include "qd/account/Account.h"
#include "qd/hub/Hub.h"
#include "qd/workspace/Workspace.h"
#include "qd/interop/Psd.h"
#include "qd/interop/Interchange.h"
#include "qd/color/ColorManagement.h"
#include "qd/color/Grade.h"
#include "qd/effects/Mask.h"
#include "qd/effects/ObjectSelect.h"
#include "qd/media/Media.h"
#include "qd/fx/Effect.h"
#include "qd/perf/Profile.h"
#include "qd/perf/Stages.h"
#include "qd/project/AutoProxy.h"
#include "qd/text/GraphicsTemplate.h"
#include "qd/text/Text.h"
#include "qd/audio/Transcriber.h"
#include "qd/audio/AudioCapture.h"
#include "qd/playback/AudioOutput.h"
#include "qd/playback/Playback.h"
#include "qd/project/Package.h"
#include "qd/project/Recovery.h"
#include "qd/project/Search.h"
#include "qd/media/ExportFormats.h"
#include "qd/media/ExportQueue.h"
#include "qd/media/ExportPresets.h"
#include "qd/media/ImageSequence.h"
#include "qd/media/MediaSandbox.h"
#include "qd/plugins/Aex.h"
#include "qd/plugins/Plugins.h"
#include "qd/core/SafeFile.h"
#include "qcore/diagnostics.hpp"
#include "qd/media/SceneCuts.h"
#include "qd/render/AudioPreview.h"
#include "qd/render/Analysis.h"
#include "qd/render/RenderCache.h"
#include "qd/render/Renderer.h"
#include "qd/render/TimelineView.h"

using namespace qd;

struct qd_project;
namespace {
template <typename P>
Json keyframeKinds(const P& prop);
// The points of a value over time, as qd_clip_set_curve takes them.
Json curveJson(const AnimatedProperty<float>& prop) {
    const Json kinds = keyframeKinds(prop);
    Json out = Json::array();
    std::size_t i = 0;
    for (const auto& k : prop.keyframes()) {
        Json one = Json::array();
        one.push(k.time.toDouble());
        one.push(double(k.value));
        one.push(kinds.asArray()[i++].asNumber());
        for (const float v : {k.easing.x1, k.easing.y1, k.easing.x2, k.easing.y2}) one.push(double(v));
        out.push(std::move(one));
    }
    return out;
}
// A keyframe's interpolation as Effect Controls draws it: 0 linear, 1 bezier, 4 hold, 5 ease in, 6 ease out.
template <typename P>
Json keyframeKinds(const P& prop) {
    Json out = Json::array();
    for (const auto& k : prop.keyframes()) {
        int kind = 0;
        if (k.interp == Interpolation::Hold) kind = 4;
        else if (k.interp == Interpolation::Bezier) {
            const Easing in = Easing::easeIn(), outE = Easing::easeOut();
            kind = (k.easing.x1 == in.x1 && k.easing.x2 == in.x2 && k.easing.y2 == in.y2) ? 5
                   : (k.easing.x1 == outE.x1 && k.easing.x2 == outE.x2) ? 6 : 1;
        }
        out.push(double(kind));
    }
    return out;
}

// What a name means on a clip: a value every clip has (effect 0), or a setting of one of its effects.
template <typename F>
void eachValue(Clip& c, qd_id effect, const std::string& key, F&& edit) {
    if (effect == 0) {
        if (key == "position") edit(c.motion.position);
        else if (key == "scale") edit(c.motion.scale);
        else if (key == "anchor") edit(c.motion.anchor);
        else if (key == "rotation") edit(c.motion.rotation);
        else if (key == "opacity") edit(c.motion.opacity);
        else if (auto* side = c.motion.cropSide(key)) edit(*side);
        else if (key == "volume") edit(c.volumeDb);
        return;
    }
    for (auto& e : c.audioEffects)
        if (e->id() == effect && e->params().count(key)) edit(e->param(key).value);
    for (auto& e : c.effects) {
        if (e->id() != effect || !e->findParam(key)) continue;
        Param& pr = e->param(key);
        edit(pr.f);
        edit(pr.v2);
        edit(pr.c);
    }
}
std::vector<double> numbersOf(float v) { return {double(v)}; }
std::vector<double> numbersOf(Vec2 v) { return {double(v.x), double(v.y)}; }
std::vector<double> numbersOf(Color v) { return {double(v.r), double(v.g), double(v.b), double(v.a)}; }

// Auto Bezier: the value goes through the keyframe without a corner, at the speed between the keyframes on either side.
template <typename T>
bool smoothAt(AnimatedProperty<T>& a, Time t, Time tol) {
    const auto keys = a.keyframes();
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].time - t > tol || t - keys[i].time > tol) continue;
        const std::size_t lo = i ? i - 1 : i, hi = i + 1 < keys.size() ? i + 1 : i;
        const auto from = numbersOf(keys[lo].value), to = numbersOf(keys[hi].value);
        std::size_t most = 0;  // of a place or a colour, the part that changes most
        for (std::size_t k = 1; k < from.size(); ++k)
            if (std::fabs(to[k] - from[k]) > std::fabs(to[most] - from[most])) most = k;
        const bool ends = lo == i || hi == i;  // the first and the last: from rest, and to rest
        const double speed = ends ? 0 : (to[most] - from[most]) / (keys[hi].time - keys[lo].time).toDouble(), here = numbersOf(keys[i].value)[most];
        const auto eased = [](Keyframe<T> k) { return k.interp == Interpolation::Bezier ? k.easing : Easing{1.0f / 3, 1.0f / 3, 2.0f / 3, 2.0f / 3}; };
        if (hi > i) {
            const double change = to[most] - here;
            Easing e = eased(keys[i]);
            e.x1 = 1.0f / 3, e.y1 = std::fabs(change) > 1e-9 ? float(speed * (keys[hi].time - keys[i].time).toDouble() / 3 / change) : 0;
            a.setKeyframe(keys[i].time, keys[i].value, Interpolation::Bezier, e);
        }
        if (lo < i && keys[lo].interp != Interpolation::Hold) {
            const double change = here - from[most];
            Easing e = eased(keys[lo]);
            e.x2 = 2.0f / 3, e.y2 = std::fabs(change) > 1e-9 ? float(1 - speed * (keys[i].time - keys[lo].time).toDouble() / 3 / change) : 1;
            a.setKeyframe(keys[lo].time, keys[lo].value, Interpolation::Bezier, e);
        }
        return true;
    }
    return false;
}

// An effect's settings in the order it declares them (they are kept by key).
template <typename Settings>
std::vector<const typename Settings::value_type*> asDeclared(const Settings& all) {
    std::vector<const typename Settings::value_type*> out;
    out.reserve(all.size());
    for (const auto& one : all) out.push_back(&one);
    std::ranges::stable_sort(out, {}, [](const auto* one) { return one->second.order; });
    return out;
}

// Whether something every clip has - its place, size, turn, opacity and blending; its level and balance - is not as it was.
bool adjusted(const Clip& c, bool picture) {
    const auto same = [](Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; };
    if (!picture) return c.volumeDb.isAnimated() || c.volumeDb.valueAt(Time{}) != 0 || c.pan != 0;
    const auto& m = c.motion;
    if (m.position.isAnimated() || m.scale.isAnimated() || m.rotation.isAnimated() || m.anchor.isAnimated() || m.opacity.isAnimated() ||
        std::ranges::any_of(m.crop, [](const auto& side) { return side.isAnimated(); }) || m.cropped(Time{}))
        return true;
    return !same(m.position.valueAt(Time{}), {0, 0}) || !same(m.scale.valueAt(Time{}), {1, 1}) || m.rotation.valueAt(Time{}) != 0 ||
           !same(m.anchor.valueAt(Time{}), {0, 0}) || m.opacity.valueAt(Time{}) != 1 || m.blend != BlendMode::Normal;
}

// What a setting is when the effect is put on: Effect Controls puts one setting back to it. Asked of the effect once.
using Defaults = std::map<std::string, std::map<std::string, Json>>;
const Json* defaultIn(Defaults& known, const std::string& type, const std::string& key, const std::function<std::map<std::string, Json>()>& ask) {
    static std::mutex once;
    const std::scoped_lock guard(once);
    auto it = known.find(type);
    if (it == known.end()) it = known.emplace(type, ask()).first;
    const auto at = it->second.find(key);  // a map's values stay where they are, so this may be read after the lock
    return at == it->second.end() ? nullptr : &at->second;
}
const Json* settingDefault(const std::string& type, const std::string& key) {
    static Defaults known;
    return defaultIn(known, type, key, [&] {
        std::map<std::string, Json> out;
        for (const auto& e : NodeRegistry::instance().entries())
            if (e.type == type) {
                const NodePtr fresh = e.factory();
                for (const auto& [k, prm] : fresh->params()) {
                    Json v = Json::array();
                    if (prm.type == Param::Type::String) continue;
                    if (prm.type == Param::Type::Vec2) for (const float x : {prm.v2.valueAt(Time(0)).x, prm.v2.valueAt(Time(0)).y}) v.push(double(x));
                    else if (prm.type == Param::Type::Color) { const Color c = prm.c.valueAt(Time(0)); for (const float x : {c.r, c.g, c.b, c.a}) v.push(double(x)); }
                    else v.push(double(prm.f.valueAt(Time(0))));
                    out[k] = std::move(v);
                }
            }
        return out;
    });
}
const Json* audioSettingDefault(const std::string& type, const std::string& key) {
    static Defaults known;
    return defaultIn(known, type, key, [&] {
        std::map<std::string, Json> out;
        for (const auto& e : AudioEffectRegistry::instance().entries())
            if (e.type == type) {
                const AudioEffectPtr fresh = e.factory();
                for (const auto& [k, prm] : fresh->params()) {
                    Json v = Json::array();
                    v.push(double(prm.value.valueAt(Time(0))));
                    out[k] = std::move(v);
                }
            }
        return out;
    });
}

// A sound effect on a clip or a track: its settings at a time, with their names and limits, in the effect's own order.
Json soundEffectJson(const AudioEffect& e, Time at) {
    Json ej = Json::object();
    ej["id"] = Json(e.id()); ej["type"] = e.type(); ej["enabled"] = e.enabled();
    Json ps = Json::object();
    for (const auto& [key, prm] : e.params()) ps[key] = double(prm.value.valueAt(at));
    ej["params"] = std::move(ps);
    Json info = Json::array();
    for (const auto* setting : asDeclared(e.params())) {
        const auto& [key, prm] = *setting;
        Json pj = Json::object();
        pj["key"] = key; pj["label"] = prm.label.empty() ? key : prm.label; pj["unit"] = prm.unit;
        Json times = Json::array();
        for (const auto& k : prm.value.keyframes()) times.push(k.time.toDouble());
        pj["keyframes"] = std::move(times);
        pj["kinds"] = keyframeKinds(prm.value);
        if (const Json* first = audioSettingDefault(e.type(), key)) pj["default"] = *first;
        pj["min"] = double(prm.minValue); pj["max"] = double(prm.maxValue); pj["value"] = double(prm.value.valueAt(at));
        info.push(std::move(pj));
    }
    ej["info"] = std::move(info);
    ej["name"] = e.type();
    for (const auto& en : AudioEffectRegistry::instance().entries())
        if (en.type == e.type()) ej["name"] = en.displayName;
    return ej;
}

// One disk render cache for every open project (frames are stored by content, so projects can share them).
std::mutex g_cacheMutex;
std::shared_ptr<RenderCache> g_renderCache;
bool g_renderCacheOn = true;
bool g_renderCacheMade = false;
std::set<qd_project*> g_projects;
std::shared_ptr<RenderCache> sharedRenderCache() {  // call with g_cacheMutex held
    if (!g_renderCacheMade && g_renderCacheOn) {
        g_renderCache = std::make_shared<RenderCache>(RenderCache::defaultDirectory());
        g_renderCacheMade = true;
    }
    return g_renderCacheOn ? g_renderCache : nullptr;
}
} // namespace

struct qd_project {
    ProjectPtr project;
    RenderBackend backend = RenderBackend::Auto;
    std::unique_ptr<Editor> editor;
    std::unique_ptr<Renderer> renderer;
    std::unique_ptr<TimelineView> timeline;
    std::mutex scopeMutex;
    std::unique_ptr<Renderer> scopeRenderer;  // qd_render_scope
    std::string scratch;
    std::string proxyPreset = "auto";       // qd_proxies_configure
    std::unique_ptr<ProxyService> proxies;  // automatic proxies (qd_proxies_auto); stops first on close
    std::unique_ptr<ExportQueue> exportQueue; // background export queue; stops before project closes

    bool usePreviews = false;               // qd_export_use_previews
    std::atomic<bool> cancelPreviews{false};
    std::atomic<bool> cancelExport{false};  // qd_export_cancel

    explicit qd_project(ProjectPtr p)
        : project(std::move(p)), editor(std::make_unique<Editor>(project)),
          renderer(std::make_unique<Renderer>(*project)), timeline(std::make_unique<TimelineView>(*renderer)) {
        std::lock_guard lk(g_cacheMutex);
        project->renderCache = sharedRenderCache();
        g_projects.insert(this);
    }
    ~qd_project() {
        exportQueue.reset();
        proxies.reset();
        std::lock_guard lk(g_cacheMutex);
        g_projects.erase(this);
    }
};

namespace {
thread_local std::string g_error;
thread_local std::string g_scratch;

int fail(const std::string& msg) { g_error = msg; return 0; }
template <typename T> int fail(const Result<T>& r) { return fail(r.error().message); }

Time secs(double s) { return Rational(static_cast<int64_t>(std::llround(s * 1'000'000.0)), 1'000'000); }

SequencePtr seqOf(qd_project* p, qd_id id) {
    if (!p) { g_error = "null project"; return nullptr; }
    auto s = p->project->findSequence(id);
    if (!s) g_error = "sequence not found";
    return s;
}

Clip* clipOf(qd_project* p, Sequence& s, qd_id id) {
    auto [t, c] = s.findClip(id);
    if (!c) g_error = "clip not found";
    return c.get();
}

// Looks at the project while nothing in it can change.
template <typename Fn>
auto see(qd_project* p, Fn&& look) {
    std::shared_lock pl(p->project->lock);
    return look();
}

void copyImage(const Image& img, uint8_t* rgba, int stride) {
    img.toRGBA8(rgba, stride > 0 ? stride : img.width() * 4);
}

TimelineViewState toState(const qd_timeline_view* v) {
    TimelineViewState st;
    st.width = v->width;
    st.height = v->height;
    st.viewStart = secs(v->view_start);
    st.pixelsPerSecond = v->pixels_per_second > 0 ? v->pixels_per_second : 80.0;
    st.playhead = secs(v->playhead);
    st.selectedClip = v->selected_clip;
    return st;
}
} // namespace

extern "C" {

const char* qd_version(void) { return "EffectDraft Suite / Draft Core 0.4.0"; }
const char* qd_last_error(void) { return g_error.c_str(); }

const char* qd_node_types_json(void) {
    try {
    Json arr = Json::array();
    for (const auto& e : NodeRegistry::instance().entries()) {
        loading(e.displayName);
        NodePtr n = e.factory();
        Json j = Json::object();
        j["type"] = e.type;
        j["name"] = e.displayName;
        j["category"] = e.category;
        j["inputs"] = n->inputCount();
        Json params = Json::array();
        for (const auto& [key, prm] : n->params()) {
            Json pj = Json::object();
            pj["key"] = key;
            pj["label"] = prm.label;
            pj["type"] = prm.type == Param::Type::Vec2 ? "vec2" : prm.type == Param::Type::Color ? "color"
                       : prm.type == Param::Type::Choice ? "choice" : prm.type == Param::Type::Bool ? "bool"
                       : prm.type == Param::Type::String ? "string" : "float";
            pj["min"] = prm.minValue;
            pj["max"] = prm.maxValue;
            params.push(std::move(pj));
        }
        j["params"] = std::move(params);
        arr.push(std::move(j));
    }
    g_scratch = arr.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_media_probe(const char* path, qd_media_info* out) {
    try {
    auto r = openMediaReader(path ? path : "");
    if (!r) return fail(r);
    const MediaInfo& i = r.value()->info();
    std::memset(out, 0, sizeof(*out));
    out->duration = i.duration.toDouble();
    out->has_video = i.hasVideo;
    out->width = i.width;
    out->height = i.height;
    out->fps = i.frameRate.fps.toDouble();
    out->has_audio = i.hasAudio;
    out->sample_rate = i.sampleRate;
    out->channels = i.channels;
    std::snprintf(out->video_codec, sizeof(out->video_codec), "%s", i.videoCodec.c_str());
    std::snprintf(out->audio_codec, sizeof(out->audio_codec), "%s", i.audioCodec.c_str());
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_project* qd_project_new(const char* name) {
    try {
    auto p = std::make_shared<Project>();
    p->name = name ? name : "Untitled";
    return new qd_project(p);
    } catch (const std::exception& e) { g_error = e.what(); return nullptr; } catch (...) { g_error = "unhandled exception"; return nullptr; }
}

qd_project* qd_project_open(const char* path) {
    try {
    std::string ext = std::filesystem::path(path ? path : "").extension().string();
    Result<ProjectPtr> r = (ext == ".json") ? Project::load(path) : loadPackage(path);
    if (!r) { g_error = r.error().message; return nullptr; }
    return new qd_project(r.value());
    } catch (const std::exception& e) { g_error = e.what(); return nullptr; } catch (...) { g_error = "unhandled exception"; return nullptr; }
}

int qd_project_save(qd_project* p, const char* path, int kind, int collect) {
    try {
    if (!p) return fail("null project");
    PackageOptions o;
    o.kind = static_cast<DocumentKind>(kind);
    o.collectMedia = collect != 0;
    Image thumb;
    if (!p->project->sequences.empty()) {
        auto& s = *p->project->sequences.front();
        auto f = p->renderer->renderFrame(s, s.duration() * Rational(1, 3), {0.25f});
        if (f && f.value()) { thumb = *f.value(); o.thumbnail = &thumb; }
    }
    auto r = savePackage(*p->project, path, o);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_project_free(qd_project* p) { delete p; }

// The interface's own documents go through the engine's crash-safe writer, so they are never half written and a
// failure is reported instead of dropped.
int qd_file_write_atomic(const char* path, const char* data, int size) {
    try {
    if (!path || !*path) return fail("write: empty path");
    if (size < 0 || (size > 0 && !data)) return fail("write: no data");
    auto r = qd::writeFileAtomic(std::string(path), data, static_cast<std::size_t>(size));
    if (!r) return fail(r.error().message);
    return 1;
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

// ---------------------------------------------------------------- crash recovery
namespace {
std::mutex g_recoveryMutex;
std::unique_ptr<Recovery> g_recovery;
}

int qd_recovery_open(const char* directory) {
    try {
    if (!directory || !*directory) return fail("recovery: no folder");
    std::lock_guard lock(g_recoveryMutex);
    if (g_recovery) return g_recovery->directory() == directory ? 1 : fail("recovery is already open in another folder");
    auto r = Recovery::open(directory);
    if (!r) return fail(r);
    g_recovery = std::move(r.value());
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_recovery_close(void) {
    try {
    std::lock_guard lock(g_recoveryMutex);
    g_recovery.reset();
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

int qd_recovery_snapshot(qd_project* p, const char* key, const char* projectPath) {
    try {
    if (!p) return fail("null project");
    if (!key || !*key) return fail("recovery: empty key");
    std::lock_guard lock(g_recoveryMutex);
    if (!g_recovery) return fail("recovery is not open");
    std::shared_lock pl(p->project->lock);
    auto r = g_recovery->snapshot(*p->project, key, projectPath ? projectPath : "");
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_recovery_done(const char* key) {
    try {
    if (!key || !*key) return fail("recovery: empty key");
    std::lock_guard lock(g_recoveryMutex);
    if (!g_recovery) return fail("recovery is not open");
    auto r = g_recovery->saved(key);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_recovery_pending_json(void) {
    try {
    static thread_local std::string out;
    Json arr = Json::array();
    {
        std::lock_guard lock(g_recoveryMutex);
        if (g_recovery)
            for (const auto& e : g_recovery->previousSession()) {
                Json j = Json::object();
                j["key"] = e.key;
                j["project"] = e.projectPath;
                j["name"] = e.name;
                j["time"] = e.timeMs;
                arr.push(std::move(j));
            }
    }
    out = arr.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

qd_project* qd_recovery_restore(const char* key) {
    try {
    if (!key || !*key) { fail("recovery: empty key"); return nullptr; }
    std::lock_guard lock(g_recoveryMutex);
    if (!g_recovery) { fail("recovery is not open"); return nullptr; }
    auto r = g_recovery->restore(key);
    if (!r) { fail(r); return nullptr; }
    return new qd_project(r.value());
    } catch (const std::exception& e) { g_error = e.what(); return nullptr; } catch (...) { g_error = "unhandled exception"; return nullptr; }
}

int qd_crash_reports_enable(const char* directory, const char* prefix, int keep) {
    try {
    if (!directory || !*directory) return fail("crash reports: no folder");
    qcore::diagnostics::crash_handler_options o;
    o.dump_directory = pathFromUtf8(directory);
    if (prefix && *prefix) o.dump_prefix = prefix;
    if (keep > 0) o.max_dump_files = static_cast<std::size_t>(keep);
    std::error_code ec;
    std::filesystem::create_directories(o.dump_directory, ec);
    auto r = qcore::diagnostics::install_crash_handler(o);
    if (!r.has_value()) return fail("crash reports: " + r.error().message);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_crash_reports_disable(void) { qcore::diagnostics::uninstall_crash_handler(); }

// ---------------------------------------------------------------- isolated media decoding
static_assert(static_cast<int>(SandboxVerdict::Ok) == QD_SANDBOX_OK &&
                  static_cast<int>(SandboxVerdict::Unsupported) == QD_SANDBOX_UNSUPPORTED &&
                  static_cast<int>(SandboxVerdict::Rejected) == QD_SANDBOX_REJECTED &&
                  static_cast<int>(SandboxVerdict::Crashed) == QD_SANDBOX_CRASHED &&
                  static_cast<int>(SandboxVerdict::Unavailable) == QD_SANDBOX_UNAVAILABLE,
              "C API sandbox verdicts must match qd::SandboxVerdict");
}  // extern "C": the helpers below are C++ (they return C++ types)
namespace {
std::mutex g_sandboxMutex;
std::shared_ptr<MediaSandbox> g_sandbox;
std::shared_ptr<MediaSandbox> sandbox() {
    std::lock_guard lock(g_sandboxMutex);
    return g_sandbox;
}
}
extern "C" {

// ---- sign-in (engine/src/account, docs/ACCOUNT_API.md)
int qd_account_device_id(char* out, int capacity) {
    try {
    auto id = qd::account::deviceId();
    if (!id) return fail(id);
    if (!out || capacity <= int(id.value().size())) return fail("buffer too small");
    std::memcpy(out, id.value().c_str(), id.value().size() + 1);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_account_session_json(const char* payload, const char* signature_base64) {
    try {
    static thread_local std::string out;
    auto s = qd::account::verifySession(payload ? payload : "", signature_base64 ? signature_base64 : "");
    Json j = Json::object();
    j["ok"] = bool(s);
    if (s) {
        j["user"] = s.value().userId;
        j["email"] = s.value().email;
        j["name"] = s.value().displayName;
        j["issued"] = double(s.value().issuedAt);
        j["banned"] = s.value().banned;
    } else {
        j["error"] = s.error().message;
    }
    out = j.dump();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_account_gate(long long issued, int session_banned, long long now, long long high_water, long long last_seen, int device_banned) {
    try {
    qd::account::Session s;
    s.issuedAt = issued;
    s.banned = session_banned != 0;
    return int(qd::account::gate(issued > 0 ? &s : nullptr, now, high_water, last_seen, device_banned != 0));
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sandbox_start(const char* dir) {
    try {
    std::lock_guard lock(g_sandboxMutex);
    if (g_sandbox) return 1;
    auto r = MediaSandbox::start(dir ? dir : "");
    if (!r) return fail(r);
    g_sandbox = std::shared_ptr<MediaSandbox>(std::move(r.value()));
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_on_loading(void (*told)(const char* name, void* user), void* user) {
    if (told) loadingListener() = [told, user](const std::string& name) { told(name.c_str(), user); };
    else loadingListener() = nullptr;
}

int qd_plugins_scan(const char* directory) {
    try {
    if (!directory || !*directory) return fail("plugins: no folder");
    auto r = qd::plugins::scan(directory);
    return r ? 1 : fail(r.error().message);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_plugins_status_json(void) {
    try {
    static thread_local std::string out;
    out = qd::plugins::statusJson();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_adobe_effect_json(const char* path) {
    try {
    static thread_local std::string out;
    if (!path || !*path) { fail("adobe effect: no path"); return nullptr; }
    auto r = qd::plugins::describeAdobeEffect(path);
    if (!r) { fail(r.error().message); return nullptr; }
    out = r.value();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_adobe_effects_scan(const char* directory) {
    try {
    if (!directory || !*directory) return fail("adobe effects: no folder");
    auto r = qd::plugins::scanAdobe(directory);
    return r ? 1 : fail(r.error().message);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

namespace {
qd::fx::EffectScan g_effects;  // the last scan: what the program reads, and what it refused
}

int qd_effects_scan(const char* user_directory, const char* shipped_directory) {
    try {
    // The user's folder first: an id installed there wins over the same id shipped with the program.
    g_effects = qd::fx::scanEffectFolders(user_directory ? user_directory : "",
                                         shipped_directory ? shipped_directory : "");
    return int(g_effects.accepted.size());
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_effects_json(void) {
    try {
    static thread_local std::string out;
    Json root = Json::object();
    Json effects = Json::array();
    for (const auto& a : g_effects.accepted) {
        Json e = Json::object();
        e["id"] = a.manifest.id;
        e["name"] = a.manifest.name;
        e["version"] = a.manifest.version;
        e["category"] = a.manifest.category;
        e["folder"] = a.folder;
        effects.push(std::move(e));
    }
    Json refused = Json::array();
    for (const auto& r : g_effects.refused) {
        Json e = Json::object();
        e["path"] = r.path;
        e["reason"] = r.reason;
        refused.push(std::move(e));
    }
    root["effects"] = std::move(effects);
    root["refused"] = std::move(refused);
    out = root.dump();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_adobe_effects_scan_installed(void) {
    try {
    auto r = qd::plugins::scanInstalledAdobe();
    return r ? 1 : fail(r.error().message);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_plugin_folders_json(void) {
    try {
    static thread_local std::string out;
    qd::Json arr = qd::Json::array();
    for (const std::string& f : qd::plugins::installedPluginFolders()) arr.push(qd::Json(f));
    out = arr.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_adobe_effects_status_json(void) {
    try {
    static thread_local std::string out;
    out = qd::plugins::adobeStatusJson();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_sandbox_status_json(void) {
    try {
    static thread_local std::string out;
    Json j = Json::object();
    if (auto s = sandbox()) {
        const auto st = s->status();
        j["running"] = st.running;
        j["state"] = st.state;
        j["restarts"] = static_cast<int64_t>(st.restarts);
        j["pid"] = static_cast<int64_t>(st.workerPid);
        j["last_error"] = st.lastError;
    } else {
        j["running"] = false;
        j["state"] = "stopped";
    }
    out = j.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_sandbox_first_frame(const char* path, qd_sandbox_frame* out) {
    try {
    static thread_local SandboxResult last;
    if (auto s = sandbox()) {
        last = s->firstFrame(path ? path : "");
    } else {
        last = SandboxResult{};
        last.reason = "isolated decoding is not running";
    }
    if (out) {
        out->verdict = static_cast<int>(last.verdict);
        out->reason = last.reason.c_str();
        out->width = last.width;
        out->height = last.height;
        out->png = last.png.empty() ? nullptr : last.png.data();
        out->png_size = static_cast<int>(last.png.size());
    }
    return static_cast<int>(last.verdict);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_sandbox_stop(void) {
    try {
    std::shared_ptr<MediaSandbox> s;
    {
        std::lock_guard lock(g_sandboxMutex);
        s = std::move(g_sandbox);
    }
    s.reset();  // stops the worker (ordered shutdown, bounded) outside the lock
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

qd_id qd_sequence_add(qd_project* p, const char* name, int w, int h, int num, int den) {
    try {
    if (!p) return fail("null project");
    if (w <= 0 || h <= 0 || num <= 0 || den <= 0) return fail("invalid sequence settings");
    return p->project->addSequence(name ? name : "Sequence", w, h, FrameRate{Rational(num, den)})->id;
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

qd_id qd_sequence_at(qd_project* p, int index) {
    try {
    if (!p || index < 0 || index >= static_cast<int>(p->project->sequences.size())) return fail("no such sequence");
    return p->project->sequences[static_cast<size_t>(index)]->id;
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

int qd_sequence_format(qd_project* p, qd_id seq, int* width, int* height, int* fps_num, int* fps_den, int* sample_rate) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    std::shared_lock pl(p->project->lock);
    if (width) *width = s->width;
    if (height) *height = s->height;
    if (fps_num) *fps_num = int(s->frameRate.fps.num);
    if (fps_den) *fps_den = int(s->frameRate.fps.den);
    if (sample_rate) *sample_rate = s->audioFormat.sampleRate;
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sequence_set_format(qd_project* p, qd_id seq, int width, int height, int fps_num, int fps_den, int sample_rate, int scale_motion) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (fps_num <= 0 || fps_den <= 0) return fail("invalid frame rate");
    auto r = p->editor->setSequenceFormat(*s, {width, height, FrameRate{Rational(fps_num, fps_den)}, sample_rate}, scale_motion != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_project_active_sequence(qd_project* p) {
    try {
    if (!p) return fail("null project");
    const int index = p->project->sequenceToOpen();
    if (index < 0) return fail("the project has no sequence");
    return p->project->sequences[static_cast<size_t>(index)]->id;
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

int qd_project_set_active_sequence(qd_project* p, qd_id seq) {
    try {
    if (!p || !seq) return fail("null project or sequence");
    if (!p->project->findSequence(seq)) return fail("no such sequence");
    p->project->activeSequence = seq;
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_sequence_tracks_json(qd_project* p, qd_id seq) {
    try {
    Json arr = Json::array();
    if (auto s = seqOf(p, seq)) {
        for (const auto* list : {&s->videoTracks, &s->audioTracks})
            for (const auto& t : *list) {
                Json j = Json::object();
                j["id"] = Json(t->id);
                j["kind"] = t->type == TrackType::Video ? "video" : "audio";
                j["name"] = t->name;
                j["muted"] = t->muted;
                j["locked"] = t->locked;
                arr.push(std::move(j));
            }
    }
    g_scratch = arr.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

double qd_sequence_duration(qd_project* p, qd_id seq) {
    try {
    auto s = seqOf(p, seq);
    return s ? s->duration().toDouble() : 0.0;
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

qd_id qd_track_add(qd_project* p, qd_id seq, int type) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->addTrack(*s, type == QD_TRACK_AUDIO ? TrackType::Audio : TrackType::Video);
    return r ? r.value()->id : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

qd_id qd_clip_add_media(qd_project* p, qd_id seq, qd_id track, const char* path, double start, double in, double dur) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    std::optional<Time> d;
    if (dur > 0) d = secs(dur);
    auto r = p->editor->addMediaClip(*s, track, path ? path : "", secs(start), secs(in), d);
    return r ? r.value()->id : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

const char* qd_clip_generator_json(qd_project* p, qd_id seq, qd_id clip) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return "";
    std::shared_lock pl(p->project->lock);
    const ClipPtr c = s->findClip(clip).second;
    if (!c || !c->generator) return fail("the clip is not a graphic"), "";
    g_scratch = c->generator->toJson().dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_clip_set_generator(qd_project* p, qd_id seq, qd_id clip, const char* graph_json) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    const Clip* c = clipOf(p, *s, clip);
    if (!c) return 0;
    if (c->kind != Clip::Kind::Generator) return fail("the clip is not a graphic");
    const auto j = Json::parse(graph_json ? graph_json : "");
    if (!j) return fail(j);
    if (const auto g = NodeGraph::fromJson(j.value()); !g) return fail(g);
    auto r = p->editor->modifyClip(*s, clip, "Graphic", [graph = j.value()](Clip& cl) {
        if (auto g = NodeGraph::fromJson(graph)) cl.generator = std::make_shared<NodeGraph>(std::move(g.value()));
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_clip_add_generator(qd_project* p, qd_id seq, qd_id track, const char* graph_json, double start,
                            double duration, const char* name) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto j = Json::parse(graph_json ? graph_json : "");
    if (!j) return fail(j);
    auto g = NodeGraph::fromJson(j.value());
    if (!g) return fail(g);
    auto r = p->editor->addGeneratorClip(*s, track, std::make_shared<NodeGraph>(std::move(g.value())), secs(start),
                                         secs(duration), name ? name : "Generator");
    return r ? r.value()->id : fail(r);
}

qd_id qd_clip_add_adjustment(qd_project* p, qd_id seq, qd_id track, double start, double duration, const char* name) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->addAdjustmentClip(*s, track, secs(start), secs(duration), name ? name : "Adjustment Layer");
    return r ? r.value()->id : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

qd_id qd_clip_add_copy(qd_project* p, qd_id from_seq, qd_id clip, qd_id to_seq, qd_id track, double start,
                       double duration) {
    auto from = seqOf(p, from_seq);
    if (!from) return 0;
    Clip* source = clipOf(p, *from, clip);
    if (!source) return 0;
    const Clip copy = *source;  // held by value: the copy is made from this, not from a pointer into the sequence
    auto to = seqOf(p, to_seq);
    if (!to) return 0;
    auto r = p->editor->addClipCopy(*to, track, copy, secs(start),
                                    duration > 0 ? std::optional<Time>(secs(duration)) : std::nullopt);
    return r ? r.value()->id : fail(r);
}

int qd_clip_remove(qd_project* p, qd_id seq, qd_id clip) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->removeClip(*s, clip);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_move(qd_project* p, qd_id seq, qd_id clip, double start, qd_id track) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->moveClip(*s, clip, secs(start), track);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_move_overwrite(qd_project* p, qd_id seq, qd_id clip, double new_start, qd_id new_track) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clip) return 0;
    auto r = p->editor->moveOverwrite(*s, clip, secs(new_start), new_track);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_place(qd_project* p, qd_id seq, const qd_id* clips, const double* starts, const qd_id* tracks, int count, int copy, qd_id* out_ids,
                   int max_ids) {
    return qd_clips_place_how(p, seq, clips, starts, tracks, count, copy ? 1 : 0, out_ids, max_ids);
}

int qd_clips_place_how(qd_project* p, qd_id seq, const qd_id* clips, const double* starts, const qd_id* tracks, int count, int how,
                       qd_id* out_ids, int max_ids) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clips || !starts || count < 1) return fail("nothing to place");
    std::vector<qd::Editor::Placement> places;
    for (int i = 0; i < count; ++i) places.push_back({clips[i], secs(starts[i]), tracks ? tracks[i] : 0});
    auto r = p->editor->placeClips(*s, std::move(places), (how & 1) != 0, {(how & 2) != 0, (how & 4) != 0, (how & 8) != 0});
    if (!r) return fail(r);
    for (int i = 0; out_ids && i < max_ids && i < int(r.value().size()); ++i) out_ids[i] = r.value()[std::size_t(i)];
    return int(r.value().size());
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_remove(qd_project* p, qd_id seq, const qd_id* clips, int count) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clips || count < 1) return fail("nothing to remove");
    auto r = p->editor->removeClips(*s, {clips, clips + count});
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_clips_copy_json(qd_project* p, qd_id seq, const qd_id* clips, int count) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clips || count < 1) { fail("nothing to copy"); return ""; }
    std::shared_lock guard(p->project->lock);
    g_scratch = p->editor->copyClips(*s, {clips, clips + count}).dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_clips_paste(qd_project* p, qd_id seq, const char* clips_json, double at, qd_id video_track, qd_id audio_track, int insert,
                   qd_id* out_ids, int max_ids) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clips_json) return fail("nothing to paste");
    auto j = Json::parse(clips_json);
    if (!j) return fail("the clipboard cannot be read");
    auto r = p->editor->pasteClips(*s, j.value(), secs(at), video_track, audio_track, insert != 0);
    if (!r) return fail(r);
    for (int i = 0; out_ids && i < max_ids && i < int(r.value().size()); ++i) out_ids[i] = r.value()[std::size_t(i)];
    return int(r.value().size());
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_group(qd_project* p, qd_id seq, const qd_id* clips, int count, int on) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clips || count < 1) return fail("no clips");
    auto r = p->editor->groupClips(*s, {clips, clips + count}, on != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_set_label(qd_project* p, qd_id seq, const qd_id* clips, int count, int label) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clips || count < 1) return fail("no clips");
    auto r = p->editor->labelClips(*s, {clips, clips + count}, label);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_set_adjust(qd_project* p, qd_id seq, const qd_id* clips, int count, int on) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clips || count < 1) return fail("no clips");
    auto r = p->editor->setClipsAdjust(*s, {clips, clips + count}, on != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_track_set_label(qd_project* p, qd_id seq, qd_id track, int label) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return fail("sequence not found");
    auto r = p->editor->labelTrack(*s, track, label);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_track_rename(qd_project* p, qd_id seq, qd_id track, const char* name) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return fail("sequence not found");
    auto r = p->editor->renameTrack(*s, track, name ? name : "");
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_rename(qd_project* p, qd_id seq, qd_id clip, const char* name) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return fail("sequence not found");
    auto r = p->editor->renameClip(*s, clip, name ? name : "");
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_tracks_remove(qd_project* p, qd_id seq, const qd_id* tracks, int count) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !tracks || count < 1) return fail("no tracks");
    auto r = p->editor->removeTracks(*s, {tracks, tracks + count});
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_trim(qd_project* p, qd_id seq, qd_id clip, double start, double dur) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->trimClip(*s, clip, secs(start), secs(dur));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_clip_split(qd_project* p, qd_id seq, qd_id clip, double at) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->splitClip(*s, clip, secs(at));
    return r ? r.value()->id : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

int qd_clip_set_motion(qd_project* p, qd_id seq, qd_id clip, const char* prop, double x, double y, double time, int ease) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clipOf(p, *s, clip)) return 0;
    std::string key = prop ? prop : "";
    if (key != "position" && key != "scale" && key != "anchor" && key != "rotation" && key != "opacity" && !qd::ClipMotion{}.cropSide(key))
        return fail("unknown motion property '" + key + "'");
    const Interpolation interp = ease == 2 ? Interpolation::Hold : ease == 1 ? Interpolation::Bezier : Interpolation::Linear;
    const Easing easing = Easing::easeInOut();
    auto r = p->editor->modifyClip(*s, clip, "Change " + key, [=](Clip& c) {
        auto setV = [&](AnimatedProperty<Vec2>& a) {
            Vec2 v{float(x), float(y)};
            if (time < 0) a.set(v);
            else if (ease == 0) a.putKeyframe(secs(time), v);  // one that is there keeps its way to the next
            else a.setKeyframe(secs(time), v, interp, easing);
        };
        auto setF = [&](AnimatedProperty<float>& a) {
            if (time < 0) a.set(float(x));
            else if (ease == 0) a.putKeyframe(secs(time), float(x));
            else a.setKeyframe(secs(time), float(x), interp, easing);
        };
        if (key == "position") setV(c.motion.position);
        else if (key == "scale") setV(c.motion.scale);
        else if (key == "anchor") setV(c.motion.anchor);
        else if (key == "rotation") setF(c.motion.rotation);
        else if (auto* side = c.motion.cropSide(key)) setF(*side);
        else setF(c.motion.opacity);
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_blend(qd_project* p, qd_id seq, qd_id clip, const char* mode) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    BlendMode m = blendModeFromName(mode ? mode : "normal");
    auto r = p->editor->modifyClip(*s, clip, "Blend Mode", [=](Clip& c) { c.motion.blend = m; });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_curve(qd_project* p, qd_id seq, qd_id clip, const char* prop, const qd_curve_point* points, int count) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    const std::string key = prop ? prop : "";
    const bool volume = key == "volume";
    if (!volume && key != "opacity") return fail("curve: volume or opacity");
    if (count < 0 || (count > 0 && !points)) return fail("no points");
    std::vector<qd_curve_point> all(points, points + count);
    for (const auto& k : all) {
        if (!std::isfinite(k.time) || !std::isfinite(k.value)) return fail("a point is not a number");
        if (k.kind != 0 && k.kind != 1 && k.kind != 4 && k.kind != 5 && k.kind != 6) return fail("point kind: 0, 1, 4, 5 or 6");
        for (const float x : {k.x1, k.x2})
            if (!(x >= 0 && x <= 1)) return fail("a curve runs forward in time");
        if (!std::isfinite(k.y1) || !std::isfinite(k.y2)) return fail("a point is not a number");
    }
    auto r = p->editor->modifyClip(*s, clip, volume ? "Volume" : "Opacity", [&](Clip& c) {
        AnimatedProperty<float>& a = volume ? c.volumeDb : c.motion.opacity;
        if (all.empty() && a.isAnimated()) a.set(a.keyframes().front().value);
        a.clearKeyframes();
        for (const auto& k : all) {
            const bool own = k.x1 != 0 || k.y1 != 0 || k.x2 != 0 || k.y2 != 0;
            const Easing ease = k.kind == 5 ? Easing::easeIn() : k.kind == 6 ? Easing::easeOut() : k.kind != 1 ? Easing{} : own ? Easing{k.x1, k.y1, k.x2, k.y2} : Easing::easeInOut();
            const double value = volume ? std::clamp(k.value, -96.0, 15.0) : std::clamp(k.value, 0.0, 1.0);
            a.setKeyframe(secs(k.time), float(value), k.kind == 4 ? Interpolation::Hold : k.kind == 0 ? Interpolation::Linear : Interpolation::Bezier, ease);
        }
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_volume(qd_project* p, qd_id seq, qd_id clip, double db, double time) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->modifyClip(*s, clip, "Volume", [=](Clip& c) {
        if (time < 0) c.volumeDb.set(float(db)); else c.volumeDb.putKeyframe(secs(time), float(db));
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_pan(qd_project* p, qd_id seq, qd_id clip, double pan) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->modifyClip(*s, clip, "Pan", [=](Clip& c) { c.pan = float(std::clamp(pan, -1.0, 1.0)); });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_channels(qd_project* p, qd_id seq, qd_id clip, int channels) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (channels < 0 || channels > 4) return fail("unknown channel setting");
    auto r = p->editor->modifyClip(*s, clip, "Audio Channels", [=](Clip& c) { c.channels = static_cast<Clip::Channels>(channels); });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_sound_kind(qd_project* p, qd_id seq, qd_id clip, int kind) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (kind < -1 || kind > 3) return fail("unknown kind of sound");
    auto r = p->editor->modifyClip(*s, clip, "Audio Type", [=](Clip& c) { c.soundKind = kind; });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_enabled(qd_project* p, qd_id seq, qd_id clip, int enabled) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->modifyClip(*s, clip, enabled ? "Enable" : "Disable", [=](Clip& c) { c.enabled = enabled != 0; });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sequence_switch_angle(qd_project* p, qd_id seq, const qd_id* tracks, int count, qd_id active, double at) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!tracks || count <= 0) return fail("no angles");
    auto r = p->editor->switchAngle(*s, std::vector<ObjectId>(tracks, tracks + count), active, secs(at));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sequence_set_angle(qd_project* p, qd_id seq, const qd_id* tracks, int count, qd_id active, double at) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!tracks || count <= 0) return fail("no angles");
    auto r = p->editor->switchAngle(*s, std::vector<ObjectId>(tracks, tracks + count), active, secs(at), false);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_fades(qd_project* p, qd_id seq, qd_id clip, double in, double out) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clipOf(p, *s, clip)) return 0;
    if (!std::isfinite(in) || !std::isfinite(out)) return fail("a fade needs a length");
    auto r = p->editor->modifyClip(*s, clip, "Fade", [=](Clip& c) {
        const double length = c.duration.toDouble();
        if (in >= 0) c.fadeIn = secs(std::min(in, length));
        if (out >= 0) c.fadeOut = secs(std::min(out, length));
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_synchronize(qd_project* p, qd_id seq, const qd_id* clips, int count, int by) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!clips || count < 2) return fail("select two or more clips to synchronize");
    if (by < 0 || by > 3) return fail("unknown synchronize point");
    auto r = p->editor->synchronize(*s, std::vector<ObjectId>(clips, clips + count), static_cast<Editor::SyncPoint>(by));
    return r ? 1 : fail(r);
}

const char* qd_clips_listen(qd_project* p, qd_id seq, const qd_id* clips, int count, int correct_drift, int (*progress)(double done, void* user), void* user) {
    static thread_local std::string text;
    try {
    auto s = seqOf(p, seq);
    if (!s) return nullptr;
    if (!clips || count < 2) return fail("select two or more clips to synchronize"), nullptr;
    auto r = p->editor->listenTogether(*s, std::vector<ObjectId>(clips, clips + count), correct_drift != 0, [&](double v) { return !progress || progress(v, user) != 0; });
    if (!r) return fail(r), nullptr;
    Json out = Json::array();
    for (const auto& place : r.value()) {
        Json one = Json::object();
        one["clip"] = std::to_string(place.clip), one["start"] = place.start.toDouble(), one["rate"] = place.rate, one["found"] = place.found;
        out.push(std::move(one));
    }
    text = out.dump(0);
    return text.c_str();
    } catch (const std::exception& e) { return fail(e.what()), nullptr; } catch (...) { return fail("unhandled exception"), nullptr; }
}

int qd_clips_place_sounds(qd_project* p, qd_id seq, const char* places_json) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    const auto read = Json::parse(places_json ? places_json : "");
    if (!read || !read.value().isArray()) return fail("the places are not JSON");
    std::vector<Editor::SoundPlace> places;
    for (const Json& one : read.value().asArray())
        places.push_back({std::strtoull(one.at("clip").asString().c_str(), nullptr, 10), secs(one.at("start").asNumber()), one.at("rate").asNumber(1), one.at("found").asBool()});
    auto r = p->editor->placeSounds(*s, std::move(places));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sequence_sound_habit(qd_project* p, qd_id seq, int which, int set, int quietly) {
    try {
    auto s = seqOf(p, seq);
    if (!s || which < 0 || which > 1) return s ? (fail("no such setting"), -1) : -1;
    bool Sequence::* habit = which ? &Sequence::automationFollows : &Sequence::softCuts;
    if (set >= 0 && quietly) {
        std::unique_lock l(p->project->lock);
        (*s).*habit = set != 0;
        s->touch();
    } else if (set >= 0 && (*s).*habit != (set != 0))
        if (auto r = p->editor->setSoundHabit(*s, habit, set != 0); !r) return fail(r), -1;
    return (*s).*habit ? 1 : 0;
    } catch (const std::exception& e) { return fail(e.what()), -1; } catch (...) { return fail("unhandled exception"), -1; }
}

int qd_clips_merge(qd_project* p, qd_id seq, const qd_id* clips, int count, int by, int drop_own_sound) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!clips || count < 2) return fail("select one video clip and the sound that belongs to it");
    if (by < 0 || by > 3) return fail("unknown synchronize point");
    auto r = p->editor->mergeClips(*s, std::vector<ObjectId>(clips, clips + count), static_cast<Editor::SyncPoint>(by), drop_own_sound != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_cut_at(qd_project* p, qd_id seq, qd_id clip, const double* times, int count) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return -1;
    if (count < 0 || (count && !times)) { fail("no times"); return -1; }
    std::vector<Time> at;
    for (int i = 0; i < count; ++i) at.push_back(s->frameRate.timeOfFrame(s->frameRate.frameAt(secs(times[i]) + s->frameRate.frameDuration() * Rational(1, 2))));
    auto r = p->editor->cutClipAt(*s, clip, std::move(at));
    if (!r) { fail(r); return -1; }
    return int(r.value());
    } catch (const std::exception& e) { fail(e.what()); return -1; } catch (...) { fail("unhandled exception"); return -1; }
}

int qd_clip_set_frame_hold(qd_project* p, qd_id seq, qd_id clip, int on, double at, int hold_filters) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->setFrameHold(*s, clip, on != 0, secs(at), hold_filters != 0);
    return r ? 1 : fail(r);
}

int qd_clip_set_transition(qd_project* p, qd_id seq, qd_id clip, const char* type, double duration) {
    return qd_clip_set_transition_at(p, seq, clip, 0, type, duration, 0);
}

int qd_clip_set_transition_at(qd_project* p, qd_id seq, qd_id clip, int at_end, const char* type, double duration, double before) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    std::string t = type ? type : "";
    if (!t.empty()) {
        if (t.rfind("atrans.", 0) == 0) {
            if (!AudioEffectRegistry::instance().create(t)) return fail("not a transition type: " + t);
        } else {
            NodePtr n = NodeRegistry::instance().create(t);
            if (!n || n->inputCount() != 2) return fail("not a transition type: " + t);
        }
    }
    auto r = p->editor->modifyClip(*s, clip, "Transition", [=](Clip& c) {
        auto& at = at_end ? c.transitionOut : c.transitionIn;
        if (t.empty() || duration <= 0) return at.reset();
        if (!at || at->type != t) at = Transition{.type = t};  // the same one keeps its settings
        at->duration = secs(duration);
        at->before = at_end ? Time{} : secs(std::clamp(before, 0.0, duration));
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_transition_json(qd_project* p, qd_id seq, qd_id clip, int at_end, const char* type) {
    try {
    Transition how;
    how.type = type ? type : "";
    if (seq) {
        auto s = seqOf(p, seq);
        if (!s) return "";
        std::shared_lock pl(p->project->lock);
        const Clip* c = s->findClip(clip).second.get();
        const auto& at = c && at_end ? c->transitionOut : c ? c->transitionIn : std::optional<Transition>();
        if (!at) return "";
        how = *at;
    }
    Json j = Json::object();
    j["type"] = how.type;
    j["from"] = how.from;
    j["to"] = how.to;
    j["easeOut"] = how.easeOut;
    j["easeIn"] = how.easeIn;
    j["reverse"] = how.reverse;
    Json list = Json::array();
    if (const NodePtr n = NodeRegistry::instance().create(how.type)) {
        if (how.settings.isObject()) {
            Json own = Json::object();
            own["params"] = how.settings;
            n->paramsFromJson(own);
        }
        std::vector<std::pair<std::string, const Param*>> order;
        for (const auto& [key, prm] : n->params())
            if (key != "progress") order.emplace_back(key, &prm);
        std::ranges::stable_sort(order, {}, [](const auto& e) { return e.second->order; });
        for (const auto& [key, prm] : order) {
            Json one = Json::object();
            one["key"] = key;
            one["label"] = prm->label;
            one["type"] = prm->type == Param::Type::Vec2 ? "vec2" : prm->type == Param::Type::Color ? "color" : prm->type == Param::Type::Choice ? "choice"
                        : prm->type == Param::Type::Bool ? "bool" : prm->type == Param::Type::String ? "string" : "float";
            one["min"] = prm->minValue;
            one["max"] = prm->maxValue;
            one["unit"] = prm->unit;
            one["coded"] = prm->coded;
            Json choices = Json::array();
            for (const auto& c : prm->choices) choices.push(c);
            one["choices"] = std::move(choices);
            Json v = Json::array();
            if (prm->type == Param::Type::Vec2) {
                const Vec2 a = prm->v2.staticValue();
                v.push(a.x), v.push(a.y);
            } else if (prm->type == Param::Type::Color) {
                const Color a = prm->c.staticValue();
                v.push(a.r), v.push(a.g), v.push(a.b), v.push(a.a);
            } else {
                v.push(prm->f.staticValue());
            }
            one["value"] = std::move(v);
            list.push(std::move(one));
        }
    }
    j["params"] = std::move(list);
    g_scratch = j.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_transition_set(qd_project* p, qd_id seq, qd_id clip, int at_end, const char* changes_json) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    const Clip* c = clipOf(p, *s, clip);
    if (!c) return 0;
    const auto& now = at_end ? c->transitionOut : c->transitionIn;
    if (!now) return fail("there is no transition there");
    const auto changes = Json::parse(changes_json ? changes_json : "");
    if (!changes || !changes.value().isObject()) return fail("the changes are an object");
    const NodePtr n = NodeRegistry::instance().create(now->type);
    Json settings = now->settings.isObject() ? now->settings : Json::object();
    if (const Json& values = changes.value().at("values"); values.isObject()) {
        if (!n) return fail("this transition has no settings");
        if (now->settings.isObject()) {
            Json own = Json::object();
            own["params"] = now->settings;
            n->paramsFromJson(own);
        }
        for (const auto& [key, v] : values.asObject()) {
            const Param* prm = n->findParam(key);
            if (!prm || key == "progress") return fail("the transition has no setting '" + key + "'");
            std::vector<double> q;
            if (v.isArray()) for (const Json& x : v.asArray()) q.push_back(x.asNumber());
            else q.push_back(v.asNumber());
            const std::size_t wanted = prm->type == Param::Type::Vec2 ? 2 : prm->type == Param::Type::Color ? 4 : 1;
            if (prm->type == Param::Type::String || q.size() != wanted || !std::ranges::all_of(q, [](double x) { return std::isfinite(x); })) return fail("a wrong value for '" + key + "'");
            Param& own = n->param(key);
            if (wanted == 2) own.v2 = Vec2{float(q[0]), float(q[1])};
            else if (wanted == 4) own.c = Color{float(q[0]), float(q[1]), float(q[2]), float(q[3])};
            else own.f = float(q[0]);
            settings[key] = n->toJson().at("params").at(key);
        }
    }
    Transition next = *now;
    next.lookFromJson(changes.value());
    next.settings = settings;
    auto r = p->editor->modifyClip(*s, clip, "Transition Settings", [=](Clip& cl) {
        auto& at = at_end ? cl.transitionOut : cl.transitionIn;
        if (at) at = next;
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_effect_add(qd_project* p, qd_id seq, qd_id clip, const char* type) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->addEffect(*s, clip, type ? type : "");
    return r ? r.value()->id() : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

int qd_effect_remove(qd_project* p, qd_id seq, qd_id clip, qd_id effect) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->removeEffect(*s, clip, effect);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

// An effect of a clip - of its picture or of its sound - by its id: switched off and on, moved in the order it is applied
// in, removed, or put back to the values it came with. Each is one undo step.
int qd_clip_effect_edit(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* what, int value) {
    try {
    auto s = seqOf(p, seq);
    const TrackPtr strip = s ? s->findStrip(clip) : nullptr;
    if (!s || (!strip && !clipOf(p, *s, clip))) return fail("clip not found");
    const std::string op = what ? what : "";
    if (op != "enable" && op != "move" && op != "remove" && op != "reset") return fail("unknown edit '" + op + "'");
    bool found = false;
    auto apply = [&](auto& chain, auto fresh, auto on) {
        const auto it = std::find_if(chain.begin(), chain.end(), [&](const auto& e) { return e->id() == effect; });
        if (it == chain.end()) return;
        found = true;
        if (op == "enable") on(**it);
        else if (op == "remove") chain.erase(it);
        else if (op == "reset") { if (auto n = fresh(**it)) *it = n; }
        else {
            auto held = *it;
            chain.erase(it);
            chain.insert(chain.begin() + std::clamp<std::ptrdiff_t>(value, 0, std::ptrdiff_t(chain.size())), held);
        }
    };
    const char* label = op == "enable" ? (value ? "Turn Effect On" : "Turn Effect Off") : op == "move" ? "Reorder Effects" : op == "remove" ? "Remove Effect" : "Reset Effect";
    const auto applySound = [&](std::vector<AudioEffectPtr>& chain) {
        apply(chain,
              [](const AudioEffect& e) -> AudioEffectPtr {
                  AudioEffectPtr n = AudioEffectRegistry::instance().create(e.type());
                  if (!n) return nullptr;
                  Json j = n->toJson();
                  j["id"] = e.toJson().at("id");
                  j["enabled"] = e.enabled();
                  return audioEffectFromJson(j);
              },
              [&](AudioEffect& e) { e.setEnabled(value != 0); });
    };
    if (strip) {
        auto r = p->editor->editMixer(*s, label, [&]() -> Result<void> {
            applySound(strip->audioEffects);
            if (!found) return makeError("effect not found");
            return {};
        });
        return r ? 1 : fail(r);
    }
    auto r = p->editor->modifyClip(*s, clip, label, [&](Clip& c) {
        apply(c.effects,
              [](const Node& e) -> NodePtr {
                  NodePtr n = NodeRegistry::instance().create(e.typeName());
                  if (!n) return nullptr;
                  Json j = n->toJson();
                  j["id"] = e.toJson().at("id");
                  j["enabled"] = e.enabled();
                  return nodeFromJson(j);
              },
              [&](Node& e) { e.setEnabled(value != 0); });
        applySound(c.audioEffects);
    });
    if (!r) return fail(r);
    return found ? 1 : fail("effect not found");
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

} // extern "C"
namespace {
// An effect of the clip, or a node of its generator graph (a Text layer), by id.
Node* clipNode(Clip& c, qd_id id) {
    for (auto& e : c.effects)
        if (e->id() == id) return e.get();
    if (c.generator)
        if (NodePtr n = c.generator->find(id)) return n.get();
    return nullptr;
}
}  // namespace
extern "C" {

int qd_effect_set_name(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* name) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    Clip* c = clipOf(p, *s, clip);
    if (!c || !clipNode(*c, effect)) return c ? fail("effect not found") : 0;
    const std::string n = name ? name : "";
    auto r = p->editor->modifyClip(*s, clip, "Effect name", [=](Clip& cl) {
        if (Node* e = clipNode(cl, effect)) e->setName(n);
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_curve_samples(const char* points, int wrap, int flat, int count, float* out) {
    if (!out || count < 2 || count > 65536) return fail("invalid curve request");
    try {
        grade::curveSamples(grade::curvePoints(points ? points : ""), wrap != 0, flat != 0, out, static_cast<size_t>(count));
        return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_white_balance_for(double r, double g, double b, double* temperature, double* tint) {
    if (!temperature || !tint || !std::isfinite(r + g + b)) return fail("invalid colour");
    float t = 0, i = 0;
    grade::balanceFor({float(r), float(g), float(b)}, t, i);
    *temperature = t;
    *tint = i;
    return 1;
}

int qd_clip_auto_tone(qd_project* p, qd_id seq, qd_id clip, double time, qd_tone* out) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !out) return s ? fail("no place for the result") : 0;
    std::string path;
    double at = 0;
    {
        std::shared_lock pl(p->project->lock);
        Clip* c = clipOf(p, *s, clip);
        if (!c) return 0;
        if (c->mediaPath.empty()) return fail("this clip has no picture file to measure");
        const Time t = secs(std::clamp(time, c->start.toDouble(), std::max(c->start.toDouble(), c->end().toDouble() - 0.001)));
        path = c->mediaPath;
        at = c->sourceTime(t).toDouble();
    }
    auto reader = p->project->media.openOwn(path);
    if (!reader) return fail(reader);
    const MediaInfo& info = reader.value()->info();
    if (!info.hasVideo) return fail("no picture in this file");
    auto frame = reader.value()->videoFrame(secs(info.isStill ? 0.0 : std::clamp(at, 0.0, std::max(0.0, info.duration.toDouble() - 0.05))));
    if (!frame || !frame.value()) return frame ? fail("no frame at that time") : fail(frame);
    const Image& img = *frame.value();
    const int step = std::max(1, int(std::sqrt(double(img.width()) * img.height() / 20000)));
    std::vector<grade::Rgb> pixels;
    for (int y = step / 2; y < img.height(); y += step)
        for (int x = step / 2; x < img.width(); x += step) {
            const float* px = img.row(y) + x * 4;
            if (px[3] > 0.5f) pixels.push_back({px[0] / px[3], px[1] / px[3], px[2] / px[3]});
        }
    const grade::Basic b = grade::autoTone(pixels);
    *out = {b.temperature, b.tint, b.exposure, b.contrast, b.highlights, b.shadows, b.whites, b.blacks, b.saturation};
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

} // extern "C": C++ helpers below
namespace {
// A copy of a clip as it is now, and the sequence it is in. The copy may be looked at for as long as it takes; whatever
// reads the sequence itself (a nested one, or what lies under an adjustment) does it through see(), under the lock.
struct Looked {
    std::shared_ptr<Sequence> seq;
    ClipPtr clip;
    NodePtr effect;
};
std::optional<Looked> lookAt(qd_project* p, qd_id seq, qd_id clip, qd_id effect) {
    auto s = seqOf(p, seq);
    if (!s) return std::nullopt;
    std::shared_lock pl(p->project->lock);
    Clip* c = clipOf(p, *s, clip);
    if (!c) return std::nullopt;
    Looked l{s, c->clone(), nullptr};
    l.clip->id = c->id;
    if (effect) {
        const auto e = std::find_if(c->effects.begin(), c->effects.end(), [&](const NodePtr& n) { return n->id() == effect; });
        if (e == c->effects.end()) {
            fail("effect not found");
            return std::nullopt;
        }
        const std::size_t at = std::size_t(e - c->effects.begin());
        for (std::size_t i = 0; i < l.clip->effects.size() && i < c->effects.size(); ++i) l.clip->effects[i]->setId(c->effects[i]->id());
        l.effect = l.clip->effects.at(at);
    }
    return l;
}
Time inside(const Clip& c, double time) { return secs(std::clamp(time, c.start.toDouble(), std::max(c.start.toDouble(), c.end().toDouble() - 0.001))); }
}  // namespace
extern "C" {

qd_id qd_sequence_grade(qd_project* p, qd_id seq) {
    try {
    const auto s = seqOf(p, seq);
    if (!s) return 0;
    std::shared_lock pl(p->project->lock);
    return s->gradeClip().id;
    } catch (const std::exception& e) { fail(e.what()); return 0; } catch (...) { fail("unhandled exception"); return 0; }
}

const char* qd_effect_copy(qd_project* p, qd_id seq, qd_id clip, qd_id effect) {
    static thread_local std::string text;
    text.clear();
    try {
    const auto s = seqOf(p, seq);
    if (!s) return text.c_str();
    std::shared_lock pl(p->project->lock);
    if (Clip* c = clipOf(p, *s, clip)) {
        if (const Node* n = clipNode(*c, effect)) text = n->toJson().dump(0);
        else fail("effect not found");
    }
    } catch (const std::exception& e) { fail(e.what()); } catch (...) { fail("unhandled exception"); }
    return text.c_str();
}

qd_id qd_effect_paste(qd_project* p, qd_id seq, qd_id clip, const char* effect_text, int at) {
    try {
    const auto s = seqOf(p, seq);
    if (!s) return 0;
    const auto j = Json::parse(effect_text ? effect_text : "");
    if (!j || !j.value().isObject()) return fail("this is not an effect"), 0;
    const NodePtr n = nodeFromJson(j.value());
    if (!n || n->inputCount() != 1) return fail("this effect is not known here"), 0;
    n->setId(generateId());
    for (auto& m : n->masks()) m.id = generateId();
    const Json kept = n->toJson();  // every redo makes its own copy
    const auto r = p->editor->modifyClip(*s, clip, "Paste effect", [=](Clip& c) {
        const std::size_t place = at < 0 ? c.effects.size() : std::min(std::size_t(at), c.effects.size());
        c.effects.insert(c.effects.begin() + std::ptrdiff_t(place), nodeFromJson(kept));
    });
    if (!r) return fail(r), 0;
    return n->id();
    } catch (const std::exception& e) { fail(e.what()); return 0; } catch (...) { fail("unhandled exception"); return 0; }
}

int qd_clip_effects_on(qd_project* p, qd_id seq, qd_id clip, double time, unsigned char* rgba, int width, int height) {
    try {
    if (!rgba || width < 1 || height < 1 || width > 4096 || height > 4096) return fail("no picture");
    const auto l = lookAt(p, seq, clip, 0);
    if (!l) return 0;
    if (l->clip->effects.empty()) return 1;
    int w = width;
    if (l->clip->kind == Clip::Kind::Media)
        if (const auto mi = p->project->media.probe(l->clip->mediaPath); mi && mi.value().hasVideo) w = mi.value().width;
    RenderContext ctx;
    ctx.time = l->clip->localTime(inside(*l->clip, time));
    ctx.rate = l->seq->frameRate;
    ctx.quality = float(width) / float(std::max(w, 1));
    ctx.width = w, ctx.height = int(std::lround(float(height) / ctx.quality));
    ConstImagePtr img = std::make_shared<Image>(Image::fromRGBA8(rgba, width, height, width * 4));
    for (const auto& fx : l->clip->effects)
        if (fx->enabled() && fx->typeName().rfind("fx.time.", 0) != 0 && fx->typeName() != "fx.keying.track_matte_key" && fx->typeName() != "fx.distort.warp_stabilizer")
            if (const ImagePtr out = runMasked(*fx, ctx, img); out && out->width() == width && out->height() == height) img = out;
    img->toRGBA8(rgba, width * 4);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_looks_json(void) {
    static const std::string text = [] {
        Json list = Json::array();
        for (const auto& [id, name] : fx::builtInLooks()) {
            Json one = Json::object();
            one["id"] = id, one["name"] = name;
            list.push(std::move(one));
        }
        return list.dump(0);
    }();
    return text.c_str();
}

int qd_clip_look_preview(qd_project* p, qd_id seq, qd_id clip, double time, const char* look, double intensity, unsigned char* rgba, int width, int height) {
    try {
    if (!rgba || width < 1 || height < 1 || width > 4096 || height > 4096) return fail("no picture");
    const auto l = lookAt(p, seq, clip, 0);
    if (!l) return 0;
    const auto& all = l->clip->effects;
    const auto own = std::find_if(all.begin(), all.end(), [](const NodePtr& n) { return n->typeName() == "fx.color.lumetri_creative"; });
    Renderer r(*p->project);
    const float quality = std::clamp(1.5f * float(width) / float(std::max(l->seq->width, 1)), 0.05f, 1.f);
    const auto pic = see(p, [&] { return r.effectInput(*l->seq, *l->clip, own != all.end() ? (*own)->id() : all.empty() ? 0 : all.front()->id(), inside(*l->clip, time), quality, nullptr, nullptr); });
    if (!pic) return fail(pic);
    if (!pic.value()) return fail("this clip has no picture");
    Image img = ops::resize(*pic.value(), width, height);
    if (const std::string name = look ? look : ""; !name.empty()) {
        const auto lut = fx::loadLook(name);
        if (!lut) return fail(lut);
        fx::applyPixelOp(img, gpu::OpLut3D, std::array<float, 16>{float(lut.value().size), float(std::clamp(intensity, 0.0, 200.0) / 100)}, lut.value().table);
    }
    img.toRGBA8(rgba, width * 4);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_match(qd_project* p, qd_id seq, qd_id clip, double time, double reference, double out[13]) {
    try {
    if (!out) return fail("no place for the result");
    const auto l = lookAt(p, seq, clip, 0);
    if (!l) return 0;
    const auto& all = l->clip->effects;
    const auto own = std::find_if(all.begin(), all.end(), [](const NodePtr& n) { return n->typeName() == "fx.color.color_balance"; });
    Renderer r(*p->project);
    const auto have = see(p, [&] {
        return own != all.end() ? r.effectInput(*l->seq, *l->clip, (*own)->id(), inside(*l->clip, time), 0.25f, nullptr, nullptr) : r.renderFrame(*l->seq, inside(*l->clip, time), {0.25f});
    });
    const auto want = see(p, [&] { return r.renderFrame(*l->seq, secs(std::max(reference, 0.0)), {0.25f}); });
    if (!have || !want) return fail(!have ? have : want);
    if (!have.value() || !want.value()) return fail("there is no picture to compare");
    const auto pixels = [](const Image& img) {
        std::vector<grade::Rgb> v;
        const int step = std::max(1, int(std::sqrt(double(img.width()) * img.height() / 20000)));
        for (int y = step / 2; y < img.height(); y += step)
            for (int x = step / 2; x < img.width(); x += step)
                if (const float* px = img.row(y) + x * 4; px[3] > 0.5f) v.push_back({px[0] / px[3], px[1] / px[3], px[2] / px[3]});
        return v;
    };
    const grade::Match m = grade::match(pixels(*have.value()), pixels(*want.value()));
    std::copy(std::begin(m.tints), std::end(m.tints), out);
    std::copy(std::begin(m.lights), std::end(m.lights), out + 9);
    out[12] = m.saturation;
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_main_hues(qd_project* p, qd_id seq, qd_id clip, double time, double* hues, int max) {
    try {
    if (!hues || max < 1) return fail("no place for the result");
    const auto l = lookAt(p, seq, clip, 0);
    if (!l) return 0;
    Renderer r(*p->project);
    const auto pic = see(p, [&] { return r.effectInput(*l->seq, *l->clip, l->clip->effects.empty() ? 0 : l->clip->effects.front()->id(), inside(*l->clip, time), 0.25f, nullptr, nullptr); });
    if (!pic) return fail(pic);
    if (!pic.value()) return fail("this clip has no picture");
    std::vector<grade::Rgb> px;
    const Image& i = *pic.value();
    for (std::size_t k = 0; k < i.pixelCount(); k += std::max<std::size_t>(1, i.pixelCount() / 40000))
        if (const float* c = i.data() + k * 4; c[3] > 0.5f) px.push_back({c[0] / c[3], c[1] / c[3], c[2] / c[3]});
    const auto found = grade::mainHues(px, std::size_t(max));
    std::copy(found.begin(), found.end(), hues);
    return int(found.size());
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_effect_set_masks(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* masks_json) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    Clip* c = clipOf(p, *s, clip);
    if (!c || !clipNode(*c, effect)) return c ? fail("effect not found") : 0;
    const auto j = Json::parse(masks_json ? masks_json : "[]");
    if (!j || !j.value().isArray()) return fail("masks are a list");
    std::vector<mask::Mask> list;
    for (const auto& m : j.value().asArray()) {
        list.push_back(mask::Mask::fromJson(m));
        if (list.back().drawn() && list.back().shape.staticValue().outlines.empty() && !list.back().shape.isAnimated()) return fail("a drawn mask needs an outline");
    }
    const auto r = p->editor->modifyClip(*s, clip, "Masks", [=](Clip& cl) {
        if (Node* e = clipNode(cl, effect)) e->masks() = list;
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

namespace {
int changeMask(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id id, const std::function<void(mask::Mask&)>& change) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    const Clip* c = clipOf(p, *s, clip);
    if (!c) return 0;
    const Node* e = clipNode(*const_cast<Clip*>(c), effect);
    if (!e || std::none_of(e->masks().begin(), e->masks().end(), [&](const mask::Mask& m) { return m.id == id; })) return fail("mask not found");
    const auto r = p->editor->modifyClip(*s, clip, "Mask", [=](Clip& cl) {
        if (Node* n = clipNode(cl, effect))
            for (auto& m : n->masks())
                if (m.id == id) change(m);
    });
    return r ? 1 : fail(r);
}
const auto putAt = [](auto& to, const auto& v, double time) {
    if (time < 0) to.clearKeyframes(), to.set(v);
    else to.putKeyframe(secs(time), v);
};
}  // namespace

int qd_mask_set_shape(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, const char* shape, double time) {
    try {
    const auto to = mask::shapeFrom(shape ? shape : "");
    if (to.outlines.empty() || std::isnan(time)) return fail("this is not an outline");
    return changeMask(p, seq, clip, effect, mask, [=](mask::Mask& m) { putAt(m.shape, to, time); });
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_mask_set_value(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, const char* what, double value, double time) {
    try {
    const std::string w = what ? what : "";
    if (!std::isfinite(value) || std::isnan(time) || (w != "feather" && w != "expansion" && w != "opacity")) return fail("a mask has no such value");
    return changeMask(p, seq, clip, effect, mask, [=](mask::Mask& m) { putAt(w == "feather" ? m.feather : w == "expansion" ? m.expansion : m.opacity, float(value), time); });
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_mask_view(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, double time, int width, int height, unsigned char* out) {
    try {
    if (!out || width < 1 || height < 1 || width > 16384 || height > 16384) return fail("no place for the result");
    const auto l = lookAt(p, seq, clip, effect);
    if (!l) return 0;
    Renderer r(*p->project);
    const float quality = std::clamp(float(width) / float(l->seq->width), 0.02f, 1.f);
    const auto v = see(p, [&] { return r.maskView(*l->seq, *l->clip, effect, mask, inside(*l->clip, time), quality); });
    if (!v) return fail(v);
    const Image img = v.value()->width() == width && v.value()->height() == height ? *v.value() : ops::resize(*v.value(), width, height);
    const float* px = std::as_const(img).data();
    for (std::size_t i = 0; i < img.pixelCount(); ++i) out[i] = static_cast<unsigned char>(std::lround(std::clamp(px[i * 4 + 3], 0.f, 1.f) * 255));
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

namespace {
// Big enough to find an edge in, and no bigger.
float lookQuality(const Looked& l, int size) { return std::clamp(1.5f * float(size) / float(std::max(l.seq->width, l.seq->height)), 0.05f, 1.f); }
}  // namespace

int qd_effect_input_color(qd_project* p, qd_id seq, qd_id clip, qd_id effect, double time, double x, double y, double* r, double* g, double* b) {
    try {
    if (!r || !g || !b) return fail("no place for the result");
    const auto l = lookAt(p, seq, clip, effect);
    if (!l) return 0;
    Renderer look(*p->project);
    int w = 0, h = 0;
    const auto in = see(p, [&] { return look.effectInput(*l->seq, *l->clip, effect, inside(*l->clip, time), 0.5f, &w, &h); });
    if (!in) return fail(in);
    if (!in.value()) return fail("this clip has no picture");
    const Image& i = *in.value();
    const int cx = int(x * i.width() / std::max(w, 1)), cy = int(y * i.height() / std::max(h, 1));
    double sum[4]{};
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
            const Color c = i.pixel(std::clamp(cx + dx, 0, i.width() - 1), std::clamp(cy + dy, 0, i.height() - 1));
            sum[0] += c.r, sum[1] += c.g, sum[2] += c.b, sum[3] += c.a;
        }
    if (sum[3] < 1e-3) return fail("the picture is clear there");
    *r = linearToSrgb(float(std::max(sum[0] / sum[3], 0.0))), *g = linearToSrgb(float(std::max(sum[1] / sum[3], 0.0))), *b = linearToSrgb(float(std::max(sum[2] / sum[3], 0.0)));
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_object_find(qd_project* p, qd_id seq, qd_id clip, double time, const double* points, int count, int take, const char* shape) {
    static thread_local std::string text;
    text.clear();
    try {
    if (!points || count < 1 || count > 100000) return fail("show where the object is first"), text.c_str();
    const auto l = lookAt(p, seq, clip, 0);
    if (!l) return text.c_str();
    Renderer r(*p->project);
    int w = 0, h = 0;
    const auto pic = see(p, [&] { return r.effectInput(*l->seq, *l->clip, l->clip->effects.empty() ? 0 : l->clip->effects.front()->id(), inside(*l->clip, time), lookQuality(*l, object::kBetter), &w, &h); });
    if (!pic) return fail(pic), text.c_str();
    if (!pic.value()) return fail("this clip has no picture"), text.c_str();
    object::Hint hint;
    hint.take = take != 0;
    for (int i = 0; i < count; ++i) hint.around.push_back({float(points[i * 2]), float(points[i * 2 + 1])});
    object::Matte before;
    if (const auto was = mask::shapeFrom(shape ? shape : ""); !was.outlines.empty()) before = object::matteOf(was, float(w), float(h));
    text = mask::shapeText(object::outline(object::find(*pic.value(), float(w) / float(pic.value()->width()), hint, before), float(w), float(h)));
    } catch (const std::exception& e) { fail(e.what()); } catch (...) { fail("unhandled exception"); }
    return text.c_str();
}

const char* qd_mask_track(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, double from, double to, int how, int better,
                  int (*progress)(double done, void* user), void* user) {
    static thread_local std::string text;
    text.clear();
    const auto none = [](auto&& why) { return fail(why), text.c_str(); };
    try {
    const auto l = lookAt(p, seq, clip, effect);
    if (!l) return text.c_str();
    const auto m = std::find_if(l->effect->masks().begin(), l->effect->masks().end(), [&](const mask::Mask& x) { return x.id == mask; });
    if (m == l->effect->masks().end()) return none("mask not found");
    if (!m->drawn()) return none("this mask follows its colour by itself");
    const FrameRate rate = l->seq->frameRate;
    const std::int64_t first = rate.frameAt(inside(*l->clip, from)), last = rate.frameAt(inside(*l->clip, to)), step = last < first ? -1 : 1;
    const int size = better ? object::kBetter : object::kFaster;
    const float quality = lookQuality(*l, size);
    Renderer r(*p->project);
    int w = 0, h = 0;
    const auto picture = [&](std::int64_t f) { return see(p, [&] { return r.effectInput(*l->seq, *l->clip, effect, std::max(rate.timeOfFrame(f), l->clip->start), quality, &w, &h); }); };
    const auto local = [&](std::int64_t f) { return l->clip->localTime(std::max(rate.timeOfFrame(f), l->clip->start)); };
    auto was = picture(first);
    if (!was) return none(was);
    if (!was.value()) return none("this clip has no picture");
    mask::Shape shape = m->shape.valueAt(local(first));
    const bool found = m->kind == mask::Kind::Object;
    object::Matte matte;
    if (found) matte = object::matteOf(shape, float(w), float(h), size);
    std::vector<std::pair<Time, mask::Shape>> keys{{local(first), shape}};
    std::string lost;
    for (std::int64_t f = first; f != last; f += step) {
        if (progress && !progress(double(std::abs(f - first)) / double(std::max<std::int64_t>(std::abs(last - first), 1)), user)) break;
        const auto now = picture(f + step);
        if (!now || !now.value()) break;
        if (found) {
            matte = object::follow(*was.value(), *now.value(), matte, size);
            shape = object::outline(matte, float(w), float(h));
            if (shape.outlines.empty()) { lost = "the object left the picture"; break; }
        } else {
            const auto by = object::motion(*was.value(), *now.value(), shape, float(w) / float(now.value()->width()), how ? object::Moves::PositionScaleRotation : object::Moves::Position, size);
            if (!by) { lost = "there is nothing inside the mask to follow"; break; }
            shape = mask::moved(shape, *by);
        }
        keys.emplace_back(local(f + step), shape);
        was = now;
    }
    if (keys.size() < 2) return none(lost.empty() ? std::string("nothing was followed") : lost);
    Json out = Json::object(), list = Json::array();
    out["start"] = timeToJson(l->clip->start), out["in"] = timeToJson(l->clip->sourceIn), out["speed"] = timeToJson(l->clip->speed);
    for (const auto& [t, v] : keys) {
        Json k = Json::object();
        k["t"] = timeToJson(t), k["v"] = mask::shapeText(v), k["hold"] = found;
        list.push(std::move(k));
    }
    out["keys"] = std::move(list);
    text = out.dump(0);
    if (progress) progress(1, user);
    return text.c_str();
    } catch (const std::exception& e) { return none(e.what()); } catch (...) { return none("unhandled exception"); }
}

int qd_mask_take_track(qd_project* p, qd_id seq, qd_id clip, qd_id effect, qd_id mask, const char* track) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    const Clip* c = clipOf(p, *s, clip);
    if (!c) return 0;
    const auto j = Json::parse(track ? track : "");
    if (!j || !j.value().at("keys").isArray()) return fail("this is not a track");
    const Json& t = j.value();
    if (timeFromJson(t.at("start")) != c->start || timeFromJson(t.at("in")) != c->sourceIn || timeFromJson(t.at("speed")) != c->speed) return fail("the clip was moved or cut while its mask was being tracked");
    std::vector<std::tuple<Time, mask::Shape, Interpolation>> keys;
    for (const auto& k : t.at("keys").asArray())
        if (auto v = mask::shapeFrom(k.at("v").asString()); !v.outlines.empty()) keys.emplace_back(timeFromJson(k.at("t")), std::move(v), k.at("hold").asBool() ? Interpolation::Hold : Interpolation::Linear);
    if (keys.empty()) return fail("nothing was followed");
    return changeMask(p, seq, clip, effect, mask, [=](mask::Mask& m) { for (const auto& [at, v, way] : keys) m.shape.setKeyframe(at, v, way); });
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_effect_box(qd_project* p, qd_id seq, qd_id clip, qd_id effect, double time, double box[4]) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !box) return 0;
    Clip* c = clipOf(p, *s, clip);
    if (!c) return 0;
    Node* fx = clipNode(*c, effect);
    if (!fx) return fail("effect not found");
    RenderContext ctx;
    ctx.time = secs(time) - c->start;
    ctx.rate = s->frameRate;
    ctx.width = s->width;
    ctx.height = s->height;
    const auto at = fx->drawnBox(c->generator && c->generator->find(effect) ? c->generator->contextOf(effect, ctx) : ctx);
    if (!at) return fail("nothing is written in it");
    for (int i = 0; i < 4; ++i) box[i] = double((*at)[std::size_t(i)]);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_media_source_effects(qd_project* p, const char* path) {
    try {
        if (!p || !path || !*path) return fail("a file is needed");
        std::unique_lock guard(p->project->lock);
        return p->project->sourceClip(path)->id;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_stabilize_analyze(qd_project* p, qd_id seq, qd_id clip, int detailed, int (*progress)(double done, void* user), void* user) {
    static thread_local std::string text;
    text.clear();
    const auto none = [](auto&& why) { return fail(why), text.c_str(); };
    try {
    auto s = seqOf(p, seq);
    if (!s) return text.c_str();
    std::string path;
    Time from, to;
    {
        std::shared_lock pl(p->project->lock);
        const ClipPtr c = s->findClip(clip).second;
        if (!c || c->kind != Clip::Kind::Media) return none("only a clip of a video file can be analysed");
        path = c->mediaPath;
        const Time a = c->sourceTime(c->start), b = c->sourceTime(c->end());
        from = std::min({a, b, c->sourceIn}), to = std::max({a, b, c->timeRemap.empty() ? c->sourceIn + c->sourceSpan() : b});
    }
    auto reader = p->project->media.openOwn(path);
    if (!reader) return none(reader);
    const MediaInfo& info = reader.value()->info();
    if (!info.hasVideo || info.isStill) return none("a still picture does not shake");
    const FrameRate rate = info.frameRate;
    stabilize::Track t;
    t.rate = rate.fps;
    t.detailed = detailed != 0;
    t.shape = float(info.height) / float(std::max(1, info.width));
    t.first = rate.frameAt(std::max(Time{}, from - Time(1)));
    const std::int64_t last = std::max(t.first + 1, rate.frameAt(std::min(info.duration, to + Time(1))) - 1);
    const int w = detailed ? 640 : 320, h = std::max(1, int(std::lround(double(w) * t.shape)));
    const auto see = [&](std::int64_t f) { return reader.value()->videoFrameAt(rate.timeOfFrame(f), w, h); };
    auto was = see(t.first);
    if (!was) return none(was);
    for (std::int64_t f = t.first; f < last; ++f) {
        if (progress && !progress(double(f - t.first) / double(last - t.first), user)) return none("stopped");
        auto now = see(f + 1);
        if (!now) break;
        t.steps.push_back(stabilize::between(*was.value(), *now.value(), t.detailed));
        was = std::move(now);
    }
    if (t.steps.empty()) return none("the file has one frame there");
    text = stabilize::text(t);
    return text.c_str();
    } catch (const std::exception& e) { return none(std::string(e.what())); } catch (...) { return none(std::string("unhandled exception")); }
}

extern "C++" {  // these give C++ things back
namespace {
// The beats of the last music that was looked at: another length of the same music is then made at once.
struct KnownBeats {
    std::mutex lock;
    std::string path;
    double from = 0, length = 0;
    std::shared_ptr<const audio::Beats> beats;
};
KnownBeats& knownBeats() {
    static KnownBeats one;
    return one;
}

// The part of a file that a clip's music is made from.
struct RemixSource {
    std::string path;
    Time in, length;
    double speed = 1;
    std::shared_ptr<const audio::Beats> beats() const {
        auto& known = knownBeats();
        std::scoped_lock l(known.lock);
        return known.path == path && known.from == in.toDouble() && known.length == length.toDouble() ? known.beats : nullptr;
    }
};
Result<RemixSource> remixOf(qd_project* p, const Sequence& s, qd_id clip) {
    std::shared_lock pl(p->project->lock);
    const auto [track, c] = s.findClip(clip);
    if (!c || c->kind != Clip::Kind::Media || track->type != TrackType::Audio) return makeError("only the sound of a file can be remixed");
    if (c->reverse || !c->timeRemap.empty()) return makeError("a clip with a reversed or changing speed cannot be remixed");
    return RemixSource{c->mediaPath, c->remix ? c->remix->in : c->sourceIn, c->remix ? c->remix->length : c->sourceSpan(), std::max(0.01, c->speed.toDouble())};
}

Json remixJson(const Clip::Remix& m) {
    Json r = Json::object(), pieces = Json::array();
    for (const auto& piece : m.pieces) {
        Json one = Json::array();
        one.push(piece.at), one.push(piece.from);
        pieces.push(std::move(one));
    }
    r["pieces"] = std::move(pieces), r["seconds"] = m.seconds, r["wanted"] = m.wanted;
    r["segments"] = double(m.segments), r["variations"] = double(m.variations);
    return r;
}

// Seconds from the start of a clip to the clip after it on its track.
double roomAfter(const Sequence& s, qd_id clip) {
    const auto [track, was] = s.findClip(clip);
    double room = 1e9;
    for (const auto& c : track->clips)
        if (c->id != clip && c->start >= was->end()) room = std::min(room, (c->start - was->start).toDouble());
    return room;
}
}  // namespace
}

int qd_remix_listen(qd_project* p, qd_id seq, qd_id clip, int only_ask, int (*progress)(double done, void* user), void* user) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto m = remixOf(p, *s, clip);
    if (!m) return fail(m);
    const RemixSource& of = m.value();
    if (of.beats()) return 1;
    if (only_ask) return fail("the music was not listened to yet");
    auto reader = p->project->media.openOwn(of.path);
    if (!reader) return fail(reader);
    if (!reader.value()->info().hasAudio) return fail("the file has no sound");
    constexpr int kRate = 22050;
    const std::int64_t first = std::llround(of.in.toDouble() * kRate), count = std::llround(of.length.toDouble() * kRate);
    if (count > std::int64_t(kRate) * 60 * 30) return fail("music longer than half an hour cannot be remixed");
    std::vector<float> mono;
    mono.reserve(std::size_t(std::max<std::int64_t>(0, count)));
    while (std::int64_t(mono.size()) < count) {
        if (progress && !progress(0.4 * double(mono.size()) / double(count), user)) return fail("stopped");
        const std::size_t n = std::size_t(std::min<std::int64_t>(kRate * 4, count - std::int64_t(mono.size())));
        auto got = reader.value()->audio(Rational(first + std::int64_t(mono.size()), kRate), n, AudioFormat{kRate, 1});
        if (!got) return fail(got);
        const std::size_t was = mono.size();
        mono.resize(was + n, 0.f);
        std::copy_n(got.value().data(), std::min(n, got.value().frames()), mono.begin() + std::ptrdiff_t(was));
    }
    auto found = audio::beatsOf(std::move(mono), [&](double v) { return !progress || progress(0.4 + 0.6 * v, user) != 0; });
    if (!found) return fail(found);
    auto& known = knownBeats();
    std::scoped_lock l(known.lock);
    known.path = of.path, known.from = of.in.toDouble(), known.length = of.length.toDouble();
    known.beats = std::make_shared<const audio::Beats>(std::move(found.value()));
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_repairs(qd_project* p, qd_id seq, qd_id clip, const char* places) {
    try {
        auto s = seqOf(p, seq);
        if (!s) return 0;
        auto read = Json::parse(places ? places : "[]");
        if (!read) return fail(read);
        auto spots = audio::readRepairs(read.value());
        if (!read.value().isArray() || spots.size() != read.value().size()) return fail("this part of the sound cannot be repaired");
        {
            std::shared_lock pl(p->project->lock);
            const auto c = s->findClip(clip).second;
            if (!c || c->kind != Clip::Kind::Media) return fail("only the sound of a file can be repaired");
        }
        auto r = p->editor->modifyClip(*s, clip, "Repair Sound", [&](Clip& c) { c.repairs = std::move(spots); });
        return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sound_spectrogram(qd_project* p, const char* path, const char* places, double from, double to, int wide, int high, unsigned char* out, int (*on)(void* user), void* user) {
    try {
        if (!p || !path || !out) return fail("nothing to show");
        auto reader = p->project->media.openOwn(path);
        if (!reader) return fail(reader);
        if (!reader.value()->info().hasAudio) return fail("the file has no sound");
        constexpr int kRate = 48000;
        const audio::SourceSamples plain = [&](std::int64_t first, std::size_t count) -> Result<AudioBuffer> {
            if (first >= 0) return reader.value()->audio(Rational(first, kRate), count, AudioFormat{kRate, 1});
            AudioBuffer whole(count, 1);
            if (const auto late = std::size_t(-first); late < count) {
                auto got = reader.value()->audio(Time{}, count - late, AudioFormat{kRate, 1});
                if (!got) return got;
                std::copy_n(got.value().data(), std::min(got.value().frames(), count - late), whole.data() + late);
            }
            return whole;
        };
        std::vector<audio::RepairPatch> patches;
        auto read = Json::parse(places ? places : "[]");
        if (!read) return fail(read);
        for (const auto& spot : audio::readRepairs(read.value())) {
            if (spot.to < from - 0.2 || spot.from > to + 0.2) continue;
            if (on && !on(user)) return fail("stopped");
            auto made = audio::repairPatch(spot, kRate, 1, plain);
            if (!made) return fail(made);
            patches.push_back(std::move(made.value()));
        }
        auto shown = audio::spectrogram(from, to, wide, high, kRate, [&](std::int64_t first, std::size_t count) {
            auto got = plain(first, count);
            if (got) for (const auto& patch : patches) audio::addPatch(got.value(), first, patch);
            return got;
        }, [&] { return on && !on(user); });
        if (!shown) return fail(shown);
        std::ranges::copy(shown.value(), out);
        return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_remix(qd_project* p, qd_id seq, qd_id clip, double seconds, double segments, double variations) {
    try {
    if (qd_remix_listen(p, seq, clip, 0, nullptr, nullptr) != 1) return 0;
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto of = remixOf(p, *s, clip);
    if (!of) return fail(of);
    const auto beats = of.value().beats();
    if (!beats || !(seconds > 0) || seconds > 24 * 3600) return fail("the music cannot have that length");
    const float cuts = float(std::clamp(segments, 0.0, 1.0)), by = float(std::clamp(variations, 0.0, 1.0));
    const double speed = of.value().speed;
    auto made = audio::remix(*beats, {seconds * speed, cuts, by});
    if (!made) return fail(made);
    for (auto& piece : made.value().pieces) piece.from += of.value().in.toDouble();
    const double room = std::min(made.value().seconds / speed, roomAfter(*s, clip));
    auto r = p->editor->modifyClip(*s, clip, "Remix", [&](Clip& c) {
        Clip::Remix m;
        m.in = of.value().in, m.length = of.value().length;
        m.inside = c.remix ? c.remix->inside : c.keepIn, m.until = c.remix ? c.remix->until : c.keepOut;
        m.pieces = made.value().pieces, m.seconds = made.value().seconds, m.wanted = seconds;
        m.segments = cuts, m.variations = by;
        c.sourceIn = c.keepIn = Time{};
        c.keepOut = secs(m.seconds);
        c.duration = secs(room);
        c.linkGroup = 0;  // the picture it came with keeps its own length
        c.remix = std::move(m);
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_remix_revert(qd_project* p, qd_id seq, qd_id clip) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    const auto [track, was] = s->findClip(clip);
    if (!was || !was->remix) return fail("the clip was not remixed");
    const double room = std::min(was->remix->length.toDouble() / std::max(0.01, was->speed.toDouble()), roomAfter(*s, clip));
    auto r = p->editor->modifyClip(*s, clip, "Revert Remix", [&](Clip& c) {
        const Clip::Remix m = *c.remix;
        c.remix.reset();
        c.sourceIn = m.in, c.keepIn = m.inside, c.keepOut = m.until;
        c.duration = secs(room);
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_effect_letters(qd_project* p, qd_id seq, qd_id clip, qd_id effect, double time, double* out, int room) {
    try {
    auto s = seqOf(p, seq);
    if (!s || (!out && room > 0)) return 0;
    Clip* c = clipOf(p, *s, clip);
    if (!c) return 0;
    Node* fx = clipNode(*c, effect);
    if (!fx) return fail("effect not found");
    RenderContext ctx;
    ctx.time = secs(time) - c->start;
    ctx.rate = s->frameRate;
    ctx.width = s->width;
    ctx.height = s->height;
    const auto spots = fx->letterSpots(c->generator && c->generator->find(effect) ? c->generator->contextOf(effect, ctx) : ctx);
    if (spots.empty()) return fail("nothing is written in it");
    for (std::size_t i = 0; i < spots.size() && int(i) < room; ++i) std::copy(spots[i].begin(), spots[i].end(), out + i * 8);
    return int(spots.size());
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_effect_set_string(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* param, const char* value) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    const std::string key = param ? param : "", val = value ? value : "";
    Clip* c = clipOf(p, *s, clip);
    if (!c) return 0;
    const Node* fx = clipNode(*c, effect);
    if (!fx) return fail("effect not found");
    const Param* prm = fx->findParam(key);
    if (!prm || prm->type != Param::Type::String) return fail("effect has no text parameter '" + key + "'");
    auto r = p->editor->modifyClip(*s, clip, "Effect: " + key, [=](Clip& cl) {
        Node* e = clipNode(cl, effect);
        if (!e) return;
        if (key == "text" && e->findParam("kerning")) {
            if (const std::string was = e->getString("kerning"); !was.empty()) e->setString("kerning", text::kernMoved(was, e->getString("text"), val));
            if (const std::string was = e->getString("looks"); !was.empty()) e->setString("looks", text::looksMoved(was, e->getString("text"), val));
        }
        e->setString(key, val);
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

struct qd_playback {
    std::unique_ptr<PlaybackEngine> engine;
    std::array<ConstImagePtr, 3> onScreen;  // the card may still be drawing the last ones handed out
    std::string scratch;
};

qd_playback* qd_playback_create(qd_project* p, qd_id seq, float quality) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return nullptr;
    PlaybackEngine::Options o;
    o.quality = quality <= 0 ? 0.5f : std::min(quality, 1.0f);
    o.backend = p->backend;
    auto pb = new qd_playback;
    pb->engine = std::make_unique<PlaybackEngine>(p->project, s, o);
    return pb;
    } catch (const std::exception& e) { g_error = e.what(); return nullptr; } catch (...) { g_error = "unhandled exception"; return nullptr; }
}
void qd_playback_free(qd_playback* pb) { delete pb; }
void qd_playback_play(qd_playback* pb, double rate) { if (pb) pb->engine->play(rate); }
void qd_playback_pause(qd_playback* pb) { if (pb) pb->engine->pause(); }
void qd_playback_seek(qd_playback* pb, double t) { if (pb) pb->engine->seek(secs(t)); }
void qd_playback_refresh(qd_playback* pb) {
    try {
        if (pb) pb->engine->refresh();
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}
void qd_playback_scrub(qd_playback* pb, double t) {
    try {
    if (pb) pb->engine->scrub(secs(t));
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}
void qd_playback_step(qd_playback* pb, int n) { if (pb) pb->engine->step(n); }
void qd_playback_set_range(qd_playback* pb, double in, double out) {
    try {
    if (pb) pb->engine->setRange(in < 0 ? std::nullopt : std::optional<Time>(secs(in)), out < 0 ? std::nullopt : std::optional<Time>(secs(out)));
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}
void qd_playback_set_loop(qd_playback* pb, int loop) { if (pb) pb->engine->setLoop(loop != 0); }
void qd_playback_set_shown_size(qd_playback* pb, int width, int height) { if (pb) pb->engine->setShownSize(width, height); }
void qd_playback_set_quality(qd_playback* pb, float q) { if (pb) pb->engine->setQuality(q); }
void qd_playback_set_paused_quality(qd_playback* pb, float q) { if (pb) pb->engine->setPausedQuality(q); }
void qd_playback_transparency_grid(qd_playback* pb, int on) { if (pb) pb->engine->setAlphaKept(on == 2), pb->engine->setTransparencyGrid(on == 1); }
void qd_playback_hear(qd_playback* pb, int what) {
    if (pb && what >= 0 && what <= 3) pb->engine->setHeard(static_cast<PlaybackEngine::Heard>(what));
}
void qd_playback_mute_effects(qd_playback* pb, int on) { if (pb) pb->engine->setMuteEffects(on != 0); }
void qd_playback_set_latency(qd_playback* pb, double s) { if (pb) pb->engine->setOutputLatency(s); }
void qd_playback_set_audio_offset_ms(qd_playback* pb, double ms) { if (pb) pb->engine->setUserAudioOffset(ms / 1000.0); }
double qd_playback_audio_offset_ms(qd_playback* pb) { return pb ? pb->engine->userAudioOffset() * 1000.0 : 0.0; }
int qd_playback_is_playing(qd_playback* pb) { return pb && pb->engine->state() == PlayState::Playing; }
double qd_playback_position(qd_playback* pb) { return pb ? pb->engine->position().toDouble() : 0; }
long long qd_playback_frame(qd_playback* pb, uint8_t* rgba, int stride, int* w, int* h) {
    try {
    if (!pb) return -1;
    int64_t idx = -1;
    ConstImagePtr img = pb->engine->frame(&idx);
    if (!img) return -1;
    if (w) *w = img->width();
    if (h) *h = img->height();
    if (rgba) copyImage(*img, rgba, stride);
    return idx;
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}
unsigned long long qd_playback_picture(qd_playback* pb) {
    try {
        return pb ? pb->engine->picture() : 0;
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}
void qd_playback_keep_on_card(qd_playback* pb, int keep) { if (pb) pb->engine->setPicturesOnCard(keep != 0); }
int qd_playback_card_picture(qd_playback* pb, void** handle, unsigned long long* serial, int* w, int* h) {
    try {
        if (!pb) return 0;
        const ConstImagePtr img = pb->engine->frame(nullptr);
        const auto card = img ? img->onCard() : nullptr;
        if (!card) return 0;
        if (pb->onScreen[0] != img) {
            pb->onScreen[2] = std::move(pb->onScreen[1]);
            pb->onScreen[1] = std::move(pb->onScreen[0]);
            pb->onScreen[0] = img;
        }
        if (handle) *handle = card->handle();
        if (serial) *serial = card->serial();
        if (w) *w = img->width();
        if (h) *h = img->height();
        return 1;
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}
size_t qd_playback_pull_audio(qd_playback* pb, float* out, size_t frames) { return pb && out ? pb->engine->pullAudio(out, frames) : 0; }
struct qd_audio_output {
    std::unique_ptr<AudioOutput> output;
    std::string scratch;
};

const char* qd_audio_devices_json(void) {
    try {
    Json arr = Json::array();
    for (const auto& d : listAudioDevices()) {
        Json j = Json::object();
        j["id"] = d.id;
        j["name"] = d.name;
        j["default"] = d.isDefault;
        arr.push(std::move(j));
    }
    g_scratch = arr.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

qd_audio_output* qd_audio_output_open(qd_playback* pb, const char* deviceId) {
    try {
    if (!pb || !pb->engine) return nullptr;
    auto* out = new qd_audio_output;
    out->output = AudioOutput::forPlayback(*pb->engine, deviceId ? deviceId : "");
    return out;
    } catch (const std::exception& e) { g_error = e.what(); return nullptr; } catch (...) { g_error = "unhandled exception"; return nullptr; }
}

void qd_audio_output_close(qd_audio_output* out) { delete out; }

const char* qd_audio_output_stats_json(qd_audio_output* out) {
    try {
    if (!out || !out->output) return "{}";
    const AudioOutputStats st = out->output->stats();
    Json j = Json::object();
    j["null_device"] = st.nullDevice;
    j["device"] = st.device;
    j["rate"] = st.format.sampleRate;
    j["channels"] = st.format.channels;
    j["latency_sec"] = st.latencySec;
    j["callbacks"] = double(st.callbacks);
    j["frames_written"] = double(st.framesWritten);
    j["reopenings"] = double(st.reopenings);
    j["last_error"] = st.lastError;
    Json peak = Json::array();
    for (float v : st.peak) peak.push(double(v));
    j["peak"] = std::move(peak);
    out->scratch = j.dump(0);
    return out->scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_audio_sync_measure_json(double seconds, int microphone) {
    try {
    static thread_local std::string out;
    auto r = measureOutputSync(seconds > 0 ? seconds : 3.0, microphone ? SyncListen::Microphone : SyncListen::Loopback);
    if (!r) { fail(r.error().message); return nullptr; }
    const OutputSyncReport& rep = r.value();
    Json j = Json::object();
    j["device"] = rep.device;
    j["listener"] = rep.listener;
    j["reported_latency_ms"] = rep.reportedLatencyMs;
    j["clicks"] = rep.clicks;
    j["mean_error_ms"] = rep.meanErrorMs;
    j["max_abs_error_ms"] = rep.maxAbsErrorMs;
    j["median_error_ms"] = rep.medianErrorMs;
    j["outliers"] = rep.outliers;
    Json each = Json::array();
    for (const double e : rep.errorsMs) each.push(Json(std::round(e * 10) / 10));
    j["each_ms"] = std::move(each);
    j["period_ms"] = rep.periodMs;
    j["mix_rate"] = rep.output.mixRate;
    j["buffer_ms"] = rep.output.bufferMs;
    j["stream_latency_ms"] = rep.output.streamLatencyMs;
    j["device_period_ms"] = rep.output.devicePeriodMs;
    j["stream_queued_ms"] = rep.output.streamQueuedMs;
    if (rep.output.hardwareQueuedMs) j["hardware_queued_ms"] = *rep.output.hardwareQueuedMs;
    out = j.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_playback_strips_json(qd_playback* pb) {
    try {
    thread_local std::string text;
    Json out = Json::object();
    if (pb)
        for (const auto& [id, peak] : pb->engine->stripLevels()) out[std::to_string(id)] = Json(Json::Array{double(peak[0]), double(peak[1])});
    text = out.dump(0);
    return text.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return "{}"; } catch (...) { g_error = "unhandled exception"; return "{}"; }
}

const char* qd_playback_stats_json(qd_playback* pb) {
    try {
    if (!pb) return "{}";
    const PlaybackStats st = pb->engine->stats();
    Json j = Json::object();
    j["frames_rendered"] = double(st.framesRendered);
    j["frames_shown"] = double(st.framesShown);
    j["frames_dropped"] = double(st.framesDropped);
    j["audio_underruns"] = double(st.audioUnderruns);
    j["avg_render_ms"] = st.avgRenderMs;
    j["buffered_frames"] = double(st.bufferedFrames);
    j["buffered_audio_sec"] = st.bufferedAudioSec;
    j["audio_clock"] = st.audioClock;
    j["backend"] = st.backend;
    j["position"] = pb->engine->position().toDouble();
    // Where the time goes, in milliseconds of all threads together since the first call, which starts the count.
    perf::enableStageTiming(true);
    Json stages = Json::object();
    const auto spent = perf::stageMillis();
    for (int i = 0; i < int(perf::Stage::Count); ++i) stages[perf::stageName(perf::Stage(i))] = spent[std::size_t(i)];
    j["stage_ms"] = stages;
    pb->scratch = j.dump(0);
    return pb->scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_proxy_create(qd_project* p, const char* media, const char* outDir, int height, qd_progress_fn progress, void* user) {
    try {
    if (!p || !media || !outDir) return fail("invalid arguments");
    auto r = createProxy(media, outDir, height > 0 ? height : 540, [&](double v) { if (progress) progress(v, user); });
    if (!r) return fail(r);
    p->project->media.setProxy(media, r.value());
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}
void qd_proxy_enable(qd_project* p, int on) {
    try {
    if (!p) return;
    std::unique_lock guard(p->project->lock);
    p->project->media.setUseProxies(on != 0);
    p->renderer->cache().clear();
    for (auto& s : p->project->sequences) s->touch();  // re-render everything with the new media
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

namespace { thread_local std::string g_report; }

qd_project* qd_project_import(const char* path) {
    try {
    interchange::ImportReport rep;
    auto r = interchange::importFile(path ? path : "", &rep);
    Json j = Json::object();
    j["sequences"] = rep.sequences;
    j["clips"] = rep.clips;
    j["transitions"] = rep.transitions;
    j["effects_mapped"] = rep.effectsMapped;
    j["effects_unmapped"] = rep.effectsUnmapped;
    Json w = Json::array();
    for (auto& s : rep.warnings) w.push(s);
    j["warnings"] = w;
    Json m = Json::array();
    for (auto& s : rep.missingMedia) m.push(s);
    j["missing_media"] = m;
    g_report = j.dump(2);
    if (!r) { g_error = r.error().message; return nullptr; }
    return new qd_project(r.value());
    } catch (const std::exception& e) { g_error = e.what(); return nullptr; } catch (...) { g_error = "unhandled exception"; return nullptr; }
}

const char* qd_import_report_json(void) { return g_report.c_str(); }

int qd_sequence_export_interchange(qd_project* p, qd_id seq, const char* path) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = interchange::exportSequence(*p->project, *s, path ? path : "");
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_frame_export_image(qd_project* p, qd_id seq, double time, const char* path, int bitDepth) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    RenderSettings rs;
    rs.backend = p->backend;
    auto f = p->renderer->renderFrame(*s, secs(time), rs);
    if (!f) return fail(f);
    ImageWriteOptions o;
    o.bitDepth = bitDepth > 8 ? 16 : 8;
    auto r = writeImage(*f.value(), path ? path : "", o);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_fonts_json(void) {
    try {
    Json a = Json::array();
    for (auto& f : text::fontFamilies()) {
        loading(f);
        a.push(f);
    }
    g_scratch = a.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_color_spaces_json(void) {
    try {
    Json a = Json::array();
    for (auto& c : color::colorSpaces()) {
        Json o = Json::object();
        o["id"] = c.id;
        o["name"] = c.name;
        a.push(std::move(o));
    }
    g_scratch = a.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_clip_clear_keyframes(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clipOf(p, *s, clip)) return 0;
    const std::string key = prop ? prop : "";
    if (effect == 0 && key != "position" && key != "scale" && key != "rotation" && key != "anchor" && key != "opacity" &&
        key != "volume" && !qd::ClipMotion{}.cropSide(key))
        return fail("unknown property '" + key + "'");
    bool found = effect == 0;
    if (effect != 0) {
        const Clip& c = *clipOf(p, *s, clip);
        found = std::ranges::any_of(c.effects, [&](const auto& e) { return e->id() == effect && e->findParam(key); }) ||
                std::ranges::any_of(c.audioEffects, [&](const auto& e) { return e->id() == effect && e->params().count(key); });
    }
    if (!found) return fail("effect parameter not found: " + key);
    // The stopwatch off: the value at the playhead's keyframes is dropped and the property holds its current value.
    auto r = p->editor->modifyClip(*s, clip, "Animation off: " + key, [=](Clip& c) {
        if (effect == 0) {
            auto keepV = [](AnimatedProperty<Vec2>& a) { if (!a.keyframes().empty()) a.set(a.keyframes().front().value); a.clearKeyframes(); };
            auto keepF = [](AnimatedProperty<float>& a) { if (!a.keyframes().empty()) a.set(a.keyframes().front().value); a.clearKeyframes(); };
            if (key == "position") keepV(c.motion.position);
            else if (key == "scale") keepV(c.motion.scale);
            else if (key == "anchor") keepV(c.motion.anchor);
            else if (key == "rotation") keepF(c.motion.rotation);
            else if (key == "opacity") keepF(c.motion.opacity);
            else if (auto* side = c.motion.cropSide(key)) keepF(*side);
            else keepF(c.volumeDb);
            return;
        }
        for (auto& e : c.audioEffects)
            if (e->id() == effect) {
                AnimatedProperty<float>& a = e->param(key).value;
                if (!a.keyframes().empty()) a.set(a.keyframes().front().value);
                a.clearKeyframes();
            }
        for (auto& e : c.effects) {
            if (e->id() != effect) continue;
            Param& pr = e->param(key);
            if (!pr.f.keyframes().empty()) pr.f.set(pr.f.keyframes().front().value);
            if (!pr.v2.keyframes().empty()) pr.v2.set(pr.v2.keyframes().front().value);
            if (!pr.c.keyframes().empty()) pr.c.set(pr.c.keyframes().front().value);
            pr.f.clearKeyframes();
            pr.v2.clearKeyframes();
            pr.c.clearKeyframes();
        }
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

// One keyframe (within half a frame of `time`, clip time): its interpolation (Effect Controls' right-click,
// board Keyframes) or removed. kind: 0 linear, 1 bezier (ease in and out), 4 hold, 5 ease in, 6 ease out.
static int keyframeEdit(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time, int kind, bool remove) {
    auto s = seqOf(p, seq);
    if (!s || !clipOf(p, *s, clip)) return 0;
    const std::string key = prop ? prop : "";
    if (!remove && (kind < 0 || kind > 6 || kind == 3)) return fail("keyframe kind: 0, 1, 2, 4, 5 or 6");
    const Interpolation interp = kind == 4 ? Interpolation::Hold : kind == 0 ? Interpolation::Linear : Interpolation::Bezier;
    const Easing ease = kind == 5 ? Easing::easeIn() : kind == 6 ? Easing::easeOut() : kind == 1 ? Easing::easeInOut() : Easing::linear();
    const Time t = secs(time);
    const Time tol = Rational(1, 2 * std::max(1, int(std::lround(s->frameRate.fps.toDouble()))));
    bool found = false;
    auto r = p->editor->modifyClip(*s, clip, remove ? "Clear Keyframe" : "Keyframe Interpolation", [&](Clip& c) {
        auto edit = [&](auto& a) {
            if (found) return;
            found = remove ? a.removeKeyframeNear(t, tol) : kind == 2 ? smoothAt(a, t, tol) : a.setInterpolationNear(t, tol, interp, ease);
        };
        eachValue(c, effect, key, edit);
    });
    if (!r) return fail(r);
    return found ? 1 : fail("no keyframe there");
}

int qd_keyframe_set_kind(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time, int kind) {
    try {
    return keyframeEdit(p, seq, clip, effect, prop, time, kind, false);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_keyframe_remove(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time) {
    try {
    return keyframeEdit(p, seq, clip, effect, prop, time, 0, true);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_keyframe_move(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time, double to) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !clipOf(p, *s, clip)) return 0;
    const Time t = secs(time), goal = std::max(Time{}, secs(to)), tol = Rational(1, 2 * std::max(1, int(std::lround(s->frameRate.fps.toDouble()))));
    bool found = false;
    auto r = p->editor->modifyClip(*s, clip, "Move Keyframe", [&](Clip& c) {
        eachValue(c, effect, prop ? prop : "", [&](auto& a) {
            if (found) return;
            for (const auto k : a.keyframes())  // a copy: the list changes
                if (k.time - t <= tol && t - k.time <= tol) {
                    a.removeKeyframe(k.time);
                    a.setKeyframe(goal, k.value, k.interp, k.easing);
                    (void)a.setPathNear(goal, Time{}, k.pathIn, k.pathOut);
                    found = true;
                    return;
                }
        });
    });
    if (!r) return fail(r);
    return found ? 1 : fail("no keyframe there");
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_keyframe_path(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time, const double in[2], const double out[2]) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !in || !out || !clipOf(p, *s, clip)) return 0;
    for (int i = 0; i < 2; ++i)
        if (!std::isfinite(in[i]) || !std::isfinite(out[i])) return fail("the path has a handle that is no number");
    const Vec2 a{float(in[0]), float(in[1])}, b{float(out[0]), float(out[1])};
    const Time t = secs(time), tol = Rational(1, 2 * std::max(1, int(std::lround(s->frameRate.fps.toDouble()))));
    bool found = false;
    auto r = p->editor->modifyClip(*s, clip, "Spatial Interpolation", [&](Clip& c) {
        eachValue(c, effect, prop ? prop : "", [&](auto& v) {
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(v)>, AnimatedProperty<Vec2>>) found = found || v.setPathNear(t, tol, a, b);
        });
    });
    if (!r) return fail(r);
    return found ? 1 : fail("no keyframe of a place there");
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_way(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double step, double* xy, int room) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !(step > 0)) return 0;
    int n = 0;
    std::shared_lock pl(p->project->lock);
    if (Clip* c = s->findClip(clip).second.get())
        eachValue(*c, effect, prop ? prop : "", [&](auto& v) {
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(v)>, AnimatedProperty<Vec2>>) {
                if (n || v.keyframes().size() < 2) return;
                const double from = v.keyframes().front().time.toDouble(), to = v.keyframes().back().time.toDouble();
                n = int(std::min(100000.0, std::floor((to - from) / step + 1e-6))) + 1;
                for (int i = 0; i < n && i < room && xy; ++i) {
                    const Vec2 at = v.valueAt(secs(from + i * step));
                    xy[i * 2] = at.x, xy[i * 2 + 1] = at.y;
                }
            }
        });
    return n;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_keyframe_ease(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop, double time, const double ease[4]) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !ease || !clipOf(p, *s, clip)) return 0;
    for (int i = 0; i < 4; ++i)
        if (!std::isfinite(ease[i])) return fail("the curve has a handle that is no number");
    const Easing e{float(std::clamp(ease[0], 0.0, 1.0)), float(std::clamp(ease[1], -20.0, 20.0)), float(std::clamp(ease[2], 0.0, 1.0)), float(std::clamp(ease[3], -20.0, 20.0))};
    const Time t = secs(time), tol = Rational(1, 2 * std::max(1, int(std::lround(s->frameRate.fps.toDouble()))));
    bool found = false;
    auto r = p->editor->modifyClip(*s, clip, "Keyframe Velocity", [&](Clip& c) {
        eachValue(c, effect, prop ? prop : "", [&](auto& a) { found = found || a.setInterpolationNear(t, tol, Interpolation::Bezier, e); });
    });
    if (!r) return fail(r);
    return found ? 1 : fail("no keyframe there");
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_clip_curve_json(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* prop) {
    try {
    static thread_local std::string out;
    Json arr = Json::array();
    if (auto s = seqOf(p, seq)) {
        std::shared_lock pl(p->project->lock);
        if (Clip* c = s->findClip(clip).second.get())
            eachValue(*c, effect, prop ? prop : "", [&](auto& a) {
                if (arr.size() || !a.isAnimated()) return;
                const Json kinds = keyframeKinds(a);
                std::size_t i = 0;
                for (const auto& k : a.keyframes()) {
                    Json one = Json::object(), values = Json::array(), ease = Json::array();
                    for (const double v : numbersOf(k.value)) values.push(v);
                    for (const float v : {k.easing.x1, k.easing.y1, k.easing.x2, k.easing.y2}) ease.push(double(v));
                    one["time"] = k.time.toDouble(), one["values"] = std::move(values), one["kind"] = kinds.asArray()[i++], one["ease"] = std::move(ease);
                    if (!(k.pathIn == Vec2{}) || !(k.pathOut == Vec2{})) {
                        Json in = Json::array(), out2 = Json::array();
                        in.push(double(k.pathIn.x)), in.push(double(k.pathIn.y)), out2.push(double(k.pathOut.x)), out2.push(double(k.pathOut.y));
                        one["pathIn"] = std::move(in), one["pathOut"] = std::move(out2);
                    }
                    arr.push(std::move(one));
                }
            });
    }
    out = arr.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { fail(e.what()); return "[]"; } catch (...) { fail("unhandled exception"); return "[]"; }
}

int qd_effect_set(qd_project* p, qd_id seq, qd_id clip, qd_id effect, const char* param, const double* v, int count,
                  double time) {
    auto s = seqOf(p, seq);
    if (!s || !v || count <= 0) return s ? fail("no values") : 0;
    std::string key = param ? param : "";
    Clip* c = clipOf(p, *s, clip);
    if (!c) return 0;
    Node* fx = clipNode(*c, effect);
    if (!fx) return fail("effect not found");
    const Param* prm = fx->findParam(key);
    if (!prm) return fail("effect has no parameter '" + key + "'");
    const int need = prm->type == Param::Type::Vec2 ? 2 : prm->type == Param::Type::Color ? 4 : 1;
    if (count < need) return fail("parameter '" + key + "' needs " + std::to_string(need) + " values");
    std::vector<double> vals(v, v + count);
    auto r = p->editor->modifyClip(*s, clip, "Effect: " + key, [=](Clip& cl) {
        if (Node* e = clipNode(cl, effect)) {
            Param& pr = e->param(key);
            bool kf = time >= 0;
            switch (pr.type) {
                case Param::Type::Vec2: {
                    Vec2 val{float(vals[0]), float(vals[1])};
                    if (kf) pr.v2.setKeyframe(secs(time), val); else pr.v2.set(val);
                    break;
                }
                case Param::Type::Color: {
                    Color val{float(vals[0]), float(vals[1]), float(vals[2]), float(vals[3])};
                    if (kf) pr.c.setKeyframe(secs(time), val); else pr.c.set(val);
                    break;
                }
                default:
                    if (kf) pr.f.setKeyframe(secs(time), float(vals[0])); else pr.f.set(float(vals[0]));
            }
        }
    });
    return r ? 1 : fail(r);
}

int qd_media_waveform(const char* path, int points_per_second, float* peaks, int max_points) {
    try {
    if (!path || points_per_second <= 0 || max_points < 0) return fail("invalid waveform request");
    auto reader = openMediaReader(path);
    if (!reader) return fail(reader);
    const MediaInfo& info = reader.value()->info();
    if (!info.hasAudio) return fail("no sound in this file");
    const double dur = info.duration.toDouble();
    const int count = std::max(1, int(std::ceil(dur * points_per_second)));
    if (!peaks) return count;
    // Mono at 8 kHz, read in one-second blocks: each point is the largest |sample| of its slice.
    const int rate = 8000;
    const AudioFormat fmt{rate, 1};
    const int n = std::min(count, max_points);
    const double perPoint = double(rate) / points_per_second;
    int point = 0;
    for (double t = 0; t < dur && point < n; t += 1.0) {
        auto block = reader.value()->audio(secs(t), size_t(rate), fmt);
        if (!block) return fail(block);
        const float* d = block.value().data();
        const size_t frames = block.value().frames();
        const int first = int(std::lround(t * points_per_second));
        for (int k = 0; k < points_per_second && first + k < n; ++k) {
            const size_t a = size_t(k * perPoint), b = std::min(frames, size_t((k + 1) * perPoint));
            float peak = 0;
            for (size_t i = a; i < b; ++i) peak = std::max(peak, std::fabs(d[i]));
            peaks[first + k] = std::min(1.0f, peak);
            point = first + k + 1;
        }
    }
    for (int i = point; i < n; ++i) peaks[i] = 0;
    return n;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_media_thumbnail(const char* path, double time, int maxW, int maxH, uint8_t* rgba, int stride, int* outW,
                       int* outH) {
    if (!path || maxW <= 0 || maxH <= 0) return fail("invalid thumbnail request");
    auto reader = openMediaReader(path);
    if (!reader) return fail(reader);
    const MediaInfo& info = reader.value()->info();
    if (!info.hasVideo || info.width <= 0 || info.height <= 0) return fail("no picture in this file");
    const double k = std::min({1.0, double(maxW) / info.width, double(maxH) / info.height});
    const int w = std::max(1, int(std::lround(info.width * k))), h = std::max(1, int(std::lround(info.height * k)));
    if (outW) *outW = w;
    if (outH) *outH = h;
    if (!rgba) return 1;
    const double dur = info.duration.toDouble();
    const double t = info.isStill ? 0.0 : std::clamp(time, 0.0, std::max(0.0, dur - 0.05));
    auto frame = reader.value()->videoFrame(secs(t));
    if (!frame || !frame.value()) return frame ? fail("no frame at that time") : fail(frame);
    const Image& src = *frame.value();
    if (src.width() == w && src.height() == h) src.toRGBA8(rgba, stride);
    else ops::thumbnail(src, w, h).toRGBA8(rgba, stride);
    return 1;
}

// ---- project and Project panel
} // extern "C": C++ helpers below
namespace {
std::vector<ObjectId> idList(const qd_id* ids, int count) {
    std::vector<ObjectId> v;
    for (int i = 0; ids && i < count; ++i) v.push_back(ids[i]);
    return v;
}
Json idArray(const std::vector<ObjectId>& ids) {
    Json a = Json::array();
    for (ObjectId id : ids) a.push(Json(id));
    return a;
}
} // namespace
extern "C" {

const char* qd_project_name(qd_project* p) {
    try {
    static thread_local std::string out;
    if (!p) { fail("null project"); return nullptr; }
    std::shared_lock pl(p->project->lock);
    out = p->project->name;
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_project_set_name(qd_project* p, const char* name) {
    try {
    if (!p) return fail("null project");
    if (!name || !*name) return fail("a project name cannot be empty");
    std::unique_lock pl(p->project->lock);
    p->project->name = name;
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_project_info_json(qd_project* p) {
    try {
    static thread_local std::string out;
    if (!p) { fail("null project"); return nullptr; }
    Json j = Json::object();
    {
        std::shared_lock pl(p->project->lock);
        j["name"] = p->project->name;
        Json seqs = Json::array();
        for (const auto& sp : p->project->sequences) {
            Json o = Json::object();
            o["id"] = Json(sp->id);
            o["name"] = sp->name;
            o["width"] = static_cast<int64_t>(sp->width);
            o["height"] = static_cast<int64_t>(sp->height);
            o["fps"] = sp->frameRate.fps.toDouble();
            o["duration"] = sp->duration().toDouble();
            const auto any = [](const auto& tracks) { return std::ranges::any_of(tracks, [](const auto& t) { return !t->clips.empty(); }); };
            o["hasVideo"] = any(sp->videoTracks);
            o["hasAudio"] = any(sp->audioTracks);
            seqs.push(std::move(o));
        }
        j["sequences"] = std::move(seqs);
    }
    j["undo"] = p->editor->history().undoName();
    j["redo"] = p->editor->history().redoName();
    out = j.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_media_import(qd_project* p, const char* const* paths, int count, qd_id bin) {
    try {
    static thread_local std::string out;
    if (!p) { fail("null project"); return nullptr; }
    std::vector<std::string> v;
    for (int i = 0; paths && i < count; ++i)
        if (paths[i] && *paths[i]) v.emplace_back(paths[i]);
    auto r = p->editor->importMedia(v, bin);
    if (!r) { fail(r); return nullptr; }
    Json j = Json::object();
    j["imported"] = idArray(r.value().imported);
    j["existing"] = idArray(r.value().existing);
    Json f = Json::array();
    for (const auto& e : r.value().failed) {
        Json o = Json::object();
        o["path"] = e.path;
        o["reason"] = e.reason;
        f.push(std::move(o));
    }
    j["failed"] = std::move(f);
    out = j.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

qd_id qd_media_make(qd_project* p, const char* kind, int width, int height, int fps_num, int fps_den, unsigned colour, qd_id bin) {
    try {
        if (!p || !kind) return fail("nothing to make");
        if (fps_num <= 0 || fps_den <= 0) return fail("the frame rate is not one");
        MadeItem item;
        item.width = width, item.height = height, item.rate.fps = Rational(fps_num, fps_den), item.colour = colour;
        const auto known = readMade("made:" + std::string(kind) + " 16x16 25-1 0 1");
        if (!known) return fail(known);
        item.kind = known.value().kind;
        if (auto fits = readMade(madePath(item)); !fits) return fail(fits);
        auto r = p->editor->addMade(item, bin);
        return r ? r.value() : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_media_colour_matte(qd_project* p, const char* path, unsigned colour) {
    try {
        if (!p || !path) return fail("nothing to colour");
        auto item = readMade(path);
        if (!item || item.value().kind != Made::Matte) return fail("only a colour matte has a colour");
        MadeItem now = item.value();
        now.colour = colour & 0xFFFFFF;
        if (now.colour == item.value().colour) return 1;
        while (p->project->panel.findPath(madePath(now))) ++now.number;
        auto r = p->editor->relinkMedia(path, madePath(now));
        return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_bin_add(qd_project* p, const char* name, qd_id parent) {
    try {
    if (!p) return fail("null project");
    auto r = p->editor->addBin(name ? name : "", parent);
    return r ? r.value() : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

qd_id qd_search_bin_add(qd_project* p, const char* words, qd_id parent) {
    try {
    if (!p) return fail("null project");
    auto r = p->editor->addSearchBin(words ? words : "", parent);
    return r ? r.value() : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_panel_place(qd_project* p, const qd_id* items, const float* xs, const float* ys, int count) {
    try {
    if (!p || !items || !xs || !ys || count <= 0) return fail("nothing to place");
    std::vector<std::pair<ObjectId, std::pair<float, float>>> places;
    for (int i = 0; i < count; ++i) places.push_back({items[i], {xs[i], ys[i]}});
    auto r = p->editor->placePanelItems(places);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_panel_json(qd_project* p) {
    try {
    static thread_local std::string out;
    if (!p) { fail("null project"); return nullptr; }
    ProjectPanel panel;
    {
        std::shared_lock pl(p->project->lock);
        panel = p->project->panel;
    }
    Json j = Json::object();
    Json bins = Json::array();
    for (const auto& b : panel.bins) {
        Json o = Json::object();
        o["id"] = Json(b.id);
        o["name"] = b.name;
        o["parent"] = Json(b.parent);
        if (!b.search.empty()) o["search"] = b.search;
        bins.push(std::move(o));
    }
    Json items = Json::array();
    for (const auto& m : panel.items) {
        Json o = Json::object();
        o["id"] = Json(m.id);
        o["name"] = m.name;
        o["path"] = m.path;
        o["bin"] = Json(m.bin);
        o["label"] = static_cast<int64_t>(m.label);
        if (m.x >= 0 && m.y >= 0) {
            o["x"] = double(m.x);
            o["y"] = double(m.y);
        }
        if (m.isSubclip()) {
            o["subclip"] = true;
            o["in"] = m.in.toDouble();
            o["out"] = m.out.toDouble();
            o["held"] = m.held;
        }
        if (panel.offline.contains(m.path)) o["madeOffline"] = true;
        if (const auto how = panel.interpret.find(m.path); how != panel.interpret.end()) {
            Json h = Json::object();
            h["fps"] = how->second.fps.toDouble();
            h["ignoreAlpha"] = how->second.ignoreAlpha;
            h["invertAlpha"] = how->second.invertAlpha;
            if (const auto info = p->project->media.probe(m.path); info && info.value().fileRate > Rational(0)) h["fileFps"] = info.value().fileRate.toDouble();
            o["interpret"] = std::move(h);
        }
        auto info = p->project->media.probe(m.path);  // readers are cached by the media pool
        o["online"] = static_cast<bool>(info);
        if (info) {
            const MediaInfo& i = info.value();
            o["duration"] = m.isSubclip() ? (m.out - m.in).toDouble() : i.duration.toDouble();
            o["mediaDuration"] = i.duration.toDouble();
            o["width"] = static_cast<int64_t>(i.width);
            o["height"] = static_cast<int64_t>(i.height);
            o["fps"] = i.hasVideo && !i.isStill ? i.frameRate.fps.toDouble() : 0.0;
            o["hasVideo"] = i.hasVideo;
            o["hasAudio"] = i.hasAudio;
            o["still"] = i.isStill;
            o["videoCodec"] = i.videoCodec;
            o["audioCodec"] = i.audioCodec;
            o["sampleRate"] = static_cast<int64_t>(i.sampleRate);
            o["channels"] = static_cast<int64_t>(i.channels);
            if (!i.imageFormat.empty()) {
                o["imageFormat"] = i.imageFormat;
                o["orientation"] = static_cast<int64_t>(i.orientation);
                o["colorProfile"] = !i.iccProfile.empty();
                if (auto meta = Json::parse(i.metadataJson); !i.metadataJson.empty() && meta) o["metadata"] = meta.value();
            }
        }
        items.push(std::move(o));
    }
    j["bins"] = std::move(bins);
    j["items"] = std::move(items);
    out = j.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

qd_id qd_subclip_add(qd_project* p, const char* path, const char* name, double in, double out) {
    try {
    if (!p || !path) return fail("null project or path");
    auto r = p->editor->addSubclip(path, name ? name : "", secs(in), secs(out));
    return r ? r.value() : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_subclip_edit(qd_project* p, qd_id item, const char* name, double in, double out, int whole) {
    try {
    if (!p) return fail("null project");
    auto r = p->editor->editSubclip(item, name ? name : "", secs(in), secs(out), whole != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_subclip_hold(qd_project* p, qd_id item, int on) {
    try {
    if (!p) return fail("null project");
    auto r = p->editor->holdSubclip(item, on != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_keep_within(qd_project* p, qd_id seq, const qd_id* clips, int count, double in, double out) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    for (const qd_id id : idList(clips, count)) {
        auto r = p->editor->modifyClip(*s, id, "Restrict Trims to Subclip", [&](Clip& c) { c.keepIn = secs(std::max(0.0, in)), c.keepOut = secs(std::max(0.0, out)); });
        if (!r) return fail(r);
    }
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_media_set_offline(qd_project* p, const char* const* paths, int count, int offline) {
    try {
    if (!p) return fail("null project");
    std::vector<std::string> all;
    for (int i = 0; paths && i < count; ++i)
        if (paths[i]) all.emplace_back(paths[i]);
    auto r = p->editor->setMediaOffline(all, offline != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_media_interpret(qd_project* p, const char* path, int fps_num, int fps_den, int ignore_alpha, int invert_alpha) {
    try {
    if (!p || !path) return fail("null project or path");
    if (fps_num < 0 || (fps_num > 0 && fps_den <= 0)) return fail("a frame rate from 1 to 240");
    auto r = p->editor->interpretMedia(path, {fps_num > 0 ? Rational(fps_num, fps_den) : Rational(0), ignore_alpha != 0, invert_alpha != 0});
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_media_refresh(qd_project* p) {
    try {
    if (!p) return fail("null project");
    std::unique_lock pl(p->project->lock);
    const auto n = p->project->media.refresh();
    if (n)
        for (const auto& s : p->project->sequences) s->touch();
    return int(n);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_media_scene_cuts(qd_project* p, const char* path, double from, double to, double sensitivity, double* times, int max_times,
                        qd_progress_fn progress, void* user) {
    try {
    if (!path) { fail("null path"); return -1; }
    if (p) p->cancelPreviews = false;
    auto reader = p ? p->project->media.openOwn(path) : openMediaReader(path);
    if (!reader) { fail(reader); return -1; }
    auto r = findSceneCuts(*reader.value(), secs(std::max(0.0, from)), secs(to), sensitivity, [&](double v) {
        if (progress) progress(v, user);
    }, p ? &p->cancelPreviews : nullptr);
    if (!r) { fail(r); return -1; }
    const auto& cuts = r.value();
    for (int i = 0; times && i < max_times && i < int(cuts.size()); ++i) times[i] = cuts[std::size_t(i)].toDouble();
    return int(cuts.size());
    } catch (const std::exception& e) { fail(e.what()); return -1; } catch (...) { fail("unhandled exception"); return -1; }
}

int qd_panel_rename(qd_project* p, qd_id id, const char* name) {
    try {
    if (!p) return fail("null project");
    auto r = p->editor->renamePanelEntry(id, name ? name : "");
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_panel_set_label(qd_project* p, const qd_id* items, int count, int label) {
    try {
    if (!p) return fail("null project");
    auto r = p->editor->setPanelLabel(idList(items, count), label);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_panel_move(qd_project* p, const qd_id* ids, int count, qd_id bin) {
    try {
    if (!p) return fail("null project");
    auto r = p->editor->movePanelEntries(idList(ids, count), bin);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_panel_remove(qd_project* p, const qd_id* ids, int count) {
    try {
    if (!p) return fail("null project");
    auto r = p->editor->removePanelEntries(idList(ids, count));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_ui_tokens_json(const char* theme) {
    try {
    static thread_local std::string out;
    auto r = qd::ui::resolvedTokens(theme ? theme : "dark");
    if (!r) { fail(r); return nullptr; }
    out = r.value().dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_ui_token_themes_json(void) {
    try {
    static thread_local std::string out;
    Json a = Json::array();
    for (const auto& t : qd::ui::tokenThemes()) a.push(t);
    out = a.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

void qd_history_clear(qd_project* p) { if (p) p->editor->history().clear(); }
void qd_history_group(qd_project* p, int open, const char* label) {
    try {
    if (!p) return;
    if (open) p->editor->history().openGroup();
    else p->editor->history().closeGroup(label ? label : "");
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}
void qd_history_drop(qd_project* p) {
    try {
    if (p) p->editor->history().dropGroup();
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}
int qd_undo(qd_project* p) { return p && p->editor->undo() ? 1 : fail("nothing to undo"); }
int qd_redo(qd_project* p) { return p && p->editor->redo() ? 1 : fail("nothing to redo"); }
const char* qd_undo_name(qd_project* p) {
    try {
    if (!p) return "";
    p->scratch = p->editor->history().undoName();
    return p->scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

// ---- graphics device: created on a worker, never on a thread that must stay responsive
namespace {
std::mutex g_gpuMutex;
std::string g_gpuError;   // why the device could not be made, once we know
std::atomic<int> g_gpuKernels{0}, g_gpuCompiled{0};
std::string g_gpuKernel;  // the one being compiled; under g_gpuMutex
std::atomic<bool> g_gpuPrepared{false};  // the device exists, or never will, and its kernels are compiled
bool g_gpuStarted = false;
}  // namespace

namespace {
// True while the device is being created and has not answered yet: a render on this thread would wait on the driver,
// which is exactly what must never happen on the interface thread. False once it is ready, and false again once it has
// failed - a machine with no usable GPU then renders on the CPU path as it always did.
bool gpuCreationInFlight() {
    bool started = false, failed = false;
    {
        std::lock_guard lock(g_gpuMutex);
        started = g_gpuStarted;
        failed = !g_gpuError.empty();
    }
    return started && !failed && !qd::gpu::defaultDeviceIfReady();
}
}  // namespace

void qd_gpu_prepare(void) {
    try {
    {
        std::lock_guard lock(g_gpuMutex);
        if (g_gpuStarted) return;
        g_gpuStarted = true;
    }
    std::thread([] {
        const qd::gpu::DevicePtr dev = qd::gpu::defaultDevice();  // may block on the driver; not the interface thread
        if (dev) {
            g_gpuKernels = dev->kernelCount();
            for (int i = 0; i < g_gpuKernels; ++i, ++g_gpuCompiled) {
                {
                    std::lock_guard lock(g_gpuMutex);
                    g_gpuKernel = dev->kernelName(i);
                }
                dev->prepareKernel(i);
            }
        } else {
            std::lock_guard lock(g_gpuMutex);
            g_gpuError = "the graphics device could not be created";
        }
        g_gpuPrepared = true;
    }).detach();
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

int qd_gpu_ready(void) { return qd::gpu::defaultDeviceIfReady() ? 1 : 0; }

const char* qd_gpu_status_json(void) {
    try {
    static thread_local std::string out;
    qd::Json j = qd::Json::object();
    j["ready"] = qd_gpu_ready() != 0;
    j["prepared"] = g_gpuPrepared.load();
    j["kernels"] = double(g_gpuKernels.load());
    j["compiled"] = double(g_gpuCompiled.load());
    {
        std::lock_guard lock(g_gpuMutex);
        j["error"] = g_gpuError;
        j["kernel"] = g_gpuKernel;
    }
    out = j.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_render_frame(qd_project* p, qd_id seq, double time, float quality, uint8_t* rgba, int stride, int* w, int* h) {
    try {
    if (gpuCreationInFlight()) return fail("the graphics device is still being created");  // never wait on a driver here
    auto s = seqOf(p, seq);
    if (!s) return 0;
    quality = quality <= 0 ? 1.0f : std::min(quality, 1.0f);
    const int ow = std::max(1, static_cast<int>(s->width * quality)), oh = std::max(1, static_cast<int>(s->height * quality));
    if (w) *w = ow;
    if (h) *h = oh;
    if (!rgba) return 1;
    auto r = p->renderer->renderFrame(*s, secs(time), {quality, p->backend});
    if (!r) return fail(r);
    copyImage(*r.value(), rgba, stride);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_render_track_frame(qd_project* p, qd_id seq, qd_id track, double time, float quality, uint8_t* rgba, int stride,
                          int* w, int* h) {
    if (gpuCreationInFlight()) return fail("the graphics device is still being created");  // never wait on a driver here
    auto s = seqOf(p, seq);
    if (!s) return 0;
    TrackPtr t = s->findTrack(track);
    if (!t || t->type != TrackType::Video) return fail("not a video track");
    quality = quality <= 0 ? 1.0f : std::min(quality, 1.0f);
    const int ow = std::max(1, static_cast<int>(s->width * quality)), oh = std::max(1, static_cast<int>(s->height * quality));
    if (w) *w = ow;
    if (h) *h = oh;
    if (!rgba) return 1;
    // A sequence that shares this one's format and only this track (its clips shown even where disabled); its id
    // is derived from both, so the frame cache keeps each angle apart and still sees the track's edits.
    Sequence angle;
    {
        std::shared_lock lk(p->project->lock);
        angle.id = (s->id * 0x9E3779B97F4A7C15ULL) ^ track ^ (1ULL << 63);
        angle.width = s->width;
        angle.height = s->height;
        angle.frameRate = s->frameRate;
        angle.audioFormat = s->audioFormat;
        angle.background = s->background;
        auto copy = std::make_shared<Track>(*t);
        copy->muted = false;
        for (auto& c : copy->clips)  // the clip shown at `time`, as a shallow copy (same id and effects), enabled
            if (!c->enabled && c->start <= secs(time) && secs(time) < c->end()) {
                c = std::make_shared<Clip>(*c);
                c->enabled = true;
            }
        angle.videoTracks.push_back(std::move(copy));
        angle.revision = s->revision;
    }
    auto r = p->renderer->renderFrame(angle, secs(time), {quality, p->backend});
    if (!r) return fail(r);
    copyImage(*r.value(), rgba, stride);
    return 1;
}

int qd_render_timeline(qd_project* p, qd_id seq, const qd_timeline_view* view, uint8_t* rgba, int stride) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !view || !rgba) return s ? fail("invalid arguments") : 0;
    auto r = p->timeline->render(*s, toState(view));
    if (!r) return fail(r);
    copyImage(r.value(), rgba, stride);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_timeline_hit_test(qd_project* p, qd_id seq, const qd_timeline_view* view, int x, int y, qd_timeline_hit* out) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !view || !out) return s ? fail("invalid arguments") : 0;
    TimelineHit hit = p->timeline->hitTest(*s, toState(view), x, y);
    out->part = static_cast<int>(hit.part);
    out->track = hit.trackId;
    out->clip = hit.clipId;
    out->time = hit.time.toDouble();
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_export_frame(qd_project* p, qd_id seq, double time, const char* path) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!path || !*path) return fail("no file name");
    auto r = p->renderer->renderFrame(*s, secs(time), {1.0f, p->backend});
    if (!r) return fail(r);
    auto w = writeImage(*r.value(), path);
    return w ? 1 : fail(w);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

} // extern "C": a C++ helper

// The caller's options as the engine keeps them.
static ExportJobRequest jobRequest(qd_id seq, const qd_export_options& o) {
    ExportJobRequest req;
    req.sequenceId = seq;
    req.path = o.path ? o.path : "";
    req.name = o.name ? o.name : "";
    req.format = o.format ? o.format : "";
    req.profile = o.profile ? o.profile : "";
    req.crf = o.crf;
    req.hardware = o.hardware != 0;
    req.allowGpl = o.allow_gpl != 0;
    req.from = o.from;
    req.to = o.to;
    req.startNumber = o.start_number > 0 ? o.start_number : 1;
    req.digits = o.digits > 0 ? o.digits : 4;
    req.bitDepth = o.bit_depth == 16 ? 16 : 8;
    req.audioCodec = o.audio_codec ? o.audio_codec : "";
    req.audioBitrate = o.audio_bitrate;
    req.rateControl = o.rate_control;
    req.targetMbps = o.target_mbps;
    req.maxMbps = o.max_mbps;
    req.keyFrameDistance = o.key_frame_distance;
    req.videoProfile = o.video_profile ? o.video_profile : "";
    req.width = o.width;
    req.audioSampleRate = o.audio_sample_rate;
    req.audioChannels = o.audio_channels;
    req.noAudio = o.no_audio != 0;
    if (o.extras && *o.extras)
        if (auto x = Json::parse(o.extras); x && x.value().isObject()) req.extras = x.value();
    return req;
}
namespace {
// The one file an export writes. What a cancelled one leaves behind plays in no program, so it does not stay in the
// folder looking like a film; a file that was there before and has not been touched yet is left alone.
class ExportedFile {
public:
    explicit ExportedFile(const std::string& path)
        : m_path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size())), m_before(written()) {}
    void removeUnfinished() const {
        const auto now = written();
        std::error_code ec;
        if (now && now != m_before) std::filesystem::remove(m_path, ec);
    }

private:
    using Stamp = std::pair<std::filesystem::file_time_type, std::uintmax_t>;
    std::optional<Stamp> written() const {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(m_path, ec)) return std::nullopt;
        const auto at = std::filesystem::last_write_time(m_path, ec);
        if (ec) return std::nullopt;
        const auto size = std::filesystem::file_size(m_path, ec);
        return ec ? std::nullopt : std::optional<Stamp>({at, size});
    }
    std::filesystem::path m_path;
    std::optional<Stamp> m_before;
};
}  // namespace
extern "C" {

int qd_export(qd_project* p, qd_id seq, const char* path, int crf, qd_progress_fn progress, void* user) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    Renderer::ExportOptions o;
    o.encode.crf = crf > 0 ? crf : 20;
    o.usePreviews = p->usePreviews;
    p->cancelExport = false;
    o.cancel = &p->cancelExport;
    if (progress) o.onProgress = [=](double v) { progress(v, user); };
    const std::string out = path ? path : "out.mp4";
    const ExportedFile file(out);
    auto r = p->renderer->exportSequence(*s, out, o);
    if (!r && p->cancelExport) file.removeUnfinished();
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_export_ex(qd_project* p, qd_id seq, const char* path, const char* codec, int crf, int hardware, int allowGpl,
                 char* encoderOut, int encoderOutSize, qd_progress_fn progress, void* user) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    Renderer::ExportOptions o;
    o.encode.crf = crf > 0 ? crf : 20;
    if (codec && *codec) o.encode.videoCodec = codec;
    o.encode.hardware = hardware ? HardwareMode::Auto : HardwareMode::Off;
    o.encode.allowGpl = allowGpl != 0;
    o.usePreviews = p->usePreviews;
    std::string used;
    o.onEncoder = [&](const std::string& name) { used = name; };
    if (progress) o.onProgress = [=](double v) { progress(v, user); };
    auto r = p->renderer->exportSequence(*s, path ? path : "out.mp4", o);
    if (encoderOut && encoderOutSize > 0) {
        std::strncpy(encoderOut, used.c_str(), static_cast<size_t>(encoderOutSize) - 1);
        encoderOut[encoderOutSize - 1] = 0;
    }
    return r ? 1 : fail(r);
}

int qd_export_audio(qd_project* p, qd_id seq, const char* path, const char* format, int bitrate, double from, double to,
                    qd_progress_fn progress, void* user) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!path || !*path) return fail("no output file");
    const std::string id = format && *format ? format : "m4a";
    Renderer::ExportOptions o;
    o.encode.audioOnly = true;
    o.encode.withAudio = true;
    if (const ExportFormat* f = findAudioExportFormat(id)) {
        if (!f->available) return fail(f->label + " cannot be written here: " + f->reason);
        o.encode.audioCodec = f->codec;
        o.encode.container = f->container;
    } else {
        o.encode.audioCodec = id;  // an exact FFmpeg audio encoder name ("pcm_s24le"...)
    }
    if (bitrate > 0) o.encode.audioBitrate = bitrate;
    o.rangeStart = secs(from);
    if (to > from) o.rangeEnd = secs(to);
    if (progress) o.onProgress = [=](double v) { progress(v, user); };
    auto r = p->renderer->exportSequence(*s, path, o);
    return r ? 1 : fail(r);
}

int qd_export_image_sequence(qd_project* p, qd_id seq, const char* dir, const char* name, const char* format,
                             int start_number, int digits, double from, double to, int bit_depth,
                             qd_progress_fn progress, void* user) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!dir || !*dir) return fail("no folder for the frames");
    const std::string id = format && *format ? format : "png";
    const ExportFormat* f = findSequenceExportFormat(id);
    if (!f) return fail("unknown image sequence format '" + id + "' (png, tiff, jpeg, exr)");
    if (!f->available) return fail(f->label + " cannot be written here: " + f->reason);
    ImageSequenceSettings settings;
    settings.directory = dir;
    settings.baseName = name && *name ? name : "frame";
    settings.extension = "." + f->extension;
    settings.startNumber = start_number > 0 ? start_number : 1;
    settings.digits = digits > 0 ? digits : 4;
    settings.bitDepth = bit_depth == 16 ? 16 : 8;
    Renderer::ExportOptions o;
    o.rangeStart = secs(from);
    if (to > from) o.rangeEnd = secs(to);
    if (progress) o.onProgress = [=](double v) { progress(v, user); };
    auto r = p->renderer->exportImageSequence(*s, settings, o);
    if (!r) return fail(r);
    return static_cast<int>(p->renderer->lastExportStats().frames);
}

const char* qd_export_formats_json(void) {
    try {
    static thread_local std::string out;
    out = exportFormatsJson();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_export_run(qd_project* p, qd_id seq, const qd_export_options* o, char* encoderOut, int encoderOutSize,
                  qd_progress_fn progress, void* user) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!o || !o->path || !*o->path) return fail("no output file");
    const std::string id = o->format && *o->format ? o->format : "h264-mp4";
    const ExportFormat* f = findExportFormat(id);
    if (!f) return fail("unknown export format '" + id + "'");
    if (!f->available) return fail(f->label + " cannot be written here: " + f->reason);
    auto report = [&](const std::string& name) {
        if (!encoderOut || encoderOutSize <= 0) return;
        std::strncpy(encoderOut, name.c_str(), static_cast<size_t>(encoderOutSize) - 1);
        encoderOut[encoderOutSize - 1] = 0;
    };
    const ExportJobRequest asked = jobRequest(seq, *o);
    Renderer::ExportOptions eo;
    eo.rangeStart = secs(o->from);
    if (o->to > o->from) eo.rangeEnd = secs(o->to);
    // With something put on for the file alone, it is made from a copy of the project.
    ProjectPtr dressed;
    std::unique_ptr<Renderer> own;
    Renderer* renderer = p->renderer.get();
    if (asked.extras.isObject() && asked.extras.size() > 0) {
        Json now;
        {
            std::shared_lock pl(p->project->lock);
            now = p->project->toJson();
        }
        auto copy = Project::fromJson(now);
        if (!copy) return fail(copy);
        dressed = copy.value();
        dressed->renderCache = p->project->renderCache;
        bool whole = false;
        const auto made = dressForExport(*dressed, asked, &whole);
        if (!made) return fail(made);
        s = dressed->findSequence(made.value());
        if (whole) eo.rangeStart = Time{}, eo.rangeEnd.reset();
        eo.useProxies = asked.extras.at("useProxies").asBool(false);
        own = std::make_unique<Renderer>(*dressed);
        renderer = own.get();
    }
    if (progress) eo.onProgress = [=](double v) { progress(v, user); };
    p->cancelExport = false;
    eo.cancel = &p->cancelExport;
    const ExportedFile file(o->path);
    eo.width = std::max(0, o->width);
    eo.encode.profile = o->profile && *o->profile ? o->profile : f->profile;
    if (auto r = applyPageSettings(asked, *f, eo.encode); !r) return fail(r);
    eo.usePreviews = o->use_previews != 0;
    const std::string audioCodec = o->audio_codec ? o->audio_codec : "";
    if (!audioCodec.empty() && audioCodec != f->audioCodec) {
        // Only a coding the format itself lists: a container handed one it refuses fails at write header, which is
        // the failure this list exists to prevent.
        const auto& options = f->audioOptions;
        const bool allowed = std::any_of(options.begin(), options.end(),
                                         [&](const ExportAudioOption& a) { return a.codec == audioCodec; });
        if (!allowed) return fail(f->label + " does not take " + audioCodec + " sound");
    }

    if (f->group == "audio") {
        eo.encode.audioOnly = true;
        eo.encode.withAudio = true;
        eo.encode.audioCodec = audioCodec.empty() ? f->codec : audioCodec;
        eo.encode.container = f->container;
        if (o->crf > 0) eo.encode.crf = o->crf;
        auto r = renderer->exportSequence(*s, o->path, eo);
        report(f->codec);
        if (!r && p->cancelExport) file.removeUnfinished();
        return r ? 1 : fail(r);
    }
    if (f->group == "sequence") {
        ImageSequenceSettings settings;
        settings.directory = o->path;
        settings.baseName = o->name && *o->name ? o->name : "frame";
        settings.extension = "." + f->extension;
        settings.startNumber = o->start_number > 0 ? o->start_number : 1;
        settings.digits = o->digits > 0 ? o->digits : 4;
        settings.bitDepth = o->bit_depth == 16 ? 16 : 8;
        auto r = renderer->exportImageSequence(*s, settings, eo);
        report("");
        return r ? 1 : fail(r);
    }
    if (f->group == "still") {
        // One frame, written with the format's own extension: a PNG chosen and a .jpg path is refused, not a
        // JPEG written under the name of a PNG.
        const std::string ext = "." + f->extension;
        const std::string path = o->path;
        if (path.size() < ext.size() || path.compare(path.size() - ext.size(), ext.size(), ext) != 0)
            return fail("a " + f->label + " export writes " + ext + ": '" + path + "' does not end in it");
        const Time at = eo.rangeStart;
        auto img = renderer->renderFrame(*s, at, {});
        if (!img) return fail(img);
        ImageWriteOptions wo;
        wo.bitDepth = o->bit_depth == 16 ? 16 : 8;
        if (o->crf > 0) wo.quality = std::clamp(100 - (o->crf - 10) * 2, 1, 100);
        auto r = writeImage(*img.value(), path, wo);
        report("");
        return r ? 1 : fail(r);
    }
    // Video: the container, the coding and the sound the row names.
    eo.encode.videoCodec = f->codec;
    eo.encode.container = f->container;
    eo.encode.audioCodec = audioCodec.empty() ? f->audioCodec : audioCodec;
    eo.encode.withAudio = !eo.encode.audioCodec.empty() && !o->no_audio;
    eo.encode.hardware = o->hardware ? HardwareMode::Auto : HardwareMode::Off;
    eo.encode.allowGpl = o->allow_gpl != 0;
    // The row knows who writes it: the separate GPL encoder process (with a real quality setting) or this build's
    // own encoder. Asking for the process and not getting it is an error, never a quiet switch to another encoder.
    eo.encode.useExternalEncoder = f->externalEncoder;
    if (o->crf > 0) eo.encode.crf = o->crf;
    eo.onEncoder = [&](const std::string& name) { report(name); };
    auto r = renderer->exportSequence(*s, o->path, eo);
    if (!r && p->cancelExport) file.removeUnfinished();
    return r ? 1 : fail(r);
}

void qd_export_cancel(qd_project* p) {
    if (p) p->cancelExport = true;
}

qd_id qd_export_queue_add(qd_project* p, qd_id seq, const qd_export_options* o) {
    try {
    if (!p) return fail("null project");
    if (!o) return fail("null export options");
    if (!p->exportQueue) p->exportQueue = std::make_unique<ExportQueue>();
    ExportJobRequest req = jobRequest(seq, *o);
    req.usePreviews = p->usePreviews || o->use_previews != 0;
    auto r = p->exportQueue->add(*p->project, req);
    return r ? r.value() : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

const char* qd_export_queue_list_json(qd_project* p) {
    try {
    if (!p) {
        fail("null project");
        return "{}";
    }
    if (!p->exportQueue) p->exportQueue = std::make_unique<ExportQueue>();
    g_scratch = p->exportQueue->listJson().dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_export_queue_cancel(qd_project* p, qd_id job) {
    try {
    if (!p) return fail("null project");
    if (!p->exportQueue) return 0;
    return p->exportQueue->cancel(job) ? 1 : 0;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_export_queue_start(qd_project* p) {
    try {
    if (!p) return fail("null project");
    if (!p->exportQueue) p->exportQueue = std::make_unique<ExportQueue>();
    p->exportQueue->start();
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_export_queue_pause(qd_project* p) {
    try {
    if (!p) return fail("null project");
    if (!p->exportQueue) return 1;
    p->exportQueue->pause();
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_export_queue_retry(qd_project* p, qd_id job) {
    try {
    if (!p) return fail("null project");
    if (!p->exportQueue) return 0;
    return p->exportQueue->retry(job) ? 1 : 0;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_export_queue_clear_finished(qd_project* p) {
    try {
    if (!p) return fail("null project");
    if (!p->exportQueue) return 0;
    return static_cast<int>(p->exportQueue->clearFinished());
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_export_queue_wait(qd_project* p, int timeout_ms) {
    try {
    if (!p) return fail("null project");
    if (!p->exportQueue) return 1;
    return p->exportQueue->waitIdle(timeout_ms) ? 1 : 0;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

namespace {

// The page's settings as the engine's request, for the preset calls that only carry settings: no path, no range.
ExportJobRequest presetRequestFrom(const qd_export_options& o) {
    ExportJobRequest req;
    req.format = o.format && *o.format ? o.format : "h264-mp4";
    req.profile = o.profile ? o.profile : "";
    req.crf = o.crf;
    req.hardware = o.hardware != 0;
    req.audioCodec = o.audio_codec ? o.audio_codec : "";
    req.audioBitrate = o.audio_bitrate;
    req.bitDepth = o.bit_depth > 0 ? o.bit_depth : 0;
    return req;
}

void copyOut(const std::string& text, char* out, int size) {
    if (!out || size <= 0) return;
    std::strncpy(out, text.c_str(), static_cast<size_t>(size) - 1);
    out[size - 1] = 0;
}

void copyField(const std::string& text, char* out, size_t size) {
    if (!out || size == 0) return;
    std::strncpy(out, text.c_str(), size - 1);
    out[size - 1] = 0;
}

} // namespace

const char* qd_export_presets_json(const char* dir) {
    try {
    static thread_local std::string out;
    out = exportPresetsJson(dir ? dir : "");
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_export_preset_save(const char* dir, const char* name, const qd_export_options* o, char* pathOut, int pathOutSize) {
    try {
    if (!dir || !*dir) return fail("presets: no folder");
    if (!name || !*name) return fail("presets: no name");
    if (!o) return fail("presets: no settings");
    auto saved = saveExportPreset(dir, exportPresetFromRequest(name, presetRequestFrom(*o)));
    if (!saved) return fail(saved.error().message);
    copyOut(*saved, pathOut, pathOutSize);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_export_preset_read(const char* path, qd_export_preset* out) {
    try {
    if (!path || !*path) return fail("presets: no file");
    if (!out) return fail("presets: no preset to fill");
    auto read = readExportPreset(path);
    if (!read) return fail(read.error().message);
    std::memset(out, 0, sizeof(*out));
    copyField(read->name, out->name, sizeof(out->name));
    copyField(read->format, out->format, sizeof(out->format));
    copyField(read->profile, out->profile, sizeof(out->profile));
    copyField(read->audioCodec, out->audio_codec, sizeof(out->audio_codec));
    out->crf = read->crf;
    out->hardware = read->hardware ? 1 : 0;
    out->audio_bitrate = read->audioBitrate;
    out->bit_depth = read->bitDepth;
    out->available = read->available ? 1 : 0;
    copyField(read->reason, out->reason, sizeof(out->reason));
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_export_preset_options(const qd_export_preset* preset, qd_export_options* o) {
    try {
    if (!preset || !o) return;
    o->format = preset->format;
    o->profile = preset->profile;
    o->crf = preset->crf;
    o->hardware = preset->hardware ? 1 : 0;
    o->audio_codec = preset->audio_codec;
    o->audio_bitrate = preset->audio_bitrate;
    o->bit_depth = preset->bit_depth;
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

int qd_export_preset_import(const char* dir, const char* source, char* pathOut, int pathOutSize) {
    try {
    if (!dir || !*dir) return fail("presets: no folder");
    if (!source || !*source) return fail("presets: no file to import");
    auto copied = importExportPreset(dir, source);
    if (!copied) return fail(copied.error().message);
    copyOut(*copied, pathOut, pathOutSize);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_export_preset_export(const char* dir, const char* name, const char* dest) {
    try {
    if (!dir || !*dir) return fail("presets: no folder");
    if (!name || !*name) return fail("presets: no name");
    if (!dest || !*dest) return fail("presets: no destination file");
    auto copied = exportExportPreset(dir, name, dest);
    if (!copied) return fail(copied.error().message);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_set_hardware_decoding(int mode) {
    try {
    setHardwareDecoding(mode == 0 ? HardwareMode::Off : mode >= 2 ? HardwareMode::On : HardwareMode::Auto);
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

const char* qd_hardware_info_json(void) {
    try {
    static std::string out;
    const auto caps = hardwareCapabilities();
    Json j = Json::object(), d = Json::array(), e = Json::array();
    for (const auto& x : caps.decodeDevices) d.push(x);
    for (const auto& x : caps.encoders) e.push(x);
    j["decode"] = std::move(d);
    j["encode"] = std::move(e);
    out = j.dump();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

} // extern "C": C++ helpers below
namespace {
// The project's proxy service in `dir` (a new directory restarts it with the same format and switches).
ProxyService& proxyService(qd_project* p, const std::string& dir) {
    if (!p->proxies || p->proxies->policy().directory != dir) {
        ProxyPolicy pol = proxyPolicyFrom(perf::currentProfile(), dir);
        if (p->proxies) {
            const ProxyPolicy old = p->proxies->policy();
            pol.enabled = old.enabled;
            pol.proxyHeight = old.proxyHeight;
            pol.codec = old.codec;
            pol.switchOn = old.switchOn;
        } else {
            pol.enabled = false;  // the user turns automatic proxies on (qd_proxies_auto / configure)
        }
        p->proxies = std::make_unique<ProxyService>(p->project, pol);
    }
    return *p->proxies;
}
void refreshAfterProxyChange(qd_project* p) {
    std::unique_lock guard(p->project->lock);
    p->renderer->cache().clear();
    for (auto& s : p->project->sequences) s->touch();
}
} // namespace
extern "C" {

int qd_proxies_auto(qd_project* p, const char* out_dir) {
    try {
    if (!p || !out_dir || !*out_dir) return -1;
    ProxyService& svc = proxyService(p, out_dir);
    svc.setAutomatic(proxyPolicyFrom(perf::currentProfile(), out_dir).enabled);
    return static_cast<int>(svc.scan());
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_proxy_presets_json(void) {
    try {
    static const std::string out = [] {
        Json arr = Json::array();
        for (const auto& pr : proxyPresets()) {
            Json o = Json::object();
            o["id"] = pr.id;
            o["name"] = pr.name;
            o["codec"] = pr.format.codec;
            o["height"] = double(pr.format.height);
            // Offered only where this machine can write it, with the reason when it cannot: the same sentence the
            // export row for that coding shows, because it comes from the same function.
            bool hardware = false;
            const std::string why = proxyCodecUnavailable(pr.format.codec, &hardware);
            o["available"] = why.empty();
            o["hardware"] = hardware;
            if (!why.empty()) o["reason"] = why;
            arr.push(std::move(o));
        }
        return arr.dump();
    }();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_proxies_configure(qd_project* p, const char* out_dir, const char* preset_id, int automatic) {
    try {
    if (!p || !out_dir || !*out_dir) return fail("invalid arguments");
    const std::string id = preset_id ? preset_id : "auto";
    ProxyFormat fmt;
    if (id == "auto" || id.empty()) {
        fmt = ProxyFormat{perf::currentProfile().proxyHeight, "h264"};
    } else if (const ProxyPreset* pr = findProxyPreset(id)) {
        fmt = pr->format;
    } else {
        return fail("unknown proxy preset: " + id);
    }
    ProxyService& svc = proxyService(p, out_dir);
    svc.setFormat(fmt);
    p->proxyPreset = id.empty() ? "auto" : id;
    // On, chosen by the user: like Premiere's "create proxies on ingest", every video bigger than the preset
    // (above the profile's threshold where the profile has one) gets a proxy.
    svc.setAutomatic(automatic != 0);
    if (automatic) svc.scan();
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_proxies_settings_json(qd_project* p) {
    try {
    static thread_local std::string out;
    Json o = Json::object();
    if (p) {
        const ProxyPolicy pol = p->proxies ? p->proxies->policy() : ProxyPolicy{};
        o["directory"] = pol.directory;
        o["preset"] = p->proxyPreset;
        o["codec"] = p->proxies ? pol.codec : std::string("h264");
        o["height"] = double(p->proxies ? pol.proxyHeight : perf::currentProfile().proxyHeight);
        o["automatic"] = p->proxies ? pol.enabled : false;
        o["enabled"] = p->project->media.useProxies();
    }
    out = o.dump();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_proxies_create(qd_project* p, const char* const* media_paths, int count) {
    try {
    if (!p || !media_paths || count <= 0) return 0;
    if (!p->proxies) {
        fail("call qd_proxies_configure first (where to write proxies)");
        return 0;
    }
    int n = 0;
    for (int i = 0; i < count; ++i)
        if (media_paths[i] && p->proxies->request(media_paths[i], true)) ++n;
    return n;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_proxies_cancel(qd_project* p) {
    try {
    if (p && p->proxies) p->proxies->cancelAll();
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

int qd_proxy_attach(qd_project* p, const char* media, const char* proxy) {
    try {
    if (!p || !media || !proxy) return fail("invalid arguments");
    if (auto r = attachProxy(p->project->media, media, proxy); !r) return fail(r);
    refreshAfterProxyChange(p);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_proxy_detach(qd_project* p, const char* media) {
    try {
    if (!p || !media) return;
    p->project->media.removeProxy(media);
    refreshAfterProxyChange(p);
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

const char* qd_proxy_for(qd_project* p, const char* media) {
    try {
    static thread_local std::string out;
    out = (p && media) ? p->project->media.proxyFor(media) : std::string();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

// The same check as one line per row, for a caller that only has the C API and no JSON reader (the program's own
// command line): the rows first, then the summary as the last line.
const char* qd_export_self_check_text(const char* folder) {
    try {
    static thread_local std::string out;
    const std::string dir = folder && *folder ? std::string(folder) : std::string("export-self-check");
    const qd::SelfCheckResult result = qd::runExportSelfCheck(dir);
    std::string text;
    for (const auto& r : result.rows) text += r.line() + "\n";
    text += result.summary();
    out = std::move(text);
    return out.c_str();
    } catch (const std::exception& e) {
        static thread_local std::string err;
        err = std::string("export self-check: could not run - ") + e.what();
        return err.c_str();
    } catch (...) {
        static thread_local std::string err = "export self-check: could not run";
        return err.c_str();
    }
}

const char* qd_export_self_check(const char* folder) {
    try {
    static thread_local std::string out;
    const std::string dir = folder && *folder ? std::string(folder) : std::string("export-self-check");
    const qd::SelfCheckResult result = qd::runExportSelfCheck(dir);
    Json rows = Json::array();
    for (const auto& r : result.rows) {
        Json o = Json::object();
        o["id"] = r.id;
        o["label"] = r.label;
        o["codec"] = r.codec;
        o["encoder"] = r.encoder;
        o["hardware"] = r.hardware;
        o["kind"] = r.kind;
        o["bytes"] = double(r.bytes);
        o["frames"] = r.frames;
        o["width"] = r.width;
        o["height"] = r.height;
        o["seconds"] = r.seconds;
        o["ran"] = r.ran;
        o["ok"] = r.ok;
        o["reason"] = r.reason;
        o["line"] = r.line();
        rows.push(std::move(o));
    }
    Json o = Json::object();
    o["folder"] = result.folder;
    o["passed"] = result.passed;
    o["failed"] = result.failed;
    o["skipped"] = result.skipped;
    o["summary"] = result.summary();
    o["rows"] = std::move(rows);
    out = o.dump();
    return out.c_str();
    } catch (const std::exception& e) {
        static thread_local std::string err;
        err = std::string("{\"error\":\"") + e.what() + "\"}";
        return err.c_str();
    } catch (...) {
        static thread_local std::string err = "{\"error\":\"the export self-check failed\"}";
        return err.c_str();
    }
}

const char* qd_proxies_status_json(qd_project* p) {
    try {
    static thread_local std::string out;
    Json arr = Json::array();
    if (p && p->proxies) {
        for (const auto& j : p->proxies->jobs()) {
            Json o = Json::object();
            o["source"] = j.source;
            o["proxy"] = j.proxy;
            o["progress"] = j.progress;
            o["state"] = j.state == ProxyService::Job::State::Queued    ? "queued"
                         : j.state == ProxyService::Job::State::Working ? "working"
                         : j.state == ProxyService::Job::State::Done    ? "done"
                                                                        : "failed";
            o["error"] = j.error;
            o["manual"] = j.forced;
            arr.push(std::move(o));
        }
    }
    out = arr.dump();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_decode_calibration_json(void) {
    try {
    static thread_local std::string out;
    Json arr = Json::array();
    for (const auto& d : decodeChoices()) {
        Json j = Json::object();
        j["key"] = d.key;
        j["gpu"] = d.gpu;
        j["cpuFps"] = d.cpuFps;
        j["gpuFps"] = d.gpuFps;
        arr.push(std::move(j));
    }
    out = arr.dump();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

void qd_decode_calibration_reset(void) { resetDecodeCalibration(); }

void qd_memory_share_set(double gigabytes) { memory::setShare(gigabytes > 0 ? uint64_t(gigabytes * double(uint64_t(1) << 30)) : 0); }

const char* qd_performance_profile_json(void) {
    try {
    static std::string out;
    Json j = Json::object();
    j["machine"] = perf::toJson(perf::measuredMachine());
    j["profile"] = perf::currentProfile().toJson();
    out = j.dump();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_psd_render(const char* path, uint8_t* rgba, int stride, int* w, int* h, int* layers) {
    try {
    auto r = psd::load(path ? path : "");
    if (!r) return fail(r);
    const auto& d = r.value();
    if (w) *w = d.width;
    if (h) *h = d.height;
    if (layers) *layers = static_cast<int>(d.layers.size());
    if (!rgba) return 1;
    Image img = d.layers.empty() ? d.composite : d.flatten();
    if (img.empty()) return fail("PSD has no pixel data");
    copyImage(img, rgba, stride);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_psd_layers_json(const char* path) {
    try {
    auto r = psd::load(path ? path : "");
    if (!r) { g_error = r.error().message; return nullptr; }
    Json arr = Json::array();
    for (const auto& l : r.value().layers) {
        Json j = Json::object();
        j["name"] = l.name;
        j["left"] = l.left;
        j["top"] = l.top;
        j["width"] = l.pixels.width();
        j["height"] = l.pixels.height();
        j["opacity"] = l.opacity;
        j["blend"] = l.blendKey;
        j["visible"] = l.visible;
        j["group"] = l.isGroupMarker;
        arr.push(std::move(j));
    }
    g_scratch = arr.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

// ---------------------------------------------------------------- GPU
const char* qd_media_licence_json(void) {
    try {
    g_scratch = mediaBackendLicenceJson();
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_gpu_list_json(void) {
    try {
    Json arr = Json::array();
    for (const auto& a : gpu::enumerateAdapters()) {
        Json j = Json::object();
        j["index"] = a.index; j["name"] = a.name; j["vendor"] = a.vendor; j["api"] = a.api;
        j["discrete"] = a.discrete; j["software"] = a.software; j["memoryMB"] = static_cast<int64_t>(a.memoryBytes >> 20);
        arr.push(std::move(j));
    }
    g_scratch = arr.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_gpu_select(int index) {
    try {
    auto d = gpu::createDevice(index);
    if (!d) return fail("no GPU device at index " + std::to_string(index));
    gpu::setDefaultDevice(d);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_render_set_backend(qd_project* p, int backend) {
    try {
    if (!p) return fail("null project");
    p->backend = backend == 1 ? RenderBackend::Cpu : backend == 2 ? RenderBackend::Gpu : RenderBackend::Auto;
    if (p->backend != RenderBackend::Cpu) p->renderer->setGpuDevice(gpu::defaultDevice());
    p->renderer->cache().clear();
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_render_backend_name(qd_project* p) {
    try {
    if (!p) return "";
    p->scratch = p->renderer->lastBackend();
    return p->scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

// ---------------------------------------------------------------- audio effects
qd_id qd_audio_effect_add(qd_project* p, qd_id seq, qd_id track, qd_id clip, const char* type) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto fx = AudioEffectRegistry::instance().create(type ? type : "");
    if (!fx) return fail(std::string("unknown audio effect ") + (type ? type : ""));
    qd_id id = fx->id();
    if (clip) {
        Json fj = fx->toJson();
        auto r = p->editor->modifyClip(*s, clip, "Add Audio Effect", [fj](Clip& c) { c.audioEffects.push_back(audioEffectFromJson(fj)); });
        return r ? id : fail(r);
    }
    TrackPtr t = s->findStrip(track);
    if (!t) return fail("track not found");
    auto r = p->editor->editMixer(*s, "Add Audio Effect", [&]() -> Result<void> {
        t->audioEffects.push_back(fx);
        return {};
    });
    return r ? id : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

int qd_sound_spectrum(qd_project* p, qd_id seq, qd_id owner, qd_id effect, double time, int after, float* out, int bins) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !out || bins < 1 || bins > 4096) return 0;
    std::shared_lock guard(p->project->lock);
    const TrackPtr track = s->findTrack(owner);
    ClipPtr clip = track ? track->clipAt(secs(time)) : s->findClip(owner).second;
    if (!clip || clip->kind == Clip::Kind::Generator || clip->kind == Clip::Kind::Adjustment) return 0;
    // From a little earlier than what is measured, so that the effects have settled.
    const AudioFormat fmt{s->audioFormat.sampleRate, 2};
    const std::size_t lead = std::size_t(fmt.sampleRate) / 4, n = lead + audio::kSpectrumFrames;
    const Time start = secs(time) - Rational(int64_t(n), fmt.sampleRate);
    auto sound = p->renderer->clipAudio(*clip, start, n, fmt);
    if (!sound) return fail(sound.error().message);
    // Copies: the ones that play keep what they hold.
    const auto through = [&](const std::vector<AudioEffectPtr>& chain) {
        for (const auto& e : chain) {
            const bool here = e->id() == effect;
            if (here && !after) return false;
            if (const AudioEffectPtr copy = audioEffectFromJson(e->toJson())) copy->run(sound.value(), fmt.sampleRate, 0, clip->localTime(secs(time)));
            if (here) return false;
        }
        return true;
    };
    if (through(clip->audioEffects) && track) (void)through(track->audioEffects);
    const auto levels = audio::spectrum(sound.value(), fmt.sampleRate, bins);
    std::copy(levels.begin(), levels.end(), out);
    return bins;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_audio_effect_set(qd_project* p, qd_id seq, qd_id track, qd_id clip, qd_id effect, const char* param, double v, double time) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    std::string key = param ? param : "";
    auto apply = [&](std::vector<AudioEffectPtr>& chain) -> bool {
        for (auto& fx : chain)
            if (fx->id() == effect) {
                if (!fx->params().count(key)) return false;
                if (time < 0) fx->param(key).value.set(float(v)); else fx->param(key).value.setKeyframe(secs(time), float(v));
                return true;
            }
        return false;
    };
    if (clip) {
        bool ok = false;
        auto r = p->editor->modifyClip(*s, clip, "Audio Effect: " + key, [&](Clip& c) { ok = apply(c.audioEffects); });
        if (!r) return fail(r);
        return ok ? 1 : fail("audio effect/parameter not found");
    }
    TrackPtr t = s->findStrip(track);
    if (!t) return fail("track not found");
    auto r = p->editor->editMixer(*s, "Audio Effect: " + key, [&]() -> Result<void> {
        if (!apply(t->audioEffects)) return makeError("audio effect/parameter not found");
        return {};
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_clip_add_linked(qd_project* p, qd_id seq, qd_id track, const char* path, qd_id linked, double start) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->addLinkedClip(*s, track, path ? path : "", linked, secs(start));
    return r ? r.value()->id : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

qd_id qd_clip_add_nested(qd_project* p, qd_id seq, qd_id track, qd_id nested, double start) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->addNestedClip(*s, track, nested, secs(start));
    return r ? r.value()->id : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

qd_id qd_clips_nest(qd_project* p, qd_id seq, const qd_id* clips, int count, const char* name) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!clips || count <= 0) return fail("no clips to nest");
    std::vector<ObjectId> ids(clips, clips + count);
    auto r = p->editor->nestClips(*s, ids, name ? name : "");
    return r ? r.value()->id : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

int qd_clip_set_speed(qd_project* p, qd_id seq, qd_id clip, double percent, int reverse, int maintain_pitch, int ripple) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!(percent > 0)) return fail("speed must be positive");
    const Rational speed(static_cast<int64_t>(std::llround(percent * 100.0)), 10000);
    if (speed.num <= 0) return fail("speed too small");
    auto r = p->editor->setClipSpeed(*s, clip, speed, reverse != 0, maintain_pitch != 0, ripple != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_time_remap(qd_project* p, qd_id seq, qd_id clip, const double* times, const double* speed, const int* ramp, int n) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (n < 0 || (n > 0 && (!times || !speed))) return fail("bad time remap keys");
    TimeRemapCurve c;
    for (int i = 0; i < n; ++i)
        c.keys.push_back(SpeedKey{secs(times[i]), Rational(static_cast<int64_t>(std::llround(speed[i] * 100.0)), 10000),
                                  ramp ? ramp[i] != 0 : false});
    auto r = p->editor->setTimeRemap(*s, clip, c);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_speed_keys(qd_project* p, qd_id seq, qd_id clip, const double* times, const double* speed, const int* ramp, const double* bend, int n,
                           double duration, int ripple) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (n < 0 || n > 4096 || (n > 0 && (!times || !speed))) return fail("bad time remap keys");
    TimeRemapCurve c;
    for (int i = 0; i < n; ++i)
        c.keys.push_back(SpeedKey{secs(times[i]), Rational(static_cast<int64_t>(std::llround(speed[i] * 100.0)), 10000), ramp && ramp[i] != 0,
                                  bend ? std::clamp(float(bend[i]), 0.0f, 1.0f) : 0.0f});
    auto r = p->editor->setSpeedKeys(*s, clip, c, secs(duration), ripple != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_clip_speed_keys_json(qd_project* p, qd_id seq, qd_id clip) {
    try {
    static thread_local std::string out;
    Json arr = Json::array();
    if (auto s = seqOf(p, seq)) {
        std::shared_lock pl(p->project->lock);
        if (const auto c = s->findClip(clip).second)
            for (const SpeedKey& k : c->timeRemap.keys) {
                Json o = Json::object();
                o["at"] = k.at.toDouble(), o["speed"] = k.speed.toDouble() * 100, o["ramp"] = k.ramp, o["bend"] = double(k.bend);
                arr.push(std::move(o));
            }
    }
    out = arr.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { fail(e.what()); return "[]"; } catch (...) { fail("unhandled exception"); return "[]"; }
}

int qd_clip_insert_frame_hold(qd_project* p, qd_id seq, qd_id clip, double at, double length, int ripple) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->insertFrameHold(*s, clip, secs(at), secs(length), ripple != 0);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_frame_interpolation(qd_project* p, qd_id seq, qd_id clip, int mode) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (mode < 0 || mode > 2) return fail("frame interpolation: 0, 1 or 2");
    auto r = p->editor->modifyClip(*s, clip, "Frame Interpolation", [mode](Clip& c) {
        c.frameInterpolation = mode == 1 ? FrameInterpolation::Blending : mode == 2 ? FrameInterpolation::OpticalFlow
                                                                                 : FrameInterpolation::Sampling;
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_render_scope(qd_project* p, qd_id seq, double time, const char* kind, int width, int height, uint8_t* rgba, int stride) {
    try {
    if (gpuCreationInFlight()) return fail("the graphics device is still being created");  // never wait on a driver here
    auto s = seqOf(p, seq);
    if (!s) return 0;
    ScopeKind k;
    if (!scopeKindFromName(kind ? kind : "", k)) return fail(std::string("unknown scope '") + (kind ? kind : "") + "'");
    if (!rgba) return fail("null buffer");
    // From a copy of the timeline and by a renderer of its own: it is asked for from a thread beside the interface, and
    // neither waits for the other.
    std::lock_guard one(p->scopeMutex);
    if (!p->scopeRenderer) p->scopeRenderer = std::make_unique<Renderer>(*p->project);
    const auto pictures = see(p, [&] { return s->picturesOf(secs(time) - Rational(1), secs(time) + Rational(1)); });
    const auto img = pictures ? renderScope(*p->scopeRenderer, *pictures, secs(time), k, width, height)
                              : see(p, [&] { return renderScope(*p->scopeRenderer, *s, secs(time), k, width, height); });
    if (!img) return fail(img);
    copyImage(img.value(), rgba, stride);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sequence_measure_loudness(qd_project* p, qd_id seq, double start, double end, qd_loudness* out) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!out) return fail("null output");
    std::optional<Time> stop;
    if (end > start) stop = secs(end);
    auto r = measureLoudness(*p->renderer, *s, secs(start), stop);
    if (!r) return fail(r);
    out->integrated = r.value().integrated;
    out->range = r.value().range;
    out->true_peak = r.value().truePeak;
    out->sample_peak = r.value().samplePeak;
    out->max_momentary = r.value().maxMomentary;
    out->max_short_term = r.value().maxShortTerm;
    out->seconds = r.value().seconds;
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_room_tone_make(qd_project* p, const char* path, double from, double to, double seconds, const char* out_path, int (*progress)(double done, void* user), void* user) {
    try {
        if (!p || !path || !out_path) return fail("nothing to listen to");
        auto reader = p->project->media.openOwn(path);
        if (!reader) return fail(reader);
        const auto info = reader.value()->info();
        if (!info.hasAudio) return fail("the file has no sound");
        constexpr int kRate = 48000;
        const int channels = std::clamp(info.channels, 1, 2);
        auto made = audio::roomTone(std::max(0.0, from), to, seconds, kRate, channels, [&](std::int64_t first, std::size_t count) {
            return reader.value()->audio(Rational(first, kRate), count, AudioFormat{kRate, channels});
        }, [&](double v) { return !progress || progress(v, user) != 0; });
        if (!made) return fail(made);
        auto r = audio::writeWav(out_path, made.value(), kRate);
        return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_sound_measure_json(qd_project* p, qd_id seq, qd_id track, qd_id clip, double start, double end, int (*progress)(double done, void* user), void* user) {
    try {
        auto s = seqOf(p, seq);
        if (!s) return nullptr;
        std::atomic<bool> stop{false};
        const auto tell = [&](double done) { if (progress && !progress(done, user)) stop = true; };
        auto r = track || clip ? measureAlone(*p->renderer, *s, track, clip, secs(start), secs(end), tell, &stop)
                               : measureLoudness(*p->renderer, *s, secs(start), end > start ? std::optional<Time>(secs(end)) : std::nullopt, tell, &stop);
        if (!r) return g_error = r.error().message, nullptr;
        const LoudnessReport& m = r.value();
        Json j = Json::object();
        for (const auto& [name, v] : {std::pair{"integrated", m.integrated}, {"range", m.range}, {"truePeak", m.truePeak}, {"samplePeak", m.samplePeak}, {"rms", m.rms}, {"momentary", m.maxMomentary}, {"shortTerm", m.maxShortTerm}, {"seconds", m.seconds}})
            j[name] = std::isfinite(v) && v > -150 ? Json(v) : Json();
        g_scratch = j.dump(0);
        return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return nullptr; } catch (...) { g_error = "unhandled exception"; return nullptr; }
}

const char* qd_sequence_loudness_envelope_json(qd_project* p, qd_id seq, double start, double end, double hop) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return nullptr;
    const double step = hop > 0 ? hop : 0.05;
    const double stop = end > start ? end : s->duration().toDouble();
    auto r = measureEnvelope(*p->renderer, *s, secs(start), secs(stop), secs(step));
    if (!r) {
        g_error = r.error().message;
        return nullptr;
    }
    Json j = Json::object();
    j["hop"] = r.value().hop;
    j["from"] = r.value().from;
    j["to"] = stop;
    Json values = Json::array();
    for (double lufs : r.value().lufs) {
        if (std::isfinite(lufs)) values.push(lufs);
        else values.push(nullptr);  // a hop where nothing was playing
    }
    j["lufs"] = std::move(values);
    g_scratch = j.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

// ---------------------------------------------------------------- JSON bridge
} // extern "C": C++ helpers below
namespace {
Json effectsCatalog() {
    Json out = Json::object();
    Json video = Json::array();
    for (const auto& e : NodeRegistry::instance().entries()) {
        if (e.type == kOpacityMask) continue;  // it is a clip's opacity, not an effect to choose
        Json j = Json::object();
        j["type"] = e.type; j["name"] = e.displayName; j["category"] = e.category; j["kind"] = e.kind;
        j["replaces"] = e.adobeMatch;
        j["gpu"] = e.factory()->supportsGpu();
        video.push(std::move(j));
    }
    Json audio = Json::array();
    for (const auto& e : AudioEffectRegistry::instance().entries()) {
        Json j = Json::object();
        j["type"] = e.type; j["name"] = e.displayName; j["category"] = e.category; j["replaces"] = e.adobeMatch;
        audio.push(std::move(j));
    }
    out["video"] = std::move(video);
    out["audio"] = std::move(audio);
    return out;
}

Json layoutJson(const ws::Workspace& w, int width, int height, int gutter = 1) {
    Json out = w.toJson();
    Json rects = Json::array();
    for (const auto& pr : w.layout(width, height, gutter)) {
        Json r = Json::object();
        r["panel"] = pr.panel; r["x"] = pr.rect.x; r["y"] = pr.rect.y; r["w"] = pr.rect.w; r["h"] = pr.rect.h;
        r["visible"] = pr.visible; r["stack"] = pr.stackPath;
        const ws::PanelType* t = ws::findPanelType(pr.panel);
        r["title"] = t ? t->title : pr.panel;
        rects.push(std::move(r));
    }
    out["rects"] = std::move(rects);
    Json gaps = Json::array();
    for (const auto& g : w.gaps(width, height, gutter)) {
        Json j = Json::object();
        j["split"] = g.splitPath; j["index"] = g.index; j["horizontal"] = g.horizontal;
        j["x"] = g.rect.x; j["y"] = g.rect.y; j["w"] = g.rect.w; j["h"] = g.rect.h;
        gaps.push(std::move(j));
    }
    out["gaps"] = std::move(gaps);
    return out;
}

ws::DockZone dockZone(const std::string& z) {
    return z == "left" ? ws::DockZone::Left : z == "right" ? ws::DockZone::Right : z == "top" ? ws::DockZone::Top
         : z == "bottom" ? ws::DockZone::Bottom : z == "outer-left" ? ws::DockZone::OuterLeft
         : z == "outer-right" ? ws::DockZone::OuterRight : z == "outer-top" ? ws::DockZone::OuterTop
         : z == "outer-bottom" ? ws::DockZone::OuterBottom : ws::DockZone::Center;
}
const char* zoneName(ws::DockZone z) {
    switch (z) {
    case ws::DockZone::Left: return "left";
    case ws::DockZone::Right: return "right";
    case ws::DockZone::Top: return "top";
    case ws::DockZone::Bottom: return "bottom";
    case ws::DockZone::OuterLeft: return "outer-left";
    case ws::DockZone::OuterRight: return "outer-right";
    case ws::DockZone::OuterTop: return "outer-top";
    case ws::DockZone::OuterBottom: return "outer-bottom";
    default: return "center";
    }
}

Json timelineJson(const Sequence& s) {
    Json j = Json::object();
    j["id"] = Json(s.id); j["name"] = s.name; j["width"] = s.width; j["height"] = s.height;
    j["fps"] = s.frameRate.fps.toDouble(); j["duration"] = s.duration().toDouble();
    auto tracks = [](const std::vector<TrackPtr>& list) {
        Json arr = Json::array();
        for (const auto& t : list) {
            Json tj = Json::object();
            tj["id"] = Json(t->id); tj["name"] = t->name; tj["muted"] = t->muted; tj["locked"] = t->locked;
            tj["syncLocked"] = t->syncLocked;
            if (t->label) tj["label"] = t->label;
            tj["solo"] = t->solo; tj["volumeDb"] = double(t->volumeDb.valueAt(Time{})); tj["pan"] = double(t->pan.valueAt(Time{}));
            Json cs = Json::array();
            for (const auto& c : t->clips) {
                Json cj = Json::object();
                cj["id"] = Json(c->id); cj["name"] = c->name; cj["start"] = c->start.toDouble(); cj["duration"] = c->duration.toDouble();
                cj["sourceIn"] = c->sourceIn.toDouble(); cj["media"] = c->mediaPath;
                if (c->keepOut > Time{}) cj["keepIn"] = c->keepIn.toDouble(), cj["keepOut"] = c->keepOut.toDouble();
                cj["kind"] = c->kind == Clip::Kind::Media        ? "media"
                           : c->kind == Clip::Kind::Linked       ? "linked"
                           : c->kind == Clip::Kind::Nested       ? "nested"
                           : c->kind == Clip::Kind::Adjustment   ? "adjustment"
                                                                 : "generator";
                if (c->adjustsAs) cj["adjustsAs"] = true;
                if (c->nestedSequence) cj["nested"] = std::to_string(c->nestedSequence);
                if (c->kind == Clip::Kind::Nested) cj["nestedSequence"] = Json(c->nestedSequence);
                if (c->remix) cj["remix"] = remixJson(*c->remix);
                if (!c->repairs.empty()) cj["repairs"] = audio::repairsJson(c->repairs);
                cj["speed"] = c->speed.toDouble();
                cj["reverse"] = c->reverse;
                cj["enabled"] = c->enabled;
                if (c->group) cj["group"] = Json(c->group);
                if (c->linkGroup) cj["link"] = Json(c->linkGroup);
                if (c->label) cj["label"] = c->label;
                if (c->soundKind >= 0) cj["soundKind"] = c->soundKind;
                cj["volumeDb"] = double(c->volumeDb.valueAt(Time{}));
                cj["volumeAnimated"] = c->volumeDb.isAnimated();
                cj["opacity"] = double(c->motion.opacity.valueAt(Time{}));
                if (c->fadeIn > Time{}) cj["fadeIn"] = c->fadeIn.toDouble();
                if (c->fadeOut > Time{}) cj["fadeOut"] = c->fadeOut.toDouble();
                if (c->volumeDb.isAnimated()) cj["volumeCurve"] = curveJson(c->volumeDb);
                if (c->motion.opacity.isAnimated()) cj["opacityCurve"] = curveJson(c->motion.opacity);
                cj["timeRemapped"] = !c->timeRemap.empty();
                if (!c->timeRemap.empty()) {
                    Json keys = Json::array();
                    for (const SpeedKey& k : c->timeRemap.keys) {
                        Json o = Json::object();
                        o["at"] = k.at.toDouble(), o["speed"] = k.speed.toDouble();
                        if (k.ramp) o["ramp"] = true, o["bend"] = double(k.bend);
                        keys.push(std::move(o));
                    }
                    cj["speedKeys"] = std::move(keys);
                }
                Json fx = Json::array();
                for (const auto& e : c->effects) fx.push(e->typeName());
                cj["effects"] = std::move(fx);
                Json heard = Json::array();
                for (const auto& e : c->audioEffects) heard.push(e->type());
                cj["audioEffects"] = std::move(heard);
                if (adjusted(*c, t->type == TrackType::Video)) cj["adjusted"] = true;
                if (static_cast<int64_t>(c->channels) != 0) cj["channels"] = static_cast<int64_t>(c->channels);
                // The transition at the clip's in point, which the timeline draws and nothing else reported: a clip
                // whose transition was set could not be read back, by a panel or by a test.
                if (c->transitionIn) {
                    Json tr = Json::object();
                    tr["type"] = c->transitionIn->type;
                    tr["duration"] = c->transitionIn->duration.toDouble();
                    tr["before"] = std::max(0.0, (c->start - t->transitionSpan(*c).from).toDouble());
                    cj["transitionIn"] = std::move(tr);
                }
                if (c->transitionOut) {
                    Json tr = Json::object();
                    tr["type"] = c->transitionOut->type;
                    tr["duration"] = c->transitionOut->duration.toDouble();
                    cj["transitionOut"] = std::move(tr);
                }
                cs.push(std::move(cj));
            }
            tj["clips"] = std::move(cs);
            arr.push(std::move(tj));
        }
        return arr;
    };
    j["videoTracks"] = tracks(s.videoTracks);
    j["audioTracks"] = tracks(s.audioTracks);
    return j;
}

bool granted(const std::string& perms, const std::string& p) {
    return (',' + perms + ',').find(',' + p + ',') != std::string::npos;
}
} // namespace
extern "C" {

const char* qd_bridge_call(qd_project* p, const char* request, const char* permissions) {
    try {
    Json resp = Json::object();
    auto req = Json::parse(request ? request : "");
    if (!req) {
        resp["error"] = "invalid request: " + req.error().message;
        g_scratch = resp.dump(0);
        return g_scratch.c_str();
    }
    const Json& rq = req.value();
    resp["id"] = rq.at("id");
    const std::string m = rq.at("method").asString();
    const Json& a = rq.at("params");
    const std::string perms = permissions ? permissions : "";
    auto error = [&](const std::string& e) { resp["error"] = e; g_scratch = resp.dump(0); return g_scratch.c_str(); };
    auto result = [&](Json r) { resp["result"] = std::move(r); g_scratch = resp.dump(0); return g_scratch.c_str(); };
    auto needProject = [&](bool write) -> bool {
        return p && granted(perms, write ? "project.write" : "project.read");
    };
    // An id is 64-bit and passes 2^53, where a JSON number stops being exact. A request that carries one as a number
    // has already lost its low bits by the time it is parsed here, so it is refused with a sentence that names the
    // parameter, instead of being read into a different id and answered "not found" for an object the caller can see.
    // One door: every method reads its ids from these params, and no parameter of this API is legitimately above 2^53.
    for (const auto& [key, value] : a.asObject())
        if (value.isNumber() && (value.asNumber() > 9007199254740992.0 || value.asNumber() < -9007199254740992.0))
            return error("the '" + key + "' value is a number above 2^53, where a JSON number loses precision: "
                         "send ids as strings");

    if (m == "engine.info") {
        Json j = Json::object();
        j["version"] = qd_version();
        j["gpu"] = Json::parse(qd_gpu_list_json()).value();
        if (p) j["backend"] = p->renderer->lastBackend();
        return result(j);
    }
    if (m == "effects.list") return result(effectsCatalog());
    if (m == "workspace.presets") {
        Json arr = Json::array();
        for (const auto& n : ws::presetNames(a.at("app").asString())) arr.push(n);
        return result(arr);
    }
    if (m == "workspace.panels") {
        Json arr = Json::array();
        const std::string app = a.at("app").asString();
        for (const auto& t : ws::panelTypes()) {
            if (!app.empty() && !t.apps.empty() && std::find(t.apps.begin(), t.apps.end(), app) == t.apps.end()) continue;
            Json j = Json::object();
            j["id"] = t.id; j["title"] = t.title; j["minWidth"] = t.minWidth; j["minHeight"] = t.minHeight;
            arr.push(std::move(j));
        }
        return result(arr);
    }
    // Workspace edits: the caller keeps the workspace (JSON) and sends it with each change; the answer is the
    // changed workspace with its panel rectangles and gaps for a width x height frame ("gutter" px between groups).
    if (m.rfind("workspace.", 0) == 0 && m != "workspace.presets") {
        auto w = a.contains("workspace") ? ws::Workspace::fromJson(a.at("workspace"))
                                         : ws::preset(a.at("app").asString(), a.at("name").asString());
        if (!w) return error(w.error().message);
        ws::Workspace& ws_ = w.value();
        const int width = int(a.at("width").asInt(1920)), height = int(a.at("height").asInt(1080));
        const int gutter = int(a.at("gutter").asInt(1));
        const std::string panel = a.at("panel").asString();
        bool ok = true;
        if (m == "workspace.layout") {
        } else if (m == "workspace.dock") {
            ok = ws_.dock(panel, a.at("stack").asString(), dockZone(a.at("zone").asString()));
            if (!ok) return error("cannot dock there");
        } else if (m == "workspace.dropTarget") {
            auto t = ws_.dropTargetAt(width, height, int(a.at("x").asInt()), int(a.at("y").asInt()), gutter);
            if (!t) return result(Json());
            Json j = Json::object();
            j["stack"] = t->stackPath; j["zone"] = zoneName(t->zone);
            j["x"] = t->highlight.x; j["y"] = t->highlight.y; j["w"] = t->highlight.w; j["h"] = t->highlight.h;
            return result(j);
        } else if (m == "workspace.close") ok = ws_.close(panel);
        else if (m == "workspace.open") ok = ws_.open(panel, a.at("near").asString());
        else if (m == "workspace.activate") ok = ws_.activate(panel);
        else if (m == "workspace.moveTab") ok = ws_.moveTab(panel, int(a.at("index").asInt()));
        else if (m == "workspace.resize")
            ok = ws_.resizeTo(a.at("split").asString(), int(a.at("index").asInt()), int(a.at("position").asInt()), width, height, gutter);
        else if (m == "workspace.equalize") ok = ws_.equalize(a.at("split").asString(), int(a.at("index").asInt()));
        else return error("unknown method: " + m);
        if (!ok) return error(m + ": not possible for '" + panel + "'");
        return result(layoutJson(ws_, width, height, gutter));
    }
    if (m == "hub.apps") {
        Json arr = Json::array();
        for (const auto& ap : hub::apps()) {
            Json j = Json::object();
            j["id"] = ap.id; j["name"] = ap.name; j["role"] = ap.role; j["accent"] = ap.accent;
            j["adobeEquivalent"] = ap.adobeEquivalent; j["status"] = ap.status; j["maturity"] = ap.maturity;
            j["wave"] = static_cast<int64_t>(ap.wave); j["executable"] = ap.executable;
            Json ex = Json::array();
            for (const auto& e : ap.extensions) ex.push(e);
            j["extensions"] = std::move(ex);
            arr.push(std::move(j));
        }
        return result(arr);
    }
    if (m == "project.sequences") {
        if (!needProject(false)) return error("permission denied: project.read");
        Json arr = Json::array();
        for (const auto& s : p->project->sequences) { Json j = Json::object(); j["id"] = Json(s->id); j["name"] = s->name; arr.push(std::move(j)); }
        return result(arr);
    }
    if (m == "timeline.get") {
        if (!needProject(false)) return error("permission denied: project.read");
        auto s = p->project->findSequence(a.at("sequence").asU64());
        if (!s) return error("sequence not found");
        return result(timelineJson(*s));
    }
    // One clip's settings as the Properties / Effect Controls panels show them, at sequence time "time".
    if (m == "clip.get") {
        if (!needProject(false)) return error("permission denied: project.read");
        auto s = p->project->findSequence(a.at("sequence").asU64());
        if (!s) return error("sequence not found");
        Clip* c = clipOf(p, *s, a.at("clip").asU64());
        if (!c) return error("clip not found");
        const Time local = c->localTime(secs(a.at("time").asNumber(c->start.toDouble())));
        Json j = Json::object();
        j["id"] = Json(c->id); j["name"] = c->name; j["media"] = c->mediaPath;
        j["kind"] = c->kind == Clip::Kind::Media       ? "media"
                  : c->kind == Clip::Kind::Linked      ? "linked"
                  : c->kind == Clip::Kind::Nested      ? "nested"
                  : c->kind == Clip::Kind::Adjustment  ? "adjustment"
                                                       : "generator";
        if (c->adjustsAs) j["adjustsAs"] = true;
        j["start"] = c->start.toDouble(); j["duration"] = c->duration.toDouble(); j["sourceIn"] = c->sourceIn.toDouble();
        j["intro"] = c->intro; j["outro"] = c->outro;
        j["enabled"] = c->enabled; j["speed"] = c->speed.toDouble(); j["reverse"] = c->reverse;
        j["frameInterpolation"] = c->frameInterpolation == FrameInterpolation::Blending ? 1 : c->frameInterpolation == FrameInterpolation::OpticalFlow ? 2 : 0;
        if (c->frameHold) {
            Json h = Json::object();
            h["source"] = c->frameHold->toDouble();
            h["filters"] = c->holdFilters;
            j["frameHold"] = std::move(h);
        }
        j["useVideo"] = c->useVideo; j["useAudio"] = c->useAudio;
        auto vec = [](Vec2 v) { Json o = Json::array(); o.push(double(v.x)); o.push(double(v.y)); return o; };
        Json mo = Json::object();
        mo["position"] = vec(c->motion.position.valueAt(local));
        mo["scale"] = vec(c->motion.scale.valueAt(local));
        mo["rotation"] = double(c->motion.rotation.valueAt(local));
        mo["anchor"] = vec(c->motion.anchor.valueAt(local));
        mo["opacity"] = double(c->motion.opacity.valueAt(local));
        for (std::size_t i = 0; i < 4; ++i) mo[qd::ClipMotion::kCropNames[i]] = double(c->motion.crop[i].valueAt(local));
        mo["antiFlicker"] = double(c->motion.antiFlicker.valueAt(local));
        mo["blend"] = blendModeName(c->motion.blend);
        // Keyframe times (clip time, seconds) of each animated property: Effect Controls draws them.
        Json keys = Json::object();
        auto times = [](const auto& prop) {
            Json t = Json::array();
            for (const auto& k : prop.keyframes()) t.push(k.time.toDouble());
            return t;
        };
        keys["position"] = times(c->motion.position);
        keys["scale"] = times(c->motion.scale);
        keys["rotation"] = times(c->motion.rotation);
        keys["anchor"] = times(c->motion.anchor);
        keys["opacity"] = times(c->motion.opacity);
        for (std::size_t i = 0; i < 4; ++i) keys[qd::ClipMotion::kCropNames[i]] = times(c->motion.crop[i]);
        keys["antiFlicker"] = times(c->motion.antiFlicker);
        keys["volume"] = times(c->volumeDb);
        j["keyframes"] = std::move(keys);
        // Each keyframe's interpolation, in the same order (0 linear, 1 bezier, 4 hold, 5 ease in, 6 ease out).
        Json kinds = Json::object();
        kinds["position"] = keyframeKinds(c->motion.position);
        kinds["scale"] = keyframeKinds(c->motion.scale);
        kinds["rotation"] = keyframeKinds(c->motion.rotation);
        kinds["anchor"] = keyframeKinds(c->motion.anchor);
        kinds["opacity"] = keyframeKinds(c->motion.opacity);
        for (std::size_t i = 0; i < 4; ++i) kinds[qd::ClipMotion::kCropNames[i]] = keyframeKinds(c->motion.crop[i]);
        kinds["antiFlicker"] = keyframeKinds(c->motion.antiFlicker);
        kinds["volume"] = keyframeKinds(c->volumeDb);
        j["keyframeKinds"] = std::move(kinds);
        Json animated = Json::array();
        if (c->motion.position.isAnimated()) animated.push("position");
        if (c->motion.scale.isAnimated()) animated.push("scale");
        if (c->motion.rotation.isAnimated()) animated.push("rotation");
        if (c->motion.anchor.isAnimated()) animated.push("anchor");
        if (c->motion.opacity.isAnimated()) animated.push("opacity");
        for (std::size_t i = 0; i < 4; ++i)
            if (c->motion.crop[i].isAnimated()) animated.push(qd::ClipMotion::kCropNames[i]);
        if (c->volumeDb.isAnimated()) animated.push("volume");
        mo["animated"] = std::move(animated);
        j["motion"] = std::move(mo);
        j["volumeDb"] = double(c->volumeDb.valueAt(local));
        j["pan"] = double(c->pan);
        j["soundKind"] = c->soundKind;
        if (c->remix) j["remix"] = remixJson(*c->remix);
        if (!c->repairs.empty()) j["repairs"] = audio::repairsJson(c->repairs);
        j["channels"] = static_cast<int64_t>(c->channels);
        // The size a mask or a position on this clip is written in.
        int pw = s->width, ph = s->height;
        if (c->kind == Clip::Kind::Media)
            if (const auto mi = p->project->media.probe(c->mediaPath); mi && mi.value().hasVideo) pw = mi.value().width, ph = mi.value().height;
        j["pictureWidth"] = pw, j["pictureHeight"] = ph;
        auto nodeJson = [&](const NodePtr& e) {
            Json ej = Json::object();
            ej["id"] = Json(e->id()); ej["type"] = e->typeName();
            ej["name"] = e->typeName();
            ej["enabled"] = e->enabled();
            if (!e->name().empty()) ej["given"] = e->name();
            if (!e->masks().empty()) {
                Json list = Json::array();
                for (const auto& m : e->masks()) {
                    Json mj = m.toJson();
                    if (m.drawn()) mj["shapeNow"] = mask::shapeText(m.shape.valueAt(local)), mj["featherNow"] = double(m.feather.valueAt(local)), mj["expansionNow"] = double(m.expansion.valueAt(local));
                    mj["opacityNow"] = double(m.opacity.valueAt(local));
                    list.push(std::move(mj));
                }
                ej["masks"] = std::move(list);
            }
            for (const auto& en : NodeRegistry::instance().entries())
                if (en.type == e->typeName()) ej["name"] = en.displayName;
            Json ps = Json::array();
            for (const auto* setting : asDeclared(e->params())) {
                const auto& [key, prm] = *setting;
                Json pj = Json::object();
                pj["key"] = key; pj["label"] = prm.label.empty() ? key : prm.label;
                pj["min"] = prm.minValue; pj["max"] = prm.maxValue;
                if (!prm.unit.empty()) pj["unit"] = prm.unit;
                if (const Json* first = settingDefault(e->typeName(), key)) pj["default"] = *first;
                Json kt = Json::array();
                switch (prm.type) {
                case Param::Type::Vec2: {
                    pj["type"] = "vec2";
                    const Vec2 v = prm.v2.valueAt(local);
                    Json a = Json::array(); a.push(double(v.x)); a.push(double(v.y)); pj["value"] = std::move(a);
                    for (const auto& k : prm.v2.keyframes()) kt.push(k.time.toDouble());
                    pj["kinds"] = keyframeKinds(prm.v2);
                    break;
                }
                case Param::Type::Color: {
                    pj["type"] = "color";
                    if (prm.coded) pj["coded"] = true;
                    const Color cv = prm.c.valueAt(local);
                    Json a = Json::array(); a.push(double(cv.r)); a.push(double(cv.g)); a.push(double(cv.b)); a.push(double(cv.a));
                    pj["value"] = std::move(a);
                    for (const auto& k : prm.c.keyframes()) kt.push(k.time.toDouble());
                    pj["kinds"] = keyframeKinds(prm.c);
                    break;
                }
                case Param::Type::String: pj["type"] = "string"; pj["value"] = key == "analysis" && !prm.s.empty() ? std::string("yes") : prm.s; break;  // an analysis is long, and nobody reads it
                default: {
                    pj["type"] = prm.type == Param::Type::Choice ? "choice" : prm.type == Param::Type::Bool ? "bool" : "float";
                    pj["value"] = double(prm.f.valueAt(local));
                    for (const auto& k : prm.f.keyframes()) kt.push(k.time.toDouble());
                    pj["kinds"] = keyframeKinds(prm.f);
                    if (prm.type == Param::Type::Choice) {
                        Json ch = Json::array();
                        for (const auto& cname : prm.choices) ch.push(cname);
                        pj["choices"] = std::move(ch);
                    }
                }
                }
                pj["keyframes"] = std::move(kt);
                ps.push(std::move(pj));
            }
            ej["params"] = std::move(ps);
            return ej;
        };
        Json fx = Json::array();
        for (const auto& e : c->effects) fx.push(nodeJson(e));
        j["effects"] = std::move(fx);
        // A generator clip's nodes (a Text layer's text, font, fill...): Essential Graphics edits them.
        Json gen = Json::array();
        if (c->generator)
            for (const auto& [nid, n] : c->generator->nodes()) gen.push(nodeJson(n));
        j["generator"] = std::move(gen);
        // Clip audio effects (Essential Sound, Audio Clip Effect Editor): type and parameter values.
        Json afx = Json::array();
        for (const auto& e : c->audioEffects) afx.push(soundEffectJson(*e, local));
        j["audioEffects"] = std::move(afx);
        return result(j);
    }
    // History panel: the steps (oldest first) and how many are done; "history.goto" undoes / redoes to a step.
    if (m == "history.list" || m == "history.goto") {
        if (!needProject(m == "history.goto")) return error("permission denied");
        auto& h = p->editor->history();
        if (m == "history.goto") {
            const size_t target = size_t(std::max<int64_t>(0, a.at("done").asInt()));
            while (h.index() > target && h.undo()) {}
            while (h.index() < target && h.redo()) {}
        }
        Json j = Json::object();
        Json steps = Json::array();
        for (const auto& n : h.names()) steps.push(n);
        j["steps"] = std::move(steps);
        j["done"] = int64_t(h.index());
        return result(j);
    }
    if (m == "clip.addEffect") {
        if (!needProject(true)) return error("permission denied: project.write");
        qd_id id = qd_effect_add(p, a.at("sequence").asU64(), a.at("clip").asU64(), a.at("type").asString().c_str());
        if (!id) return error(qd_last_error());
        Json j = Json::object();
        j["effect"] = Json(id);
        return result(j);
    }
    if (m == "history.undo" || m == "history.redo") {
        if (!needProject(true)) return error("permission denied: project.write");
        int ok = m == "history.undo" ? qd_undo(p) : qd_redo(p);
        Json j = Json::object();
        j["ok"] = ok == 1;
        j["next"] = qd_undo_name(p);
        return result(j);
    }
    return error("unknown method '" + m + "'");
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

// ---------------------------------------------------------------- hub
const char* qd_hub_plan(const char* installed_json, const char* feed_json, const char* channel, const char* wanted_csv) {
    try {
    auto inst = Json::parse(installed_json ? installed_json : "[]");
    auto feed = Json::parse(feed_json ? feed_json : "");
    if (!inst || !feed) { g_error = "invalid JSON"; return nullptr; }
    auto rel = hub::parseFeed(feed.value());
    if (!rel) { g_error = rel.error().message; return nullptr; }
    std::vector<hub::Installed> installed;
    for (const auto& i : inst.value().asArray()) {
        auto v = hub::Version::parse(i.at("version").asString());
        if (v) installed.push_back({i.at("app").asString(), v.value()});
    }
    std::vector<std::string> wanted;
    std::string w = wanted_csv ? wanted_csv : "";
    for (size_t pos = 0; pos < w.size();) {
        size_t c = w.find(',', pos);
        if (c == std::string::npos) c = w.size();
        if (c > pos) wanted.push_back(w.substr(pos, c - pos));
        pos = c + 1;
    }
    auto plan = hub::planUpdates(installed, rel.value(), channel ? channel : "stable", hub::Version{0, 2, 0, ""}, wanted);
    g_scratch = hub::planToJson(plan).dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_sha256_file(const char* path, char out[65]) {
    try {
    auto r = hub::sha256File(path ? path : "");
    if (!r) return fail(r);
    std::memcpy(out, r.value().c_str(), 65);
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

} // extern "C"

// ---------------------------------------------------------------- disk render cache
int qd_render_cache_configure(const char* dir, double limit_gb, int enabled) {
    try {
    std::lock_guard lk(g_cacheMutex);
    const std::string d = dir && *dir ? std::string(dir) : RenderCache::defaultDirectory();
    const uint64_t limit = limit_gb > 0 ? uint64_t(limit_gb * double(1ull << 30)) : RenderCache::defaultLimit();
    g_renderCacheOn = enabled != 0;
    if (!g_renderCache || g_renderCache->directory() != d) g_renderCache = std::make_shared<RenderCache>(d, limit);
    else g_renderCache->setLimit(limit);
    g_renderCacheMade = true;
    for (qd_project* p : g_projects) {
        std::unique_lock guard(p->project->lock);
        p->project->renderCache = g_renderCacheOn ? g_renderCache : nullptr;
        p->renderer->cache().clear();
    }
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_render_cache_stats_json(void) {
    try {
    static thread_local std::string out;
    Json o = Json::object();
    std::lock_guard lk(g_cacheMutex);
    auto c = sharedRenderCache();
    o["enabled"] = g_renderCacheOn;
    if (g_renderCache) {
        const auto st = g_renderCache->stats();
        o["directory"] = g_renderCache->directory();
        o["frames"] = double(st.frames);
        o["bytes"] = double(st.bytes);
        o["limit"] = double(st.limit);
        o["hits"] = double(st.hits);
        o["misses"] = double(st.misses);
        o["writes"] = double(st.writes);
    }
    (void)c;
    out = o.dump();
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

void qd_render_cache_clear(void) {
    try {
    std::lock_guard lk(g_cacheMutex);
    if (g_renderCache) g_renderCache->clear();
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

const char* qd_render_bar_json(qd_project* p, qd_id seq, double from, double to) {
    try {
    static thread_local std::string out;
    Json arr = Json::array();
    if (auto s = seqOf(p, seq)) {
        const Time a = secs(std::max(0.0, from));
        const Time b = to > from ? secs(to) : s->duration();
        std::shared_lock pl(p->project->lock);
        for (const auto& seg : p->renderer->renderBar(*s, a, b)) {
            Json o = Json::object();
            o["start"] = seg.start.toDouble();
            o["end"] = seg.end.toDouble();
            o["state"] = renderStateName(seg.state);
            arr.push(std::move(o));
        }
    }
    out = arr.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_render_previews(qd_project* p, qd_id seq, double from, double to, int mode, qd_progress_fn progress, void* user) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return -1;
    if (!p->project->renderCache) { fail("the render cache is off (qd_render_cache_configure)"); return -1; }
    PreviewOptions po;
    po.includeYellow = mode != 1;
    po.everything = mode == 2;
    p->cancelPreviews = false;
    po.cancel = &p->cancelPreviews;
    if (progress) po.onProgress = [=](double v) { progress(v, user); };
    const Time a = secs(std::max(0.0, from));
    const Time b = to > from ? secs(to) : s->duration();
    auto r = renderPreviews(*p->project, *s, a, b, po);
    if (!r) { fail(r); return -1; }
    return int(r.value().rendered);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_render_previews_cancel(qd_project* p) {
    try {
    if (p) p->cancelPreviews = true;
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

int qd_render_audio(qd_project* p, qd_id seq, double from, double to, qd_progress_fn progress, void* user) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    std::shared_ptr<AudioPreview> preview;
    {
        std::unique_lock pl(p->project->lock);
        if (!p->project->audioPreview) {
            const std::string base = p->project->renderCache ? p->project->renderCache->directory() : RenderCache::defaultDirectory();
            p->project->audioPreview = std::make_shared<AudioPreview>(base + "/audio");
        }
        preview = p->project->audioPreview;
    }
    p->cancelPreviews = false;
    auto r = preview->render(*p->project, *s, secs(std::max(0.0, from)), to > from ? secs(to) : s->duration(),
                             progress ? std::function<void(double)>([=](double v) { progress(v, user); }) : std::function<void(double)>(),
                             &p->cancelPreviews);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_audio_rendered(qd_project* p, qd_id seq) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    std::shared_lock pl(p->project->lock);
    return p->project->audioPreview ? int(p->project->audioPreview->ready(*p->project, *s)) : 0;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_render_cache_delete(qd_project* p, qd_id seq, double from, double to) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !p->project->renderCache) return 0;
    const Time a = secs(std::max(0.0, from));
    const Time b = to > from ? secs(to) : s->duration();
    std::vector<uint64_t> sigs;
    {
        std::shared_lock pl(p->project->lock);
        sigs = p->renderer->frameSignatures(*s, a, b);
    }
    p->renderer->cache().clear();
    return int(p->project->renderCache->erase(sigs));
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

void qd_export_use_previews(qd_project* p, int on) {
    try {
    if (p) p->usePreviews = on != 0;
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

// ---------------------------------------------------------------- tracks and Premiere-style editing
namespace {
// A track's volume in dB or its balance, within what it can be.
float levelIn(bool pan, double v) { return float(pan ? std::clamp(v, -1.0, 1.0) : std::clamp(v, -96.0, 15.0)); }
}  // namespace

int qd_track_remove(qd_project* p, qd_id seq, qd_id track) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    // No lock here on purpose: removeTrack goes through the editor's undo stack, which takes the project lock itself,
    // and holding it here as well is a deadlock on the same thread ("Resource deadlock avoided"). Every other clip
    // and track mutator in this file is unlocked for the same reason.
    auto r = p->editor->removeTrack(*s, track);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_track_hold_level(qd_project* p, qd_id seq, qd_id track, const char* prop, double value, int hold) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !prop) return 0;
    std::unique_lock guard(p->project->lock);
    TrackPtr t = s->findStrip(track);
    if (!t) return fail("track not found");
    const std::string k = prop;
    if (k != "volume" && k != "pan") return fail("unknown track level: " + k);
    std::optional<float>& held = k == "pan" ? t->heldPan : t->heldVolumeDb;
    held = hold ? std::optional<float>(levelIn(k == "pan", value)) : std::nullopt;
    s->touch();
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_track_write_levels(qd_project* p, qd_id seq, qd_id track, const char* prop, double from, double to, const double* points, int count) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !prop) return 0;
    TrackPtr t = s->findStrip(track);
    if (!t) return fail("track not found");
    const std::string k = prop;
    if (k != "volume" && k != "pan") return fail("unknown track level: " + k);
    if (count < 0 || (count > 0 && !points) || !(to >= from)) return fail("no levels to write");
    std::vector<std::pair<double, double>> line;
    for (int i = 0; i < count; ++i)
        if (const double at = points[i * 2]; std::isfinite(at) && at >= from && at <= to && (line.empty() || at > line.back().first))
            line.push_back({at, levelIn(k == "pan", points[i * 2 + 1])});
    const auto kept = audio::thinned(line, k == "pan" ? 0.01 : 0.1);
    auto r = p->editor->editMixer(*s, count ? "Write Automation" : "Clear Keyframes", [&]() -> Result<void> {
        AnimatedProperty<float>& level = k == "pan" ? t->pan : t->volumeDb;
        // What was playing at the two ends stays what it was outside of them.
        const bool was = level.isAnimated();
        const Time a = secs(from), b = secs(to);
        const Time step = Rational(1, 100);
        const float before = level.valueAt(a - step), after = level.valueAt(b + step);
        const float still = level.valueAt(Time{});
        const std::vector<Keyframe<float>> all = level.keyframes();
        for (const auto& key : all)
            if (key.time >= a && key.time <= b) level.removeKeyframe(key.time);
        if (!kept.empty()) {
            if (a > step) level.setKeyframe(a - step, before);
            level.setKeyframe(b + step, after);
        }
        for (const auto& [at, v] : kept) level.setKeyframe(secs(at), float(v));
        if (was && !level.isAnimated()) level.set(still);
        return {};
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_submix_add(qd_project* p, qd_id seq, const char* name) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->addSubmix(*s, name ? name : "");
    return r ? r.value()->id : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

int qd_submix_remove(qd_project* p, qd_id seq, qd_id submix) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->removeSubmix(*s, submix);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_track_set_output(qd_project* p, qd_id seq, qd_id track, qd_id submix) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->routeStrip(*s, track, submix);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_track_set_send(qd_project* p, qd_id seq, qd_id track, int index, qd_id submix, double volume_db, double pan, int muted, int pre_fader) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (index < 0) return fail("send not found");
    auto r = p->editor->setSend(*s, track, std::size_t(index), {submix, levelIn(false, volume_db), levelIn(true, pan), muted != 0, pre_fader != 0});
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_mixer_json(qd_project* p, qd_id seq, double time) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return "[]";
    std::shared_lock guard(p->project->lock);
    const Time at = secs(std::max(0.0, time));
    Json out = Json::array();
    const auto strip = [&](const Track& t, const char* kind) {
        Json j = Json::object();
        j["id"] = Json(t.id);
        j["kind"] = kind;
        j["name"] = t.name;
        j["label"] = t.label;
        j["muted"] = t.muted;
        j["solo"] = t.solo;
        j["volumeDb"] = double(t.volumeAt(at));
        j["pan"] = double(t.panAt(at));
        j["stillVolumeDb"] = double(t.volumeDb.staticValue());
        j["stillPan"] = double(t.pan.staticValue());
        j["volumeAnimated"] = t.volumeDb.isAnimated();
        j["panAnimated"] = t.pan.isAnimated();
        j["automation"] = int64_t(t.automation);
        j["output"] = Json(t.output);
        Json sends = Json::array();
        for (const Send& one : t.sends) {
            Json sj = Json::object();
            sj["to"] = Json(one.to);
            sj["volumeDb"] = double(one.volumeDb);
            sj["pan"] = double(one.pan);
            sj["muted"] = one.muted;
            sj["preFader"] = one.preFader;
            sends.push(std::move(sj));
        }
        j["sends"] = std::move(sends);
        Json fx = Json::array();
        for (const auto& e : t.audioEffects) fx.push(soundEffectJson(*e, at));
        j["effects"] = std::move(fx);
        out.push(std::move(j));
    };
    for (const auto& t : s->audioTracks) strip(*t, "track");
    for (const auto& t : s->submixes) strip(*t, "submix");
    strip(*s->mix, "mix");
    p->scratch = out.dump(0);
    return p->scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return "[]"; } catch (...) { g_error = "unhandled exception"; return "[]"; }
}

int qd_track_set_level(qd_project* p, qd_id seq, qd_id track, const char* prop, double value) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !prop) return 0;
    TrackPtr t = s->findStrip(track);
    if (!t) return fail("track not found");
    const std::string k = prop;
    if (k != "volume" && k != "pan") return fail("unknown track level: " + k);
    const float v = levelIn(k == "pan", value);
    auto r = p->editor->editMixer(*s, k == "pan" ? "Track Balance" : "Track Volume", [&]() -> Result<void> {
        AnimatedProperty<float>& level = k == "pan" ? t->pan : t->volumeDb;
        // The still value moves with the keyframes: Off plays it, and it is what remains when they are cleared.
        if (level.isAnimated() && t->automation != Automation::Off) level.mapValues([by = v - level.staticValue(), pan = k == "pan"](float at) { return levelIn(pan, at + by); });
        else level.set(v);
        return {};
    });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_track_set(qd_project* p, qd_id seq, qd_id track, const char* prop, int value) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !prop) return 0;
    TrackPtr t = s->findStrip(track);
    if (!t) return fail("track not found");
    const std::string k = prop;
    if (k == "muted" || k == "solo" || k == "automation") {
        if (k == "automation" && (value < 0 || value > 4)) return fail("automation: 0 to 4");
        const char* label = k == "solo" ? "Solo Track" : k == "automation" ? "Automation Mode" : t->type == TrackType::Video ? "Track Output" : "Mute Track";
        auto r = p->editor->editMixer(*s, label, [&]() -> Result<void> {
            if (k == "muted") t->muted = value != 0;
            else if (k == "solo") t->solo = value != 0;
            else t->automation = static_cast<Automation>(value);
            return {};
        });
        return r ? 1 : fail(r);
    }
    std::unique_lock guard(p->project->lock);
    if (k == "locked") t->locked = value != 0;
    else if (k == "syncLocked") t->syncLocked = value != 0;
    else return fail("unknown track property: " + k);
    s->touch();
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_set_responsive(qd_project* p, qd_id seq, qd_id clip, double intro, double outro) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->modifyClip(*s, clip, "Responsive Design", [intro, outro](Clip& c) { c.intro = std::max(0.0, intro), c.outro = std::max(0.0, outro); });
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_psd_layers(const char* path, const char* dir) {
    try {
    static thread_local std::string out;
    out.clear();
    if (!path || !dir) return "";
    auto doc = psd::load(path);
    if (!doc) { fail(doc.error().message); return ""; }
    const psd::Document& d = doc.value();
    Json all = Json::array();
    int n = 0;
    for (const psd::Layer& l : d.layers) {
        if (l.group != psd::Layer::Group::None || l.isGroupMarker || l.pixels.empty()) continue;
        Image page(d.width, d.height);
        page.fill(Color(0, 0, 0, 0));
        for (int y = std::max(0, -l.top); y < l.pixels.height() && y + l.top < d.height; ++y)
            for (int x = std::max(0, -l.left); x < l.pixels.width() && x + l.left < d.width; ++x) {
                Color c = l.pixels.pixel(x, y);
                float k = l.fill;
                if (l.mask.present && l.mask.enabled) {
                    const int mx = x + l.left - l.mask.left, my = y + l.top - l.mask.top;
                    const bool in = mx >= 0 && my >= 0 && mx < l.mask.width && my < l.mask.height;
                    k *= float(in ? l.mask.grey[std::size_t(my) * std::size_t(l.mask.width) + std::size_t(mx)] : l.mask.outside) / 255.f;
                }
                page.setPixel(x + l.left, y + l.top, Color(c.r * k, c.g * k, c.b * k, c.a * k));
            }
        char number[16];
        std::snprintf(number, sizeof number, "%02d ", ++n);
        std::string name = l.name.empty() ? "Layer" : l.name, safe = name;
        for (char& c : safe)
            if (std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos || static_cast<unsigned char>(c) < 32) c = '_';
        const auto file = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(dir))) / std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>((number + safe + ".png").c_str())));
        const auto u8 = file.u8string();
        const std::string to(reinterpret_cast<const char*>(u8.data()), u8.size());
        if (auto w = writeImage(page, to); !w) { fail(w.error().message); return ""; }
        Json one = Json::object();
        one["name"] = name, one["file"] = to, one["opacity"] = double(l.opacity), one["blend"] = blendModeName(l.blend), one["visible"] = l.visible;
        all.push(std::move(one));
    }
    Json j = Json::object();
    j["width"] = d.width, j["height"] = d.height;
    j["layers"] = std::move(all);
    out = j.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { fail(e.what()); return ""; } catch (...) { fail("unhandled exception"); return ""; }
}

void qd_set_native_size(qd_project* p, int on) {
    if (p) p->editor->setNativeSize(on != 0);
}

void qd_set_ripple_markers(qd_project* p, int on) {
    if (p) p->editor->setRippleMarkers(on != 0);
}

void qd_set_linked_selection(qd_project* p, int on) {
    try {
    if (p) p->editor->setLinkedSelection(on != 0);
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

namespace {
int writeIds(const Result<std::vector<ClipPtr>>& r, qd_id* out, int max) {
    if (!r) { fail(r); return -1; }
    int n = 0;
    for (const auto& c : r.value()) {
        if (out && n < max) out[n] = c->id;
        ++n;
    }
    return n;
}
Editor::Edge edgeOf(int e) { return e == 0 ? Editor::Edge::In : Editor::Edge::Out; }
} // namespace

int qd_clip_add_media_linked(qd_project* p, qd_id seq, qd_id vt, qd_id at, const char* path, double start, double in,
                             double dur, qd_id* out, int max) {
    auto s = seqOf(p, seq);
    if (!s || !path) return -1;
    std::optional<Time> d;
    if (dur > 0) d = secs(dur);
    return writeIds(p->editor->addMediaClipLinked(*s, vt, at, path, secs(start), secs(in), d), out, max);
}

int qd_clips_link(qd_project* p, qd_id seq, const qd_id* clips, int n) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->linkClips(*s, idList(clips, n));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_unlink(qd_project* p, qd_id seq, const qd_id* clips, int n) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->unlinkClips(*s, idList(clips, n));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_ripple_trim(qd_project* p, qd_id seq, qd_id clip, int edge, double delta) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->rippleTrim(*s, clip, edgeOf(edge), secs(delta));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_roll(qd_project* p, qd_id seq, qd_id clip, int edge, double delta) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->rollEdit(*s, clip, edgeOf(edge), secs(delta));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_slip(qd_project* p, qd_id seq, qd_id clip, double delta) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->slipClip(*s, clip, secs(delta));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_slide(qd_project* p, qd_id seq, qd_id clip, double delta) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->slideClip(*s, clip, secs(delta));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_ripple_delete(qd_project* p, qd_id seq, const qd_id* clips, int n) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->rippleDelete(*s, idList(clips, n));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_track_close_gap(qd_project* p, qd_id seq, qd_id track, double at) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->closeGap(*s, track, secs(at));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_edit_insert(qd_project* p, qd_id seq, const char* path, double in, double out, double at, qd_id vt, qd_id atr,
                   qd_id* ids, int max) {
    auto s = seqOf(p, seq);
    if (!s || !path) return -1;
    return writeIds(p->editor->insertEdit(*s, {path, secs(in), secs(out)}, secs(at), vt, atr), ids, max);
}

int qd_edit_overwrite(qd_project* p, qd_id seq, const char* path, double in, double out, double at, qd_id vt, qd_id atr,
                      qd_id* ids, int max) {
    auto s = seqOf(p, seq);
    if (!s || !path) return -1;
    return writeIds(p->editor->overwriteEdit(*s, {path, secs(in), secs(out)}, secs(at), vt, atr), ids, max);
}

int qd_edit_nest(qd_project* p, qd_id seq, qd_id nested, double at, qd_id vt, qd_id atr, int insert, qd_id* ids, int max) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return -1;
    if (!nested) { fail("sequence not found"); return -1; }
    const Editor::EditSource src{{}, Time{}, Time{}, nested};
    return writeIds(insert ? p->editor->insertEdit(*s, src, secs(at), vt, atr) : p->editor->overwriteEdit(*s, src, secs(at), vt, atr), ids, max);
    } catch (const std::exception& e) { fail(e.what()); return -1; } catch (...) { fail("unhandled exception"); return -1; }
}

qd_id qd_sequence_duplicate(qd_project* p, qd_id seq, const char* name) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->duplicateSequence(*s, name ? name : "");
    return r ? r.value()->id : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sequence_rename(qd_project* p, qd_id seq, const char* name) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->renameSequence(*s, name ? name : "");
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sequence_remove(qd_project* p, qd_id seq) {
    try {
    if (!p) return fail("null project");
    auto r = p->editor->removeSequence(seq);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_edit_lift(qd_project* p, qd_id seq, double in, double out, const qd_id* tracks, int n) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->liftRange(*s, secs(in), secs(out), idList(tracks, n));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_sequence_pauses(qd_project* p, qd_id seq, double from, double to, double below, double shortest, double keep, double* in_out, int max,
                       qd_progress_fn progress, void* user) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return -1;
    p->cancelPreviews = false;
    constexpr int kRate = 16000, kBlock = 160;  // ten milliseconds
    double end = 0;
    {
        std::shared_lock pl(p->project->lock);
        end = s->duration().toDouble();
    }
    const double a = std::clamp(from, 0.0, end), b = to > a ? std::min(to, end) : end;
    const auto blocks = std::size_t((b - a) * kRate / kBlock);
    if (!blocks) { fail("there is nothing to listen to"); return -1; }
    std::vector<float> levels;
    levels.reserve(blocks);
    constexpr std::size_t kAtOnce = 1000;  // ten seconds, and the project is free between two of them
    while (levels.size() < blocks) {
        if (p->cancelPreviews) { fail("stopped"); return -1; }
        const std::size_t n = std::min(kAtOnce, blocks - levels.size());
        std::shared_lock pl(p->project->lock);
        auto buf = p->renderer->renderAudio(*s, secs(a) + Rational(std::int64_t(levels.size()) * kBlock, kRate), n * kBlock, AudioFormat{kRate, 1});
        if (!buf) { fail(buf); return -1; }
        const float* x = buf.value().data();
        for (std::size_t i = 0; i < n; ++i, x += kBlock) levels.push_back(std::sqrt(std::inner_product(x, x + kBlock, x, 0.0f) / float(kBlock)));
        if (progress) progress(double(levels.size()) / double(blocks), user);
    }
    PauseOptions options;
    if (below < 0) options.below = below;
    options.shortest = shortest;
    options.keep = keep;
    const auto found = pausesIn(levels, double(kBlock) / kRate, options);
    for (std::size_t i = 0; in_out && i < found.size() && i < std::size_t(std::max(0, max)); ++i) {
        in_out[2 * i] = a + found[i].first;
        in_out[2 * i + 1] = a + found[i].second;
    }
    return int(found.size());
    } catch (const std::exception& e) { fail(e.what()); return -1; } catch (...) { fail("unhandled exception"); return -1; }
}

int qd_edit_remove_ranges(qd_project* p, qd_id seq, const double* in_out, int count, int close) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return -1;
    if (!in_out || count < 0) { fail("no ranges"); return -1; }
    std::vector<std::pair<Time, Time>> ranges;
    for (int i = 0; i < count; ++i) {
        if (!std::isfinite(in_out[2 * i]) || !std::isfinite(in_out[2 * i + 1])) { fail("a range is not a time"); return -1; }
        ranges.emplace_back(secs(in_out[2 * i]), secs(in_out[2 * i + 1]));
    }
    auto r = p->editor->removeRanges(*s, std::move(ranges), close != 0);
    if (!r) { fail(r); return -1; }
    return r.value();
    } catch (const std::exception& e) { fail(e.what()); return -1; } catch (...) { fail("unhandled exception"); return -1; }
}

int qd_edit_extract(qd_project* p, qd_id seq, double in, double out, const qd_id* tracks, int n) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->extractRange(*s, secs(in), secs(out), idList(tracks, n));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

// ---------------------------------------------------------------- markers, attributes, replace, snap, match frame
namespace {
Json markerJson(const Marker& m) {
    Json o = Json::object();
    o["id"] = Json(m.id);
    o["time"] = m.time.toDouble();
    o["duration"] = m.duration.toDouble();
    o["name"] = m.name;
    o["comment"] = m.comment;
    o["color"] = m.color;
    o["type"] = markerTypeName(m.type);
    o["url"] = m.url;
    return o;
}
// Seconds in, the engine's marker out (through Marker::fromJson for the checks).
Result<Marker> markerFrom(const char* text) {
    if (!text) return makeError("no marker");
    auto j = Json::parse(text);
    if (!j || !j.value().isObject()) return makeError("marker JSON: " + (j ? std::string("not an object") : j.error().message));
    Json m = j.value();
    const Time t = secs(m.at("time").asNumber());
    const Time d = secs(m.at("duration").asNumber());
    Json e = Json::object();
    for (const auto& [k, v] : m.asObject())
        if (k != "time" && k != "duration") e[k] = v;
    auto r = Marker::fromJson(e);
    if (!r) return r.error();
    r.value().time = t;
    r.value().duration = d;
    return r;
}
} // namespace

qd_id qd_marker_add(qd_project* p, qd_id seq, qd_id clip, const char* json) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto m = markerFrom(json);
    if (!m) return fail(m);
    auto r = p->editor->addMarker(*s, clip, m.value());
    return r ? r.value() : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

int qd_marker_update(qd_project* p, qd_id seq, qd_id clip, const char* json) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto m = markerFrom(json);
    if (!m) return fail(m);
    auto r = p->editor->updateMarker(*s, clip, m.value());
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_marker_remove(qd_project* p, qd_id seq, qd_id clip, qd_id marker) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->removeMarker(*s, clip, marker);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_project_search_json(qd_project* p, const char* words) {
    try {
    static thread_local std::string out;
    if (!p) { fail("null project"); return "[]"; }
    std::vector<Found> found;
    {
        std::shared_lock pl(p->project->lock);
        found = searchProject(*p->project, words ? words : "");
    }
    Json arr = Json::array();
    for (const Found& f : found) {
        Json o = Json::object();
        o["kind"] = foundKindName(f.kind);
        o["item"] = std::to_string(f.item), o["sequence"] = std::to_string(f.sequence), o["clip"] = std::to_string(f.clip);
        o["sequenceName"] = f.sequenceName, o["name"] = f.name, o["where"] = f.where, o["time"] = f.time;
        arr.push(std::move(o));
    }
    out = arr.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { fail(e.what()); return "[]"; } catch (...) { fail("unhandled exception"); return "[]"; }
}

const char* qd_markers_json(qd_project* p, qd_id seq, qd_id clip) {
    try {
    static thread_local std::string out;
    Json arr = Json::array();
    if (auto s = seqOf(p, seq)) {
        std::shared_lock pl(p->project->lock);
        const std::vector<Marker>* list = &s->markers;
        if (clip) {
            auto c = s->findClip(clip).second;
            list = c ? &c->markers : nullptr;
        }
        if (list)
            for (const auto& m : *list) arr.push(markerJson(m));
    }
    out = arr.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_clips_paste_attributes(qd_project* p, qd_id seq, qd_id from, const qd_id* to, int n, unsigned what) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->pasteAttributes(*s, from, idList(to, n), what);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

const char* qd_clip_look_json(qd_project* p, qd_id seq, qd_id clip, qd_id effect, unsigned what) {
    try {
    static thread_local std::string out;
    out.clear();
    auto s = seqOf(p, seq);
    if (!s) return "";
    std::shared_lock pl(p->project->lock);
    const auto c = s->findClip(clip).second;
    if (!c) { fail("clip not found"); return ""; }
    Json j = c->toJson();
    Json one = Json::object();  // a clip of no media: its length, and what is asked for
    for (const char* key : {"name", "start", "duration"}) one[key] = j.at(key);
    one["kind"] = "generator";
    const auto idOf = [](const Json& e) { return e.at("id").isString() ? std::strtoull(e.at("id").asString().c_str(), nullptr, 10) : e.at("id").asU64(0); };
    const auto some = [&](const char* key, unsigned bit) {
        Json list = Json::array();
        if (j.at(key).isArray())
            for (const Json& e : j.at(key).asArray())
                if (effect ? idOf(e) == effect : (what & bit) != 0) list.push(e);
        one[key] = std::move(list);
    };
    some("effects", Editor::AttrEffects);
    some("audioEffects", Editor::AttrAudioEffects);
    if (!effect) {
        if (what & (Editor::AttrMotion | Editor::AttrOpacity)) one["motion"] = j.at("motion");
        if ((what & Editor::AttrTimeRemap) && j.contains("timeRemap")) one["timeRemap"] = j.at("timeRemap");
        if (what & Editor::AttrVolume) one["volumeDb"] = j.at("volumeDb"), one["pan"] = j.at("pan");
    }
    out = one.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { fail(e.what()); return ""; } catch (...) { fail("unhandled exception"); return ""; }
}

int qd_clips_apply_look(qd_project* p, qd_id seq, const char* json, const qd_id* to, int n, unsigned what) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !json) return 0;
    auto j = Json::parse(json);
    if (!j) return fail(j);
    auto r = p->editor->applyLook(*s, j.value(), idList(to, n), what);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clips_remove_attributes(qd_project* p, qd_id seq, const qd_id* clips, int n, unsigned what) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    auto r = p->editor->removeAttributes(*s, idList(clips, n), what);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_clip_replace_source(qd_project* p, qd_id seq, qd_id clip, const char* path, double in) {
    try {
    auto s = seqOf(p, seq);
    if (!s || !path) return 0;
    auto r = p->editor->replaceClipSource(*s, clip, path, secs(in));
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_media_relink(qd_project* p, const char* oldPath, const char* newPath) {
    try {
    if (!p || !oldPath || !newPath) return -1;
    auto r = p->editor->relinkMedia(oldPath, newPath);
    if (!r) { fail(r); return -1; }
    return int(r.value());
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_snap_moving(qd_project* p, qd_id seq, double t, double tolerance, double playhead, const qd_id* moving, int count, double* snapped) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    SnapOptions o;
    if (playhead >= 0) o.playhead = secs(playhead);
    for (int i = 0; moving && i < count; ++i) o.moving.insert(moving[i]);
    std::shared_lock pl(p->project->lock);
    auto r = snapTime(*s, secs(t), secs(tolerance), o);
    if (!r) return 0;
    if (snapped) *snapped = r->toDouble();
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_snap(qd_project* p, qd_id seq, double t, double tolerance, double playhead, qd_id exclude, double* snapped) {
    return qd_snap_moving(p, seq, t, tolerance, playhead, &exclude, 1, snapped);
}

const char* qd_match_frame_json(qd_project* p, qd_id seq, double t) {
    try {
    static thread_local std::string out;
    out = "null";
    if (auto s = seqOf(p, seq)) {
        std::shared_lock pl(p->project->lock);
        if (auto m = matchFrame(*s, secs(t))) {
            Json o = Json::object();
            o["track"] = Json(m->track);
            o["clip"] = Json(m->clip);
            o["path"] = m->path;
            o["sourceTime"] = m->sourceTime.toDouble();
            out = o.dump(0);
        }
    }
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_reverse_match_frame_json(qd_project* p, qd_id seq, const char* path, double sourceTime) {
    try {
    static thread_local std::string out;
    Json arr = Json::array();
    if (auto s = seqOf(p, seq); s && path) {
        std::shared_lock pl(p->project->lock);
        for (const auto& [clip, at] : reverseMatchFrame(*s, path, secs(sourceTime))) {
            Json o = Json::object();
            o["clip"] = Json(clip);
            o["time"] = at.toDouble();
            arr.push(std::move(o));
        }
    }
    out = arr.dump(0);
    return out.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_template_list_json(void) {
    try {
    Json arr = Json::array();
    for (const auto& t : builtinGraphicsTemplates()) arr.push(t.metadataJson());
    g_scratch = arr.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_template_get_json(const char* template_id) {
    try {
    if (!template_id || !*template_id) {
        fail("template_id is empty");
        return nullptr;
    }
    const auto* t = findBuiltinGraphicsTemplate(template_id);
    if (!t) {
        fail(std::string("unknown graphics template: ") + template_id);
        return nullptr;
    }
    g_scratch = t->toJson().dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_template_load_json(const char* path) {
    try {
    if (!path || !*path) {
        fail("template path is empty");
        return nullptr;
    }
    auto r = GraphicsTemplate::loadFromFile(path);
    if (!r) {
        fail(r);
        return nullptr;
    }
    g_scratch = r.value().toJson().dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_template_save(const char* template_json, const char* path) {
    try {
    if (!template_json || !path) return fail("template_json and path are required");
    auto j = Json::parse(template_json);
    if (!j) return fail(j);
    auto t = GraphicsTemplate::fromJson(j.value());
    if (!t) return fail(t);
    auto r = t.value().saveToFile(path);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_template_add_clip(qd_project* p, qd_id seq, qd_id track, const char* template_id_or_json,
                           const char* overrides_json, double start, double duration) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    Json ov = Json::object();
    if (overrides_json && *overrides_json) {
        auto parsed = Json::parse(overrides_json);
        if (!parsed) return fail(parsed);
        if (!parsed.value().isObject()) return fail("overrides_json must be a JSON object");
        ov = std::move(parsed.value());
    }
    auto r = p->editor->addTemplateClip(*s, track, template_id_or_json ? template_id_or_json : "", ov, secs(start),
                                        duration);
    return r ? r.value()->id : fail(r);
}

const char* qd_template_clip_slots_json(qd_project* p, qd_id seq, qd_id clip) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return nullptr;
    std::shared_lock pl(p->project->lock);
    Clip* c = clipOf(p, *s, clip);
    if (!c) return nullptr;
    if (!c->templateState.isObject()) {
        fail("clip is not a graphics template");
        return nullptr;
    }
    g_scratch = c->templateState.dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_template_clip_set_slots(qd_project* p, qd_id seq, qd_id clip, const char* overrides_json) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!overrides_json || !*overrides_json) return fail("overrides_json is empty");
    auto parsed = Json::parse(overrides_json);
    if (!parsed) return fail(parsed);
    if (!parsed.value().isObject()) return fail("overrides_json must be a JSON object");
    auto r = p->editor->updateTemplateClipSlots(*s, clip, parsed.value());
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

// ---------------------------------------------------------------- speech-to-text & subtitles
namespace {

SubtitleClipStyle parseSubtitleStyle(const char* options_json) {
    SubtitleClipStyle st;
    if (!options_json || !*options_json) return st;
    auto parsed = Json::parse(options_json);
    if (!parsed || !parsed.value().isObject()) return st;
    const Json& j = parsed.value();
    if (j.contains("font") && j.at("font").isString()) st.font = j.at("font").asString();
    if (j.contains("fontSize") && j.at("fontSize").isNumber()) st.fontSize = static_cast<float>(j.at("fontSize").asNumber());
    if (j.contains("maxCharsPerLine") && j.at("maxCharsPerLine").isNumber())
        st.maxCharsPerLine = static_cast<int>(j.at("maxCharsPerLine").asInt());
    if (j.contains("maxLines") && j.at("maxLines").isNumber()) st.maxLines = static_cast<int>(j.at("maxLines").asInt());
    if (j.contains("language") && j.at("language").isString()) st.language = j.at("language").asString();
    auto readColor = [&](const char* key, Color& dst) {
        if (!j.contains(key) || !j.at(key).isArray()) return;
        const auto& a = j.at(key).asArray();
        if (a.size() >= 3) {
            dst.r = static_cast<float>(a[0].asNumber());
            dst.g = static_cast<float>(a[1].asNumber());
            dst.b = static_cast<float>(a[2].asNumber());
            dst.a = a.size() >= 4 ? static_cast<float>(a[3].asNumber()) : 1.0f;
        }
    };
    readColor("textColor", st.textColor);
    readColor("bgColor", st.bgColor);
    return st;
}

} // namespace

const char* qd_transcribe_models_json(void) {
    try {
    g_scratch = whisperModelsJson().dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_transcribe_set_models_dir(const char* dir) {
    try {
    setWhisperModelsDirectory(dir ? dir : "");
    return 1;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_transcribe_download_model(const char* model_id, int user_consent, qd_progress_fn progress, void* user) {
    try {
    if (!model_id || !*model_id) return fail("model_id is empty");
    std::function<void(double)> cb;
    if (progress) cb = [=](double v) { progress(v, user); };
    auto r = ensureWhisperModel(model_id, user_consent != 0, cb);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_transcribe_start(qd_project* p, const char* options_json) {
    try {
    if (!options_json || !*options_json) return fail("options_json is empty");
    auto parsed = Json::parse(options_json);
    if (!parsed) return fail(parsed);
    if (!parsed.value().isObject()) return fail("options_json must be a JSON object");
    const Json& j = parsed.value();

    TranscribeOptions opts;
    if (j.contains("mediaPath") && j.at("mediaPath").isString()) opts.mediaPath = j.at("mediaPath").asString();
    if (j.contains("from") && j.at("from").isNumber()) opts.fromSec = j.at("from").asNumber();
    if (j.contains("to") && j.at("to").isNumber()) opts.toSec = j.at("to").asNumber();
    if (j.contains("language") && j.at("language").isString()) opts.language = j.at("language").asString();
    if (j.contains("model") && j.at("model").isString()) opts.modelId = j.at("model").asString();
    if (j.contains("modelPath") && j.at("modelPath").isString()) opts.modelPath = j.at("modelPath").asString();
    if (j.contains("expectedSha256") && j.at("expectedSha256").isString())
        opts.expectedSha256 = j.at("expectedSha256").asString();
    if (j.contains("allowDownload") && j.at("allowDownload").isBool()) opts.allowDownload = j.at("allowDownload").asBool();
    if (j.contains("useGpu") && j.at("useGpu").isBool()) opts.useGpu = j.at("useGpu").asBool();
    if (j.contains("translate") && j.at("translate").isBool()) opts.translateToEnglish = j.at("translate").asBool();
    if (j.contains("maxCharsPerLine") && j.at("maxCharsPerLine").isNumber())
        opts.maxCharsPerLine = static_cast<int>(j.at("maxCharsPerLine").asInt());
    if (j.contains("maxLines") && j.at("maxLines").isNumber()) opts.maxLines = static_cast<int>(j.at("maxLines").asInt());
    if (j.contains("rtlMarks") && j.at("rtlMarks").isBool()) opts.rtlMarks = j.at("rtlMarks").asBool();
    if (j.contains("threads") && j.at("threads").isNumber()) opts.threads = static_cast<int>(j.at("threads").asInt());

    if (opts.mediaPath.empty() && j.contains("sequence")) {
        const qd_id seqId = j.at("sequence").asU64();
        auto s = seqOf(p, seqId);
        if (!s) return 0;
        std::shared_lock pl(p->project->lock);
        const double dur = std::max(0.0, s->duration().toDouble());
        const double t0 = std::clamp(opts.fromSec, 0.0, dur);
        const double t1 = (opts.toSec > t0) ? std::min(opts.toSec, dur) : dur;
        const double span = t1 - t0;
        if (span <= 0.0) return fail("sequence has no audio duration in requested range");
        const size_t frames = static_cast<size_t>(std::ceil(span * 16000.0));
        auto buf = p->renderer->renderAudio(*s, secs(t0), frames, AudioFormat{16000, 1});
        if (!buf) return fail(buf);
        opts.pcm16k = std::move(buf.value().samples());
        opts.fromSec = t0;
    }

    auto r = globalTranscriber().start(std::move(opts));
    return r ? r.value() : fail(r);
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

const char* qd_transcribe_status_json(qd_id job_id) {
    try {
    auto r = globalTranscriber().status(job_id);
    if (!r) {
        fail(r);
        return nullptr;
    }
    g_scratch = r.value().toJson().dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

const char* qd_transcribe_result_srt(qd_id job_id) {
    try {
    auto r = globalTranscriber().resultSrt(job_id);
    if (!r) {
        fail(r);
        return nullptr;
    }
    g_scratch = r.value();
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

int qd_transcribe_cancel(qd_id job_id) {
    try {
    auto r = globalTranscriber().cancel(job_id);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_transcribe_wait(qd_id job_id, int timeout_ms) {
    try {
    auto r = globalTranscriber().wait(job_id, timeout_ms);
    if (!r) {
        fail(r);
        return -1;
    }
    return r.value() ? 1 : 0;
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

qd_id qd_subtitle_add_clip(qd_project* p, qd_id seq, qd_id track, const char* text, double start,
                           double duration, const char* options_json) {
    auto s = seqOf(p, seq);
    if (!s) return 0;
    if (!text || !*text) return fail("subtitle text is empty");
    const SubtitleClipStyle style = parseSubtitleStyle(options_json);
    auto r = addSubtitleClip(*p->editor, *s, track, text, secs(start), secs(duration), style);
    return r ? r.value()->id : fail(r);
}

int qd_transcribe_apply_to_timeline(qd_project* p, qd_id seq, qd_id track, qd_id job_id,
                                    const char* options_json) {
    auto s = seqOf(p, seq);
    if (!s) return -1;
    auto st = globalTranscriber().status(job_id);
    if (!st) {
        fail(st);
        return -1;
    }
    if (st.value().state != TranscribeState::Done) {
        fail("transcription job is not finished");
        return -1;
    }
    const SubtitleClipStyle style = parseSubtitleStyle(options_json);
    auto r = applySubtitlesToTimeline(*p->editor, *s, track, st.value().segments, style);
    if (!r) {
        fail(r);
        return -1;
    }
    return static_cast<int>(r.value().size());
}

int qd_captions_import(qd_project* p, qd_id seq, qd_id track, const char* srt_path, const char* options_json) {
    try {
    auto s = seqOf(p, seq);
    if (!s) return -1;
    if (!srt_path || !*srt_path) { fail("no caption file"); return -1; }
    const std::string path = srt_path;
    const std::filesystem::path file(std::u8string(path.begin(), path.end()));
    std::error_code ec;
    const auto bytes = std::filesystem::file_size(file, ec);
    if (ec) { fail("the caption file cannot be read"); return -1; }
    if (bytes > 16u << 20) { fail("this is too large to be a caption file"); return -1; }
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto segments = parseSrt(text);
    if (!segments) { fail(segments); return -1; }
    if (segments.value().empty()) { fail("there are no captions in this file"); return -1; }
    auto r = applySubtitlesToTimeline(*p->editor, *s, track, segments.value(), parseSubtitleStyle(options_json));
    if (!r) { fail(r); return -1; }
    return static_cast<int>(r.value().size());
    } catch (const std::exception& e) { fail(e.what()); return -1; } catch (...) { fail("unhandled exception"); return -1; }
}

// ---------------------------------------------------------------- audio capture
struct qd_audio_capture {
    AudioCapture impl;
};

const char* qd_audio_capture_devices_json(void) {
    try {
    g_scratch = audioCaptureDevicesJson().dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}

qd_audio_capture* qd_audio_capture_create(void) {
    try {
    return new qd_audio_capture();
    } catch (const std::exception& e) { g_error = e.what(); return nullptr; } catch (...) { g_error = "unhandled exception"; return nullptr; }
}

void qd_audio_capture_free(qd_audio_capture* cap) {
    try {
    delete cap;
    } catch (const std::exception& e) { g_error = e.what(); } catch (...) { g_error = "unhandled exception"; }
}

int qd_audio_capture_set_device(qd_audio_capture* cap, const char* device_id) {
    try {
    if (!cap) return fail("audio capture handle is null");
    auto r = cap->impl.setDevice(device_id ? device_id : "");
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_audio_capture_start(qd_audio_capture* cap, const char* wav_path, int sample_rate, int channels) {
    try {
    if (!cap) return fail("audio capture handle is null");
    CaptureConfig cfg;
    cfg.outputWavPath = wav_path ? wav_path : "";
    cfg.sampleRate = sample_rate > 0 ? sample_rate : 48000;
    cfg.channels = channels > 0 ? channels : 1;
    auto r = cap->impl.start(cfg);
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

int qd_audio_capture_stop(qd_audio_capture* cap) {
    try {
    if (!cap) return fail("audio capture handle is null");
    auto r = cap->impl.stop();
    return r ? 1 : fail(r);
    } catch (const std::exception& e) { return fail(e.what()); } catch (...) { return fail("unhandled exception"); }
}

double qd_audio_capture_level(qd_audio_capture* cap) {
    try {
    if (!cap) return 0.0;
    return static_cast<double>(cap->impl.peakLevel());
    } catch (const std::exception& e) { g_error = e.what(); return 0; } catch (...) { g_error = "unhandled exception"; return 0; }
}

const char* qd_audio_capture_status_json(qd_audio_capture* cap) {
    try {
    if (!cap) {
        fail("audio capture handle is null");
        return nullptr;
    }
    g_scratch = cap->impl.statusJson().dump(0);
    return g_scratch.c_str();
    } catch (const std::exception& e) { g_error = e.what(); return ""; } catch (...) { g_error = "unhandled exception"; return ""; }
}


