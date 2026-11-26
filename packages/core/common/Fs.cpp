#include "common/Fs.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace apex3 {
namespace fs {

namespace {

// Local separator: '\\' on Windows, '/' on POSIX. Path-building code uses
// this in one place so both platforms stay true to their own syntax.
#ifdef _WIN32
const char kSeparator = '\\';
#else
const char kSeparator = '/';
#endif

// Converts path to local separators (Windows: '/' -> '\\', POSIX: '\\' -> '/').
std::string nativePath(const std::string& path) {
    return toNativeSlashes(path);
}

bool isSep(char c) {
    return c == '/' || c == '\\';
}

#ifndef _WIN32
// Cleans "." and "x/.." components in paths not ending with "/"; leading
// relative components ("..") are left as-is. Used by `absolute()`; on
// Windows GetFullPathNameA does the same.
std::string normalizeSlashPath(const std::string& path) {
    bool leading = !path.empty() && path[0] == '/';
    std::vector<std::string> parts;
    std::string current;
    for (std::size_t i = 0; i <= path.size(); ++i) {
        char c = i < path.size() ? path[i] : '/';
        if (c != '/') {
            current += c;
            continue;
        }
        if (current.empty() || current == ".") {
            current.clear();
            continue;
        }
        if (current == ".." && !parts.empty() && parts.back() != "..") {
            parts.pop_back();
            current.clear();
            continue;
        }
        parts.push_back(current);
        current.clear();
    }
    if (parts.empty()) return leading ? "/" : ".";
    std::string out = leading ? "/" : "";
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i != 0) out += "/";
        out += parts[i];
    }
    return out;
}
#endif

} // namespace

Stat stat(const std::string& path) {
    Stat result;
    struct stat info;
    if (::stat(toNativeSlashes(path).c_str(), &info) != 0) return result;
    result.exists = true;
    result.modified = static_cast<long long>(info.st_mtime);
    result.size = static_cast<long long>(info.st_size);
    return result;
}

std::string toForwardSlashes(const std::string& path) {
    std::string out = path;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '\\') out[i] = '/';
    }
    return out;
}

std::string toNativeSlashes(const std::string& path) {
    std::string out = path;
    for (std::size_t i = 0; i < out.size(); ++i) {
#ifdef _WIN32
        if (out[i] == '/') out[i] = '\\';
#else
        if (out[i] == '\\') out[i] = '/';
#endif
    }
    return out;
}

#ifdef _WIN32

bool exists(const std::string& path) {
    DWORD attrs = GetFileAttributesA(nativePath(path).c_str());
    return attrs != INVALID_FILE_ATTRIBUTES;
}

bool isDirectory(const std::string& path) {
    DWORD attrs = GetFileAttributesA(nativePath(path).c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool isFile(const std::string& path) {
    DWORD attrs = GetFileAttributesA(nativePath(path).c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool createDirectories(const std::string& path) {
    std::string native = nativePath(path);
    if (native.empty()) return false;
    if (isDirectory(native)) return true;

    // Create each component in turn. Skip a leading drive like "C:".
    std::string built;
    for (std::size_t i = 0; i < native.size(); ++i) {
        built += native[i];
        bool atEnd = (i + 1 == native.size());
        bool boundary = atEnd || native[i + 1] == '\\';
        if (!boundary) continue;
        if (built.size() == 2 && built[1] == ':') continue; // drive letter
        if (built.empty()) continue;
        if (!CreateDirectoryA(built.c_str(), 0)) {
            DWORD err = GetLastError();
            if (err != ERROR_ALREADY_EXISTS) return false;
        }
    }
    return isDirectory(native);
}

bool removeFile(const std::string& path) {
    if (!DeleteFileA(nativePath(path).c_str())) {
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    }
    return true;
}

bool removeDirectoryRecursive(const std::string& path) {
    std::string native = nativePath(path);
    if (!isDirectory(native)) return true;
    std::vector<DirEntry> entries = listDirectory(native);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        std::string child = join(native, entries[i].name);
        if (entries[i].isDirectory) {
            if (!removeDirectoryRecursive(child)) return false;
        } else {
            if (!removeFile(child)) return false;
        }
    }
    if (!RemoveDirectoryA(native.c_str())) return false;
    return true;
}

bool copyFile(const std::string& from, const std::string& to, bool overwrite) {
    return CopyFileA(nativePath(from).c_str(), nativePath(to).c_str(),
                     overwrite ? FALSE : TRUE) != 0;
}

bool moveFile(const std::string& from, const std::string& to) {
    if (MoveFileExA(nativePath(from).c_str(), nativePath(to).c_str(),
                    MOVEFILE_REPLACE_EXISTING) != 0) return true;
    // Cross-volume fallback: copy then remove the source.
    if (!copyFile(from, to, true)) return false;
    return removeFile(from);
}

std::vector<DirEntry> listDirectory(const std::string& path) {
    std::vector<DirEntry> entries;
    std::string native = nativePath(path);
    std::string pattern = native;
    if (!pattern.empty() && pattern[pattern.size() - 1] != '\\') pattern += '\\';
    pattern += '*';

    WIN32_FIND_DATAA data;
    HANDLE handle = FindFirstFileA(pattern.c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) return entries;

    do {
        std::string name = data.cFileName;
        if (name == "." || name == "..") continue;
        DirEntry entry;
        entry.name = name;
        entry.isDirectory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        entries.push_back(entry);
    } while (FindNextFileA(handle, &data));
    FindClose(handle);
    return entries;
}

#else // !_WIN32

bool exists(const std::string& path) {
    struct stat info;
    return ::stat(path.c_str(), &info) == 0;
}

bool isDirectory(const std::string& path) {
    struct stat info;
    return ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

bool isFile(const std::string& path) {
    struct stat info;
    return ::stat(path.c_str(), &info) == 0 && !S_ISDIR(info.st_mode);
}

bool createDirectories(const std::string& path) {
    if (path.empty()) return false;
    if (isDirectory(path)) return true;

    // Her bileseni sirayla olustur (Windows dalinin dongusu ile ayni).
    std::string built;
    for (std::size_t i = 0; i < path.size(); ++i) {
        built += path[i];
        bool atEnd = (i + 1 == path.size());
        bool boundary = atEnd || path[i + 1] == '/';
        if (!boundary) continue;
        std::string component = built;
        while (component.size() > 1 && component[component.size() - 1] == '/') {
            component.erase(component.size() - 1);
        }
        if (component.empty() || component == "/") continue;
        if (::mkdir(component.c_str(), 0755) != 0 && errno != EEXIST) {
            return false;
        }
    }
    return isDirectory(path);
}

bool removeFile(const std::string& path) {
    if (::unlink(path.c_str()) == 0) return true;
    // Windows: dosya zaten yokken DeleteFile da basarisiz olur ama "not found"
    // doner ve islem basarili sayilir; POSIX ayni anlama karsilik gelir.
    return errno == ENOENT;
}

bool removeDirectoryRecursive(const std::string& path) {
    std::string native = nativePath(path);
    if (!isDirectory(native)) return true;
    std::vector<DirEntry> entries = listDirectory(native);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        std::string child = join(native, entries[i].name);
        if (entries[i].isDirectory) {
            if (!removeDirectoryRecursive(child)) return false;
        } else {
            if (!removeFile(child)) return false;
        }
    }
    if (::rmdir(native.c_str()) != 0) return false;
    return true;
}

bool copyFile(const std::string& from, const std::string& to, bool overwrite) {
    if (!overwrite && exists(to)) return false;
    std::string data;
    if (!readFileBytes(from, data)) return false;
    return writeFileBytes(to, data);
}

bool moveFile(const std::string& from, const std::string& to) {
    if (::rename(from.c_str(), to.c_str()) == 0) return true;
    // Cross-device fallback: copy then remove the source.
    if (!copyFile(from, to, true)) return false;
    return removeFile(from);
}

std::vector<DirEntry> listDirectory(const std::string& path) {
    std::vector<DirEntry> entries;
    DIR* dir = ::opendir(path.c_str());
    if (dir == NULL) return entries;

    struct dirent* item = NULL;
    while ((item = ::readdir(dir)) != NULL) {
        std::string name = item->d_name;
        if (name == "." || name == "..") continue;
        DirEntry entry;
        entry.name = name;
        bool isDir = false;
#ifdef DT_UNKNOWN
        if (item->d_type != DT_UNKNOWN) {
            isDir = (item->d_type == DT_DIR);
        } else
#endif
        {
            struct stat info;
            if (::stat(join(path, name).c_str(), &info) == 0) {
                isDir = S_ISDIR(info.st_mode);
            }
        }
        entry.isDirectory = isDir;
        entries.push_back(entry);
    }
    ::closedir(dir);
    return entries;
}

#endif // _WIN32

bool readFileBytes(const std::string& path, std::string& out) {
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

bool writeFileBytes(const std::string& path, const std::string& data) {
    std::string parentDir = parent(path);
    if (!parentDir.empty() && !isDirectory(parentDir)) {
        if (!createDirectories(parentDir)) return false;
    }
    std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    if (!data.empty()) out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(out);
}

std::string join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    std::string out = a;
    if (!isSep(out[out.size() - 1])) out += kSeparator;
    return out + b;
}

std::string parent(const std::string& path) {
    std::string native = toNativeSlashes(path);
    while (native.size() > 1 && isSep(native[native.size() - 1])) {
        native.erase(native.size() - 1);
    }
    std::size_t pos = native.find_last_of("\\/");
    if (pos == std::string::npos) return std::string();
#ifdef _WIN32
    if (pos == 2 && native[1] == ':') return native.substr(0, 3); // "C:\"
#else
    if (pos == 0) return native.substr(0, 1); // "/a" -> "/"
#endif
    return native.substr(0, pos);
}

std::string filename(const std::string& path) {
    std::string native = toNativeSlashes(path);
    std::size_t pos = native.find_last_of("\\/");
    if (pos == std::string::npos) return native;
    return native.substr(pos + 1);
}

std::string extension(const std::string& path) {
    std::string name = filename(path);
    std::size_t pos = name.find_last_of('.');
    if (pos == std::string::npos) return std::string();
    return name.substr(pos);
}

#ifdef _WIN32

std::string absolute(const std::string& path) {
    char buffer[MAX_PATH * 4];
    DWORD len = GetFullPathNameA(toNativeSlashes(path).c_str(),
                                 static_cast<DWORD>(sizeof(buffer)), buffer, 0);
    if (len == 0 || len >= sizeof(buffer)) return toNativeSlashes(path);
    return std::string(buffer, len);
}

std::string currentDir() {
    char buffer[MAX_PATH * 4];
    DWORD len = GetCurrentDirectoryA(static_cast<DWORD>(sizeof(buffer)), buffer);
    if (len == 0) return std::string(".");
    return std::string(buffer, len);
}

std::string homeDir() {
    char buffer[MAX_PATH * 4];
    DWORD len = GetEnvironmentVariableA("USERPROFILE",
                                        buffer, static_cast<DWORD>(sizeof(buffer)));
    if (len == 0 || len >= sizeof(buffer)) return currentDir();
    return std::string(buffer, len);
}

#else // !_WIN32

std::string absolute(const std::string& path) {
    std::string native = toNativeSlashes(path);
    if (native.empty()) return currentDir();
    if (native[0] == '/') return normalizeSlashPath(native);
    return normalizeSlashPath(currentDir() + "/" + native);
}

std::string currentDir() {
    char buffer[4096];
    if (::getcwd(buffer, sizeof(buffer)) == NULL) return std::string(".");
    return std::string(buffer);
}

std::string homeDir() {
    const char* home = ::getenv("HOME");
    if (home == NULL || home[0] == '\0') return currentDir();
    return std::string(home);
}

#endif // _WIN32

bool isSafeRelativePath(const std::string& path) {
    if (path.empty()) return false;
    if (path.find(':') != std::string::npos) return false;
    if (path[0] == '/' || path[0] == '\\') return false;

    std::string component;
    for (std::size_t i = 0; i <= path.size(); ++i) {
        char c = i < path.size() ? path[i] : '/';
        if (c == '/' || c == '\\') {
            if (component.empty()) return false;
            if (component == "..") return false;
            component.clear();
        } else {
            component += c;
        }
    }
    return true;
}

bool packageNameToPath(const std::string& name, std::string& out) {
    if (name.empty()) return false;
    bool scopeEmpty = false;
    for (std::size_t i = 0; i < name.size(); ++i) {
        char c = name[i];
        bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                       c == '.' || c == '@' || c == '/';
        if (!allowed) return false;
    }
    if (name.find("..") != std::string::npos) return false;
    if (name[0] == '/' || name[name.size() - 1] == '/') return false;
    if (name[0] == '@' && (name.size() < 2 || name[1] == '/')) scopeEmpty = true;
    if (scopeEmpty) return false;

    out = toForwardSlashes(name);
    return true;
}

std::string getEnv(const std::string& name, const std::string& fallback) {
    if (name.empty()) return fallback;
#ifdef _WIN32
    char buffer[32768];
    DWORD len = GetEnvironmentVariableA(name.c_str(), buffer,
                                        static_cast<DWORD>(sizeof(buffer)));
    if (len == 0 || len >= sizeof(buffer)) return fallback;
    return std::string(buffer, len);
#else
    const char* value = ::getenv(name.c_str());
    if (value == NULL || value[0] == '\0') return fallback;
    return std::string(value);
#endif
}

#ifdef _WIN32

std::string canonical(const std::string& path) {
    // Resolves symlinks / junctions / subst drives so that a served path can
    // never point outside the served root. Falls back to GetFullPathNameA
    // when the file cannot be opened (it may not exist yet).
    HANDLE handle = CreateFileA(toNativeSlashes(path).c_str(), 0,
                                FILE_SHARE_READ | FILE_SHARE_WRITE |
                                    FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING,
                                FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (handle == INVALID_HANDLE_VALUE) return absolute(path);

    char buffer[MAX_PATH * 4];
    DWORD len = GetFinalPathNameByHandleA(handle, buffer,
                                          static_cast<DWORD>(sizeof(buffer)),
                                          FILE_NAME_NORMALIZED);
    CloseHandle(handle);
    if (len == 0 || len >= sizeof(buffer)) return absolute(path);

    std::string resolved(buffer, len);
    // "\\?\C:\..." -> "C:\..."
    if (resolved.size() > 4 && resolved.compare(0, 4, "\\\\?\\") == 0) {
        resolved = resolved.substr(4);
    }
    return resolved;
}

#else // !_WIN32

std::string canonical(const std::string& path) {
    // Symlink'leri de cozerek mutlak yola indirir; dosya yoksa `absolute()`
    // ile devam eder (sunucunun disari tasma denetimi buna dayanir).
    char resolved[4096];
    if (::realpath(path.c_str(), resolved) == NULL) return absolute(path);
    return std::string(resolved);
}

#endif // _WIN32

std::string expandEnv(const std::string& text) {
    std::string out;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t open = text.find("${ENV:", pos);
        if (open == std::string::npos) {
            out += text.substr(pos);
            break;
        }
        out += text.substr(pos, open - pos);
        std::size_t close = text.find('}', open + 6);
        if (close == std::string::npos) {
            out += text.substr(open);
            break;
        }
        std::string name = text.substr(open + 6, close - open - 6);
        out += getEnv(name);
        pos = close + 1;
    }
    return out;
}

bool isLoopbackAddress(const std::string& address) {
    // Empty/unknown client means "not a remote visitor" (CLI runs, unit
    // tests) and keeps full diagnostics.
    if (address.empty()) return true;
    std::string value = address;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] >= 'A' && value[i] <= 'Z') {
            value[i] = static_cast<char>(value[i] + 32);
        }
    }
    if (value == "127.0.0.1" || value == "localhost" || value == "::1" ||
        value == "[::1]") {
        return true;
    }
    // "127.x.y.z" and the IPv4-mapped IPv6 form "::ffff:127.x.y.z".
    if (value.compare(0, 7, "127.") == 0) return true;
    if (value.compare(0, 10, "::ffff:127.") == 0) return true;
    return false;
}

bool appendFileBytes(const std::string& path, const std::string& data) {
    std::ofstream file(nativePath(path), std::ios::binary | std::ios::app);
    if (!file) return false;
    file.write(data.data(), static_cast<std::streamsize>(data.size()));
    return file.good();
}

bool globMatch(const std::string& pattern, const std::string& text) {
    std::size_t pi = 0, ti = 0;
    std::size_t star = std::string::npos, mark = 0;
    while (ti < text.size()) {
        if (pi < pattern.size() &&
            (pattern[pi] == text[ti] || pattern[pi] == '?')) {
            ++pi;
            ++ti;
        } else if (pi < pattern.size() && pattern[pi] == '*') {
            star = pi++;
            mark = ti;
        } else if (star != std::string::npos) {
            pi = star + 1;
            ti = ++mark;
        } else {
            return false;
        }
    }
    while (pi < pattern.size() && pattern[pi] == '*') ++pi;
    return pi == pattern.size();
}

std::vector<std::string> glob(const std::string& pattern) {
    std::string dir;
    std::string base = pattern;
    std::size_t sep = pattern.find_last_of("\\/");
    if (sep != std::string::npos) {
        dir = pattern.substr(0, sep + 1);
        base = pattern.substr(sep + 1);
    }
    std::vector<std::string> out;
    std::vector<DirEntry> entries =
        listDirectory(dir.empty() ? currentDir() : dir);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (!globMatch(base, entries[i].name)) continue;
        out.push_back(dir.empty() ? entries[i].name
                                  : join(dir, entries[i].name));
    }
    return out;
}

} // namespace fs
} // namespace apex3
