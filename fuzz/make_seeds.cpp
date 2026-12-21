// Seeds for the fuzz targets whose input cannot be written by hand.
//
// fuzz-framecodec decodes the render cache's frame blob: a small header plus a ProRes packet. A hand-written file is
// not a seed, it is noise the decoder rejects on the first field, and the target then runs from an empty corpus -
// sixty seconds of mutation that reaches nothing. This program writes the seeds with the encoder the same build's
// decoder is tested against, so the corpus always matches the codec in the build.
//
// Built with the fuzzers (QD_FUZZERS=ON) and run by tools/ci/run_fuzzers.sh before any target starts.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "qd/image/Image.h"
#include "qd/media/FrameCodec.h"

namespace {

bool writeSeed(const std::filesystem::path& dir, const std::string& name, int width, int height, bool alpha) {
    const qd::Image frame(width, height, qd::Color(0.2f, 0.5f, 0.8f, alpha ? 0.5f : 1.0f));
    const auto bytes = qd::framecodec::encode(frame);
    if (!bytes.ok()) {
        std::fprintf(stderr, "qd-fuzz-seed: encode: %s\n", bytes.error().message.c_str());
        return false;
    }
    std::ofstream out(dir / name, std::ios::binary);
    const auto& data = bytes.value();
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!out) {
        std::fprintf(stderr, "qd-fuzz-seed: cannot write %s\n", (dir / name).string().c_str());
        return false;
    }
    std::printf("qd-fuzz-seed: %s, %zu bytes\n", (dir / name).string().c_str(), data.size());
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: qd-fuzz-seed <corpus-root>\n");
        return 2;
    }
    const std::filesystem::path root = argv[1];
    const std::filesystem::path dir = root / "framecodec";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        std::fprintf(stderr, "qd-fuzz-seed: cannot create %s: %s\n", dir.string().c_str(), ec.message().c_str());
        return 1;
    }
    if (!qd::framecodec::available()) {
        std::fprintf(stderr, "qd-fuzz-seed: this build has no frame codec, so framecodec cannot be seeded\n");
        return 1;
    }
    // Two shapes: opaque and with alpha, because the header carries the alpha flag and the packet differs.
    if (!writeSeed(dir, "a.qdf", 64, 32, false)) return 1;
    if (!writeSeed(dir, "alpha.qdf", 64, 32, true)) return 1;
    return 0;
}
