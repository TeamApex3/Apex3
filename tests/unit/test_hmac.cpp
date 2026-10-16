#include "test_framework.h"

#include <map>
#include <string>

#include "common/Hmac.h"
#include "common/Sha256.h"
#include "interp/Session.h"

using namespace apex3;

// RFC 4231 test vectors for HMAC-SHA256 (the signed session cookie depends on
// this being exactly right).

APX_TEST(hmac_sha256_rfc4231_case1) {
    std::string key(20, '\x0b');
    APX_CHECK_EQ(
        hmacSha256Hex(key, "Hi There"),
        std::string(
            "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));
}

APX_TEST(hmac_sha256_rfc4231_case2) {
    APX_CHECK_EQ(
        hmacSha256Hex("Jefe", "what do ya want for nothing?"),
        std::string(
            "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
}

APX_TEST(hmac_sha256_rfc4231_case6_long_key) {
    // Key longer than the 64-byte block: it must be hashed first.
    std::string key(131, '\xaa');
    APX_CHECK_EQ(
        hmacSha256Hex(
            key, "Test Using Larger Than Block-Size Key - Hash Key First"),
        std::string(
            "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
}

APX_TEST(hmac_sha256_is_deterministic_and_key_sensitive) {
    std::string a = hmacSha256Hex("secret", "payload");
    std::string b = hmacSha256Hex("secret", "payload");
    std::string c = hmacSha256Hex("secret2", "payload");
    std::string d = hmacSha256Hex("secret", "payload2");
    APX_CHECK_EQ(a, b);
    APX_CHECK(a != c);
    APX_CHECK(a != d);
    APX_CHECK_EQ(a.size(), static_cast<std::size_t>(64)); // hex SHA-256
    // The message never appears in the tag.
    APX_CHECK(a.find("payload") == std::string::npos);
}

APX_TEST(hmac_constant_time_equals) {
    APX_CHECK(constantTimeEquals("", ""));
    APX_CHECK(constantTimeEquals("abc", "abc"));
    APX_CHECK(!constantTimeEquals("abc", "abd"));
    APX_CHECK(!constantTimeEquals("abc", "abcd"));
    APX_CHECK(!constantTimeEquals("abcd", "abc"));
    APX_CHECK(!constantTimeEquals("", "a"));
    // A wrong-but-same-length signature must not pass.
    std::string sig = hmacSha256Hex("secret", "payload");
    std::string forged = sig;
    forged[0] = forged[0] == '0' ? '1' : '0';
    APX_CHECK(!constantTimeEquals(sig, forged));
}

APX_TEST(hmac_percent_encoding) {
    APX_CHECK_EQ(percentEncode("abc-XYZ_0.9~"), std::string("abc-XYZ_0.9~"));
    APX_CHECK_EQ(percentEncode("a b"), std::string("a%20b"));
    APX_CHECK_EQ(percentEncode("a&b=c;"), std::string("a%26b%3Dc%3B"));
    APX_CHECK_EQ(percentEncode("\r\n"), std::string("%0D%0A"));
    APX_CHECK_EQ(percentEncode("\x01\xff"), std::string("%01%FF"));
    APX_CHECK_EQ(percentEncode(""), std::string(""));
}

// ------------------------------------------------------------------ sessions

APX_TEST(session_serialize_roundtrip) {
    std::map<std::string, std::string> session;
    session["user"] = "ali";
    session["role"] = "admin";

    std::string payload = session::serializeSession(session);
    APX_CHECK(payload.find("user=ali") != std::string::npos);
    APX_CHECK(payload.find("role=admin") != std::string::npos);

    std::map<std::string, std::string> restored;
    session::deserializeSession(payload, restored);
    APX_CHECK_EQ(restored.size(), static_cast<std::size_t>(2));
    APX_CHECK_EQ(restored["user"], std::string("ali"));
    APX_CHECK_EQ(restored["role"], std::string("admin"));
}

APX_TEST(session_serialization_is_header_safe) {
    // Values used to travel raw, so ';' or '=' inside them smuggled extra
    // pairs and CR/LF split the Set-Cookie header.
    std::map<std::string, std::string> session;
    session["note"] = "a; b=c";
    session["evil"] = "x\r\nSet-Cookie: admin=1";

    std::string payload = session::serializeSession(session);
    APX_CHECK(payload.find('\r') == std::string::npos);
    APX_CHECK(payload.find('\n') == std::string::npos);

    std::map<std::string, std::string> restored;
    session::deserializeSession(payload, restored);
    APX_CHECK_EQ(restored["note"], std::string("a; b=c"));
    APX_CHECK_EQ(restored["evil"], std::string("x\r\nSet-Cookie: admin=1"));
    APX_CHECK_EQ(restored.size(), static_cast<std::size_t>(2)); // no smuggle
}

APX_TEST(session_sign_and_verify) {
    std::string secret = "server-side-secret";
    std::string payload = "user=ali&role=admin";
    std::string signedValue = session::signSessionPayload(payload, secret);

    APX_CHECK(signedValue.size() > 65);
    APX_CHECK_EQ(signedValue.substr(64, 1), std::string("."));
    APX_CHECK_EQ(signedValue.substr(65), payload);

    std::string verified;
    APX_CHECK(session::verifySessionCookie(signedValue, secret, verified));
    APX_CHECK_EQ(verified, payload);
}

APX_TEST(session_verify_rejects_tampering) {
    std::string secret = "server-side-secret";
    std::string good = session::signSessionPayload("user=ali", secret);
    std::string verified;

    // Modified payload keeps the (now wrong) signature.
    std::string tampered = good;
    tampered = tampered.substr(0, 65) + "user=admin";
    APX_CHECK(!session::verifySessionCookie(tampered, secret, verified));

    // Modified signature.
    std::string forgedSig = good;
    forgedSig[0] = forgedSig[0] == '0' ? '1' : '0';
    APX_CHECK(!session::verifySessionCookie(forgedSig, secret, verified));

    // Signed with a different secret.
    std::string otherSecret = session::signSessionPayload("user=ali", "other");
    APX_CHECK(!session::verifySessionCookie(otherSecret, secret, verified));

    // Missing signature (legacy/unsigned cookie) is not trusted when a secret
    // is configured.
    APX_CHECK(!session::verifySessionCookie("user=ali", secret, verified));

    // Wrong shape (signature is not 64 hex chars).
    APX_CHECK(!session::verifySessionCookie("abcd.payload", secret, verified));
    APX_CHECK(!session::verifySessionCookie("", secret, verified));
}

APX_TEST(session_unsigned_development_mode) {
    // No secret configured => unsigned cookies keep working (documented dev
    // mode), so existing projects do not break.
    std::string verified;
    APX_CHECK(session::verifySessionCookie("user=ali", "", verified));
    APX_CHECK_EQ(verified, std::string("user=ali"));
    APX_CHECK_EQ(session::signSessionPayload("p", ""), std::string("p"));
}

APX_TEST(session_cookie_attributes) {
    SessionSettings settings;
    settings.cookieName = "apex3_session";

    std::string basic = session::buildSetCookie(
        "apex3_session", "sig.payload", -1, settings);
    APX_CHECK(basic.find("apex3_session=sig.payload") == 0);
    APX_CHECK(basic.find("Path=/") != std::string::npos);
    APX_CHECK(basic.find("HttpOnly") != std::string::npos);
    APX_CHECK(basic.find("SameSite=Lax") != std::string::npos);
    APX_CHECK(basic.find("Max-Age") == std::string::npos); // session cookie
    APX_CHECK(basic.find("Secure") == std::string::npos);

    settings.cookieName = "sid";
    settings.sameSite = "strict";
    settings.secure = true;
    settings.maxAge = 3600;
    std::string full = session::buildSetCookie("sid", "v", 3600, settings);
    APX_CHECK(full.find("SameSite=Strict") != std::string::npos);
    APX_CHECK(full.find("Secure") != std::string::npos);
    APX_CHECK(full.find("Max-Age=3600") != std::string::npos);

    // A value containing CR/LF cannot split the response.
    std::string injected = session::buildSetCookie(
        "sid", "v\r\nX-Evil: 1", -1, settings);
    APX_CHECK(injected.find('\r') == std::string::npos);
    APX_CHECK(injected.find('\n') == std::string::npos);

    APX_CHECK_EQ(session::cookieName(settings), std::string("sid"));
    SessionSettings empty;
    APX_CHECK_EQ(session::cookieName(empty), std::string("apex3_session"));
}
