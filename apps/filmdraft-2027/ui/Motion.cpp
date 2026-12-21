#include "Motion.h"

#include <cstdlib>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fd {

bool reducedMotion() {
    // Read every time: a person can turn it on for one run, and a test can turn it on and off around a check. "0" is
    // an override the other way as well, so a machine whose Windows settings turn animations off can still be asked to
    // show them - without that, a check of the timing curve could only pass on a machine that happens to animate.
    if (const char* forced = std::getenv("FILMDRAFT_REDUCED_MOTION"); forced && *forced) return std::string(forced) != "0";
#ifdef _WIN32
    BOOL on = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return on == FALSE;
#endif
    return false;
}

}  // namespace fd
