#include "packages/PackageManager.h"

#include <algorithm>
#include <cctype>
#include <iostream>
#include <sstream>

#include "common/Fs.h"
#include "common/Http.h"
#include "common/Sha256.h"
#include "packages/PackageArchive.h"

namespace apex3 {

namespace {

const char* kManifestName = "apex3-package.xml";

bool isUrl(const std::string& s) {
    return s.compare(0, 7, "http://") == 0 || s.compare(0, 8, "https://") == 0;
}

bool isAbsolutePath(const std::string& s) {
    if (s.size() >= 2 && s[1] == ':') return true;
    if (!s.empty() && (s[0] == '/' || s[0] == '\\')) return true;
    return false;
}

std::string xmlEscape(const std::string& value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        switch (value[i]) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += value[i];
        }
    }
    return out;
}

bool readManifestFromDir(const std::string& dir, PackageManifest& out) {
    std::string xml;
    if (!fs::readFileBytes(fs::join(dir, kManifestName), xml)) return false;
    std::string error;
    return PackageManifest::parse(xml, out, error);
}

} // namespace

PackageManager::PackageManager(const Config& config, const std::string& projectDir,
                               const std::string& projectConfigPath, bool global)
    : config_(config),
      projectDir_(projectDir.empty() ? fs::currentDir() : projectDir),
      projectConfigPath_(projectConfigPath),
      global_(global) {
    std::string home = fs::homeDir();
    std::string apex3Home = fs::join(home, ".apex3");
    if (global_) {
        installDir_ = fs::join(apex3Home, "apex3_packages");
    } else {
        installDir_ = resolvePath(config_.packages.installDir);
    }
    if (!config_.packages.cacheDir.empty()) {
        cacheDir_ = resolvePath(config_.packages.cacheDir);
    } else {
        cacheDir_ = fs::join(apex3Home, "cache");
    }
}

std::string PackageManager::resolvePath(const std::string& path) const {
    if (path.empty()) return projectDir_;
    if (isAbsolutePath(path)) return path;
    return fs::join(projectDir_, path);
}

std::string PackageManager::packageDir(const std::string& name) const {
    std::string rel;
    if (!fs::packageNameToPath(name, rel)) return std::string();
    return fs::join(installDir_, fs::toNativeSlashes(rel));
}

std::string PackageManager::cacheFileFor(const std::string& key) const {
    return fs::join(cacheDir_, sha256Hex(key) + ".apackage");
}

bool PackageManager::isInstalled(const std::string& name, std::string& versionOut) const {
    std::string dir = packageDir(name);
    if (dir.empty() || !fs::isDirectory(dir)) return false;
    PackageManifest manifest;
    if (!readManifestFromDir(dir, manifest)) return false;
    versionOut = manifest.version;
    return true;
}

std::vector<InstalledPackage> PackageManager::installed() const {
    std::vector<InstalledPackage> result;
    if (!fs::isDirectory(installDir_)) return result;

    std::vector<fs::DirEntry> top = fs::listDirectory(installDir_);
    for (std::size_t i = 0; i < top.size(); ++i) {
        const fs::DirEntry& entry = top[i];
        if (!entry.isDirectory) continue;

        if (!entry.name.empty() && entry.name[0] == '@') {
            std::string scopeDir = fs::join(installDir_, entry.name);
            std::vector<fs::DirEntry> subs = fs::listDirectory(scopeDir);
            for (std::size_t j = 0; j < subs.size(); ++j) {
                if (!subs[j].isDirectory) continue;
                std::string dir = fs::join(scopeDir, subs[j].name);
                PackageManifest manifest;
                InstalledPackage pkg;
                pkg.name = entry.name + "/" + subs[j].name;
                pkg.dir = dir;
                if (readManifestFromDir(dir, manifest)) pkg.version = manifest.version;
                result.push_back(pkg);
            }
        } else {
            std::string dir = fs::join(installDir_, entry.name);
            PackageManifest manifest;
            InstalledPackage pkg;
            pkg.name = entry.name;
            pkg.dir = dir;
            if (readManifestFromDir(dir, manifest)) pkg.version = manifest.version;
            result.push_back(pkg);
        }
    }
    return result;
}

bool PackageManager::download(const std::string& url, const std::string& destPath,
                              std::string& error) const {
    if (!fs::isDirectory(cacheDir_) && !fs::createDirectories(cacheDir_)) {
        error = "cannot create cache directory: " + cacheDir_;
        return false;
    }
    return Http::downloadToFile(url, destPath, error);
}

RegistryIndex PackageManager::loadRegistry(const std::string& url, std::string& error) {
    RegistryIndex index;
    HttpResponse response = Http::get(url);
    if (!response.ok) {
        error = "cannot fetch registry (" + url + "): " + response.error;
        return index;
    }
    if (!RegistryIndex::parse(response.body, index, error)) {
        error = std::string("cannot parse registry (") + url + "): " + error;
    }
    return index;
}

bool PackageManager::resolveFromRegistry(const std::string& name,
                                         const std::string& version,
                                         std::string& url,
                                         std::string& resolvedVersion,
                                         std::string& sha256,
                                         std::string& error) {
    if (config_.packages.registries.empty()) {
        error = "'" + name + "' is not defined in the registry (config.xml <packages>)";
        return false;
    }
    std::string lastError;
    for (std::size_t i = 0; i < config_.packages.registries.size(); ++i) {
        std::string registryError;
        RegistryIndex index = loadRegistry(config_.packages.registries[i], registryError);
        if (!registryError.empty()) {
            lastError = registryError;
            continue;
        }
        const RegistryVersion* found = index.resolve(name, version);
        if (found) {
            url = found->url;
            resolvedVersion = found->version;
            sha256 = found->sha256;
            return true;
        }
    }
    if (!lastError.empty()) {
        error = lastError;
    } else {
        error = "package not found: " + name +
                (version.empty() ? "" : (" @" + version));
    }
    return false;
}

bool PackageManager::resolveSpec(const std::string& spec,
                                 const std::string& requestedVersion,
                                 Resolved& out, std::string& error) {
    out = Resolved();

    if (fs::isFile(spec)) {
        out.archivePath = fs::absolute(spec);
        out.source = fs::absolute(spec);
        PackageManifest manifest;
        if (!PackageArchive::readManifest(out.archivePath, manifest, error)) return false;
        out.name = manifest.name;
        out.version = manifest.version;
        bool ok = false;
        out.sha256 = sha256HexFile(out.archivePath, ok);
        return true;
    }

    if (isUrl(spec)) {
        std::string archivePath = cacheFileFor(spec);
        if (!download(spec, archivePath, error)) return false;
        out.archivePath = archivePath;
        out.source = spec;
        PackageManifest manifest;
        if (!PackageArchive::readManifest(archivePath, manifest, error)) return false;
        out.name = manifest.name;
        out.version = manifest.version;
        bool ok = false;
        out.sha256 = sha256HexFile(archivePath, ok);
        return true;
    }

    // Treat as a registry package name.
    if (!isValidPackageName(spec)) {
        error = "invalid package name: " + spec;
        return false;
    }
    std::string url;
    std::string resolvedVersion;
    std::string sha256;
    if (!resolveFromRegistry(spec, requestedVersion, url, resolvedVersion, sha256, error)) {
        return false;
    }
    std::string archivePath = cacheFileFor(url);
    if (!download(url, archivePath, error)) return false;
    out.name = spec;
    out.version = resolvedVersion;
    out.archivePath = archivePath;
    out.source = url;
    bool ok = false;
    std::string computed = sha256HexFile(archivePath, ok);
    if (!sha256.empty() && ok) {
        std::string expected = sha256;
        std::string actual = computed;
        std::transform(expected.begin(), expected.end(), expected.begin(), ::tolower);
        std::transform(actual.begin(), actual.end(), actual.begin(), ::tolower);
        if (expected != actual) {
            error = "sha256 uyusmuyor: " + spec;
            return false;
        }
    }
    out.sha256 = computed;
    return true;
}

bool PackageManager::installDependencies(const PackageManifest& manifest,
                                         std::set<std::string>& visiting,
                                         Lockfile& lock, std::string& error) {
    for (std::size_t i = 0; i < manifest.dependencies.size(); ++i) {
        const Dependency& dep = manifest.dependencies[i];
        std::string version = dep.version;
        if (version.empty()) version = "latest";
        Resolved resolved;
        if (!resolveSpec(dep.name + "", version, resolved, error)) {
            error = "bagimlilik cozulemedi (" + manifest.name + " -> " + dep.name +
                    "): " + error;
            return false;
        }
        if (!installResolved(resolved, visiting, lock, error)) return false;
    }
    return true;
}

bool PackageManager::installResolved(const Resolved& resolved,
                                     std::set<std::string>& visiting,
                                     Lockfile& lock, std::string& error) {
    if (resolved.name.empty() || !isValidPackageName(resolved.name)) {
        error = "invalid package name: " + resolved.name;
        return false;
    }
    if (visiting.find(resolved.name) != visiting.end()) {
        return true; // already being installed on this branch
    }
    visiting.insert(resolved.name);

    std::string target = packageDir(resolved.name);
    std::string existingVersion;
    bool already = isInstalled(resolved.name, existingVersion) &&
                   existingVersion == resolved.version;

    if (!already) {
        if (fs::isDirectory(target)) fs::removeDirectoryRecursive(target);
        std::string extractError;
        if (!PackageArchive::extract(resolved.archivePath, target, extractError)) {
            error = extractError;
            visiting.erase(resolved.name);
            return false;
        }
    }

    LockEntry entry;
    entry.name = resolved.name;
    entry.version = resolved.version;
    entry.url = resolved.source;
    entry.sha256 = resolved.sha256;
    bool replaced = false;
    for (std::size_t i = 0; i < lock.entries.size(); ++i) {
        if (lock.entries[i].name == entry.name) {
            lock.entries[i] = entry;
            replaced = true;
            break;
        }
    }
    if (!replaced) lock.entries.push_back(entry);

    PackageManifest manifest;
    if (readManifestFromDir(target, manifest)) {
        std::string depError;
        if (!installDependencies(manifest, visiting, lock, depError)) {
            error = depError;
            visiting.erase(resolved.name);
            return false;
        }
    }

    visiting.erase(resolved.name);
    return true;
}

bool PackageManager::installSpec(const std::string& spec, bool recordInConfig,
                                 std::string& error) {
    Resolved resolved;
    if (!resolveSpec(spec, "latest", resolved, error)) return false;

    Lockfile lock;
    std::string lockPath = fs::join(projectDir_, "apex3.lock");
    std::string lockError;
    lock.loadFile(lockPath, lockError);

    std::set<std::string> visiting;
    if (!installResolved(resolved, visiting, lock, error)) return false;

    if (!lock.saveFile(lockPath, lockError)) {
        // Non-fatal: installation succeeded but the lock could not be written.
        std::cerr << "apex3: uyari: " << lockError << "\n";
    }

    if (recordInConfig && !isUrl(spec) && !fs::isFile(spec)) {
        addDependencyToConfig(resolved.name, resolved.version, error);
    }
    return true;
}

bool PackageManager::installFromConfig(std::string& error) {
    if (config_.dependencies.empty()) {
        error = "<dependencies> in config.xml is empty";
        return false;
    }

    Lockfile lock;
    std::string lockPath = fs::join(projectDir_, "apex3.lock");
    std::string lockError;
    lock.loadFile(lockPath, lockError);

    std::set<std::string> visiting;
    for (std::size_t i = 0; i < config_.dependencies.size(); ++i) {
        const Dependency& dep = config_.dependencies[i];
        std::string version = dep.version.empty() ? "latest" : dep.version;
        Resolved resolved;
        if (!resolveSpec(dep.name, version, resolved, error)) return false;
        if (!installResolved(resolved, visiting, lock, error)) return false;
    }

    if (!lock.saveFile(lockPath, lockError)) {
        std::cerr << "apex3: uyari: " << lockError << "\n";
    }
    return true;
}

bool PackageManager::remove(const std::string& name, std::string& error) {
    std::string dir = packageDir(name);
    if (dir.empty()) {
        error = "invalid package name: " + name;
        return false;
    }
    if (!fs::isDirectory(dir)) {
        error = "not installed: " + name;
        return false;
    }
    if (!fs::removeDirectoryRecursive(dir)) {
        error = "cannot remove: " + dir;
        return false;
    }

    // Remove from lockfile.
    Lockfile lock;
    std::string lockPath = fs::join(projectDir_, "apex3.lock");
    std::string lockError;
    if (lock.loadFile(lockPath, lockError)) {
        std::vector<LockEntry> kept;
        for (std::size_t i = 0; i < lock.entries.size(); ++i) {
            if (lock.entries[i].name != name) kept.push_back(lock.entries[i]);
        }
        lock.entries = kept;
        lock.saveFile(lockPath, lockError);
    }

    removeDependencyFromConfig(name, error);
    return true;
}

bool PackageManager::update(const std::string& name, std::string& error) {
    std::vector<std::string> targets;
    if (!name.empty()) {
        targets.push_back(name);
    } else {
        std::vector<InstalledPackage> list = installed();
        for (std::size_t i = 0; i < list.size(); ++i) targets.push_back(list[i].name);
    }

    for (std::size_t i = 0; i < targets.size(); ++i) {
        Resolved resolved;
        if (!resolveSpec(targets[i], "latest", resolved, error)) return false;
        std::string target = packageDir(resolved.name);
        if (fs::isDirectory(target)) fs::removeDirectoryRecursive(target);

        Lockfile lock;
        std::string lockPath = fs::join(projectDir_, "apex3.lock");
        std::string lockError;
        lock.loadFile(lockPath, lockError);
        std::set<std::string> visiting;
        if (!installResolved(resolved, visiting, lock, error)) return false;
        lock.saveFile(lockPath, lockError);
    }
    return true;
}

bool PackageManager::pack(const std::string& outFile, std::string& error) const {
    return PackageArchive::create(outFile, projectDir_, error);
}

bool PackageManager::info(const std::string& name, std::ostream& out, std::string& error) {
    for (std::size_t i = 0; i < config_.packages.registries.size(); ++i) {
        std::string registryError;
        RegistryIndex index = loadRegistry(config_.packages.registries[i], registryError);
        if (!registryError.empty()) continue;
        const RegistryPackage* pkg = index.find(name);
        if (!pkg) continue;
        out << pkg->name << " (latest: " << pkg->latest << ")\n";
        if (!pkg->description.empty()) out << "  " << pkg->description << "\n";
        out << "  surumler:";
        for (std::size_t j = 0; j < pkg->versions.size(); ++j) {
            out << " " << pkg->versions[j].version;
        }
        out << "\n";
        return true;
    }
    error = "package not found: " + name;
    return false;
}

bool PackageManager::search(const std::string& term, std::ostream& out, std::string& error) {
    bool any = false;
    for (std::size_t i = 0; i < config_.packages.registries.size(); ++i) {
        std::string registryError;
        RegistryIndex index = loadRegistry(config_.packages.registries[i], registryError);
        if (!registryError.empty()) {
            error = registryError;
            continue;
        }
        for (std::size_t j = 0; j < index.packages.size(); ++j) {
            const RegistryPackage& pkg = index.packages[j];
            if (pkg.name.find(term) == std::string::npos) continue;
            out << pkg.name << " " << pkg.latest;
            if (!pkg.description.empty()) out << " - " << pkg.description;
            out << "\n";
            any = true;
        }
    }
    if (!any && error.empty()) out << "sonuc yok: " << term << "\n";
    return any || error.empty();
}

bool PackageManager::addDependencyToConfig(const std::string& name,
                                           const std::string& version,
                                           std::string& error) {
    if (projectConfigPath_.empty() || !fs::exists(projectConfigPath_)) return true; // nothing to update
    std::string text;
    if (!fs::readFileBytes(projectConfigPath_, text)) {
        error = "cannot read config.xml: " + projectConfigPath_;
        return false;
    }

    std::string needle = "name=\"" + name + "\"";
    if (text.find(needle) != std::string::npos) return true; // already present

    std::string entry = "    <package name=\"" + xmlEscape(name) + "\" version=\"" +
                        xmlEscape(version) + "\"/>\n";

    std::size_t closeDeps = text.find("</dependencies>");
    if (closeDeps != std::string::npos) {
        text.insert(closeDeps, entry);
    } else {
        std::size_t closeRoot = text.find("</config>");
        if (closeRoot == std::string::npos) closeRoot = text.find("</apex3>");
        if (closeRoot == std::string::npos) return true; // can't place it safely
        std::string block = "  <dependencies>\n" + entry + "  </dependencies>\n";
        text.insert(closeRoot, block);
    }

    if (!fs::writeFileBytes(projectConfigPath_, text)) {
        error = "config.xml yazilamadi: " + projectConfigPath_;
        return false;
    }
    return true;
}

bool PackageManager::removeDependencyFromConfig(const std::string& name,
                                                std::string& error) {
    (void)error;
    if (projectConfigPath_.empty() || !fs::exists(projectConfigPath_)) return true;
    std::string text;
    if (!fs::readFileBytes(projectConfigPath_, text)) return true;

    std::string needle = "name=\"" + name + "\"";
    std::size_t pos = text.find(needle);
    if (pos == std::string::npos) return true;

    std::size_t lineStart = text.rfind('\n', pos);
    if (lineStart == std::string::npos) lineStart = 0; else lineStart += 1;
    std::size_t selfClose = text.find("/>", pos);
    std::size_t lineEnd = std::string::npos;
    if (selfClose != std::string::npos) {
        lineEnd = text.find('\n', selfClose);
        if (lineEnd != std::string::npos) lineEnd += 1;
    }
    if (lineEnd == std::string::npos) return true;

    text.erase(lineStart, lineEnd - lineStart);
    fs::writeFileBytes(projectConfigPath_, text);
    return true;
}

} // namespace apex3
