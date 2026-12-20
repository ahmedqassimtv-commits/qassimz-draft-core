// Draft Core (Qassimz Draft) - the scale-and-pad fit for a format that requires its own frame size. See ExportFit.h.
#include "qd/media/ExportFit.h"

#include <algorithm>
#include <cmath>

namespace qd {

ExportFit planExportFit(int sourceWidth, int sourceHeight, int targetWidth, int targetHeight) {
    ExportFit fit;
    const int sw = std::max(1, sourceWidth);
    const int sh = std::max(1, sourceHeight);
    const bool sized = targetWidth > 0 && targetHeight > 0;
    fit.width = sized ? targetWidth : sw;
    fit.height = sized ? targetHeight : sh;
    if (!sized || (fit.width == sw && fit.height == sh)) {
        // Nothing to do: the encoder accepts the sequence's own size, so the picture is written as it is.
        fit.contentWidth = sw;
        fit.contentHeight = sh;
        fit.scale = 1.0;
        fit.scaled = false;
        return fit;
    }
    // The smaller of the two ratios decides, so the picture always fits inside the frame; the bars appear on the
    // other axis. Rounding can only ever round the picture down inside the frame, never past it.
    fit.scale = std::min(double(fit.width) / double(sw), double(fit.height) / double(sh));
    fit.contentWidth = std::clamp(int(std::lround(double(sw) * fit.scale)), 1, fit.width);
    fit.contentHeight = std::clamp(int(std::lround(double(sh) * fit.scale)), 1, fit.height);
    fit.offsetX = (fit.width - fit.contentWidth) / 2;
    fit.offsetY = (fit.height - fit.contentHeight) / 2;
    fit.scaled = true;
    return fit;
}

Image fitExportFrame(const Image& source, const ExportFit& fit) {
    if (!fit.scaled || source.empty()) return source;
    // Opaque black, not transparent: a bar in a video file is black. The writer flattens alpha onto black anyway,
    // but an image that says what it is keeps the two paths from disagreeing.
    Image out(fit.width, fit.height, Color(0.0f, 0.0f, 0.0f, 1.0f));
    const int sw = source.width();
    const int sh = source.height();
    const double stepX = double(sw) / double(fit.contentWidth);
    const double stepY = double(sh) / double(fit.contentHeight);
    // How many source pixels one output pixel covers. When the picture shrinks every one of them is read and
    // averaged, so a downscale is not one aliased sample per output pixel; when it grows one bilinear sample is
    // enough, and more taps would only cost time.
    const int tapsX = std::clamp(int(std::ceil(stepX)), 1, 8);
    const int tapsY = std::clamp(int(std::ceil(stepY)), 1, 8);
    const float taps = float(tapsX * tapsY);
    for (int y = 0; y < fit.contentHeight; ++y) {
        float* row = out.row(fit.offsetY + y);
        for (int x = 0; x < fit.contentWidth; ++x) {
            Color sum(0, 0, 0, 0);
            for (int ty = 0; ty < tapsY; ++ty) {
                const float sy = float((double(y) + (double(ty) + 0.5) / double(tapsY)) * stepY);
                for (int tx = 0; tx < tapsX; ++tx) {
                    const float sx = float((double(x) + (double(tx) + 0.5) / double(tapsX)) * stepX);
                    sum = sum + source.sample(sx, sy);
                }
            }
            const int o = (fit.offsetX + x) * 4;
            row[o + 0] = sum.r / taps;
            row[o + 1] = sum.g / taps;
            row[o + 2] = sum.b / taps;
            row[o + 3] = sum.a / taps;
        }
    }
    return out;
}

} // namespace qd
