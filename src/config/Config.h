#ifndef APEX3_CONFIG_CONFIG_H
#define APEX3_CONFIG_CONFIG_H

#include <string>
#include <vector>

namespace apex3 {

struct Dependency {
    std::string name;
    std::string version; // empty or "latest" means the latest available
};

struct ServerSettings {
    std::string host = "127.0.0.1";
    int port = 8080;
    std::string root = ".";
};

struct ErrorSettings {
    // "report" : collect and display diagnostics, keep running (live default)
    // "throw"  : treat the first error as fatal
    std::string mode = "report";
    bool overlay = true;
};

struct VmSettings {
    bool enabled = true;
};

struct PackageSettings {
    std::vector<std::string> registries; // index.xml URLs
    std::string installDir = "apex3_packages";
    std::string cacheDir; // empty => default location
};

// Project configuration, loaded from `config.xml`. Supports the `.htaccess`
// idea: a config applies to its directory and, when merged, to subdirectories.
struct Config {
    ServerSettings server;
    ErrorSettings errors;
    VmSettings vm;
    std::vector<std::string> extensions; // e.g. ".apex3", ".apx3"
    std::vector<Dependency> dependencies;
    PackageSettings packages;

    static Config defaults();
    static const char* defaultFileName(); // "config.xml"

    // Merges the given document onto the current values.
    bool loadFile(const std::string& path, std::string& error);
    bool loadString(const std::string& text, std::string& error);

    bool isApex3File(const std::string& path) const;
};

} // namespace apex3

#endif // APEX3_CONFIG_CONFIG_H
