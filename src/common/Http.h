#ifndef APEX3_COMMON_HTTP_H
#define APEX3_COMMON_HTTP_H

#include <string>

namespace apex3 {

struct HttpResponse {
    bool ok = false;
    int status = 0;
    std::string body;
    std::string error;
};

// Minimal HTTPS/HTTP client built on WinINet (Windows). Used by the package
// manager to fetch registry indexes and .apackage archives.
class Http {
public:
    static HttpResponse get(const std::string& url);
    static bool downloadToFile(const std::string& url, const std::string& destPath,
                               std::string& error);
};

// Percent-decodes a URL component: "%20" -> " ", "+" -> " ". Invalid sequences
// are passed through literally.
std::string urlDecode(const std::string& value);

// Percent-codes a URL component. Safe unreserved characters are kept as-is.
std::string urlEncode(const std::string& value);

} // namespace apex3

#endif // APEX3_COMMON_HTTP_H
