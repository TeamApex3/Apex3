#include "test_framework.h"

#include <sstream>
#include <string>
#include <vector>

#include "common/Diagnostics.h"
#include "common/Source.h"
#include "config/Config.h"
#include "interp/Interpreter.h"
#include "interp/Renderer.h"
#include "interp/Session.h"
#include "lexer/Lexer.h"
#include "parser/Parser.h"
#include "template/TemplateScanner.h"

using namespace apex3;

namespace {

std::string runCode(const std::string& code, Diagnostics& diagnostics,
                    const ImportResolver& resolver = ImportResolver()) {
    Source source("mem.apex3", code);
    std::ostringstream out;
    Interpreter interpreter(source, diagnostics, out, resolver);
    Lexer lexer(source, Span(0, static_cast<int>(code.size())), diagnostics);
    Parser parser(source, diagnostics, lexer.tokenize());
    std::vector<StmtPtr> program = parser.parseProgram();
    for (std::size_t i = 0; i < program.size(); ++i) {
        interpreter.executeStatement(program[i].get());
    }
    return out.str();
}

std::string renderTemplate(const std::string& text, Diagnostics& diagnostics) {
    Source source("mem.apex3", text);
    std::ostringstream out;
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();
    Renderer renderer(source, diagnostics, out);
    renderer.render(segments);
    return out.str();
}

} // namespace

APX_TEST(interp_arithmetic_precedence) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runCode("io.write(1 + 2 * 3);", diagnostics), std::string("7"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(interp_string_concat) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runCode("io.write(\"n=\" + 5);", diagnostics), std::string("n=5"));
}

APX_TEST(interp_float_division) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runCode("io.write(1 / 2);", diagnostics), std::string("0.5"));
    APX_CHECK_EQ(runCode("io.write(6 / 3);", diagnostics), std::string("2"));
}

APX_TEST(interp_if_else) {
    Diagnostics diagnostics;
    std::string code =
        "let x = 10; if (x > 5) { io.write(\"big\"); } else { io.write(\"small\"); }";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("big"));
}

APX_TEST(interp_while_loop) {
    Diagnostics diagnostics;
    std::string code = "let i = 0; while (i < 3) { io.write(i); i = i + 1; }";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("012"));
}

APX_TEST(interp_for_loop) {
    Diagnostics diagnostics;
    std::string code = "for (let i = 0; i < 3; i = i + 1) { io.write(i); }";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("012"));
}

APX_TEST(interp_function_and_return) {
    Diagnostics diagnostics;
    std::string code = "fn add(a, b) { return a + b; } io.write(add(2, 3));";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("5"));
}

APX_TEST(interp_recursion) {
    Diagnostics diagnostics;
    std::string code =
        "fn fib(n) { if (n < 2) { return n; } return fib(n - 1) + fib(n - 2); } "
        "io.write(fib(7));";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("13"));
}

APX_TEST(interp_class_method) {
    Diagnostics diagnostics;
    std::string code =
        "class User { fn __construct(name) { this.name = name; } "
        "fn greet() { return \"Merhaba \" + this.name; } } "
        "let u = new User(\"Ali\"); io.write(u.greet());";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("Merhaba Ali"));
}

APX_TEST(interp_inheritance) {
    Diagnostics diagnostics;
    std::string code =
        "class Animal { fn kind() { return \"animal\"; } } "
        "class Dog extends Animal { } io.write(new Dog().kind());";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("animal"));
}

APX_TEST(interp_array_index_and_assign) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runCode("let a = [10, 20, 30]; io.write(a[1]);", diagnostics),
                 std::string("20"));
    APX_CHECK_EQ(runCode("let a = [1, 2]; a[0] = 9; io.write(a[0]);", diagnostics),
                 std::string("9"));
}

APX_TEST(interp_undefined_variable_reports_error) {
    Diagnostics diagnostics;
    std::string output = runCode("io.write(missing);", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
    APX_CHECK_EQ(output, std::string(""));
}

APX_TEST(interp_division_by_zero_reports_error) {
    Diagnostics diagnostics;
    runCode("io.write(1 / 0);", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(interp_continues_after_runtime_error) {
    Diagnostics diagnostics;
    std::string output = runCode("io.write(missing); io.write(\"ok\");", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
    APX_CHECK_EQ(output, std::string("ok"));
}

APX_TEST(renderer_text_and_echo) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(renderTemplate("<p><apex3= 40 + 2 ></p>", diagnostics),
                 std::string("<p>42</p>"));
}

APX_TEST(renderer_write_and_text_are_interleaved) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(renderTemplate("a<apex3>io.write(\"b\");</apex3>c", diagnostics),
                 std::string("abc"));
}

APX_TEST(renderer_state_shared_across_blocks) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(renderTemplate("<apex3>let n = 1;</apex3><apex3= n + 1 >", diagnostics),
                 std::string("2"));
}

APX_TEST(renderer_class_survives_across_blocks) {
    Diagnostics diagnostics;
    std::string text =
        "<apex3>"
        "class User { fn __construct(n) { this.n = n; } fn get() { return this.n; } } "
        "let u = new User(\"Ali\");"
        "</apex3><span><apex3= u.get() ></span>";
    APX_CHECK_EQ(renderTemplate(text, diagnostics), std::string("<span>Ali</span>"));
}

APX_TEST(renderer_strips_server_source) {
    Diagnostics diagnostics;
    std::string output = renderTemplate(
        "<h1><apex3>let secret = \"xyz\";</apex3>Hi</h1>", diagnostics);
    APX_CHECK_EQ(output, std::string("<h1>Hi</h1>"));
}

APX_TEST(interp_closure_captures_enclosing_env) {
    Diagnostics diagnostics;
    std::string code =
        "fn makeN() { let n = 7; fn get() { return n; } return get; } "
        "io.write(makeN()());";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("7"));
}

APX_TEST(interp_import_defines_function) {
    Diagnostics diagnostics;
    ImportResolver resolver = [](const std::string& path, std::string& content,
                                 std::string& resolved, std::string& msg) -> bool {
        if (path == "greeter.apx3") {
            content = "<apex3>fn greet(n) { return \"Merhaba \" + n; }</apex3>";
            resolved = "test:greeter.apx3";
            return true;
        }
        msg = "module not found: '" + path + "'";
        return false;
    };
    std::string code = "import \"greeter.apx3\"; io.write(greet(\"Ali\"));";
    APX_CHECK_EQ(runCode(code, diagnostics, resolver),
                 std::string("Merhaba Ali"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(interp_import_defines_class) {
    Diagnostics diagnostics;
    ImportResolver resolver = [](const std::string& path, std::string& content,
                                 std::string& resolved, std::string& msg) -> bool {
        if (path == "user") {
            content =
                "<apex3>class User { fn __construct(n) { this.n = n; } "
                "fn get() { return this.n; } }</apex3>";
            resolved = "test:user.apx3";
            return true;
        }
        msg = "module not found: '" + path + "'";
        return false;
    };
    std::string code = "import \"user\"; io.write(new User(\"Ali\").get());";
    APX_CHECK_EQ(runCode(code, diagnostics, resolver), std::string("Ali"));
}

APX_TEST(interp_import_runs_once) {
    Diagnostics diagnostics;
    ImportResolver resolver = [](const std::string& path, std::string& content,
                                 std::string& resolved, std::string&) -> bool {
        content = "<apex3>io.write(\"!\");</apex3>";
        resolved = "test:" + path;
        return true;
    };
    std::string code = "import \"once.apx3\"; import \"once.apx3\";";
    APX_CHECK_EQ(runCode(code, diagnostics, resolver), std::string("!"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(interp_import_missing_module_reports_error_but_continues) {
    Diagnostics diagnostics;
    ImportResolver resolver = [](const std::string&, std::string&,
                                 std::string&, std::string& msg) -> bool {
        msg = "module not found: 'nope'";
        return false;
    };
    std::string code = "import \"nope\"; io.write(\"ok\");";
    APX_CHECK_EQ(runCode(code, diagnostics, resolver), std::string("ok"));
    APX_CHECK(diagnostics.hasErrors());
}

// --------------------------------------------------------------- session cookie

namespace {

// Renders `code` with the given config and returns the Set-Cookie header that
// was produced for the session cookie.
std::string renderSessionCookie(const std::string& code, const Config& config,
                                Diagnostics& diagnostics) {
    Source source("mem.apex3", code);
    std::ostringstream out;
    Renderer renderer(source, diagnostics, out, ImportResolver(), NULL,
                      Engine::Tree, &config);
    TemplateScanner scanner(source, diagnostics);
    renderer.render(scanner.scan());
    const std::vector<std::pair<std::string, std::string> >& headers =
        renderer.responseHeaders();
    for (std::size_t i = 0; i < headers.size(); ++i) {
        if (headers[i].first == "Set-Cookie") return headers[i].second;
    }
    return std::string();
}

std::string cookieValue(const std::string& setCookie) {
    std::string prefix = "apex3_session=";
    if (setCookie.compare(0, prefix.size(), prefix) != 0) return std::string();
    std::string value = setCookie.substr(prefix.size());
    std::size_t end = value.find(';');
    return value.substr(0, end == std::string::npos ? std::string::npos : end);
}

} // namespace

APX_TEST(interp_session_cookie_is_signed_when_secret_configured) {
    Diagnostics diagnostics;
    Config config = Config::defaults();
    config.session.secret = "top-secret";

    std::string cookie = renderSessionCookie(
        "<apex3 > sessions.set(\"user\", \"ali\"); </apex3>", config, diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK(!cookie.empty());
    APX_CHECK(cookie.find("HttpOnly") != std::string::npos);
    APX_CHECK(cookie.find("SameSite=Lax") != std::string::npos);

    std::string value = cookieValue(cookie);
    APX_CHECK(value.size() > 65);
    if (value.size() <= 65) return;
    APX_CHECK_EQ(value.substr(64, 1), std::string(".")); // <sig>.<payload>

    std::string payload;
    APX_CHECK(session::verifySessionCookie(value, "top-secret", payload));
    std::map<std::string, std::string> restored;
    session::deserializeSession(payload, restored);
    APX_CHECK_EQ(restored["user"], std::string("ali"));

    // Tampering with the payload invalidates the signature.
    std::string tampered = value.substr(0, 65) + "user=admin";
    APX_CHECK(!session::verifySessionCookie(tampered, "top-secret", payload));
}

APX_TEST(interp_session_cookie_unsigned_without_secret) {
    Diagnostics diagnostics;
    Config config = Config::defaults(); // no secret => development mode
    APX_CHECK(config.sessionSecret().empty());

    std::string cookie = renderSessionCookie(
        "<apex3 > sessions.set(\"k\", \"v\"); </apex3>", config, diagnostics);
    APX_CHECK(!cookie.empty());
    std::string value = cookieValue(cookie);
    APX_CHECK_EQ(value, std::string("k=v")); // legacy format, no signature
}

APX_TEST(interp_session_cookie_payload_is_header_safe) {
    Diagnostics diagnostics;
    Config config = Config::defaults();
    config.session.secret = "top-secret";

    // ';' / '=' / CR / LF inside a value used to split or smuggle headers.
    std::string cookie = renderSessionCookie(
        "<apex3 > sessions.set(\"note\", \"a; b=c\\r\\nSet-Cookie: x=1\");"
        " </apex3>",
        config, diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK(cookie.find('\r') == std::string::npos);
    APX_CHECK(cookie.find('\n') == std::string::npos);

    std::string payload;
    APX_CHECK(session::verifySessionCookie(cookieValue(cookie), "top-secret",
                                           payload));
    // The separator after the signature must be the only ';'-free part: the
    // value itself arrives intact after decoding.
    std::map<std::string, std::string> restored;
    session::deserializeSession(payload, restored);
    APX_CHECK_EQ(restored["note"],
                 std::string("a; b=c\r\nSet-Cookie: x=1"));
}
