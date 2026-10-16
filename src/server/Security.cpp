#include "server/Security.h"

#include <algorithm>

#include "common/Fs.h"

namespace apex3 {
namespace server {

namespace {

// Built-in deny rules. They always apply so a config.xml with database
// credentials can never be fetched, whatever the project config says.
const char* const kDefaultDenyPatterns[] = {
    "config.xml",          // configuration (credentials, secrets)
    "*.env", ".env", ".env.*", // environment files
    "*.bak", "*.old", "*.orig", "*.save", "*~", // editor backups
    "*.sql", "*.sqlite", "*.sqlite3", "*.db", "*.db3", // databases
    "*.log", "*.lock",                     // logs + lockfiles
    "*.pem", "*.key", "*.pfx", "*.p12",    // private keys / certificates
    "*.apackage", "apex3.lock",            // package archives + lock
    "apex3_packages", "apex3_packages/*",  // package store
};
const std::size_t kDefaultDenyCount =
    sizeof(kDefaultDenyPatterns) / sizeof(kDefaultDenyPatterns[0]);

bool isDotSegment(const std::string& segment) {
    return !segment.empty() && segment[0] == '.';
}

// Splits into lowercase segments and reports whether any of them is hidden
// (".git", ".env", ...).
bool hasHiddenSegment(const std::string& relativePath) {
    std::size_t start = 0;
    while (start <= relativePath.size()) {
        std::size_t slash = relativePath.find('/', start);
        std::string segment = relativePath.substr(
            start, slash == std::string::npos ? std::string::npos : slash - start);
        if (isDotSegment(segment)) return true;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return false;
}

std::string lowerCopy(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') {
            out[i] = static_cast<char>(out[i] + 32);
        }
    }
    return out;
}

} // namespace

std::string sanitizeHeaderValue(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (c == '\r' || c == '\n' || c == '\0') continue; // response splitting
        out += c;
    }
    return out;
}

bool globMatch(const std::string& pattern, const std::string& text) {
    // Iterative backtracking matcher; '*' never crosses '/'.
    std::size_t p = 0, t = 0;
    std::size_t starP = std::string::npos, starT = 0;
    auto lower = [](char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
    };
    while (t < text.size()) {
        if (p < pattern.size() &&
            (lower(pattern[p]) == lower(text[t]) || pattern[p] == '?')) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            starP = p++;
            starT = t;
        } else if (starP != std::string::npos && text[starT] != '/') {
            p = starP + 1;
            t = ++starT;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

bool isDeniedPath(const Config& config, const std::string& relativePath) {
    if (relativePath.empty()) return false;

    std::string normalized = fs::toForwardSlashes(relativePath);
    while (!normalized.empty() && normalized[0] == '/') {
        normalized.erase(0, 1);
    }
    std::string lower = lowerCopy(normalized);

    // Hidden segments (.git, .env, .htaccess, ...) are refused outright.
    if (config.security.denyHidden && hasHiddenSegment(lower)) return true;

    // The package store is code + manifests: never served as static content
    // (matched on the first path segment so nested files are covered too).
    if (lower == "apex3_packages" || lower == "apex3.lock" ||
        lower.compare(0, 15, "apex3_packages/") == 0) {
        return true;
    }

    // Built-in patterns (match against the full path and the file name).
    std::size_t slash = lower.find_last_of('/');
    std::string base =
        slash == std::string::npos ? lower : lower.substr(slash + 1);
    for (std::size_t i = 0; i < kDefaultDenyCount; ++i) {
        if (globMatch(kDefaultDenyPatterns[i], lower) ||
            globMatch(kDefaultDenyPatterns[i], base)) {
            return true;
        }
    }

    // Project extra patterns from <security><deny patterns="..."/>.
    for (std::size_t i = 0; i < config.security.extraPatterns.size(); ++i) {
        const std::string& pattern = config.security.extraPatterns[i];
        if (globMatch(pattern, lower) || globMatch(pattern, base)) return true;
    }

    // The access log (and anything else explicitly named) is never served.
    if (!config.log.file.empty()) {
        std::string logPath = lowerCopy(
            fs::toForwardSlashes(fs::absolute(config.log.file)));
        std::string abs = lowerCopy(fs::toForwardSlashes(fs::absolute(normalized)));
        if (logPath == abs) return true;
        if (lowerCopy(fs::filename(config.log.file)) == base &&
            !config.log.file.empty()) {
            // Same file name anywhere under the root: refuse, the log may
            // contain session/cookie material.
            return true;
        }
    }

    return false;
}

bool isAllowedHost(const Config& config, const std::string& host) {
    std::vector<std::string> allowed = config.security.hosts;
    if (allowed.empty()) {
        allowed.push_back("localhost");
        allowed.push_back("127.0.0.1");
        allowed.push_back("[::1]");
        allowed.push_back("*.localhost");
        if (!config.server.host.empty() && config.server.host != "0.0.0.0" &&
            config.server.host != "*") {
            allowed.push_back(config.server.host);
        }
    }

    std::string value = lowerCopy(host);
    // Strip the port ("localhost:8080" -> "localhost"); keep IPv6 brackets.
    std::size_t colon = value.rfind(':');
    if (colon != std::string::npos && value.find(']') < colon) {
        // "[::1]:8080" -> "[::1]"
        value = value.substr(0, colon);
    } else if (colon != std::string::npos && value.find(':') == colon) {
        value = value.substr(0, colon);
    }
    if (value.empty()) return true; // HTTP/1.0 client without a Host header

    for (std::size_t i = 0; i < allowed.size(); ++i) {
        if (allowed[i] == "*") return true;
        if (globMatch(allowed[i], value)) return true;
    }
    return false;
}

namespace {

void setHeader(ServerResponse& response, const std::string& name,
               const std::string& value) {
    std::string wanted = lowerCopy(name);
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (lowerCopy(response.headers[i].first) == wanted) {
            response.headers[i].second = value;
            return;
        }
    }
    response.headers.push_back(std::make_pair(name, value));
}

} // namespace

void applyResponseHeaders(ServerResponse& response, const Config& config) {
    if (config.security.nosniff) {
        setHeader(response, "X-Content-Type-Options", "nosniff");
    }
    if (!config.security.frameOptions.empty()) {
        setHeader(response, "X-Frame-Options", config.security.frameOptions);
    }
    if (!config.security.referrerPolicy.empty()) {
        setHeader(response, "Referrer-Policy", config.security.referrerPolicy);
    }
    if (!config.security.contentSecurityPolicy.empty()) {
        setHeader(response, "Content-Security-Policy",
                  config.security.contentSecurityPolicy);
    }
    if (config.security.hsts) {
        setHeader(response, "Strict-Transport-Security",
                  "max-age=31536000");
    }
}

bool RateLimiter::allow(const std::string& address, long long nowSeconds,
                        const Config& config, int& retryAfter) {
    retryAfter = 0;
    if (config.security.rateLimit <= 0) return true;

    Bucket& bucket = buckets_[address.empty() ? "?" : address];
    if (bucket.bannedUntil > nowSeconds) {
        retryAfter = static_cast<int>(bucket.bannedUntil - nowSeconds);
        return false;
    }
    long long window = config.security.rateWindow > 0 ? config.security.rateWindow : 60;
    if (bucket.count == 0 || nowSeconds - bucket.windowStart >= window) {
        bucket.windowStart = nowSeconds;
        bucket.count = 0;
        bucket.bannedUntil = 0;
    }
    if (bucket.count >= config.security.rateLimit) {
        bucket.bannedUntil = nowSeconds + (config.security.rateBan > 0
                                               ? config.security.rateBan
                                               : 1);
        retryAfter = static_cast<int>(bucket.bannedUntil - nowSeconds);
        return false;
    }
    ++bucket.count;
    return true;
}

bool RateLimiter::isBanned(const std::string& address, long long nowSeconds,
                           const Config& config) {
    std::map<std::string, Bucket>::const_iterator it =
        buckets_.find(address.empty() ? "?" : address);
    if (it == buckets_.end()) return false;
    return it->second.bannedUntil > nowSeconds &&
           config.security.rateLimit > 0;
}

void RateLimiter::prune(long long nowSeconds, const Config& config) {
    long long window = config.security.rateWindow > 0 ? config.security.rateWindow : 60;
    long long keep = window + (config.security.rateBan > 0 ? config.security.rateBan : 1);
    if (buckets_.size() < 4096) return; // only prune once the map gets big
    for (std::map<std::string, Bucket>::iterator it = buckets_.begin();
         it != buckets_.end();) {
        if (nowSeconds - it->second.windowStart > keep * 4 &&
            it->second.bannedUntil < nowSeconds) {
            buckets_.erase(it++);
        } else {
            ++it;
        }
    }
}

} // namespace server
} // namespace apex3
