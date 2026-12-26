# FilmDraft Pro 2027 - the editing program on DraftUI (Win32 + Direct2D + DirectWrite), talking to the engine
# through the C API only (EffectDraftCore.dll). The JSON the API returns is read with the engine's JSON source,
# compiled into the program (the DLL exports no C++).
# The interface: drawing, input, commands, the workspace (no window system in it).
add_library(filmdraft2027_ui STATIC ui/Editor.cpp ui/Frame.cpp ui/FirstRun.cpp ui/Arabic.cpp ui/ArabicEffects.cpp ui/Panels.cpp ui/PropertiesPanel.cpp ui/EffectControls.cpp ui/PanelsMore.cpp ui/Dialogs.cpp ui/Modes.cpp ui/ColorAudio.cpp ui/LumetriPanel.cpp ui/ColorMode.cpp ui/ColorMasks.cpp ui/Graphics.cpp ui/GraphicLayers.cpp ui/PrefsPages.cpp ui/EffectsPanel.cpp ui/MorePanels.cpp ui/Shortcuts.cpp ui/Palette.cpp ui/Tooltips.cpp ui/AccountUi.cpp ui/Workspace.cpp ui/TimelineEdit.cpp ui/TimelineClips.cpp ui/TimelineLines.cpp ui/SpeedLines.cpp ui/KeyLines.cpp ui/PictureHands.cpp ui/KeyGraph.cpp ui/Transitions.cpp ui/TransitionControls.cpp ui/TrackHeader.cpp ui/TrimMode.cpp ui/ReferenceMonitor.cpp ui/Comparison.cpp ui/MenuRows.cpp ui/SequenceTools.cpp ui/SoundRack.cpp ui/ProjectJobs.cpp ui/PanelOptions.cpp ui/EffectPresets.cpp ui/ImportWays.cpp ui/EditView.cpp ui/Multicam.cpp ui/MonitorButtons.cpp ui/ClipDialogs.cpp ui/LinkMedia.cpp ui/CrashRecovery.cpp ui/Ui.cpp ui/Moves.cpp ui/AcceptanceScript.cpp ui/EffectsSweep.cpp ui/TitleEdit.cpp ui/ViewCommands.cpp ui/ProjectTools.cpp ui/ItemCommands.cpp ui/Transcription.cpp ui/Sequences.cpp ui/FieldEdit.cpp ui/Floating.cpp ui/FxNames.cpp ui/ColourPicker.cpp ui/MonitorLook.cpp ui/TrackMixer.cpp ui/SoundWindow.cpp ui/SoundGraphs.cpp ui/EssentialSound.cpp ui/SearchPanel.cpp ui/Remix.cpp ui/SpectralPanel.cpp ui/MediaBrowser.cpp)
target_include_directories(filmdraft2027_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ui ${PROJECT_SOURCE_DIR}/sdk/include
  ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(filmdraft2027_ui PUBLIC draftui EffectDraftCore)
# Sign-in (ui/AccountUi.cpp, docs/ACCOUNT_API.md): the release build opens only signed in to the account server.
option(QD_REQUIRE_SIGN_IN "FilmDraft Pro opens only signed in (release builds)" OFF)
set(QD_ACCOUNT_SERVER "" CACHE STRING "The Draft Space account server (https://...), empty until it exists")
# The acceptance hooks the picture checks drive: FILMDRAFT_SHOT, FILMDRAFT_SCRIPT, FILMDRAFT_CLICK and the rest. Off
# by default, so a build that ships has no environment variable that can steer the interface. The picture steps run a
# build configured with this on, which is the only difference between that build and the shipped one.
option(QD_UI_TEST_SEAMS "Compile the acceptance hooks the picture checks drive (never in a shipped build)" OFF)
if(QD_UI_TEST_SEAMS)
  target_compile_definitions(filmdraft2027_ui PUBLIC QD_UI_TEST_SEAMS=1)
endif()
target_compile_definitions(filmdraft2027_ui PRIVATE QD_ACCOUNT_SERVER="${QD_ACCOUNT_SERVER}")
# ui/Version.h is the one copy of the product version. The tests read the splash board and the installer script from
# the source tree to prove the three agree, so the interface carries the path to it.
target_compile_definitions(filmdraft2027_ui PUBLIC FILMDRAFT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(QD_REQUIRE_SIGN_IN)
  target_compile_definitions(filmdraft2027_ui PRIVATE QD_REQUIRE_SIGN_IN=1)
endif()
# The UI test seams: FILMDRAFT_SHOT, FILMDRAFT_SCRIPT, FILMDRAFT_CLICK and the rest of that family let a run drive the
# program from outside - take a picture, run a script that imports media and presses controls, click a control. That
# belongs to the builds that test the program, not to the one a person installs, so it is an option that defaults off
# and the test and CI builds turn on. In a build without it every one of those names reads as unset.
# The option sits at the top level of this file, not inside a branch: CMake only reads a -D for a name that some
# option() or cache set declares, and a configure that never reaches the declaration reports it as "not used by the
# project" and builds with the seams off - which is how the first version of this change broke every picture step.
option(QD_UI_TEST_SEAMS "Compile the UI test seams into the program (pictures, scripts, clicks)" OFF)
if (QD_UI_TEST_SEAMS)
  target_compile_definitions(filmdraft2027_ui PUBLIC QD_UI_TEST_SEAMS=1)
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
set(FILMDRAFT_FILE_ICONS ${PROJECT_SOURCE_DIR}/installer/icons)  # what Explorer shows for the program's own files
set(FILMDRAFT2027_RC ${CMAKE_CURRENT_BINARY_DIR}/FilmDraftPro2027.rc)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/FilmDraftPro2027.rc.in ${FILMDRAFT2027_RC} @ONLY)

# The interface into pictures, with a list of the texts that do not fit (developers, Linux; see draftui/CMakeLists.txt).
if(QD_UI_PICTURES AND NOT WIN32)
  add_executable(qd-ui-pictures ${PROJECT_SOURCE_DIR}/tools/draftui/ui_pictures.cpp)
  target_link_libraries(qd-ui-pictures PRIVATE filmdraft2027_ui qd_core EffectDraftCore)
  target_include_directories(qd-ui-pictures PRIVATE ${PROJECT_SOURCE_DIR}/draftui/src)
  target_compile_definitions(qd-ui-pictures PRIVATE QD_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    QD_APP_FONTS="${DRAFTUI_APP_FONTS_DIR}")
endif()

if(NOT (WIN32 AND MSVC AND QD_BUILD_APPS))
  return()
endif()

add_executable(FilmDraftPro2027 WIN32
  main.cpp
  FileTypes_win.cpp
  ../shared/StartWindow_win.cpp
  ${FILMDRAFT2027_RC}
  ${PROJECT_SOURCE_DIR}/engine/src/core/Json.cpp
  ${PROJECT_SOURCE_DIR}/cmake/utf8.manifest)
# Beside EffectDraftCore.dll and the FFmpeg DLLs, so it starts straight from the build folder.
set_target_properties(FilmDraftPro2027 PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_link_libraries(FilmDraftPro2027 PRIVATE filmdraft2027_ui EffectDraftCore draftui shell32 ole32 user32 dwmapi windowscodecs winhttp crypt32 dbghelp)
target_include_directories(FilmDraftPro2027 PRIVATE ${PROJECT_SOURCE_DIR}/sdk/include ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(FilmDraftPro2027 PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(FilmDraftPro2027 PRIVATE /W4 /utf-8)
# Symbols for a crash report. A minidump from a user names a module and an offset; without the .pdb of that exact
# build the offset cannot be turned into a function, so every build keeps one beside the program (never installed).
target_compile_options(FilmDraftPro2027 PRIVATE /Zi)
target_link_options(FilmDraftPro2027 PRIVATE /DEBUG)
# The interface fonts beside the program (build and install).
# Only what changed: a file that is the same is not written again, so a font some program holds open does not stop the build.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.26)
  set(QD_COPY_TREE copy_directory_if_different)
else()
  set(QD_COPY_TREE copy_directory)
endif()
add_custom_command(TARGET FilmDraftPro2027 POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E ${QD_COPY_TREE} ${DRAFTUI_APP_FONTS_DIR} $<TARGET_FILE_DIR:FilmDraftPro2027>/fonts
  COMMAND ${CMAKE_COMMAND} -E ${QD_COPY_TREE} ${PROJECT_SOURCE_DIR}/draftui/boards $<TARGET_FILE_DIR:FilmDraftPro2027>/boards
  COMMAND ${CMAKE_COMMAND} -E ${QD_COPY_TREE} ${PROJECT_SOURCE_DIR}/draftui/tokens $<TARGET_FILE_DIR:FilmDraftPro2027>/tokens
  COMMAND ${CMAKE_COMMAND} -E ${QD_COPY_TREE} ${PROJECT_SOURCE_DIR}/draftui/icons $<TARGET_FILE_DIR:FilmDraftPro2027>/icons
  COMMAND ${CMAKE_COMMAND} -E ${QD_COPY_TREE} ${PROJECT_SOURCE_DIR}/draftui/menus $<TARGET_FILE_DIR:FilmDraftPro2027>/menus
  COMMAND ${CMAKE_COMMAND} -E ${QD_COPY_TREE} ${PROJECT_SOURCE_DIR}/draftui/fx $<TARGET_FILE_DIR:FilmDraftPro2027>/fx)
install(TARGETS FilmDraftPro2027 RUNTIME DESTINATION "${QD_INSTALL_APP_DIR}")
# The interface, sealed (owner, 20 Dec 2026: like Adobe, nothing of the interface is a loose file the user can open).
# The screens (boards), sizes and themes (tokens), icons, menus, effect specs and fonts are packed by qd-pack into one
# ui.edpak, encrypted and authenticated under this build's key (draftui/ResourcePack.h); the program mounts it at
# start. The build folder keeps the loose copies above for development. The font licences stay readable beside it.
# The glob stays inside draftui/ (a glob naming the source root is refused by check_encoder_boundary.py).
set(_draftui_dir ${PROJECT_SOURCE_DIR}/draftui)
file(GLOB_RECURSE _ui_inputs CONFIGURE_DEPENDS
  ${DRAFTUI_APP_FONTS_DIR}/* ${_draftui_dir}/boards/* ${_draftui_dir}/tokens/*
  ${_draftui_dir}/icons/* ${_draftui_dir}/menus/* ${_draftui_dir}/fx/*)
set(_ui_pack ${CMAKE_CURRENT_BINARY_DIR}/ui.edpak)
add_custom_command(OUTPUT ${_ui_pack}
  COMMAND $<TARGET_FILE:qd-pack> ${_ui_pack}
    fonts=${DRAFTUI_APP_FONTS_DIR} boards=${PROJECT_SOURCE_DIR}/draftui/boards tokens=${PROJECT_SOURCE_DIR}/draftui/tokens
    icons=${PROJECT_SOURCE_DIR}/draftui/icons menus=${PROJECT_SOURCE_DIR}/draftui/menus fx=${PROJECT_SOURCE_DIR}/draftui/fx
  DEPENDS qd-pack ${_ui_inputs}
  COMMENT "Sealing the interface into ui.edpak"
  VERBATIM)
add_custom_target(filmdraft2027_ui_pack ALL DEPENDS ${_ui_pack})
install(FILES ${_ui_pack} DESTINATION "${QD_INSTALL_APP_DIR}")
install(DIRECTORY ${DRAFTUI_APP_FONTS_DIR}/ DESTINATION "${QD_INSTALL_APP_DIR}/licenses/fonts" FILES_MATCHING PATTERN "*.txt")
# The file types' icons (boards FileIcons / FxFileIcons, made by tools/draftui/make_file_icons.py).
install(DIRECTORY ${PROJECT_SOURCE_DIR}/installer/icons/ DESTINATION "${QD_INSTALL_APP_DIR}/filetypes" FILES_MATCHING PATTERN "*.ico")
