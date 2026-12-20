#pragma once
// Draft Core (Qassimz Draft) - fitting the picture into the frame size a format requires.
//
// Some formats are not "a container and a coding": they are a shape. A DV file is 720x480 (NTSC) or 720x576 (PAL)
// and an XDCAM HD file is 1920x1080, and an encoder handed any other size writes nothing or writes something no deck
// will take. So a row in the export list carries the size it needs, and a sequence of another size is fitted into
// it: scaled to the largest size that fits, keeping its aspect, with black where it does not reach. Nothing is ever
// cropped - cutting the edges off someone's picture to fill a frame is the one thing a scale-and-pad export must
// never do.
#include "qd/image/Image.h"

namespace qd {

struct ExportFit {
    int width = 0;           // the file's frame size
    int height = 0;
    int contentWidth = 0;    // the picture inside it
    int contentHeight = 0;
    int offsetX = 0;         // where the picture starts; black bars fill the rest
    int offsetY = 0;
    double scale = 1.0;      // the picture's size divided by the source's
    bool scaled = false;     // false: the source already has the file's size and is written as it is
};

// The plan for one export: pure, so the rule above is a test rather than a promise. sourceWidth/sourceHeight are the
// sequence's; targetWidth/targetHeight the row's (0 means "the sequence's own", which is never scaled).
ExportFit planExportFit(int sourceWidth, int sourceHeight, int targetWidth, int targetHeight);

// The source fitted into the plan: scaled (averaged when it shrinks, sampled bilinearly when it grows) and centred
// on opaque black. Returns the source unchanged when the plan says it is not scaled.
Image fitExportFrame(const Image& source, const ExportFit& fit);

} // namespace qd
