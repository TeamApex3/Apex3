#ifndef APEX3_VM_VM_H
#define APEX3_VM_VM_H

#include <functional>
#include <iosfwd>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ast/Ast.h"
#include "common/Diagnostics.h"
#include "common/Source.h"
#include "common/SqliteConn.h"
#include "interp/Interpreter.h"

namespace apex3 {

struct VmObject;
struct FunctionObj;
struct ClosureObj;
class Vm;

enum Op : unsigned char {
    OP_CONST, OP_NIL, OP_TRUE, OP_FALSE, OP_POP, OP_DUP,
    OP_GET_LOCAL, OP_SET_LOCAL, OP_GET_UPVALUE, OP_SET_UPVALUE,
    OP_GET_GLOBAL, OP_SET_GLOBAL, OP_DEFINE_GLOBAL,
    OP_GET_PROP, OP_GET_PROP_OPT, OP_SET_PROP, OP_GET_INDEX, OP_SET_INDEX,
    OP_GET_CLASS,
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POWER,
    OP_NEGATE, OP_NOT, OP_TOBOOL, OP_BIT_NOT,
    OP_EQ, OP_NEQ, OP_STRICT_EQ, OP_STRICT_NEQ,
    OP_LT, OP_LE, OP_GT, OP_GE,
    OP_IN, OP_MATCH, OP_RANGE, OP_RANGE_EXCLUSIVE,
    OP_BIT_AND, OP_BIT_OR, OP_BIT_XOR, OP_SHIFT_LEFT, OP_SHIFT_RIGHT,
    OP_TYPEOF,
    OP_JUMP, OP_JUMP_IF_FALSE, OP_JUMP_IF_TRUE, OP_JUMP_IF_NIL,
    OP_CLOSURE, OP_CALL, OP_CALL_SPREAD, OP_NEW, OP_CLASS, OP_ARRAY,
    OP_ECHO, OP_IMPORT, OP_RETURN, OP_CLOSE_UPVALUE,
    OP_THROW, OP_PUSH_HANDLER, OP_POP_HANDLER, OP_DEFER
};

struct UpvalueDesc {
    unsigned char isLocal = 0;
    unsigned short index = 0;
};

struct VmValue {
    enum class Type { Nil, Bool, Int, Float, Obj };
    Type type = Type::Nil;
    bool boolean = false;
    long long integer = 0;
    double number = 0.0;
    VmObject* obj = nullptr;

    static VmValue makeNil() { return VmValue(); }
    static VmValue makeBool(bool b) {
        VmValue v; v.type = Type::Bool; v.boolean = b; return v;
    }
    static VmValue makeInt(long long i) {
        VmValue v; v.type = Type::Int; v.integer = i; return v;
    }
    static VmValue makeFloat(double d) {
        VmValue v; v.type = Type::Float; v.number = d; return v;
    }
    static VmValue makeObj(VmObject* o) {
        VmValue v; v.type = Type::Obj; v.obj = o; return v;
    }
    bool isObjKind(unsigned char kind) const;
};

struct VmObject {
    enum Kind : unsigned char {
        KString, KArray, KUpvalue, KNative, KFunction, KClosure, KClass,
        KInstance, KBound
    };
    unsigned char kind = 0;
    bool marked = false;
    explicit VmObject(unsigned char k) : kind(k) {}
    virtual ~VmObject() {}
};

struct StringObj : VmObject {
    std::string value;
    explicit StringObj(const std::string& s) : VmObject(KString), value(s) {}
};

struct ArrayObj : VmObject {
    std::vector<VmValue> items;
    bool pageData = false;
    ArrayObj() : VmObject(KArray) {}
};

struct UpvalueObj : VmObject {
    std::size_t stackIndex = 0;
    bool closed = false;
    VmValue closedValue;
    UpvalueObj() : VmObject(KUpvalue) {}
};

struct Chunk {
    std::vector<unsigned char> code;
    std::vector<Span> spans;
    std::vector<VmValue> constants;
    std::vector<std::string> strings;
    std::string name;
    int arity = 0;
    bool isMethod = false;
    std::vector<UpvalueDesc> upvalues;
};

struct FunctionObj : VmObject {
    std::string fname;
    int arity = 0;
    int minArgs = 0; // params without a default value
    bool isMethod = false;
    Chunk chunk;
    std::vector<UpvalueDesc> upvalues;
    FunctionObj() : VmObject(KFunction) { chunk.name = "function"; }
};

struct ClosureObj : VmObject {
    FunctionObj* fn = nullptr;
    std::vector<UpvalueObj*> upvalues;
    ClosureObj() : VmObject(KClosure) {}
};

struct ClassObj : VmObject {
    std::string name;
    ClassObj* super = nullptr;
    std::unordered_map<std::string, ClosureObj*> methods;
    ClassObj() : VmObject(KClass) {}
    ClosureObj* find(const std::string& method) const {
        std::unordered_map<std::string, ClosureObj*>::const_iterator it =
            methods.find(method);
        if (it != methods.end()) return it->second;
        if (super) return super->find(method);
        return nullptr;
    }
};

struct InstanceObj : VmObject {
    ClassObj* klass = nullptr;
    std::unordered_map<std::string, VmValue> fields;
    InstanceObj() : VmObject(KInstance) {}
};

struct BoundObj : VmObject {
    InstanceObj* instance = nullptr;
    ClosureObj* method = nullptr;
    BoundObj() : VmObject(KBound) {}
};

typedef std::function<VmValue(Vm&, VmValue* args, int argc, const Span& span)>
    VmNativeFn;

struct NativeObj : VmObject {
    std::string nname;
    int fixedArity = 0;
    VmNativeFn fn;
    NativeObj() : VmObject(KNative) {}
};

class Heap {
public:
    VmObject* add(VmObject* object);
    void mark(const VmValue& value);
    void markObject(VmObject* object);
    std::size_t sweep();
    void clear();
    std::size_t count() const { return objects_.size(); }

private:
    std::vector<VmObject*> objects_;
    std::vector<VmObject*> worklist_;
};

namespace vmutil {
inline bool isNumber(const VmValue& v) {
    return v.type == VmValue::Type::Int || v.type == VmValue::Type::Float;
}
inline double toDouble(const VmValue& v) {
    return v.type == VmValue::Type::Int ? static_cast<double>(v.integer)
                                        : v.number;
}
bool isTruthy(const VmValue& v);
bool valuesEqual(const VmValue& a, const VmValue& b);
std::string lowerAscii(const std::string& value);
std::string queryLookup(const std::string& query, const std::string& key);
} // namespace vmutil

class Compiler {
public:
    Compiler(const Source& source, Diagnostics& diagnostics, Vm& vm);
    bool compileStatement(const Stmt* stmt, Chunk& out);
    bool compileExpression(const Expr* expr, Chunk& out);
    void setReportSource(const Source* source) { reportSource_ = source; }

private:
    struct Local {
        std::string name;
        int depth = 0;
        bool captured = false;
    };
    struct FnState {
        Chunk* chunk = nullptr;
        FnState* enclosing = nullptr;
        std::vector<Local> locals;
        std::vector<UpvalueDesc> upvalues;
        bool isMethod = false;
        bool isScript = false;
        int scopeDepth = 0;
        struct LoopCtx {
            std::size_t continueTarget;
            std::vector<std::size_t> breakJumps;
            std::vector<std::size_t> continueJumps;
        };
        std::vector<LoopCtx> loops;
        // Active `switch` contexts. A `break` belongs to the innermost switch
        // only when no loop was entered inside it; otherwise it belongs to the
        // loop. Saving the vector per switch also avoids cross-patching when
        // switches are nested.
        struct SwitchCtx {
            std::size_t loopDepth;
            std::vector<std::size_t> breakJumps;
        };
        std::vector<SwitchCtx> switches;
        // Immutable (`const`) bindings in this scope.
        std::unordered_set<std::string> consts;
    };

    void compile(const Stmt& stmt);
    void compile(const Expr& expr);
    void compileBinary(const BinaryExpr& e);
    void compileLogical(const BinaryExpr& e);
    void compileFunction(const std::string& name,
                         const std::vector<std::string>& params,
                         const std::vector<ExprPtr>& defaults,
                         const std::vector<StmtPtr>& body, const Span& span,
                         bool isMethod);
    void compileClass(const ClassStmt& s);

    void emit(unsigned char byte, const Span& span);
    void emitU16(unsigned int value, const Span& span);
    void emitU32(unsigned int value, const Span& span);
    std::size_t emitJump(unsigned char op, const Span& span);
    void patchJump(std::size_t jumpOperand);
    unsigned int addConstant(const VmValue& value);
    unsigned int addString(const std::string& value);

    void beginScope();
    void endScope(const Span& span);
    void declareLocal(const std::string& name, const Span& span);
    int resolveLocal(FnState* state, const std::string& name) const;
    int resolveUpvalue(FnState* state, const std::string& name);
    int addUpvalue(FnState* state, unsigned char isLocal, unsigned short index);
    bool defineVariable(const std::string& name, const Span& span);
    void error(const Span& span, const std::string& message);
    bool failed() const { return failed_; }

    const Source& source_;
    Diagnostics& diagnostics_;
    Vm& vm_;
    const Source* reportSource_ = nullptr;
    FnState* current_ = nullptr;
    Span currentSpan_;
    bool failed_ = false;
};

class Vm {
public:
    Vm(const Source& source, Diagnostics& diagnostics, std::ostream& out,
       const ImportResolver& importResolver = ImportResolver(),
       const RequestData* request = NULL, const Config* config = NULL);
    ~Vm();

    bool executeStatement(const Stmt* stmt);
    bool evaluateToOutput(const Expr* expr);

    std::string stringify(const VmValue& value) const;

    int responseStatus() const { return responseStatus_; }
    const std::vector<std::pair<std::string, std::string> >& responseHeaders() const {
        return responseHeaders_;
    }
    void setResponseStatus(int code) { responseStatus_ = code; }
    void setResponseHeader(const std::string& name, const std::string& value);
    void appendResponseHeader(const std::string& name, const std::string& value);

    bool hasRequest() const { return hasRequest_; }
    const RequestData& requestData() const { return request_; }
    RequestData& mutableRequestData() { return request_; }
    std::size_t errorCount() const { return diagnostics_.errorCount(); }

    std::ostream& out() { return out_; }

    template <class T, class... Args>
    T* alloc(Args&&... args) {
        if (compiling_) ++allocsSinceGc_;
        else if (++allocsSinceGc_ >= kGcThreshold) collectGarbage();
        T* object = new T(static_cast<Args&&>(args)...);
        heap_.add(object);
        if (compiling_) pins_.push_back(object);
        return object;
    }

    std::size_t collectGarbage();
    std::size_t heapObjectCount() const { return heap_.count(); }
    void pushRoot(VmValue* value) { tempRoots_.push_back(value); }
    void popRoot() { tempRoots_.pop_back(); }
    std::size_t pinMark() const { return pins_.size(); }
    void unpinTo(std::size_t mark) { pins_.resize(mark); }

    StringObj* newString(const std::string& text);
    ArrayObj* newArray();
    VmValue makeClosureValue(FunctionObj* fn);
    void defineGlobal(const std::string& name, const VmValue& value);
    const VmValue* findGlobal(const std::string& name) const;
    VmValue* findGlobal(const std::string& name);
    // Copies one namespace member under another (canonical) name. Returns
    // false when the source member does not exist.
    bool aliasNamespaceField(const VmValue& src, const std::string& from,
                             VmValue& dst, const std::string& to);
    VmValue makeNamespace(const std::string& name);
    void addNamespaceField(VmValue& ns, const std::string& name, int arity,
                           VmNativeFn fn);

    // Shared by OP_CALL and OP_CALL_SPREAD: invokes the callable at
    // `calleePos` with `argc` values already on the stack above it.
    void callCallable(const Span& span, std::size_t calleePos, int argc);

    [[noreturn]] void runtimeError(const Span& span, const std::string& message);
    [[noreturn]] void runtimeError(const Span& span, const char* code,
                                   const std::string& detail);

    void addNative(const std::string& name, int arity, VmNativeFn fn);

    // sqlite namespace connection registry (per-engine; identical 1-based
    // handles as the tree interpreter). Helpers used by the sqlite builtins.
    long long sqliteOpen(const std::string& path, std::string& errorOut);
    SqliteConn* sqliteConn(long long handle);
    bool sqliteClose(long long handle);

    // PDO-style `db` registry (shared with the sqlite namespace above).
    long long dbOpen(const DbOptions& options, std::string& errorOut);
    long long dbOpenNamed(const std::string& name, std::string& errorOut);
    DbConn* dbConn(long long handle);
    bool dbClose(long long handle);

    // Session configuration used by the Renderer when it flushes the cookie.
    const SessionSettings& sessionSettings() const { return sessionSettings_; }
    const std::string& sessionSecret() const { return sessionSecret_; }
    const Config& config() const { return config_; }

    // Public output for console.log etc. (Stdlib.cpp calls this from outside
    // the class; emitValue is private).
    void print(const VmValue& value);

    // Calls a script callback from a native timer. Used by the event loop.
    VmValue callExternal(const VmValue& callee,
                         const std::vector<VmValue>& args);

    // Engine-scoped `ws.on("message", fn)` registry. Kept per engine because
    // engines are request-scoped; a process-global list would leave dangling
    // callbacks once the request that registered them returns.
    std::vector<VmValue> wsMessageCallbacks_;

    // Error hooks let native functions (currently db.transaction) roll back
    // state when a script error unwinds through the VM, even when an outer
    // `try/catch` converts the error into a value.
    void pushErrorHook(std::function<void()> fn);
    void popErrorHook();
    void runErrorHooks(int handlerFrameCount);

    struct TimerEntry {
        int id = 0;
        long long due = 0;
        int period = 0; // 0 = one-shot
        VmValue callback;
    };
    int addTimer(const VmValue& callback, long long delayMs, int periodMs);
    bool cancelTimer(int id);
    // Runs due callbacks. Returns true when at least one callback ran.
    bool runDueTimers();
    bool hasTimers() const;
    // [id, periodMs] snapshot for cron.list()/cron.status(); period 0 is a
    // one-shot timer. Callbacks stay engine-owned and are never exposed.
    std::vector<std::pair<int, int> > timerSnapshot() const;

private:
    friend class Compiler;

    // A deferred call: callee and arguments are captured at the `defer`
    // statement (Go-style argument snapshot) and invoked LIFO on frame exit.
    struct DeferredCall {
        VmValue callee;
        std::vector<VmValue> args;
    };

    struct Frame {
        ClosureObj* closure = nullptr;
        Chunk* chunk = nullptr;
        std::size_t ip = 0;
        std::size_t base = 0;
        std::size_t calleePos = 0;
        InstanceObj* newInstance = nullptr;
        std::vector<DeferredCall> defers;
    };

    struct Handler {
        std::size_t catchIp = 0;
        std::size_t stackSize = 0;
        std::size_t frameCount = 0;
        Chunk* chunk = nullptr;
    };

    void installCoreNatives();
    void installRequestGlobals();

    bool runChunk(Chunk& chunk);
    void runStatementChunk(Chunk& chunk);
    VmValue run();
    // Runs deferred calls for frames [firstFrame, frames_.size()) LIFO.
    // When suppressErrors is true (error unwinding) errors from deferred calls
    // are ignored so the original error stays in control.
    void runFrameDefers(std::size_t firstFrame, bool suppressErrors);

    unsigned char readByte(Frame& frame);
    unsigned int readU16(Frame& frame);
    unsigned int readU32(Frame& frame);
    Span spanAt(const Frame& frame, std::size_t start) const;

    void push(const VmValue& value);
    VmValue pop();
    VmValue peek(int distance) const;

    UpvalueObj* captureUpvalue(std::size_t stackIndex);
    void closeUpvalues(std::size_t fromIndex);

    void defineNative(const std::string& name, int arity, VmNativeFn fn);
    void executeImport(const std::string& path, const Span& span);
    void markRoots();
    void resetAfterError(std::size_t stackSize, std::size_t frameCount);
    void emitValue(const VmValue& value);

    const Source& source_;
    Diagnostics& diagnostics_;
    std::ostream& out_;
    ImportResolver importResolver_;

    Heap heap_;
    std::size_t allocsSinceGc_ = 0;
    static const std::size_t kGcThreshold = 1024;
    bool compiling_ = false;
    std::vector<VmObject*> pins_;
    std::vector<VmValue*> tempRoots_;
    std::vector<Chunk*> chunkRoots_;
    std::vector<UpvalueObj*> openUpvalues_;

    std::vector<VmValue> stack_;
    std::vector<Frame> frames_;
    std::vector<Handler> handlers_;
    struct ErrorHook {
        std::size_t frameBase = 0;
        std::function<void()> fn;
    };
    std::vector<ErrorHook> errorHooks_;
    std::unordered_map<std::string, VmValue> globals_;
    std::unordered_map<std::string, ClassObj*> classes_;
    // Immutable (`const`) bindings, tracked globally so they survive across
    // per-statement compilations.
    std::unordered_set<std::string> consts_;

    bool isConst(const std::string& name) const {
        return consts_.count(name) != 0;
    }
    void markConst(const std::string& name) { consts_.insert(name); }

    std::vector<std::string> imported_;
    std::vector<std::string> importedPaths_;

    bool hasRequest_ = false;
    RequestData request_;

    std::vector<TimerEntry> timers_;
    int nextTimerId_ = 1;
    int responseStatus_ = 200;
    std::vector<std::pair<std::string, std::string> > responseHeaders_;
    std::vector<std::shared_ptr<DbConn> > dbConnections_;
    // Parallel to dbConnections_: non-empty when the connection was checked
    // out of the named-connection pool and must be returned on db.close().
    std::vector<std::string> dbConnPoolKeys_;

    Config config_;
    SessionSettings sessionSettings_;
    std::string sessionSecret_;

    Compiler* compiler_ = nullptr;
};

void registerStdlib(Vm& vm);

} // namespace apex3

#endif // APEX3_VM_VM_H
