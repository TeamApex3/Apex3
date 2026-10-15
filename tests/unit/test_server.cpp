#include "test_framework.h"

#include <string>
#include <vector>

#include "common/Fs.h"
#include "common/Http.h"
#include "config/Config.h"
#include "server/HttpRequest.h"
#include "server/HttpServer.h"
#include "server/Router.h"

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
    ServerResponse response =
        routeRequest(root, config, makeRequest("DELETE", "/x"));

    APX_CHECK_EQ(response.status, 405);
    APX_CHECK_EQ(headerValue(response, "Allow"), std::string("GET, HEAD, POST"));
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
        "<apex3>status(201); setHeader(\"X-Token\", \"abc\");</apex3>ok"));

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
                                 "<apex3>redirect(\"/login\");</apex3>"));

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
        "<apex3= header(\"X-Api\") >|<apex3= query(\"q\") >|<apex3= body() >"));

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
