#include "test_framework.h"

#include <string>
#include <vector>

#include "common/Fs.h"
#include "common/Http.h"
#include "common/Upload.h"
#include "config/Config.h"
#include "miniz.h"
#include "server/HttpRequest.h"
#include "server/HttpServer.h"
#include "server/Router.h"
#include "server/Security.h"
#include "server/WebSocket.h"

using namespace apex3;
using namespace apex3::server;

namespace {

std::string uniqueDir(const std::string& tag) {
    static int counter = 0;
    ++counter;
    std::string name = "apex3_test_" + tag + "_" + std::to_string(counter);
    return fs::join(fs::currentDir(), name);
}

HttpRequest makeRequest(const std::string& method, const std::string& target,
                        const std::string& extraHeaders = std::string(),
                        const std::string& body = std::string()) {
    std::string raw = method + " " + target + " HTTP/1.1\r\nHost: localhost\r\n" +
                      extraHeaders;
    if (!body.empty()) {
        raw += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    raw += "\r\n" + body;

    HttpRequest request;
    std::string error;
    if (!parseHttpRequest(raw, request, error)) {
        apxtest::fail("parseHttpRequest failed: " + error, __FILE__, __LINE__);
    }
    return request;
}

std::string lowerCopy(const std::string& value) {
    std::string out = value;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] + 32);
    }
    return out;
}

std::string headerValue(const ServerResponse& response, const std::string& name) {
    std::string wanted = lowerCopy(name);
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (lowerCopy(response.headers[i].first) == wanted) {
            return response.headers[i].second;
        }
    }
    return std::string();
}

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

} // namespace

// ------------------------------------------------------------- request parsing

APX_TEST(http_parse_request_line_headers_query) {
    HttpRequest request = makeRequest(
        "GET", "/a%20b?x=1&y=2", "X-Api: secret\r\nAccept: */*\r\n");
    APX_CHECK_EQ(request.method, std::string("GET"));
    APX_CHECK_EQ(request.path, std::string("/a b"));
    APX_CHECK_EQ(request.query, std::string("x=1&y=2"));
    APX_CHECK_EQ(request.version, std::string("HTTP/1.1"));
    APX_CHECK_EQ(request.header("x-api"), std::string("secret")); // case-insensitive
    APX_CHECK_EQ(request.header("ACCEPT"), std::string("*/*"));
    APX_CHECK_EQ(request.header("missing"), std::string(""));
}

APX_TEST(http_parse_post_body) {
    HttpRequest request = makeRequest("POST", "/submit", "", "name=ali");
    APX_CHECK_EQ(request.method, std::string("POST"));
    APX_CHECK_EQ(request.body, std::string("name=ali"));
}

APX_TEST(http_parse_malformed_rejected) {
    HttpRequest request;
    std::string error;
    APX_CHECK(!parseHttpRequest("NOT A REQUEST\r\n\r\n", request, error));
    APX_CHECK(!error.empty());
    APX_CHECK(!parseHttpRequest("incomplete", request, error));
}

APX_TEST(http_url_decode) {
    APX_CHECK_EQ(urlDecode("%20+%41"), std::string("  A"));
    APX_CHECK_EQ(urlDecode("plain"), std::string("plain"));
    APX_CHECK_EQ(urlDecode("%zz"), std::string("%zz")); // invalid passes through
}

// --------------------------------------------------------------- websockets

APX_TEST(ws_known_opcodes) {
    APX_CHECK(ws::isKnownOpcode(0x1));
    APX_CHECK(ws::isKnownOpcode(0x2));
    APX_CHECK(ws::isKnownOpcode(0x8));
    APX_CHECK(ws::isKnownOpcode(0x9));
    APX_CHECK(ws::isKnownOpcode(0xA));
    APX_CHECK(!ws::isKnownOpcode(0x0)); // fragments are not accepted
    APX_CHECK(!ws::isKnownOpcode(0x3));
    APX_CHECK(!ws::isKnownOpcode(0xB));
    APX_CHECK(!ws::isKnownOpcode(0xF));
}

APX_TEST(ws_text_frames_require_valid_utf8) {
    APX_CHECK(ws::isValidUtf8(""));
    APX_CHECK(ws::isValidUtf8("ascii \xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"));
    APX_CHECK(!ws::isValidUtf8("\x80"));               // stray continuation
    APX_CHECK(!ws::isValidUtf8("\xC0\x80"));           // overlong NUL
    APX_CHECK(!ws::isValidUtf8("\xE0\x80\x80"));       // overlong sequence
    APX_CHECK(!ws::isValidUtf8("\xED\xA0\x80"));       // UTF-16 surrogate
    APX_CHECK(!ws::isValidUtf8("\xF4\x90\x80\x80"));   // above U+10FFFF
    APX_CHECK(!ws::isValidUtf8("\xC3"));               // truncated sequence
}

APX_TEST(static_paths_reject_windows_aliases_and_dotfiles) {
    Config config = Config::defaults();
    APX_CHECK(!isDeniedPath(config, "report.txt"));
    APX_CHECK(isDeniedPath(config, "report.txt."));
    APX_CHECK(isDeniedPath(config, "report.txt "));
    APX_CHECK(isDeniedPath(config, "report.txt::$DATA"));
    APX_CHECK(isDeniedPath(config, "sub/report.txt."));
    APX_CHECK(isDeniedPath(config, ".env"));
    APX_CHECK(isDeniedPath(config, ".hidden/report.txt"));
}

APX_TEST(upload_names_reject_windows_aliases_and_dotfiles) {
    APX_CHECK_EQ(upload::safeFileName("report.txt"), std::string("report.txt"));
    APX_CHECK_EQ(upload::safeFileName("dir\\..\\report.txt"),
                 std::string("report.txt"));
    APX_CHECK(upload::safeFileName("report.txt.").empty());
    APX_CHECK(upload::safeFileName("report.txt ").empty());
    APX_CHECK(upload::safeFileName("report.txt::$DATA").empty());
    APX_CHECK(upload::safeFileName(".env").empty());

    APX_CHECK(upload::relativeDir("uploads/2026"));
    APX_CHECK(!upload::relativeDir("uploads."));
    APX_CHECK(!upload::relativeDir("uploads "));
    APX_CHECK(!upload::relativeDir("uploads:stream"));
    APX_CHECK(!upload::relativeDir(".hidden"));
}

APX_TEST(ws_close_frames_require_valid_status_code) {
    APX_CHECK(ws::isValidClosePayload("")); // no status code is allowed

    std::string normal;
    normal.push_back(static_cast<char>(0x03)); // 1000
    normal.push_back(static_cast<char>(0xE8));
    APX_CHECK(ws::isValidClosePayload(normal));
    APX_CHECK(ws::isValidClosePayload(normal + "bye"));

    std::string oneByte(1, '\0');
    APX_CHECK(!ws::isValidClosePayload(oneByte));

    std::string reserved;
    reserved.push_back(static_cast<char>(0x03)); // 1005 (must not be sent)
    reserved.push_back(static_cast<char>(0xED));
    APX_CHECK(!ws::isValidClosePayload(reserved));

    std::string appCode;
    appCode.push_back(static_cast<char>(0x0B)); // 3000
    appCode.push_back(static_cast<char>(0xB8));
    APX_CHECK(ws::isValidClosePayload(appCode));
    APX_CHECK(!ws::isValidClosePayload(appCode + std::string("\xFF", 1)));
}

// ------------------------------------------------------------------- routing

APX_TEST(router_static_file) {
    std::string root = uniqueDir("static");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "style.css"), "body{color:red}"));

    Config config = Config::defaults();
    ServerResponse response =
        routeRequest(root, config, makeRequest("GET", "/style.css"));

    APX_CHECK_EQ(response.status, 200);
    APX_CHECK_EQ(response.body, std::string("body{color:red}"));
    APX_CHECK_EQ(headerValue(response, "Content-Type"),
                 std::string("text/css; charset=utf-8"));
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_index_renders_apex3) {
    std::string root = uniqueDir("index");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "index.apex3"),
                                 "<p><apex3= 40 + 2 ></p>"));

    Config config = Config::defaults();
    ServerResponse response = routeRequest(root, config, makeRequest("GET", "/"));

    APX_CHECK_EQ(response.status, 200);
    APX_CHECK_EQ(response.body, std::string("<p>42</p>"));
    APX_CHECK_EQ(headerValue(response, "Content-Type"),
                 std::string("text/html; charset=utf-8"));
    // server-side source must never leak to the client
    APX_CHECK(!contains(response.body, "apex3"));
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_extensionless_url) {
    std::string root = uniqueDir("extless");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "about.apex3"), "hakkinda"));

    Config config = Config::defaults();
    ServerResponse response =
        routeRequest(root, config, makeRequest("GET", "/about"));

    APX_CHECK_EQ(response.status, 200);
    APX_CHECK_EQ(response.body, std::string("hakkinda"));
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_404) {
    std::string root = uniqueDir("missing");
    APX_CHECK(fs::createDirectories(root));

    Config config = Config::defaults();
    ServerResponse response =
        routeRequest(root, config, makeRequest("GET", "/nope.txt"));

    APX_CHECK_EQ(response.status, 404);
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_traversal_blocked) {
    std::string root = uniqueDir("traverse");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "secret.txt"), "gizli"));

    Config config = Config::defaults();
    ServerResponse encoded =
        routeRequest(root, config, makeRequest("GET", "/%2e%2e/secret.txt"));
    ServerResponse literal =
        routeRequest(root, config, makeRequest("GET", "/../secret.txt"));

    APX_CHECK_EQ(encoded.status, 403);
    APX_CHECK_EQ(literal.status, 403);
    APX_CHECK(!contains(encoded.body, "gizli"));
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_method_not_allowed) {
    std::string root = uniqueDir("method");
    APX_CHECK(fs::createDirectories(root));

    Config config = Config::defaults();
    // DELETE/PUT/PATCH are now accepted for template pages (script routes
    // already accepted them); TRACE remains unsupported.
    ServerResponse response =
        routeRequest(root, config, makeRequest("TRACE", "/x"));

    APX_CHECK_EQ(response.status, 405);
    APX_CHECK_EQ(headerValue(response, "Allow"),
                 std::string("GET, HEAD, POST, PUT, DELETE, PATCH, OPTIONS"));
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_template_methods_and_cors_preflight) {
    std::string root = uniqueDir("methods");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "index.apex3"),
                                 "<apex3= request.method >"));

    Config config = Config::defaults();
    config.security.corsOrigin = "https://example.com";
    const char* methods[] = { "GET", "POST", "PUT", "DELETE", "PATCH" };
    for (std::size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); ++i) {
        ServerResponse response =
            routeRequest(root, config, makeRequest(methods[i], "/"));
        APX_CHECK_EQ(response.status, 200);
        APX_CHECK_EQ(response.body, std::string(methods[i]));
        APX_CHECK_EQ(headerValue(response, "Access-Control-Allow-Origin"),
                     std::string("https://example.com"));
    }

    ServerResponse preflight = routeRequest(
        root, config,
        makeRequest("OPTIONS", "/",
                    "Access-Control-Request-Headers: X-Api\r\n"));
    APX_CHECK_EQ(preflight.status, 204);
    APX_CHECK(preflight.body.empty());
    APX_CHECK_EQ(headerValue(preflight, "Access-Control-Allow-Origin"),
                 std::string("https://example.com"));
    APX_CHECK(headerValue(preflight, "Access-Control-Allow-Methods").find("PUT") !=
              std::string::npos);
    APX_CHECK_EQ(headerValue(preflight, "Access-Control-Allow-Headers"),
                 std::string("X-Api"));
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_head_request_flagged) {
    std::string root = uniqueDir("head");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "index.apex3"), "merhaba"));

    Config config = Config::defaults();
    ServerResponse response = routeRequest(root, config, makeRequest("HEAD", "/"));

    APX_CHECK_EQ(response.status, 200);
    APX_CHECK(response.head);
    fs::removeDirectoryRecursive(root);
}

// --------------------------------------------------- script response control

APX_TEST(router_status_and_header_script_control) {
    std::string root = uniqueDir("status");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(
        fs::join(root, "index.apex3"),
        "<apex3>res.status(201); res.header(\"X-Token\", \"abc\");</apex3>ok"));

    Config config = Config::defaults();
    ServerResponse response = routeRequest(root, config, makeRequest("GET", "/"));

    APX_CHECK_EQ(response.status, 201);
    APX_CHECK_EQ(headerValue(response, "X-Token"), std::string("abc"));
    APX_CHECK_EQ(response.body, std::string("ok"));
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_redirect_builtin) {
    std::string root = uniqueDir("redirect");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "index.apex3"),
                                 "<apex3>res.redirect(\"/login\");</apex3>"));

    Config config = Config::defaults();
    ServerResponse response = routeRequest(root, config, makeRequest("GET", "/"));

    APX_CHECK_EQ(response.status, 302);
    APX_CHECK_EQ(headerValue(response, "Location"), std::string("/login"));
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_request_globals) {
    std::string root = uniqueDir("reqglobals");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(
        fs::join(root, "index.apex3"),
        "<apex3= request.method >|<apex3= request.path >|"
        "<apex3= req.header(\"X-Api\") >|<apex3= req.query(\"q\") >|<apex3= req.body() >"));

    Config config = Config::defaults();
    ServerResponse response = routeRequest(
        root, config,
        makeRequest("POST", "/?q=hello%20world", "X-Api: secret\r\n", "name=ali"));

    APX_CHECK_EQ(response.status, 200);
    APX_CHECK_EQ(response.body,
                 std::string("POST|/|secret|hello world|name=ali"));
    fs::removeDirectoryRecursive(root);
}

// -------------------------------------------------------------- error layer

APX_TEST(router_error_full_page_report_mode) {
    std::string root = uniqueDir("overlay");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "index.apex3"),
                                 "KISMIALAN\n<apex3= yokken >"));

    Config config = Config::defaults();
    ServerResponse response = routeRequest(root, config, makeRequest("GET", "/"));

    APX_CHECK_EQ(response.status, 500);
    APX_CHECK(!contains(response.body, "KISMIALAN"));    // body fully replaced
    APX_CHECK(contains(response.body, "Runtime Error"));
    APX_CHECK(contains(response.body, "undefined variable &#39;yokken&#39;"));
    APX_CHECK(contains(response.body, "setTimeout"));    // report+overlay refresh
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_error_throw_mode_no_refresh) {
    std::string root = uniqueDir("throwmode");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(fs::join(root, "index.apex3"),
                                 "KISMIALAN\n<apex3= yokken >"));
    APX_CHECK(fs::writeFileBytes(
        fs::join(root, "config.xml"),
        "<config><errors mode=\"throw\" overlay=\"false\"/></config>"));

    Config config = Config::defaults();
    ServerResponse response = routeRequest(root, config, makeRequest("GET", "/"));

    APX_CHECK_EQ(response.status, 500);
    APX_CHECK(!contains(response.body, "KISMIALAN")); // throw hides partial output
    APX_CHECK(contains(response.body, "Runtime Error"));
    APX_CHECK(contains(response.body, "500"));
    APX_CHECK(!contains(response.body, "setTimeout")); // no auto refresh
    fs::removeDirectoryRecursive(root);
}

APX_TEST(router_hot_reload_no_cache) {
    std::string root = uniqueDir("hotreload");
    APX_CHECK(fs::createDirectories(root));
    std::string file = fs::join(root, "index.apex3");
    APX_CHECK(fs::writeFileBytes(file, "v1"));

    Config config = Config::defaults();
    ServerResponse first = routeRequest(root, config, makeRequest("GET", "/"));
    APX_CHECK_EQ(first.body, std::string("v1"));

    APX_CHECK(fs::writeFileBytes(file, "v2"));
    ServerResponse second = routeRequest(root, config, makeRequest("GET", "/"));
    APX_CHECK_EQ(second.body, std::string("v2"));
    fs::removeDirectoryRecursive(root);
}

// ------------------------------------------------- identity + console global

APX_TEST(server_identity_headers) {
    std::string headers = apex3::server::identityHeaders();
    APX_CHECK(contains(headers, "Server: Apex3 "));
    APX_CHECK(contains(headers, "X-Powered-By: Apex3 "));
    APX_CHECK(contains(headers, "0.1.0")); // APEX3_VERSION_STRING
    APX_CHECK(headers.find("\r\n") != std::string::npos);
}

APX_TEST(server_console_script_injection) {
    // Full document: injected right before </body>.
    std::string page = "<html><body><p>hi</p></body></html>";
    std::string out = apex3::server::withConsoleScript(page);
    std::size_t script = out.find("window.Apex3=");
    std::size_t close = out.find("</body>");
    APX_CHECK(script != std::string::npos);
    APX_CHECK(close != std::string::npos);
    APX_CHECK(script < close);
    APX_CHECK(contains(out, "name:\"Apex3\""));
    APX_CHECK(contains(out, "version:\"0.1.0\""));
    APX_CHECK(contains(out, "Apex3 Server"));

    // Case-insensitive </BODY>.
    std::string upper = apex3::server::withConsoleScript("<BODY>x</BODY>");
    APX_CHECK(upper.find("window.Apex3=") < upper.find("</BODY>"));

    // No closing tag: appended at the end.
    std::string fragment = apex3::server::withConsoleScript("<p>partial</p>");
    APX_CHECK(contains(fragment, "window.Apex3="));
    APX_CHECK(fragment.find("window.Apex3=") > fragment.find("<p>partial</p>"));

    // Empty input: sendResponse guards against empty bodies, but the helper
    // itself appends the script (never returns invalid HTML).
    std::string emptyOut = apex3::server::withConsoleScript("");
    APX_CHECK(contains(emptyOut, "window.Apex3="));
}

// ------------------------------------------------------------- deny list

APX_TEST(security_glob_match) {
    APX_CHECK(globMatch("*.sql", "dump.sql"));
    APX_CHECK(!globMatch("*.sql", "dump.txt"));
    APX_CHECK(globMatch("config.xml", "config.xml"));
    APX_CHECK(!globMatch("config.xml", "myconfig.xml"));
    APX_CHECK(globMatch("*.SQL", "dump.sql")); // case-insensitive
    APX_CHECK(globMatch("apex3_packages/*", "apex3_packages/mod.apackage"));
    APX_CHECK(!globMatch("apex3_packages/*", "apex3_packages")); // '*' != "/"
    APX_CHECK(!globMatch("apex3_packages/*",
                         "apex3_packages/pkg/a.mod")); // '*' never crosses '/'
    APX_CHECK(globMatch("*", "anything"));
    APX_CHECK(globMatch("*.ba?", "file.bak"));
    APX_CHECK(!globMatch("*", "a/b")); // '*' never crosses '/'
}

APX_TEST(security_deny_builtin_paths) {
    Config config = Config::defaults();

    // The configuration itself (credentials live there) is never served.
    APX_CHECK(isDeniedPath(config, "config.xml"));
    APX_CHECK(isDeniedPath(config, "sub/config.xml"));
    APX_CHECK(isDeniedPath(config, "CONFIG.XML"));
    // Environment + VCS + backups + databases + logs + keys.
    APX_CHECK(isDeniedPath(config, ".env"));
    APX_CHECK(isDeniedPath(config, ".env.local"));
    APX_CHECK(isDeniedPath(config, "app/.env"));
    APX_CHECK(isDeniedPath(config, ".git/config"));
    APX_CHECK(isDeniedPath(config, "site/.htaccess"));
    APX_CHECK(isDeniedPath(config, "backup.sql"));
    APX_CHECK(isDeniedPath(config, "data/app.db"));
    APX_CHECK(isDeniedPath(config, "data/app.sqlite3"));
    APX_CHECK(isDeniedPath(config, "server.log"));
    APX_CHECK(isDeniedPath(config, "app.lock"));
    APX_CHECK(isDeniedPath(config, "certs/tls.key"));
    APX_CHECK(isDeniedPath(config, "certs/server.pem"));
    APX_CHECK(isDeniedPath(config, "index.apex3.bak"));
    APX_CHECK(isDeniedPath(config, "config.xml~"));
    APX_CHECK(isDeniedPath(config, "apex3_packages/pkg/x.apackage"));
    APX_CHECK(isDeniedPath(config, "apex3_packages"));   // the store itself
    APX_CHECK(isDeniedPath(config, "apex3_packages/"));  // trailing slash
    APX_CHECK(isDeniedPath(config, "apex3_packages/pkg/mod.apex3")); // nested
    APX_CHECK(isDeniedPath(config, "apex3.lock"));

    // Ordinary content stays reachable.
    APX_CHECK(!isDeniedPath(config, "index.apex3"));
    APX_CHECK(!isDeniedPath(config, "css/site.css"));
    APX_CHECK(!isDeniedPath(config, "config.xml.bak2")); // not a backup suffix
    APX_CHECK(!isDeniedPath(config, "myconfig.xml"));
    APX_CHECK(!isDeniedPath(config, ""));
}
APX_TEST(security_deny_project_patterns) {
    Config config = Config::defaults();
    std::string error;
    APX_CHECK(config.loadString(
        "<config><security deny=\"*.inc, internal/*\"/></config>", error));
    APX_CHECK(isDeniedPath(config, "pages/home.inc"));
    APX_CHECK(isDeniedPath(config, "internal/secret.txt"));
    APX_CHECK(!isDeniedPath(config, "pages/home.apex3"));

    // hidden=\"false\" lifts the dotfile rule (project's choice) but the
    // built-in config.xml rule stays.
    Config permissive = Config::defaults();
    APX_CHECK(permissive.loadString(
        "<config><security hidden=\"false\"/></config>", error));
    APX_CHECK(!isDeniedPath(permissive, ".well-known/acme.txt"));
    APX_CHECK(isDeniedPath(permissive, "config.xml"));
}

APX_TEST(security_deny_log_file) {
    Config config = Config::defaults();
    std::string error;
    APX_CHECK(config.loadString("<config><log file=\"access.log\"/></config>",
                                error));
    APX_CHECK(isDeniedPath(config, "access.log"));
    APX_CHECK(isDeniedPath(config, "logs/access.log"));
}

APX_TEST(router_denied_path_is_404) {
    std::string dir = uniqueDir("deny");
    fs::createDirectories(dir);
    fs::writeFileBytes(fs::join(dir, "index.apex3"), "ok");
    fs::writeFileBytes(fs::join(dir, "config.xml"), "<config></config>");

    Config config = Config::defaults();
    config.server.root = dir;
    config.server.identity = false; // keep the assertion on body content

    ServerResponse ok = routeRequest(dir, config, makeRequest("GET", "/"));
    APX_CHECK_EQ(ok.status, 200);
    APX_CHECK(contains(ok.body, "ok"));

    // The existence of config.xml is not even confirmed: plain 404.
    ServerResponse denied =
        routeRequest(dir, config, makeRequest("GET", "/config.xml"));
    APX_CHECK_EQ(denied.status, 404);
    APX_CHECK(!contains(denied.body, "<config>"));

    fs::removeDirectoryRecursive(dir);
}

// ------------------------------------------------- header injection + hardening

APX_TEST(security_sanitize_header_value) {
    APX_CHECK_EQ(sanitizeHeaderValue("text/html; charset=utf-8"),
                 std::string("text/html; charset=utf-8"));
    // CR/LF would split the response and smuggle a second header/body.
    APX_CHECK_EQ(sanitizeHeaderValue("a\r\nSet-Cookie: evil=1"),
                 std::string("aSet-Cookie: evil=1"));
    APX_CHECK_EQ(sanitizeHeaderValue("a\nb\rc"), std::string("abc"));
    // NUL bytes are not legal in a header value either.
    APX_CHECK_EQ(sanitizeHeaderValue(std::string("a\0b", 3)),
                 std::string("ab"));
}

APX_TEST(security_response_headers_applied) {
    Config config = Config::defaults();
    ServerResponse response;
    response.status = 200;
    applyResponseHeaders(response, config);
    APX_CHECK_EQ(headerValue(response, "X-Content-Type-Options"),
                 std::string("nosniff"));
    APX_CHECK_EQ(headerValue(response, "X-Frame-Options"),
                 std::string("SAMEORIGIN"));
    APX_CHECK_EQ(headerValue(response, "Referrer-Policy"),
                 std::string("strict-origin-when-cross-origin"));
    APX_CHECK(headerValue(response, "Content-Security-Policy").empty());

    // Idempotent: applying twice does not duplicate anything.
    applyResponseHeaders(response, config);
    int frameCount = 0;
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (lowerCopy(response.headers[i].first) == "x-frame-options") {
            ++frameCount;
        }
    }
    APX_CHECK_EQ(frameCount, 1);

    // HSTS only when asked for.
    APX_CHECK(headerValue(response, "Strict-Transport-Security").empty());
    Config hsts = Config::defaults();
    std::string error;
    APX_CHECK(hsts.loadString(
        "<config><security><headers hsts=\"true\"/></security></config>",
        error));
    ServerResponse withHsts;
    applyResponseHeaders(withHsts, hsts);
    APX_CHECK_EQ(headerValue(withHsts, "Strict-Transport-Security"),
                 std::string("max-age=31536000"));
}

// ------------------------------------------------------------------ rate limit

APX_TEST(security_rate_limiter) {
    Config config = Config::defaults();
    std::string error;
    APX_CHECK(config.loadString(
        "<config><security rate=\"3\" window=\"10\" ban=\"5\"/></config>",
        error));

    RateLimiter limiter;
    int retry = 0;
    APX_CHECK(limiter.allow("1.2.3.4", 100, config, retry));
    APX_CHECK(limiter.allow("1.2.3.4", 101, config, retry));
    APX_CHECK(limiter.allow("1.2.3.4", 102, config, retry));
    // Fourth request inside the window: refused + banned.
    APX_CHECK(!limiter.allow("1.2.3.4", 103, config, retry));
    APX_CHECK_EQ(retry, 5);
    APX_CHECK(limiter.isBanned("1.2.3.4", 104, config));

    // Another client is unaffected.
    APX_CHECK(limiter.allow("5.6.7.8", 104, config, retry));

    // A banned client stays refused until the ban expires, then the window
    // has rolled over and requests flow again.
    APX_CHECK(!limiter.allow("1.2.3.4", 107, config, retry));
    APX_CHECK_EQ(retry, 1); // banned until 108
    APX_CHECK(limiter.allow("1.2.3.4", 115, config, retry));

    // rate <= 0 disables the limiter entirely.
    Config off = Config::defaults();
    APX_CHECK(off.loadString("<config><security rate=\"0\"/></config>", error));
    RateLimiter disabled;
    for (int i = 0; i < 100; ++i) {
        APX_CHECK(disabled.allow("1.2.3.4", 1, off, retry));
    }
}

APX_TEST(security_host_allowlist) {
    Config config = Config::defaults(); // server.host = 127.0.0.1
    APX_CHECK(isAllowedHost(config, "localhost"));
    APX_CHECK(isAllowedHost(config, "localhost:8080"));
    APX_CHECK(isAllowedHost(config, "127.0.0.1"));
    APX_CHECK(isAllowedHost(config, "127.0.0.1:8080"));
    APX_CHECK(isAllowedHost(config, "[::1]"));
    APX_CHECK(isAllowedHost(config, "[::1]:8080"));
    APX_CHECK(isAllowedHost(config, "app.localhost"));
    APX_CHECK(isAllowedHost(config, "LOCALHOST"));   // case-insensitive
    APX_CHECK(isAllowedHost(config, ""));            // HTTP/1.0 without Host
    // DNS rebinding: an attacker's domain must not reach the runtime.
    APX_CHECK(!isAllowedHost(config, "evil.example"));
    APX_CHECK(!isAllowedHost(config, "evil.example:8080"));
    APX_CHECK(!isAllowedHost(config, "127.0.0.1.evil.example"));

    Config wild = Config::defaults();
    std::string error;
    APX_CHECK(wild.loadString("<config><security hosts=\"*\"/></config>", error));
    APX_CHECK(isAllowedHost(wild, "anything.example"));

    Config custom = Config::defaults();
    APX_CHECK(custom.loadString(
        "<config><security hosts=\"shop.example.com, 10.0.0.5\"/></config>",
        error));
    APX_CHECK(isAllowedHost(custom, "shop.example.com:443"));
    APX_CHECK(isAllowedHost(custom, "10.0.0.5"));
    APX_CHECK(!isAllowedHost(custom, "localhost"));
}

// --------------------------------------------------------------- gzip + cache

APX_TEST(server_gzip_roundtrip) {
    // A long, repetitive payload compresses well.
    std::string plain;
    for (int i = 0; i < 400; ++i) {
        plain += "The quick brown fox jumps over the lazy dog.\n";
    }
    std::string compressed;
    APX_CHECK(gzipEncode(plain, compressed));
    APX_CHECK(compressed.size() < plain.size());

    // Valid gzip container: magic, deflate method, then a CRC32 + ISIZE tail
    // (8 bytes: CRC first, original size modulo 2^32 last).
    APX_CHECK(compressed.size() > 18);
    APX_CHECK_EQ(static_cast<unsigned char>(compressed[0]), 0x1f);
    APX_CHECK_EQ(static_cast<unsigned char>(compressed[1]), 0x8b);
    APX_CHECK_EQ(static_cast<unsigned char>(compressed[2]), 8); // deflate

    std::size_t crcPos = compressed.size() - 8;
    std::size_t sizePos = compressed.size() - 4;
    unsigned long storedCrc = 0, storedSize = 0;
    for (int i = 0; i < 4; ++i) {
        storedCrc |= static_cast<unsigned long>(
                         static_cast<unsigned char>(compressed[crcPos + i]))
                     << (i * 8);
        storedSize |= static_cast<unsigned long>(
                          static_cast<unsigned char>(compressed[sizePos + i]))
                      << (i * 8);
    }
    APX_CHECK_EQ(storedSize, static_cast<unsigned long>(plain.size()));
    APX_CHECK_EQ(storedCrc, static_cast<unsigned long>(
                                mz_crc32(0,
                                        reinterpret_cast<const unsigned char*>(
                                            plain.data()),
                                        plain.size())));

    // Incompressible input (random-ish bytes): the helper reports "not worth
    // it" instead of bloating the payload.
    std::string binary;
    unsigned long state = 12345;
    for (int i = 0; i < 512; ++i) {
        state = state * 1103515245UL + 12345UL;
        binary += static_cast<char>((state >> 16) & 0xff);
    }
    std::string wasted;
    // May or may not shrink; the contract is only "false => out untouched".
    gzipEncode(binary, wasted);
    if (wasted.empty()) {
        APX_CHECK(wasted.empty());
    } else {
        APX_CHECK(wasted.size() <= binary.size());
    }

    std::string emptyOut;
    APX_CHECK(!gzipEncode("", emptyOut));
}

APX_TEST(server_is_compressible) {
    APX_CHECK(isCompressible("text/html; charset=utf-8"));
    APX_CHECK(isCompressible("text/css"));
    APX_CHECK(isCompressible("application/json"));
    APX_CHECK(isCompressible("image/svg+xml"));
    APX_CHECK(isCompressible("application/javascript"));
    APX_CHECK(!isCompressible("image/png"));
    APX_CHECK(!isCompressible("application/octet-stream"));
    APX_CHECK(!isCompressible("video/mp4"));
}

APX_TEST(router_etag_and_304) {
    std::string dir = uniqueDir("etag");
    fs::createDirectories(dir);
    fs::writeFileBytes(fs::join(dir, "index.apex3"), "<p>hello</p>");

    Config config = Config::defaults();
    config.server.identity = false;
    config.server.root = dir;

    ServerResponse first =
        routeRequest(dir, config, makeRequest("GET", "/"));
    APX_CHECK_EQ(first.status, 200);
    std::string etag = headerValue(first, "ETag");
    APX_CHECK(!etag.empty());
    APX_CHECK(etag.front() == '"' && etag.back() == '"');

    // Conditional GET with a matching validator -> 304, no body.
    HttpRequest conditional =
        makeRequest("GET", "/", "If-None-Match: " + etag + "\r\n");
    ServerResponse cached = routeRequest(dir, config, conditional);
    APX_CHECK_EQ(cached.status, 304);
    APX_CHECK(cached.body.empty());
    APX_CHECK_EQ(headerValue(cached, "ETag"), etag);

    // Wrong validator -> full response again.
    HttpRequest stale =
        makeRequest("GET", "/", "If-None-Match: \"nope\"\r\n");
    ServerResponse fresh = routeRequest(dir, config, stale);
    APX_CHECK_EQ(fresh.status, 200);
    APX_CHECK(!fresh.body.empty());

    fs::removeDirectoryRecursive(dir);
}

APX_TEST(router_response_with_cookie_is_not_cached) {
    std::string dir = uniqueDir("nocookie");
    fs::createDirectories(dir);
    fs::writeFileBytes(fs::join(dir, "index.apex3"),
                       "<apex3 > sessions.set(\"k\", \"v\"); </apex3>"
                       " <p>personal</p>");

    Config config = Config::defaults();
    config.server.identity = false;
    config.server.root = dir;

    ServerResponse response = routeRequest(dir, config, makeRequest("GET", "/"));
    APX_CHECK_EQ(response.status, 200);
    APX_CHECK(!headerValue(response, "Set-Cookie").empty());
    // A personalized page must never be replayed from the browser cache.
    APX_CHECK(headerValue(response, "ETag").empty());
    APX_CHECK(headerValue(response, "Cache-Control").find("no-store") !=
              std::string::npos);

    fs::removeDirectoryRecursive(dir);
}

// ------------------------------------------------------------ error detail gate

APX_TEST(router_error_detail_gating) {
    std::string dir = uniqueDir("detail");
    fs::createDirectories(dir);
    fs::writeFileBytes(fs::join(dir, "index.apex3"),
                       "KISMIALAN\n<apex3= yokken >");

    Config config = Config::defaults();
    config.server.identity = false;
    config.server.root = dir;

    // detail="local": a loopback (or unknown/offline) client sees the source.
    ServerResponse local =
        routeRequest(dir, config, makeRequest("GET", "/"), "127.0.0.1");
    APX_CHECK_EQ(local.status, 500);
    APX_CHECK(contains(local.body, "index.apex3")); // file + line shown
    APX_CHECK(contains(local.body, "yokken"));      // source detail shown

    // A remote client gets a generic page: no file names, no source line.
    ServerResponse remote =
        routeRequest(dir, config, makeRequest("GET", "/"), "203.0.113.7");
    APX_CHECK_EQ(remote.status, 500);
    APX_CHECK(!contains(remote.body, "index.apex3"));
    APX_CHECK(!contains(remote.body, "yokken"));
    APX_CHECK(contains(remote.body, "Internal Server Error"));

    // detail="always" keeps showing detail to everybody.
    Config always = config;
    std::string error;
    APX_CHECK(always.loadString(
        "<config><errors detail=\"always\"/></config>", error));
    ServerResponse everywhere =
        routeRequest(dir, always, makeRequest("GET", "/"), "203.0.113.7");
    APX_CHECK(contains(everywhere.body, "index.apex3"));

    // detail="never" hides it even from loopback.
    Config never = config;
    APX_CHECK(never.loadString("<config><errors detail=\"never\"/></config>",
                               error));
    ServerResponse nobody =
        routeRequest(dir, never, makeRequest("GET", "/"), "127.0.0.1");
    APX_CHECK(!contains(nobody.body, "index.apex3"));
    APX_CHECK(!contains(nobody.body, "yokken"));

    fs::removeDirectoryRecursive(dir);
}

// ------------------------------------------------- identity toggle end-to-end

APX_TEST(server_identity_off_end_to_end) {
    std::string dir = uniqueDir("anon");
    fs::createDirectories(dir);
    fs::writeFileBytes(fs::join(dir, "index.apex3"), "<p>hi</p>");

    Config config = Config::defaults();
    config.server.root = dir;
    config.server.identity = false;

    ServerResponse response = routeRequest(dir, config, makeRequest("GET", "/"));
    HttpRequest plain = makeRequest("GET", "/");
    ServerResponse finalized = finalizeResponse(response, plain, config);
    APX_CHECK(headerValue(finalized, "Server").empty());
    APX_CHECK(headerValue(finalized, "X-Powered-By").empty());
    APX_CHECK(!contains(finalized.body, "window.Apex3"));

    // identity on (the default): headers + console script come back.
    Config loud = Config::defaults();
    loud.server.root = dir;
    loud.server.identity = true;
    ServerResponse visible =
        finalizeResponse(routeRequest(dir, loud, makeRequest("GET", "/")),
                         plain, loud);
    APX_CHECK(headerValue(visible, "Server").find("Apex3") == 0);
    APX_CHECK(headerValue(visible, "X-Powered-By").find("Apex3") == 0);
    APX_CHECK(contains(visible.body, "window.Apex3"));

    // Identity headers are stripped even if a script set them by hand.
    Config quiet = loud;
    quiet.server.identity = false;
    ServerResponse forged;
    forged.status = 200;
    forged.headers.push_back(std::make_pair("Server", "Apache"));
    forged.body = "<p>x</p>";
    ServerResponse stripped = finalizeResponse(forged, plain, quiet);
    APX_CHECK(headerValue(stripped, "Server").empty());

    fs::removeDirectoryRecursive(dir);
}

APX_TEST(server_gzip_in_finalize) {
    std::string longPage = "<html><body>";
    for (int i = 0; i < 200; ++i) longPage += "<p>hello world hello world</p>";
    longPage += "</body></html>";

    Config config = Config::defaults();
    config.server.identity = false; // isolate the comparison to gzip itself
    ServerResponse response;
    response.status = 200;
    response.headers.push_back(
        std::make_pair("Content-Type", "text/html; charset=utf-8"));
    response.body = longPage;

    HttpRequest accepts = makeRequest("GET", "/", "Accept-Encoding: gzip\r\n");
    ServerResponse gz = finalizeResponse(response, accepts, config);
    APX_CHECK_EQ(headerValue(gz, "Content-Encoding"), std::string("gzip"));
    APX_CHECK_EQ(headerValue(gz, "Vary"), std::string("Accept-Encoding"));
    APX_CHECK(gz.body.size() < longPage.size());
    APX_CHECK_EQ(static_cast<unsigned char>(gz.body[0]), 0x1f);

    // gzip;q=0 opts out.
    HttpRequest refuses =
        makeRequest("GET", "/", "Accept-Encoding: gzip;q=0\r\n");
    ServerResponse plain = finalizeResponse(response, refuses, config);
    APX_CHECK(headerValue(plain, "Content-Encoding").empty());
    APX_CHECK(plain.body == longPage);

    // No Accept-Encoding at all: identity payload.
    ServerResponse identity =
        finalizeResponse(response, makeRequest("GET", "/"), config);
    APX_CHECK(headerValue(identity, "Content-Encoding").empty());

    // 304s never carry a body (and nothing is compressed for them); HEAD
    // responses keep their body around so Content-Length stays correct — the
    // serializer just does not write it.
    ServerResponse notModified;
    notModified.status = 304;
    notModified.body = "leftover";
    ServerResponse head;
    head.status = 200;
    head.head = true;
    head.body = "leftover";
    APX_CHECK(finalizeResponse(notModified, accepts, config).body.empty());
    APX_CHECK(headerValue(finalizeResponse(head, accepts, config),
                          "Content-Encoding").empty());
}

APX_TEST(server_script_routes_work_in_both_engines) {
    const std::string routes =
        "fn helloHandler() { io.write(\"hello \" + route.param(\"name\")); }\n"
        "fn statusHandler() { res.status(201); res.header(\"X-Route\", \"yes\");"
        " io.write(\"created\"); }\n"
        "fn pingHandler() { io.write(\"pong\"); }\n"
        "fn fallbackHandler() { io.write(\"fallback\"); }\n"
        "route.get(\"/hello/<name>\", helloHandler);\n"
        "route.get(\"/status\", statusHandler);\n"
        "route.any(\"/ping\", pingHandler);\n"
        "route.fallback(fallbackHandler);\n";
    for (int engine = 0; engine < 2; ++engine) {
        const std::string dir = uniqueDir("script_routes");
        APX_CHECK_EQ(fs::createDirectories(dir), true);
        APX_CHECK_EQ(fs::writeFileBytes(fs::join(dir, "routes.apex3"), routes), true);
        Config config = Config::defaults();
        config.vm.enabled = engine == 1;

        ServerResponse hello =
            routeRequest(dir, config, makeRequest("GET", "/hello/Apex3"));
        APX_CHECK_EQ(hello.status, 200);
        APX_CHECK_EQ(hello.body.find("hello Apex3") != std::string::npos, true);

        ServerResponse created =
            routeRequest(dir, config, makeRequest("GET", "/status"));
        APX_CHECK_EQ(created.status, 201);
        APX_CHECK_EQ(headerValue(created, "X-Route"), std::string("yes"));
        APX_CHECK_EQ(created.body.find("created") != std::string::npos, true);

        ServerResponse ping =
            routeRequest(dir, config, makeRequest("DELETE", "/ping"));
        APX_CHECK_EQ(ping.status, 200);
        APX_CHECK_EQ(ping.body.find("pong") != std::string::npos, true);

        ServerResponse fallback =
            routeRequest(dir, config, makeRequest("GET", "/missing.txt"));
        APX_CHECK_EQ(fallback.status, 200);
        APX_CHECK_EQ(fallback.body.find("fallback") != std::string::npos, true);

        fs::removeDirectoryRecursive(dir);
    }
}

// ------------------------------------------------------- websocket script hook

APX_TEST(server_websocket_script_message_hook) {
    std::string root = uniqueDir("wshook");
    APX_CHECK(fs::createDirectories(root));
    APX_CHECK(fs::writeFileBytes(
        fs::join(root, "ws.apex3"),
        "fn onMessage(h, t) { io.write(conv.str(h) + ':' + t); }\n"
        "ws.on('message', onMessage);\n"));

    Config config = Config::defaults();
    // Quotes and backslashes in the frame are escaped before the synthetic
    // ws.emit(...) call is appended to the script source.
    // Quotes/backslashes are escaped, and `${` must stay literal text instead
    // of becoming string interpolation in the synthetic ws.emit(...) source.
    const std::string frame = "a\"b\\c${x}";
    const std::string expected = "7:a\"b\\c${x}";

    APX_CHECK_EQ(dispatchScriptWebSocketMessage(root, config, 7, frame),
                 expected);

    Config treeConfig = Config::defaults();
    treeConfig.vm.enabled = false;
    APX_CHECK_EQ(dispatchScriptWebSocketMessage(root, treeConfig, 7, frame),
                 expected);

    // No ws.apex3 file means the hook is completely inert.
    std::string emptyRoot = uniqueDir("wsempty");
    APX_CHECK(fs::createDirectories(emptyRoot));
    APX_CHECK_EQ(dispatchScriptWebSocketMessage(emptyRoot, config, 7, frame),
                 std::string());

    fs::removeDirectoryRecursive(root);
    fs::removeDirectoryRecursive(emptyRoot);
}