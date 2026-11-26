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

// Lightweight file fingerprint used by the live-reload watcher.
struct Stat {
    bool exists = false;
    long long modified = 0; // seconds since epoch
    long long size = 0;
};

Stat stat(const std::string& path);

bool exists(const std::string& path);
bool isDirectory(const std::string& path);
bool isFile(const std::string& path);

bool createDirectories(const std::string& path);
bool removeFile(const std::string& path);
bool removeDirectoryRecursive(const std::string& path);
bool copyFile(const std::string& from, const std::string& to, bool overwrite);
bool moveFile(const std::string& from, const std::string& to);

bool readFileBytes(const std::string& path, std::string& out);
bool writeFileBytes(const std::string& path, const std::string& data);
bool appendFileBytes(const std::string& path, const std::string& data);

std::vector<DirEntry> listDirectory(const std::string& path);
// '*' matches any run of characters, '?' matches exactly one character.
bool globMatch(const std::string& pattern, const std::string& text);
// Returns matching entries as paths (same directory prefix as `pattern`).
std::vector<std::string> glob(const std::string& pattern);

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

// Reads an environment variable. Returns `fallback` when it is not set.
std::string getEnv(const std::string& name,
                   const std::string& fallback = std::string());

// Resolves `path` to its final on-disk location (symlinks / junctions /
// subst drives expanded). Falls back to `absolute()` when the handle cannot
// be opened. Used by the server to keep the served tree escape-proof.
std::string canonical(const std::string& path);

// Expands `${ENV:NAME}` placeholders (environment indirection for secrets in
// config.xml). Unknown variables expand to an empty string.
std::string expandEnv(const std::string& text);

// Returns the loopback spellings of a client address ("127.0.0.1", "::1",
// "localhost", mapped forms). Unknown/empty input counts as local so that
// offline runs keep full diagnostics.
bool isLoopbackAddress(const std::string& address);

// True if `path` is a safe relative path that cannot escape a destination
// directory (no drive letter, no leading slash, no ".." component).
bool isSafeRelativePath(const std::string& path);

// Joins a package name (possibly scoped, e.g. "@Apex3/http") into a relative
// path using forward slashes. Returns false for unsafe names.
bool packageNameToPath(const std::string& name, std::string& out);

} // namespace fs
} // namespace apex3

#endif // APEX3_COMMON_FS_H
