#include "test_framework.h"

#include <string>

#include "common/Http.h"
#include "server/HttpServer.h"

using namespace apex3;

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
#endif
