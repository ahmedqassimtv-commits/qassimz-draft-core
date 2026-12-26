#include "qd/media/Palette.h"

#include <algorithm>
#include <cstddef>

namespace qd {
namespace {

constexpr int kBits = 5, kSide = 1 << kBits, kCells = kSide * kSide * kSide;
constexpr std::size_t kColours = 255;

struct Cell { uint8_t c[3]; uint32_t count; uint64_t sum[3]; };
struct Box { std::size_t from, to; uint64_t count; int axis, spread; };

Box measured(const std::vector<Cell>& cells, std::size_t from, std::size_t to) {
    int low[3]{kSide, kSide, kSide}, high[3]{-1, -1, -1};
    Box b{from, to, 0, 0, 0};
    for (std::size_t i = from; i < to; ++i) {
        b.count += cells[i].count;
        for (int k = 0; k < 3; ++k) low[k] = std::min<int>(low[k], cells[i].c[k]), high[k] = std::max<int>(high[k], cells[i].c[k]);
    }
    constexpr int weight[3]{3, 4, 2};  // the eye sees a step in green first and one in blue last
    for (int k = 0; k < 3; ++k)
        if (const int s = (high[k] - low[k]) * weight[k]; s > b.spread) b.spread = s, b.axis = k;
    return b;
}

constexpr int kPattern[4][4]{{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

}  // namespace

Indexed indexColours(const uint8_t* rgba, int width, int height, int stride, Cover cover) {
    Indexed out;
    out.palette.fill(0xFF000000u);  // the ones not used are there: only the last is nothing
    out.palette[kNothing] = 0;
    out.pixels.assign(std::size_t(width) * std::size_t(height), kNothing);
    const auto there = [cover](const uint8_t* px, int x, int y) {
        return cover == Cover::Whole || (cover == Cover::HardEdges ? px[3] >= 128 : px[3] == 255 || px[3] > kPattern[y & 3][x & 3] * 16 + 8);
    };
    const auto cellOf = [](int r, int g, int b) { return std::size_t(r >> (8 - kBits)) << (2 * kBits) | std::size_t(g >> (8 - kBits)) << kBits | std::size_t(b >> (8 - kBits)); };

    std::vector<Cell> all(static_cast<std::size_t>(kCells));
    for (int y = 0; y < height; ++y) {
        const uint8_t* px = rgba + std::ptrdiff_t(y) * stride;
        for (int x = 0; x < width; ++x, px += 4) {
            if (!there(px, x, y)) continue;
            Cell& c = all[cellOf(px[0], px[1], px[2])];
            ++c.count;
            for (int k = 0; k < 3; ++k) c.sum[k] += px[k];
        }
    }
    std::vector<Cell> cells;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].count) {
            all[i].c[0] = uint8_t(i >> (2 * kBits)), all[i].c[1] = uint8_t((i >> kBits) & (kSide - 1)), all[i].c[2] = uint8_t(i & (kSide - 1));
            cells.push_back(all[i]);
        }
    if (cells.empty()) return out;

    // The box that holds the most pixels over the widest range is cut where half of them are on either side.
    std::vector<Box> boxes{measured(cells, 0, cells.size())};
    while (boxes.size() < kColours) {
        const auto worst = std::ranges::max_element(boxes, {}, [](const Box& b) { return b.to - b.from < 2 ? 0.0 : double(b.count) * b.spread; });
        if (worst->to - worst->from < 2 || worst->spread == 0) break;
        const Box b = *worst;
        const auto begin = cells.begin() + std::ptrdiff_t(b.from), end = cells.begin() + std::ptrdiff_t(b.to);
        std::sort(begin, end, [axis = b.axis](const Cell& p, const Cell& q) { return p.c[axis] < q.c[axis]; });
        uint64_t passed = 0;
        std::size_t cut = b.from;
        while (cut < b.to - 1 && (passed += cells[cut].count) * 2 < b.count) ++cut;
        cut = std::clamp(cut + 1, b.from + 1, b.to - 1);
        *worst = measured(cells, b.from, cut);
        boxes.push_back(measured(cells, cut, b.to));
    }
    std::array<std::array<int, 3>, kColours> colours{};
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        uint64_t sum[3]{};
        for (std::size_t j = boxes[i].from; j < boxes[i].to; ++j)
            for (int k = 0; k < 3; ++k) sum[k] += cells[j].sum[k];
        for (int k = 0; k < 3; ++k) colours[i][std::size_t(k)] = int((sum[k] + boxes[i].count / 2) / boxes[i].count);
        out.palette[i] = 0xFF000000u | uint32_t(colours[i][0]) << 16 | uint32_t(colours[i][1]) << 8 | uint32_t(colours[i][2]);
    }

    // As far apart as the colours of this picture are on the whole: a picture of few colours needs no pattern at all.
    const int reach = cells.size() <= kColours ? 0 : 8;
    std::vector<int16_t> nearest(static_cast<std::size_t>(kCells), int16_t(-1));
    for (int y = 0; y < height; ++y) {
        const uint8_t* px = rgba + std::ptrdiff_t(y) * stride;
        uint8_t* to = out.pixels.data() + std::size_t(y) * std::size_t(width);
        for (int x = 0; x < width; ++x, px += 4) {
            if (!there(px, x, y)) continue;
            const int push = reach ? (kPattern[y & 3][x & 3] * 2 - 15) * reach / 16 : 0;
            const int r = std::clamp(px[0] + push, 0, 255), g = std::clamp(px[1] + push, 0, 255), b = std::clamp(px[2] + push, 0, 255);
            int16_t& known = nearest[cellOf(r, g, b)];
            if (known < 0) {
                constexpr int half = 1 << (7 - kBits);
                const int cr = (r >> (8 - kBits) << (8 - kBits)) + half, cg = (g >> (8 - kBits) << (8 - kBits)) + half, cb = (b >> (8 - kBits) << (8 - kBits)) + half;
                int best = 1 << 30;
                for (std::size_t i = 0; i < boxes.size(); ++i) {
                    const int dr = cr - colours[i][0], dg = cg - colours[i][1], db = cb - colours[i][2];
                    if (const int d = 3 * dr * dr + 4 * dg * dg + 2 * db * db; d < best) best = d, known = int16_t(i);
                }
            }
            to[x] = uint8_t(known);
        }
    }
    return out;
}

}  // namespace qd
