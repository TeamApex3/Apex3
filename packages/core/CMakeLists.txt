# apex3_core — core language engine (common, ast, lexer, parser, vm, interp, config, template)
add_library(apex3_core STATIC
    common/Source.cpp
    common/Diagnostics.cpp
    common/Xml.cpp
    common/Fs.cpp
    common/Platform.cpp
    common/Sha256.cpp
    common/Hmac.cpp
    common/Http.cpp
    common/Db.cpp
    common/Embedded.cpp
    common/SqliteConn.cpp
    common/OdbcConn.cpp
    common/ErrorCodes.cpp
    common/ApiNames.cpp
    common/Process.cpp
    common/Sha1.cpp
    common/Mail.cpp
    common/OperatorMath.h
    common/ApiExtraUtils.h
    common/ApiMoreUtils.h
    common/CryptoExtra.h
    ast/Ast.h
    lexer/Lexer.cpp
    lexer/Lexer.h
    lexer/Token.h
    parser/Parser.cpp
    parser/Parser.h
    parser/TemplateParser.cpp
    parser/TemplateParser.h
    vm/Compiler.cpp
    vm/Heap.cpp
    vm/Stdlib.cpp
    vm/Vm.cpp
    vm/Vm.h
    interp/ImportResolver.cpp
    interp/ImportResolver.h
    interp/Interpreter.cpp
    interp/Interpreter.h
    interp/Renderer.cpp
    interp/Renderer.h
    interp/Session.cpp
    interp/Session.h
    interp/Value.h
    config/Config.cpp
    config/Config.h
    server/Security.cpp
    server/Security.h
    server/ErrorPage.cpp
    server/ErrorPage.h
    server/HttpRequest.cpp
    server/HttpRequest.h
    server/HttpServer.cpp
    server/HttpServer.h
    server/Router.cpp
    server/Router.h
    net/NetSocket.cpp
    net/NetSocket.h
    template/TemplateScanner.cpp
    template/TemplateScanner.h
)

target_include_directories(apex3_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
    "${CMAKE_CURRENT_SOURCE_DIR}/ast"
    "${CMAKE_CURRENT_SOURCE_DIR}/lexer"
    "${CMAKE_CURRENT_SOURCE_DIR}/parser"
    "${CMAKE_CURRENT_SOURCE_DIR}/vm"
    "${CMAKE_CURRENT_SOURCE_DIR}/interp"
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${CMAKE_CURRENT_SOURCE_DIR}/server"
    "${CMAKE_CURRENT_SOURCE_DIR}/net"
    "${CMAKE_CURRENT_SOURCE_DIR}/template"
    "${CMAKE_SOURCE_DIR}/third_party"
    "${CMAKE_SOURCE_DIR}/third_party/miniz"
    "${CMAKE_SOURCE_DIR}/include"
)

# Third-party sources bundled with core
target_sources(apex3_core PRIVATE
    "${CMAKE_SOURCE_DIR}/third_party/miniz/miniz.c"
    "${CMAKE_SOURCE_DIR}/third_party/sqlite3.c"
)

if(NOT APEX3_TARGET_WINDOWS)
    # POSIX counterpart of the Windows .rc rule: the root CMakeLists creates an
    # initial copy at configure time, this build rule regenerates it whenever a
    # bundled doc/example changes so incremental builds cannot serve stale
    # `apex3 help` / `apex3 examples` bytes.
    set_source_files_properties("${APEX3_ASSET_DATA_CPP}" PROPERTIES GENERATED TRUE)
    add_custom_command(
        OUTPUT "${APEX3_ASSET_DATA_CPP}" "${APEX3_ASSET_DATA_H}"
        COMMAND ${CMAKE_COMMAND}
                "-DASSET_ROOT=${APEX3_SOURCE_ROOT}"
                "-DASSETS=${APEX3_ASSETS}"
                "-DOUT_CPP=${APEX3_ASSET_DATA_CPP}"
                "-DOUT_H=${APEX3_ASSET_DATA_H}"
                -P "${APEX3_SOURCE_ROOT}/cmake/embed_assets.cmake"
        DEPENDS ${APEX3_ASSET_PATHS}
                "${APEX3_SOURCE_ROOT}/cmake/embed_assets.cmake"
        COMMENT "Regenerating embedded asset data"
        VERBATIM)
    target_sources(apex3_core PRIVATE "${APEX3_ASSET_DATA_CPP}")
endif()

if(APEX3_TARGET_WINDOWS)
    target_link_libraries(apex3_core PUBLIC wininet ws2_32 odbc32)
else()
    # POSIX interfaces (realpath, nanosleep, readlink...) are hidden by
    # -std=c++14 strict mode without _GNU_SOURCE.
    target_compile_definitions(apex3_core PUBLIC _GNU_SOURCE)
    find_package(Threads REQUIRED)
    target_link_libraries(apex3_core PUBLIC ${CMAKE_THREAD_LIBS_INIT})
    # unixODBC is optional: without it the ODBC driver is compiled out and
    # db.open("odbc:...") reports a clear error. sqlite/mysql stay available.
    find_library(APEX3_ODBC_LIBRARY NAMES odbc odbc64)
    if(APEX3_ODBC_LIBRARY)
        target_link_libraries(apex3_core PUBLIC "${APEX3_ODBC_LIBRARY}")
        message(STATUS "Apex3 core: unixODBC found (${APEX3_ODBC_LIBRARY})")
    else()
        target_compile_definitions(apex3_core PUBLIC APEX3_NO_ODBC)
        message(STATUS "Apex3 core: unixODBC not found - odbc driver disabled")
    endif()
endif()

option(APEX3_WITH_TLS "Enable TLS/HTTPS support via OpenSSL" ON)
if(APEX3_WITH_TLS)
    find_package(OpenSSL)
    if(OpenSSL_FOUND)
        target_compile_definitions(apex3_core PUBLIC APEX3_WITH_TLS)
        target_include_directories(apex3_core PUBLIC ${OPENSSL_INCLUDE_DIR})
        target_link_libraries(apex3_core PUBLIC ${OPENSSL_LIBRARIES})
        message(STATUS "Apex3 core: TLS enabled (${OPENSSL_LIBRARIES})")
    else()
        message(STATUS "Apex3 core: OpenSSL not found - TLS disabled")
    endif()
endif()

option(APEX3_WITH_MARIADB "Build the native MariaDB/MySQL driver (libmariadb, vendored)" ON)
if(APEX3_WITH_MARIADB)
    set(_apex3_mariadb_dir "${CMAKE_SOURCE_DIR}/third_party/mariadb-connector-c")
    if(EXISTS "${_apex3_mariadb_dir}/CMakeLists.txt")
        # Build vendored MariaDB Connector/C statically (ships with the repo).
        set(WITH_UNIT_TESTS OFF CACHE BOOL "" FORCE)
        set(WITH_DYNCOL OFF CACHE BOOL "" FORCE)
        # Use bundled zlib for portability (no system zlib-dev dependency).
        set(WITH_EXTERNAL_ZLIB OFF CACHE BOOL "" FORCE)
        set(WITH_CURL OFF CACHE BOOL "" FORCE)
        set(WITH_SSL OFF CACHE BOOL "" FORCE)
        set(WITH_MYSQLCOMPAT OFF CACHE BOOL "" FORCE)
        set(WITH_MSI OFF CACHE BOOL "" FORCE)
        set(INSTALL_PLUGINDIR_DEFAULT "" CACHE STRING "" FORCE)
        set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
        set(APEX3_EMBED_MARIADB ON)
        # Connector source declares an old cmake_minimum_required; allow modern CMake.
        set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
        # GCC 15+ defaults to C23 where 'bool' is a keyword; connector typedefs bool.
        set(_old_cstd "${CMAKE_C_STANDARD}")
        set(CMAKE_C_STANDARD 99)
        set(CMAKE_C_STANDARD_REQUIRED OFF)
        add_subdirectory("${_apex3_mariadb_dir}" "${CMAKE_BINARY_DIR}/_deps/mariadb-connector-c" EXCLUDE_FROM_ALL)
        set(CMAKE_C_STANDARD "${_old_cstd}")
        unset(CMAKE_POLICY_VERSION_MINIMUM)
        target_sources(apex3_core PRIVATE common/MysqlConn.cpp)
        target_compile_definitions(apex3_core PUBLIC APEX3_WITH_MARIADB)
        # Connector exports include dirs from its targets; link statically.
        if(TARGET mariadbclient)
            target_link_libraries(apex3_core PUBLIC mariadbclient)
        elseif(TARGET libmariadb)
            target_link_libraries(apex3_core PUBLIC libmariadb)
        else()
            message(FATAL_ERROR "Apex3 core: vendored MariaDB connector did not provide a library target")
        endif()
        target_include_directories(apex3_core PUBLIC
            "${_apex3_mariadb_dir}/include"
            "${CMAKE_BINARY_DIR}/_deps/mariadb-connector-c/include")
        message(STATUS "Apex3 core: MariaDB/MySQL driver enabled (vendored, static)")
    else()
        message(FATAL_ERROR "Apex3 core: APEX3_WITH_MARIADB=ON but vendored connector missing at ${_apex3_mariadb_dir}")
    endif()
endif()

if(NOT MSVC)
    set_source_files_properties("${CMAKE_SOURCE_DIR}/third_party/miniz/miniz.c"
        PROPERTIES COMPILE_FLAGS "-w")
    set_source_files_properties("${CMAKE_SOURCE_DIR}/third_party/sqlite3.c"
        PROPERTIES COMPILE_FLAGS "-w")
endif()

target_compile_definitions(apex3_core PUBLIC MINIZ_NO_STDIO)

if(MSVC)
    target_compile_options(apex3_core PRIVATE /W4)
else()
    target_compile_options(apex3_core PRIVATE -Wall -Wextra)
endif()
