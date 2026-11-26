#include "interp/Renderer.h"

#include <map>
#include <string>

#include "interp/Session.h"
#include "lexer/Lexer.h"
#include "parser/Parser.h"
#include "vm/Vm.h"

namespace apex3 {

Renderer::Renderer(const Source& source, Diagnostics& diagnostics,
                   std::ostream& out, const ImportResolver& importResolver,
                   const RequestData* request, Engine engine,
                   const Config* config)
    : source_(source), diagnostics_(diagnostics),
      interpreter_(source, diagnostics, out, importResolver, request, config) {
    if (engine == Engine::Bytecode) {
        vm_.reset(new Vm(source, diagnostics, out, importResolver, request, config));
        useVm_ = true;
    }
}

Renderer::~Renderer() {}

void Renderer::runTimers() {
    for (int pass = 0; pass < 100; ++pass) {
        bool ran = useVm_ && vm_ ? vm_->runDueTimers() : interpreter_.runDueTimers();
        if (!ran) break;
    }
}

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

    // Flush the session cookie if it was modified during rendering. The value
    // is signed with the configured secret so a visitor can never forge session
    // contents, and it is percent-encoded so ';' / CR / LF inside a value can
    // never break the header.
    if (useVm_) {
        if (vm_->mutableRequestData().sessionDirty) {
            const SessionSettings& settings = vm_->sessionSettings();
            std::string payload = session::serializeSession(
                vm_->requestData().session);
            std::string value =
                session::signSessionPayload(payload, vm_->sessionSecret());
            vm_->appendResponseHeader(
                "Set-Cookie",
                session::buildSetCookie(
                    session::cookieName(settings), value, settings.maxAge,
                    settings));
        }
    } else {
        if (interpreter_.mutableRequestData().sessionDirty) {
            const SessionSettings& settings = interpreter_.sessionSettings();
            std::string payload = session::serializeSession(
                interpreter_.requestData().session);
            std::string value =
                session::signSessionPayload(payload, interpreter_.sessionSecret());
            interpreter_.appendResponseHeader(
                "Set-Cookie",
                session::buildSetCookie(
                    session::cookieName(settings), value, settings.maxAge,
                    settings));
        }
    }
}

} // namespace apex3
