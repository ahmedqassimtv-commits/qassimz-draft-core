#pragma once
// The product's version, in one place. The splash board draws "Version 27.0.1" (draftui/boards/Splash.json); the
// About dialog, the system-info text, the account client and the installer all read this, and
// filmdraft2027_version_is_one_string fails if any of them drifts. The engine keeps its own version (qd_version):
// that is the DLL's, and it is reported as the engine's, never as the program's.
#ifndef QD_VERSION_STRING
#error "the product version comes from CMake (project VERSION); QD_VERSION_STRING must be defined"
#endif
#define FILMDRAFT_VERSION QD_VERSION_STRING
