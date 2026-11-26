#include "test_framework.h"

#include <sstream>
#include <string>
#include <vector>

#include "ast/Ast.h"
#include "common/Diagnostics.h"
#include "common/Source.h"
#include "lexer/Lexer.h"
#include "parser/Parser.h"

using namespace apex3;

namespace {

std::vector<StmtPtr> parseCode(const std::string& code, Diagnostics& diagnostics) {
    Source source("mem.apex3", code);
    Lexer lexer(source, Span(0, static_cast<int>(code.size())), diagnostics);
    std::vector<Token> tokens = lexer.tokenize();
    Parser parser(source, diagnostics, std::move(tokens));
    return parser.parseProgram();
}

std::string dump(const std::vector<StmtPtr>& program) {
    std::ostringstream out;
    for (std::size_t i = 0; i < program.size(); ++i) {
        if (i) out << "\n";
        program[i]->print(out);
    }
    return out.str();
}

} // namespace

APX_TEST(parser_let_with_precedence) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("let x = 1 + 2 * 3;", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program), std::string("(let x (+ 1 (* 2 3)))"));
}

APX_TEST(parser_logical_precedence) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("1 + 2 == 3 && 4 < 5;", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program), std::string("(&& (== (+ 1 2) 3) (< 4 5))"));
}

APX_TEST(parser_parentheses) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("(1 + 2) * 3;", diagnostics);
    APX_CHECK_EQ(dump(program), std::string("(* (+ 1 2) 3)"));
}

APX_TEST(parser_compound_assignment_desugars) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program =
        parseCode("x += 3; a[0] -= 1; c.n *= 2; y /= 4; z %= 5;", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program),
                 std::string("(= x (+ x 3))\n"
                             "(= (index a 0) (- (index a 0) 1))\n"
                             "(= (get c n) (* (get c n) 2))\n"
                             "(= y (/ y 4))\n"
                             "(= z (% z 5))"));
}

APX_TEST(parser_defer_statement) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program =
        parseCode("fn f() { defer io.write(\"x\"); }", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program), std::string("(fn f () (defer (call (get io write) \"x\")))"));

    Diagnostics invalid;
    parseCode("defer io.write(\"x\");", invalid);
    APX_CHECK(invalid.hasErrors());
    Diagnostics nonCall;
    parseCode("fn f() { defer 1; }", nonCall);
    APX_CHECK(nonCall.hasErrors());
}

APX_TEST(parser_compound_assignment_invalid_target) {
    Diagnostics diagnostics;
    parseCode("1 += 2;", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(parser_string_interpolation_desugars) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("let s = \"A${x}B\";", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program),
                 std::string("(let s (+ (+ \"A\" x) \"B\"))"));
}

APX_TEST(parser_right_associative_assignment) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("x = y = 5;", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program), std::string("(= x (= y 5))"));
}

APX_TEST(parser_call_and_member) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("io.write(user.greet(\"hi\"));", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program), std::string("(call (get io write) (call (get user greet) \"hi\"))"));
}

APX_TEST(parser_index_and_array) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("a[0] = [1, 2, 3];", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program), std::string("(= (index a 0) (array 1 2 3))"));
}

APX_TEST(parser_new_expression) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("let u = new User(\"Ali\");", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program), std::string("(let u (new User \"Ali\"))"));
}

APX_TEST(parser_function_declaration) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("fn add(a, b) { return a + b; }", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program), std::string("(fn add (a b) (return (+ a b)))"));
}

APX_TEST(parser_class_with_methods) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode(
        "class User extends Base { fn greet() { return this.name; } }", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program),
                 std::string("(class User extends Base "
                             "(method greet () (return (get this name))))"));
}

APX_TEST(parser_if_else) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program =
        parseCode("if (x > 1) { y(); } else { z(); }", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program),
                 std::string("(if (> x 1) (block (call y)) (block (call z)))"));
}

APX_TEST(parser_while) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("while (x < 10) x = x + 1;", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program), std::string("(while (< x 10) (= x (+ x 1)))"));
}

APX_TEST(parser_for_loop) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program =
        parseCode("for (let i = 0; i < 3; i = i + 1) { f(i); }", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program),
                 std::string("(for (let i 0) (< i 3) (= i (+ i 1)) (block (call f i)))"));
}

APX_TEST(parser_for_of_desugars_to_index_loop) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program =
        parseCode("for (let x of [1, 2]) { io.write(x); }", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    std::string dumped = dump(program);
    APX_CHECK(dumped.find("(let __forof_arr (array 1 2))") != std::string::npos);
    APX_CHECK(dumped.find("(let __forof_i 0)") != std::string::npos);
    APX_CHECK(dumped.find("(call len __forof_arr)") != std::string::npos);
    APX_CHECK(dumped.find("(= x (index __forof_arr __forof_i))") !=
              std::string::npos);
}

APX_TEST(parser_switch_desugars_to_if_chain) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode(
        "switch (n) { case 1: io.write(\"a\"); break; default: io.write(\"d\"); }",
        diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    std::string dumped = dump(program);
    APX_CHECK(dumped.find("(let __switch_v n)") != std::string::npos);
    APX_CHECK(dumped.find("(== __switch_v 1)") != std::string::npos);
    APX_CHECK(dumped.find("(break)") != std::string::npos);
}

APX_TEST(parser_unary) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("!a;", diagnostics);
    APX_CHECK_EQ(dump(program), std::string("(! a)"));
}

APX_TEST(parser_error_recovery_continues) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseCode("let = 5; let y = 2;", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
    APX_CHECK_EQ(program.size(), static_cast<std::size_t>(1));
    APX_CHECK_EQ(dump(program), std::string("(let y 2)"));
}

APX_TEST(parser_missing_semicolon_reports_error) {
    Diagnostics diagnostics;
    parseCode("let x = 1", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(parser_invalid_assignment_target) {
    Diagnostics diagnostics;
    parseCode("1 = 2;", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(parser_multiple_errors_reported) {
    Diagnostics diagnostics;
    parseCode("let = ;\nlet = ;", diagnostics);
    APX_CHECK(diagnostics.errorCount() >= static_cast<std::size_t>(2));
}

APX_TEST(parser_import_statement) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program =
        parseCode("import \"parts/nav.apx3\"; import \"@Apex3/demo\";", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(dump(program),
                 std::string("(import \"parts/nav.apx3\")\n(import \"@Apex3/demo\")"));
}

APX_TEST(parser_import_requires_string_literal) {
    Diagnostics diagnostics;
    parseCode("import nav;", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(parser_import_requires_semicolon) {
    Diagnostics diagnostics;
    parseCode("import \"nav.apx3\"", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}
