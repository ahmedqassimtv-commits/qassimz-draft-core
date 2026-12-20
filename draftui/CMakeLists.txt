# DraftUI - the interface library of the Draft programs (FilmDraft Pro 2027 first, then EffectDraft Space and the
# others): Win32 windows, Direct2D drawing, DirectWrite text, the FilmDraft Pro 2027 design tokens.
add_library(draftui STATIC
  src/Controls.cpp
  src/Board.cpp
  src/Theme.cpp
  src/Fonts.cpp
  src/Menu.cpp
  $<IF:$<BOOL:${WIN32}>,src/Canvas_win.cpp,src/Canvas_other.cpp>
  $<IF:$<BOOL:${WIN32}>,src/Menu_win.cpp,src/Menu_other.cpp>)
target_include_directories(draftui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_features(draftui PUBLIC cxx_std_20)
if(WIN32)
  target_link_libraries(draftui PUBLIC d2d1 dwrite windowscodecs ole32 shlwapi user32 dwmapi)
  target_compile_definitions(draftui PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
endif()
if(MSVC)
  target_compile_options(draftui PRIVATE /W4 /utf-8)
else()
  target_compile_options(draftui PRIVATE -Wall -Wextra)
endif()
# The interface fonts (Barlow, Azeret Mono, Vazirmatn, and ZT Nature as a choice) with their licences, for tests and for the installed programs.
set(DRAFTUI_FONTS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/fonts CACHE INTERNAL "DraftUI fonts")
