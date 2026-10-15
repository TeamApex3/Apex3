#ifndef APEX3_PACKAGES_PACKAGE_MANAGER_H
#define APEX3_PACKAGES_PACKAGE_MANAGER_H

#include <iosfwd>
#include <set>
#include <string>
#include <vector>

#include "config/Config.h"
#include "packages/Lockfile.h"
#include "packages/PackageManifest.h"
#include "packages/Registry.h"

namespace apex3 {

struct InstalledPackage {
    std::string name;
    std::string version;
    std::string dir;
};

// Installs, removes and lists `.apackage` packages. Layout mirrors Node.js:
// a project-local `apex3_packages/` directory (or a global one with -g).
class PackageManager {
public:
    PackageManager(const Config& config, const std::string& projectDir,
                   const std::string& projectConfigPath, bool global);

    const std::string& installDir() const { return installDir_; }
    const std::string& cacheDir() const { return cacheDir_; }

    // Installs from a spec: package name ("@Apex3/x" or "x"), URL or local file.
    // When `recordInConfig` is set and the spec is a bare name, the dependency
    // is appended to the project's config.xml.
    bool installSpec(const std::string& spec, bool recordInConfig, std::string& error);

    // Installs every dependency declared in the project config.
    bool installFromConfig(std::string& error);

    bool remove(const std::string& name, std::string& error);
    bool update(const std::string& name, std::string& error); // empty => all

    std::vector<InstalledPackage> installed() const;
    bool isInstalled(const std::string& name, std::string& versionOut) const;

    bool pack(const std::string& outFile, std::string& error) const;

    bool info(const std::string& name, std::ostream& out, std::string& error);
    bool search(const std::string& term, std::ostream& out, std::string& error);

    std::string packageDir(const std::string& name) const;

private:
    struct Resolved {
        std::string name;
        std::string version;
        std::string archivePath; // local path to the .apackage
        std::string source;      // original url / file path
        std::string sha256;
    };

    std::string resolvePath(const std::string& path) const;
    std::string cacheFileFor(const std::string& key) const;

    bool resolveSpec(const std::string& spec, const std::string& requestedVersion,
                     Resolved& out, std::string& error);
    bool resolveFromRegistry(const std::string& name, const std::string& version,
                             std::string& url, std::string& resolvedVersion,
                             std::string& sha256, std::string& error);
    bool download(const std::string& url, const std::string& destPath,
                  std::string& error) const;

    bool installResolved(const Resolved& resolved, std::set<std::string>& visiting,
                         Lockfile& lock, std::string& error);
    bool installDependencies(const PackageManifest& manifest,
                             std::set<std::string>& visiting, Lockfile& lock,
                             std::string& error);

    bool addDependencyToConfig(const std::string& name, const std::string& version,
                               std::string& error);
    bool removeDependencyFromConfig(const std::string& name, std::string& error);

    RegistryIndex loadRegistry(const std::string& url, std::string& error);

    const Config& config_;
    std::string projectDir_;
    std::string projectConfigPath_;
    std::string installDir_;
    std::string cacheDir_;
    bool global_;
};

} // namespace apex3

#endif // APEX3_PACKAGES_PACKAGE_MANAGER_H
