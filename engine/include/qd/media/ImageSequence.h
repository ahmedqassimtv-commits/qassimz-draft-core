#pragma once
// Draft Core (EffectDraft Space) - image sequences: one still per frame, numbered, in a folder.
#include <cstdint>
#include <string>
#include <vector>

#include "qd/image/Image.h"
#include "qd/media/ExportFormats.h"
#include "qd/media/Media.h"

namespace qd {

// How a sequence of stills is named and written.
struct ImageSequenceSettings {
    std::string directory;   // where the frames go (created if it is not there)
    std::string baseName;    // "Sequence 01" -> Sequence 01_0001.png
    std::string extension;   // ".png" / ".tif" / ".jpg" / ".exr"
    int startNumber = 1;     // the first frame's number (Premiere starts at 1)
    int digits = 4;          // zero padding: 0001
    int bitDepth = 8;        // PNG and TIFF: 8 or 16 (EXR is always float)
    int quality = 92;        // JPEG, 1..100
};

// The path of the frame with this index (0 = the first frame written). Pure, so the naming is testable without
// writing anything: <directory>/<baseName>_<startNumber + index, zero padded>.<extension>.
std::string imageSequencePath(const ImageSequenceSettings& s, int64_t index);

// One frame as a still file. The directory is created when it is missing; an extension no still writer knows is
// refused before anything is written.
Result<void> writeImageSequenceFrame(const Image& frame, const ImageSequenceSettings& s, int64_t index);

// The still formats a sequence can be written in: PNG, TIFF, JPEG, OpenEXR - with what this build can write.
const std::vector<ExportFormat>& sequenceExportFormats();
const ExportFormat* findSequenceExportFormat(const std::string& id);

} // namespace qd
