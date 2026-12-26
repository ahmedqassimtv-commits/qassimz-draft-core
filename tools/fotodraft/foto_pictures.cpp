// foto-ui-pictures: FotoDraft's interface drawn into a picture on a developer's Linux machine.
//
//   foto-ui-pictures <out.png> <width> <height> <scale> <steps.json> [scene]
//
// The steps are those of foto::Editor::script. With a scene, the file holds many step lists by name, as
// apps/fotodraft-2027/pictures.json does; {photo} and {out} in it become a sample photo and the picture's folder.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

#include "Canvas_pictures.h"
#include "Editor.h"
#include "qd/core/Json.h"

namespace {
struct Host final : foto::Host {
    std::string openFolder() override { const char* f = std::getenv("QD_PLUGIN_FOLDER"); return f ? f : ""; }
    std::optional<foto::Pixels> clip;
    void invalidate() override {}
    void setCursor(foto::Cursor) override {}
    void capture(bool) override {}
    void setTitle(const std::string&) override {}
    std::string openFile() override { return {}; }
    std::string saveFile(const std::string&, const std::string&) override { return {}; }
    int ask(const std::string&, const std::vector<std::string>&) override { return 1; }
    void setClipboard(const foto::Pixels& p) override { clip = p; }
    std::optional<foto::Pixels> clipboard() override { return clip; }
    void quit() override {}
};

void put(std::string& text, const std::string& name, const std::string& value) {
    for (std::size_t at = 0; (at = text.find(name, at)) != std::string::npos; at += value.size()) text.replace(at, name.size(), value);
}
int stop(const std::string& why) {
    std::fprintf(stderr, "%s\n", why.c_str());
    return 1;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 6) return stop("foto-ui-pictures <out.png> <width> <height> <scale> <steps.json> [scene]");
    const std::string root = QD_SOURCE_DIR, app = root + "/apps/fotodraft-2027/", fonts = QD_DRAFTUI_FONTS;
    const std::filesystem::path out = std::filesystem::absolute(argv[1]);
    const float scale = std::strtof(argv[4], nullptr);
    const int width = std::atoi(argv[2]), height = std::atoi(argv[3]);
    if (width < 100 || height < 100 || !(scale > 0)) return stop("the size or the scale is not one a window can have");

    std::ifstream file(argv[5], std::ios::binary);
    std::stringstream read;
    read << file.rdbuf();
    std::string text = read.str();
    put(text, "{photo}", root + "/design/effectdraft-suite-2027/assets/photos/felucca.jpg");
    put(text, "{photos}", root + "/design/effectdraft-suite-2027/assets/photos");
    put(text, "{out}", out.parent_path().string());
    const auto json = qd::Json::parse(text);
    if (!json) return stop("the steps are not JSON");
    const qd::Json steps = argc > 6 ? json.value().at(argv[6]) : json.value();
    if (!steps.isArray()) return stop("there are no steps of that name");

    // Settings of its own, thrown away after, so that the home screen has files to show.
    const std::filesystem::path kept = std::filesystem::temp_directory_path() / ("foto-pictures-" + out.stem().string());
    std::error_code e;
    std::filesystem::remove_all(kept, e);
    Host host;
    foto::Editor editor(host, {fonts, app + "icons", app + "interface.json", app + "assets/logo.png", app + "assets/mark.svg",
                               app + "../shared/effectdraft-wordmark.svg", (kept / "settings.json").string(), app + "../../draftui/tokens/md_tokens.json"});
    if (std::string why; !editor.load(why)) return stop(why);
    auto made = draftui::Canvas::create(width, height, draftui::Scale(scale));
    if (!made) return stop("no canvas of that size");
    draftui::Canvas& canvas = *made.value();
    (void)canvas.loadFonts(fonts);
    const auto draw = [&] {
        canvas.begin();
        editor.paint(canvas, float(width) / scale, float(height) / scale);
        (void)canvas.end();
    };
    editor.setMotion(false);
    draw();
    if (const std::string why = editor.script(steps); !why.empty()) return stop(why);
    for (int i = 0; i < 4; ++i) editor.tick(100), draw();
    constexpr int kTimes = 10;
    const auto from = std::chrono::steady_clock::now();
    for (int i = 0; i < kTimes; ++i) draw();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / kTimes;
    std::printf("%s: one drawing of the window takes %.1f ms here (cairo, not Direct2D)\n", argv[1], ms);
    return draftui::Pictures::save(canvas, out.string()) ? 0 : stop("the picture was not saved");
}
