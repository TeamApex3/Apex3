#include "test_framework.h"

#include <sstream>
#include <string>
#include <vector>

#include "common/Diagnostics.h"
#include "common/Source.h"
#include "interp/Interpreter.h"
#include "interp/Renderer.h"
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
    APX_CHECK_EQ(runCode("Write(1 + 2 * 3);", diagnostics), std::string("7"));
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
}

APX_TEST(interp_string_concat) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runCode("Write(\"n=\" + 5);", diagnostics), std::string("n=5"));
}

APX_TEST(interp_float_division) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runCode("Write(1 / 2);", diagnostics), std::string("0.5"));
    APX_CHECK_EQ(runCode("Write(6 / 3);", diagnostics), std::string("2"));
}

APX_TEST(interp_if_else) {
    Diagnostics diagnostics;
    std::string code =
        "let x = 10; if (x > 5) { Write(\"big\"); } else { Write(\"small\"); }";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("big"));
}

APX_TEST(interp_while_loop) {
    Diagnostics diagnostics;
    std::string code = "let i = 0; while (i < 3) { Write(i); i = i + 1; }";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("012"));
}

APX_TEST(interp_for_loop) {
    Diagnostics diagnostics;
    std::string code = "for (let i = 0; i < 3; i = i + 1) { Write(i); }";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("012"));
}

APX_TEST(interp_function_and_return) {
    Diagnostics diagnostics;
    std::string code = "fn add(a, b) { return a + b; } Write(add(2, 3));";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("5"));
}

APX_TEST(interp_recursion) {
    Diagnostics diagnostics;
    std::string code =
        "fn fib(n) { if (n < 2) { return n; } return fib(n - 1) + fib(n - 2); } "
        "Write(fib(7));";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("13"));
}

APX_TEST(interp_class_method) {
    Diagnostics diagnostics;
    std::string code =
        "class User { fn __construct(name) { this.name = name; } "
        "fn greet() { return \"Merhaba \" + this.name; } } "
        "let u = new User(\"Ali\"); Write(u.greet());";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("Merhaba Ali"));
}

APX_TEST(interp_inheritance) {
    Diagnostics diagnostics;
    std::string code =
        "class Animal { fn kind() { return \"animal\"; } } "
        "class Dog extends Animal { } Write(new Dog().kind());";
    APX_CHECK_EQ(runCode(code, diagnostics), std::string("animal"));
}

APX_TEST(interp_array_index_and_assign) {
    Diagnostics diagnostics;
    APX_CHECK_EQ(runCode("let a = [10, 20, 30]; Write(a[1]);", diagnostics),
                 std::string("20"));
    APX_CHECK_EQ(runCode("let a = [1, 2]; a[0] = 9; Write(a[0]);", diagnostics),
                 std::string("9"));
}

APX_TEST(interp_undefined_variable_reports_error) {
    Diagnostics diagnostics;
    std::string output = runCode("Write(missing);", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
    APX_CHECK_EQ(output, std::string(""));
}

APX_TEST(interp_division_by_zero_reports_error) {
    Diagnostics diagnostics;
    runCode("Write(1 / 0);", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(interp_continues_after_runtime_error) {
    Diagnostics diagnostics;
    std::string output = runCode("Write(missing); Write(\"ok\");", diagnostics);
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
    APX_CHECK_EQ(renderTemplate("a<apex3>Write(\"b\");</apex3>c", diagnostics),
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
        "Write(makeN()());";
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
    std::string code = "import \"greeter.apx3\"; Write(greet(\"Ali\"));";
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
    std::string code = "import \"user\"; Write(new User(\"Ali\").get());";
    APX_CHECK_EQ(runCode(code, diagnostics, resolver), std::string("Ali"));
}

APX_TEST(interp_import_runs_once) {
    Diagnostics diagnostics;
    ImportResolver resolver = [](const std::string& path, std::string& content,
                                 std::string& resolved, std::string&) -> bool {
        content = "<apex3>Write(\"!\");</apex3>";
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
    std::string code = "import \"nope\"; Write(\"ok\");";
    APX_CHECK_EQ(runCode(code, diagnostics, resolver), std::string("ok"));
    APX_CHECK(diagnostics.hasErrors());
}
