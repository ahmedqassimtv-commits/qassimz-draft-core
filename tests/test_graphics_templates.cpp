// Graphics Templates (Essential Graphics) tests:
// 10 Arabic/RTL-ready built-ins, JSON + assets format, editable slots, SDK qd_template_* lifecycle,
// save/load persistence, undo/redo, and CPU == GPU render parity.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "qassimz/draft.h"
#include "qd/core/Json.h"
#include "qd/gpu/Gpu.h"
#include "qd/image/ImageOps.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"
#include "qd/text/GraphicsTemplate.h"

using namespace qd;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define TPLTEST(name) \
    static void name(); \
    static int reg_##name = (qdTestRegister(#name, name), 0); \
    static void name()
#define TPLCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

Time sec(double s) { return Time(static_cast<int64_t>(std::llround(s * 1000000.0)), 1000000); }

float imageEnergy(const Image& img) {
    double sum = 0.0;
    const float* p = img.data();
    const size_t n = img.pixelCount();
    for (size_t i = 0; i < n; ++i, p += 4) {
        sum += std::abs(p[0]) + std::abs(p[1]) + std::abs(p[2]) + std::abs(p[3]);
    }
    return n ? static_cast<float>(sum / static_cast<double>(n * 4)) : 0.0f;
}

} // namespace

TPLTEST(graphics_templates_catalog_has_ten_rtl_templates) {
    const auto& list = builtinGraphicsTemplates();
    TPLCHECK(list.size() == 10);

    std::set<std::string> ids;
    for (const auto& t : list) {
        TPLCHECK(!t.id.empty());
        TPLCHECK(!t.name.empty());
        TPLCHECK(!t.nameAr.empty());
        TPLCHECK(t.rtlReady);
        TPLCHECK(t.defaultDuration > 0.5);
        TPLCHECK(!t.slots.empty());
        TPLCHECK(ids.insert(t.id).second);

        auto rt = GraphicsTemplate::fromJson(t.toJson());
        TPLCHECK(static_cast<bool>(rt));
        if (rt) {
            TPLCHECK(rt.value().id == t.id);
            TPLCHECK(rt.value().slots.size() == t.slots.size());
        }
    }

    TPLCHECK(findBuiltinGraphicsTemplate("builtin.lower_third") != nullptr);
    TPLCHECK(findBuiltinGraphicsTemplate("builtin.main_title") != nullptr);
    TPLCHECK(findBuiltinGraphicsTemplate("builtin.end_credits") != nullptr);
    TPLCHECK(findBuiltinGraphicsTemplate("builtin.caption") != nullptr);
    TPLCHECK(findBuiltinGraphicsTemplate("builtin.intro_opener") != nullptr);
    TPLCHECK(findBuiltinGraphicsTemplate("builtin.does_not_exist") == nullptr);
}

TPLTEST(graphics_templates_slots_override_and_duration_scaling) {
    const auto* tpl = findBuiltinGraphicsTemplate("builtin.lower_third");
    TPLCHECK(tpl != nullptr);
    if (!tpl) return;

    auto instDefault = tpl->instantiate(Json::object(), 0.0, 640, 360);
    TPLCHECK(static_cast<bool>(instDefault));
    if (!instDefault) return;

    Json ov = Json::object();
    ov["title"] = "مرحباً بكم في FilmDraft Pro";
    ov["subtitle"] = "اختبار العربية 2027 — RTL";
    ov["accent_color"] = Json(Json::Array{0.1, 0.9, 0.25, 1.0});
    ov["direction"] = "Right-to-Left";
    ov["duration"] = 10.0; // 2x default (5.0s)

    auto instEdited = tpl->instantiate(ov, 0.0, 640, 360);
    TPLCHECK(static_cast<bool>(instEdited));
    if (!instEdited) return;
    TPLCHECK(std::abs(instEdited.value().duration - 10.0) < 1e-6);

    // Check keyframe timing scaled from 5s -> 10s (fade-out starts near 9.1s instead of 4.55s).
    NodePtr slideNode;
    for (const auto& [id, n] : instEdited.value().graph->nodes()) {
        if (n->name() == "slide_xf") slideNode = n;
    }
    TPLCHECK(slideNode != nullptr);
    if (slideNode) {
        const auto& ks = slideNode->param("opacity").f.keyframes();
        TPLCHECK(ks.size() >= 4);
        if (ks.size() >= 4) {
            TPLCHECK(std::abs(ks.back().time.toDouble() - 10.0) < 1e-3);
        }
    }

    // Rendered frames must visibly differ after editing text and accent color.
    RenderContext ctx;
    ctx.width = 640;
    ctx.height = 360;
    ctx.quality = 1.0f;
    ctx.time = sec(2.0);
    auto imgDef = instDefault.value().graph->evaluate(ctx);
    auto imgEd = instEdited.value().graph->evaluate(ctx);
    TPLCHECK(imgDef != nullptr && imgEd != nullptr);
    if (imgDef && imgEd) {
        TPLCHECK(imageEnergy(*imgDef) > 0.005f);
        TPLCHECK(imageEnergy(*imgEd) > 0.005f);
        TPLCHECK(ops::meanAbsDiff(*imgDef, *imgEd) > 0.001f);
    }

    // In-place slot editing rejects unknown slot ids without corrupting state.
    Json bad = Json::object();
    bad["nonexistent_slot"] = "x";
    auto badRes = applyTemplateSlots(*instEdited.value().graph, instEdited.value().state, bad);
    TPLCHECK(!badRes);
}

TPLTEST(graphics_templates_custom_json_save_load_and_asset_safety) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "qd_test_templates_304";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "assets", ec);

    const char* raw = qd_template_get_json("builtin.caption");
    TPLCHECK(raw != nullptr);
    if (!raw) return;

    auto parsed = Json::parse(raw);
    TPLCHECK(static_cast<bool>(parsed));
    if (!parsed) return;

    // Add a safe relative asset and save via SDK.
    Json doc = parsed.value();
    doc["id"] = "custom.arabic_sub";
    Json asset = Json::object();
    asset["id"] = "badge";
    asset["kind"] = "image";
    asset["path"] = "assets/logo.png";
    doc["assets"] = Json(Json::Array{asset});

    const fs::path tplPath = dir / "arabic_sub.qdtemplate.json";
    TPLCHECK(qd_template_save(doc.dump(2).c_str(), tplPath.string().c_str()) == 1);

    const char* loadedStr = qd_template_load_json(tplPath.string().c_str());
    TPLCHECK(loadedStr != nullptr);
    if (loadedStr) {
        auto loaded = Json::parse(loadedStr);
        TPLCHECK(static_cast<bool>(loaded));
        if (loaded) {
            TPLCHECK(loaded.value().at("id").asString() == "custom.arabic_sub");
            const auto& assets = loaded.value().at("assets").asArray();
            TPLCHECK(assets.size() == 1);
            if (!assets.empty()) {
                fs::path expected = (dir / "assets" / "logo.png").lexically_normal();
                TPLCHECK(assets[0].at("path").asString() == expected.string());
            }
        }
    }

    // Path traversal in a template asset must be refused.
    Json evil = doc;
    Json badAsset = Json::object();
    badAsset["id"] = "escape";
    badAsset["kind"] = "image";
    badAsset["path"] = "../../etc/passwd";
    evil["assets"] = Json(Json::Array{badAsset});
    auto evilRes = GraphicsTemplate::fromJson(evil, dir.string());
    TPLCHECK(!evilRes);

    fs::remove_all(dir, ec);
}

TPLTEST(graphics_templates_sdk_clip_lifecycle_undo_and_save_reload) {
    namespace fs = std::filesystem;
    const char* listStr = qd_template_list_json();
    TPLCHECK(listStr != nullptr);
    if (listStr) {
        auto listJson = Json::parse(listStr);
        TPLCHECK(static_cast<bool>(listJson) && listJson.value().isArray());
        if (listJson) TPLCHECK(listJson.value().asArray().size() == 10);
    }

    qd_project* p = qd_project_new("Template Test");
    TPLCHECK(p != nullptr);
    if (!p) return;

    qd_id seq = qd_sequence_add(p, "Main", 640, 360, 25, 1);
    qd_id v1 = qd_track_add(p, seq, QD_TRACK_VIDEO);
    TPLCHECK(seq != 0 && v1 != 0);

    const char* initOv = R"({"title":"بداية العرض","accent_color":"#18C26A"})";
    qd_id clip = qd_template_add_clip(p, seq, v1, "builtin.main_title", initOv, 0.0, 4.0);
    TPLCHECK(clip != 0);
    TPLCHECK(std::abs(qd_sequence_duration(p, seq) - 4.0) < 1e-6);

    const char* slotsBefore = qd_template_clip_slots_json(p, seq, clip);
    TPLCHECK(slotsBefore != nullptr);
    if (slotsBefore) {
        auto sj = Json::parse(slotsBefore);
        TPLCHECK(static_cast<bool>(sj));
        if (sj) {
            TPLCHECK(sj.value().at("id").asString() == "builtin.main_title");
            TPLCHECK(sj.value().at("values").at("title").asString() == "بداية العرض");
        }
    }

    // Render before edit
    std::vector<uint8_t> frameBefore(640 * 360 * 4, 0);
    int outW = 0, outH = 0;
    TPLCHECK(qd_render_frame(p, seq, 1.5, 1.0f, frameBefore.data(), 640 * 4, &outW, &outH) == 1);
    TPLCHECK(outW == 640 && outH == 360);

    // Edit slots (text + duration) via SDK
    TPLCHECK(qd_template_clip_set_slots(p, seq, clip, R"({"title":"عنوان معدل بالعربية","duration":6.0})") == 1);
    TPLCHECK(std::abs(qd_sequence_duration(p, seq) - 6.0) < 1e-6);

    const char* slotsAfter = qd_template_clip_slots_json(p, seq, clip);
    TPLCHECK(slotsAfter != nullptr);
    if (slotsAfter) {
        auto sj = Json::parse(slotsAfter);
        TPLCHECK(static_cast<bool>(sj));
        if (sj) TPLCHECK(sj.value().at("values").at("title").asString() == "عنوان معدل بالعربية");
    }

    std::vector<uint8_t> frameAfter(640 * 360 * 4, 0);
    TPLCHECK(qd_render_frame(p, seq, 1.5, 1.0f, frameAfter.data(), 640 * 4, &outW, &outH) == 1);
    TPLCHECK(frameBefore != frameAfter);

    // Undo restores previous title and 4.0s duration; Redo brings back 6.0s.
    TPLCHECK(qd_undo(p) == 1);
    TPLCHECK(std::abs(qd_sequence_duration(p, seq) - 4.0) < 1e-6);
    if (const char* sUndo = qd_template_clip_slots_json(p, seq, clip)) {
        auto sj = Json::parse(sUndo);
        TPLCHECK(static_cast<bool>(sj) && sj.value().at("values").at("title").asString() == "بداية العرض");
    }
    TPLCHECK(qd_redo(p) == 1);
    TPLCHECK(std::abs(qd_sequence_duration(p, seq) - 6.0) < 1e-6);

    // Save project and reopen: editable slots must survive untouched.
    const fs::path projPath = fs::temp_directory_path() / "qd_test_template_proj_304.qdmovie";
    std::error_code ec;
    fs::remove(projPath, ec);
    TPLCHECK(qd_project_save(p, projPath.string().c_str(), QD_DOC_MOVIE, 0) == 1);
    qd_project_free(p);

    qd_project* p2 = qd_project_open(projPath.string().c_str());
    TPLCHECK(p2 != nullptr);
    if (p2) {
        qd_id seq2 = qd_sequence_at(p2, 0);
        const char* reloaded = qd_template_clip_slots_json(p2, seq2, clip);
        TPLCHECK(reloaded != nullptr);
        if (reloaded) {
            auto sj = Json::parse(reloaded);
            TPLCHECK(static_cast<bool>(sj));
            if (sj) {
                TPLCHECK(sj.value().at("id").asString() == "builtin.main_title");
                TPLCHECK(sj.value().at("values").at("title").asString() == "عنوان معدل بالعربية");
            }
        }
        // Still editable after reload!
        TPLCHECK(qd_template_clip_set_slots(p2, seq2, clip, R"({"title":"بعد إعادة الفتح"})") == 1);
        qd_project_free(p2);
    }
    fs::remove(projPath, ec);
}

TPLTEST(graphics_templates_cpu_equals_gpu_for_all_ten) {
    auto dev = gpu::defaultDevice();
    if (!dev) {
        std::printf("  (no GPU/driver available - CPU-only render check)\n");
    }

    const auto& list = builtinGraphicsTemplates();
    TPLCHECK(list.size() == 10);

    for (const auto& t : list) {
        auto proj = std::make_shared<Project>();
        Editor ed(proj);
        auto seq = proj->addSequence("Seq", 640, 360, FrameRate{Rational{25, 1}});
        auto v1 = ed.addTrack(*seq, TrackType::Video, "V1");
        TPLCHECK(static_cast<bool>(v1));
        if (!v1) continue;

        auto clipR = ed.addTemplateClip(*seq, v1.value()->id, t.id, Json::object(), Time{0}, 0.0);
        TPLCHECK(static_cast<bool>(clipR));
        if (!clipR) continue;

        Renderer ren(*proj);
        const Time mid = sec(t.defaultDuration * 0.5);

        RenderSettings cpuSet;
        cpuSet.quality = 0.5f; // 320x180 for crisp & fast parity check across all 10 templates
        cpuSet.backend = RenderBackend::Cpu;
        auto cpuFrame = ren.renderFrame(*seq, mid, cpuSet);
        TPLCHECK(static_cast<bool>(cpuFrame) && cpuFrame.value() != nullptr);
        if (!cpuFrame || !cpuFrame.value()) continue;
        TPLCHECK(imageEnergy(*cpuFrame.value()) > 0.002f);

        if (dev) {
            RenderSettings gpuSet = cpuSet;
            gpuSet.backend = RenderBackend::Gpu;
            auto gpuFrame = ren.renderFrame(*seq, mid, gpuSet);
            TPLCHECK(static_cast<bool>(gpuFrame) && gpuFrame.value() != nullptr);
            if (gpuFrame && gpuFrame.value()) {
                float diff = ops::meanAbsDiff(*cpuFrame.value(), *gpuFrame.value());
                if (diff > 2e-3f) {
                    std::printf("  template %s CPU vs GPU meanAbsDiff=%g\n", t.id.c_str(), diff);
                }
                TPLCHECK(diff < 2e-3f);
            }

            // Also test direct NodeGraph::evaluate vs NodeGraph::evaluateGpu parity on the clip's graph.
            RenderContext ctx;
            ctx.width = 640;
            ctx.height = 360;
            ctx.quality = 0.5f;
            ctx.time = mid;
            auto gCpu = clipR.value()->generator->evaluate(ctx);
            auto gGpuTex = clipR.value()->generator->evaluateGpu(*dev, ctx);
            TPLCHECK(gCpu != nullptr && gGpuTex != nullptr);
            if (gCpu && gGpuTex) {
                float gdiff = ops::meanAbsDiff(*gCpu, dev->download(*gGpuTex));
                if (gdiff > 2e-3f) {
                    std::printf("  template %s graph CPU vs GPU meanAbsDiff=%g\n", t.id.c_str(), gdiff);
                }
                TPLCHECK(gdiff < 2e-3f);
            }
        }
    }
}
