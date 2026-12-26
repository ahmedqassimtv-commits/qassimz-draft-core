#include "draftui/Motion.h"

#include <atomic>
#include <cstdlib>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace draftui {

namespace {
std::atomic<int> g_chosen{-1};
}

void reduceMotion(bool less) { g_chosen = less ? 1 : 0; }

bool reducedMotion() {
    // Read every time: a person can turn it on for one run, and a test can turn it on and off around a check.
    for (const char* name : {"DRAFTUI_REDUCED_MOTION", "FILMDRAFT_REDUCED_MOTION"})
        if (const char* forced = std::getenv(name); forced && *forced) return std::string(forced) != "0";
    if (const int chosen = g_chosen; chosen >= 0) return chosen == 1;
#ifdef _WIN32
    BOOL on = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return on == FALSE;
#endif
    return false;
}

}  // namespace draftui
