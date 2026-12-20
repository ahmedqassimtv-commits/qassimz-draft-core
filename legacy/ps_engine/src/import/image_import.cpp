#include "import/image_import.hpp"
#include "formats/psd_codec.hpp"

#include <fstream>

namespace ps {

bool ImageImporter::importPPM(const std::string& path, Document& outDoc) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    std::string magic;
    int w = 0, h = 0, maxv = 255;
    ifs >> magic >> w >> h >> maxv;
    if (magic != "P6" || w <= 0 || h <= 0) return false;
    ifs.get();
    std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
    ifs.read(reinterpret_cast<char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    if (!ifs) return false;

    DocumentSpec spec;
    spec.width = w; spec.height = h; spec.title = path;
    outDoc = Document(spec);
    auto& bg = outDoc.layerStack().layers().front();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = (static_cast<size_t>(y) * w + x) * 3;
            bg.pixels.setPixel(x, y, ColorRGBA{
                rgb[idx] / 255.0f, rgb[idx + 1] / 255.0f, rgb[idx + 2] / 255.0f, 1.0f});
        }
    }
    return true;
}

bool ImageImporter::importPSD(const std::string& path, Document& outDoc) {
    auto r = PsdCodec::read(path);
    if (!r.success) return false;
    outDoc = std::move(r.document);
    return true;
}

} // namespace ps
