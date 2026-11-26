#ifndef APEX3_INTERP_RENDERER_H
#define APEX3_INTERP_RENDERER_H

#include <iosfwd>
#include <memory>
#include <vector>

#include "common/Diagnostics.h"
#include "common/Source.h"
#include "interp/Interpreter.h"
#include "template/TemplateScanner.h"

namespace apex3 {

class Vm;

enum class Engine { Tree, Bytecode };

class Renderer {
public:
    Renderer(const Source& source, Diagnostics& diagnostics, std::ostream& out,
             const ImportResolver& importResolver = ImportResolver(),
             const RequestData* request = NULL,
             Engine engine = Engine::Tree, const Config* config = NULL);
    ~Renderer();

    void render(const std::vector<TemplateSegment>& segments);
    // Drains due timer callbacks after rendering (Node-like event loop tick).
    void runTimers();

    int responseStatus() const;
    const std::vector<std::pair<std::string, std::string> >& responseHeaders()
        const;

private:
    bool executeStatement(const Stmt* stmt);
    bool evaluateToOutput(const Expr* expr);

    const Source& source_;
    Diagnostics& diagnostics_;
    Interpreter interpreter_;
    std::unique_ptr<Vm> vm_;
    bool useVm_ = false;
    std::vector<std::vector<StmtPtr>> ownedBlocks_;
};

} // namespace apex3

#endif // APEX3_INTERP_RENDERER_H
