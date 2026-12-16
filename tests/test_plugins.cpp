// Third-party plugins (stage 7 of the qassimz-core merge): qcore's sample plugins become effect nodes, broken
// plugins are refused before their code runs, a failing render passes the picture through, and Adobe effect
// modules are only ever described.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

#include "qassimz/draft.h"
#include "qd/core/Json.h"
#include "qd/graph/Node.h"
#include "qd/plugins/Plugins.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

void scanSamples() {
    const auto r = plugins::scan(QD_TEST_PLUGIN_DIR);
    if (!r) std::printf("  scan: %s\n", r.error().message.c_str());
    PCHECK(r.ok());
}

const plugins::PluginInfo* findLoaded(const std::vector<plugins::PluginInfo>& all, const std::string& pathPart) {
    for (const auto& p : all)
        if (p.path.find(pathPart) != std::string::npos) return &p;
    return nullptr;
}

ImagePtr render(Node& n, const Image& in) {
    RenderContext ctx;
    ctx.width = in.width();
    ctx.height = in.height();
    const ConstImagePtr input = std::make_shared<const Image>(in);
    return n.process(ctx, std::span<const ConstImagePtr>(&input, 1));
}

} // namespace

PTEST(plugins_load_effects_and_refuse_broken_files) {
    scanSamples();
    const auto all = plugins::loaded();
    const auto* exposure = findLoaded(all, "sample-exposure");
    PCHECK(exposure != nullptr);
    if (!exposure) return;
    PCHECK(exposure->id == "sample.exposure" && exposure->nodeType == "plugin.sample.exposure");
    PCHECK(exposure->fileHash.size() == 64);
    PCHECK(exposure->parameters.size() == 1 && exposure->parameters[0] == "Stops (stops)");
    // Every broken variant except the one that only fails at render time is refused, and none registers a node.
    const auto refused = plugins::refusals();
    for (const char* variant : {"no_metadata", "abi2", "small_struct", "empty_id", "no_class", "missing_entry"}) {
        bool found = false;
        for (const auto& r : refused) found = found || r.path.find(std::string("bad-") + variant) != std::string::npos;
        if (!found) std::printf("  not refused: %s\n", variant);
        PCHECK(found);
        PCHECK(findLoaded(all, std::string("bad-") + variant) == nullptr);
    }
    // A second scan of the same folder changes nothing.
    scanSamples();
    PCHECK(plugins::loaded().size() == all.size() && plugins::refusals().size() == refused.size());
    // The C API is the shipped DLL with its own engine instance: it scans for itself.
    PCHECK(qd_plugins_scan(QD_TEST_PLUGIN_DIR) == 1);
    auto status = Json::parse(qd_plugins_status_json());
    PCHECK(status.ok() && status.value().at("plugins").size() == all.size() &&
           status.value().at("refused").size() == refused.size());
}

PTEST(plugin_effect_node_renders_through_the_plugin) {
    scanSamples();
    NodePtr n = NodeRegistry::instance().create("plugin.sample.exposure");
    PCHECK(n != nullptr);
    if (!n) return;
    n->setFloat("p1", 1.0f);  // +1 stop = twice the linear light
    Image in(8, 4, Color(0.2f, 0.1f, 0.05f, 1.0f));
    in.setPixel(0, 0, Color(0.1f, 0.1f, 0.1f, 0.5f));  // premultiplied half-transparent pixel
    ImagePtr out = render(*n, in);
    PCHECK(out && out->width() == 8 && out->height() == 4);
    if (!out) return;
    const Color c = out->pixel(3, 2);
    PCHECK(std::fabs(c.r - 0.4f) < 2e-3f && std::fabs(c.g - 0.2f) < 2e-3f && std::fabs(c.b - 0.1f) < 2e-3f);
    PCHECK(std::fabs(c.a - 1.0f) < 1e-4f);
    const Color h = out->pixel(0, 0);
    PCHECK(std::fabs(h.a - 0.5f) < 1e-3f && std::fabs(h.r - 0.2f) < 2e-3f);
    // Parameters are ordinary node parameters: they save and load with the project.
    auto copy = NodeRegistry::instance().create("plugin.sample.exposure");
    copy->paramsFromJson(n->toJson());
    PCHECK(std::fabs(copy->getFloat("p1", Time{}) - 1.0f) < 1e-6f);
}

PTEST(plugin_render_failure_passes_the_picture_through) {
    scanSamples();
    const auto all = plugins::loaded();
    const auto* bad = findLoaded(all, "bad-error_render");
    PCHECK(bad != nullptr && !bad->nodeType.empty());
    if (!bad || bad->nodeType.empty()) return;
    NodePtr n = NodeRegistry::instance().create(bad->nodeType);
    PCHECK(n != nullptr);
    if (!n) return;
    Image in(4, 4, Color(0.3f, 0.6f, 0.9f, 1.0f));
    ImagePtr out = render(*n, in);
    PCHECK(out && out->pixel(2, 2).g == in.pixel(2, 2).g);
}

PTEST(adobe_effect_modules_are_described_not_loaded) {
    const fs::path f = fs::temp_directory_path() / "qd_not_an_effect.aex";
    std::ofstream(f) << "not a PE file";
    const auto u = f.u8string();
    const std::string path(u.begin(), u.end());
    PCHECK(!plugins::describeAdobeEffect(path).ok());
    PCHECK(qd_adobe_effect_json(path.c_str()) == nullptr);
}
