#ifndef APEX3_PACKAGES_PACKAGE_MANIFEST_H
#define APEX3_PACKAGES_PACKAGE_MANIFEST_H

#include <string>
#include <vector>

#include "config/Config.h"

namespace apex3 {

// The `apex3-package.xml` manifest inside a .apackage archive (Node's
// package.json equivalent).
struct PackageManifest {
    std::string name;
    std::string version;
    std::string description;
    std::string author;
    std::string license;
    std::vector<Dependency> dependencies;

    static bool parse(const std::string& xml, PackageManifest& out, std::string& error);
    std::string toXml() const;
};

// Validates a package name (optionally scoped "@Scope/name"). The official
// @Apex3 scope is reserved for core packages.
bool isValidPackageName(const std::string& name);
bool isReservedApex3Scope(const std::string& name);

} // namespace apex3

#endif // APEX3_PACKAGES_PACKAGE_MANIFEST_H
