# apex3_runtime — runtime API (Apex3Api)
add_library(apex3_runtime STATIC
    runtime/Apex3Api.cpp
)

target_include_directories(apex3_runtime PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
)

# Runtime depends on core (vm, interp, config, common, etc.)
target_link_libraries(apex3_runtime PUBLIC apex3_core)

if(MSVC)
    target_compile_options(apex3_runtime PRIVATE /W4)
else()
    target_compile_options(apex3_runtime PRIVATE -Wall -Wextra)
endif()
