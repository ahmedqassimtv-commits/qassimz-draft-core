// foto-bench: how long the photo engine takes over the things a hand waits for, and the memory it holds meanwhile.
//
//   foto-bench [width] [height] [layers] [folder for the file it saves]      4000 3000 3 .
//
// Once by the processor alone, then once more with the graphics card where there is one.
// Through the C API only, so it measures what the program feels. Compare numbers of one machine with that machine's.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "qassimz/draft.h"
#include "qassimz/draft_photo.h"

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#endif

namespace {
struct Memory { double now = 0, most = 0; };  // MB
Memory memory() {
    Memory m;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS c{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c)) m = {double(c.WorkingSetSize) / 1048576, double(c.PeakWorkingSetSize) / 1048576};
#else
    std::ifstream f("/proc/self/status");
    for (std::string l; std::getline(f, l);) {
        if (l.rfind("VmRSS:", 0) == 0) m.now = std::strtod(l.c_str() + 6, nullptr) / 1024;
        if (l.rfind("VmHWM:", 0) == 0) m.most = std::strtod(l.c_str() + 6, nullptr) / 1024;
    }
#endif
    return m;
}
template <class F> double timed(F&& f) {
    const auto from = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}
template <class F> void say(const char* what, F&& f) {
    const double ms = timed(f);
    const Memory m = memory();
    std::printf("%-34s %8.0f ms   memory %6.0f MB, at most %6.0f MB\n", what, ms, m.now, m.most);
    std::fflush(stdout);
}
struct Free { void operator()(qd_photo* p) const { qd_photo_free(p); } };
using Photo = std::unique_ptr<qd_photo, Free>;

int measure(int w, int h, int layers, const std::string& file);
}  // namespace

int main(int argc, char** argv) {
    const int w = argc > 1 ? std::atoi(argv[1]) : 4000, h = argc > 2 ? std::atoi(argv[2]) : 3000, layers = argc > 3 ? std::atoi(argv[3]) : 3;
    const std::string file = (std::filesystem::path(argc > 4 ? argv[4] : ".") / "foto-bench.psd").string();
    if (w < 1 || h < 1 || layers < 1) return 1;
    std::printf("---- the processor alone\n");
    qd_photo_use_card(0);
    if (const int r = measure(w, h, layers, file)) return r;
    qd_gpu_prepare();
    for (int i = 0; i < 1200 && !std::strstr(qd_gpu_status_json(), "\"prepared\":true"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    qd_photo_use_card(1);
    const std::string card = qd_photo_card_json();
    std::printf("\n---- with the graphics card: %s\n", card.c_str());
    if (card.find("\"working\":true") == std::string::npos) { std::printf("it does not help here, so there is nothing to compare\n"); return 0; }
    const int r = measure(w, h, layers, file);
    std::printf("%s\n", qd_photo_card_json());
    return r;
}

namespace {
int measure(int w, int h, int layers, const std::string& file) {
    std::printf("%d x %d (%.0f MP), %d picture layers and a curve\n", w, h, double(w) * h / 1e6, layers);

    Photo photo(qd_photo_new(w, h, "#FFFFFF"));
    if (!photo) { std::printf("%s\n", qd_photo_last_error()); return 1; }
    say("layers put in", [&] {
        std::vector<std::uint8_t> px(std::size_t(w) * std::size_t(h) * 4);
        std::uint32_t noise = 1;
        for (std::size_t i = 0, n = px.size() / 4; i < n; ++i) {
            noise = noise * 1664525u + 1013904223u;
            const std::uint8_t c[4]{std::uint8_t(i % std::size_t(w) / 16), std::uint8_t(noise >> 27 << 3), std::uint8_t(i / std::size_t(w) / 12), 255};
            std::copy(c, c + 4, px.begin() + std::ptrdiff_t(i * 4));
        }
        for (int i = 0; i < layers; ++i) qd_photo_add_pixels(photo.get(), "Picture", px.data(), i * 40, i * 40, w, h);
    });
    qd_photo_do(photo.get(), "layer.set", R"({"opacity":0.6})");
    qd_photo_do(photo.get(), "adjust.new", R"({"type":"curves"})");

    qd_photo_view view{};
    view.width = 1500, view.height = 900, view.ants = -1, view.ants_scale = 1;
    view.zoom = std::min(1500.0 / w, 900.0 / h);
    std::vector<std::uint8_t> screen(std::size_t(view.width) * std::size_t(view.height) * 4);
    const auto draw = [&] { qd_photo_draw(photo.get(), &view, screen.data()); };
    say("whole picture, first time", draw);
    say("whole picture again", draw);
    view.zoom = 1, view.x = -w / 4.0, view.y = -h / 4.0;
    say("100 %, first time", draw);
    say("100 % again", draw);

    qd_photo_do(photo.get(), "layer.new", nullptr);
    for (const float size : {30.f, 300.f, 1000.f}) {
        const qd_photo_brush brush{.size = size, .hardness = 0.5f, .opacity = 1, .flow = 1, .spacing = 0, .pressure_size = 0, .pressure_flow = 0};
        const float x = float(-view.x) + 100, y = float(-view.y) + 100;
        qd_photo_stroke_begin(photo.get(), QD_INK_PAINT, &brush, "#D03020", x, y, 1, 0, 0);
        std::vector<double> steps;
        for (int i = 1; i <= 40; ++i) steps.push_back(timed([&] { qd_photo_stroke_to(photo.get(), x + float(i) * 25, y + float(i) * 12, 1); qd_photo_redraw(photo.get(), &view, screen.data(), nullptr); }));
        qd_photo_stroke_end(photo.get(), "Brush");
        std::ranges::sort(steps);
        std::printf("brush %4.0f px, step and drawing     middle %.1f ms, 95 %% under %.1f ms, worst %.1f ms\n", size, steps[20], steps[37], steps.back());
    }
    std::vector<double> pans;
    for (int i = 0; i < 40; ++i) { view.x -= 9; view.y -= 5; pans.push_back(timed(draw)); }
    std::ranges::sort(pans);
    std::printf("moving the view at 100 %%            middle %.1f ms, 95 %% under %.1f ms, worst %.1f ms\n", pans[20], pans[37], pans.back());
    say("undo and drawing", [&] { qd_photo_do(photo.get(), "history.undo", nullptr); draw(); });
    say("one picture blurred by 20 px", [&] {
        qd_photo_do(photo.get(), "layer.flatten", nullptr);
        if (!qd_photo_do(photo.get(), "filter.blur", R"({"radius":20})")) std::printf("%s\n", qd_photo_last_error());
        draw();
    });
    qd_photo_do(photo.get(), "history.undo", nullptr);
    qd_photo_do(photo.get(), "history.undo", nullptr);
    say(".psd saved", [&] { if (!qd_photo_save(photo.get(), file.c_str(), 90)) std::printf("%s\n", qd_photo_last_error()); });
    photo.reset();
    say(".psd opened", [&] { photo.reset(qd_photo_open(file.c_str())); if (!photo) std::printf("%s\n", qd_photo_last_error()); });
    std::error_code gone;
    std::filesystem::remove(file, gone);
    return 0;
}
}  // namespace
