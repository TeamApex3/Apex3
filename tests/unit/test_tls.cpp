#include "test_framework.h"

#include <chrono>
#include <string>
#include <thread>

#include "common/Fs.h"
#include "common/Http.h"
#include "common/TlsOptions.h"
#include "config/Config.h"
#include "net/NetSocket.h"
#include "server/HttpServer.h"

#ifdef APEX3_WITH_TLS
#include <openssl/err.h>
#include <openssl/ssl.h>
#endif

using namespace apex3;

APX_TEST(tls_options_round_trip) {
    const TlsOptions original = tls::options();
    TlsOptions custom;
    custom.minVersion = "1.3";
    custom.verifyPeer = false;
    custom.verifyHost = false;
    custom.caFile = "custom-ca.pem";
    tls::setOptions(custom);

    const TlsOptions got = tls::options();
    APX_CHECK_EQ(got.minVersion, std::string("1.3"));
    APX_CHECK(!got.verifyPeer);
    APX_CHECK(!got.verifyHost);
    APX_CHECK_EQ(got.caFile, std::string("custom-ca.pem"));

    tls::setOptions(original);
}

#ifdef APEX3_WITH_TLS
APX_TEST(tls_min_version_rejects_unknown_value) {
    SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
    APX_CHECK(ctx != NULL);
    std::string error;
    APX_CHECK(!tls::applyMinVersion(ctx, "9.9", error));
    APX_CHECK(error.find("unsupported tls-min") != std::string::npos);
    APX_CHECK(tls::applyMinVersion(ctx, "1.2", error));
    SSL_CTX_free(ctx);
}
#endif

APX_TEST(tls_client_rejects_unsupported_url) {
    // No network access: a non-http(s) scheme must fail during URL parsing
    // on POSIX and during WinINet cracking on Windows, in both cases cleanly.
    HttpResponse r = Http::get("ftp://example.invalid/x");
    APX_CHECK(!r.ok);
    APX_CHECK(!r.error.empty());

    HttpResponse r2 = Http::request("GET", "https://", "", "");
    APX_CHECK(!r2.ok);
    APX_CHECK(!r2.error.empty());
}

#ifdef APEX3_WITH_TLS
APX_TEST(tls_server_rejects_missing_certificate) {
    server::HttpServer srv;
    std::string error;
    bool ok = srv.startTls("127.0.0.1", 0, "apex3_missing_certificate.pem",
                           "apex3_missing_key.pem", error);
    APX_CHECK(!ok);
    APX_CHECK(error.find("cannot load TLS certificate") != std::string::npos);
}

namespace {

// Self-signed fixture generated for 127.0.0.1/localhost. The test client
// deliberately disables verification: it is checking the handshake and the
// served bytes, not the public CA trust store.
const char* const kTestCertificate =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIDJTCCAg2gAwIBAgIUGuhEXjF3XdGy1H9MqAZZRa6MMp4wDQYJKoZIhvcNAQEL\n"
    "BQAwFDESMBAGA1UEAwwJbG9jYWxob3N0MB4XDTI2MTEyNjE3NDYyNloXDTM2MTEy\n"
    "MzE3NDYyNlowFDESMBAGA1UEAwwJbG9jYWxob3N0MIIBIjANBgkqhkiG9w0BAQEF\n"
    "AAOCAQ8AMIIBCgKCAQEA7KszsgwDYzvdC3AnQ6/Hct+SlZ2gruUDWHcj7zetl3ZV\n"
    "ZFvxZkF1ULuoLWiFHdaA2ZVYnrB+OxtV7cNuGJ0qiDHHHOinQfahK6ckKVBmx33f\n"
    "VqqzdScFYu85eBUiB4uCoBs7JSE7oWEaslNYfntpwjhMmARc/Dwvc2kGDqMzRnUD\n"
    "6CvbYAP7sS792TUb4/VSZ9R6TJbXGBcULuasXOJ+rv5Q20SEoQtsV0RQfvy03z/B\n"
    "XCCzRAGoj1hvH9v0uYVQ/taWDKjRbJojmkXKC+OBuUYGH/ABSicLhmWU1cfAtpNX\n"
    "O3DAw+wF0xgx+gQpNNv0zp21g0FGBdZH3+bP4I1R7wIDAQABo28wbTAdBgNVHQ4E\n"
    "FgQUOG+rvzuG1r3vzODKJ5Z2Hb/o73QwHwYDVR0jBBgwFoAUOG+rvzuG1r3vzODK\n"
    "J5Z2Hb/o73QwDwYDVR0TAQH/BAUwAwEB/zAaBgNVHREEEzARgglsb2NhbGhvc3SH\n"
    "BH8AAAEwDQYJKoZIhvcNAQELBQADggEBAGJ8St+92W+bn2o7Fx1O6R/9Q1zDvQ02\n"
    "0yGtu9WNtcz1dR7zMuUMnSWI8WvIa1nhvV5nn9mA8tJWxeHg3oXkGH5+uvjEIrwk\n"
    "SDpHFx0SIvKrmDB0K631bvLRMYjU3+N4R6Ph63k5+GspmDk3yd/rqY3a0kklbd47\n"
    "/GQFQuVuxXloHQhHQyTS0HT2PftTNEshDQSot9XIkpOmoekZsCMRpYtbSvr/XTsQ\n"
    "oqcTQsMzp6hgP384epe3CWXR3fGXmg7U4MHqXtPteQAH83hAnAWfx+kETw3pyb4/\n"
    "f/JmtdTtB4jfkb3gk/qyV4x3F1+7C/H5D9fAyho1GDd+c2CJIh7//IU=\n"
    "-----END CERTIFICATE-----\n";

const char* const kTestPrivateKey =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIIEvgIBADANBgkqhkiG9w0BAQEFAASCBKgwggSkAgEAAoIBAQDsqzOyDANjO90L\n"
    "cCdDr8dy35KVnaCu5QNYdyPvN62XdlVkW/FmQXVQu6gtaIUd1oDZlViesH47G1Xt\n"
    "w24YnSqIMccc6KdB9qErpyQpUGbHfd9WqrN1JwVi7zl4FSIHi4KgGzslITuhYRqy\n"
    "U1h+e2nCOEyYBFz8PC9zaQYOozNGdQPoK9tgA/uxLv3ZNRvj9VJn1HpMltcYFxQu\n"
    "5qxc4n6u/lDbRIShC2xXRFB+/LTfP8FcILNEAaiPWG8f2/S5hVD+1pYMqNFsmiOa\n"
    "RcoL44G5RgYf8AFKJwuGZZTVx8C2k1c7cMDD7AXTGDH6BCk02/TOnbWDQUYF1kff\n"
    "5s/gjVHvAgMBAAECggEASRbgOrLCExHoRIGI5rrw9hV8sA8Dki+wtk/o/ZYs2pNV\n"
    "cM6CQSmjAOFLYWafgaT+mvOn8C4idb+N7IVHyXs0KOZyjwd8q/7uLEyMeuPVMfO6\n"
    "FwpVrK7112V40pB4N2tK1oZCYEegokiaVYsuz7TuZug7I1FppA40O0iqcbfN/IpL\n"
    "p/1ZbAx9SJ6PX+puIQ4Zipsy9MZrZbr4i1wBxafkDXA7q+kiJ4/ujhOmrj0ea8hd\n"
    "dpDl8umKjtK6ZqmnCwSoRJNBC5YK/ZW2YMpTR15QyU3gOdN083TO8dfDH7BYOL+D\n"
    "0TDIMQPduqWQ4vLi8Mtpkzx2CV5hKWHlKq9XjaRPUQKBgQD9LK+p6pTn/dlMxIm4\n"
    "fRvZJSSDNSymxt3Yzkqjt65eW14b/++QduijrS8pJQimr5kL0pwArUj12z8jB9FT\n"
    "1XZuXbm8GH40ccMPv8agWzpOIS2e8kVnedPTzgwduao+HL9RzrjgQpgPbJL+ioaG\n"
    "wC/s5dhGEnfCL1lPqOwH7EBZPwKBgQDvT1vr7Lksl2pCIMuqsgXumstEKmbdxwIk\n"
    "4/OEBF5/CONpvqqaPMQdSg8Fse0qkHp6/OziJk7JM11gCSQP5GjmuXrVtLUob0Rv\n"
    "706sf69Duc7VHE3SAYfppsWPYGyQi3M9d71+kfXHRzfA5yE5zknpWtdxgSLu9HiF\n"
    "49WZAmyrUQKBgQDeJnHVZPNYRZSBGgvGiHEBLuhFAUm25dUQQqOX2Lr2LLH9W6w4\n"
    "VT55MKOrNMXMjVR73UfqCCN3J/TUpi11pF8RJMivVcaX+iKxFRQS7TnSCKbhS7C+\n"
    "xVWsCqbzBlFtwwfVntD2ZzjKf/jTxXWZk9X5xwzpH5daGvYBQjYqFZG5PQKBgDZ+\n"
    "z+PtyE1LPbtJVJfOamNnhJpFPZ+LTgWwkyehBxPOplrSPG9bHx28W6dkWSm0NPAE\n"
    "4LyvFInk1IKmEjw8O1cvLbW0rPxEOkVzLWtCuFqn2V3WUDJefuDKRXrc7lwMJXX9\n"
    "6n0EJ//1S9D10S8kttgZA66pRZc8vKVguKdbUfvBAoGBAPFmkSUjfGD80saKjC3d\n"
    "hDB3bMmMIeXk2iKI/gpzIX0xzqz9vPujQNz/0j0tvzj0ei6+6byVGpyvOrz7kWCA\n"
    "sDivrpH8WTXgdZoBdqIlOBcVyPyn5h73po39gGM5aVJM7kliypExPSnVmKo1UL8Z\n"
    "pkWGWlBe3jCKRctXXylhnv0y\n"
    "-----END PRIVATE KEY-----\n";

} // namespace

APX_TEST(tls_server_completes_positive_handshake) {
    const std::string root = "apex3_tls_test_root";
    const std::string cert = fs::join(root, "server.crt");
    const std::string key = fs::join(root, "server.key");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "index.apex3"), "tls-ok"));
    APX_CHECK(fs::writeFileBytes(cert, kTestCertificate));
    APX_CHECK(fs::writeFileBytes(key, kTestPrivateKey));

    server::HttpServer srv;
    std::string error;
    const bool started = srv.startTls("127.0.0.1", 0, cert, key, error);
    APX_CHECK(started);
    if (started) {
        Config config = Config::defaults();
        std::string serveError;
        std::thread worker([&]() { srv.serve(root, config, serveError); });
        std::this_thread::sleep_for(std::chrono::milliseconds(150));

        net::Handle socket = net::connectTcp("127.0.0.1", srv.port(), error);
        APX_CHECK(socket != net::kInvalid);
        if (socket != net::kInvalid) {
            net::setReceiveTimeout(socket, 5000);
            SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
            APX_CHECK(ctx != NULL);
            if (ctx) {
                SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);
                SSL* ssl = SSL_new(ctx);
                APX_CHECK(ssl != NULL);
                if (ssl) {
                    APX_CHECK(SSL_set_fd(ssl, static_cast<int>(socket)) == 1);
                    APX_CHECK(SSL_connect(ssl) == 1);
                    const std::string request =
                        "GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";
                    SSL_write(ssl, request.data(), static_cast<int>(request.size()));
                    std::string response;
                    char buffer[1024];
                    for (;;) {
                        int n = SSL_read(ssl, buffer, sizeof(buffer));
                        if (n <= 0) break;
                        response.append(buffer, static_cast<std::size_t>(n));
                    }
                    APX_CHECK(response.find("tls-ok") != std::string::npos);
                    SSL_free(ssl);
                }
                SSL_CTX_free(ctx);
            }
            net::closeHandle(socket);
        }
        srv.stop();
        worker.join();
    }

    fs::removeFile(cert);
    fs::removeFile(key);
    fs::removeFile(fs::join(root, "index.apex3"));
    fs::removeDirectoryRecursive(root);
}
#endif // APEX3_WITH_TLS
