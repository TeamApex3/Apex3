cmake_minimum_required(VERSION 3.10)

project(Apex3 LANGUAGES CXX C)

set(APEX3_VERSION "0.2.0")

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# APEX3_STATIC_EXE (default ON): libgcc/libstdc++ is embedded into the
# executable, so only `apex3.exe` is needed in the package — no need to copy
# or install MinGW runtime DLLs. Windows-provided DLLs (KERNEL32, WS2_32,
# WININET, ODBC32, UCRT) are system components already on every machine.
option(APEX3_STATIC_EXE "Embed the MinGW runtime into apex3.exe (no runtime DLLs)" ON)

if(MINGW AND APEX3_STATIC_EXE)
    set(CMAKE_EXE_LINKER_FLAGS
        "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++")
endif()

add_definitions(-DAPEX3_VERSION="${APEX3_VERSION}")

# Target platform determined by whether the compiler defines _WIN32.
include(CheckCXXSourceCompiles)
check_cxx_source_compiles(
    "#ifdef _WIN32\n#error windows-target\n#endif\nint main() { return 0; }"
    APEX3_COMPILER_IS_POSIX)
if(APEX3_COMPILER_IS_POSIX)
    set(APEX3_TARGET_WINDOWS OFF)
else()
    set(APEX3_TARGET_WINDOWS ON)
endif()
message(STATUS "Apex3: target platform = ${APEX3_TARGET_WINDOWS}")

# --- Documents and examples compiled into the binary --------------------------
# These paths are defined before the packages so every package can reference
# them (the POSIX rebuild rule lives in packages/core).
set(APEX3_SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(APEX3_ASSETS
    README.md
    docs/language.md
    docs/security.md
    docs/database.md
    docs/packages.md
    docs/roadmap.md
    docs/api-reference.md
    include/apex3/apex3.h
    examples/hello.apex3
    examples/info-page.apex3
    examples/server-info.apex3
    examples/sqlite.apex3
    examples/db-sqlite.apex3
    examples/db-config.apex3
    examples/modules.apex3
    examples/process.apex3
    examples/security.apex3
    examples/modern-api.apex3
    examples/routes.apex3
    examples/procedural.apex3
    examples/extended-api.apex3
    examples/control-flow.apex3
    examples/events.apex3
    examples/broken.apex3
    examples/parts/greeter.apx3)

# Absolute asset paths are also used as build-time dependencies of the
# generated resources: editing a doc/example must recompile the embedded
# bytes, otherwise `apex3 help` silently keeps serving stale content.
set(APEX3_ASSET_PATHS "")
foreach(_asset IN LISTS APEX3_ASSETS)
    list(APPEND APEX3_ASSET_PATHS "${CMAKE_CURRENT_SOURCE_DIR}/${_asset}")
endforeach()
list(APPEND APEX3_ASSET_PATHS "${CMAKE_CURRENT_SOURCE_DIR}/Apex3_logo.ico")

set(APEX3_ASSET_NAMES
    "${CMAKE_CURRENT_BINARY_DIR}/generated/apex3_asset_names.h")
set(APEX3_ASSET_RC "${CMAKE_CURRENT_BINARY_DIR}/apex3_assets.rc")
set(APEX3_ASSET_DATA_CPP
    "${CMAKE_CURRENT_BINARY_DIR}/assets/apex3_assets.cpp")
set(APEX3_ASSET_DATA_H
    "${CMAKE_CURRENT_BINARY_DIR}/generated/apex3_asset_data.h")

# The topic-name list comes from the same asset list as the embedded bytes.
execute_process(
    COMMAND ${CMAKE_COMMAND}
            "-DASSET_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DASSETS=${APEX3_ASSETS}"
            "-DOUT_INC=${APEX3_ASSET_NAMES}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_assets.cmake"
    RESULT_VARIABLE _assetResult)
if(NOT _assetResult EQUAL 0)
    message(FATAL_ERROR "Apex3: asset name header could not be generated")
endif()

# Windows: embed docs/examples/header as RCDATA resources via a generated .rc
# file (compiled by windres into the executable). POSIX uses the C++ array
# path below instead.
if(APEX3_TARGET_WINDOWS)
    # Generate an initial copy at configure time so the .rc exists when the
    # CLI/test targets evaluate their sources (CMake < 3.20 scopes the
    # GENERATED property per directory). The authoritative build rule below
    # regenerates it whenever an embedded asset changes.
    execute_process(
        COMMAND ${CMAKE_COMMAND}
                "-DASSET_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DASSETS=${APEX3_ASSETS}"
                "-DOUT_RC=${APEX3_ASSET_RC}"
                "-DICON=Apex3_logo.ico"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_assets.cmake"
        RESULT_VARIABLE _assetRcResult)
    if(NOT _assetRcResult EQUAL 0)
        message(FATAL_ERROR "Apex3: asset .rc could not be generated")
    endif()

    # The .rc only lists file paths (windres reads their bytes), so making it a
    # real build OUTPUT with the assets as DEPENDS is what forces windres to
    # recompile the resource and the executables to relink. As a generated
    # source it is also correctly ordered before windres by Ninja/MSBuild; a
    # side-effect "touch" target could not guarantee that and left `apex3 help`
    # serving stale embedded docs.
    add_custom_command(
        OUTPUT "${APEX3_ASSET_RC}"
        COMMAND ${CMAKE_COMMAND}
                "-DASSET_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DASSETS=${APEX3_ASSETS}"
                "-DOUT_RC=${APEX3_ASSET_RC}"
                "-DICON=Apex3_logo.ico"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_assets.cmake"
        DEPENDS ${APEX3_ASSET_PATHS}
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_assets.cmake"
        COMMENT "Regenerating embedded asset resource"
        VERBATIM)
    set_source_files_properties("${APEX3_ASSET_RC}" PROPERTIES GENERATED TRUE)
    add_custom_target(apex3_assets_refresh DEPENDS "${APEX3_ASSET_RC}")
else()
    # POSIX: same initial-copy strategy as the Windows .rc above. The rebuild
    # rule itself lives in packages/core, where apex3_core is defined.
    execute_process(
        COMMAND ${CMAKE_COMMAND}
                "-DASSET_ROOT=${APEX3_SOURCE_ROOT}"
                "-DASSETS=${APEX3_ASSETS}"
                "-DOUT_CPP=${APEX3_ASSET_DATA_CPP}"
                "-DOUT_H=${APEX3_ASSET_DATA_H}"
                -P "${APEX3_SOURCE_ROOT}/cmake/embed_assets.cmake"
        RESULT_VARIABLE _assetDataResult)
    if(NOT _assetDataResult EQUAL 0)
        message(FATAL_ERROR "Apex3: asset C++ data could not be generated")
    endif()
endif()

# --- Packages (each package built with its own CMakeLists.txt) ----------------
add_subdirectory(packages/core)
add_subdirectory(packages/pkg)
add_subdirectory(packages/runtime)
add_subdirectory(packages/apackage)
add_subdirectory(packages/cli)

target_include_directories(apex3 PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_include_directories(apex3_core PUBLIC
    "${CMAKE_CURRENT_BINARY_DIR}/generated")

if(MINGW)
    get_filename_component(APEX3_TOOLCHAIN_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
    file(GLOB APEX3_MINGW_RUNTIME_DLLS
        "${APEX3_TOOLCHAIN_BIN}/libstdc++-*.dll"
        "${APEX3_TOOLCHAIN_BIN}/libgcc_s_*.dll"
        "${APEX3_TOOLCHAIN_BIN}/libwinpthread-*.dll")
endif()

function(apex3_copy_runtime target)
    if(MINGW AND NOT APEX3_STATIC_EXE AND APEX3_MINGW_RUNTIME_DLLS)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${APEX3_MINGW_RUNTIME_DLLS}
                "$<TARGET_FILE_DIR:${target}>"
            COMMENT "Copying MinGW runtime DLLs next to ${target}")
    endif()
endfunction()

apex3_copy_runtime(apex3)

enable_testing()

add_subdirectory(tests/unit)
