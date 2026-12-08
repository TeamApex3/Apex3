#include "test_framework.h"

#include <chrono>
#include <cstdlib>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "common/ApiNames.h"
#include "common/Cache.h"
#include "common/Cron.h"
#include "common/Diagnostics.h"
#include "common/Fs.h"
#include "common/Mail.h"
#include "common/Proc.h"
#include "common/SessionStore.h"
#include "common/Source.h"
#include "common/Validation.h"
#include "config/Config.h"
#include "interp/ImportResolver.h"
#include "interp/Interpreter.h"
#include "lexer/Lexer.h"
#include "parser/Parser.h"
#include "server/ErrorPage.h"
#include "server/HttpRequest.h"
#include "server/HttpServer.h"
#include "server/Security.h"
#include "vm/Vm.h"

using namespace apex3;
using namespace apex3::server;

namespace {

void setTestEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    if (value == NULL || value[0] == '\0') ::unsetenv(name);
    else ::setenv(name, value, 1);
#endif
}

std::string headerValue(const ServerResponse& response, const std::string& key) {
    for (std::size_t i = 0; i < response.headers.size(); ++i) {
        if (response.headers[i].first == key) return response.headers[i].second;
    }
    return std::string();
}

std::string runTree(const std::string& code, Diagnostics& diagnostics,
                    const Config& config) {
    Source source("security.apex3", code);
    std::ostringstream out;
    Interpreter interpreter(source, diagnostics, out, ImportResolver(), NULL,
                            &config);
    Lexer lexer(source, Span(0, static_cast<int>(source.size())), diagnostics);
    Parser parser(source, diagnostics, lexer.tokenize());
    std::vector<StmtPtr> program = parser.parseProgram();
    for (std::size_t i = 0; i < program.size(); ++i)
        interpreter.executeStatement(program[i].get());
    return out.str();
}

std::string runVm(const std::string& code, Diagnostics& diagnostics,
                  const Config& config) {
    Source source("security.apex3", code);
    std::ostringstream out;
    Vm vm(source, diagnostics, out, ImportResolver(), NULL, &config);
    Lexer lexer(source, Span(0, static_cast<int>(source.size())), diagnostics);
    Parser parser(source, diagnostics, lexer.tokenize());
    std::vector<StmtPtr> program = parser.parseProgram();
    for (std::size_t i = 0; i < program.size(); ++i)
        vm.executeStatement(program[i].get());
    return out.str();
}

std::string runTreeRequest(const std::string& code, Diagnostics& diagnostics,
                           const Config& config, RequestData& request) {
    Source source("security.apex3", code);
    std::ostringstream out;
    Interpreter interpreter(source, diagnostics, out, ImportResolver(), &request,
                            &config);
    Lexer lexer(source, Span(0, static_cast<int>(source.size())), diagnostics);
    Parser parser(source, diagnostics, lexer.tokenize());
    std::vector<StmtPtr> program = parser.parseProgram();
    for (std::size_t i = 0; i < program.size(); ++i)
        interpreter.executeStatement(program[i].get());
    return out.str();
}

std::string runVmRequest(const std::string& code, Diagnostics& diagnostics,
                         const Config& config, RequestData& request) {
    Source source("security.apex3", code);
    std::ostringstream out;
    Vm vm(source, diagnostics, out, ImportResolver(), &request, &config);
    Lexer lexer(source, Span(0, static_cast<int>(source.size())), diagnostics);
    Parser parser(source, diagnostics, lexer.tokenize());
    std::vector<StmtPtr> program = parser.parseProgram();
    for (std::size_t i = 0; i < program.size(); ++i)
        vm.executeStatement(program[i].get());
    return out.str();
}

} // namespace

APX_TEST(security_config_parses_hardening_keys) {
    const char* doc =
        "<config>\n"
        "  <security csrf=\"on\" csrf-param=\"_token\" csp=\"nonce\"\n"
        "            max-body=\"2m\" max-header=\"32k\" max-url=\"4k\"\n"
        "            read-timeout=\"2500\" ws-origin=\"self\" ws-token=\"off\"\n"
        "            env=\"clean\" kill-tree=\"off\" exec-log=\"on\"/>\n"
        "</config>\n";
    Config config = Config::defaults();
    std::string error;
    APX_CHECK(config.loadString(doc, error));
    APX_CHECK(config.security.csrf);
    APX_CHECK_EQ(config.security.csrfParam, std::string("_token"));
    APX_CHECK(config.security.cspNonce);
    APX_CHECK_EQ(config.security.maxBody, static_cast<std::size_t>(2 * 1024 * 1024));
    APX_CHECK_EQ(config.security.maxHeader, static_cast<std::size_t>(32 * 1024));
    APX_CHECK_EQ(config.security.maxUrl, static_cast<std::size_t>(4 * 1024));
    APX_CHECK_EQ(config.security.readTimeout, 2500);
    APX_CHECK_EQ(config.security.wsOrigin, std::string("self"));
    APX_CHECK(!config.security.wsToken);
    APX_CHECK(config.security.execEnvClean);
    APX_CHECK(!config.security.execKillTree);
    APX_CHECK(config.security.execLog);
}

APX_TEST(security_config_accepts_child_elements) {
    const char* doc =
        "<config>\n"
        "  <security>\n"
        "    <headers csp=\"nonce\" hsts=\"true\"/>\n"
        "    <limits max-body=\"512k\" read-timeout=\"1500\"/>\n"
        "    <csrf enabled=\"true\" param=\"csrf\"/>\n"
        "    <ws origin=\"https://example.test\" token=\"off\"/>\n"
        "    <process env=\"clean\" kill-tree=\"off\" log=\"on\"/>\n"
        "  </security>\n"
        "</config>\n";
    Config config = Config::defaults();
    std::string error;
    APX_CHECK(config.loadString(doc, error));
    APX_CHECK(config.security.cspNonce);
    APX_CHECK(config.security.hsts);
    APX_CHECK_EQ(config.security.maxBody, static_cast<std::size_t>(512 * 1024));
    APX_CHECK_EQ(config.security.readTimeout, 1500);
    APX_CHECK(config.security.csrf);
    APX_CHECK_EQ(config.security.csrfParam, std::string("csrf"));
    APX_CHECK_EQ(config.security.wsOrigin, std::string("https://example.test"));
    APX_CHECK(!config.security.wsToken);
    APX_CHECK(config.security.execEnvClean);
    APX_CHECK(!config.security.execKillTree);
    APX_CHECK(config.security.execLog);
}

APX_TEST(security_csrf_tokens_are_signed) {
    Config config = Config::defaults();
    config.session.secret = "unit-test-secret";
    std::string token = newCsrfToken(config);
    APX_CHECK(verifyCsrfToken(config, token));
    APX_CHECK(!verifyCsrfToken(config, token + "x"));
    APX_CHECK(!verifyCsrfToken(config, std::string(32, 'a') + "." +
                                            std::string(64, 'b')));
    Config other = Config::defaults();
    other.session.secret = "a-different-secret";
    APX_CHECK(!verifyCsrfToken(other, token));
}

APX_TEST(security_csrf_request_lookup) {
    Config config = Config::defaults();
    config.security.csrfParam = "guard";
    HttpRequest request;
    request.method = "POST";
    request.form.push_back(std::make_pair("guard", "from-form"));
    APX_CHECK_EQ(csrfTokenFromRequest(config, request), std::string("from-form"));

    HttpRequest queryOnly;
    queryOnly.method = "DELETE";
    queryOnly.query = "x=1&guard=from-query&y=2";
    APX_CHECK_EQ(csrfTokenFromRequest(config, queryOnly),
                 std::string("from-query"));

    HttpRequest headerOnly;
    headerOnly.headers.push_back(std::make_pair("X-CSRF-Token", "from-header"));
    APX_CHECK_EQ(csrfTokenFromRequest(config, headerOnly),
                 std::string("from-header"));

    APX_CHECK(isCsrfMutableMethod("POST"));
    APX_CHECK(isCsrfMutableMethod("delete"));
    APX_CHECK(!isCsrfMutableMethod("GET"));
}

APX_TEST(security_live_socket_origin_and_token) {
    Config config = Config::defaults();
    config.server.host = "127.0.0.1";
    config.server.port = 8080;
    config.session.secret = "live-test-secret";

    std::string token = liveTokenForConfig(config);
    APX_CHECK_EQ(token.size(), static_cast<std::size_t>(64));
    APX_CHECK(validLiveToken(config, token));
    APX_CHECK(!validLiveToken(config, token.substr(0, 63) + "0"));
    APX_CHECK_EQ(redactQueryToken("/__apex3_live?x=1&token=" + token + "&y=2"),
                 std::string("/__apex3_live?x=1&token=REDACTED&y=2"));
    APX_CHECK_EQ(redactQueryToken("/plain"), std::string("/plain"));

    APX_CHECK(isAllowedWsOrigin(config, "http://127.0.0.1:8080",
                                "127.0.0.1:8080"));
    APX_CHECK(!isAllowedWsOrigin(config, "https://evil.test",
                                 "127.0.0.1:8080"));
    APX_CHECK(isAllowedWsOrigin(config, "", "127.0.0.1:8080"));
    config.security.wsOrigin = "*";
    APX_CHECK(isAllowedWsOrigin(config, "https://evil.test",
                                "127.0.0.1:8080"));
    config.security.wsOrigin = "https://app.test";
    APX_CHECK(isAllowedWsOrigin(config, "https://app.test/page",
                                "127.0.0.1:8080"));
    // An entry that pins a scheme must not accept the same authority over a
    // different scheme.
    APX_CHECK(!isAllowedWsOrigin(config, "http://app.test",
                                 "127.0.0.1:8080"));
}

APX_TEST(security_glob_match_wildcards) {
    // Multiple stars and '?' must work together; '*' never crosses '/'.
    APX_CHECK(globMatch("*?*", "ab/c"));
    APX_CHECK(globMatch("a*b*c", "aXXbYYc"));
    APX_CHECK(!globMatch("a*b", "a/b/c"));
    APX_CHECK(globMatch("a?c", "abc"));
    APX_CHECK(globMatch("*.inc", "secret.inc"));
    APX_CHECK(!globMatch("*.inc", "dir/secret.inc"));
}

APX_TEST(security_csp_nonce_applies_only_to_own_scripts) {
    Config config = Config::defaults();
    config.security.cspNonce = true;
    config.server.identity = true;

    HttpRequest request;
    request.method = "GET";
    ServerResponse response;
    response.status = 200;
    response.headers.push_back(
        std::make_pair("Content-Type", "text/html; charset=utf-8"));
    response.body = "<html><body><script>app()</script></body></html>";

    ServerResponse out = finalizeResponse(response, request, config);
    std::string csp = headerValue(out, "Content-Security-Policy");
    APX_CHECK(csp.find("'nonce-n") != std::string::npos);
    APX_CHECK(csp.find("script-src 'self' 'nonce-") != std::string::npos);
    APX_CHECK(csp.find("script-src 'unsafe-inline'") == std::string::npos);
    APX_CHECK(out.body.find("<script nonce=\"n") != std::string::npos);
    APX_CHECK(out.body.find("<script>app()</script>") != std::string::npos);

    ServerResponse again = finalizeResponse(response, request, config);
    APX_CHECK(headerValue(again, "Content-Security-Policy") != csp);
}

APX_TEST(security_error_page_has_no_inline_javascript_urls) {
    ErrorPageInput input;
    input.status = 500;
    input.message = "boom";
    input.autoRefresh = true;
    std::string html = renderErrorPage(input);
    APX_CHECK(html.find("javascript:") == std::string::npos);
    APX_CHECK(html.find("data-apex3-action=\"reload\"") != std::string::npos);
    APX_CHECK(html.find("<script data-apex3>") != std::string::npos);
    APX_CHECK(html.find("location.reload") != std::string::npos);
}

APX_TEST(security_status_text_covers_rejected_requests) {
    APX_CHECK_EQ(std::string(statusText(408)), std::string("Request Timeout"));
    APX_CHECK_EQ(std::string(statusText(414)), std::string("URI Too Long"));
    APX_CHECK_EQ(std::string(statusText(431)),
                 std::string("Request Header Fields Too Large"));
}

APX_TEST(security_process_env_clean_drops_secrets) {
    const char* name = "APEX3_UNIT_SECRET";
    const char* sentinel = "SHOULD_NOT_REACH_CHILD_9281";
    setTestEnv(name, sentinel);

    process::Options options;
    options.timeoutMs = 5000;
    options.cleanEnv = true;
#ifdef _WIN32
    process::Result result =
        process::run(std::vector<std::string>{"cmd.exe", "/C", "set"}, options,
                     false);
#else
    process::Result result =
        process::run(std::vector<std::string>{"/usr/bin/env"}, options, false);
#endif
    setTestEnv(name, "");
    APX_CHECK(result.started);
    APX_CHECK(result.out.find(sentinel) == std::string::npos);
    APX_CHECK(process::isSensitiveEnvKey("API_KEY"));
    APX_CHECK(process::isSensitiveEnvKey("DB_PASSWORD"));
    APX_CHECK(!process::isSensitiveEnvKey("PATH"));
}

APX_TEST(security_process_timeout_code_is_137) {
    process::Options options;
    options.timeoutMs = 100;
    options.killTree = true;
#ifdef _WIN32
    process::Result result = process::run(
        std::vector<std::string>{"cmd.exe", "/C", "ping -n 30 127.0.0.1"},
        options, false);
#else
    process::Result result = process::run(
        std::vector<std::string>{"/bin/sleep", "30"}, options, false);
#endif
    APX_CHECK(result.timedOut);
    APX_CHECK_EQ(result.code, 137);
}

APX_TEST(security_process_audit_hides_arguments) {
    process::Result result;
    result.started = true;
    result.code = 0;
    std::string line = process::formatExecAudit(
        std::vector<std::string>{"cmd.exe /C echo SUPER_SECRET_PAYLOAD"}, true,
        result, 7);
    APX_CHECK(line.find("cmd.exe") != std::string::npos);
    APX_CHECK(line.find("SUPER_SECRET_PAYLOAD") == std::string::npos);
    APX_CHECK(line.find("code=0") != std::string::npos);
}

APX_TEST(security_csrf_api_has_canonical_names_in_both_engines) {
    APX_CHECK_EQ(apinames::canonicalFor("security.csrfToken"),
                 std::string("csrf.token"));
    APX_CHECK_EQ(apinames::canonicalFor("security.csrfVerify"),
                 std::string("csrf.verify"));
    std::vector<std::string> aliases = apinames::aliasesOf("csrf.token");
    APX_CHECK(!aliases.empty());

    Config config = Config::defaults();
    config.security.csrf = true;
    const std::string code =
        "let t = csrf.token(); io.write(conv.len(t) == 32);"
        "io.write(csrf.verify(t)); io.write(csrf.verify('wrong'));";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(code, treeDiag, config), std::string("truetruefalse"));
    APX_CHECK_EQ(runVm(code, vmDiag, config), std::string("truetruefalse"));
    APX_CHECK_EQ(treeDiag.count(), 0);
    APX_CHECK_EQ(vmDiag.count(), 0);

    // Legacy global spellings stay available too.
    Diagnostics legacyDiag;
    APX_CHECK_EQ(runTree("let t = csrf.token(); io.write(csrf.verify(t));",
                         legacyDiag, config),
                 std::string("true"));
}

APX_TEST(security_form_and_session_helpers_have_parity) {
    APX_CHECK_EQ(apinames::canonicalFor("security.csrfField"),
                 std::string("csrf.field"));

    Config config = Config::defaults();
    config.security.csrf = true;
    const std::string code =
        "let id = sessions.regenerate();"
        "io.write(conv.len(id) == 32);"
        "io.write(sessions.get('_sid') == id);"
        "let t = csrf.token();"
        "io.write(csrf.field() == '<input type=\"hidden\" name=\"csrf_token\" "
        "value=\"' + t + '\">');";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(code, treeDiag, config), std::string("truetruetrue"));
    APX_CHECK_EQ(runVm(code, vmDiag, config), std::string("truetruetrue"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_res_json_sets_content_type_and_status_in_both_engines) {
    Config config = Config::defaults();
    const std::string code =
        "io.write(res.json(json.read('{\"a\":1}'), 201) == '[[\"a\",1]]');";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(code, treeDiag, config), std::string("true"));
    APX_CHECK_EQ(runVm(code, vmDiag, config), std::string("true"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_req_json_parses_body_in_both_engines) {
    APX_CHECK_EQ(apinames::canonicalFor("requests.json"), std::string("req.json"));
    Config config = Config::defaults();
    RequestData treeRequest, vmRequest;
    treeRequest.body = "{\"a\":1}";
    vmRequest.body = "{\"a\":1}";
    const std::string code =
        "io.write(json.write(req.json()) == '[[\"a\",1]]');"
        "io.write(json.write(req.json()) == '[[\"a\",1]]');";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTreeRequest(code, treeDiag, config, treeRequest),
                 std::string("truetrue"));
    APX_CHECK_EQ(runVmRequest(code, vmDiag, config, vmRequest),
                 std::string("truetrue"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_crypto_namespace_has_parity) {
    APX_CHECK_EQ(apinames::canonicalFor("crypto.hmacSha256"), std::string("crypto.hmac"));
    APX_CHECK_EQ(apinames::canonicalFor("crypto.passwordHash"), std::string("crypto.hash"));
    Config config = Config::defaults();
    const std::string code =
        "let h = crypto.sha256('abc'); io.write(conv.len(h) == 64);"
        "let m = crypto.hmac('key', 'message'); io.write(conv.len(m) == 64);"
        "io.write(crypto.eq('a', 'a'));"
        "io.write(crypto.eq('a', 'b') == false);"
        "io.write(enc.b64('x') == 'eA==');"
        "io.write(enc.unb64('eA==') == 'x');"
        "let p = crypto.hash('s3cret');"
        "io.write(crypto.verify('s3cret', p));"
        "io.write(crypto.verify('wrong', p) == false);";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(code, treeDiag, config),
                 std::string("truetruetruetruetruetruetruetrue"));
    APX_CHECK_EQ(runVm(code, vmDiag, config),
                 std::string("truetruetruetruetruetruetruetrue"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}
APX_TEST(security_html_and_text_helpers_have_parity) {
    APX_CHECK_EQ(apinames::canonicalFor("string.html"), std::string("html.escape"));
    APX_CHECK_EQ(apinames::canonicalFor("string.htmlAttr"), std::string("html.attr"));
    APX_CHECK_EQ(apinames::canonicalFor("string.slug"), std::string("text.slug"));
    APX_CHECK_EQ(apinames::canonicalFor("string.truncate"), std::string("text.truncate"));

    Config config = Config::defaults();
    const std::string code =
        "io.write(html.escape('<a href=\"x\">&\\''));"
        "io.write(html.attr('a\"b<c>d&e\\'f'));"
        "io.write(text.slug('Hello, Apex3 World!'));"
        "io.write(text.truncate('abcdef', 3));";
    const std::string expected =
        "&lt;a href=&quot;x&quot;&gt;&amp;&#39;"
        "a&quot;b&lt;c&gt;d&amp;e&#39;f"
        "hello-apex3-world"
        "abc...";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(code, treeDiag, config), expected);
    APX_CHECK_EQ(runVm(code, vmDiag, config), expected);
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_check_namespace_has_parity) {
    Config config = Config::defaults();
    const std::string code =
        "io.write(check.required(''));"
        "io.write(check.required('x'));"
        "io.write(check.email('a@b.co'));"
        "io.write(check.min('abc', 3));"
        "io.write(check.max('abc', 2));"
        "io.write(check.int('42'));"
        "io.write(check.range('5', 1, 9));"
        "io.write(check.regex('abc', '^a'));"
        "io.write(check.oneOf('b', ['a', 'b']));"
        "io.write(check.url('https://x.dev/a'));"
        "io.write(check.all(check.collect('ab', ['required', 'min:2', 'regex:^a'])));"
        "io.write(check.any([false, true]));";
    const std::string expected =
        std::string("falsetruetruetruetruefalse") +
        "truetruetruetruetruetruetruetrue";
    Diagnostics treeDiag, vmDiag;
    const std::string treeOut = runTree(code, treeDiag, config);
    const std::string vmOut = runVm(code, vmDiag, config);
    APX_CHECK_EQ(treeOut, vmOut);
    APX_CHECK_EQ(treeOut.find("false") != std::string::npos, true);
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_upload_namespace_has_parity_and_safe_save) {
    Config config = Config::defaults();
    config.security.uploadDir = "apex3-upload-tests";
    config.security.uploadExt = "txt,csv";
    RequestData::FilePart part;
    part.name = "avatar";
    part.filename = "..\\evil.txt";
    part.contentType = "text/plain";
    part.data = "abc";
    RequestData treeRequest, vmRequest;
    treeRequest.files.push_back(part);
    vmRequest.files.push_back(part);

    const std::string code =
        "io.write(upload.has('avatar'));"
        "let info = upload.info('avatar');"
        "io.write(info[0]);"
        "io.write(info[2]);"
        "io.write(upload.save('avatar', 'nested'));";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTreeRequest(code, treeDiag, config, treeRequest),
                 std::string("true..\\evil.txt3true"));
    APX_CHECK_EQ(runVmRequest(code, vmDiag, config, vmRequest),
                 std::string("true..\\evil.txt3true"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(fs::isFile(fs::join(
                   fs::join(config.security.uploadDir, "nested"), "evil.txt")),
               true);
    fs::removeDirectoryRecursive(config.security.uploadDir);
}
APX_TEST(security_encoding_hex_has_parity_and_alias) {
    APX_CHECK_EQ(apinames::canonicalFor("encoding.hex"), std::string("enc.hex"));
    APX_CHECK_EQ(apinames::canonicalFor("encoding.unhex"), std::string("enc.unhex"));
    APX_CHECK(apinames::isCanonicalName("enc.hex"));
    APX_CHECK(apinames::isCanonicalName("enc.unhex"));

    Config config = Config::defaults();
    const std::string code =
        "io.write(enc.hex('A'));"
        "io.write(enc.unhex('41'));"
        "io.write(enc.hex('A'));"
        "io.write(' ');"
        "io.write(enc.unhex('41'));";
    const std::string expected = "41A41 A";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(code, treeDiag, config), expected);
    APX_CHECK_EQ(runVm(code, vmDiag, config), expected);
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_rate_limit_has_parity) {
    Config config = Config::defaults();
    const std::string treeCode =
        "io.write(rate.limit('tree-rate-key', 2, 60));"
        "io.write(rate.limit('tree-rate-key', 2, 60));"
        "io.write(rate.limit('tree-rate-key', 2, 60));"
        "io.write(rate.count('tree-rate-key', 60) == 2);"
        "io.write(rate.limit('tree-rate-other', 1, 60));";
    const std::string vmCode =
        "io.write(rate.limit('vm-rate-key', 2, 60));"
        "io.write(rate.limit('vm-rate-key', 2, 60));"
        "io.write(rate.limit('vm-rate-key', 2, 60));"
        "io.write(rate.count('vm-rate-key', 60) == 2);"
        "io.write(rate.limit('vm-rate-other', 1, 60));";
    const std::string expected = "truetruefalsetruetrue";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(treeCode, treeDiag, config), expected);
    APX_CHECK_EQ(runVm(vmCode, vmDiag, config), expected);
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_server_side_session_store_has_parity) {
    Config config = Config::defaults();
    RequestData treeRequest, vmRequest;
    treeRequest.session["_sid"] = "apex3-store-parity";
    vmRequest.session["_sid"] = "apex3-store-parity";
    const std::string code =
        "sessions.storeSet('secret', 'server-value');"
        "io.write(sessions.storeGet('secret'));"
        "io.write(sessions.storeDel('secret'));"
        "io.write(sessions.storeGet('secret') == nil);";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTreeRequest(code, treeDiag, config, treeRequest),
                 std::string("server-valuetruetrue"));
    APX_CHECK_EQ(runVmRequest(code, vmDiag, config, vmRequest),
                 std::string("server-valuetruetrue"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_ws_namespace_has_parity) {
    Config config = Config::defaults();
    const std::string code =
        "io.write(conv.len(ws.clients()) >= 0);"
        "io.write(ws.send(999999, 'x') == false);"
        "io.write(ws.broadcast('x') >= 0);";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(code, treeDiag, config), std::string("truetruetrue"));
    APX_CHECK_EQ(runVm(code, vmDiag, config), std::string("truetruetrue"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_template_i18n_mail_cron_have_parity) {
    const std::string dir = fs::join(fs::currentDir(), "apex3-extended-api-tests");
    const std::string spool = fs::join(dir, "mail.log");
    fs::createDirectories(dir);
    APX_CHECK(fs::writeFileBytes(fs::join(dir, "part.txt"),
                                 "Hello, {{ name }}!"));
    APX_CHECK(fs::writeFileBytes(fs::join(dir, "layout.txt"),
                                 "<main>{{content}}</main><h>{{ title }}</h>"));
    APX_CHECK(fs::writeFileBytes(fs::join(dir, "en.txt"), "hello=Hi {name}\n"));

    Config config = Config::defaults();
    config.templates.dir = dir;
    config.i18n.dir = dir;
    config.i18n.locale = "en";
    config.i18n.fallback = "en";
    config.mail.file = spool;

    const std::string code =
        "io.write(tpl.partial('part.txt', json.read('{\"name\":\"A<B\"}')));"
        "io.write(tpl.layout('layout.txt', '<b>x</b>', "
        "json.read('{\"title\":\"T&X\"}')));"
        "io.write(i18n.t('hello', json.read('{\"name\":\"Apex\"}')));"
        "io.write(mail.send(json.read('{\"to\":\"a@b.co\",\"subject\":\"Hi\","
        "\"body\":\"Body\"}')));";
    const std::string expected =
        "Hello, A&lt;B!"
        "<main><b>x</b></main><h>T&amp;X</h>"
        "Hi Apex"
        "true";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(code, treeDiag, config), expected);
    APX_CHECK_EQ(runVm(code, vmDiag, config), expected);
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));

    std::string mailText;
    APX_CHECK(fs::readFileBytes(spool, mailText));
    APX_CHECK(mailText.find("Subject: Hi") != std::string::npos);
    fs::removeDirectoryRecursive(dir);
}

APX_TEST(security_cron_every_accepts_duration_and_milliseconds) {
    Config config = Config::defaults();
    const std::string code =
        "fn tick() {}"
        "io.write(cron.every('5s', tick) > 0);"
        "io.write(cron.every(1000, tick) > 0);";
    Diagnostics treeDiag, vmDiag;
    APX_CHECK_EQ(runTree(code, treeDiag, config), std::string("truetrue"));
    APX_CHECK_EQ(runVm(code, vmDiag, config), std::string("truetrue"));
    APX_CHECK_EQ(treeDiag.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(vmDiag.count(), static_cast<std::size_t>(0));
}

APX_TEST(security_validation_rejects_negative_and_malformed_limits) {
    using namespace apex3::validation;
    // A negative bound must never be cast to a huge size_t and accept everything.
    APX_CHECK(!applyRule("abc", "min:-1"));
    APX_CHECK(!applyRule("abc", "max:-1"));
    APX_CHECK(!applyRule("abc", "min:oops"));
    APX_CHECK(applyRule("abc", "min:3"));
    APX_CHECK(!applyRule("abcd", "max:3"));
}

APX_TEST(security_cron_every_rejects_intervals_over_one_day) {
    using namespace apex3::cronutil;
    long long ms = 0;
    APX_CHECK(parseIntervalMs("86400000", ms));
    APX_CHECK_EQ(ms, 86400000LL);
    APX_CHECK(parseIntervalMs("24h", ms));
    APX_CHECK_EQ(ms, 86400000LL);
    APX_CHECK(!parseIntervalMs("25h", ms));
    APX_CHECK(!parseIntervalMs("86400001ms", ms));
    APX_CHECK(!parseIntervalMs("1d", ms));
}

APX_TEST(security_mail_rejects_header_crlf_injection) {
    const std::string spool = "apex3_mail_injection.log";
    fs::removeFile(spool);
    Config config = Config::defaults();
    config.mail.host.clear();
    config.mail.file = spool;

    mail::Message message;
    message.to = "alice@example.com";
    message.subject = "Hi\r\nBcc: victim@example.com";
    message.body = "body";
    mail::Result result = mail::sendMessage(config.mail, message);
    APX_CHECK(!result.ok);
    APX_CHECK(result.error.find("control character") != std::string::npos);

    std::string text;
    APX_CHECK(!fs::readFileBytes(spool, text));
    fs::removeFile(spool);
}

APX_TEST(security_session_store_expires_and_caps_entries) {
    sessionstore::Store store(1, 2);
    store.set("a", "key", "1");
    store.set("b", "key", "2");
    store.set("c", "key", "3"); // hard cap evicts the oldest id
    APX_CHECK_EQ(store.size(), static_cast<std::size_t>(2));
    std::string value;
    APX_CHECK(!store.get("a", "key", value));
    APX_CHECK(store.get("c", "key", value));
    APX_CHECK_EQ(value, std::string("3"));

    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    APX_CHECK_EQ(store.size(), static_cast<std::size_t>(0));
    APX_CHECK(!store.get("c", "key", value));
}

APX_TEST(security_cache_snapshot_short_ttl_does_not_become_forever) {
    const std::string file = "apex3_cache_short_ttl.json";
    fs::removeFile(file);
    scriptcache::Cache cache;
    cache.set("x", "1", 1);
    APX_CHECK(cache.save(file));
    cache.clear();
    APX_CHECK(cache.load(file));
    const int ttl = cache.ttl("x");
    APX_CHECK(ttl > 0);
    APX_CHECK(ttl <= 1);
    std::string value;
    APX_CHECK(cache.get("x", value));
    APX_CHECK_EQ(value, std::string("1"));
    fs::removeFile(file);
}
