#ifndef APEX3_PACKAGES_REGISTRY_H
#define APEX3_PACKAGES_REGISTRY_H

#include <string>
#include <vector>

namespace apex3 {

struct RegistryVersion {
    std::string version;
    std::string url;
    std::string sha256;
};

struct RegistryPackage {
    std::string name;
    std::string latest;
    std::string description;
    std::vector<RegistryVersion> versions;
};

// A static registry index (`index.xml`) served from any URL.
struct RegistryIndex {
    std::vector<RegistryPackage> packages;

    static bool parse(const std::string& xml, RegistryIndex& out, std::string& error);

    const RegistryPackage* find(const std::string& name) const;

    // Resolves `version` (empty / "latest" selects the latest). Returns 0 when
    // the package or version is not present.
    const RegistryVersion* resolve(const std::string& name,
                                   const std::string& version) const;
};

} // namespace apex3

#endif // APEX3_PACKAGES_REGISTRY_H
