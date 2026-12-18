# FilmDraft Pro 2027 - the editing program on DraftUI (Win32 + Direct2D + DirectWrite), talking to the engine
# through the C API only (QassimzDraftCore.dll). The JSON the API returns is read with the engine's JSON source,
# compiled into the program (the DLL exports no C++).
add_executable(FilmDraftPro2027 WIN32
  main.cpp
  FilmDraftPro2027.rc
  ${PROJECT_SOURCE_DIR}/engine/src/core/Json.cpp
  ${PROJECT_SOURCE_DIR}/cmake/utf8.manifest)
target_link_libraries(FilmDraftPro2027 PRIVATE QassimzDraftCore draftui shell32 ole32 user32)
target_include_directories(FilmDraftPro2027 PRIVATE ${PROJECT_SOURCE_DIR}/sdk/include ${PROJECT_SOURCE_DIR}/engine/include)
target_compile_definitions(FilmDraftPro2027 PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(FilmDraftPro2027 PRIVATE /W4 /utf-8)
# The interface fonts beside the program (build and install).
add_custom_command(TARGET FilmDraftPro2027 POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${DRAFTUI_FONTS_DIR} $<TARGET_FILE_DIR:FilmDraftPro2027>/fonts)
install(TARGETS FilmDraftPro2027 RUNTIME DESTINATION "${QD_INSTALL_APP_DIR}")
install(DIRECTORY ${DRAFTUI_FONTS_DIR}/ DESTINATION "${QD_INSTALL_APP_DIR}/fonts")
