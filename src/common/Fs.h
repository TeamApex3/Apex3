#ifndef APEX3_COMMON_FS_H
#define APEX3_COMMON_FS_H

#include <string>
#include <vector>

namespace apex3 {
namespace fs {

struct DirEntry {
    std::string name;
    bool isDirectory = false;
};

bool exists(const std::string& path);
bool isDirectory(const std::string& path);
bool isFile(const std::string& path);

bool createDirectories(const std::string& path);
bool removeFile(const std::string& path);
bool removeDirectoryRecursive(const std::string& path);
bool copyFile(const std::string& from, const std::string& to, bool overwrite);

bool readFileBytes(const std::string& path, std::string& out);
bool writeFileBytes(const std::string& path, const std::string& data);

std::vector<DirEntry> listDirectory(const std::string& path);

std::string join(const std::string& a, const std::string& b);
std::string parent(const std::string& path);
std::string filename(const std::string& path);
std::string extension(const std::string& path);
std::string absolute(const std::string& path);
std::string currentDir();
std::string homeDir();

// Normalizes to forward slashes for archive / logical package paths.
std::string toForwardSlashes(const std::string& path);
// Normalizes to native separators for Win32 API calls.
std::string toNativeSlashes(const std::string& path);

// True if `path` is a safe relative path that cannot escape a destination
// directory (no drive letter, no leading slash, no ".." component).
bool isSafeRelativePath(const std::string& path);

// Joins a package name (possibly scoped, e.g. "@Apex3/http") into a relative
// path using forward slashes. Returns false for unsafe names.
bool packageNameToPath(const std::string& name, std::string& out);

} // namespace fs
} // namespace apex3

#endif // APEX3_COMMON_FS_H
