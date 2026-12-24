// Isolated media decoding (stage 3 of the qassimz-core merge). On Windows these run against the real worker the
// build staged beside qd-tests.exe, with the production posture: digest-pinned binary, AppContainer, pinned codecs.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <iterator>
#include <string>
#include <vector>

#include "qassimz/draft.h"
#include "qd/interop/Psd.h"
#include "qd/media/Media.h"
#include "qd/media/MediaSandbox.h"

using namespace qd;
namespace fs = std::filesystem;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define STEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define SCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

std::string u8(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

fs::path sandboxDir(const std::string& name) {
    const fs::path d = fs::temp_directory_path() / ("qd_sandbox_" + name);
    std::error_code ec;
    fs::create_directories(d, ec);
    return d;
}

#ifdef _WIN32
fs::path fixtureClip() {
    return fs::path(QD_SOURCE_DIR) / "qcore" / "apps" / "qassimz-host" / "tests" / "first_frame" /
           "first-frame-colors.mp4";
}

bool isPng(const std::vector<std::uint8_t>& b) {
    return b.size() > 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G';
}
#endif

} // namespace

STEST(sandbox_verdict_names_are_stable) {
    SCHECK(std::string(sandboxVerdictName(SandboxVerdict::Ok)) == "ok");
    SCHECK(std::string(sandboxVerdictName(SandboxVerdict::Unsupported)) == "unsupported");
    SCHECK(std::string(sandboxVerdictName(SandboxVerdict::Rejected)) == "rejected");
    SCHECK(std::string(sandboxVerdictName(SandboxVerdict::Crashed)) == "crashed");
    SCHECK(std::string(sandboxVerdictName(SandboxVerdict::Unavailable)) == "unavailable");
}

#ifndef _WIN32

STEST(sandbox_is_windows_only_elsewhere) {
    auto s = MediaSandbox::start(u8(sandboxDir("linux")));
    SCHECK(!s.ok());
    SCHECK(!s.ok() && s.error().message.find("Windows only") != std::string::npos);
    qd_sandbox_frame f{};
    SCHECK(qd_sandbox_start(u8(sandboxDir("linux-api")).c_str()) == 0);
    SCHECK(qd_sandbox_first_frame("/tmp/x.mp4", &f) == QD_SANDBOX_UNAVAILABLE);
    SCHECK(f.verdict == QD_SANDBOX_UNAVAILABLE && f.png == nullptr && f.png_size == 0);
    SCHECK(std::string(qd_sandbox_status_json()).find("\"running\":false") != std::string::npos);
}

#else

STEST(sandbox_decodes_the_first_frame_in_the_isolated_worker) {
    auto started = MediaSandbox::start(u8(sandboxDir("decode")));
    SCHECK(started.ok());
    if (!started.ok()) { std::printf("  sandbox: %s\n", started.error().message.c_str()); return; }
    auto& box = *started.value();
    const auto st = box.status();
    SCHECK(st.running && st.state == "running" && st.workerPid != 0);

    const auto r = box.firstFrame(u8(fixtureClip()));
    SCHECK(r.verdict == SandboxVerdict::Ok);
    if (r.verdict != SandboxVerdict::Ok) std::printf("  first frame: %s\n", r.reason.c_str());
    SCHECK(r.width > 0 && r.height > 0 && isPng(r.png));
}

STEST(sandbox_survives_hostile_and_invalid_inputs) {
    auto started = MediaSandbox::start(u8(sandboxDir("hostile")));
    SCHECK(started.ok());
    if (!started.ok()) return;
    auto& box = *started.value();
    const fs::path dir = sandboxDir("hostile-files");

    // Random bytes named like a video: read safely and declined by the worker, never Ok.
    const fs::path junk = dir / "junk.mp4";
    {
        std::mt19937 rng(1234);
        std::ofstream f(junk, std::ios::binary);
        for (int i = 0; i < 256 * 1024; ++i) f.put(static_cast<char>(rng() & 0xff));
    }
    const auto j = box.firstFrame(u8(junk));
    SCHECK(j.verdict == SandboxVerdict::Unsupported);

    // A truncated real clip: the header survives, the data does not.
    const fs::path cut = dir / "cut.mp4";
    {
        std::ifstream in(fixtureClip(), std::ios::binary);
        std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::ofstream(cut, std::ios::binary).write(all.data(), static_cast<std::streamsize>(all.size() / 3));
    }
    const auto c = box.firstFrame(u8(cut));
    SCHECK(c.verdict != SandboxVerdict::Unavailable);

    // Paths the gate refuses before the worker sees anything.
    SCHECK(box.firstFrame("relative\\clip.mp4").verdict == SandboxVerdict::Rejected);
    SCHECK(box.firstFrame(u8(dir)).verdict == SandboxVerdict::Rejected);              // a folder
    SCHECK(box.firstFrame(u8(dir / "missing.mp4")).verdict == SandboxVerdict::Rejected);
    { std::ofstream(dir / "empty.mp4"); }
    SCHECK(box.firstFrame(u8(dir / "empty.mp4")).verdict == SandboxVerdict::Rejected);

    // Whatever happened above, the worker is still there and still decodes a good file.
    const auto good = box.firstFrame(u8(fixtureClip()));
    SCHECK(good.verdict == SandboxVerdict::Ok && isPng(good.png));
    SCHECK(box.status().running);
}

STEST(sandbox_decodes_editing_and_delivery_formats) {
    auto started = MediaSandbox::start(u8(sandboxDir("formats")));
    if (!started.ok()) { SCHECK(false); return; }
    auto& box = *started.value();
    const fs::path dir = fs::path(QD_SOURCE_DIR) / "tests" / "media" / "sandbox";
    struct Case { const char* file; int w, h; };
    // Authored four-colour clips (tests/media/sandbox/README.md): containers x codecs x bit depths x chroma.
    const Case cases[] = {
        {"prores-422-10bit.mov", 128, 72}, {"hevc-10bit.mp4", 128, 72},  {"vp9.webm", 128, 72},
        {"av1.mkv", 128, 72},              {"mpeg2.ts", 128, 72},        {"mpeg4.avi", 128, 72},
        {"mjpeg.avi", 128, 72},            {"dnxhr.mov", 256, 144},      {"h264-444.mkv", 128, 72},
        {"mpeg2-422.mxf", 256, 144},       {"h264-4k.mp4", 1920, 1080},  // 3840x2160, scaled to fit 1920
    };
    for (const auto& c : cases) {
        const auto r = box.firstFrame(u8(dir / c.file));
        if (r.verdict != SandboxVerdict::Ok || r.width != c.w || r.height != c.h)
            std::printf("  %s: %s %dx%d (%s)\n", c.file, sandboxVerdictName(r.verdict), r.width, r.height,
                        r.reason.c_str());
        SCHECK(r.verdict == SandboxVerdict::Ok && r.width == c.w && r.height == c.h && isPng(r.png));
    }
    // A real codec outside the allowlist is read safely and refused as unsupported, not as a danger.
    const auto ffv1 = box.firstFrame(u8(dir / "ffv1-unsupported.mkv"));
    SCHECK(ffv1.verdict == SandboxVerdict::Unsupported);
    SCHECK(box.status().running && box.status().restarts == 0);
}

STEST(sandbox_previews_still_images_with_the_qcore_readers) {
    auto started = MediaSandbox::start(u8(sandboxDir("stills")));
    if (!started.ok()) { SCHECK(false); return; }
    auto& box = *started.value();
    const fs::path dir = sandboxDir("still-files");
    Image wide(4000, 1000, Color(0.2f, 0.6f, 0.3f, 1.0f));
    SCHECK(writeImage(wide, u8(dir / "wide.png")).ok());
    Image small(64, 32, Color(1, 0, 0, 1));
    SCHECK(writeImage(small, u8(dir / "small.jpg")).ok());
    ImageWriteOptions deep;
    deep.bitDepth = 16;
    SCHECK(writeImage(small, u8(dir / "deep.tif"), deep).ok());
    psd::Document doc;
    doc.width = 40;
    doc.height = 20;
    psd::Layer layer;
    layer.name = "طبقة";
    layer.pixels = Image(40, 20, Color(0, 0, 1, 1));
    doc.layers.push_back(std::move(layer));
    SCHECK(psd::save(u8(dir / "design.psd"), doc).ok());
    struct Case { const char* file; int w, h; };
    for (const Case c : {Case{"wide.png", 1920, 480}, Case{"small.jpg", 64, 32}, Case{"deep.tif", 64, 32},
                         Case{"design.psd", 40, 20}}) {
        const auto r = box.firstFrame(u8(dir / c.file));
        if (r.verdict != SandboxVerdict::Ok || r.width != c.w || r.height != c.h)
            std::printf("  %s: %s %dx%d (%s)\n", c.file, sandboxVerdictName(r.verdict), r.width, r.height, r.reason.c_str());
        SCHECK(r.verdict == SandboxVerdict::Ok && r.width == c.w && r.height == c.h && isPng(r.png));
    }
    // A cut-off image is read safely and declined; the worker keeps running and is not restarted.
    std::ifstream in(dir / "wide.png", std::ios::binary);
    std::vector<char> bytes{std::istreambuf_iterator<char>(in), {}};
    bytes.resize(bytes.size() / 3);
    std::ofstream(dir / "cut.png", std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    const auto cut = box.firstFrame(u8(dir / "cut.png"));
    SCHECK(cut.verdict == SandboxVerdict::Unsupported);
    SCHECK(box.status().running && box.status().restarts == 0);
}

STEST(sandbox_refuses_a_file_reached_through_a_link) {
    auto started = MediaSandbox::start(u8(sandboxDir("link")));
    if (!started.ok()) { SCHECK(false); return; }
    const fs::path dir = sandboxDir("link-files");
    const fs::path link = dir / "via-link.mp4";
    std::error_code ec;
    fs::remove(link, ec);
    fs::create_symlink(fixtureClip(), link, ec);
    if (ec) return;  // creating symbolic links needs Developer Mode or elevation; nothing to test then
    const auto r = started.value()->firstFrame(u8(link));
    SCHECK(r.verdict == SandboxVerdict::Rejected);
}

STEST(sandbox_follows_a_linked_folder_and_still_refuses_a_linked_file) {
    const fs::path dir = fs::temp_directory_path() / "qd_sandbox_folder_link";
    std::error_code ec;
    fs::remove(dir / "library", ec);  // the junction alone, never what it leads to
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "real");
    fs::copy_file(fixtureClip(), dir / "real" / "clip.mp4", ec);
    // A junction, which needs no rights a person does not have.
    const std::string made = "cmd /c mklink /J \"" + (dir / "library").string() + "\" \"" + (dir / "real").string() + "\" >nul";
    if (std::system(made.c_str()) != 0) return;  // a volume that has none
    auto started = MediaSandbox::start(u8(sandboxDir("folder-link")));
    SCHECK(started.ok());
    if (!started) return;
    auto& box = *started.value();
    const auto r = box.firstFrame(u8(dir / "library" / "clip.mp4"));
    if (r.verdict != SandboxVerdict::Ok) std::printf("  %s\n", r.reason.c_str());
    SCHECK(r.verdict == SandboxVerdict::Ok && r.width > 0);
    // What is refused in the real folder is refused through the link: nothing there, a folder, an empty file.
    SCHECK(box.firstFrame(u8(dir / "library" / "missing.mp4")).verdict == SandboxVerdict::Rejected);
    fs::create_directories(dir / "real" / "folder.mp4");
    SCHECK(box.firstFrame(u8(dir / "library" / "folder.mp4")).verdict == SandboxVerdict::Rejected);
    { std::ofstream(dir / "real" / "empty.mp4"); }
    SCHECK(box.firstFrame(u8(dir / "library" / "empty.mp4")).verdict == SandboxVerdict::Rejected);
    fs::remove(dir / "library", ec);
}

// Camera files are bigger than 2 GiB as a rule. The clip is the fixture with a sparse tail, which takes no disk space.
STEST(sandbox_reads_a_file_larger_than_two_gigabytes) {
    const fs::path big = sandboxDir("big-files") / "long-take.mp4";
    std::error_code ec;
    fs::remove(big, ec);
    fs::copy_file(fixtureClip(), big, ec);
    // An MP4 box of type "free" that says it runs to the end of the file, so the tail is part of a valid clip.
    std::ofstream(big, std::ios::binary | std::ios::app).write("\0\0\0\0free", 8);
    if (std::system(("fsutil sparse setflag \"" + big.string() + "\" >nul").c_str()) != 0) return;  // no sparse files here
    fs::resize_file(big, std::uintmax_t{5} << 30, ec);
    if (ec) return;
    auto started = MediaSandbox::start(u8(sandboxDir("big")));
    SCHECK(started.ok());
    if (!started) return;
    const auto r = started.value()->firstFrame(u8(big));
    if (r.verdict != SandboxVerdict::Ok) std::printf("  %s\n", r.reason.c_str());
    SCHECK(r.verdict == SandboxVerdict::Ok && r.width > 0);
    // Another computer is still never asked, and the answer says why.
    const auto elsewhere = started.value()->firstFrame("\\\\localhost\\share\\clip.mp4");
    SCHECK(elsewhere.verdict == SandboxVerdict::Rejected && elsewhere.reason.find("network") != std::string::npos);
    fs::remove(big, ec);
}

STEST(sandbox_c_api_round_trip) {
    SCHECK(qd_sandbox_start(u8(sandboxDir("capi")).c_str()) == 1);
    SCHECK(qd_sandbox_start(u8(sandboxDir("capi")).c_str()) == 1);  // already running
    SCHECK(std::string(qd_sandbox_status_json()).find("\"running\":true") != std::string::npos);
    qd_sandbox_frame f{};
    SCHECK(qd_sandbox_first_frame(u8(fixtureClip()).c_str(), &f) == QD_SANDBOX_OK);
    SCHECK(f.verdict == QD_SANDBOX_OK && f.width > 0 && f.height > 0 && f.png != nullptr && f.png_size > 8);
    SCHECK(qd_sandbox_first_frame("not\\absolute.mp4", &f) == QD_SANDBOX_REJECTED);
    SCHECK(f.reason != nullptr && f.reason[0] != 0);
    qd_sandbox_stop();
    SCHECK(qd_sandbox_first_frame(u8(fixtureClip()).c_str(), &f) == QD_SANDBOX_UNAVAILABLE);
    SCHECK(std::string(qd_sandbox_status_json()).find("\"running\":false") != std::string::npos);
}

#endif
