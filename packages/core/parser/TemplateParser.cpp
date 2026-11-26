#include "parser/TemplateParser.h"

#include <memory>

#include "lexer/Lexer.h"
#include "parser/Parser.h"

namespace apex3 {

std::vector<StmtPtr> TemplateParser::parse(
    const std::vector<TemplateSegment>& segments) {
    std::vector<StmtPtr> program;

    for (std::size_t i = 0; i < segments.size(); ++i) {
        const TemplateSegment& segment = segments[i];
        if (segment.kind == SegmentKind::Text) continue;

        Lexer lexer(source_, segment.span, diagnostics_);
        std::vector<Token> tokens = lexer.tokenize();

        Parser parser(source_, diagnostics_, std::move(tokens));

        if (segment.kind == SegmentKind::Echo) {
            ExprPtr expr = parser.parseSingleExpression();
            if (expr) {
                std::unique_ptr<EchoStmt> stmt(new EchoStmt());
                stmt->span = segment.span;
                stmt->expr = std::move(expr);
                program.push_back(std::move(stmt));
            }
        } else {
            std::vector<StmtPtr> statements = parser.parseProgram();
            for (std::size_t j = 0; j < statements.size(); ++j) {
                program.push_back(std::move(statements[j]));
            }
        }
    }

    return program;
}

} // namespace apex3
