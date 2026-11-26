#include "vm/Vm.h"

#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <exception>
#include <sstream>

#include "parser/TemplateParser.h"
#include "interp/Session.h"
#include "common/Db.h"
#include "common/Hmac.h"
#include "common/Platform.h"
#include "common/Proc.h"
#include "common/ErrorCodes.h"
#include "common/OperatorMath.h"
#include "common/Validation.h"
#include "server/ErrorPage.h"
#include "template/TemplateScanner.h"

namespace apex3 {

Vm::Vm(const Source& source, Diagnostics& diagnostics, std::ostream& out,
       const ImportResolver& importResolver, const RequestData* request,
       const Config* config)
    : source_(source), diagnostics_(diagnostics), out_(out),
      importResolver_(importResolver) {
    if (config) {
        config_ = *config;
    } else {
        config_ = Config::defaults();
    }
    sessionSettings_ = config_.session;
    sessionSecret_ = config_.sessionSecret();
    compiler_ = new Compiler(source_, diagnostics_, *this);
    installCoreNatives();
    registerStdlib(*this);
    if (request) {
        hasRequest_ = true;
        request_ = *request;
        // Parse cookies from the Cookie header (shared parser).
        for (std::size_t i = 0; i < request_.headers.size(); ++i) {
            if (vmutil::lowerAscii(request_.headers[i].first) == "cookie") {
                session::parseCookieHeader(request_.headers[i].second,
                                           request_.cookies);
            }
        }
        // Load the session from the cookie. With a signing secret configured
        // the payload must carry a valid HMAC, so a forged cookie is ignored.
        std::string cookie = session::cookieName(sessionSettings_);
        std::map<std::string, std::string>::const_iterator it =
            request_.cookies.find(cookie);
        if (it != request_.cookies.end()) {
            std::string payload;
            if (sessionSettings_.enabled &&
                session::verifySessionCookie(it->second, sessionSecret_,
                                             payload)) {
                session::deserializeSession(payload, request_.session);
                // Idle expiry: session is dropped after `idle` seconds of
                // inactivity (defaults to maxAge or 30 minutes).
                std::map<std::string, std::string>::iterator lit =
                    request_.session.find("_last_activity");
                if (lit != request_.session.end()) {
                    long long last = std::strtoll(lit->second.c_str(), NULL, 10);
                    long long now = static_cast<long long>(std::time(NULL));
                    long long idle = sessionSettings_.maxAge > 0
                                         ? sessionSettings_.maxAge
                                         : 1800;
                    if (last > 0 && (now - last) > idle) {
                        request_.session.clear();
                    } else {
                        request_.session["_last_activity"] =
                            std::to_string(now);
                        request_.sessionDirty = true;
                    }
                }
            }
        }
        installRequestGlobals();
    }
}

Vm::~Vm() {
    delete compiler_;
    compiler_ = nullptr;
    heap_.clear();
}

void Vm::runtimeError(const Span& span, const std::string& message) {
    RuntimeError error;
    error.span = span;
    error.message = message;
    throw error;
}

void Vm::runtimeError(const Span& span, const char* code,
                      const std::string& detail) {
    RuntimeError error;
    error.span = span;
    error.message = ErrorCodes::format(code, detail);
    throw error;
}

StringObj* Vm::newString(const std::string& text) {
    return alloc<StringObj>(text);
}

ArrayObj* Vm::newArray() { return alloc<ArrayObj>(); }

VmValue Vm::makeClosureValue(FunctionObj* fn) {
    ClosureObj* closure = alloc<ClosureObj>();
    closure->fn = fn;
    return VmValue::makeObj(closure);
}

void Vm::defineGlobal(const std::string& name, const VmValue& value) {
    globals_[name] = value;
}

const VmValue* Vm::findGlobal(const std::string& name) const {
    std::unordered_map<std::string, VmValue>::const_iterator it =
        globals_.find(name);
    return it == globals_.end() ? NULL : &it->second;
}

VmValue* Vm::findGlobal(const std::string& name) {
    std::unordered_map<std::string, VmValue>::iterator it = globals_.find(name);
    return it == globals_.end() ? NULL : &it->second;
}

bool Vm::aliasNamespaceField(const VmValue& src, const std::string& from,
                             VmValue& dst, const std::string& to) {
    if (!src.isObjKind(VmObject::KInstance) ||
        !dst.isObjKind(VmObject::KInstance)) return false;
    InstanceObj* source = static_cast<InstanceObj*>(src.obj);
    InstanceObj* target = static_cast<InstanceObj*>(dst.obj);
    std::unordered_map<std::string, VmValue>::const_iterator it =
        source->fields.find(from);
    if (it == source->fields.end()) return false;
    target->fields[to] = it->second;
    return true;
}

VmValue Vm::makeNamespace(const std::string& name) {
    ClassObj* klass = alloc<ClassObj>();
    klass->name = name;
    VmValue klassValue = VmValue::makeObj(klass);
    pushRoot(&klassValue);
    InstanceObj* instance = alloc<InstanceObj>();
    instance->klass = klass;
    popRoot();
    return VmValue::makeObj(instance);
}

void Vm::addNamespaceField(VmValue& ns, const std::string& name, int arity,
                           VmNativeFn fn) {
    InstanceObj* instance = static_cast<InstanceObj*>(ns.obj);
    NativeObj* native = alloc<NativeObj>();
    native->nname = name;
    native->fixedArity = arity;
    native->fn = fn;
    instance->fields[name] = VmValue::makeObj(native);
}

void Vm::setResponseHeader(const std::string& name, const std::string& value) {
    std::string wanted = vmutil::lowerAscii(name);
    for (std::size_t i = 0; i < responseHeaders_.size(); ++i) {
        if (vmutil::lowerAscii(responseHeaders_[i].first) == wanted) {
            responseHeaders_[i].second = value;
            return;
        }
    }
    responseHeaders_.push_back(std::make_pair(name, value));
}

void Vm::appendResponseHeader(const std::string& name, const std::string& value) {
    responseHeaders_.push_back(std::make_pair(name, value));
}

long long Vm::sqliteOpen(const std::string& path, std::string& errorOut) {
    DbOptions options;
    options.driver = "sqlite";
    options.path = path;
    return dbOpen(options, errorOut);
}

SqliteConn* Vm::sqliteConn(long long handle) {
    return dynamic_cast<SqliteConn*>(dbConn(handle));
}

bool Vm::sqliteClose(long long handle) {
    return dbClose(handle);
}

long long Vm::dbOpen(const DbOptions& options, std::string& errorOut) {
    std::unique_ptr<DbConn> conn = createDbConn(options.driver, errorOut);
    if (!conn) return 0;
    if (!conn->open(options, &errorOut)) {
        errorOut = maskDbSecret(errorOut, options.password);
        return 0;
    }
    dbConnections_.push_back(std::shared_ptr<DbConn>(conn.release()));
    // 1-based so handle 0 always means "invalid".
    return static_cast<long long>(dbConnections_.size());
}

long long Vm::dbOpenNamed(const std::string& name, std::string& errorOut) {
    const DatabaseConnection* connection = config_.findConnection(name);
    if (!connection) {
        std::string wanted = name.empty() ? config_.database.defaultName : name;
        errorOut = "connection '" + wanted +
                   "' is not defined in config.xml (<database><connection/>)";
        return 0;
    }
    DbOptions options;
    options.driver = connection->driver;
    options.path = connection->path;
    options.host = connection->host;
    options.port = connection->port;
    options.database = connection->database;
    options.user = connection->user;
    options.password = connection->password;
    options.charset = connection->charset;
    options.dsn = connection->dsn;
    options.odbcDriver = connection->odbcDriver;
    options.odbcDriverExplicit = !connection->odbcDriver.empty();
    options.connectTimeout = connection->connectTimeout;

    // Named connections are pooled: the physical connection outlives the
    // per-request engine that checked it out. Direct DSN opens (dbOpen) stay
    // fresh and are never pooled.
    DbPool::Settings poolSettings;
    poolSettings.enabled = config_.database.poolEnabled;
    poolSettings.maxIdle = config_.database.poolMaxIdle;
    poolSettings.idleTimeoutSeconds = config_.database.poolIdleTimeoutSeconds;
    poolSettings.healthCheck = config_.database.poolHealthCheck;
    DbPool::instance().configure(poolSettings);

    const std::string poolName =
        name.empty() ? config_.database.defaultName : name;
    const std::string key = dbPoolKey(poolName, options);
    std::shared_ptr<DbConn> conn = DbPool::instance().acquire(key);
    if (!conn) {
        std::unique_ptr<DbConn> fresh = createDbConn(options.driver, errorOut);
        if (!fresh) return 0;
        if (!fresh->open(options, &errorOut)) {
            errorOut = maskDbSecret(errorOut, options.password);
            return 0;
        }
        conn = std::shared_ptr<DbConn>(fresh.release());
        DbPool::instance().noteOpened();
    }
    dbConnections_.push_back(conn);
    dbConnPoolKeys_.push_back(key);
    // 1-based so handle 0 always means "invalid".
    return static_cast<long long>(dbConnections_.size());
}

DbConn* Vm::dbConn(long long handle) {
    if (handle < 1 || static_cast<std::size_t>(handle) > dbConnections_.size()) {
        return NULL;
    }
    DbConn* conn = dbConnections_[static_cast<std::size_t>(handle) - 1].get();
    return (conn && conn->isOpen()) ? conn : NULL;
}

bool Vm::dbClose(long long handle) {
    DbConn* conn = dbConn(handle);
    if (!conn) return false;
    const std::size_t index = static_cast<std::size_t>(handle) - 1;
    if (index < dbConnPoolKeys_.size() && !dbConnPoolKeys_[index].empty()) {
        DbPool::instance().release(dbConnPoolKeys_[index],
                                   dbConnections_[index]);
        // The physical connection may still be open inside the pool, so this
        // handle must stop resolving even though the shared_ptr is still alive.
        dbConnections_[index].reset();
        dbConnPoolKeys_[index].clear();
    } else {
        conn->close();
    }
    return true;
}

std::string Vm::stringify(const VmValue& value) const {
    switch (value.type) {
    case VmValue::Type::Nil: return "";
    case VmValue::Type::Bool: return value.boolean ? "true" : "false";
    case VmValue::Type::Int: return std::to_string(value.integer);
    case VmValue::Type::Float: {
        std::ostringstream stream;
        stream << value.number;
        return stream.str();
    }
    case VmValue::Type::Obj:
        switch (value.obj->kind) {
        case VmObject::KString: return static_cast<StringObj*>(value.obj)->value;
        case VmObject::KArray: return "Array";
        case VmObject::KNative:
            return "<fn " + static_cast<NativeObj*>(value.obj)->nname + ">";
        case VmObject::KFunction:
            return "<fn " + static_cast<FunctionObj*>(value.obj)->fname + ">";
        case VmObject::KClosure:
            return "<fn " + static_cast<ClosureObj*>(value.obj)->fn->fname + ">";
        case VmObject::KBound:
            return "<fn " +
                   static_cast<BoundObj*>(value.obj)->method->fn->fname + ">";
        case VmObject::KInstance:
            return static_cast<InstanceObj*>(value.obj)->klass->name +
                   " object";
        case VmObject::KClass:
            return static_cast<ClassObj*>(value.obj)->name;
        default:
            return "";
        }
    }
    return "";
}

void Vm::emitValue(const VmValue& value) {
    if (value.isObjKind(VmObject::KArray) &&
        static_cast<ArrayObj*>(value.obj)->pageData) {
        const ArrayObj* array = static_cast<ArrayObj*>(value.obj);
        std::vector<server::InfoRow> rows;
        for (std::size_t i = 0; i < array->items.size(); ++i) {
            const VmValue& pair = array->items[i];
            if (pair.isObjKind(VmObject::KArray)) {
                const ArrayObj* pairArray = static_cast<ArrayObj*>(pair.obj);
                if (pairArray->items.size() >= 2) {
                    server::InfoRow row;
                    row.key = stringify(pairArray->items[0]);
                    row.value = stringify(pairArray->items[1]);
                    rows.push_back(row);
                }
            }
        }
        out_ << server::renderInfoPage(rows);
        return;
    }
    out_ << stringify(value);
}

void Vm::push(const VmValue& value) { stack_.push_back(value); }

VmValue Vm::pop() {
    VmValue value = stack_.back();
    stack_.pop_back();
    return value;
}

VmValue Vm::peek(int distance) const {
    return stack_[stack_.size() - 1 - static_cast<std::size_t>(distance)];
}

unsigned char Vm::readByte(Frame& frame) { return frame.chunk->code[frame.ip++]; }

unsigned int Vm::readU16(Frame& frame) {
    unsigned int low = readByte(frame);
    unsigned int high = readByte(frame);
    return low | (high << 8);
}

unsigned int Vm::readU32(Frame& frame) {
    unsigned int b0 = readByte(frame);
    unsigned int b1 = readByte(frame);
    unsigned int b2 = readByte(frame);
    unsigned int b3 = readByte(frame);
    return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
}

Span Vm::spanAt(const Frame& frame, std::size_t start) const {
    if (start < frame.chunk->spans.size()) return frame.chunk->spans[start];
    return Span();
}

UpvalueObj* Vm::captureUpvalue(std::size_t stackIndex) {
    for (std::size_t i = 0; i < openUpvalues_.size(); ++i) {
        if (!openUpvalues_[i]->closed &&
            openUpvalues_[i]->stackIndex == stackIndex) {
            return openUpvalues_[i];
        }
    }
    UpvalueObj* upvalue = alloc<UpvalueObj>();
    upvalue->stackIndex = stackIndex;
    upvalue->closed = false;
    openUpvalues_.push_back(upvalue);
    return upvalue;
}

void Vm::closeUpvalues(std::size_t fromIndex) {
    for (std::size_t i = openUpvalues_.size(); i-- > 0;) {
        UpvalueObj* upvalue = openUpvalues_[i];
        if (upvalue->stackIndex >= fromIndex && !upvalue->closed) {
            if (upvalue->stackIndex < stack_.size()) {
                upvalue->closedValue = stack_[upvalue->stackIndex];
            }
            upvalue->closed = true;
            openUpvalues_.erase(openUpvalues_.begin() +
                                static_cast<std::ptrdiff_t>(i));
        }
    }
}

void Vm::markRoots() {
    for (std::size_t i = 0; i < stack_.size(); ++i) heap_.mark(stack_[i]);
    for (std::unordered_map<std::string, VmValue>::iterator it = globals_.begin();
         it != globals_.end(); ++it) {
        heap_.mark(it->second);
    }
    for (std::unordered_map<std::string, ClassObj*>::iterator it = classes_.begin();
         it != classes_.end(); ++it) {
        heap_.markObject(it->second);
    }
    for (std::size_t i = 0; i < frames_.size(); ++i) {
        heap_.markObject(frames_[i].closure);
        heap_.markObject(frames_[i].newInstance);
        for (std::size_t j = 0; j < frames_[i].defers.size(); ++j) {
            heap_.mark(frames_[i].defers[j].callee);
            for (std::size_t k = 0; k < frames_[i].defers[j].args.size(); ++k)
                heap_.mark(frames_[i].defers[j].args[k]);
        }
    }
    for (std::size_t i = 0; i < chunkRoots_.size(); ++i) {
        Chunk* chunk = chunkRoots_[i];
        for (std::size_t j = 0; j < chunk->constants.size(); ++j) {
            heap_.mark(chunk->constants[j]);
        }
    }
    for (std::size_t i = 0; i < pins_.size(); ++i) heap_.markObject(pins_[i]);
    for (std::size_t i = 0; i < timers_.size(); ++i)
        heap_.mark(timers_[i].callback);
    for (std::size_t i = 0; i < wsMessageCallbacks_.size(); ++i)
        heap_.mark(wsMessageCallbacks_[i]);
    for (std::size_t i = 0; i < tempRoots_.size(); ++i) heap_.mark(*tempRoots_[i]);
    for (std::size_t i = 0; i < openUpvalues_.size(); ++i) {
        heap_.markObject(openUpvalues_[i]);
        if (!openUpvalues_[i]->closed &&
            openUpvalues_[i]->stackIndex < stack_.size()) {
            heap_.mark(stack_[openUpvalues_[i]->stackIndex]);
        }
    }
}

std::size_t Vm::collectGarbage() {
    markRoots();
    std::size_t freed = heap_.sweep();
    allocsSinceGc_ = 0;
    return freed;
}

void Vm::resetAfterError(std::size_t stackSize, std::size_t frameCount) {
    closeUpvalues(stackSize);
    frames_.resize(frameCount);
    stack_.resize(stackSize);
}

bool Vm::executeStatement(const Stmt* stmt) {
    Chunk chunk;
    std::size_t pinMark = pins_.size();
    compiling_ = true;
    bool ok = compiler_->compileStatement(stmt, chunk);
    compiling_ = false;
    chunkRoots_.push_back(&chunk);
    pins_.resize(pinMark);
    if (!ok) {
        chunkRoots_.pop_back();
        return false;
    }

    std::size_t entryStack = stack_.size();
    std::size_t entryFrames = frames_.size();
    bool success = true;
    try {
        runStatementChunk(chunk);
    } catch (RuntimeError& error) {
        diagnostics_.report(Severity::Error, source_, error.span, error.message);
        resetAfterError(entryStack, entryFrames);
        success = false;
    } catch (...) {
        resetAfterError(entryStack, entryFrames);
        chunkRoots_.pop_back();
        throw;
    }
    chunkRoots_.pop_back();
    return success;
}

bool Vm::evaluateToOutput(const Expr* expr) {
    Chunk chunk;
    std::size_t pinMark = pins_.size();
    compiling_ = true;
    bool ok = compiler_->compileExpression(expr, chunk);
    compiling_ = false;
    chunkRoots_.push_back(&chunk);
    pins_.resize(pinMark);
    if (!ok) {
        chunkRoots_.pop_back();
        return false;
    }

    std::size_t entryStack = stack_.size();
    std::size_t entryFrames = frames_.size();
    bool success = true;
    try {
        runStatementChunk(chunk);
        VmValue value = stack_.empty() ? VmValue::makeNil() : pop();
        if (value.isObjKind(VmObject::KArray) &&
            static_cast<ArrayObj*>(value.obj)->pageData) {
            emitValue(value);
        } else {
            out_ << server::htmlEscape(stringify(value));
        }
    } catch (RuntimeError& error) {
        diagnostics_.report(Severity::Error, source_, error.span, error.message);
        resetAfterError(entryStack, entryFrames);
        success = false;
    } catch (...) {
        resetAfterError(entryStack, entryFrames);
        chunkRoots_.pop_back();
        throw;
    }
    chunkRoots_.pop_back();
    return success;
}

void Vm::runStatementChunk(Chunk& chunk) {
    Frame frame;
    frame.closure = nullptr;
    frame.chunk = &chunk;
    frame.ip = 0;
    frame.base = stack_.size();
    frame.calleePos = stack_.size();
    std::size_t base = frame.base;
    frames_.push_back(frame);
    run();
    if (stack_.size() > base) stack_.resize(base);
}

void Vm::executeImport(const std::string& path, const Span& span) {
    for (std::size_t i = 0; i < imported_.size(); ++i) {
        if (imported_[i] == path) return;
    }
    if (!importResolver_) {
        runtimeError(span, "import resolver saglanmadi");
    }

    std::string content;
    std::string resolvedPath;
    std::string message;
    if (!importResolver_(path, content, resolvedPath, message)) {
        runtimeError(span, message);
    }

    Source modSource(resolvedPath.empty() ? path : resolvedPath, content);
    TemplateScanner scanner(modSource, diagnostics_);
    std::vector<TemplateSegment> segments = scanner.scan();

    bool hasServerSide = false;
    for (std::size_t s = 0; s < segments.size(); ++s) {
        if (segments[s].kind != SegmentKind::Text) hasServerSide = true;
    }
    if (!hasServerSide) {
        TemplateSegment whole;
        whole.kind = SegmentKind::Code;
        whole.span = Span(0, static_cast<int>(content.size()));
        segments.clear();
        segments.push_back(whole);
    }

    if (diagnostics_.hasErrors()) return;

    TemplateParser tparser(modSource, diagnostics_);
    std::vector<StmtPtr> modProgram = tparser.parse(segments);
    if (diagnostics_.hasErrors()) return;

    imported_.push_back(path);
    importedPaths_.push_back(resolvedPath);

    compiler_->setReportSource(&modSource);
    for (std::size_t i = 0; i < modProgram.size(); ++i) {
        Chunk chunk;
        std::size_t pinMark = pins_.size();
        compiling_ = true;
        bool ok = compiler_->compileStatement(modProgram[i].get(), chunk);
        compiling_ = false;
        chunkRoots_.push_back(&chunk);
        pins_.resize(pinMark);
        if (!ok) {
            chunkRoots_.pop_back();
            break;
        }
        std::size_t entryStack = stack_.size();
        std::size_t entryFrames = frames_.size();
        try {
            runStatementChunk(chunk);
        } catch (RuntimeError& error) {
            diagnostics_.report(Severity::Error, modSource, error.span,
                                error.message);
            resetAfterError(entryStack, entryFrames);
            chunkRoots_.pop_back();
            break;
        } catch (...) {
            chunkRoots_.pop_back();
            compiler_->setReportSource(&source_);
            throw;
        }
        chunkRoots_.pop_back();
    }
    compiler_->setReportSource(&source_);
}

void Vm::installRequestGlobals() {
    ClassObj* klass = alloc<ClassObj>();
    klass->name = "Request";
    VmValue klassValue = VmValue::makeObj(klass);
    pushRoot(&klassValue);

    InstanceObj* instance = alloc<InstanceObj>();
    instance->klass = klass;
    VmValue instanceValue = VmValue::makeObj(instance);
    popRoot();
    globals_["request"] = instanceValue;

    instance->fields["method"] = VmValue::makeObj(newString(request_.method));
    instance->fields["path"] = VmValue::makeObj(newString(request_.path));
    instance->fields["query"] = VmValue::makeObj(newString(request_.query));
    instance->fields["body"] = VmValue::makeObj(newString(request_.body));

    ArrayObj* headers = alloc<ArrayObj>();
    instance->fields["headers"] = VmValue::makeObj(headers);
    for (std::size_t i = 0; i < request_.headers.size(); ++i) {
        headers->items.push_back(VmValue::makeObj(newString(
            request_.headers[i].first + ": " + request_.headers[i].second)));
    }
}

void Vm::installCoreNatives() {
    defineNative("Write", 1, [](Vm& vm, VmValue* args, int, const Span&) {
        vm.emitValue(args[0]);
        return VmValue::makeNil();
    });
    defineNative("esc", 1, [](Vm& vm, VmValue* args, int, const Span&) {
        return VmValue::makeObj(
            vm.newString(server::htmlEscape(vm.stringify(args[0]))));
    });
    defineNative("str", 1, [](Vm& vm, VmValue* args, int, const Span&) {
        return VmValue::makeObj(vm.newString(vm.stringify(args[0])));
    });
    defineNative("len", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (args[0].isObjKind(VmObject::KArray)) {
            return VmValue::makeInt(
                static_cast<long long>(static_cast<ArrayObj*>(args[0].obj)->items.size()));
        }
        if (args[0].isObjKind(VmObject::KString)) {
            return VmValue::makeInt(
                static_cast<long long>(static_cast<StringObj*>(args[0].obj)->value.size()));
        }
        vm.runtimeError(span, "len() expects an array or a string");
        return VmValue::makeNil();
    });
    defineNative("int", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        const VmValue& v = args[0];
        if (v.type == VmValue::Type::Int) return v;
        if (v.type == VmValue::Type::Float) {
            return VmValue::makeInt(static_cast<long long>(v.number));
        }
        if (v.type == VmValue::Type::Bool) {
            return VmValue::makeInt(v.boolean ? 1 : 0);
        }
        if (v.isObjKind(VmObject::KString)) {
            return VmValue::makeInt(std::strtoll(
                static_cast<StringObj*>(v.obj)->value.c_str(), NULL, 10));
        }
        vm.runtimeError(span, "int() cannot convert this value");
        return VmValue::makeNil();
    });
    defineNative("now", 0, [](Vm& vm, VmValue*, int, const Span&) {
        std::time_t t = std::time(NULL);
        std::tm* local = std::localtime(&t);
        char buffer[32];
        buffer[0] = '\0';
        if (local) {
            std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", local);
        }
        return VmValue::makeObj(vm.newString(buffer));
    });

    defineNative("header", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "header() expects a string");
        }
        std::string wanted =
            vmutil::lowerAscii(static_cast<StringObj*>(args[0].obj)->value);
        const RequestData& req = vm.requestData();
        for (std::size_t i = 0; i < req.headers.size(); ++i) {
            if (vmutil::lowerAscii(req.headers[i].first) == wanted) {
                return VmValue::makeObj(vm.newString(req.headers[i].second));
            }
        }
        return VmValue::makeObj(vm.newString(std::string()));
    });
    defineNative("query", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "query() expects a string");
        }
        return VmValue::makeObj(vm.newString(vmutil::queryLookup(
            vm.requestData().query,
            static_cast<StringObj*>(args[0].obj)->value)));
    });
    defineNative("param", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "param() expects a string");
        }
        const RequestData& req = vm.requestData();
        std::string key = static_cast<StringObj*>(args[0].obj)->value;
        for (std::size_t i = 0; i < req.params.size(); ++i) {
            if (req.params[i].first == key)
                return VmValue::makeObj(vm.newString(req.params[i].second));
        }
        return VmValue::makeObj(vm.newString(std::string()));
    });
    defineNative("exec", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "exec() expects a string command");
        }
        std::string cmd = static_cast<StringObj*>(args[0].obj)->value;
        // Legacy shell helper: route through the same policy, timeout and
        // cross-platform pipes as sys.run/sys.shell (no popen()).
        const SecuritySettings& security = vm.config().security;
        if (security.exec != "shell") {
            vm.runtimeError(span, "E401",
                            "exec() is a legacy shell API: set <security exec=\"shell\"> "
                            "or use sys.run(argv)");
        }
        process::Options options;
        options.timeoutMs = security.execTimeout;
        options.maxOutput = security.execMaxOutput;
        options.cleanEnv = security.execEnvClean;
        options.killTree = security.execKillTree;
        options.audit = security.execLog;
        process::Result result =
            process::run(std::vector<std::string>(1, cmd), options, true);
        if (!result.started) {
            vm.runtimeError(span, "E409",
                            std::string("exec() failed: ") + result.error);
        }
        return VmValue::makeObj(vm.newString(result.out));
    });
    defineNative("body", 0, [](Vm& vm, VmValue*, int, const Span&) {
        return VmValue::makeObj(vm.newString(vm.requestData().body));
    });
    defineNative("form", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "form() expects a string");
        }
        const RequestData& req = vm.requestData();
        std::string key = static_cast<StringObj*>(args[0].obj)->value;
        for (std::size_t i = 0; i < req.form.size(); ++i) {
            if (req.form[i].first == key)
                return VmValue::makeObj(vm.newString(req.form[i].second));
        }
        return VmValue::makeObj(vm.newString(std::string()));
    });
    defineNative("files", 0, [](Vm& vm, VmValue*, int, const Span&) {
        const RequestData& req = vm.requestData();
        ArrayObj* arr = vm.alloc<ArrayObj>();
        for (std::size_t i = 0; i < req.files.size(); ++i) {
            arr->items.push_back(VmValue::makeObj(vm.newString(req.files[i].filename)));
        }
        return VmValue::makeObj(arr);
    });
    defineNative("file", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "file() expects a string");
        }
        const RequestData& req = vm.requestData();
        std::string key = static_cast<StringObj*>(args[0].obj)->value;
        for (std::size_t i = 0; i < req.files.size(); ++i) {
            if (req.files[i].name == key)
                return VmValue::makeObj(vm.newString(req.files[i].data));
        }
        return VmValue::makeObj(vm.newString(std::string()));
    });

    defineNative("status", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (args[0].type != VmValue::Type::Int) {
            vm.runtimeError(span, "status() expects an integer");
        }
        vm.setResponseStatus(static_cast<int>(args[0].integer));
        return VmValue::makeNil();
    });
    defineNative("setHeader", 2, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString) ||
            !args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "setHeader() expects two strings");
        }
        vm.setResponseHeader(static_cast<StringObj*>(args[0].obj)->value,
                             static_cast<StringObj*>(args[1].obj)->value);
        return VmValue::makeNil();
    });
    // --- cookie access ---
    defineNative("cookie", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "cookie() expects a string");
        }
        const RequestData& req = vm.requestData();
        std::map<std::string, std::string>::const_iterator it =
            req.cookies.find(static_cast<StringObj*>(args[0].obj)->value);
        if (it != req.cookies.end())
            return VmValue::makeObj(vm.newString(it->second));
        return VmValue::makeObj(vm.newString(std::string()));
    });
    defineNative("setCookie", -1, [](Vm& vm, VmValue* args, int argc,
                                     const Span& span) {
        if (argc < 2 || argc > 3) {
            vm.runtimeError(span,
                            "setCookie(name, value [, maxAge]) has an invalid signature");
        }
        if (!args[0].isObjKind(VmObject::KString) ||
            !args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "setCookie() expects two strings");
        }
        long long maxAge = -1;
        if (argc == 3) {
            if (args[2].type != VmValue::Type::Int) {
                vm.runtimeError(span, "setCookie() third argument must be an integer");
            }
            maxAge = args[2].integer;
        }
        std::string name = static_cast<StringObj*>(args[0].obj)->value;
        std::string value = static_cast<StringObj*>(args[1].obj)->value;
        std::string cookie = name + "=" + value + "; Path=/; HttpOnly";
        if (maxAge >= 0) cookie += "; Max-Age=" + std::to_string(maxAge);
        vm.appendResponseHeader("Set-Cookie", cookie);
        return VmValue::makeNil();
    });
    // --- session access ---
    defineNative("session", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "session() expects a string");
        }
        const RequestData& req = vm.requestData();
        std::map<std::string, std::string>::const_iterator it =
            req.session.find(static_cast<StringObj*>(args[0].obj)->value);
        if (it != req.session.end())
            return VmValue::makeObj(vm.newString(it->second));
        return VmValue::makeObj(vm.newString(std::string()));
    });
    defineNative("setSession", 2, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString) ||
            !args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "setSession() expects two strings");
        }
        vm.mutableRequestData().session[
            static_cast<StringObj*>(args[0].obj)->value] =
            static_cast<StringObj*>(args[1].obj)->value;
        vm.mutableRequestData().sessionDirty = true;
        return VmValue::makeNil();
    });
    defineNative("destroySession", 0, [](Vm& vm, VmValue*, int, const Span&) {
        vm.mutableRequestData().session.clear();
        vm.mutableRequestData().sessionDirty = true;
        vm.appendResponseHeader(
            "Set-Cookie",
            session::buildSetCookie(
                session::cookieName(vm.sessionSettings()), std::string(), 0,
                vm.sessionSettings()));
        return VmValue::makeNil();
    });
    // --- session extensions (PHP-like) ---
    defineNative("session_regenerate_id", 0, [](Vm& vm, VmValue*, int, const Span&) {
        vm.mutableRequestData().sessionDirty = true;
        return VmValue::makeNil();
    });
    defineNative("session_has", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "session_has() expects a string");
        }
        const RequestData& req = vm.requestData();
        return VmValue::makeBool(req.session.find(static_cast<StringObj*>(args[0].obj)->value) !=
                                 req.session.end());
    });
    defineNative("flash_set", 2, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString) ||
            !args[1].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "flash_set() expects two strings");
        }
        vm.mutableRequestData().session["_flash_" +
            static_cast<StringObj*>(args[0].obj)->value] =
            static_cast<StringObj*>(args[1].obj)->value;
        vm.mutableRequestData().sessionDirty = true;
        return VmValue::makeNil();
    });
    defineNative("flash_get", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "flash_get() expects a string");
        }
        std::string key = "_flash_" + static_cast<StringObj*>(args[0].obj)->value;
        RequestData& req = vm.mutableRequestData();
        std::map<std::string, std::string>::iterator it = req.session.find(key);
        std::string out;
        if (it != req.session.end()) {
            out = it->second;
            req.session.erase(it);
            req.sessionDirty = true;
        }
        return VmValue::makeObj(vm.newString(out));
    });
    defineNative("csrf_token", 0, [](Vm& vm, VmValue*, int, const Span&) {
        RequestData& req = vm.mutableRequestData();
        std::map<std::string, std::string>::iterator it = req.session.find("_csrf");
        if (it == req.session.end()) {
            std::string token = randomHex(16);
            req.session["_csrf"] = token;
            req.sessionDirty = true;
            return VmValue::makeObj(vm.newString(token));
        }
        return VmValue::makeObj(vm.newString(it->second));
    });
    defineNative("csrf_verify", 1, [](Vm& vm, VmValue* args, int, const Span& span) {
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "csrf_verify() expects a string");
        }
        const RequestData& req = vm.requestData();
        std::map<std::string, std::string>::const_iterator it =
            req.session.find("_csrf");
        if (it == req.session.end()) return VmValue::makeBool(false);
        return VmValue::makeBool(
            constantTimeEquals(it->second,
                               static_cast<StringObj*>(args[0].obj)->value));
    });
    defineNative("session_touch", 0, [](Vm& vm, VmValue*, int, const Span&) {
        vm.mutableRequestData().session["_last_activity"] =
            std::to_string(static_cast<long long>(std::time(NULL)));
        vm.mutableRequestData().sessionDirty = true;
        return VmValue::makeNil();
    });
    defineNative("redirect", -1, [](Vm& vm, VmValue* args, int argc,
                                    const Span& span) {
        if (argc == 0 || argc > 2) {
            vm.runtimeError(span, "redirect(url [, status]) has an invalid signature");
        }
        if (!args[0].isObjKind(VmObject::KString)) {
            vm.runtimeError(span, "redirect() expects a string");
        }
        int code = 302;
        if (argc == 2) {
            if (args[1].type != VmValue::Type::Int) {
                vm.runtimeError(span, "redirect() second argument must be an integer");
            }
            code = static_cast<int>(args[1].integer);
        }
        vm.setResponseStatus(code);
        vm.setResponseHeader("Location",
                             static_cast<StringObj*>(args[0].obj)->value);
        return VmValue::makeNil();
    });
    defineNative("gc", 0, [](Vm& vm, VmValue*, int, const Span&) {
        return VmValue::makeInt(static_cast<long long>(vm.collectGarbage()));
    });
}

void Vm::print(const VmValue& value) {
    emitValue(value);
}

void Vm::defineNative(const std::string& name, int arity, VmNativeFn fn) {
    NativeObj* native = alloc<NativeObj>();
    native->nname = name;
    native->fixedArity = arity;
    native->fn = fn;
    globals_[name] = VmValue::makeObj(native);
}

void Vm::addNative(const std::string& name, int arity, VmNativeFn fn) {
    defineNative(name, arity, fn);
}

VmValue Vm::callExternal(const VmValue& callee,
                         const std::vector<VmValue>& args) {
    std::size_t stackBase = stack_.size();
    std::size_t frameBase = frames_.size();
    Span span(0, static_cast<int>(source_.size()));

    // A native callback (test.throws, db.transaction, defer, ...) may swallow a
    // RuntimeError thrown by the callee. Vm::run() rethrows without unwinding
    // the callback frame, so restore the caller's stack/frames on every exit
    // path; otherwise the next opcode sees the wrong callee.
    try {
        if (callee.isObjKind(VmObject::KNative)) {
            NativeObj* native = static_cast<NativeObj*>(callee.obj);
            std::vector<VmValue> values(args);
            VmValue result = native->fn(
                *this, values.empty() ? NULL : &values[0],
                static_cast<int>(values.size()), span);
            stack_.resize(stackBase);
            return result;
        }
        if (!callee.isObjKind(VmObject::KClosure) &&
            !callee.isObjKind(VmObject::KBound)) {
            runtimeError(span, "value is not callable");
        }

        ClosureObj* closure = callee.isObjKind(VmObject::KClosure)
                                  ? static_cast<ClosureObj*>(callee.obj)
                                  : static_cast<BoundObj*>(callee.obj)->method;
        if (static_cast<int>(args.size()) != closure->fn->arity) {
            runtimeError(span, "function '" + closure->fn->fname +
                                   "' expects " +
                               std::to_string(closure->fn->arity) +
                               " argument(s), got " +
                               std::to_string(args.size()));
        }
        push(callee);
        if (callee.isObjKind(VmObject::KBound))
            push(VmValue::makeObj(static_cast<BoundObj*>(callee.obj)->instance));
        for (std::size_t i = 0; i < args.size(); ++i) push(args[i]);

        Frame next;
        next.closure = closure;
        next.chunk = &closure->fn->chunk;
        next.ip = 0;
        next.base = stackBase + 1 + (callee.isObjKind(VmObject::KBound) ? 1 : 0);
        next.calleePos = stackBase;
        frames_.push_back(next);
        run();
        // OP_RETURN leaves the callback's value at stackBase. Vm::run() itself
        // always returns nil (it drives the outermost frame), so read the value
        // from the stack before unwinding. Native callbacks are handled above.
        VmValue result = stack_.size() > stackBase ? stack_[stackBase]
                                                   : VmValue::makeNil();
        frames_.resize(frameBase);
        stack_.resize(stackBase);
        return result;
    } catch (...) {
        // A swallowed callback error must not leave upvalues pointing past the
        // restored stack (Vm::run() rethrows without unwinding the callback
        // frame when there is no handler to consume the error).
        closeUpvalues(stackBase);
        frames_.resize(frameBase);
        stack_.resize(stackBase);
        throw;
    }
}

void Vm::runFrameDefers(std::size_t firstFrame, bool suppressErrors) {
    std::exception_ptr firstError;
    for (std::size_t idx = frames_.size(); idx > firstFrame;) {
        --idx;
        while (idx < frames_.size() && !frames_[idx].defers.empty()) {
            DeferredCall call = std::move(frames_[idx].defers.back());
            frames_[idx].defers.pop_back();
            const std::size_t savedStack = stack_.size();
            const std::size_t savedFrames = frames_.size();
            try {
                callExternal(call.callee, call.args);
            } catch (RuntimeError&) {
                frames_.resize(savedFrames);
                stack_.resize(savedStack);
                if (!suppressErrors && !firstError)
                    firstError = std::current_exception();
            }
        }
    }
    if (firstError) std::rethrow_exception(firstError);
}

void Vm::pushErrorHook(std::function<void()> fn) {
    ErrorHook hook;
    hook.frameBase = frames_.size();
    hook.fn = std::move(fn);
    errorHooks_.push_back(hook);
}

void Vm::popErrorHook() {
    if (!errorHooks_.empty()) errorHooks_.pop_back();
}

void Vm::runErrorHooks(int handlerFrameCount) {
    for (std::size_t i = errorHooks_.size(); i > 0; --i) {
        ErrorHook& hook = errorHooks_[i - 1];
        // A handler inside the callback has a deeper frame count and means the
        // script handled its own error; only outer/no handlers unwind the
        // transaction.
        if (handlerFrameCount >= 0 &&
            static_cast<std::size_t>(handlerFrameCount) > hook.frameBase) {
            continue;
        }
        if (hook.fn) hook.fn();
    }
}

int Vm::addTimer(const VmValue& callback, long long delayMs, int periodMs) {
    TimerEntry entry;
    entry.id = nextTimerId_++;
    entry.due = platform::monotonicMilliseconds() + delayMs;
    entry.period = periodMs;
    entry.callback = callback;
    timers_.push_back(entry);
    return entry.id;
}

bool Vm::cancelTimer(int id) {
    for (std::size_t i = 0; i < timers_.size(); ++i) {
        if (timers_[i].id == id) {
            timers_.erase(timers_.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    }
    return false;
}

bool Vm::runDueTimers() {
    bool ran = false;
    long long now = platform::monotonicMilliseconds();
    for (std::size_t i = 0; i < timers_.size();) {
        TimerEntry entry = timers_[i];
        if (entry.due > now) { ++i; continue; }
        if (entry.period > 0) {
            timers_[i].due = now + entry.period;
            ++i;
        } else {
            timers_.erase(timers_.begin() + static_cast<std::ptrdiff_t>(i));
        }
        callExternal(entry.callback, std::vector<VmValue>());
        ran = true;
        now = platform::monotonicMilliseconds();
    }
    return ran;
}

bool Vm::hasTimers() const { return !timers_.empty(); }

std::vector<std::pair<int, int> > Vm::timerSnapshot() const {
    std::vector<std::pair<int, int> > out;
    for (std::size_t i = 0; i < timers_.size(); ++i)
        out.push_back(std::make_pair(timers_[i].id, timers_[i].period));
    return out;
}

void Vm::callCallable(const Span& span, std::size_t calleePos, int argc) {
    VmValue callee = stack_[calleePos];

    if (callee.isObjKind(VmObject::KNative)) {
        NativeObj* native = static_cast<NativeObj*>(callee.obj);
        if (native->fixedArity >= 0 && argc != native->fixedArity) {
            runtimeError(span, "'" + native->nname + "' " +
                                   std::to_string(native->fixedArity) +
                                   " expects " + std::to_string(argc) +
                                   " argument(s), got ");
        }
        // `calleePos + 1 == stack_.size()` for a zero-argument call;
        // `&stack_[i]` would form a one-past-end reference (UB, and an
        // abort in debug STL builds). `data() + i` is a valid pointer.
        VmValue result =
            native->fn(*this, stack_.data() + calleePos + 1, argc, span);
        stack_.resize(calleePos);
        push(result);
        return;
    }
    if (callee.isObjKind(VmObject::KClosure)) {
        ClosureObj* closure = static_cast<ClosureObj*>(callee.obj);
        if (argc > closure->fn->arity || argc < closure->fn->minArgs) {
            runtimeError(span, "function '" + closure->fn->fname + "' " +
                                   std::to_string(closure->fn->arity) +
                                   " expects " + std::to_string(argc) +
                                   " argument(s), got ");
        }
        for (int missing = closure->fn->arity - argc; missing > 0; --missing)
            push(VmValue::makeNil());
        Frame next;
        next.closure = closure;
        next.chunk = &closure->fn->chunk;
        next.ip = 0;
        next.base = calleePos + 1;
        next.calleePos = calleePos;
        frames_.push_back(next);
        return;
    }
    if (callee.isObjKind(VmObject::KBound)) {
        BoundObj* bound = static_cast<BoundObj*>(callee.obj);
        ClosureObj* closure = bound->method;
        if (argc > closure->fn->arity || argc < closure->fn->minArgs) {
            runtimeError(span, "function '" + closure->fn->fname + "' " +
                                   std::to_string(closure->fn->arity) +
                                   " expects " + std::to_string(argc) +
                                   " argument(s), got ");
        }
        for (int missing = closure->fn->arity - argc; missing > 0; --missing)
            push(VmValue::makeNil());
        stack_.insert(stack_.begin() +
                          static_cast<std::ptrdiff_t>(calleePos + 1),
                      VmValue::makeObj(bound->instance));
        Frame next;
        next.closure = closure;
        next.chunk = &closure->fn->chunk;
        next.ip = 0;
        next.base = calleePos + 1;
        next.calleePos = calleePos;
        frames_.push_back(next);
        return;
    }
    runtimeError(span, "value is not callable");
}

VmValue Vm::run() {
    std::size_t stopAt = frames_.size() - 1;
    while (frames_.size() > stopAt) {
        Frame& frame = frames_.back();
        Chunk* chunk = frame.chunk;
        std::size_t opStart = frame.ip;
        unsigned char op = readByte(frame);
        Span sp = spanAt(frame, opStart);

        try {
        switch (op) {
        case OP_CONST: {
            unsigned int index = readU16(frame);
            push(chunk->constants[index]);
            break;
        }
        case OP_NIL: push(VmValue::makeNil()); break;
        case OP_TRUE: push(VmValue::makeBool(true)); break;
        case OP_FALSE: push(VmValue::makeBool(false)); break;
        case OP_POP: stack_.pop_back(); break;
case OP_DUP: if (!stack_.empty()) push(stack_.back()); break;

        case OP_GET_LOCAL: {
            unsigned int index = readU16(frame);
            push(stack_[frame.base + index]);
            break;
        }
        case OP_SET_LOCAL: {
            unsigned int index = readU16(frame);
            stack_[frame.base + index] = peek(0);
            break;
        }
        case OP_GET_UPVALUE: {
            unsigned int index = readU16(frame);
            UpvalueObj* upvalue = frame.closure->upvalues[index];
            push(upvalue->closed ? upvalue->closedValue
                                 : stack_[upvalue->stackIndex]);
            break;
        }
        case OP_SET_UPVALUE: {
            unsigned int index = readU16(frame);
            UpvalueObj* upvalue = frame.closure->upvalues[index];
            if (upvalue->closed) upvalue->closedValue = peek(0);
            else stack_[upvalue->stackIndex] = peek(0);
            break;
        }
        case OP_GET_GLOBAL: {
            unsigned int index = readU16(frame);
            const std::string& name = chunk->strings[index];
            std::unordered_map<std::string, VmValue>::iterator it =
                globals_.find(name);
            if (it == globals_.end()) {
                runtimeError(sp, "E101", "undefined variable '" + name + "'");
            }
            push(it->second);
            break;
        }
        case OP_SET_GLOBAL: {
            unsigned int index = readU16(frame);
            const std::string& name = chunk->strings[index];
            std::unordered_map<std::string, VmValue>::iterator it =
                globals_.find(name);
            if (it == globals_.end()) {
                runtimeError(sp, "E101", "undefined variable '" + name + "'");
            }
            it->second = peek(0);
            break;
        }
        case OP_DEFINE_GLOBAL: {
            unsigned int index = readU16(frame);
            globals_[chunk->strings[index]] = pop();
            break;
        }

        case OP_GET_PROP: {
            unsigned int index = readU16(frame);
            const std::string& name = chunk->strings[index];
            VmValue object = peek(0);
            if (!object.isObjKind(VmObject::KInstance)) {
                runtimeError(sp, "'.' can only be used on objects");
            }
            InstanceObj* instance = static_cast<InstanceObj*>(object.obj);
            std::unordered_map<std::string, VmValue>::iterator it =
                instance->fields.find(name);
            if (it != instance->fields.end()) {
                stack_.pop_back();
                push(it->second);
                break;
            }
            ClosureObj* method = instance->klass->find(name);
            if (method) {
                BoundObj* bound = alloc<BoundObj>();
                bound->instance = instance;
                bound->method = method;
                stack_.pop_back();
                push(VmValue::makeObj(bound));
                break;
            }
            runtimeError(sp, "property '" + name + "' not found on '" +
                                 instance->klass->name + "'");
            break;
        }
        case OP_GET_PROP_OPT: {
            unsigned int index = readU16(frame);
            const std::string& name = chunk->strings[index];
            VmValue object = peek(0);
            if (object.type == VmValue::Type::Nil) {
                stack_.pop_back();
                push(VmValue::makeNil());
                break;
            }
            if (!object.isObjKind(VmObject::KInstance)) {
                stack_.pop_back();
                push(VmValue::makeNil());
                break;
            }
            InstanceObj* instance = static_cast<InstanceObj*>(object.obj);
            std::unordered_map<std::string, VmValue>::iterator it =
                instance->fields.find(name);
            if (it != instance->fields.end()) {
                stack_.pop_back();
                push(it->second);
                break;
            }
            ClosureObj* method = instance->klass->find(name);
            if (method) {
                BoundObj* bound = alloc<BoundObj>();
                bound->instance = instance;
                bound->method = method;
                stack_.pop_back();
                push(VmValue::makeObj(bound));
                break;
            }
            stack_.pop_back();
            push(VmValue::makeNil());
            break;
        }
        case OP_SET_PROP: {
            unsigned int index = readU16(frame);
            const std::string& name = chunk->strings[index];
            VmValue object = peek(0);
            if (!object.isObjKind(VmObject::KInstance)) {
                runtimeError(sp, "can only assign to object properties");
            }
            static_cast<InstanceObj*>(object.obj)->fields[name] = peek(1);
            stack_.pop_back();
            break;
        }
        case OP_GET_INDEX: {
            VmValue index = pop();
            VmValue object = pop();
            if (!object.isObjKind(VmObject::KArray)) {
                runtimeError(sp, "'[]' can only be used on arrays");
            }
            if (index.type != VmValue::Type::Int) {
                runtimeError(sp, "array index must be an integer");
            }
            long long i = index.integer;
            ArrayObj* array = static_cast<ArrayObj*>(object.obj);
            if (i < 0 || static_cast<std::size_t>(i) >= array->items.size()) {
                runtimeError(sp, "array index out of bounds");
            }
            push(array->items[static_cast<std::size_t>(i)]);
            break;
        }
        case OP_SET_INDEX: {
            VmValue index = pop();
            VmValue object = pop();
            if (!object.isObjKind(VmObject::KArray)) {
                runtimeError(sp, "can only assign to array elements");
            }
            if (index.type != VmValue::Type::Int) {
                runtimeError(sp, "array index must be an integer");
            }
            long long i = index.integer;
            if (i < 0) runtimeError(sp, "negative array index");
            ArrayObj* array = static_cast<ArrayObj*>(object.obj);
            if (static_cast<std::size_t>(i) >= array->items.size()) {
                array->items.resize(static_cast<std::size_t>(i) + 1);
            }
            array->items[static_cast<std::size_t>(i)] = peek(0);
            break;
        }
        case OP_GET_CLASS: {
            unsigned int index = readU16(frame);
            const std::string& name = chunk->strings[index];
            std::unordered_map<std::string, ClassObj*>::iterator it =
                classes_.find(name);
            if (it == classes_.end()) {
                runtimeError(sp, "undefined class '" + name + "'");
            }
            push(VmValue::makeObj(it->second));
            break;
        }

        case OP_ADD: {
            VmValue right = peek(0);
            VmValue left = peek(1);
            if (left.isObjKind(VmObject::KString) ||
                right.isObjKind(VmObject::KString)) {
                std::string text = stringify(left) + stringify(right);
                StringObj* out = newString(text);
                stack_.pop_back();
                stack_.pop_back();
                push(VmValue::makeObj(out));
                break;
            }
            if (!vmutil::isNumber(left) || !vmutil::isNumber(right)) {
                runtimeError(sp, "'+' requires numeric values");
            }
            bool bothInt = left.type == VmValue::Type::Int &&
                           right.type == VmValue::Type::Int;
            stack_.pop_back();
            stack_.pop_back();
            push(bothInt ? VmValue::makeInt(left.integer + right.integer)
                         : VmValue::makeFloat(vmutil::toDouble(left) +
                                              vmutil::toDouble(right)));
            break;
        }
        case OP_SUB:
        case OP_MUL: {
            const char* symbol = op == OP_SUB ? "-" : "*";
            VmValue right = pop();
            VmValue left = pop();
            if (!vmutil::isNumber(left) || !vmutil::isNumber(right)) {
                runtimeError(sp, std::string("'") + symbol +
                                     "' requires numeric values");
            }
            bool bothInt = left.type == VmValue::Type::Int &&
                           right.type == VmValue::Type::Int;
            if (op == OP_SUB) {
                push(bothInt ? VmValue::makeInt(left.integer - right.integer)
                             : VmValue::makeFloat(vmutil::toDouble(left) -
                                                  vmutil::toDouble(right)));
            } else {
                push(bothInt ? VmValue::makeInt(left.integer * right.integer)
                             : VmValue::makeFloat(vmutil::toDouble(left) *
                                                  vmutil::toDouble(right)));
            }
            break;
        }
        case OP_DIV: {
            VmValue right = pop();
            VmValue left = pop();
            if (!vmutil::isNumber(left) || !vmutil::isNumber(right)) {
                runtimeError(sp, "'/' requires numeric values");
            }
            if (vmutil::toDouble(right) == 0.0) runtimeError(sp, "division by zero");
            bool bothInt = left.type == VmValue::Type::Int &&
                           right.type == VmValue::Type::Int;
            if (bothInt && left.integer % right.integer == 0) {
                push(VmValue::makeInt(left.integer / right.integer));
            } else {
                push(VmValue::makeFloat(vmutil::toDouble(left) /
                                        vmutil::toDouble(right)));
            }
            break;
        }
        case OP_MOD: {
            VmValue right = pop();
            VmValue left = pop();
            if (!vmutil::isNumber(left) || !vmutil::isNumber(right)) {
                runtimeError(sp, "operator '%' requires integers");
            }
            if (left.type != VmValue::Type::Int ||
                right.type != VmValue::Type::Int) {
                runtimeError(sp, "operator '%' requires integers");
            }
            if (right.integer == 0) runtimeError(sp, "division by zero (modulo)");
            push(VmValue::makeInt(left.integer % right.integer));
            break;
        }
        case OP_POWER: {
            VmValue right = pop();
            VmValue left = pop();
            if (!vmutil::isNumber(left) || !vmutil::isNumber(right)) {
                runtimeError(sp, "'**' requires numeric values");
            }
            if (left.type == VmValue::Type::Int &&
                right.type == VmValue::Type::Int) {
                long long exact = 0;
                if (opmath::integerPower(left.integer, right.integer, exact)) {
                    push(VmValue::makeInt(exact));
                    break;
                }
            }
            push(VmValue::makeFloat(std::pow(vmutil::toDouble(left),
                                             vmutil::toDouble(right))));
            break;
        }
        case OP_NEGATE: {
            VmValue operand = pop();
            if (operand.type == VmValue::Type::Int) {
                push(VmValue::makeInt(-operand.integer));
            } else if (operand.type == VmValue::Type::Float) {
                push(VmValue::makeFloat(-operand.number));
            } else {
                runtimeError(sp, "unary '-' requires a numeric value");
            }
            break;
        }
        case OP_NOT: {
            VmValue operand = pop();
            push(VmValue::makeBool(!vmutil::isTruthy(operand)));
            break;
        }
        case OP_TOBOOL: {
            stack_.back() = VmValue::makeBool(vmutil::isTruthy(stack_.back()));
            break;
        }
        case OP_BIT_NOT: {
            VmValue operand = pop();
            if (operand.type != VmValue::Type::Int) {
                runtimeError(sp, "unary '~' requires an integer");
            }
            push(VmValue::makeInt(~operand.integer));
            break;
        }

        case OP_EQ:
        case OP_NEQ:
        case OP_STRICT_EQ:
        case OP_STRICT_NEQ: {
            VmValue right = pop();
            VmValue left = pop();
            bool equal = vmutil::valuesEqual(left, right);
            if (op == OP_STRICT_EQ || op == OP_STRICT_NEQ) {
                equal = left.type == right.type && equal;
            }
            push(VmValue::makeBool(op == OP_EQ || op == OP_STRICT_EQ
                                       ? equal : !equal));
            break;
        }
        case OP_LT:
        case OP_LE:
        case OP_GT:
        case OP_GE: {
            VmValue right = peek(0);
            VmValue left = peek(1);
            int cmp = 0;
            if (vmutil::isNumber(left) && vmutil::isNumber(right)) {
                double a = vmutil::toDouble(left);
                double b = vmutil::toDouble(right);
                cmp = a < b ? -1 : (a > b ? 1 : 0);
            } else if (left.isObjKind(VmObject::KString) &&
                       right.isObjKind(VmObject::KString)) {
                int c = static_cast<StringObj*>(left.obj)->value.compare(
                    static_cast<StringObj*>(right.obj)->value);
                cmp = c < 0 ? -1 : (c > 0 ? 1 : 0);
            } else {
                const char* symbol = op == OP_LT    ? "<"
                                     : op == OP_LE  ? "<="
                                     : op == OP_GT  ? ">"
                                                    : ">=";
                runtimeError(sp, std::string("'") + symbol +
                                     "' has incompatible types");
            }
            stack_.pop_back();
            stack_.pop_back();
            if (op == OP_LT) push(VmValue::makeBool(cmp < 0));
            else if (op == OP_LE) push(VmValue::makeBool(cmp <= 0));
            else if (op == OP_GT) push(VmValue::makeBool(cmp > 0));
            else push(VmValue::makeBool(cmp >= 0));
            break;
        }
        case OP_IN: {
            VmValue right = pop();
            VmValue left = pop();
            if (right.isObjKind(VmObject::KArray)) {
                ArrayObj* array = static_cast<ArrayObj*>(right.obj);
                bool found = false;
                for (std::size_t i = 0; i < array->items.size(); ++i) {
                    if (vmutil::valuesEqual(array->items[i], left)) {
                        found = true;
                        break;
                    }
                }
                push(VmValue::makeBool(found));
                break;
            }
            if (right.isObjKind(VmObject::KString)) {
                if (!left.isObjKind(VmObject::KString)) {
                    runtimeError(sp, "operator 'in' expects a string on the left");
                }
                const std::string& haystack =
                    static_cast<StringObj*>(right.obj)->value;
                const std::string& needle =
                    static_cast<StringObj*>(left.obj)->value;
                push(VmValue::makeBool(haystack.find(needle) !=
                                       std::string::npos));
                break;
            }
            runtimeError(sp,
                         "operator 'in' expects an array or string on the right");
            break;
        }
        case OP_MATCH: {
            VmValue right = pop();
            VmValue left = pop();
            if (!right.isObjKind(VmObject::KString)) {
                runtimeError(sp, "operator '~=' expects a string pattern on the right");
            }
            push(VmValue::makeBool(validation::matchesRegex(
                stringify(left),
                static_cast<StringObj*>(right.obj)->value)));
            break;
        }
        case OP_RANGE:
        case OP_RANGE_EXCLUSIVE: {
            VmValue right = pop();
            VmValue left = pop();
            if (left.type != VmValue::Type::Int ||
                right.type != VmValue::Type::Int) {
                runtimeError(sp, "range '..' expects integer bounds");
            }
            const long long start = left.integer;
            const long long end = right.integer;
            const bool ascending = start <= end;
            // Unsigned subtraction avoids signed overflow for extreme bounds.
            const unsigned long long distance = ascending
                ? static_cast<unsigned long long>(end) -
                      static_cast<unsigned long long>(start)
                : static_cast<unsigned long long>(start) -
                      static_cast<unsigned long long>(end);
            if (distance >= 100000ULL) {
                runtimeError(sp, "range is too large (maximum 100000 values)");
            }
            const std::size_t count = static_cast<std::size_t>(distance) +
                (op == OP_RANGE ? 1u : 0u);
            ArrayObj* out = newArray();
            for (std::size_t i = 0; i < count; ++i) {
                const long long value = ascending
                    ? start + static_cast<long long>(i)
                    : start - static_cast<long long>(i);
                out->items.push_back(VmValue::makeInt(value));
            }
            push(VmValue::makeObj(out));
            break;
        }
        case OP_BIT_AND:
        case OP_BIT_OR:
        case OP_BIT_XOR:
        case OP_SHIFT_LEFT:
        case OP_SHIFT_RIGHT: {
            VmValue right = pop();
            VmValue left = pop();
            if (left.type != VmValue::Type::Int ||
                right.type != VmValue::Type::Int) {
                const char* symbol = op == OP_BIT_AND   ? "&"
                                   : op == OP_BIT_OR    ? "|"
                                   : op == OP_BIT_XOR   ? "^"
                                   : op == OP_SHIFT_LEFT ? "<<"
                                                         : ">>";
                runtimeError(sp, std::string("operator '") + symbol +
                                     "' requires integers");
            }
            long long value = 0;
            if (op == OP_BIT_AND) value = left.integer & right.integer;
            else if (op == OP_BIT_OR) value = left.integer | right.integer;
            else if (op == OP_BIT_XOR) value = left.integer ^ right.integer;
            else value = opmath::shiftBits(left.integer, right.integer,
                                           op == OP_SHIFT_LEFT);
            push(VmValue::makeInt(value));
            break;
        }

        case OP_TYPEOF: {
            VmValue v = pop();
            const char* name = "unknown";
            switch (v.type) {
            case VmValue::Type::Nil: name = "nil"; break;
            case VmValue::Type::Bool: name = "bool"; break;
            case VmValue::Type::Int: name = "int"; break;
            case VmValue::Type::Float: name = "float"; break;
            case VmValue::Type::Obj: {
                switch (v.obj->kind) {
                case VmObject::KString: name = "string"; break;
                case VmObject::KArray: name = "array"; break;
                case VmObject::KNative:
                case VmObject::KFunction:
                case VmObject::KClosure: name = "function"; break;
                case VmObject::KInstance: name = "object"; break;
                case VmObject::KClass: name = "class"; break;
                case VmObject::KBound: name = "function"; break;
                default: name = "object"; break;
                }
                break;
            }
            default: name = "unknown"; break;
            }
            push(VmValue::makeObj(alloc<StringObj>(name)));
            break;
        }

        case OP_JUMP: {
            frame.ip = readU32(frame);
            break;
        }
        case OP_JUMP_IF_FALSE: {
            unsigned int target = readU32(frame);
            VmValue condition = pop();
            if (!vmutil::isTruthy(condition)) frame.ip = target;
            break;
        }
        case OP_JUMP_IF_TRUE: {
            unsigned int target = readU32(frame);
            VmValue condition = pop();
            if (vmutil::isTruthy(condition)) frame.ip = target;
            break;
        }
        case OP_JUMP_IF_NIL: {
            unsigned int target = readU32(frame);
            VmValue condition = pop();
            if (condition.type == VmValue::Type::Nil) frame.ip = target;
            break;
        }

        case OP_CLOSURE: {
            unsigned int index = readU16(frame);
            FunctionObj* fn =
                static_cast<FunctionObj*>(chunk->constants[index].obj);
            ClosureObj* closure = alloc<ClosureObj>();
            closure->fn = fn;
            push(VmValue::makeObj(closure));
            for (std::size_t i = 0; i < fn->upvalues.size(); ++i) {
                unsigned char isLocal = readByte(frame);
                unsigned int upvalueIndex = readU16(frame);
                ClosureObj* top = static_cast<ClosureObj*>(stack_.back().obj);
                if (isLocal) {
                    top->upvalues.push_back(
                        captureUpvalue(frame.base + upvalueIndex));
                } else {
                    top->upvalues.push_back(
                        frame.closure->upvalues[upvalueIndex]);
                }
            }
            break;
        }
        case OP_CALL: {
            unsigned char argc = readByte(frame);
            std::size_t calleePos = stack_.size() - argc - 1;
            callCallable(sp, calleePos, argc);
            break;
        }
        case OP_CALL_SPREAD: {
            unsigned char argc = readByte(frame);
            std::vector<unsigned char> flags;
            for (unsigned char i = 0; i < argc; ++i)
                flags.push_back(readByte(frame));
            const bool optional = readByte(frame) != 0;
            std::size_t calleePos = stack_.size() - argc - 1;
            if (optional && stack_[calleePos].type == VmValue::Type::Nil) {
                stack_.resize(calleePos);
                push(VmValue::makeNil());
                break;
            }
            std::vector<VmValue> expanded;
            for (unsigned char i = 0; i < argc; ++i) {
                VmValue arg = stack_[calleePos + 1 + i];
                if (flags[i] && arg.isObjKind(VmObject::KArray)) {
                    ArrayObj* array = static_cast<ArrayObj*>(arg.obj);
                    for (std::size_t j = 0; j < array->items.size(); ++j)
                        expanded.push_back(array->items[j]);
                } else if (flags[i] && arg.type == VmValue::Type::Nil) {
                    // `...nil` contributes no arguments.
                } else if (flags[i]) {
                    runtimeError(sp, "spread '...' requires an array");
                } else {
                    expanded.push_back(arg);
                }
            }
            stack_.resize(calleePos + 1);
            for (std::size_t i = 0; i < expanded.size(); ++i) push(expanded[i]);
            callCallable(sp, calleePos, static_cast<int>(expanded.size()));
            break;
        }
        case OP_NEW: {
            unsigned char argc = readByte(frame);
            std::size_t calleePos = stack_.size() - argc - 1;
            VmValue classValue = stack_[calleePos];
            if (!classValue.isObjKind(VmObject::KClass)) {
                runtimeError(sp, "value is not callable");
            }
            ClassObj* klass = static_cast<ClassObj*>(classValue.obj);
            InstanceObj* instance = alloc<InstanceObj>();
            instance->klass = klass;

            ClosureObj* ctor = klass->find("__construct");
            if (ctor) {
                if (argc != ctor->fn->arity) {
                    runtimeError(sp, "function '" + ctor->fn->fname + "' " +
                                         std::to_string(ctor->fn->arity) +
                                         " expects " +
                                         std::to_string(argc) + " argument(s), got ");
                }
                stack_[calleePos] = VmValue::makeObj(ctor);
                stack_.insert(
                    stack_.begin() + static_cast<std::ptrdiff_t>(calleePos + 1),
                    VmValue::makeObj(instance));
                Frame next;
                next.closure = ctor;
                next.chunk = &ctor->fn->chunk;
                next.ip = 0;
                next.base = calleePos + 1;
                next.calleePos = calleePos;
                next.newInstance = instance;
                frames_.push_back(next);
            } else {
                stack_.resize(calleePos);
                push(VmValue::makeObj(instance));
            }
            break;
        }
        case OP_CLASS: {
            unsigned int nameIndex = readU16(frame);
            unsigned char flags = readByte(frame);
            std::string superName;
            if (flags & 1) {
                unsigned int superIndex = readU16(frame);
                superName = chunk->strings[superIndex];
            }
            unsigned char methodCount = readByte(frame);
            std::vector<std::string> methodNames;
            for (unsigned char i = 0; i < methodCount; ++i) {
                methodNames.push_back(chunk->strings[readU16(frame)]);
            }

            const std::string& name = chunk->strings[nameIndex];
            ClassObj* super = nullptr;
            if (flags & 1) {
                std::unordered_map<std::string, ClassObj*>::iterator it =
                    classes_.find(superName);
                if (it == classes_.end()) {
                    runtimeError(sp, "undefined base class '" + superName + "'");
                }
                super = it->second;
            }

            ClassObj* klass = alloc<ClassObj>();
            klass->name = name;
            klass->super = super;
            for (unsigned char i = 0; i < methodCount; ++i) {
                VmValue method = stack_[stack_.size() - methodCount + i];
                klass->methods[methodNames[i]] =
                    static_cast<ClosureObj*>(method.obj);
            }
            stack_.resize(stack_.size() - methodCount);
            classes_[name] = klass;
            break;
        }
        case OP_ARRAY: {
            unsigned int count = readU16(frame);
            ArrayObj* array = alloc<ArrayObj>();
            std::size_t start = stack_.size() - count;
            array->items.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                array->items.push_back(stack_[start + i]);
            }
            stack_.resize(start);
            push(VmValue::makeObj(array));
            break;
        }
        case OP_ECHO: {
            VmValue value = peek(0);
            if (value.isObjKind(VmObject::KArray) &&
                static_cast<ArrayObj*>(value.obj)->pageData) {
                emitValue(value);
            } else {
                out_ << server::htmlEscape(stringify(value));
            }
            stack_.pop_back();
            break;
        }
        case OP_IMPORT: {
            unsigned int index = readU16(frame);
            executeImport(chunk->strings[index], sp);
            break;
        }
        case OP_RETURN: {
            VmValue result = pop();
            const std::size_t frameIndex = frames_.size() - 1;
            const std::size_t frameBase = frame.base;
            const std::size_t calleePos = frame.calleePos;
            if (frame.newInstance) result = VmValue::makeObj(frame.newInstance);
            // Deferred calls see the frame's locals before upvalues close and
            // the stack is rewound (same point as the tree engine's invokeUser).
            runFrameDefers(frameIndex, false);
            closeUpvalues(frameBase);
            stack_.resize(calleePos);
            push(result);
            frames_.pop_back();
            break;
        }
        case OP_CLOSE_UPVALUE: {
            closeUpvalues(stack_.size() - 1);
            stack_.pop_back();
            break;
        }
        case OP_PUSH_HANDLER: {
            unsigned int target = readU32(frame);
            Handler handler;
            handler.catchIp = target;
            handler.stackSize = stack_.size();
            handler.frameCount = frames_.size();
            handler.chunk = chunk;
            handlers_.push_back(handler);
            break;
        }
        case OP_POP_HANDLER: {
            if (!handlers_.empty()) handlers_.pop_back();
            break;
        }
        case OP_DEFER: {
            unsigned int argc = readU16(frame);
            std::vector<VmValue> args;
            args.reserve(argc);
            for (unsigned int i = 0; i < argc; ++i)
                args.insert(args.begin(), pop());
            DeferredCall call;
            call.callee = pop();
            call.args = std::move(args);
            frames_.back().defers.push_back(std::move(call));
            break;
        }
        case OP_THROW: {
            VmValue value = pop();
            if (!handlers_.empty()) {
                Handler handler = handlers_.back();
                // A handler in this frame must not run its defers yet — they
                // belong to the function frame, not the try block.
                runFrameDefers(handler.frameCount, true);
                runErrorHooks(static_cast<int>(handler.frameCount));
                handlers_.pop_back();
                stack_.resize(handler.stackSize);
                while (frames_.size() > handler.frameCount) {
                    Frame& f = frames_.back();
                    closeUpvalues(f.base);
                    frames_.pop_back();
                }
                Frame& target = frames_.back();
                target.ip = handler.catchIp;
                push(value);
            } else {
                runFrameDefers(0, true);
                RuntimeError error;
                error.span = sp;
                error.message = "uncaught throw: " + stringify(value);
                throw error;
            }
            break;
        }
        default:
            runtimeError(sp, "unknown bytecode");
        }
        } catch (RuntimeError& error) {
            const int handlerFrames =
                handlers_.empty()
                    ? -1
                    : static_cast<int>(handlers_.back().frameCount);
            runFrameDefers(handlerFrames < 0 ? 0
                                             : static_cast<std::size_t>(handlerFrames),
                           true);
            runErrorHooks(handlerFrames);
            if (!handlers_.empty()) {
                Handler handler = handlers_.back();
                handlers_.pop_back();
                stack_.resize(handler.stackSize);
                while (frames_.size() > handler.frameCount) {
                    Frame& f = frames_.back();
                    closeUpvalues(f.base);
                    frames_.pop_back();
                }
                Frame& target = frames_.back();
                target.ip = handler.catchIp;
                InstanceObj* errObj = alloc<InstanceObj>();
                ClassObj* errClass = alloc<ClassObj>();
                errClass->name = "Error";
                errObj->klass = errClass;
                errObj->fields["message"] =
                    VmValue::makeObj(newString(error.message));
                push(VmValue::makeObj(errObj));
            } else {
                throw;
            }
        }
    }
    return VmValue::makeNil();
}

} // namespace apex3
