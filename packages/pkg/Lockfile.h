#ifndef APEX3_PACKAGES_LOCKFILE_H
#define APEX3_PACKAGES_LOCKFILE_H

#include <string>
#include <vector>

namespace apex3 {

struct LockEntry {
    std::string name;
    std::string version;
    std::string url;
    std::string sha256;
};

// `apex3.lock`: records the exact resolved versions + sources for reproducible
// installs.
struct Lockfile {
    std::vector<LockEntry> entries;

    static bool parse(const std::string& xml, Lockfile& out, std::string& error);
    std::string toXml() const;

    bool loadFile(const std::string& path, std::string& error);
    bool saveFile(const std::string& path, std::string& error) const;

    bool has(const std::string& name) const;
};

} // namespace apex3

#endif // APEX3_PACKAGES_LOCKFILE_H
