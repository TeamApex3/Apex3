#ifndef APEX3_INTERP_INTERPRETER_H
#define APEX3_INTERP_INTERPRETER_H

#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common/Diagnostics.h"
#include "common/Source.h"
#include "common/SqliteConn.h"
#include "interp/Value.h"

namespace apex3 {

// Per-request data supplied by the HTTP server. When present it is exposed to
// templates as the `request` global plus the header()/query()/body() builtins.
struct RequestData {
    std::string method;
    std::string path;
    std::string query;
    std::string body;
    std::vector<std::pair<std::string, std::string> > headers;

    // Parsed from the Cookie header; populated by the engine constructor.
    std::map<std::string, std::string> cookies;

    // Session key-value store (per-request; reloaded from the session cookie
    // each request; flushed to the Set-Cookie header when modified).
    std::map<std::string, std::string> session;
    bool sessionDirty = false;
};

// Resolves an `import "..."` path to file content and a canonical path used to
// deduplicate imports. Returns false with a message when the module cannot be
// found; the interpreter turns that into a recoverable runtime error.
typedef std::function<bool(const std::string& importPath, std::string& content,
                           std::string& resolvedPath, std::string& message)>
    ImportResolver;

// Tree-walking evaluator for a single Apex session.
//
// The interpreter is built around the live-runtime philosophy: a runtime error
// never crashes the host. `executeStatement` / `evaluateToOutput` catch errors,
// report them through Diagnostics (with a source span) and return false so the
// caller can move on to the next statement or block.
class Interpreter {
public:
    Interpreter(const Source& source, Diagnostics& diagnostics, std::ostream& out,
                const ImportResolver& importResolver = ImportResolver(),
                const RequestData* request = NULL);

    bool executeStatement(const Stmt* stmt);
    bool evaluateToOutput(const Expr* expr);

    std::string stringify(const Value& value) const;

    // Response state collected via the status()/setHeader() builtins. The HTTP
    // server reads these after rendering.
    int responseStatus() const { return responseStatus_; }
    const std::vector<std::pair<std::string, std::string> >& responseHeaders() const {
        return responseHeaders_;
    }

    // Request access for builtins (always valid; empty outside a server run).
    bool hasRequest() const { return hasRequest_; }
    const RequestData& requestData() const { return request_; }
    RequestData& mutableRequestData() { return request_; }
    void setResponseStatus(int code) { responseStatus_ = code; }
    void setResponseHeader(const std::string& name, const std::string& value);
    // Appends a new header without replacing an existing one (Set-Cookie).
    void appendResponseHeader(const std::string& name, const std::string& value);

    // Used by Callable implementations.
    Value invokeUser(const UserFunction& fn, std::shared_ptr<Env> baseEnv,
                     std::vector<Value>& args, const Span& span);
    std::ostream& out() { return out_; }
    [[noreturn]] void runtimeError(const Span& span, const std::string& message);

    // sqlite namespace connection registry. Kept per-engine (not global) so the
    // tree interpreter and the VM hand out identical 1-based handle ids.
    // Helpers used by the sqlite builtins.
    long long sqliteOpen(const std::string& path, std::string& errorOut);
    SqliteConn* sqliteConn(long long handle);
    bool sqliteClose(long long handle);

private:
    void execute(const Stmt* stmt);
    void executeBlock(const std::vector<StmtPtr>& body, std::shared_ptr<Env> env);
    Value evaluate(const Expr* expr);

    Value evaluateBinary(const BinaryExpr& expr);
    Value evaluateUnary(const UnaryExpr& expr);
    Value evaluateGet(const GetExpr& expr);
    Value evaluateNew(const NewExpr& expr);
    Value callValue(const Value& callee, std::vector<Value>& args, const Span& span);

    Value arithmetic(const std::string& op, const Value& left, const Value& right,
                     const Span& span);
    void assignTarget(const Expr* target, const Value& value, const Span& span);
    Value indexGet(const Value& object, const Value& index, const Span& span);

    void executeImport(const ImportStmt* statement);
    void defineNative(const std::string& name, int arity, NativeFn fn);
    void installRequestGlobals();
    void installApex3Namespace();
    void installStringNamespace();
    void installArrayNamespace();
    void installMathNamespace();
    void installTimeNamespace();
    void installJsonNamespace();
    void installHttpNamespace();
    void installSqliteNamespace();
    void emitValue(const Value& value);

    const Source& source_;
    Diagnostics& diagnostics_;
    std::ostream& out_;
    ImportResolver importResolver_;
    std::shared_ptr<Env> globals_;
    std::shared_ptr<Env> env_;
    std::unordered_map<std::string, std::shared_ptr<Class>> classes_;
    std::vector<std::string> imported_;
    std::vector<std::vector<StmtPtr>> importedAsts_;

    bool hasRequest_ = false;
    RequestData request_;
    int responseStatus_ = 200;
    std::vector<std::pair<std::string, std::string> > responseHeaders_;
    std::shared_ptr<Class> requestClass_;
    std::vector<std::shared_ptr<SqliteConn> > sqliteConnections_;
};

} // namespace apex3

#endif // APEX3_INTERP_INTERPRETER_H
