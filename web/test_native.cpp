// The desktop half of web/test.mjs: the same scenes through the same C surface, their bytes to stdout.
// argv[1] is web/scene.json, a list of commands run on a document.
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "qassimz/draft_photo.h"
#include "qd/core/Json.h"

struct Picture;
extern "C" {
Picture* qdp_new();
void qdp_delete(Picture*);
int qdp_layer(Picture*, int, int, const uint8_t*, int, int, int, int, int, int, float, float, int);
int qdp_mask(Picture*, int, int, const uint8_t*, int, int, int, int, int, float);
int qdp_flatten(const Picture*, int, int, int, int, uint8_t*);
}

int main(int argc, char** argv) {
    constexpr int W = 96, H = 64, MODES = 28;
    uint32_t seed = 12345;
    const auto noise = [&](std::vector<uint8_t>& v) {
        for (uint8_t& b : v) { seed = seed * 1664525u + 1013904223u; b = static_cast<uint8_t>(seed >> 24); }
    };
    std::vector<uint8_t> a(W * H * 4), b(W * H * 4), c(40 * 40 * 4), m(W * H), out(W * H * 4);
    noise(a); noise(b); noise(c); noise(m);
    for (int mode = 0; mode < MODES; ++mode) {
        Picture* p = qdp_new();
        qdp_layer(p, -1, 0, a.data(), 0, 0, W, H, 1, 0, 1.0f, 1.0f, 0);
        const int g = qdp_layer(p, -1, 1, nullptr, 0, 0, 0, 0, 1, 0, 0.8f, 1.0f, mode);
        const int l = qdp_layer(p, g, 0, b.data(), 0, 0, W, H, 1, 0, 0.9f, 0.6f, mode == 27 ? 0 : mode);
        qdp_mask(p, l, 0, m.data(), 0, 0, W, H, 255, 0.75f);
        qdp_layer(p, g, 0, c.data(), 20, 10, 40, 40, 1, 1, 0.7f, 1.0f, 3);
        qdp_flatten(p, 0, 0, W, H, out.data());
        std::fwrite(out.data(), 1, out.size(), stdout);
        qdp_delete(p);
    }

    // A document: every command of the scene, a stroke, then what the screen shows after each step.
    if (argc < 2) return 1;
    std::ifstream file(argv[1]);
    auto scene = qd::Json::parse(std::string(std::istreambuf_iterator<char>(file), {}));
    if (!scene) return 1;
    qd_photo* d = qd_photo_new(150, 100, "#F4F0E8");
    const auto show = [&] {
        std::vector<uint8_t> px(160 * 110 * 4);
        const qd_photo_view v{0.7, 6, 5, 160, 110, 2, 1};
        qd_photo_draw(d, &v, px.data());
        std::fwrite(px.data(), 1, px.size(), stdout);
    };
    qd_photo_do(d, "layer.new", nullptr);
    const qd_photo_brush brush{24, 0.4f, 0.8f, 0.6f, 0, 1, 0};
    qd_photo_stroke_begin(d, QD_INK_PAINT, &brush, "#C02050", 20, 80, 0.4f, 0, 0);
    qd_photo_stroke_to(d, 90, 20, 1);
    qd_photo_stroke_to(d, 140, 85, 0.7f);
    qd_photo_stroke_end(d, "Brush");
    show();
    for (const qd::Json& step : scene->asArray()) {
        if (!qd_photo_do(d, step.asArray()[0].asString().c_str(), step.asArray()[1].dump(0).c_str())) {
            std::fprintf(stderr, "%s: %s\n", step.asArray()[0].asString().c_str(), qd_photo_last_error());
            return 1;
        }
        show();
    }
    qd_photo_free(d);
    return 0;
}
