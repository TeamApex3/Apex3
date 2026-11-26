# apex3_pkg — package manager (manifest, lockfile, registry, archive, self-extract)
add_library(apex3_pkg STATIC
    Lockfile.cpp
    Lockfile.h
    PackageArchive.cpp
    PackageArchive.h
    PackageManager.cpp
    PackageManager.h
    PackageManifest.cpp
    PackageManifest.h
    Registry.cpp
    Registry.h
    SelfExtract.cpp
    SelfExtract.h
)

target_include_directories(apex3_pkg PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

# Package manager depends on core (common, fs, platform, http, sqlite, etc.)
target_link_libraries(apex3_pkg PUBLIC apex3_core)

if(MSVC)
    target_compile_options(apex3_pkg PRIVATE /W4)
else()
    target_compile_options(apex3_pkg PRIVATE -Wall -Wextra)
endif()
