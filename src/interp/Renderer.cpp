#include "interp/Renderer.h"

#include <map>
#include <string>

#include "lexer/Lexer.h"
#include "parser/Parser.h"
#include "vm/Vm.h"

namespace apex3 {

Renderer::Renderer(const Source& source, Diagnostics& diagnostics,
                   std::ostream& out, const ImportResolver& importResolver,
                   const RequestData* request, Engine engine)
    : source_(source), diagnostics_(diagnostics),
      interpreter_(source, diagnostics, out, importResolver, request) {
    if (engine == Engine::Bytecode) {
        vm_.reset(new Vm(source, diagnostics, out, importResolver, request));
        useVm_ = true;
    }
}

Renderer::~Renderer() {}

int Renderer::responseStatus() const {
    return useVm_ ? vm_->responseStatus() : interpreter_.responseStatus();
}

const std::vector<std::pair<std::string, std::string> >&
Renderer::responseHeaders() const {
    return useVm_ ? vm_->responseHeaders() : interpreter_.responseHeaders();
}

bool Renderer::executeStatement(const Stmt* stmt) {
    return useVm_ ? vm_->executeStatement(stmt)
                  : interpreter_.executeStatement(stmt);
}

bool Renderer::evaluateToOutput(const Expr* expr) {
    return useVm_ ? vm_->evaluateToOutput(expr)
                  : interpreter_.evaluateToOutput(expr);
}

void Renderer::render(const std::vector<TemplateSegment>& segments) {
    for (std::size_t i = 0; i < segments.size(); ++i) {
        const TemplateSegment& segment = segments[i];

        if (segment.kind == SegmentKind::Text) {
            if (useVm_) vm_->out() << segment.content;
            else interpreter_.out() << segment.content;
            continue;
        }

        Lexer lexer(source_, segment.span, diagnostics_);
        std::vector<Token> tokens = lexer.tokenize();
        Parser parser(source_, diagnostics_, std::move(tokens));

        if (segment.kind == SegmentKind::Echo) {
            ExprPtr expr = parser.parseSingleExpression();
            if (expr) evaluateToOutput(expr.get());
        } else {
            std::vector<StmtPtr> statements = parser.parseProgram();
            for (std::size_t j = 0; j < statements.size(); ++j) {
                executeStatement(statements[j].get());
            }
            ownedBlocks_.push_back(std::move(statements));
        }
    }

    // Flush the session cookie if it was modified during rendering.
    if (useVm_) {
        if (vm_->mutableRequestData().sessionDirty) {
            std::string value;
            const std::map<std::string, std::string>& session =
                vm_->requestData().session;
            for (std::map<std::string, std::string>::const_iterator it =
                     session.begin();
                 it != session.end(); ++it) {
                if (!value.empty()) value += ';';
                value += it->first + '=' + it->second;
            }
            vm_->appendResponseHeader("Set-Cookie",
                                      "apex3_session=" + value + "; Path=/; HttpOnly");
        }
    } else {
        if (interpreter_.mutableRequestData().sessionDirty) {
            std::string value;
            const std::map<std::string, std::string>& session =
                interpreter_.requestData().session;
            for (std::map<std::string, std::string>::const_iterator it =
                     session.begin();
                 it != session.end(); ++it) {
                if (!value.empty()) value += ';';
                value += it->first + '=' + it->second;
            }
            interpreter_.appendResponseHeader(
                "Set-Cookie", "apex3_session=" + value + "; Path=/; HttpOnly");
        }
    }
}

} // namespace apex3
