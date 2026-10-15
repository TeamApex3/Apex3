#ifndef APEX3_PARSER_TEMPLATE_PARSER_H
#define APEX3_PARSER_TEMPLATE_PARSER_H

#include <vector>

#include "ast/Ast.h"
#include "common/Diagnostics.h"
#include "common/Source.h"
#include "template/TemplateScanner.h"

namespace apex3 {

// Turns the server-side segments of a scanned template into a single AST
// program. `<apex3> ... </apex3>` blocks contribute their statements; `<apex3= >`
// blocks become EchoStmt nodes. Literal HTML is ignored here.
class TemplateParser {
public:
    TemplateParser(const Source& source, Diagnostics& diagnostics)
        : source_(source), diagnostics_(diagnostics) {}

    std::vector<StmtPtr> parse(const std::vector<TemplateSegment>& segments);

private:
    const Source& source_;
    Diagnostics& diagnostics_;
};

} // namespace apex3

#endif // APEX3_PARSER_TEMPLATE_PARSER_H
