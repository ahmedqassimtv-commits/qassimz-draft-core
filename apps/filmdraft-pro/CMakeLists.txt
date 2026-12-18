cmake_minimum_required(VERSION 3.21)
project(FilmDraftPro VERSION 0.1.0 LANGUAGES CXX)
# The interface shows this version (Home and About). Set it from your release process.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Qt 6.4 or later. On Qt 6.6+ icons use the Shape curve renderer; older versions fall back to a multisampled layer.
set(FILMDRAFT_QT_MIN 6.4 CACHE STRING "Lowest Qt version accepted")
find_package(Qt6 ${FILMDRAFT_QT_MIN} REQUIRED COMPONENTS Gui Widgets Qml Quick QuickControls2)
qt_standard_project_setup()

# ── UI module: import FilmDraft ──────────────────────────────
add_subdirectory(qml/FilmDraft)

# ── Application ─────────────────────────────────────────────
qt_add_executable(FilmDraftPro src/main.cpp src/FilmDraftEngine.h src/LoggingEngine.h
    src/DraftCoreEngine.h src/DraftCoreEngine.cpp src/DraftMonitor.h src/DraftMonitor.cpp)
target_compile_definitions(FilmDraftPro PRIVATE FILMDRAFT_VERSION="${PROJECT_VERSION}")

set_source_files_properties(qml/Main.qml PROPERTIES QT_RESOURCE_ALIAS Main.qml)
# The start-up screen is its own file, outside the FilmDraft interface module (see qml/Splash.qml).
set_source_files_properties(qml/Splash.qml PROPERTIES QT_RESOURCE_ALIAS Splash.qml)
qt_add_qml_module(FilmDraftPro
    URI FilmDraftApp
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES qml/Main.qml qml/Splash.qml
)

file(GLOB FILMDRAFT_FONTS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} fonts/*.ttf)
file(GLOB FILMDRAFT_ICONS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} assets/icons/*.svg)
qt_add_resources(FilmDraftPro "filmdraft_assets"
    PREFIX "/"
    FILES ${FILMDRAFT_FONTS} ${FILMDRAFT_ICONS}
          assets/brand/filmdraftpro-symbol.svg
          assets/brand/filmdraftpro-appicon-256.png
          assets/splash/dither.png
)

target_link_libraries(FilmDraftPro PRIVATE
    Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2
    QassimzDraftCore   # Draft Core, closed library, C API only (qassimz/draft.h)
    filmdraft_uiplugin
)

# Next to QassimzDraftCore and its FFmpeg libraries, so the program finds them when it starts.
set_target_properties(FilmDraftPro PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
)

if(WIN32)
  target_sources(FilmDraftPro PRIVATE src/FilmDraftPro.rc)  # the program's icon
endif()

# ── Install: the app folder holds the program and the Qt runtime it loads (windeployqt) ──
# The engine and its libraries are installed into the same folder by the top-level CMakeLists.txt.
set(FILMDRAFT_APP_DIR "FilmDraft Pro" CACHE STRING "Folder of FilmDraft Pro under the install prefix")
install(TARGETS FilmDraftPro RUNTIME DESTINATION "${FILMDRAFT_APP_DIR}" BUNDLE DESTINATION "${FILMDRAFT_APP_DIR}")
if(WIN32)
  get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
  get_filename_component(_qtbin "${_qmake}" DIRECTORY)
  find_program(FILMDRAFT_WINDEPLOYQT windeployqt HINTS "${_qtbin}" REQUIRED)
  install(CODE "
    execute_process(COMMAND \"${FILMDRAFT_WINDEPLOYQT}\" --release --no-translations --no-system-d3d-compiler
                            --skip-plugin-types qmltooling
                            --qmldir \"${CMAKE_CURRENT_SOURCE_DIR}/qml\"
                            \"\${CMAKE_INSTALL_PREFIX}/${FILMDRAFT_APP_DIR}/FilmDraftPro.exe\"
                    RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
      message(FATAL_ERROR \"windeployqt failed (\${_rc})\")
    endif()")
endif()
# Qt is LGPL-3.0: its notice (where its source is, that the DLLs can be replaced) and the licence texts.
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../../installer/licenses/qt.txt" DESTINATION "Common/licenses")

if(MSVC)
  target_compile_options(FilmDraftPro PRIVATE /utf-8)
  # File paths are UTF-8 in the whole process (Arabic folder names such as Documents\المستندات, OneDrive, ...):
  # without this, Windows reads the engine's paths in the old code page and saving or opening fails.
  target_sources(FilmDraftPro PRIVATE ${CMAKE_SOURCE_DIR}/cmake/utf8.manifest)
endif()
