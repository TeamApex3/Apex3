cmake_minimum_required(VERSION 3.10)

project(Apex3 LANGUAGES CXX C)

set(APEX3_VERSION "0.1.0")

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

add_definitions(-DAPEX3_VERSION="${APEX3_VERSION}")

set(APEX3_CORE_SOURCES
    src/common/Source.cpp
    src/common/Diagnostics.cpp
    src/common/Xml.cpp
    src/common/Fs.cpp
    src/common/Sha256.cpp
    src/common/Hmac.cpp
    src/common/Http.cpp
    src/common/Db.cpp
    src/common/SqliteConn.cpp
    src/common/OdbcConn.cpp
    src/config/Config.cpp
    src/template/TemplateScanner.cpp
    src/lexer/Lexer.cpp
    src/parser/Parser.cpp
    src/parser/TemplateParser.cpp
    src/interp/Session.cpp
    src/interp/Interpreter.cpp
    src/interp/Renderer.cpp
    src/interp/ImportResolver.cpp
    src/vm/Heap.cpp
    src/vm/Compiler.cpp
    src/vm/Vm.cpp
    src/vm/Stdlib.cpp
    src/server/HttpRequest.cpp
    src/server/Security.cpp
    src/server/Router.cpp
    src/server/HttpServer.cpp
    src/server/ErrorPage.cpp
    src/runtime/Apex3Api.cpp
    src/packages/PackageManifest.cpp
    src/packages/Registry.cpp
    src/packages/Lockfile.cpp
    src/packages/PackageArchive.cpp
    src/packages/PackageManager.cpp
    third_party/miniz/miniz.c
    third_party/sqlite3.c
)

add_library(apex3core STATIC ${APEX3_CORE_SOURCES})
target_include_directories(apex3core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz"
)

if(WIN32)
    # odbc32 is the Windows ODBC driver manager (ships with the OS) and gives
    # Apex3 access to any SQL server that has an ODBC driver installed.
    target_link_libraries(apex3core PUBLIC wininet ws2_32 odbc32)
endif()

# Optional native MariaDB/MySQL driver (libmariadb). When the library cannot
# be found the build keeps going and `db.open("mysql:...")` reports a clear
# message; the `odbc` driver remains available for the same servers.
option(APEX3_WITH_MARIADB "Build the native MariaDB/MySQL driver (libmariadb)" ON)
if(APEX3_WITH_MARIADB)
    find_path(APEX3_MARIADB_INCLUDE_DIR NAMES mysql.h
        PATH_SUFFIXES mariadb mysql
        HINTS "${APEX3_MYSQL_HINT}/include" ENV APEX3_MARIADB_INCLUDE)
    find_library(APEX3_MARIADB_LIBRARY NAMES libmariadb mariadb
        HINTS "${APEX3_MYSQL_HINT}/lib" ENV APEX3_MARIADB_LIB)
    if(APEX3_MARIADB_INCLUDE_DIR AND APEX3_MARIADB_LIBRARY)
        target_sources(apex3core PRIVATE src/common/MysqlConn.cpp)
        target_compile_definitions(apex3core PUBLIC APEX3_WITH_MARIADB)
        target_include_directories(apex3core PUBLIC "${APEX3_MARIADB_INCLUDE_DIR}")
        target_link_libraries(apex3core PUBLIC "${APEX3_MARIADB_LIBRARY}")
        message(STATUS "Apex3: MariaDB driver enabled (${APEX3_MARIADB_LIBRARY})")
    else()
        message(STATUS "Apex3: libmariadb not found - mysql driver disabled (odbc/sqlite still available)")
    endif()
endif()

if(NOT MSVC)
    set_source_files_properties("third_party/miniz/miniz.c"
        PROPERTIES COMPILE_FLAGS "-w")
    set_source_files_properties("third_party/sqlite3.c"
        PROPERTIES COMPILE_FLAGS "-w")
endif()

target_compile_definitions(apex3core PUBLIC MINIZ_NO_STDIO)

add_executable(apex3 src/main.cpp)
target_link_libraries(apex3 PRIVATE apex3core)

if(MINGW)
    get_filename_component(APEX3_TOOLCHAIN_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
    file(GLOB APEX3_MINGW_RUNTIME_DLLS
        "${APEX3_TOOLCHAIN_BIN}/libstdc++-*.dll"
        "${APEX3_TOOLCHAIN_BIN}/libgcc_s_*.dll"
        "${APEX3_TOOLCHAIN_BIN}/libwinpthread-*.dll")
endif()

function(apex3_copy_runtime target)
    if(MINGW AND APEX3_MINGW_RUNTIME_DLLS)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${APEX3_MINGW_RUNTIME_DLLS}
                "$<TARGET_FILE_DIR:${target}>"
            COMMENT "Copying MinGW runtime DLLs next to ${target}")
    endif()
endfunction()

apex3_copy_runtime(apex3)

if(MSVC)
    target_compile_options(apex3core PRIVATE /W4)
else()
    target_compile_options(apex3core PRIVATE -Wall -Wextra)
    target_compile_options(apex3 PRIVATE -Wall -Wextra)
endif()

enable_testing()

add_subdirectory(tests/unit)
