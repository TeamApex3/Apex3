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

# APEX3_STATIC_EXE (varsayılan ON): libgcc/libstdc++ çalıştırılabilir dosyanın
# içine gömülür, yani pakette yalnız `apex3.exe` yeterli olur — MinGW runtime
# DLL'lerinin kopyalanmasına/kurulmasına gerek kalmaz. Windows'un sağladığı
# DLL'ler (KERNEL32, WS2_32, WININET, ODBC32, UCRT) sistem bileşenidir, zaten
# her makinede vardır.
option(APEX3_STATIC_EXE "Embed the MinGW runtime into apex3.exe (no runtime DLLs)" ON)

if(MINGW AND APEX3_STATIC_EXE)
    # -static also pulls winpthread in statically (the static libstdc++ needs
    # it for locale/TLS guards); Windows import libraries are unaffected.
    set(CMAKE_EXE_LINKER_FLAGS
        "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++")
endif()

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
    src/common/Embedded.cpp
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
    src/packages/SelfExtract.cpp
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

# --- Documents and examples compiled into the binary -------------------------
# A single downloaded apex3.exe then carries its own manual: `apex3 help`
# reads the docs and `apex3 examples` the sample pages without anything on
# disk. The resource script is regenerated on every build, so editing a doc is
# enough to see it inside the executable.
if(WIN32)
    set(APEX3_SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
    set(APEX3_ASSETS
        README.md
        docs/language.md
        docs/database.md
        docs/packages.md
        docs/roadmap.md
        include/apex3/apex3.h
        examples/hello.apex3
        examples/info-page.apex3
        examples/server-info.apex3
        examples/sqlite.apex3
        examples/db-sqlite.apex3
        examples/db-config.apex3
        examples/modules.apex3
        examples/broken.apex3
        examples/parts/greeter.apx3)

    # Kaynak adlari derleme aninda bir C++ basligina cevrilir; `apex3 help`
    # konu listesi ile gomulen dosyalar boylece ayni listeden gelir. (.rc ise
    # belge icerigi degisince yeniden uretilsin diye build adiminda uretilir.)
    set(APEX3_ASSET_NAMES
        "${CMAKE_CURRENT_BINARY_DIR}/generated/apex3_asset_names.h")
    execute_process(
        COMMAND ${CMAKE_COMMAND}
                "-DASSET_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DASSETS=${APEX3_ASSETS}"
                "-DOUT_INC=${APEX3_ASSET_NAMES}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_assets.cmake"
        RESULT_VARIABLE _assetResult)
    if(NOT _assetResult EQUAL 0)
        message(FATAL_ERROR "Apex3: kaynak adi basligi uretilemedi")
    endif()
    target_include_directories(apex3core PUBLIC
        "${CMAKE_CURRENT_BINARY_DIR}/generated")
endif()

# Her hedef kendi kaynak betigini kendi cikti dizininde uretir; boylece
# kaynak dosyalar (docs/ornekler) degisince yalnizca o hedef yeniden derlenir.
function(apex3_embed_assets target)
    if(WIN32)
        set(_rc "${CMAKE_CURRENT_BINARY_DIR}/assets/${target}_assets.rc")
        # DEPENDS yollari goreli degil, mutlak olmali: betik alt dizinden de
        # cagirilabiliyor.
        set(_deps "")
        foreach(_asset IN LISTS APEX3_ASSETS)
            list(APPEND _deps "${APEX3_SOURCE_ROOT}/${_asset}")
        endforeach()
        add_custom_command(
            OUTPUT "${_rc}"
            COMMAND ${CMAKE_COMMAND}
                    "-DASSET_ROOT=${APEX3_SOURCE_ROOT}"
                    "-DASSETS=${APEX3_ASSETS}"
                    "-DOUT_RC=${_rc}"
                    -P "${APEX3_SOURCE_ROOT}/cmake/embed_assets.cmake"
            DEPENDS ${_deps}
                    "${APEX3_SOURCE_ROOT}/cmake/embed_assets.cmake"
            COMMENT "Embedding docs and examples into ${target}"
            VERBATIM)
        target_sources(${target} PRIVATE "${_rc}")
    endif()
endfunction()

apex3_embed_assets(apex3)

if(MINGW)
    get_filename_component(APEX3_TOOLCHAIN_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
    file(GLOB APEX3_MINGW_RUNTIME_DLLS
        "${APEX3_TOOLCHAIN_BIN}/libstdc++-*.dll"
        "${APEX3_TOOLCHAIN_BIN}/libgcc_s_*.dll"
        "${APEX3_TOOLCHAIN_BIN}/libwinpthread-*.dll")
endif()

function(apex3_copy_runtime target)
    # A static apex3.exe imports none of these — copying them would only bloat
    # the package.
    if(MINGW AND NOT APEX3_STATIC_EXE AND APEX3_MINGW_RUNTIME_DLLS)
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
