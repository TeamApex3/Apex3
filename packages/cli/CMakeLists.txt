# apex3 CLI host - modular command handlers, one binary.
add_executable(apex3
    main.cpp
    cli_common.cpp
    commands_lang.cpp
    commands_dev.cpp
    commands_pkg.cpp
    commands_audit.cpp
)
if(APEX3_TARGET_WINDOWS)
    target_sources(apex3 PRIVATE "${CMAKE_BINARY_DIR}/apex3_assets.rc")
    add_dependencies(apex3 apex3_assets_refresh)
endif()

target_link_libraries(apex3 PRIVATE
    apex3_core
    apex3_pkg
    apex3_runtime
)

target_include_directories(apex3 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/include"
)

if(MSVC)
    target_compile_options(apex3 PRIVATE /W4)
else()
    target_compile_options(apex3 PRIVATE -Wall -Wextra)
endif()
