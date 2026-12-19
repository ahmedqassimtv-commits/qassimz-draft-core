#include "Motion.h"

#include <cstdlib>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fd {

bool reducedMotion() {
    // Read every time: a person can turn it on for one run, and a test can turn it on and off around a check.
    if (const char* forced = std::getenv("FILMDRAFT_REDUCED_MOTION"); forced && std::string(forced) != "0") return true;
#ifdef _WIN32
    BOOL on = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return on == FALSE;
#endif
    return false;
}

}  // namespace fd
