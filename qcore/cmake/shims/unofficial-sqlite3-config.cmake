# unofficial::sqlite3::sqlite3 from the system's SQLite (see README.md).
find_package(SQLite3 MODULE REQUIRED)
if(NOT TARGET unofficial::sqlite3::sqlite3)
  add_library(unofficial::sqlite3::sqlite3 INTERFACE IMPORTED)
  target_link_libraries(unofficial::sqlite3::sqlite3 INTERFACE SQLite::SQLite3)
endif()
set(unofficial-sqlite3_FOUND TRUE)
