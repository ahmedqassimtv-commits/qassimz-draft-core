// The desktop half of web/test.mjs: the same scene through the same C surface, its bytes to stdout.
#include <cstdint>
#include <cstdio>
#include <vector>

struct Picture;
extern "C" {
Picture* qdp_new();
void qdp_delete(Picture*);
int qdp_layer(Picture*, int, int, const uint8_t*, int, int, int, int, int, int, float, float, int);
int qdp_mask(Picture*, int, int, const uint8_t*, int, int, int, int, int, float);
int qdp_flatten(const Picture*, int, int, int, int, uint8_t*);
}

int main() {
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
}
