#include "vm/Vm.h"

#include <cstddef>

namespace apex3 {

namespace {

bool arithmeticOpcode(const std::string& op, unsigned char& out) {
    if (op == "+") { out = OP_ADD; return true; }
    if (op == "-") { out = OP_SUB; return true; }
    if (op == "*") { out = OP_MUL; return true; }
    if (op == "/") { out = OP_DIV; return true; }
    if (op == "%") { out = OP_MOD; return true; }
    if (op == "**") { out = OP_POWER; return true; }
    if (op == "==") { out = OP_EQ; return true; }
    if (op == "!=") { out = OP_NEQ; return true; }
    if (op == "===") { out = OP_STRICT_EQ; return true; }
    if (op == "!==") { out = OP_STRICT_NEQ; return true; }
    if (op == "<") { out = OP_LT; return true; }
    if (op == "<=") { out = OP_LE; return true; }
    if (op == ">") { out = OP_GT; return true; }
    if (op == ">=") { out = OP_GE; return true; }
    if (op == "in") { out = OP_IN; return true; }
    if (op == "~=") { out = OP_MATCH; return true; }
    if (op == "..") { out = OP_RANGE; return true; }
    if (op == "..<") { out = OP_RANGE_EXCLUSIVE; return true; }
    if (op == "&") { out = OP_BIT_AND; return true; }
    if (op == "|") { out = OP_BIT_OR; return true; }
    if (op == "^") { out = OP_BIT_XOR; return true; }
    if (op == "<<") { out = OP_SHIFT_LEFT; return true; }
    if (op == ">>") { out = OP_SHIFT_RIGHT; return true; }
    return false;
}

} // namespace

Compiler::Compiler(const Source& source, Diagnostics& diagnostics, Vm& vm)
    : source_(source), diagnostics_(diagnostics), vm_(vm), reportSource_(&source) {}

void Compiler::error(const Span& span, const std::string& message) {
    if (failed_) return;
    diagnostics_.report(Severity::Error, *reportSource_, span, message);
    failed_ = true;
}

void Compiler::emit(unsigned char byte, const Span& span) {
    current_->chunk->code.push_back(byte);
    current_->chunk->spans.push_back(span);
}

void Compiler::emitU16(unsigned int value, const Span& span) {
    emit(static_cast<unsigned char>(value & 0xff), span);
    emit(static_cast<unsigned char>((value >> 8) & 0xff), span);
}

void Compiler::emitU32(unsigned int value, const Span& span) {
    emit(static_cast<unsigned char>(value & 0xff), span);
    emit(static_cast<unsigned char>((value >> 8) & 0xff), span);
    emit(static_cast<unsigned char>((value >> 16) & 0xff), span);
    emit(static_cast<unsigned char>((value >> 24) & 0xff), span);
}

std::size_t Compiler::emitJump(unsigned char op, const Span& span) {
    emit(op, span);
    std::size_t operand = current_->chunk->code.size();
    emitU32(0, span);
    return operand;
}

void Compiler::patchJump(std::size_t jumpOperand) {
    unsigned int target = static_cast<unsigned int>(current_->chunk->code.size());
    Chunk& chunk = *current_->chunk;
    chunk.code[jumpOperand] = static_cast<unsigned char>(target & 0xff);
    chunk.code[jumpOperand + 1] = static_cast<unsigned char>((target >> 8) & 0xff);
    chunk.code[jumpOperand + 2] = static_cast<unsigned char>((target >> 16) & 0xff);
    chunk.code[jumpOperand + 3] = static_cast<unsigned char>((target >> 24) & 0xff);
}

unsigned int Compiler::addConstant(const VmValue& value) {
    if (current_->chunk->constants.size() >= 0xffff) {
        error(currentSpan_, "constant pool overflow (65535)");
        return 0;
    }
    current_->chunk->constants.push_back(value);
    return static_cast<unsigned int>(current_->chunk->constants.size() - 1);
}

unsigned int Compiler::addString(const std::string& value) {
    if (current_->chunk->strings.size() >= 0xffff) {
        error(currentSpan_, "string pool overflow (65535)");
        return 0;
    }
    current_->chunk->strings.push_back(value);
    return static_cast<unsigned int>(current_->chunk->strings.size() - 1);
}

void Compiler::beginScope() { ++current_->scopeDepth; }

void Compiler::endScope(const Span& span) {
    --current_->scopeDepth;
    while (!current_->locals.empty() &&
           current_->locals.back().depth > current_->scopeDepth) {
        if (current_->locals.back().captured) {
            emit(OP_CLOSE_UPVALUE, span);
        } else {
            emit(OP_POP, span);
        }
        current_->locals.pop_back();
    }
}

int Compiler::resolveLocal(FnState* state, const std::string& name) const {
    for (int i = static_cast<int>(state->locals.size()) - 1; i >= 0; --i) {
        if (state->locals[static_cast<std::size_t>(i)].name == name) return i;
    }
    return -1;
}

int Compiler::addUpvalue(FnState* state, unsigned char isLocal,
                         unsigned short index) {
    for (std::size_t i = 0; i < state->upvalues.size(); ++i) {
        if (state->upvalues[i].isLocal == isLocal &&
            state->upvalues[i].index == index) {
            return static_cast<int>(i);
        }
    }
    UpvalueDesc desc;
    desc.isLocal = isLocal;
    desc.index = index;
    state->upvalues.push_back(desc);
    return static_cast<int>(state->upvalues.size() - 1);
}

int Compiler::resolveUpvalue(FnState* state, const std::string& name) {
    if (state->enclosing == nullptr) return -1;

    for (int i = static_cast<int>(state->enclosing->locals.size()) - 1; i >= 0;
         --i) {
        if (state->enclosing->locals[static_cast<std::size_t>(i)].name == name) {
            state->enclosing->locals[static_cast<std::size_t>(i)].captured = true;
            return addUpvalue(state, 1, static_cast<unsigned short>(i));
        }
    }
    int upvalue = resolveUpvalue(state->enclosing, name);
    if (upvalue >= 0) {
        return addUpvalue(state, 0, static_cast<unsigned short>(upvalue));
    }
    return -1;
}

void Compiler::declareLocal(const std::string& name, const Span& span) {
    int existing = resolveLocal(current_, name);
    if (existing >= 0 &&
        current_->locals[static_cast<std::size_t>(existing)].depth ==
            current_->scopeDepth) {
        emit(OP_SET_LOCAL, span);
        emitU16(static_cast<unsigned int>(existing), span);
        emit(OP_POP, span);
        return;
    }
    Local local;
    local.name = name;
    local.depth = current_->scopeDepth;
    current_->locals.push_back(local);
}

bool Compiler::compileStatement(const Stmt* stmt, Chunk& out) {
    out.name = "statement";
    out.code.clear();
    out.spans.clear();
    out.constants.clear();
    out.strings.clear();

    FnState state;
    state.chunk = &out;
    state.enclosing = nullptr;
    state.isScript = true;
    state.scopeDepth = 0;
    current_ = &state;
    failed_ = false;

    compile(*stmt);
    if (!failed_) {
        currentSpan_ = stmt->span;
        emit(OP_NIL, stmt->span);
        emit(OP_RETURN, stmt->span);
    }

    current_ = nullptr;
    return !failed_;
}

bool Compiler::compileExpression(const Expr* expr, Chunk& out) {
    out.name = "echo";
    out.code.clear();
    out.spans.clear();
    out.constants.clear();
    out.strings.clear();

    FnState state;
    state.chunk = &out;
    state.enclosing = nullptr;
    state.isScript = true;
    state.scopeDepth = 0;
    current_ = &state;
    failed_ = false;

    compile(*expr);
    if (!failed_) {
        emit(OP_ECHO, expr->span);
        emit(OP_NIL, expr->span);
        emit(OP_RETURN, expr->span);
    }

    current_ = nullptr;
    return !failed_;
}

void Compiler::compileFunction(const std::string& name,
                               const std::vector<std::string>& params,
                               const std::vector<ExprPtr>& defaults,
                               const std::vector<StmtPtr>& body,
                               const Span& span, bool isMethod) {
    FunctionObj* fn = vm_.alloc<FunctionObj>();
    fn->fname = name;
    fn->arity = static_cast<int>(params.size());
    fn->minArgs = static_cast<int>(params.size());
    for (std::size_t i = 0; i < defaults.size() && i < params.size(); ++i) {
        if (defaults[i]) {
            fn->minArgs = static_cast<int>(i);
            break;
        }
    }
    fn->isMethod = isMethod;
    fn->chunk.name = name;
    fn->chunk.arity = fn->arity;
    fn->chunk.isMethod = isMethod;

    FnState state;
    state.chunk = &fn->chunk;
    state.enclosing = current_;
    state.isMethod = isMethod;
    state.scopeDepth = 0;

    FnState* previous = current_;
    current_ = &state;

    if (isMethod) {
        declareLocal("this", span);
    }
    for (std::size_t i = 0; i < params.size(); ++i) {
        declareLocal(params[i], span);
    }
    // Missing arguments arrive as nil from OP_CALL. Fill them from the parsed
    // default expression before the body runs, in the new call scope.
    for (std::size_t i = 0; i < defaults.size() && i < params.size() && !failed_;
         ++i) {
        if (!defaults[i]) continue;
        unsigned int local = static_cast<unsigned int>(i + (isMethod ? 1 : 0));
        emit(OP_GET_LOCAL, defaults[i]->span);
        emitU16(local, defaults[i]->span);
        emit(OP_NIL, defaults[i]->span);
        emit(OP_EQ, defaults[i]->span);
        std::size_t skip = emitJump(OP_JUMP_IF_FALSE, defaults[i]->span);
        compile(*defaults[i]);
        emit(OP_SET_LOCAL, defaults[i]->span);
        emitU16(local, defaults[i]->span);
        emit(OP_POP, defaults[i]->span);
        patchJump(skip);
    }
    for (std::size_t i = 0; i < body.size() && !failed_; ++i) {
        compile(*body[i]);
    }
    if (!failed_) {
        emit(OP_NIL, span);
        emit(OP_RETURN, span);
    }

    fn->upvalues = state.upvalues;
    fn->chunk.upvalues = state.upvalues;
    current_ = previous;

    if (failed_) return;

    unsigned int index = addConstant(VmValue::makeObj(fn));
    emit(OP_CLOSURE, span);
    emitU16(index, span);
    for (std::size_t i = 0; i < state.upvalues.size(); ++i) {
        emit(state.upvalues[i].isLocal, span);
        emitU16(state.upvalues[i].index, span);
    }
}

void Compiler::compileClass(const ClassStmt& s) {
    Span sp = s.span;
    for (std::size_t i = 0; i < s.methods.size() && !failed_; ++i) {
        const MethodDecl& method = s.methods[i];
        compileFunction(method.name, method.params,
                        std::vector<ExprPtr>(), method.body, method.span, true);
    }
    if (failed_) return;

    unsigned char flags = s.baseName.empty() ? 0 : 1;
    emit(OP_CLASS, sp);
    emitU16(addString(s.name), sp);
    emit(flags, sp);
    if (flags & 1) emitU16(addString(s.baseName), sp);
    emit(static_cast<unsigned char>(s.methods.size()), sp);
    for (std::size_t i = 0; i < s.methods.size(); ++i) {
        emitU16(addString(s.methods[i].name), sp);
    }
}

void Compiler::compile(const Stmt& stmtRef) {
    const Stmt* stmt = &stmtRef;
    Span sp = stmt->span;

    if (const ExprStmt* s = dynamic_cast<const ExprStmt*>(stmt)) {
        compile(*s->expr);
        emit(OP_POP, sp);
        return;
    }
    if (const LetStmt* s = dynamic_cast<const LetStmt*>(stmt)) {
        if (s->initializer) compile(*s->initializer);
        else emit(OP_NIL, sp);
        if (current_->isScript && current_->scopeDepth == 0) {
            emit(OP_DEFINE_GLOBAL, sp);
            emitU16(addString(s->name), sp);
        } else {
            declareLocal(s->name, sp);
        }
        return;
    }
    if (const ConstStmt* s = dynamic_cast<const ConstStmt*>(stmt)) {
        if (!s->initializer) {
            error(sp, "const '" + s->name + "' requires an initializer");
            return;
        }
        compile(*s->initializer);
        if (current_->isScript && current_->scopeDepth == 0) {
            emit(OP_DEFINE_GLOBAL, sp);
            emitU16(addString(s->name), sp);
        } else {
            declareLocal(s->name, sp);
        }
        vm_.markConst(s->name);
        return;
    }
    if (const BlockStmt* s = dynamic_cast<const BlockStmt*>(stmt)) {
        beginScope();
        for (std::size_t i = 0; i < s->statements.size() && !failed_; ++i) {
            compile(*s->statements[i]);
        }
        endScope(sp);
        return;
    }
    if (const IfStmt* s = dynamic_cast<const IfStmt*>(stmt)) {
        compile(*s->condition);
        std::size_t thenJump = emitJump(OP_JUMP_IF_FALSE, sp);
        compile(*s->thenBranch);
        if (s->elseBranch) {
            std::size_t elseJump = emitJump(OP_JUMP, sp);
            patchJump(thenJump);
            compile(*s->elseBranch);
            patchJump(elseJump);
        } else {
            patchJump(thenJump);
        }
        return;
    }
    if (const WhileStmt* s = dynamic_cast<const WhileStmt*>(stmt)) {
        FnState::LoopCtx ctx;
        ctx.continueTarget = current_->chunk->code.size();
        std::size_t loopStart = ctx.continueTarget;
        current_->loops.push_back(ctx);
        compile(*s->condition);
        std::size_t exitJump = emitJump(OP_JUMP_IF_FALSE, sp);
        compile(*s->body);
        emit(OP_JUMP, sp);
        emitU32(static_cast<unsigned int>(loopStart), sp);
        patchJump(exitJump);
        // patch break jumps
        FnState::LoopCtx& done = current_->loops.back();
        for (std::size_t i = 0; i < done.breakJumps.size(); ++i) {
            patchJump(done.breakJumps[i]);
        }
        for (std::size_t i = 0; i < done.continueJumps.size(); ++i) {
            // patch to continueTarget
            unsigned int target = static_cast<unsigned int>(done.continueTarget);
            Chunk& c = *current_->chunk;
            std::size_t op = done.continueJumps[i];
            c.code[op] = static_cast<unsigned char>(target & 0xff);
            c.code[op + 1] = static_cast<unsigned char>((target >> 8) & 0xff);
            c.code[op + 2] = static_cast<unsigned char>((target >> 16) & 0xff);
            c.code[op + 3] = static_cast<unsigned char>((target >> 24) & 0xff);
        }
        current_->loops.pop_back();
        return;
    }
    if (const ForStmt* s = dynamic_cast<const ForStmt*>(stmt)) {
        beginScope();
        if (s->initializer) compile(*s->initializer);
        std::size_t loopStart = current_->chunk->code.size();
        std::size_t exitJump = 0;
        bool hasExit = false;
        if (s->condition) {
            compile(*s->condition);
            exitJump = emitJump(OP_JUMP_IF_FALSE, sp);
            hasExit = true;
        }
        FnState::LoopCtx ctx;
        // continue target will be set to increment position after body
        ctx.continueTarget = 0; // placeholder, patched below
        current_->loops.push_back(ctx);
        compile(*s->body);
        // continue jumps target here (increment)
        current_->loops.back().continueTarget = current_->chunk->code.size();
        if (s->increment) {
            compile(*s->increment);
            emit(OP_POP, sp);
        }
        emit(OP_JUMP, sp);
        emitU32(static_cast<unsigned int>(loopStart), sp);
        if (hasExit) patchJump(exitJump);
        // patch break jumps
        FnState::LoopCtx& done = current_->loops.back();
        for (std::size_t i = 0; i < done.breakJumps.size(); ++i) {
            patchJump(done.breakJumps[i]);
        }
        for (std::size_t i = 0; i < done.continueJumps.size(); ++i) {
            // patchJump expects the U32 operand position (what emitJump returns)
            unsigned int savedTarget = static_cast<unsigned int>(done.continueTarget);
            // temporarily patch using current code size? patchJump uses current size as target.
            // We need target = continueTarget, not current size. Use manual with correct offset.
            Chunk& c = *current_->chunk;
            std::size_t op = done.continueJumps[i];
            c.code[op] = static_cast<unsigned char>(savedTarget & 0xff);
            c.code[op + 1] = static_cast<unsigned char>((savedTarget >> 8) & 0xff);
            c.code[op + 2] = static_cast<unsigned char>((savedTarget >> 16) & 0xff);
            c.code[op + 3] = static_cast<unsigned char>((savedTarget >> 24) & 0xff);
        }
        current_->loops.pop_back();
        endScope(sp);
        return;
    }
    if (const ReturnStmt* s = dynamic_cast<const ReturnStmt*>(stmt)) {
        if (s->value) compile(*s->value);
        else emit(OP_NIL, sp);
        emit(OP_RETURN, sp);
        return;
    }
    if (const ThrowStmt* s = dynamic_cast<const ThrowStmt*>(stmt)) {
        compile(*s->value);
        emit(OP_THROW, sp);
        return;
    }
    if (const DeferStmt* s = dynamic_cast<const DeferStmt*>(stmt)) {
        const CallExpr* call = dynamic_cast<const CallExpr*>(s->call.get());
        if (!call) return; // parser already reported the error
        compile(*call->callee);
        for (std::size_t i = 0; i < call->arguments.size(); ++i)
            compile(*call->arguments[i]);
        emit(OP_DEFER, sp);
        emitU16(static_cast<unsigned int>(call->arguments.size()), sp);
        return;
    }
    if (const TryStmt* s = dynamic_cast<const TryStmt*>(stmt)) {
        emit(OP_PUSH_HANDLER, sp);
        std::size_t handlerOperand = current_->chunk->code.size();
        emitU32(0, sp);
        compile(*s->tryBlock);
        emit(OP_POP_HANDLER, sp);
        std::size_t endJump = emitJump(OP_JUMP, sp);
        unsigned int catchTarget = static_cast<unsigned int>(current_->chunk->code.size());
        Chunk& handlerChunk = *current_->chunk;
        handlerChunk.code[handlerOperand] = static_cast<unsigned char>(catchTarget & 0xff);
        handlerChunk.code[handlerOperand + 1] = static_cast<unsigned char>((catchTarget >> 8) & 0xff);
        handlerChunk.code[handlerOperand + 2] = static_cast<unsigned char>((catchTarget >> 16) & 0xff);
        handlerChunk.code[handlerOperand + 3] = static_cast<unsigned char>((catchTarget >> 24) & 0xff);
        beginScope();
        declareLocal(s->catchVar, sp);
        compile(*s->catchBlock);
        endScope(sp);
        // finally: endJump (the jump after the try block) lands here, so both
        // the try and catch paths run the finally block.
        patchJump(endJump);
        if (s->finallyBlock) {
            compile(*s->finallyBlock);
        }
        return;
    }
    if (const FunctionStmt* s = dynamic_cast<const FunctionStmt*>(stmt)) {
        compileFunction(s->name, s->params, s->defaultValues, s->body, sp,
                        false);
        if (failed_) return;
        if (current_->isScript && current_->scopeDepth == 0) {
            emit(OP_DEFINE_GLOBAL, sp);
            emitU16(addString(s->name), sp);
        } else {
            declareLocal(s->name, sp);
        }
        return;
    }
    if (const ClassStmt* s = dynamic_cast<const ClassStmt*>(stmt)) {
        compileClass(*s);
        return;
    }
    if (const EchoStmt* s = dynamic_cast<const EchoStmt*>(stmt)) {
        compile(*s->expr);
        emit(OP_ECHO, sp);
        return;
    }
    if (const ImportStmt* s = dynamic_cast<const ImportStmt*>(stmt)) {
        emit(OP_IMPORT, sp);
        emitU16(addString(s->path), sp);
        return;
    }
    if (dynamic_cast<const BreakStmt*>(stmt)) {
        if (!current_->switches.empty() &&
            current_->loops.size() == current_->switches.back().loopDepth) {
            std::size_t j = emitJump(OP_JUMP, sp);
            current_->switches.back().breakJumps.push_back(j);
            return;
        }
        if (current_->loops.empty()) { error(sp, "break outside loop"); return; }
        std::size_t j = emitJump(OP_JUMP, sp);
        current_->loops.back().breakJumps.push_back(j);
        return;
    }
    if (dynamic_cast<const ContinueStmt*>(stmt)) {
        if (current_->loops.empty()) { error(sp, "continue outside loop"); return; }
        std::size_t j = emitJump(OP_JUMP, sp);
        current_->loops.back().continueJumps.push_back(j);
        return;
    }
    if (const SwitchStmt* s = dynamic_cast<const SwitchStmt*>(stmt)) {
        // Keep the switch value in a hidden local instead of on the stack.
        // The old DUP-based version left [cond] on the stack on every matched
        // case and on `break`, corrupting the stack for following code.
        beginScope();
        compile(*s->condition);
        declareLocal("__switch_cond", sp);
        FnState::SwitchCtx switchCtx;
        switchCtx.loopDepth = current_->loops.size();
        current_->switches.push_back(switchCtx);

        auto loadCond = [&]() {
            VariableExpr value;
            value.name = "__switch_cond";
            value.span = sp;
            compile(value);
        };

        std::vector<std::size_t> endJumps;
        for (std::size_t i = 0; i < s->cases.size(); ++i) {
            const std::pair<ExprPtr, StmtPtr>& c = s->cases[i];
            loadCond();
            compile(*c.first);
            emit(OP_EQ, sp);
            std::size_t skipCase = emitJump(OP_JUMP_IF_FALSE, sp);
            compile(*c.second);
            endJumps.push_back(emitJump(OP_JUMP, sp));
            patchJump(skipCase);
        }
        if (s->defaultCase) compile(*s->defaultCase);

        FnState::SwitchCtx ctx = current_->switches.back();
        current_->switches.pop_back();

        // Every exit path (matched case, `break`, and fall-through) must pass
        // through the hidden local's POP or the stack drifts on the next loop
        // iteration. Route all jumps to the cleanup block, then over the
        // cleanup for paths that have already executed it.
        auto patchTo = [&](std::size_t operand, std::size_t target) {
            Chunk& c = *current_->chunk;
            unsigned int t = static_cast<unsigned int>(target);
            c.code[operand] = static_cast<unsigned char>(t & 0xff);
            c.code[operand + 1] = static_cast<unsigned char>((t >> 8) & 0xff);
            c.code[operand + 2] = static_cast<unsigned char>((t >> 16) & 0xff);
            c.code[operand + 3] = static_cast<unsigned char>((t >> 24) & 0xff);
        };
        std::size_t cleanupStart = current_->chunk->code.size();
        endScope(sp);
        std::size_t skipCleanup = emitJump(OP_JUMP, sp);
        patchJump(skipCleanup);
        for (std::size_t j : endJumps) patchTo(j, cleanupStart);
        for (std::size_t j : ctx.breakJumps) patchTo(j, cleanupStart);
        return;
    }
    error(sp, "unsupported statement");
}

void Compiler::compileLogical(const BinaryExpr& e) {
    Span sp = e.span;
    if (e.op == "&&") {
        compile(*e.left);
        std::size_t falseJump = emitJump(OP_JUMP_IF_FALSE, sp);
        compile(*e.right);
        emit(OP_TOBOOL, sp);
        std::size_t endJump = emitJump(OP_JUMP, sp);
        patchJump(falseJump);
        emit(OP_FALSE, sp);
        patchJump(endJump);
        return;
    }
    compile(*e.left);
    std::size_t trueJump = emitJump(OP_JUMP_IF_TRUE, sp);
    compile(*e.right);
    emit(OP_TOBOOL, sp);
    std::size_t endJump = emitJump(OP_JUMP, sp);
    patchJump(trueJump);
    emit(OP_TRUE, sp);
    patchJump(endJump);
}

void Compiler::compileBinary(const BinaryExpr& e) {
    if (e.op == "&&" || e.op == "||") {
        compileLogical(e);
        return;
    }
    Span sp = e.span;
    compile(*e.left);
    compile(*e.right);
    unsigned char opcode = 0;
    if (arithmeticOpcode(e.op, opcode)) {
        emit(opcode, sp);
        return;
    }
    error(sp, "unknown operator '" + e.op + "'");
}

void Compiler::compile(const Expr& exprRef) {
    const Expr* expr = &exprRef;
    Span sp = expr->span;

    if (const LiteralExpr* e = dynamic_cast<const LiteralExpr*>(expr)) {
        switch (e->kind) {
        case LiteralExpr::Kind::Nil:
            emit(OP_NIL, sp);
            return;
        case LiteralExpr::Kind::Bool:
            emit(e->boolValue ? OP_TRUE : OP_FALSE, sp);
            return;
        case LiteralExpr::Kind::Int: {
            emit(OP_CONST, sp);
            emitU16(addConstant(VmValue::makeInt(e->intValue)), sp);
            return;
        }
        case LiteralExpr::Kind::Float: {
            emit(OP_CONST, sp);
            emitU16(addConstant(VmValue::makeFloat(e->floatValue)), sp);
            return;
        }
        case LiteralExpr::Kind::String: {
            emit(OP_CONST, sp);
            emitU16(addConstant(
                        VmValue::makeObj(vm_.alloc<StringObj>(e->stringValue))),
                    sp);
            return;
        }
        }
        return;
    }
    if (const VariableExpr* e = dynamic_cast<const VariableExpr*>(expr)) {
        int local = resolveLocal(current_, e->name);
        if (local >= 0) {
            emit(OP_GET_LOCAL, sp);
            emitU16(static_cast<unsigned int>(local), sp);
            return;
        }
        int upvalue = resolveUpvalue(current_, e->name);
        if (upvalue >= 0) {
            emit(OP_GET_UPVALUE, sp);
            emitU16(static_cast<unsigned int>(upvalue), sp);
            return;
        }
        emit(OP_GET_GLOBAL, sp);
        emitU16(addString(e->name), sp);
        return;
    }
    if (dynamic_cast<const ThisExpr*>(expr)) {
        int local = resolveLocal(current_, "this");
        if (local >= 0) {
            emit(OP_GET_LOCAL, sp);
            emitU16(static_cast<unsigned int>(local), sp);
            return;
        }
        int upvalue = resolveUpvalue(current_, "this");
        if (upvalue >= 0) {
            emit(OP_GET_UPVALUE, sp);
            emitU16(static_cast<unsigned int>(upvalue), sp);
            return;
        }
        error(sp, "'this' can only be used inside a method");
        return;
    }
    if (const AssignExpr* e = dynamic_cast<const AssignExpr*>(expr)) {
        compile(*e->value);
        if (const VariableExpr* t =
                dynamic_cast<const VariableExpr*>(e->target.get())) {
            if (vm_.isConst(t->name)) {
                error(sp, "[E214] cannot assign to const variable '" +
                                      t->name + "'");
                return;
            }
            int local = resolveLocal(current_, t->name);
            if (local >= 0) {
                emit(OP_SET_LOCAL, sp);
                emitU16(static_cast<unsigned int>(local), sp);
                return;
            }
            int upvalue = resolveUpvalue(current_, t->name);
            if (upvalue >= 0) {
                emit(OP_SET_UPVALUE, sp);
                emitU16(static_cast<unsigned int>(upvalue), sp);
                return;
            }
            emit(OP_SET_GLOBAL, sp);
            emitU16(addString(t->name), sp);
            return;
        }
        if (const GetExpr* t = dynamic_cast<const GetExpr*>(e->target.get())) {
            compile(*t->object);
            emit(OP_SET_PROP, sp);
            emitU16(addString(t->name), sp);
            return;
        }
        if (const IndexExpr* t =
                dynamic_cast<const IndexExpr*>(e->target.get())) {
            compile(*t->object);
            compile(*t->index);
            emit(OP_SET_INDEX, sp);
            return;
        }
        error(sp, "invalid assignment target");
        return;
    }
    if (const BinaryExpr* e = dynamic_cast<const BinaryExpr*>(expr)) {
        compileBinary(*e);
        return;
    }
    if (const TypeofExpr* e = dynamic_cast<const TypeofExpr*>(expr)) {
        compile(*e->operand);
        emit(OP_TYPEOF, sp);
        return;
    }
    if (const UnaryExpr* e = dynamic_cast<const UnaryExpr*>(expr)) {
        compile(*e->operand);
        if (e->op == "!") {
            emit(OP_NOT, sp);
            return;
        }
        if (e->op == "-") {
            emit(OP_NEGATE, sp);
            return;
        }
        if (e->op == "~") {
            emit(OP_BIT_NOT, sp);
            return;
        }
        error(sp, "unknown unary operator '" + e->op + "'");
        return;
    }
    if (const CallExpr* e = dynamic_cast<const CallExpr*>(expr)) {
        if (e->arguments.size() > 255) {
            error(sp, "too many arguments (maximum 255)");
            return;
        }
        compile(*e->callee);
        for (std::size_t i = 0; i < e->arguments.size() && !failed_; ++i) {
            compile(*e->arguments[i]);
        }
        if (failed_) return;
        bool hasSpread = false;
        for (std::size_t i = 0; i < e->arguments.size(); ++i) {
            if (i < e->spreadArguments.size() && e->spreadArguments[i]) {
                hasSpread = true;
                break;
            }
        }
        if (!hasSpread && !e->optionalCall) {
            emit(OP_CALL, sp);
            emit(static_cast<unsigned char>(e->arguments.size()), sp);
            return;
        }
        // Extended call form: argc, one spread flag per argument, then the
        // optional-call flag. Both engines share the same desugared AST.
        emit(OP_CALL_SPREAD, sp);
        emit(static_cast<unsigned char>(e->arguments.size()), sp);
        for (std::size_t i = 0; i < e->arguments.size(); ++i) {
            const bool spread = i < e->spreadArguments.size() &&
                                e->spreadArguments[i];
            emit(static_cast<unsigned char>(spread ? 1 : 0), sp);
        }
        emit(static_cast<unsigned char>(e->optionalCall ? 1 : 0), sp);
        return;
    }
    if (const GetExpr* e = dynamic_cast<const GetExpr*>(expr)) {
        compile(*e->object);
        if (e->optional) emit(OP_GET_PROP_OPT, sp);
        else emit(OP_GET_PROP, sp);
        emitU16(addString(e->name), sp);
        return;
    }
    if (const IndexExpr* e = dynamic_cast<const IndexExpr*>(expr)) {
        compile(*e->object);
        compile(*e->index);
        emit(OP_GET_INDEX, sp);
        return;
    }
    if (const ArrayExpr* e = dynamic_cast<const ArrayExpr*>(expr)) {
        if (e->elements.size() > 0xffff) {
            error(sp, "array has too many elements");
            return;
        }
        for (std::size_t i = 0; i < e->elements.size() && !failed_; ++i) {
            compile(*e->elements[i]);
        }
        if (failed_) return;
        emit(OP_ARRAY, sp);
        emitU16(static_cast<unsigned int>(e->elements.size()), sp);
        return;
    }
    if (const NewExpr* e = dynamic_cast<const NewExpr*>(expr)) {
        if (e->arguments.size() > 255) {
            error(sp, "too many arguments (maximum 255)");
            return;
        }
        emit(OP_GET_CLASS, sp);
        emitU16(addString(e->className), sp);
        for (std::size_t i = 0; i < e->arguments.size() && !failed_; ++i) {
            compile(*e->arguments[i]);
        }
        if (failed_) return;
        emit(OP_NEW, sp);
        emit(static_cast<unsigned char>(e->arguments.size()), sp);
        return;
    }
    if (const TernaryExpr* e = dynamic_cast<const TernaryExpr*>(expr)) {
        compile(*e->condition);
        std::size_t falseJump = emitJump(OP_JUMP_IF_FALSE, sp);
        compile(*e->thenExpr);
        std::size_t endJump = emitJump(OP_JUMP, sp);
        patchJump(falseJump);
        compile(*e->elseExpr);
        patchJump(endJump);
        return;
    }
    if (const NullCoalesceExpr* e = dynamic_cast<const NullCoalesceExpr*>(expr)) {
        compile(*e->left);
        emit(OP_DUP, sp);
        std::size_t skipJump = emitJump(OP_JUMP_IF_NIL, sp); // nil -> right
        std::size_t endJump = emitJump(OP_JUMP, sp);            // non-nil -> end
        patchJump(skipJump);
        emit(OP_POP, sp); // remove left
        compile(*e->right);
        patchJump(endJump);
        return;
    }
    error(sp, "unsupported expression");
}

} // namespace apex3
