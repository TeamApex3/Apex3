#include "test_framework.h"

#include <sstream>
#include <string>
#include <vector>

#include "ast/Ast.h"
#include "common/Diagnostics.h"
#include "common/Source.h"
#include "parser/TemplateParser.h"
#include "template/TemplateScanner.h"

using namespace apex3;

namespace {

std::vector<StmtPtr> parseTemplate(const std::string& text, Diagnostics& diagnostics) {
    Source source("mem.apex3", text);
    TemplateScanner scanner(source, diagnostics);
    std::vector<TemplateSegment> segments = scanner.scan();
    TemplateParser parser(source, diagnostics);
    return parser.parse(segments);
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

APX_TEST(template_parser_code_and_echo) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseTemplate(
        "<h1>Hi</h1><apex3>let x = 1;</apex3><p><apex3= x + 1 ></p>", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(program.size(), static_cast<std::size_t>(2));
    APX_CHECK_EQ(dump(program), std::string("(let x 1)\n(echo (+ x 1))"));
}

APX_TEST(template_parser_multiple_blocks) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseTemplate(
        "<apex3>let a = 1;</apex3><apex3= a ><apex3>io.write(a);</apex3>", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(program.size(), static_cast<std::size_t>(3));
    APX_CHECK_EQ(dump(program),
                 std::string("(let a 1)\n(echo a)\n(call (get io write) a)"));
}

APX_TEST(template_parser_reports_code_syntax_error) {
    Diagnostics diagnostics;
    parseTemplate("<apex3>let = 1;</apex3>", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(template_parser_text_only_is_empty_program) {
    Diagnostics diagnostics;
    std::vector<StmtPtr> program = parseTemplate("<p>plain</p>", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(program.size(), static_cast<std::size_t>(0));
}
