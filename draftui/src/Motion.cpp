#include "draftui/Motion.h"

#include <cstdlib>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace draftui {

bool reducedMotion() {
    // Read every time: a person can turn it on for one run, and a test can turn it on and off around a check.
    for (const char* name : {"DRAFTUI_REDUCED_MOTION", "FILMDRAFT_REDUCED_MOTION"})
        if (const char* forced = std::getenv(name); forced && *forced) return std::string(forced) != "0";
#ifdef _WIN32
    BOOL on = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return on == FALSE;
#endif
    return false;
}

}  // namespace draftui
