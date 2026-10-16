#ifndef APEX3_SERVER_SECURITY_H
#define APEX3_SERVER_SECURITY_H

#include <map>
#include <string>
#include <vector>

#include "config/Config.h"
#include "server/HttpRequest.h"

namespace apex3 {
namespace server {

// Strips CR/LF and other control characters from a header name or value so a
// script-supplied value can never split the response (header injection).
std::string sanitizeHeaderValue(const std::string& value);

// Glob matcher used by the deny rules: '*' matches any run of characters
// except '/', matching is case-insensitive. Exposed for tests.
bool globMatch(const std::string& pattern, const std::string& text);

// True when `relativePath` (forward slashes, no leading slash) must never be
// served: built-in defaults (config.xml, dotfiles, backups, *.sql/*.log/...)
// plus <security><deny patterns="..."/>.
bool isDeniedPath(const Config& config, const std::string& relativePath);

// True when the request Host header is allowed. An empty configured list
// allows the loopback spellings plus server.host; "*" disables the check.
bool isAllowedHost(const Config& config, const std::string& host);

// Adds the configured hardening headers (nosniff / frame / referrer / csp /
// hsts) and, when identity is enabled, the Server / X-Powered-By headers.
// Idempotent: a header already present is replaced, never duplicated.
void applyResponseHeaders(ServerResponse& response, const Config& config);

// Per-client request limiter driven by <security rate/window/ban>. Windowed
// counter + short ban; the server is single-threaded so no locking is needed.
class RateLimiter {
public:
    // Returns false when `address` may not be served right now; `retryAfter`
    // (seconds) is set to how long the client should wait.
    bool allow(const std::string& address, long long nowSeconds,
               const Config& config, int& retryAfter);

    // True when the client is currently banned (independent of the limit).
    bool isBanned(const std::string& address, long long nowSeconds,
                  const Config& config);

    // Drops stale entries so the map cannot grow without bound.
    void prune(long long nowSeconds, const Config& config);

private:
    struct Bucket {
        long long windowStart = 0;
        int count = 0;
        long long bannedUntil = 0;
    };
    std::map<std::string, Bucket> buckets_;
};

} // namespace server
} // namespace apex3

#endif // APEX3_SERVER_SECURITY_H
