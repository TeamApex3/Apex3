#ifndef APEX3_INTERP_SESSION_H
#define APEX3_INTERP_SESSION_H

#include <map>
#include <string>

#include "config/Config.h"

namespace apex3 {
namespace session {

// Parses a Cookie header ("a=1; b=2") into a map.
void parseCookieHeader(const std::string& header,
                       std::map<std::string, std::string>& out);

// Serializes a session map into a cookie payload ("k1=v1&k2=v2"). Keys and
// values are percent-encoded, so ';' / '=' / CR / LF inside a value can never
// break the header or smuggle a new pair.
std::string serializeSession(
    const std::map<std::string, std::string>& session);

// Inverse of serializeSession().
void deserializeSession(const std::string& value,
                        std::map<std::string, std::string>& out);

// Signs a payload as "<hmac-sha256-hex>.<payload>" so a visitor can never
// forge session contents. An empty secret means "development mode": the
// payload travels unsigned (backwards compatible).
std::string signSessionPayload(const std::string& payload,
                               const std::string& secret);

// Verifies a cookie value produced by signSessionPayload(). Returns false
// when the signature is missing, malformed or wrong — the caller then starts
// with an empty session instead of trusting tampered data.
bool verifySessionCookie(const std::string& value, const std::string& secret,
                         std::string& payloadOut);

// Attributes appended to the session cookie (Path/HttpOnly/SameSite/Secure).
std::string sessionCookieAttributes(const SessionSettings& settings);

// Full Set-Cookie header value. maxAge < 0 => session cookie (no Max-Age).
std::string buildSetCookie(const std::string& name, const std::string& value,
                           long long maxAge, const SessionSettings& settings);

// Name of the session cookie (configurable, default "apex3_session").
std::string cookieName(const SessionSettings& settings);

} // namespace session
} // namespace apex3

#endif // APEX3_INTERP_SESSION_H
