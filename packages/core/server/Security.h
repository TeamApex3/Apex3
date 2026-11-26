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

// Replaces the value of a `token` query parameter with REDACTED so the HMAC
// live-reload token never reaches the access log. Other parameters are kept.
std::string redactQueryToken(const std::string& target);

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
// A non-empty `nonce` switches CSP to the nonce-based policy from
// <security csp="nonce"/> (see buildCspHeader).
void applyResponseHeaders(ServerResponse& response, const Config& config,
                          const std::string& nonce = std::string());

// --- live reload socket + CSP helpers (exposed for tests) -------------------

// Token embedded in the injected live-reload client and required on upgrade.
// Uses the configured session secret when present, otherwise a process-lifetime
// random secret, so a browser tab cannot be hijacked by a cross-site page.
std::string liveTokenForConfig(const Config& config);
bool validLiveToken(const Config& config, const std::string& token);

// "self" (default) accepts only same-origin Origin headers; "*" opts out;
// a comma-separated list is an explicit allowlist. Non-browser clients may
// omit Origin, but still need the token when ws-token is on.
bool isAllowedWsOrigin(const Config& config, const std::string& origin,
                       const std::string& hostHeader);

// Fresh nonce (safe for an HTML attribute and a CSP directive).
std::string freshCspNonce();
// CSP header for a response. `nonce` empty => the configured static policy.
std::string buildCspHeader(const Config& config, const std::string& nonce);

// --- CSRF helpers (exposed for tests and both script engines) ---------------
// `<security csrf="on" csrf-param="csrf_token"/>` signs a random nonce with the
// configured session secret (or a process-lifetime secret when none is set).
// Tokens are stateless; templates may also use the session-bound
// csrf.token() / csrf.verify() helpers.
std::string newCsrfToken(const Config& config);
bool verifyCsrfToken(const Config& config, const std::string& token);
// Looks for the token in the configured form/query parameter first, then in
// X-CSRF-Token / X-Csrf-Token.
std::string csrfTokenFromRequest(const Config& config, const HttpRequest& request);
// True for methods that change state and therefore need CSRF protection.
bool isCsrfMutableMethod(const std::string& method);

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
