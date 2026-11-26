# apex3_apackage — standalone .apackage package tool (separate exe from apex3)
add_executable(apackage main.cpp)

target_link_libraries(apackage PRIVATE apex3_core apex3_pkg)

target_include_directories(apackage PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/packages/pkg"
)

if(MSVC)
    target_compile_options(apackage PRIVATE /W4)
else()
    target_compile_options(apackage PRIVATE -Wall -Wextra)
endif()
