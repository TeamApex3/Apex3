#ifndef APEX3_PACKAGES_PACKAGE_ARCHIVE_H
#define APEX3_PACKAGES_PACKAGE_ARCHIVE_H

#include <string>

#include "packages/PackageManifest.h"

namespace apex3 {

// Reads and writes `.apackage` files (ZIP archives) using the vendored miniz.
class PackageArchive {
public:
    // Extracts every entry of `archivePath` into `destDir`. Rejects entries
    // that would escape `destDir` (path traversal protection).
    static bool extract(const std::string& archivePath, const std::string& destDir,
                        std::string& error);

    // Same, but the ZIP bytes come from memory (used by the self-extracting
    // installer, where the payload lives inside the running executable).
    static bool extractFromMemory(const std::string& bytes,
                                  const std::string& destDir, std::string& error);

    // Reads a single entry's content as a string.
    static bool readEntry(const std::string& archivePath, const std::string& entryName,
                          std::string& out, std::string& error);

    // Reads and parses `apex3-package.xml` from the archive.
    static bool readManifest(const std::string& archivePath, PackageManifest& out,
                             std::string& error);

    // Packs `sourceDir` (recursively) into a new archive. Skips build output,
    // VCS folders, installed packages and the destination file itself.
    static bool create(const std::string& archivePath, const std::string& sourceDir,
                       std::string& error);
};

} // namespace apex3

#endif // APEX3_PACKAGES_PACKAGE_ARCHIVE_H
