# FilmDraft Pro 2027 - the editing program on DraftUI (Win32 + Direct2D + DirectWrite), talking to the engine
# through the C API only (EffectDraftCore.dll). The JSON the API returns is read with the engine's JSON source,
# compiled into the program (the DLL exports no C++).
# The interface: drawing, input, commands, the workspace (no window system in it).
add_library(filmdraft2027_ui STATIC ui/Editor.cpp ui/Frame.cpp ui/FirstRun.cpp ui/Panels.cpp ui/EffectControls.cpp ui/PanelsMore.cpp ui/Dialogs.cpp ui/Modes.cpp ui/ColorAudio.cpp ui/Graphics.cpp ui/PrefsPages.cpp ui/EffectsPanel.cpp ui/MorePanels.cpp ui/Shortcuts.cpp ui/Palette.cpp ui/Tooltips.cpp ui/AccountUi.cpp ui/TrimMode.cpp ui/ReferenceMonitor.cpp ui/Multicam.cpp ui/MonitorButtons.cpp ui/ClipDialogs.cpp ui/LinkMedia.cpp ui/CrashRecovery.cpp ui/TitleEdit.cpp ui/Ui.cpp ui/Motion.cpp)
target_include_directories(filmdraft2027_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ui ${PROJECT_SOURCE_DIR}/sdk/include
  ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(filmdraft2027_ui PUBLIC draftui QassimzDraftCore)
# Sign-in (ui/AccountUi.cpp, docs/ACCOUNT_API.md): the release build opens only signed in to the account server.
option(QD_REQUIRE_SIGN_IN "FilmDraft Pro opens only signed in (release builds)" OFF)
set(QD_ACCOUNT_SERVER "" CACHE STRING "The EffectDraft account server (https://...), empty until it exists")
target_compile_definitions(filmdraft2027_ui PRIVATE QD_ACCOUNT_SERVER="${QD_ACCOUNT_SERVER}")
# ui/Version.h is the one copy of the product version. The tests read the splash board and the installer script from
# the source tree to prove the three agree, so the interface carries the path to it.
target_compile_definitions(filmdraft2027_ui PUBLIC FILMDRAFT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(QD_REQUIRE_SIGN_IN)
  target_compile_definitions(filmdraft2027_ui PRIVATE QD_REQUIRE_SIGN_IN=1)
endif()
target_compile_features(filmdraft2027_ui PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(filmdraft2027_ui PRIVATE /W4 /utf-8)
  target_compile_definitions(filmdraft2027_ui PRIVATE NOMINMAX)
else()
  target_compile_options(filmdraft2027_ui PRIVATE -Wall -Wextra)
endif()

# The version resource is generated, not written. ui/Version.h is the one copy of the product version; a second copy
# in a resource script is exactly the drift filmdraft2027_version_is_one_string exists to catch, and it is the copy
# Explorer shows, so it is the one a person reads. The parse and the generation sit above the Windows guard on
# purpose: every configure, on every platform and in every job, fails here if ui/Version.h stops holding
# FILMDRAFT_VERSION "major.minor.patch" or if its numbers stop agreeing with that string.
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/ui/Version.h FILMDRAFT_VERSION_DEFINES REGEX "^#define FILMDRAFT_VERSION")
string(JOIN "\n" FILMDRAFT_VERSION_DEFINES_TEXT ${FILMDRAFT_VERSION_DEFINES})
string(REGEX MATCH "FILMDRAFT_VERSION \"([0-9]+)\\.([0-9]+)\\.([0-9]+)\"" _fd_version "${FILMDRAFT_VERSION_DEFINES_TEXT}")
if(NOT CMAKE_MATCH_1)
  message(FATAL_ERROR "apps/filmdraft-2027/ui/Version.h has no FILMDRAFT_VERSION \"major.minor.patch\"")
endif()
set(FILMDRAFT_VERSION_MAJOR ${CMAKE_MATCH_1})
set(FILMDRAFT_VERSION_MINOR ${CMAKE_MATCH_2})
set(FILMDRAFT_VERSION_PATCH ${CMAKE_MATCH_3})
set(FILMDRAFT_VERSION_STRING "${FILMDRAFT_VERSION_MAJOR}.${FILMDRAFT_VERSION_MINOR}.${FILMDRAFT_VERSION_PATCH}")
foreach(_fd_part MAJOR MINOR PATCH)
  string(REGEX MATCH "#define FILMDRAFT_VERSION_${_fd_part} +([0-9]+)" _fd_define "${FILMDRAFT_VERSION_DEFINES_TEXT}")
  set(_fd_value "${CMAKE_MATCH_1}")
  if(_fd_value STREQUAL "")
    message(FATAL_ERROR "ui/Version.h has no FILMDRAFT_VERSION_${_fd_part}")
  endif()
  if(NOT _fd_value STREQUAL "${FILMDRAFT_VERSION_${_fd_part}}")
    message(FATAL_ERROR "ui/Version.h disagrees with itself: FILMDRAFT_VERSION is ${FILMDRAFT_VERSION_STRING} but "
                        "FILMDRAFT_VERSION_${_fd_part} is ${_fd_value}")
  endif()
endforeach()
set(FILMDRAFT_APP_ICON ${CMAKE_CURRENT_SOURCE_DIR}/assets/filmdraftpro.ico)
set(FILMDRAFT2027_RC ${CMAKE_CURRENT_BINARY_DIR}/FilmDraftPro2027.rc)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/FilmDraftPro2027.rc.in ${FILMDRAFT2027_RC} @ONLY)

if(NOT (WIN32 AND MSVC AND QD_BUILD_APPS))
  return()
endif()

add_executable(FilmDraftPro2027 WIN32
  main.cpp
  ${FILMDRAFT2027_RC}
  ${PROJECT_SOURCE_DIR}/engine/src/core/Json.cpp
  ${PROJECT_SOURCE_DIR}/cmake/utf8.manifest)
# Beside EffectDraftCore.dll and the FFmpeg DLLs, so it starts straight from the build folder.
set_target_properties(FilmDraftPro2027 PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_link_libraries(FilmDraftPro2027 PRIVATE filmdraft2027_ui QassimzDraftCore draftui shell32 ole32 user32 dwmapi windowscodecs winhttp crypt32 dbghelp)
target_include_directories(FilmDraftPro2027 PRIVATE ${PROJECT_SOURCE_DIR}/sdk/include ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(FilmDraftPro2027 PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(FilmDraftPro2027 PRIVATE /W4 /utf-8)
# Symbols for a crash report. A minidump from a user names a module and an offset; without the .pdb of that exact
# build the offset cannot be turned into a function, so every build keeps one beside the program (never installed).
target_compile_options(FilmDraftPro2027 PRIVATE /Zi)
target_link_options(FilmDraftPro2027 PRIVATE /DEBUG)
# The interface fonts beside the program (build and install).
add_custom_command(TARGET FilmDraftPro2027 POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${DRAFTUI_FONTS_DIR} $<TARGET_FILE_DIR:FilmDraftPro2027>/fonts
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/draftui/boards $<TARGET_FILE_DIR:FilmDraftPro2027>/boards
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/draftui/tokens $<TARGET_FILE_DIR:FilmDraftPro2027>/tokens
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/draftui/icons $<TARGET_FILE_DIR:FilmDraftPro2027>/icons
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/draftui/menus $<TARGET_FILE_DIR:FilmDraftPro2027>/menus
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/draftui/fx $<TARGET_FILE_DIR:FilmDraftPro2027>/fx)
install(TARGETS FilmDraftPro2027 RUNTIME DESTINATION "${QD_INSTALL_APP_DIR}")
install(DIRECTORY ${DRAFTUI_FONTS_DIR}/ DESTINATION "${QD_INSTALL_APP_DIR}/fonts")
# The screens: the FilmDraft Pro 2027 design boards as drawing lists (tools/draftui/extract_boards.py).
install(DIRECTORY ${PROJECT_SOURCE_DIR}/draftui/boards/ DESTINATION "${QD_INSTALL_APP_DIR}/boards")
# Sizes and colour themes (md_tokens.json): the base of DraftUI.
install(DIRECTORY ${PROJECT_SOURCE_DIR}/draftui/tokens/ DESTINATION "${QD_INSTALL_APP_DIR}/tokens")
# The design's icon set (SVG, drawn in the theme's colours) and the menus made from the boards.
install(DIRECTORY ${PROJECT_SOURCE_DIR}/draftui/icons/ DESTINATION "${QD_INSTALL_APP_DIR}/icons")
install(DIRECTORY ${PROJECT_SOURCE_DIR}/draftui/menus/ DESTINATION "${QD_INSTALL_APP_DIR}/menus")
# The 83 FX-* boards read into one file (tools/draftui/extract_fx.py): every effect's description, icon and rows.
install(DIRECTORY ${PROJECT_SOURCE_DIR}/draftui/fx/ DESTINATION "${QD_INSTALL_APP_DIR}/fx")
# The file types' icons (boards FileIcons / FxFileIcons, made by tools/draftui/make_file_icons.py).
install(DIRECTORY ${PROJECT_SOURCE_DIR}/installer/icons/ DESTINATION "${QD_INSTALL_APP_DIR}/filetypes" FILES_MATCHING PATTERN "*.ico")
