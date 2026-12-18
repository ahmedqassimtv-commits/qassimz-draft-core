# FilmDraft Pro 2027 - the editing program on DraftUI (Win32 + Direct2D + DirectWrite), talking to the engine
# through the C API only (QassimzDraftCore.dll). The JSON the API returns is read with the engine's JSON source,
# compiled into the program (the DLL exports no C++).
add_executable(FilmDraftPro2027 WIN32
  main.cpp
  FilmDraftPro2027.rc
  ${PROJECT_SOURCE_DIR}/engine/src/core/Json.cpp
  ${PROJECT_SOURCE_DIR}/cmake/utf8.manifest)
# Beside QassimzDraftCore.dll and the FFmpeg DLLs, so it starts straight from the build folder.
set_target_properties(FilmDraftPro2027 PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_link_libraries(FilmDraftPro2027 PRIVATE QassimzDraftCore draftui shell32 ole32 user32)
target_include_directories(FilmDraftPro2027 PRIVATE ${PROJECT_SOURCE_DIR}/sdk/include ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(FilmDraftPro2027 PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(FilmDraftPro2027 PRIVATE /W4 /utf-8)
# The interface fonts beside the program (build and install).
add_custom_command(TARGET FilmDraftPro2027 POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${DRAFTUI_FONTS_DIR} $<TARGET_FILE_DIR:FilmDraftPro2027>/fonts
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/draftui/boards $<TARGET_FILE_DIR:FilmDraftPro2027>/boards
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/draftui/tokens $<TARGET_FILE_DIR:FilmDraftPro2027>/tokens)
install(TARGETS FilmDraftPro2027 RUNTIME DESTINATION "${QD_INSTALL_APP_DIR}")
install(DIRECTORY ${DRAFTUI_FONTS_DIR}/ DESTINATION "${QD_INSTALL_APP_DIR}/fonts")
# The screens: the FilmDraft Pro 2027 design boards as drawing lists (tools/draftui/extract_boards.py).
install(DIRECTORY ${PROJECT_SOURCE_DIR}/draftui/boards/ DESTINATION "${QD_INSTALL_APP_DIR}/boards")
# Sizes and colour themes (md_tokens.json): the base of DraftUI.
install(DIRECTORY ${PROJECT_SOURCE_DIR}/draftui/tokens/ DESTINATION "${QD_INSTALL_APP_DIR}/tokens")
