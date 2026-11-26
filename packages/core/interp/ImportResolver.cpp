#include "interp/ImportResolver.h"

#include <vector>

#include "common/Fs.h"

namespace apex3 {

namespace {

bool isAbsolutePath(const std::string& path) {
    if (path.empty()) return false;
    if (path[0] == '/' || path[0] == '\\') return true;
    if (path.size() >= 2 && path[1] == ':') return true;
    return false;
}

bool readIfFile(const std::string& path, std::string& content,
                std::string& resolved) {
    if (path.empty() || !fs::isFile(path)) return false;
    if (!fs::readFileBytes(path, content)) return false;
    resolved = fs::absolute(path);
    return true;
}

} // namespace

ImportResolver makeImportResolver(const Config& config, const std::string& entryFile) {
    return [config, entryFile](const std::string& path, std::string& content,
                               std::string& resolved, std::string& message) -> bool {
        std::vector<std::string> candidates;

        if (!path.empty() && path[0] == '@') {
            std::string rel;
            if (!fs::packageNameToPath(path, rel)) {
                message = "invalid package name: '" + path + "'";
                return false;
            }
            rel = fs::toNativeSlashes(rel);
            std::string local = config.packages.installDir;
            if (!isAbsolutePath(local)) local = fs::join(fs::currentDir(), local);
            std::string global = fs::join(fs::join(fs::homeDir(), ".apex3"),
                                          "apex3_packages");

            std::vector<std::string> roots;
            roots.push_back(local);
            roots.push_back(global);
            for (std::size_t r = 0; r < roots.size(); ++r) {
                std::string dir = fs::join(roots[r], rel);
                std::string name = fs::filename(rel);
                candidates.push_back(fs::join(dir, "index.apx3"));
                candidates.push_back(fs::join(dir, "main.apx3"));
                candidates.push_back(fs::join(dir, name + ".apx3"));
                candidates.push_back(fs::join(dir, "index.apex3"));
            }
        } else {
            std::string baseDir = fs::parent(fs::absolute(entryFile));
            std::string abs = isAbsolutePath(path) ? path
                                                   : fs::join(baseDir, path);
            candidates.push_back(abs);
            if (fs::extension(abs).empty()) {
                candidates.push_back(abs + ".apx3");
                candidates.push_back(abs + ".apex3");
            }
        }

        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (readIfFile(candidates[i], content, resolved)) return true;
        }
        message = "module not found: '" + path + "'";
        return false;
    };
}

} // namespace apex3
