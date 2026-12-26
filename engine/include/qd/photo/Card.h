#pragma once
// Draft Core engine - photo work on the graphics card: layers put together for the window, and the filters that take
// long. The processor's own code (Compositor.cpp, Filters.cpp) stays the reference and does whatever the card says no
// to; a value may come out one step of 255 away, where the last place of a division differs. What is saved, exported
// or written into a layer by anything but these filters is always the processor's.
#include <string>

namespace qd::photo::card {

// From here on the shared device (gpu::defaultDeviceIfReady) helps wherever it pays; false: the processor alone. It is
// never created here, since that waits on the driver.
void use(bool on);
bool inUse();       // on, and there is a device
bool everyJob();    // tests: also what is too small to pay
void setEveryJob(bool on);
struct Work { long long flattened = 0, filtered = 0, refused = 0; };
Work done();        // since the start

} // namespace qd::photo::card
