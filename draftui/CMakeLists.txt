# DraftUI - the interface library of the Draft programs (FilmDraft Pro 2027 first, then EffectDraft Suite and the
# others): Win32 windows, Direct2D drawing, DirectWrite text, the FilmDraft Pro 2027 design tokens.
# QD_UI_PICTURES (a developer's Linux machine): draws the interface with cairo, so it can be looked at and searched for
# texts that do not fit without a Windows machine. Off everywhere else; nothing that ships is built with it.
option(QD_UI_PICTURES "Draw the interface into pictures on Linux (developers only)" OFF)
if(WIN32)
  set(DRAFTUI_CANVAS src/Canvas_win.cpp)
elseif(QD_UI_PICTURES)
  set(DRAFTUI_CANVAS src/Canvas_pictures.cpp)
else()
  set(DRAFTUI_CANVAS src/Canvas_other.cpp)
endif()
add_library(draftui STATIC
  ${DRAFTUI_CANVAS}
  src/Controls.cpp
  src/Gauges.cpp
  src/Board.cpp
  src/Theme.cpp
  src/ResourcePack.cpp
  src/Assets.cpp
  src/Fonts.cpp
  src/Motion.cpp
  src/Flow.cpp
  src/Menu.cpp
  src/Opening.cpp
  src/StartTimes.cpp
  src/Widgets.cpp
  $<$<BOOL:${WIN32}>:src/StartWindow_win.cpp>
  $<IF:$<BOOL:${WIN32}>,src/Menu_win.cpp,src/Menu_other.cpp>)
target_include_directories(draftui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/engine/include)
# qcore-base carries the input limits every door reads (qcore/base/input_limits.hpp); the asset reader is one of them.
# The header is header-only, so the folder is all draftui needs - and qcore is added after draftui in the top-level
# project, so naming the target here would fail at configure time.
target_include_directories(draftui PUBLIC ${PROJECT_SOURCE_DIR}/qcore/engine/qcore-base/include)
target_compile_features(draftui PUBLIC cxx_std_20)
if(WIN32)
  target_link_libraries(draftui PUBLIC d2d1 d3d11 dxgi dwrite windowscodecs ole32 shlwapi user32 dwmapi)
  target_compile_definitions(draftui PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
endif()
if(MSVC)
  target_compile_options(draftui PRIVATE /W4 /utf-8)
else()
  target_compile_options(draftui PRIVATE -Wall -Wextra)
endif()
# The interface fonts (Barlow, Azeret Mono, Vazirmatn, and ZT Nature as a choice) with their licences, for tests and for the installed programs.
set(DRAFTUI_FONTS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/fonts CACHE INTERNAL "DraftUI fonts")
# Thmanyah Sans, the interface font (owner, 24 Dec 2026). Its licence allows it inside a program only packed or
# encrypted and forbids putting the files anywhere they can be downloaded, so they are never in this repository: a
# build that ships it is given the folder of the official .otf files, and only the sealed pack carries them.
set(QD_HOUSE_FONTS "$ENV{QD_HOUSE_FONTS}" CACHE PATH "Folder of Thmanyah Sans .otf files and their licence; empty = Barlow, Azeret Mono and Vazirmatn")
file(GLOB _house_fonts CONFIGURE_DEPENDS "${DRAFTUI_FONTS_DIR}/*")
if(NOT QD_HOUSE_FONTS STREQUAL "")
  file(GLOB _house CONFIGURE_DEPENDS "${QD_HOUSE_FONTS}/thmanyahsans-*.otf" "${QD_HOUSE_FONTS}/*.txt")
  foreach(_weight Regular Medium Bold)
    if(NOT EXISTS "${QD_HOUSE_FONTS}/thmanyahsans-${_weight}.otf")
      message(FATAL_ERROR "QD_HOUSE_FONTS has no thmanyahsans-${_weight}.otf")
    endif()
  endforeach()
  list(APPEND _house_fonts ${_house})
endif()
set(DRAFTUI_APP_FONTS_DIR ${CMAKE_CURRENT_BINARY_DIR}/app-fonts CACHE INTERNAL "The fonts a program is built with")
file(REMOVE_RECURSE ${DRAFTUI_APP_FONTS_DIR})
file(COPY ${_house_fonts} DESTINATION ${DRAFTUI_APP_FONTS_DIR})

# --- The sealed resource pack (.edpak) -----------------------------------------------------------------------------
# The key: a release build passes the secret as -DQD_EDPAK_KEY=<64 hex digits> (or the EDPAK_KEY environment
# variable); any other build uses a development key, so a development pack never opens in a release program.
# The key is stored masked with bytes drawn at configure time, so it is not one readable run in the binary.
set(QD_EDPAK_KEY "$ENV{EDPAK_KEY}" CACHE STRING "Resource pack key, 64 hex digits (release builds); empty = development key")
if(QD_EDPAK_KEY STREQUAL "")
  string(SHA256 _edpak_key "EffectDraft DraftUI development resource pack key")
else()
  string(TOLOWER "${QD_EDPAK_KEY}" _edpak_key)
  if(NOT _edpak_key MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "QD_EDPAK_KEY must be 64 hex digits")
  endif()
  string(LENGTH "${_edpak_key}" _edpak_len)
  if(NOT _edpak_len EQUAL 64)
    message(FATAL_ERROR "QD_EDPAK_KEY must be 64 hex digits")
  endif()
endif()
# The mask is drawn once from a seed taken from the key, so the same key always gives the same header (no rebuild
# on every configure).
string(SUBSTRING "${_edpak_key}" 0 7 _seedhex)
math(EXPR _seed "0x${_seedhex}")
string(RANDOM LENGTH 64 ALPHABET 0123456789abcdef RANDOM_SEED ${_seed} _maskhex)
set(_masked "")
set(_mask "")
foreach(i RANGE 0 31)
  math(EXPR _at "${i} * 2")
  string(SUBSTRING "${_edpak_key}" ${_at} 2 _hex)
  math(EXPR _byte "0x${_hex}")
  string(SUBSTRING "${_maskhex}" ${_at} 2 _mhex)
  math(EXPR _m "0x${_mhex}")
  math(EXPR _x "${_byte} ^ ${_m}")
  list(APPEND _masked "${_x}")
  list(APPEND _mask "${_m}")
endforeach()
string(REPLACE ";" "," _masked "${_masked}")
string(REPLACE ";" "," _mask "${_mask}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/generated/edpak_key.h.in
  "#pragma once\n#define QD_EDPAK_KEY_MASKED ${_masked}\n#define QD_EDPAK_KEY_MASK ${_mask}\n")
configure_file(${CMAKE_CURRENT_BINARY_DIR}/generated/edpak_key.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/edpak_key.h COPYONLY)
target_include_directories(draftui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
if(WIN32)
  if(NOT TARGET unofficial-sodium::sodium)
    find_package(unofficial-sodium CONFIG REQUIRED)
  endif()
  target_link_libraries(draftui PRIVATE unofficial-sodium::sodium)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(DRAFTUI_SODIUM REQUIRED IMPORTED_TARGET libsodium)
  target_link_libraries(draftui PRIVATE PkgConfig::DRAFTUI_SODIUM)
endif()

# qd-pack: seals interface folders into an .edpak (used by a release's install step).
add_executable(qd-pack tools/qd_pack.cpp)
target_link_libraries(qd-pack PRIVATE draftui)

if(QD_UI_PICTURES AND NOT WIN32)
  pkg_check_modules(DRAFTUI_PICTURES REQUIRED IMPORTED_TARGET pangocairo pangoft2 librsvg-2.0 gdk-pixbuf-2.0 fontconfig)
  target_link_libraries(draftui PRIVATE PkgConfig::DRAFTUI_PICTURES)
  target_compile_definitions(draftui PUBLIC QD_UI_PICTURES=1)
endif()
