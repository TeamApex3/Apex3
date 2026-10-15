#include "common/Fs.h"

#include <fstream>
#include <sstream>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace apex3 {
namespace fs {

namespace {

std::string widenToNative(const std::string& path) {
    return toNativeSlashes(path);
}

bool isSep(char c) {
    return c == '/' || c == '\\';
}

} // namespace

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
        if (out[i] == '/') out[i] = '\\';
    }
    return out;
}

bool exists(const std::string& path) {
    DWORD attrs = GetFileAttributesA(widenToNative(path).c_str());
    return attrs != INVALID_FILE_ATTRIBUTES;
}

bool isDirectory(const std::string& path) {
    DWORD attrs = GetFileAttributesA(widenToNative(path).c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool isFile(const std::string& path) {
    DWORD attrs = GetFileAttributesA(widenToNative(path).c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool createDirectories(const std::string& path) {
    std::string native = widenToNative(path);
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
    if (!DeleteFileA(widenToNative(path).c_str())) {
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    }
    return true;
}

bool removeDirectoryRecursive(const std::string& path) {
    std::string native = widenToNative(path);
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
    return CopyFileA(widenToNative(from).c_str(), widenToNative(to).c_str(),
                     overwrite ? FALSE : TRUE) != 0;
}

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

std::vector<DirEntry> listDirectory(const std::string& path) {
    std::vector<DirEntry> entries;
    std::string native = widenToNative(path);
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

std::string join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    std::string out = a;
    if (!isSep(out[out.size() - 1])) out += '\\';
    return out + b;
}

std::string parent(const std::string& path) {
    std::string native = toNativeSlashes(path);
    while (native.size() > 1 && native[native.size() - 1] == '\\') {
        native.erase(native.size() - 1);
    }
    std::size_t pos = native.find_last_of("\\/");
    if (pos == std::string::npos) return std::string();
    if (pos == 2 && native[1] == ':') return native.substr(0, 3); // "C:\"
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

} // namespace fs
} // namespace apex3
