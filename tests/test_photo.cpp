// The photo compositor (engine/photo). The expected values are what Photoshop saves in a .psd for the same layers:
// three half-opaque circles of pure blue, green and red, read where they overlap (psd-tools' blend-modes files).
#include <array>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "qd/photo/Compositor.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define PTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define PCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd::photo;

namespace {
using Px = std::array<uint8_t, 4>;
constexpr Px kBlue{0, 0, 255, 255}, kGreen{0, 255, 0, 255}, kRed{255, 0, 0, 255}, kWhite{255, 255, 255, 255};
constexpr float kHalf = 128.0f / 255.0f;

Node dot(const Px& c, float opacity = 1.0f, Blend blend = Blend::Normal) {
    Node n;
    n.rgba = c.data();
    n.at = {0, 0, 1, 1};
    n.opacity = opacity;
    n.blend = blend;
    return n;
}
Px flat(const std::vector<Node>& nodes) {
    Px out{};
    flatten(nodes, {0, 0, 1, 1}, out.data());
    return out;
}
bool near(const Px& a, const Px& b, int by = 1) {
    for (size_t i = 0; i < 4; ++i)
        if (std::abs(a[i] - b[i]) > by) return false;
    return true;
}
} // namespace

PTEST(photo_blends_in_the_documents_own_colour) {
    static constexpr Px black{0, 0, 0, 255};
    PCHECK(near(flat({dot(kWhite), dot(black, 0.5f)}), {128, 128, 128, 255}));  // 188 in linear light
}

PTEST(photo_modes_match_photoshop_where_two_layers_overlap) {
    struct Row { Blend mode; Px greenOverBlue; };
    static constexpr Row rows[] = {
        {Blend::ColorDodge, {0, 85, 170, 192}},
        {Blend::VividLight, {0, 170, 85, 192}},
        {Blend::HardMix, {0, 85, 170, 192}},
        {Blend::LinearLight, {0, 169, 85, 192}},
    };
    for (const Row& r : rows) PCHECK(near(flat({dot(kBlue, kHalf, r.mode), dot(kGreen, kHalf, r.mode)}), r.greenOverBlue));
}

PTEST(photo_modes_match_photoshop_where_three_layers_overlap) {
    struct Row { Blend mode; Px all; };
    static constexpr Row rows[] = {
        {Blend::ColorDodge, {36, 73, 146, 224}},
        {Blend::VividLight, {146, 73, 36, 224}},
        {Blend::HardMix, {36, 36, 73, 224}},
        {Blend::LinearLight, {145, 72, 36, 224}},
    };
    for (const Row& r : rows)
        PCHECK(near(flat({dot(kBlue, kHalf, r.mode), dot(kGreen, kHalf, r.mode), dot(kRed, kHalf, r.mode)}), r.all));
}

PTEST(photo_fill_weakens_the_colour_for_the_eight_modes_that_do_so) {
    static constexpr Px grey{128, 128, 128, 255};
    Node burn = dot(grey, 1.0f, Blend::LinearBurn), plain = dot(grey, 1.0f, Blend::Multiply);
    burn.fill = plain.fill = 0.5f;
    PCHECK(near(flat({dot(kWhite), burn}), {192, 192, 192, 255}));
    PCHECK(near(flat({dot(kWhite), plain}), {192, 192, 192, 255}));
    static constexpr Px mid{100, 100, 100, 255};
    PCHECK(near(flat({dot(mid), burn}), {37, 37, 37, 255}));    // 100 + 192 - 255, not half way to a full burn (50)
}

PTEST(photo_masks_hide_and_density_brings_back) {
    static constexpr uint8_t hide = 0;
    Node red = dot(kRed);
    red.mask = {&hide, {0, 0, 1, 1}, 255, 1.0f, true};
    PCHECK(flat({dot(kWhite), red}) == kWhite);
    red.mask.density = 0.5f;
    PCHECK(near(flat({dot(kWhite), red}), {255, 128, 128, 255}));
    red.mask.enabled = false;
    PCHECK(flat({dot(kWhite), red}) == kRed);
    red.mask = {nullptr, {}, 0, 1.0f, true};  // everything outside the mask's rectangle
    PCHECK(flat({dot(kWhite), red}) == kWhite);
}

PTEST(photo_clipped_layers_keep_the_shape_below) {
    static constexpr Px half{0, 0, 255, 128};
    Node base = dot(half), clip = dot(kRed);
    clip.clipped = true;
    PCHECK(near(flat({base, clip}), {255, 0, 0, 128}));
    base.visible = false;  // a hidden base hides what is clipped to it
    PCHECK(flat({base, clip})[3] == 0);
}

PTEST(photo_groups_pass_through_or_stand_alone) {
    Node group;
    group.group = true;
    group.children = {dot(kGreen, 1.0f, Blend::Multiply)};
    group.blend = Blend::PassThrough;
    static constexpr Px yellow{255, 255, 0, 255};
    PCHECK(flat({dot(yellow), group}) == kGreen);      // green x yellow
    group.blend = Blend::Normal;
    PCHECK(flat({dot(kRed), group}) == kGreen);        // alone, there is nothing to multiply with
    group.blend = Blend::PassThrough;
    group.opacity = 0.5f;
    PCHECK(near(flat({dot(yellow), group}), {128, 255, 0, 255}));
}

PTEST(photo_a_small_area_is_the_same_pixels_as_the_whole) {
    constexpr int W = 40, H = 30;
    std::vector<uint8_t> a(W * H * 4), b(W * H * 4);
    for (size_t i = 0; i < a.size(); ++i) {
        a[i] = static_cast<uint8_t>(i * 37);
        b[i] = static_cast<uint8_t>(i * 91 + 13);
    }
    Node la, lb;
    la.rgba = a.data();
    lb.rgba = b.data();
    la.at = lb.at = {0, 0, W, H};
    lb.at.x = -5;  // partly off the document
    lb.blend = Blend::Overlay;
    std::vector<uint8_t> whole(W * H * 4), part(8 * 6 * 4);
    flatten({la, lb}, {0, 0, W, H}, whole.data());
    flatten({la, lb}, {11, 7, 8, 6}, part.data());
    bool same = true;
    for (size_t y = 0; y < 6; ++y)
        for (size_t i = 0; i < 8 * 4; ++i) same = same && part[y * 8 * 4 + i] == whole[((7 + y) * W + 11) * 4 + i];
    PCHECK(same);
}

PTEST(photo_mode_keys_round_trip) {
    bool ok = true;
    for (int i = 0; i < static_cast<int>(Blend::Count); ++i) {
        const auto m = static_cast<Blend>(i);
        ok = ok && blendPsdKey(m).size() == 4 && blendFromPsdKey(blendPsdKey(m)) == m;
    }
    PCHECK(ok);
    PCHECK(blendFromPsdKey("????") == Blend::Normal);
}
