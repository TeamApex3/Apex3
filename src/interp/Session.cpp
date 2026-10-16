#include "interp/Session.h"

#include <cctype>
#include <cstdlib>

#include "common/Hmac.h"
#include "server/Security.h"

namespace apex3 {
namespace session {

namespace {

bool isUnreserved(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
           c == '~';
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percentDecode(const std::string& value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '%' && i + 2 < value.size()) {
            int high = hexValue(value[i + 1]);
            int low = hexValue(value[i + 2]);
            if (high >= 0 && low >= 0) {
                out += static_cast<char>((high << 4) | low);
                i += 2;
                continue;
            }
        }
        out += value[i];
    }
    return out;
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

void parseCookieHeader(const std::string& header,
                       std::map<std::string, std::string>& out) {
    std::size_t pos = 0;
    while (pos < header.size()) {
        std::size_t semi = header.find(';', pos);
        std::string pair = header.substr(pos, semi == std::string::npos
                                                 ? std::string::npos
                                                 : semi - pos);
        std::size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            std::string name = pair.substr(0, eq);
            std::string value = pair.substr(eq + 1);
            while (!name.empty() && name[0] == ' ') name.erase(0, 1);
            while (!name.empty() && name[name.size() - 1] == ' ') {
                name.erase(name.size() - 1);
            }
            while (!value.empty() && value[0] == ' ') value.erase(0, 1);
            while (!value.empty() && value[value.size() - 1] == ' ') {
                value.erase(value.size() - 1);
            }
            if (!name.empty()) out[lowerCopy(name)] = value;
        }
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
}

std::string serializeSession(
    const std::map<std::string, std::string>& session) {
    std::string out;
    for (std::map<std::string, std::string>::const_iterator it =
             session.begin();
         it != session.end(); ++it) {
        if (!out.empty()) out += '&';
        out += percentEncode(it->first) + "=" + percentEncode(it->second);
    }
    return out;
}

void deserializeSession(const std::string& value,
                        std::map<std::string, std::string>& out) {
    std::size_t pos = 0;
    while (pos < value.size()) {
        std::size_t amp = value.find('&', pos);
        std::string pair = value.substr(pos, amp == std::string::npos
                                                 ? std::string::npos
                                                 : amp - pos);
        std::size_t eq = pair.find('=');
        if (eq != std::string::npos) {
            out[percentDecode(pair.substr(0, eq))] =
                percentDecode(pair.substr(eq + 1));
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
}

std::string signSessionPayload(const std::string& payload,
                               const std::string& secret) {
    if (secret.empty()) return payload;
    return hmacSha256Hex(secret, payload) + "." + payload;
}

bool verifySessionCookie(const std::string& value, const std::string& secret,
                         std::string& payloadOut) {
    if (secret.empty()) { // development mode: unsigned cookies are accepted
        payloadOut = value;
        return true;
    }
    std::size_t dot = value.find('.');
    if (dot != 64) return false; // hex SHA-256 is exactly 64 characters
    std::string signature = value.substr(0, dot);
    std::string payload = value.substr(dot + 1);
    std::string expected = hmacSha256Hex(secret, payload);
    if (!constantTimeEquals(signature, expected)) return false;
    payloadOut = payload;
    return true;
}

std::string sessionCookieAttributes(const SessionSettings& settings) {
    std::string out = "; Path=/; HttpOnly";
    std::string sameSite = settings.sameSite;
    // "lax" / "strict" / "none" -> canonical spelling, first letter only.
    if (!sameSite.empty() && sameSite[0] >= 'a' && sameSite[0] <= 'z') {
        sameSite[0] = static_cast<char>(sameSite[0] - 32);
    }
    if (!sameSite.empty()) out += "; SameSite=" + sameSite;
    if (settings.secure) out += "; Secure";
    return out;
}

std::string buildSetCookie(const std::string& name, const std::string& value,
                           long long maxAge, const SessionSettings& settings) {
    std::string out = server::sanitizeHeaderValue(name) + "=" +
                      server::sanitizeHeaderValue(value) +
                      sessionCookieAttributes(settings);
    if (maxAge >= 0) out += "; Max-Age=" + std::to_string(maxAge);
    return out;
}

std::string cookieName(const SessionSettings& settings) {
    return settings.cookieName.empty() ? std::string("apex3_session")
                                       : settings.cookieName;
}

} // namespace session
} // namespace apex3
