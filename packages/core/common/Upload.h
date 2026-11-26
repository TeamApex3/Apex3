#ifndef APEX3_COMMON_UPLOAD_H
#define APEX3_COMMON_UPLOAD_H

#include <algorithm>
#include <cctype>
#include <string>

#include "common/Fs.h"
#include "config/Config.h"

namespace apex3 {
namespace upload {

// Keeps only the final path component and replaces characters that could
// escape a directory or confuse a shell. Returns an empty string when nothing
// safe remains.
inline std::string safeFileName(const std::string& filename) {
    std::size_t slash = filename.find_last_of("/\\");
    std::string base = slash == std::string::npos ? filename
                                                  : filename.substr(slash + 1);
    std::string out;
    for (std::size_t i = 0; i < base.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(base[i]);
        if (std::isalnum(c) || c == '.' || c == '-' || c == '_') {
            out += static_cast<char>(c);
        } else {
            out += '_';
        }
    }
    while (out.size() > 2 && out[0] == '.' && out[1] == '.') out.erase(0, 1);
    if (out == "." || out == "..") return std::string();
    return out;
}

inline std::string lowerCopy(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i)
        if (out[i] >= 'A' && out[i] <= 'Z')
            out[i] = static_cast<char>(out[i] - 'A' + 'a');
    return out;
}

inline bool extensionAllowed(const std::string& filename,
                             const std::string& allowed) {
    std::size_t dot = filename.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= filename.size()) return false;
    std::string ext = lowerCopy(filename.substr(dot + 1));
    std::size_t start = 0;
    for (;;) {
        std::size_t comma = allowed.find(',', start);
        std::string item = lowerCopy(allowed.substr(
            start, comma == std::string::npos ? std::string::npos
                                              : comma - start));
        while (!item.empty() && item[0] == ' ') item.erase(0, 1);
        if (item == ext) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

inline bool relativeDir(const std::string& dir) {
    if (dir.empty()) return true;
    if (dir[0] == '/' || dir[0] == '\\') return false;
    if (dir.size() > 1 && dir[1] == ':') return false;
    std::size_t start = 0;
    for (;;) {
        std::size_t sep = dir.find_first_of("/\\", start);
        std::string part = dir.substr(start, sep == std::string::npos
                                                 ? std::string::npos
                                                 : sep - start);
        if (part == "..") return false;
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    return true;
}

// Validates and writes one multipart file. `baseDir` is the configured upload
// root; `dir` is a relative sub-directory supplied by the script.
inline bool save(const SecuritySettings& security, const std::string& baseDir,
                 const std::string& dir, const std::string& filename,
                 const std::string& data, std::string& pathOut,
                 std::string& errorOut) {
    std::string safe = safeFileName(filename);
    if (safe.empty()) {
        errorOut = "upload.save() rejected an unsafe filename";
        return false;
    }
    if (!extensionAllowed(safe, security.uploadExt)) {
        errorOut = "upload.save() file type is not allowed";
        return false;
    }
    if (data.size() > security.maxUpload) {
        errorOut = "upload.save() file exceeds the configured size limit";
        return false;
    }
    if (!relativeDir(dir)) {
        errorOut = "upload.save() destination must be a relative path";
        return false;
    }
    std::string targetDir = dir.empty() ? baseDir : fs::join(baseDir, dir);
    if (!fs::createDirectories(targetDir)) {
        errorOut = "upload.save() could not create the destination directory";
        return false;
    }
    std::string target = fs::join(targetDir, safe);
    if (!fs::writeFileBytes(target, data)) {
        errorOut = "upload.save() could not write the file";
        return false;
    }
    pathOut = target;
    return true;
}

} // namespace upload
} // namespace apex3

#endif // APEX3_COMMON_UPLOAD_H
