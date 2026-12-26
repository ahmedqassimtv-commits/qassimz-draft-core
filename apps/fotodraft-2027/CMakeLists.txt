# FotoDraft 2027 - the photo editor on DraftUI (Win32 + Direct2D + DirectWrite), talking to the engine through the C API
# only (sdk/include/qassimz/draft_photo.h). The interface is a library, built and tested on every platform; the program
# around it is Windows only. interface.json holds the menus, tools and shortcuts, and the web page reads the same file.
add_library(fotodraft2027_ui STATIC ui/Spec.cpp ui/Editor.cpp ui/Tools.cpp ui/Frame.cpp ui/Panels.cpp ui/Brushes.cpp ui/Type.cpp ui/Gallery.cpp ui/Liquify.cpp ui/Raw.cpp ui/RawMore.cpp ui/Plugins.cpp ui/Dialogs.cpp
  ui/Dock.cpp ui/Home.cpp ui/Jobs.cpp ui/Motion.cpp ui/Sheets.cpp ui/Style.cpp ui/Views.cpp ../shared/Opening.cpp)
target_include_directories(fotodraft2027_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ui ${CMAKE_CURRENT_SOURCE_DIR}/../shared ${PROJECT_SOURCE_DIR}/sdk/include
  ${PROJECT_SOURCE_DIR}/engine/include)
target_link_libraries(fotodraft2027_ui PUBLIC draftui EffectDraftCore)
target_compile_features(fotodraft2027_ui PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(fotodraft2027_ui PRIVATE /W4 /utf-8)
  target_compile_definitions(fotodraft2027_ui PRIVATE NOMINMAX)
else()
  target_compile_options(fotodraft2027_ui PRIVATE -Wall -Wextra)
endif()

# For developers: what the hand waits for, in numbers, and the interface as a picture without Windows (see
# docs/plans/FOTODRAFT.md). Neither is part of a normal build.
add_executable(foto-bench EXCLUDE_FROM_ALL ${PROJECT_SOURCE_DIR}/tools/fotodraft/foto_bench.cpp)
target_link_libraries(foto-bench PRIVATE EffectDraftCore)
target_include_directories(foto-bench PRIVATE ${PROJECT_SOURCE_DIR}/sdk/include)
target_compile_features(foto-bench PRIVATE cxx_std_20)
if(WIN32)
  target_compile_definitions(foto-bench PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(foto-bench PRIVATE psapi)
endif()
add_executable(foto-flat EXCLUDE_FROM_ALL ${PROJECT_SOURCE_DIR}/tools/fotodraft/foto_flat.cpp)
target_link_libraries(foto-flat PRIVATE qd_core)
if(QD_UI_PICTURES AND NOT WIN32)
  add_executable(foto-ui-pictures EXCLUDE_FROM_ALL ${PROJECT_SOURCE_DIR}/tools/fotodraft/foto_pictures.cpp)
  target_link_libraries(foto-ui-pictures PRIVATE fotodraft2027_ui qd_core EffectDraftCore)
  target_include_directories(foto-ui-pictures PRIVATE ${PROJECT_SOURCE_DIR}/draftui/src)
  target_compile_definitions(foto-ui-pictures PRIVATE QD_SOURCE_DIR="${PROJECT_SOURCE_DIR}" QD_DRAFTUI_FONTS="${DRAFTUI_APP_FONTS_DIR}")
endif()

# The process a filter plug-in made for Photoshop runs in (apps/qd-8bf-host): beside the program, and for the tests with
# filters of their own.
if(WIN32)
  add_executable(qd-8bf-host ${PROJECT_SOURCE_DIR}/apps/qd-8bf-host/main.cpp ${PROJECT_SOURCE_DIR}/apps/qd-8bf-host/Suites.cpp ${PROJECT_SOURCE_DIR}/engine/src/core/Json.cpp)
  target_include_directories(qd-8bf-host PRIVATE ${PROJECT_SOURCE_DIR}/engine/include)
  target_compile_features(qd-8bf-host PRIVATE cxx_std_20)
  target_compile_definitions(qd-8bf-host PRIVATE UNICODE _UNICODE NOMINMAX _CRT_SECURE_NO_WARNINGS)
  target_link_libraries(qd-8bf-host PRIVATE comdlg32 gdi32 user32 ole32)
  if(MSVC)
    target_compile_options(qd-8bf-host PRIVATE /W4 /utf-8)
  endif()
  set_target_properties(qd-8bf-host PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
  add_library(qd-8bf-test MODULE EXCLUDE_FROM_ALL ${PROJECT_SOURCE_DIR}/tests/plugin8bf/plugin.cpp ${PROJECT_SOURCE_DIR}/tests/plugin8bf/plugin.rc)
  target_compile_features(qd-8bf-test PRIVATE cxx_std_20)
  target_compile_definitions(qd-8bf-test PRIVATE UNICODE _UNICODE NOMINMAX)
  target_link_libraries(qd-8bf-test PRIVATE gdi32 user32)
  set_target_properties(qd-8bf-test PROPERTIES PREFIX "" OUTPUT_NAME "Test" SUFFIX ".8bf"
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/8bf-test RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/8bf-test)
endif()

if(NOT (WIN32 AND MSVC AND QD_BUILD_APPS))
  return()
endif()

# The JSON the API returns is read with the engine's JSON source, compiled into the program (the DLL exports no C++).
add_executable(FotoDraft2027 WIN32 main.cpp FotoDraft2027.rc ${PROJECT_SOURCE_DIR}/engine/src/core/Json.cpp
  ${PROJECT_SOURCE_DIR}/cmake/utf8.manifest)
set_target_properties(FotoDraft2027 PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_link_libraries(FotoDraft2027 PRIVATE fotodraft2027_ui EffectDraftCore draftui shell32 ole32 user32 gdi32 dwmapi windowscodecs)
# Steps and pictures for tests, compiled in only where FilmDraft's are (the option says more there).
option(QD_UI_TEST_SEAMS "Compile the UI test seams into the program (pictures, scripts, clicks)" OFF)
if(QD_UI_TEST_SEAMS)
  target_compile_definitions(FotoDraft2027 PRIVATE QD_UI_TEST_SEAMS=1)
endif()
target_compile_definitions(FotoDraft2027 PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(FotoDraft2027 PRIVATE /W4 /utf-8)
# What it reads when it starts, beside it. The installer does not carry FotoDraft yet, so nothing is installed here.
add_custom_command(TARGET FotoDraft2027 POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${DRAFTUI_APP_FONTS_DIR} $<TARGET_FILE_DIR:FotoDraft2027>/fonts
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/icons $<TARGET_FILE_DIR:FotoDraft2027>/fotodraft/icons
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets/home $<TARGET_FILE_DIR:FotoDraft2027>/fotodraft/home
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/draftui/tokens $<TARGET_FILE_DIR:FotoDraft2027>/tokens
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/interface.json ${CMAKE_CURRENT_SOURCE_DIR}/assets/logo.png
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/mark.svg ${CMAKE_CURRENT_SOURCE_DIR}/../shared/effectdraft-wordmark.svg
    $<TARGET_FILE_DIR:FotoDraft2027>/fotodraft)
# What it reads, sealed in one file, as FilmDraft's is. The house font may leave this computer only inside it, so a copy
# to hand out takes fotodraft.edpak in place of the three folders (.github/workflows/fotodraft.yml does).
add_custom_command(TARGET FotoDraft2027 POST_BUILD
  COMMAND $<TARGET_FILE:qd-pack> $<TARGET_FILE_DIR:FotoDraft2027>/fotodraft-sealed/fotodraft.edpak
    fonts=$<TARGET_FILE_DIR:FotoDraft2027>/fonts fotodraft=$<TARGET_FILE_DIR:FotoDraft2027>/fotodraft tokens=$<TARGET_FILE_DIR:FotoDraft2027>/tokens
  VERBATIM)
add_dependencies(FotoDraft2027 qd-pack qd-8bf-host)
