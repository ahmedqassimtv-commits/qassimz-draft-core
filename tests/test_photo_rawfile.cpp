// The files of cameras: their numbers come out as they went in, their light is kept past white, a colour of light is told
// and asked for in kelvin, a camera's colours are learnt from its own small picture, and a damaged file does no harm.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <span>
#include <string>
#include <vector>

#include "qassimz/draft_photo.h"
#include "qd/core/Json.h"
#include "qd/photo/Files.h"
#include "qd/photo/Raw.h"
#include "qd/photo/RawFile.h"
#include "raw_file.h"

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define RTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define RCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

using namespace qd;
using namespace qd::photo;
using raw_file::How;

namespace {
constexpr int W = 96, H = 64;
// Greys from dark to twice as light as the page can be, over six colours.
constexpr std::array<double, 6> kGreys{0.02, 0.1, 0.3, 0.7, 1.3, 1.55};
constexpr std::array<std::array<double, 3>, 6> kColours{{{0.5, 0.1, 0.1}, {0.1, 0.4, 0.12}, {0.1, 0.15, 0.5}, {0.5, 0.45, 0.1}, {0.4, 0.2, 0.45}, {0.35, 0.25, 0.18}}};
std::array<double, 3> chart(int x, int y) { const auto i = static_cast<size_t>(std::clamp(x / 16, 0, 5)); return y < H / 2 ? std::array{kGreys[i], kGreys[i], kGreys[i]} : kColours[i]; }
std::vector<uint8_t> drawn(const RawSource& s, const Raw& r = {}) { const Rect a = s.area(); return develop(r, s, {0, 0, 1, a.w, a.h}); }
std::array<int, 3> at(const std::vector<uint8_t>& p, int x, int y, int w = W) { const uint8_t* q = p.data() + (static_cast<size_t>(y) * w + x) * 4; return {q[0], q[1], q[2]}; }
int apart(const std::array<int, 3>& c) { return std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]}); }
Result<RawSource> opened(const raw_file::Bytes& f) { auto p = readCamera(f); if (!p) return p.error(); return developCamera(std::move(*p), nullptr); }
double decoded(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }
double encoded_(double v) { return v <= 0 ? 0 : v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; }
}  // namespace

RTEST(photo_rawfile_numbers_come_out_as_they_went_in) {
    const auto s = raw_file::sensor(W, H, chart);
    for (const How how : {How::Plain, How::Packed12, How::Jpeg}) {
        auto p = readCamera(raw_file::dng(s, how));
        RCHECK(p.ok());
        if (!p) continue;
        RCHECK(p->w == W && p->h == H && p->model == "Test One" && p->maker == "Draft" && p->colours == (std::array<uint8_t, 4>{0, 1, 1, 2}));
        size_t wrong = 0;
        for (size_t i = 0; i < s.px.size(); ++i) wrong += p->px[i] != (how == How::Packed12 ? s.px[i] >> 4 : s.px[i]);
        RCHECK(wrong == 0);
        RCHECK(std::fabs(p->balance[0] - 2) < 0.001 && std::fabs(p->balance[2] - 1.6) < 0.001);
    }
    RCHECK(isCameraFile("a/B.NEF") && isCameraFile("x.dng") && !isCameraFile("x.jpg") && !isCameraFile("nef"));
}
RTEST(photo_rawfile_light_past_white_comes_back) {
    auto s = opened(raw_file::dng(raw_file::sensor(W, H, chart), How::Jpeg));
    RCHECK(s.ok() && s->camera());
    if (!s) return;
    const auto p = drawn(*s);
    // A grey is grey, as light as it was, one after the other.
    for (int i = 0; i < 5; ++i) RCHECK(apart(at(p, i * 16 + 8, 12)) <= 2 && at(p, i * 16 + 8, 12)[1] <= at(p, i * 16 + 24, 12)[1]);
    RCHECK(at(p, 8, 12)[1] < 60 && at(p, 40, 12)[1] > 130 && at(p, 72, 12)[1] >= 250 && at(p, 88, 12)[1] >= 252);
    // The colours are those that were there.
    RCHECK(at(p, 8, 48)[0] > at(p, 8, 48)[1] + 60 && at(p, 24, 48)[1] > at(p, 24, 48)[0] + 60 && at(p, 40, 48)[2] > at(p, 40, 48)[0] + 60);
    // Darker, what was one white is two again; and Highlights alone brings some of it back.
    Raw r;
    r.set("exposure", -2);
    const auto q = drawn(*s, r);
    RCHECK(at(q, 72, 12)[1] < 240 && at(q, 88, 12)[1] - at(q, 72, 12)[1] >= 0 && at(q, 56, 12)[1] + 15 < at(q, 72, 12)[1]);
    Raw h;
    h.set("highlights", -100);
    RCHECK(at(drawn(*s, h), 72, 12)[1] < at(p, 72, 12)[1] - 8 && std::abs(at(drawn(*s, h), 8, 12)[1] - at(p, 8, 12)[1]) < 12);
    // Small, it is the same picture.
    const auto half = develop(Raw{}, *s, {0, 0, 0.5, W / 2, H / 2});
    for (int i = 0; i < 4; ++i) RCHECK(std::abs(at(half, i * 8 + 4, 24, W / 2)[0] - at(p, i * 16 + 8, 48)[0]) <= 3);
}
RTEST(photo_rawfile_light_in_kelvin) {
    auto s = opened(raw_file::dng(raw_file::sensor(W, H, chart)));
    if (!s) { RCHECK(false); return; }
    const RawCamera& c = *s->camera();
    for (const std::array<float, 2> l : {std::array{2850.0f, 0.0f}, {5500.0f, 10.0f}, {7500.0f, -30.0f}, {20000.0f, 40.0f}}) {
        const auto back = rawLight(c, rawBalance(c, l));
        RCHECK(std::fabs(back[0] / l[0] - 1) < 0.02f && std::fabs(back[1] - l[1]) < 2);
    }
    // As it was seen, nothing changes; told that the light was bluer than it was, the picture turns yellow.
    Raw same, blue, red;
    same.white = c.seen;
    blue.white = {c.seen[0] * 1.6f, c.seen[1]};
    red.white = {c.seen[0] * 0.6f, c.seen[1]};
    const auto p = drawn(*s), q = drawn(*s, same), b = drawn(*s, blue), k = drawn(*s, red);
    int most = 0;
    for (size_t i = 0; i < p.size(); ++i) most = std::max(most, std::abs(p[i] - q[i]));
    RCHECK(most <= 2);
    RCHECK(at(b, 40, 12)[0] > at(b, 40, 12)[2] + 15 && at(k, 40, 12)[2] > at(k, 40, 12)[0] + 15);
    // A place that should be grey says which light it was.
    const auto v = s->at(40, 12, 1);
    const auto l = rawNeutralLight(c, {v[0], v[1], v[2]});
    RCHECK(std::fabs(l[0] / c.seen[0] - 1) < 0.03f && std::fabs(l[1] - c.seen[1]) < 3);
    const Raw there = rawFromJson(rawToJson(blue));
    RCHECK(there.white && std::fabs((*there.white)[0] - (*blue.white)[0]) < 1 && !rawFromJson(Json::object()).white);
}
RTEST(photo_rawfile_turned_as_the_camera_was) {
    auto s = opened(raw_file::dng(raw_file::sensor(W, H, chart), How::Plain, 6));
    RCHECK(s.ok() && s->area().w == H && s->area().h == W);
    if (!s) return;
    const auto p = drawn(*s);
    RCHECK(at(p, H - 12, 8, H)[1] < 60 && at(p, H - 12, 40, H)[1] > 130 && at(p, 12, 8, H)[0] > at(p, 12, 8, H)[1] + 60);  // its left is now its top
}
// A camera whose file says nothing of its colours, not even which is where: its own small picture does.
RTEST(photo_rawfile_colours_are_learnt_from_the_cameras_picture) {
    constexpr int w = 480, h = 320;
    constexpr std::array<double, 9> sees{0.66, 0.26, 0.08, 0.14, 0.72, 0.14, 0.05, 0.25, 0.70};  // light to sensor, each row one
    std::mt19937 dice(3);
    std::uniform_real_distribution<double> any(0.03, 0.8);
    std::vector<std::array<double, 3>> patch(24 * 16);
    for (auto& c : patch) c = {any(dice), any(dice), any(dice)};
    const auto scene = [&](int x, int y) { return patch[static_cast<size_t>(std::clamp(y / 20, 0, 15) * 24 + std::clamp(x / 20, 0, 23))]; };
    const auto s = raw_file::sensor(w, h, [&](int x, int y) { const auto c = scene(x, y); return std::array{sees[0] * c[0] + sees[1] * c[1] + sees[2] * c[2], sees[3] * c[0] + sees[4] * c[1] + sees[5] * c[2], sees[6] * c[0] + sees[7] * c[1] + sees[8] * c[2]}; });
    const auto bend = [](double v) { return std::pow(v, 0.8) * 0.95 + 0.05 * v; };
    SeenSmall made{w / 2, h / 2, std::vector<uint8_t>(static_cast<size_t>(w) * h)};
    for (int y = 0; y < h / 2; ++y) for (int x = 0; x < w / 2; ++x) { const auto c = scene(x * 2, y * 2); for (size_t k = 0; k < 3; ++k) made.rgba[(static_cast<size_t>(y) * w / 2 + x) * 4 + k] = static_cast<uint8_t>(encoded_(bend(c[k])) * 255 + 0.5); made.rgba[(static_cast<size_t>(y) * w / 2 + x) * 4 + 3] = 255; }
    auto p = readCamera(raw_file::dng(s));
    RCHECK(p.ok());
    if (!p) return;
    p->matrix = {};
    p->told = false;
    p->colours = {2, 1, 1, 0};  // and that is wrong
    auto from = developCamera(*p, &made);
    RCHECK(from.ok());
    if (!from) return;
    const auto out = drawn(*from);
    double off = 0;
    for (int j = 0; j < 16; ++j) for (int i = 0; i < 24; ++i) { const auto a = at(out, i * 20 + 10, j * 20 + 10, w), b = at(made.rgba, i * 10 + 5, j * 10 + 5, w / 2); for (size_t k = 0; k < 3; ++k) off += std::abs(a[k] - b[k]); }
    RCHECK(off / (24 * 16 * 3) < 6);
    // What it learnt is how the camera sees, turned round.
    const auto& m = from->camera()->toPicture;
    std::array<double, 9> one{};
    for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 3; ++j) for (size_t k = 0; k < 3; ++k) one[i * 3 + j] += m[i * 3 + k] * sees[k * 3 + j];
    for (size_t i = 0; i < 9; ++i) RCHECK(std::fabs(one[i] - (i % 4 == 0 ? 1 : 0)) < 0.12);
}
RTEST(photo_rawfile_damaged_files_do_no_harm) {
    for (const How how : {How::Plain, How::Jpeg}) {
        const auto good = raw_file::dng(raw_file::sensor(W, H, chart), how);
        size_t refused = 0;
        const size_t list = good.size() - 700;  // what it says of itself is at its end
        for (size_t n = 0; n < list; n += 97) refused += !readCamera(std::span(good).first(n)).ok();
        RCHECK(refused == (list + 96) / 97);
        std::mt19937 dice(11);
        for (int i = 0; i < 1500; ++i) {
            auto bad = good;
            const size_t tail = std::min<size_t>(bad.size(), 700);
            for (int k = 0; k < 1 + i % 6; ++k) bad[i % 3 ? bad.size() - 1 - dice() % tail : dice() % bad.size()] = static_cast<uint8_t>(dice());
            if (auto p = readCamera(bad); p && p->px.size() < 1'000'000) (void)developCamera(std::move(*p), nullptr);
        }
    }
    const raw_file::Bytes none(5000, 0);
    RCHECK(!readCamera({}).ok() && !readCamera(none).ok());
    raw_file::Bytes fuji(5000, 0);
    std::ranges::copy(std::string("FUJIFILM"), fuji.begin());
    RCHECK(!readCamera(fuji).ok() && readCamera(fuji).error().message.find("Fuji") != std::string::npos);
}
RTEST(photo_rawfile_through_the_library) {
    const auto path = std::filesystem::temp_directory_path() / "fotodraft-rawfile-test.dng";
    { const auto f = raw_file::dng(raw_file::sensor(W, H, chart), How::Jpeg); std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(f.data()), static_cast<std::streamsize>(f.size())); }
    const std::string name = path.string();
    RCHECK(qd_photo_is_raw(name.c_str()) == 1 && qd_photo_is_raw("a.png") == 0 && !qd_photo_raw_open_file("nowhere.nef"));
    qd_photo_raw* raw = qd_photo_raw_open_file(name.c_str());
    RCHECK(raw != nullptr);
    if (raw) {
        auto about = Json::parse(qd_photo_raw_camera_json(raw));
        RCHECK(about.ok() && about->at("model").asString() == "Test One" && about->at("kelvin").asNumber() > 2000);
        auto neutral = Json::parse(qd_photo_raw_ask(raw, "neutral", "{}", R"({"x":40,"y":12})"));
        RCHECK(neutral.ok() && std::fabs(neutral->at("white").at("kelvin").asNumber() / about->at("kelvin").asNumber() - 1) < 0.05);
        auto grey = Json::parse(qd_photo_raw_ask(raw, "grey", "{}", "{}"));
        RCHECK(grey.ok() && grey->at("white").at("kelvin").asNumber() >= 2000);
        // A place that is mended keeps the light of the rest.
        std::vector<uint8_t> a(static_cast<size_t>(W) * H * 4), b = a;
        RCHECK(qd_photo_raw_draw(raw, "{}", 0, 0, 1, W, H, 0, a.data(), nullptr) && qd_photo_raw_draw(raw, R"({"fixes":[{"kind":"clone","points":[40,12],"size":8,"feather":0.2,"opacity":1,"by":[-32,0]}]})", 0, 0, 1, W, H, 0, b.data(), nullptr));
        RCHECK(std::abs(at(b, 40, 12)[1] - at(a, 8, 12)[1]) <= 6 && at(b, 72, 12) == at(a, 72, 12));
        qd_photo* doc = qd_photo_raw_make(raw, R"({"values":{"exposure":0.5}})", "Background");
        RCHECK(doc != nullptr);
        if (doc) { auto j = Json::parse(qd_photo_json(doc)); RCHECK(j.ok() && j->at("width").asNumber() == W && j->at("layers").size() == 1); }
        qd_photo_free(doc);
        qd_photo_raw_close(raw);
    }
    qd_photo* direct = qd_photo_open(name.c_str());  // whoever opens it without the window gets the picture too
    RCHECK(direct != nullptr);
    qd_photo_free(direct);
    std::filesystem::remove(path);
}
