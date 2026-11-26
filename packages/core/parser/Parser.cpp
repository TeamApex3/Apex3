#include "parser/Parser.h"

#include <memory>

namespace apex3 {

namespace {

// Small AST constructors used by the control-flow desugarings (`for..of` and
// `switch`). Desugaring lets both engines reuse their existing, well-tested
// loop/branch machinery instead of adding engine-specific nodes or opcodes.
ExprPtr makeVariable(const std::string& name, const Span& span) {
    std::unique_ptr<VariableExpr> e(new VariableExpr());
    e->name = name;
    e->span = span;
    return e;
}

ExprPtr makeInt(long long value, const Span& span) {
    std::unique_ptr<LiteralExpr> e(new LiteralExpr());
    e->kind = LiteralExpr::Kind::Int;
    e->intValue = value;
    e->span = span;
    return e;
}

ExprPtr makeBinary(const std::string& op, ExprPtr left, ExprPtr right,
                   const Span& span) {
    std::unique_ptr<BinaryExpr> e(new BinaryExpr());
    e->op = op;
    e->left = std::move(left);
    e->right = std::move(right);
    e->span = span;
    return e;
}

ExprPtr makeAssign(ExprPtr target, ExprPtr value, const Span& span) {
    std::unique_ptr<AssignExpr> e(new AssignExpr());
    e->target = std::move(target);
    e->value = std::move(value);
    e->span = span;
    return e;
}

StmtPtr makeLet(const std::string& name, ExprPtr init, const Span& span) {
    std::unique_ptr<LetStmt> s(new LetStmt());
    s->name = name;
    s->initializer = std::move(init);
    s->span = span;
    return s;
}

} // namespace

Parser::Parser(const Source& source, Diagnostics& diagnostics,
               std::vector<Token> tokens)
    : source_(source), diagnostics_(diagnostics), tokens_(std::move(tokens)),
      current_(0) {
    if (tokens_.empty()) {
        Token eof;
        eof.type = TokenType::EndOfFile;
        tokens_.push_back(eof);
    }
}

// ------------------------------------------------------------------- helpers

bool Parser::isAtEnd() const { return peek().type == TokenType::EndOfFile; }

const Token& Parser::peek() const { return tokens_[current_]; }

const Token& Parser::previous() const {
    if (current_ == 0) return tokens_[0];
    return tokens_[current_ - 1];
}

Token Parser::advance() {
    if (!isAtEnd()) ++current_;
    if (current_ == 0) return tokens_[0];
    return tokens_[current_ - 1];
}

bool Parser::check(TokenType type) const {
    if (isAtEnd()) return type == TokenType::EndOfFile;
    return peek().type == type;
}

bool Parser::checkKeyword(const char* keyword) const {
    return peek().isKeyword(keyword);
}

bool Parser::match(TokenType type) {
    if (check(type)) {
        advance();
        return true;
    }
    return false;
}

bool Parser::matchKeyword(const char* keyword) {
    if (checkKeyword(keyword)) {
        advance();
        return true;
    }
    return false;
}

Token Parser::consume(TokenType type, const std::string& message) {
    if (check(type)) return advance();
    error(peek(), message);
    throw ParseError{};
}

Token Parser::consumeKeyword(const char* keyword, const std::string& message) {
    if (checkKeyword(keyword)) return advance();
    error(peek(), message);
    throw ParseError{};
}

void Parser::error(const Token& token, const std::string& message) {
    Span span = token.span;
    if (span.end <= span.start) span.end = span.start + 1;
    diagnostics_.report(Severity::Error, source_, span, message);
}

void Parser::synchronize() {
    if (!isAtEnd()) advance();
    while (!isAtEnd()) {
        if (previous().type == TokenType::Semicolon) return;
        if (peek().type == TokenType::RightBrace) return;
        if (peek().type == TokenType::Keyword) {
            const std::string& kw = peek().lexeme;
            if (kw == "class" || kw == "fn" || kw == "let" || kw == "for" ||
                kw == "if" || kw == "while" || kw == "return" ||
                kw == "defer") {
                return;
            }
        }
        advance();
    }
}

// ---------------------------------------------------------------- statements

std::vector<StmtPtr> Parser::parseProgram() {
    std::vector<StmtPtr> statements;
    while (!isAtEnd()) {
        try {
            StmtPtr statement = declaration();
            if (statement) statements.push_back(std::move(statement));
        } catch (ParseError&) {
            synchronize();
        }
    }
    return statements;
}

std::vector<StmtPtr> Parser::parseBlock() {
    std::vector<StmtPtr> statements;
    while (!check(TokenType::RightBrace) && !isAtEnd()) {
        try {
            StmtPtr statement = declaration();
            if (statement) statements.push_back(std::move(statement));
        } catch (ParseError&) {
            synchronize();
        }
    }
    consume(TokenType::RightBrace, "expected '}' after block");
    return statements;
}

StmtPtr Parser::declaration() {
    if (checkKeyword("let")) return letStatement(true);
    if (checkKeyword("const")) return constStatement();
    if (checkKeyword("fn")) return functionStatement();
    if (checkKeyword("class")) return classStatement();
    if (checkKeyword("import")) return importStatement();
    return statement();
}

StmtPtr Parser::statement() {
    if (checkKeyword("if")) return ifStatement();
    if (checkKeyword("while")) return whileStatement();
    if (checkKeyword("for")) return forStatement();
    if (checkKeyword("return")) return returnStatement();
    if (checkKeyword("defer")) return deferStatement();
    if (checkKeyword("throw")) return throwStatement();
    if (checkKeyword("break")) return breakStatement();
    if (checkKeyword("continue")) return continueStatement();
    if (checkKeyword("try")) return tryStatement();
    if (checkKeyword("switch")) return switchStatement();
    if (check(TokenType::LeftBrace)) return blockStatement();
    return expressionStatement();
}

StmtPtr Parser::throwStatement() {
    Token keyword = consumeKeyword("throw", "expected 'throw'");
    std::unique_ptr<ThrowStmt> stmt(new ThrowStmt());
    stmt->value = expression();
    stmt->span = Span::merge(keyword.span, stmt->value->span);
    consume(TokenType::Semicolon, "expected ';' after throw value");
    return stmt;
}

StmtPtr Parser::breakStatement() {
    Token keyword = consumeKeyword("break", "expected 'break'");
    StmtPtr stmt(new BreakStmt());
    stmt->span = keyword.span;
    if (check(TokenType::Semicolon)) advance();
    return stmt;
}

StmtPtr Parser::continueStatement() {
    Token keyword = consumeKeyword("continue", "expected 'continue'");
    StmtPtr stmt(new ContinueStmt());
    stmt->span = keyword.span;
    if (check(TokenType::Semicolon)) advance();
    return stmt;
}

StmtPtr Parser::letStatement(bool consumeSemicolon) {
    Token keyword = consumeKeyword("let", "expected 'let'");
    Token name =
        consume(TokenType::Identifier, "expected a variable name after 'let'");

    std::unique_ptr<LetStmt> stmt(new LetStmt());
    stmt->name = name.lexeme;
    stmt->span = keyword.span;

    if (match(TokenType::Assign)) {
        stmt->initializer = expression();
        stmt->span = Span::merge(keyword.span, stmt->initializer->span);
    }
    if (consumeSemicolon) {
        consume(TokenType::Semicolon, "expected ';' after variable declaration");
    }
    return stmt;
}

StmtPtr Parser::constStatement() {
    Token keyword = consumeKeyword("const", "expected 'const'");
    Token name =
        consume(TokenType::Identifier, "expected a variable name after 'const'");
    consume(TokenType::Assign, "expected '=' after const variable name");
    std::unique_ptr<ConstStmt> stmt(new ConstStmt());
    stmt->name = name.lexeme;
    stmt->initializer = expression();
    stmt->span = Span::merge(keyword.span, stmt->initializer->span);
    consume(TokenType::Semicolon, "expected ';' after const declaration");
    return stmt;
}

StmtPtr Parser::tryStatement() {
    Token keyword = consumeKeyword("try", "expected 'try'");
    std::unique_ptr<TryStmt> stmt(new TryStmt());
    stmt->span = keyword.span;
    stmt->tryBlock = blockStatement();
    consumeKeyword("catch", "expected 'catch' after try block");
    consume(TokenType::LeftParen, "expected '(' after 'catch'");
    Token var = consume(TokenType::Identifier, "expected a catch variable name");
    stmt->catchVar = var.lexeme;
    consume(TokenType::RightParen, "expected ')' after catch variable");
    stmt->catchBlock = blockStatement();
    if (checkKeyword("finally")) {
        consumeKeyword("finally", "expected 'finally'");
        stmt->finallyBlock = blockStatement();
    }
    return stmt;
}

StmtPtr Parser::switchStatement() {
    Token keyword = consumeKeyword("switch", "expected 'switch'");
    consume(TokenType::LeftParen, "expected '(' after 'switch'");
    ExprPtr condition = expression();
    consume(TokenType::RightParen, "expected ')' after switch condition");
    Span span = Span::merge(keyword.span, condition->span);
    consume(TokenType::LeftBrace, "expected '{' before switch body");

    std::vector<std::pair<ExprPtr, StmtPtr> > cases;
    StmtPtr defaultCase;
    while (!check(TokenType::RightBrace) && !isAtEnd()) {
        if (checkKeyword("case")) {
            consumeKeyword("case", "expected 'case'");
            ExprPtr value = expression();
            // Both `case 1: ...` and the older `case 1 { ... }` are accepted.
            if (check(TokenType::Colon)) advance();
            StmtPtr body = check(TokenType::LeftBrace)
                               ? blockStatement()
                               : switchCaseBody(value->span);
            cases.push_back({std::move(value), std::move(body)});
        } else if (checkKeyword("default")) {
            consumeKeyword("default", "expected 'default'");
            if (check(TokenType::Colon)) advance();
            defaultCase = check(TokenType::LeftBrace)
                              ? blockStatement()
                              : switchCaseBody(keyword.span);
        } else {
            error(peek(), "expected 'case', 'default', or '}' in switch body");
            synchronize();
            break;
        }
    }
    consume(TokenType::RightBrace, "expected '}' after switch body");

    // Desugar to an if/else chain inside a one-iteration loop. The loop gives
    // user `break` a target (leave the switch) and makes `continue` leave the
    // switch too, in both engines. No fall-through, matching the VM semantics.
    const std::string valueName = "__switch_v";
    const std::string onceName = "__switch_once";

    StmtPtr chain = std::move(defaultCase);
    for (std::size_t i = cases.size(); i-- > 0;) {
        std::unique_ptr<IfStmt> branch(new IfStmt());
        branch->span = cases[i].first->span;
        branch->condition = makeBinary("==", makeVariable(valueName, span),
                                       std::move(cases[i].first), span);
        branch->thenBranch = std::move(cases[i].second);
        branch->elseBranch = std::move(chain);
        chain = std::move(branch);
    }
    if (!chain) {
        std::unique_ptr<BlockStmt> empty(new BlockStmt());
        empty->span = span;
        chain = std::move(empty);
    }

    std::unique_ptr<ForStmt> once(new ForStmt());
    once->span = span;
    once->initializer = makeLet(onceName, makeInt(0, span), span);
    once->condition = makeBinary("<", makeVariable(onceName, span),
                                 makeInt(1, span), span);
    once->increment = makeAssign(
        makeVariable(onceName, span),
        makeBinary("+", makeVariable(onceName, span), makeInt(1, span), span),
        span);
    once->body = std::move(chain);

    std::unique_ptr<BlockStmt> outer(new BlockStmt());
    outer->span = span;
    outer->statements.push_back(makeLet(valueName, std::move(condition), span));
    outer->statements.push_back(std::move(once));
    return outer;
}

// Statements following a `case`/`default` label up to the next label or the
// closing brace. Wrapped in a block so SwitchStmt keeps its single-StmtPtr body.
StmtPtr Parser::switchCaseBody(const Span& span) {
    std::unique_ptr<BlockStmt> block(new BlockStmt());
    block->span = span;
    while (!check(TokenType::RightBrace) && !checkKeyword("case") &&
           !checkKeyword("default") && !isAtEnd()) {
        StmtPtr s = statement();
        if (!s) break;
        block->statements.push_back(std::move(s));
    }
    return block;
}

StmtPtr Parser::importStatement() {
    Token keyword = consumeKeyword("import", "expected 'import'");
    Token path =
        consume(TokenType::String, "expected a module path string after 'import'");

    std::unique_ptr<ImportStmt> stmt(new ImportStmt());
    stmt->path = path.text;
    stmt->span = keyword.span;

    consume(TokenType::Semicolon, "expected ';' after import");
    return stmt;
}

StmtPtr Parser::functionStatement() {
    Token keyword = consumeKeyword("fn", "expected 'fn'");
    Token name = consume(TokenType::Identifier, "expected a function name");

    std::unique_ptr<FunctionStmt> fn(new FunctionStmt());
    fn->name = name.lexeme;
    fn->span = keyword.span;

    consume(TokenType::LeftParen, "expected '(' after function name");
    if (!check(TokenType::RightParen)) {
        do {
            // Parse parameter name
            Token param =
                consume(TokenType::Identifier, "expected a parameter name");
            // Check for default value: name = expression
            ExprPtr defaultValue = nullptr;
            if (check(TokenType::Assign)) {
                advance(); // consume '='
                defaultValue = expression();
            }
            fn->params.push_back(param.lexeme);
            fn->defaultValues.push_back(std::move(defaultValue));
        } while (match(TokenType::Comma));
    }
    consume(TokenType::RightParen, "expected ')' after parameters");
    consume(TokenType::LeftBrace, "expected '{' before function body");
    ++functionDepth_;
    fn->body = parseBlock();
    --functionDepth_;
    return fn;
}

StmtPtr Parser::classStatement() {
    Token keyword = consumeKeyword("class", "expected 'class'");
    Token name = consume(TokenType::Identifier, "expected a class name");

    std::unique_ptr<ClassStmt> cls(new ClassStmt());
    cls->name = name.lexeme;
    cls->span = keyword.span;

    if (matchKeyword("extends")) {
        Token base = consume(TokenType::Identifier, "expected a base class name");
        cls->baseName = base.lexeme;
    }
    consume(TokenType::LeftBrace, "expected '{' before class body");
    while (!check(TokenType::RightBrace) && !isAtEnd()) {
        try {
            cls->methods.push_back(parseMethod());
        } catch (ParseError&) {
            synchronize();
        }
    }
    consume(TokenType::RightBrace, "expected '}' after class body");
    return cls;
}

MethodDecl Parser::parseMethod() {
    Token keyword = consumeKeyword("fn", "expected 'fn' in class body");
    Token name = consume(TokenType::Identifier, "expected a method name");

    MethodDecl method;
    method.name = name.lexeme;
    method.span = keyword.span;

    consume(TokenType::LeftParen, "expected '(' after method name");
    if (!check(TokenType::RightParen)) {
        do {
            Token param =
                consume(TokenType::Identifier, "expected a parameter name");
            method.params.push_back(param.lexeme);
        } while (match(TokenType::Comma));
    }
    consume(TokenType::RightParen, "expected ')' after parameters");
    consume(TokenType::LeftBrace, "expected '{' before method body");
    ++functionDepth_;
    method.body = parseBlock();
    --functionDepth_;
    return method;
}

StmtPtr Parser::ifStatement() {
    Token keyword = consumeKeyword("if", "expected 'if'");
    std::unique_ptr<IfStmt> stmt(new IfStmt());
    stmt->span = keyword.span;

    consume(TokenType::LeftParen, "expected '(' after 'if'");
    stmt->condition = expression();
    consume(TokenType::RightParen, "expected ')' after condition");
    stmt->thenBranch = statement();
    if (matchKeyword("else")) {
        stmt->elseBranch = statement();
    }
    return stmt;
}

StmtPtr Parser::whileStatement() {
    Token keyword = consumeKeyword("while", "expected 'while'");
    std::unique_ptr<WhileStmt> stmt(new WhileStmt());
    stmt->span = keyword.span;

    consume(TokenType::LeftParen, "expected '(' after 'while'");
    stmt->condition = expression();
    consume(TokenType::RightParen, "expected ')' after condition");
    stmt->body = statement();
    return stmt;
}

StmtPtr Parser::forStatement() {
    Token keyword = consumeKeyword("for", "expected 'for'");
    std::unique_ptr<ForStmt> stmt(new ForStmt());
    stmt->span = keyword.span;

    consume(TokenType::LeftParen, "expected '(' after 'for'");
    if (checkKeyword("let")) {
        stmt->initializer = letStatement(false);
    } else if (!check(TokenType::Semicolon)) {
        std::unique_ptr<ExprStmt> init(new ExprStmt());
        init->expr = expression();
        init->span = init->expr->span;
        stmt->initializer = std::move(init);
    }
    if (matchKeyword("of")) {
        return forOfStatement(std::move(stmt->initializer), keyword.span);
    }
    consume(TokenType::Semicolon, "expected ';' after for-initializer");
    if (!check(TokenType::Semicolon)) {
        stmt->condition = expression();
    }
    consume(TokenType::Semicolon, "expected ';' after for-condition");
    if (!check(TokenType::RightParen)) {
        stmt->increment = expression();
    }
    consume(TokenType::RightParen, "expected ')' after for-clauses");
    stmt->body = statement();
    return stmt;
}

// `for (let x of expr) body` is desugared into a block holding the iterable,
// the loop variable, and an ordinary index `for` loop. Both engines therefore
// use their existing loop machinery: `break` exits, `continue` advances to the
// next element (the increment clause), and scoping is unchanged. No new AST
// node or opcode is required, which guarantees identical behaviour.
StmtPtr Parser::forOfStatement(StmtPtr initializer, const Span& keywordSpan) {
    std::string name;
    Span varSpan = initializer ? initializer->span : keywordSpan;
    if (initializer) {
        if (const LetStmt* letStmt = dynamic_cast<const LetStmt*>(initializer.get())) {
            name = letStmt->name;
        } else if (const ExprStmt* es =
                       dynamic_cast<const ExprStmt*>(initializer.get())) {
            if (const VariableExpr* v =
                    dynamic_cast<const VariableExpr*>(es->expr.get())) {
                name = v->name;
            }
        }
    }
    if (name.empty()) {
        error(peek(), "expected a variable name before 'of' in for-of loop");
        while (!check(TokenType::RightParen) && !isAtEnd()) advance();
        if (check(TokenType::RightParen)) advance();
        std::unique_ptr<BlockStmt> dummy(new BlockStmt());
        dummy->span = keywordSpan;
        statement();
        return dummy;
    }

    ExprPtr iterable = expression();
    consume(TokenType::RightParen, "expected ')' after for-of iterable");
    StmtPtr body = statement();
    Span fullSpan = Span::merge(keywordSpan, body ? body->span : iterable->span);

    const std::string arrName = "__forof_arr";
    const std::string idxName = "__forof_i";

    std::unique_ptr<CallExpr> lenCall(new CallExpr());
    lenCall->callee = makeVariable("len", varSpan);
    lenCall->arguments.push_back(makeVariable(arrName, varSpan));
    lenCall->span = varSpan;

    // __forof_i < len(__forof_arr)
    ExprPtr condition = makeBinary("<", makeVariable(idxName, varSpan),
                                   std::move(lenCall), varSpan);
    // __forof_i = __forof_i + 1
    ExprPtr increment = makeAssign(
        makeVariable(idxName, varSpan),
        makeBinary("+", makeVariable(idxName, varSpan), makeInt(1, varSpan),
                   varSpan),
        varSpan);
    // x = __forof_arr[__forof_i]
    std::unique_ptr<IndexExpr> element(new IndexExpr());
    element->object = makeVariable(arrName, varSpan);
    element->index = makeVariable(idxName, varSpan);
    element->span = varSpan;
    ExprPtr bind = makeAssign(makeVariable(name, varSpan), std::move(element),
                              varSpan);

    std::unique_ptr<ExprStmt> bindStmt(new ExprStmt());
    bindStmt->expr = std::move(bind);
    bindStmt->span = varSpan;

    std::unique_ptr<BlockStmt> loopBody(new BlockStmt());
    loopBody->span = fullSpan;
    loopBody->statements.push_back(std::move(bindStmt));
    if (body) loopBody->statements.push_back(std::move(body));

    std::unique_ptr<ForStmt> loop(new ForStmt());
    loop->span = fullSpan;
    loop->initializer = makeLet(idxName, makeInt(0, varSpan), varSpan);
    loop->condition = std::move(condition);
    loop->increment = std::move(increment);
    loop->body = std::move(loopBody);

    std::unique_ptr<BlockStmt> outer(new BlockStmt());
    outer->span = fullSpan;
    outer->statements.push_back(makeLet(arrName, std::move(iterable), varSpan));
    outer->statements.push_back(
        makeLet(name, std::unique_ptr<Expr>(new LiteralExpr()), varSpan));
    outer->statements.push_back(std::move(loop));
    return outer;
}

StmtPtr Parser::returnStatement() {
    Token keyword = consumeKeyword("return", "expected 'return'");
    std::unique_ptr<ReturnStmt> stmt(new ReturnStmt());
    stmt->span = keyword.span;

    if (!check(TokenType::Semicolon)) {
        stmt->value = expression();
    }
    consume(TokenType::Semicolon, "expected ';' after return");
    return stmt;
}

StmtPtr Parser::deferStatement() {
    Token keyword = consumeKeyword("defer", "expected 'defer'");
    if (functionDepth_ == 0) {
        error(keyword, "defer can only be used inside a function");
        throw ParseError();
    }
    ExprPtr call = expression();
    if (!dynamic_cast<CallExpr*>(call.get())) {
        error(keyword, "defer expects a call expression");
        throw ParseError();
    }
    std::unique_ptr<DeferStmt> stmt(new DeferStmt());
    stmt->span = Span::merge(keyword.span, call->span);
    stmt->call = std::move(call);
    consume(TokenType::Semicolon, "expected ';' after defer");
    return stmt;
}

StmtPtr Parser::blockStatement() {
    Token brace = consume(TokenType::LeftBrace, "expected '{'");
    std::unique_ptr<BlockStmt> block(new BlockStmt());
    block->span = brace.span;
    block->statements = parseBlock();
    return block;
}

StmtPtr Parser::expressionStatement() {
    std::unique_ptr<ExprStmt> stmt(new ExprStmt());
    stmt->expr = expression();
    stmt->span = stmt->expr->span;
    consume(TokenType::Semicolon, "expected ';' after expression");
    return stmt;
}

// --------------------------------------------------------------- expressions

ExprPtr Parser::parseSingleExpression() {
    try {
        ExprPtr expr = expression();
        if (!isAtEnd()) {
            error(peek(), "unexpected token after expression");
        }
        return expr;
    } catch (ParseError&) {
        return ExprPtr();
    }
}

ExprPtr Parser::expression() { return assignment(); }

namespace {

bool isAssignableTarget(const Expr* expr) {
    return dynamic_cast<const VariableExpr*>(expr) != NULL ||
           dynamic_cast<const GetExpr*>(expr) != NULL ||
           dynamic_cast<const IndexExpr*>(expr) != NULL;
}

// Deep-clones any expression subtree. Compound assignment (`x op= v`) desugars
// to `x = x + v`, which needs the target twice; cloning keeps both engines on
// the identical AST, so evaluation order (including a repeated index/object
// subexpression) stays byte-identical between them.
ExprPtr cloneExpr(const Expr& e) {
    if (const LiteralExpr* v = dynamic_cast<const LiteralExpr*>(&e)) {
        std::unique_ptr<LiteralExpr> n(new LiteralExpr());
        n->kind = v->kind;
        n->boolValue = v->boolValue;
        n->intValue = v->intValue;
        n->floatValue = v->floatValue;
        n->stringValue = v->stringValue;
        n->span = v->span;
        return n;
    }
    if (const VariableExpr* v = dynamic_cast<const VariableExpr*>(&e)) {
        std::unique_ptr<VariableExpr> n(new VariableExpr());
        n->name = v->name;
        n->span = v->span;
        return n;
    }
    if (const ThisExpr* v = dynamic_cast<const ThisExpr*>(&e)) {
        std::unique_ptr<ThisExpr> n(new ThisExpr());
        n->span = v->span;
        return n;
    }
    if (const BinaryExpr* v = dynamic_cast<const BinaryExpr*>(&e)) {
        std::unique_ptr<BinaryExpr> n(new BinaryExpr());
        n->op = v->op;
        n->left = cloneExpr(*v->left);
        n->right = cloneExpr(*v->right);
        n->span = v->span;
        return n;
    }
    if (const UnaryExpr* v = dynamic_cast<const UnaryExpr*>(&e)) {
        std::unique_ptr<UnaryExpr> n(new UnaryExpr());
        n->op = v->op;
        n->operand = cloneExpr(*v->operand);
        n->span = v->span;
        return n;
    }
    if (const CallExpr* v = dynamic_cast<const CallExpr*>(&e)) {
        std::unique_ptr<CallExpr> n(new CallExpr());
        n->callee = cloneExpr(*v->callee);
        for (std::size_t i = 0; i < v->arguments.size(); ++i) {
            n->arguments.push_back(cloneExpr(*v->arguments[i]));
            const bool spread = i < v->spreadArguments.size() &&
                                v->spreadArguments[i];
            n->spreadArguments.push_back(spread);
        }
        n->optionalCall = v->optionalCall;
        n->span = v->span;
        return n;
    }
    if (const GetExpr* v = dynamic_cast<const GetExpr*>(&e)) {
        std::unique_ptr<GetExpr> n(new GetExpr());
        n->name = v->name;
        n->optional = v->optional;
        n->object = cloneExpr(*v->object);
        n->span = v->span;
        return n;
    }
    if (const IndexExpr* v = dynamic_cast<const IndexExpr*>(&e)) {
        std::unique_ptr<IndexExpr> n(new IndexExpr());
        n->object = cloneExpr(*v->object);
        n->index = cloneExpr(*v->index);
        n->span = v->span;
        return n;
    }
    if (const ArrayExpr* v = dynamic_cast<const ArrayExpr*>(&e)) {
        std::unique_ptr<ArrayExpr> n(new ArrayExpr());
        for (std::size_t i = 0; i < v->elements.size(); ++i) {
            n->elements.push_back(cloneExpr(*v->elements[i]));
        }
        n->span = v->span;
        return n;
    }
    if (const NewExpr* v = dynamic_cast<const NewExpr*>(&e)) {
        std::unique_ptr<NewExpr> n(new NewExpr());
        n->className = v->className;
        for (std::size_t i = 0; i < v->arguments.size(); ++i) {
            n->arguments.push_back(cloneExpr(*v->arguments[i]));
        }
        n->span = v->span;
        return n;
    }
    if (const AssignExpr* v = dynamic_cast<const AssignExpr*>(&e)) {
        std::unique_ptr<AssignExpr> n(new AssignExpr());
        n->target = cloneExpr(*v->target);
        n->value = cloneExpr(*v->value);
        n->span = v->span;
        return n;
    }
    return ExprPtr();
}

} // namespace

ExprPtr Parser::conditional() {
    ExprPtr expr = pipeline();
    // `??=` is handled in assignment(); leave the operator untouched here.
    const bool coalesceAssign =
        check(TokenType::Question) && current_ + 2 < tokens_.size() &&
        tokens_[current_ + 1].type == TokenType::Question &&
        tokens_[current_ + 2].type == TokenType::Assign;
    // Null coalescing: ??
    if (!coalesceAssign && check(TokenType::Question) &&
        current_ + 1 < tokens_.size() &&
        tokens_[current_ + 1].type == TokenType::Question) {
        advance(); // consume first '?'
        advance(); // consume second '?'
        ExprPtr right = conditional();
        std::unique_ptr<NullCoalesceExpr> node(new NullCoalesceExpr());
        node->span = Span::merge(expr->span, right->span);
        node->left = std::move(expr);
        node->right = std::move(right);
        return node;
    }
    // Ternary: ? :
    if (!coalesceAssign && check(TokenType::Question)) {
        advance(); // consume '?'
        ExprPtr thenExpr = expression();
        consume(TokenType::Colon, "expected ':' after ternary then-expression");
        ExprPtr elseExpr = conditional();
        std::unique_ptr<TernaryExpr> node(new TernaryExpr());
        node->span = Span::merge(expr->span, elseExpr->span);
        node->condition = std::move(expr);
        node->thenExpr = std::move(thenExpr);
        node->elseExpr = std::move(elseExpr);
        return node;
    }
    return expr;
}

ExprPtr Parser::pipeline() {
    ExprPtr expr = logicalOr();
    while (match(TokenType::Pipe)) {
        ExprPtr callee = logicalOr();
        std::unique_ptr<CallExpr> node(new CallExpr());
        node->span = Span::merge(expr->span, callee->span);
        node->callee = std::move(callee);
        node->arguments.push_back(std::move(expr));
        expr = std::move(node);
    }
    return expr;
}

ExprPtr Parser::assignment() {
    ExprPtr expr = conditional();
    if (match(TokenType::Assign)) {
        Token equals = previous();
        ExprPtr value = assignment();
        if (isAssignableTarget(expr.get())) {
            std::unique_ptr<AssignExpr> node(new AssignExpr());
            node->span = Span::merge(expr->span, value->span);
            node->target = std::move(expr);
            node->value = std::move(value);
            return node;
        }
        error(equals, "invalid assignment target");
    }
    // Compound assignment: `x op= v` parses as the explicit `x = x + v`, so
    // both engines run it through their ordinary reassignment paths.
    std::string compoundOp;
    if (match(TokenType::PlusAssign)) compoundOp = "+";
    else if (match(TokenType::MinusAssign)) compoundOp = "-";
    else if (match(TokenType::StarAssign)) compoundOp = "*";
    else if (match(TokenType::SlashAssign)) compoundOp = "/";
    else if (match(TokenType::PercentAssign)) compoundOp = "%";
    else if (match(TokenType::OrOrAssign)) compoundOp = "||";
    else if (match(TokenType::AndAndAssign)) compoundOp = "&&";
    if (!compoundOp.empty()) {
        Token equals = previous();
        ExprPtr value = assignment();
        if (!isAssignableTarget(expr.get())) {
            error(equals, "invalid assignment target");
        }
        ExprPtr left = cloneExpr(*expr);
        if (!left) return expr;
        ExprPtr combined;
        if (compoundOp == "||" || compoundOp == "&&") {
            // Preserve the original value: `x ||= v` is `x ? x : v`, not a
            // boolean assignment. Both branches already have evaluators in
            // the tree walker and the VM.
            ExprPtr other = cloneExpr(*expr);
            if (!other) return expr;
            std::unique_ptr<TernaryExpr> ternary(new TernaryExpr());
            ternary->span = Span::merge(expr->span, value->span);
            ternary->condition = std::move(left);
            if (compoundOp == "||") {
                ternary->thenExpr = std::move(other);
                ternary->elseExpr = std::move(value);
            } else {
                ternary->thenExpr = std::move(value);
                ternary->elseExpr = std::move(other);
            }
            combined = std::move(ternary);
        } else {
            std::unique_ptr<BinaryExpr> binary(new BinaryExpr());
            binary->span = Span::merge(expr->span, value->span);
            binary->op = compoundOp;
            binary->left = std::move(left);
            binary->right = std::move(value);
            combined = std::move(binary);
        }
        std::unique_ptr<AssignExpr> node(new AssignExpr());
        node->span = Span::merge(expr->span, combined->span);
        node->target = std::move(expr);
        node->value = std::move(combined);
        return node;
    }
    // Null-coalescing assignment (two '?' followed by '=') desugars to
    // `x = x ?? v`, so both
    // engines execute the same ordinary nodes (and evaluate x only for a nil
    // left-hand side), with no new runtime machinery.
    if (check(TokenType::Question) && current_ + 2 < tokens_.size() &&
        tokens_[current_ + 1].type == TokenType::Question &&
        tokens_[current_ + 2].type == TokenType::Assign) {
        advance(); // '?'
        advance(); // '?'
        advance(); // '='
        ExprPtr value = assignment();
        if (!isAssignableTarget(expr.get())) {
            error(previous(), "invalid assignment target");
            return expr;
        }
        ExprPtr left = cloneExpr(*expr);
        if (!left) return expr;
        std::unique_ptr<NullCoalesceExpr> coalesce(new NullCoalesceExpr());
        coalesce->span = Span::merge(left->span, value->span);
        coalesce->left = std::move(left);
        coalesce->right = std::move(value);
        std::unique_ptr<AssignExpr> node(new AssignExpr());
        node->span = Span::merge(expr->span, coalesce->span);
        node->target = std::move(expr);
        node->value = std::move(coalesce);
        return node;
    }
    return expr;
}

ExprPtr Parser::logicalOr() {
    ExprPtr expr = logicalAnd();
    while (match(TokenType::OrOr)) {
        std::string op = previous().lexeme;
        ExprPtr right = logicalAnd();
        std::unique_ptr<BinaryExpr> node(new BinaryExpr());
        node->span = Span::merge(expr->span, right->span);
        node->op = op;
        node->left = std::move(expr);
        node->right = std::move(right);
        expr = std::move(node);
    }
    return expr;
}

ExprPtr Parser::logicalAnd() {
    ExprPtr expr = bitwiseOr();
    while (match(TokenType::AndAnd)) {
        std::string op = previous().lexeme;
        ExprPtr right = bitwiseOr();
        std::unique_ptr<BinaryExpr> node(new BinaryExpr());
        node->span = Span::merge(expr->span, right->span);
        node->op = op;
        node->left = std::move(expr);
        node->right = std::move(right);
        expr = std::move(node);
    }
    return expr;
}

namespace {

ExprPtr makeBinary(ExprPtr left, const Token& op, ExprPtr right) {
    std::unique_ptr<BinaryExpr> node(new BinaryExpr());
    node->span = Span::merge(left->span, right->span);
    node->op = op.lexeme;
    node->left = std::move(left);
    node->right = std::move(right);
    return node;
}

} // namespace

ExprPtr Parser::equality() {
    ExprPtr expr = comparison();
    while (check(TokenType::EqualEqual) || check(TokenType::BangEqual) ||
           check(TokenType::StrictEqual) || check(TokenType::StrictBangEqual)) {
        Token op = advance();
        expr = makeBinary(std::move(expr), op, comparison());
    }
    return expr;
}

ExprPtr Parser::bitwiseOr() {
    ExprPtr expr = bitwiseXor();
    while (check(TokenType::BitOr)) {
        Token op = advance();
        expr = makeBinary(std::move(expr), op, bitwiseXor());
    }
    return expr;
}

ExprPtr Parser::bitwiseXor() {
    ExprPtr expr = bitwiseAnd();
    while (check(TokenType::BitXor)) {
        Token op = advance();
        expr = makeBinary(std::move(expr), op, bitwiseAnd());
    }
    return expr;
}

ExprPtr Parser::bitwiseAnd() {
    ExprPtr expr = equality();
    while (check(TokenType::BitAnd)) {
        Token op = advance();
        expr = makeBinary(std::move(expr), op, equality());
    }
    return expr;
}

ExprPtr Parser::comparison() {
    ExprPtr expr = shift();
    while (check(TokenType::Less) || check(TokenType::LessEqual) ||
           check(TokenType::Greater) || check(TokenType::GreaterEqual) ||
           check(TokenType::MatchOp) || checkKeyword("in") ||
           checkKeyword("instanceof")) {
        Token op = advance();
        expr = makeBinary(std::move(expr), op, shift());
    }
    return expr;
}

ExprPtr Parser::shift() {
    ExprPtr expr = range();
    while (check(TokenType::ShiftLeft) || check(TokenType::ShiftRight)) {
        Token op = advance();
        expr = makeBinary(std::move(expr), op, range());
    }
    return expr;
}

ExprPtr Parser::range() {
    ExprPtr expr = term();
    while (check(TokenType::RangeInclusive) ||
           check(TokenType::RangeExclusive)) {
        Token op = advance();
        expr = makeBinary(std::move(expr), op, term());
    }
    return expr;
}

ExprPtr Parser::power() {
    // `**` binds tighter than arithmetic, but looser than a leading unary
    // operator on the left: -2 ** 2 is -(2 ** 2). The exponent itself is a
    // full unary/power expression, which keeps ** right-associative.
    ExprPtr expr = call();
    if (check(TokenType::Power)) { // right-associative
        Token op = advance();
        expr = makeBinary(std::move(expr), op, unary());
    }
    return expr;
}

ExprPtr Parser::term() {
    ExprPtr expr = factor();
    while (check(TokenType::Plus) || check(TokenType::Minus)) {
        std::string op = advance().lexeme;
        ExprPtr right = factor();
        std::unique_ptr<BinaryExpr> node(new BinaryExpr());
        node->span = Span::merge(expr->span, right->span);
        node->op = op;
        node->left = std::move(expr);
        node->right = std::move(right);
        expr = std::move(node);
    }
    return expr;
}

ExprPtr Parser::factor() {
    ExprPtr expr = unary();
    while (check(TokenType::Star) || check(TokenType::Slash) ||
           check(TokenType::Percent)) {
        std::string op = advance().lexeme;
        ExprPtr right = unary();
        std::unique_ptr<BinaryExpr> node(new BinaryExpr());
        node->span = Span::merge(expr->span, right->span);
        node->op = op;
        node->left = std::move(expr);
        node->right = std::move(right);
        expr = std::move(node);
    }
    return expr;
}

ExprPtr Parser::unary() {
    if (checkKeyword("typeof")) {
        advance();
        ExprPtr operand = unary();
        std::unique_ptr<TypeofExpr> node(new TypeofExpr());
        node->span = Span::merge(previous().span, operand->span);
        node->operand = std::move(operand);
        return node;
    }
    if (check(TokenType::Bang) || check(TokenType::Minus) ||
        check(TokenType::BitNot)) {
        Token op = advance();
        ExprPtr operand = unary();
        std::unique_ptr<UnaryExpr> node(new UnaryExpr());
        node->span = Span::merge(op.span, operand->span);
        node->op = op.lexeme;
        node->operand = std::move(operand);
        return node;
    }
    return power();
}

ExprPtr Parser::call() {
    ExprPtr expr = primary();
    for (;;) {
        if (match(TokenType::LeftParen)) {
            Span calleeSpan = expr->span;
            std::unique_ptr<CallExpr> node(new CallExpr());
            node->callee = std::move(expr);
            parseArgumentsInto(node->arguments, node->spreadArguments);
            node->span = Span::merge(calleeSpan, previous().span);
            expr = std::move(node);
        } else if (check(TokenType::Question) && current_ + 2 < tokens_.size() &&
                   tokens_[current_ + 1].type == TokenType::Dot &&
                   tokens_[current_ + 2].type == TokenType::LeftParen) {
            advance(); // consume '?'
            advance(); // consume '.'
            consume(TokenType::LeftParen, "expected '(' after '?.'");
            Span calleeSpan = expr->span;
            std::unique_ptr<CallExpr> node(new CallExpr());
            node->callee = std::move(expr);
            node->optionalCall = true;
            parseArgumentsInto(node->arguments, node->spreadArguments);
            node->span = Span::merge(calleeSpan, previous().span);
            expr = std::move(node);
        } else if (check(TokenType::Question) && current_ + 1 < tokens_.size() &&
                   tokens_[current_ + 1].type == TokenType::Dot) {
            advance(); // consume '?'
            advance(); // consume '.'
            Token name =
                consume(TokenType::Identifier, "expected a property name after '?.'");
            std::unique_ptr<GetExpr> node(new GetExpr());
            node->span = Span::merge(expr->span, name.span);
            node->object = std::move(expr);
            node->name = name.lexeme;
            node->optional = true;
            expr = std::move(node);
        } else if (match(TokenType::Dot)) {
            Token name =
                consume(TokenType::Identifier, "expected a property name after '.'");
            std::unique_ptr<GetExpr> node(new GetExpr());
            node->span = Span::merge(expr->span, name.span);
            node->object = std::move(expr);
            node->name = name.lexeme;
            expr = std::move(node);
        } else if (match(TokenType::LeftBracket)) {
            ExprPtr index = expression();
            Token bracket =
                consume(TokenType::RightBracket, "expected ']' after index");
            std::unique_ptr<IndexExpr> node(new IndexExpr());
            node->span = Span::merge(expr->span, bracket.span);
            node->object = std::move(expr);
            node->index = std::move(index);
            expr = std::move(node);
        } else {
            break;
        }
    }
    return expr;
}

void Parser::parseArgumentsInto(std::vector<ExprPtr>& arguments,
                                std::vector<bool>& spread) {
    if (!check(TokenType::RightParen)) {
        do {
            const bool isSpread = match(TokenType::Ellipsis);
            arguments.push_back(expression());
            spread.push_back(isSpread);
        } while (match(TokenType::Comma));
    }
    consume(TokenType::RightParen, "expected ')' after arguments");
}

std::vector<ExprPtr> Parser::parseArguments() {
    std::vector<ExprPtr> arguments;
    std::vector<bool> spread;
    parseArgumentsInto(arguments, spread);
    return arguments;
}

ExprPtr Parser::primary() {
    if (match(TokenType::Number)) {
        const Token& tok = previous();
        std::unique_ptr<LiteralExpr> lit(new LiteralExpr());
        lit->span = tok.span;
        if (tok.isFloat) {
            lit->kind = LiteralExpr::Kind::Float;
            lit->floatValue = tok.number;
        } else {
            lit->kind = LiteralExpr::Kind::Int;
            lit->intValue = static_cast<long long>(tok.number);
        }
        return lit;
    }

    if (match(TokenType::String)) {
        const Token& tok = previous();
        std::unique_ptr<LiteralExpr> lit(new LiteralExpr());
        lit->span = tok.span;
        lit->kind = LiteralExpr::Kind::String;
        lit->stringValue = tok.text;
        return lit;
    }

    // "A${x}B" → pieces "A", x, "B" folded into a left-leaning `+` chain, so
    // both engines evaluate it through their ordinary binary-plus paths (and
    // the result is always a string because the chain starts with one).
    if (match(TokenType::StringOpen)) {
        Token first = previous();
        std::vector<ExprPtr> pieces;
        {
            std::unique_ptr<LiteralExpr> lit(new LiteralExpr());
            lit->span = first.span;
            lit->kind = LiteralExpr::Kind::String;
            lit->stringValue = first.text;
            pieces.push_back(std::move(lit));
        }
        for (;;) {
            pieces.push_back(assignment());
            consume(TokenType::InterpEnd, "expected '}' to end interpolation");
            if (match(TokenType::StringOpen)) {
                const Token& tok = previous();
                std::unique_ptr<LiteralExpr> lit(new LiteralExpr());
                lit->span = tok.span;
                lit->kind = LiteralExpr::Kind::String;
                lit->stringValue = tok.text;
                pieces.push_back(std::move(lit));
                continue;
            }
            if (match(TokenType::StringEnd)) {
                const Token& tok = previous();
                std::unique_ptr<LiteralExpr> lit(new LiteralExpr());
                lit->span = tok.span;
                lit->kind = LiteralExpr::Kind::String;
                lit->stringValue = tok.text;
                pieces.push_back(std::move(lit));
                break;
            }
            error(peek(), "expected string text after interpolation");
            break;
        }
        ExprPtr acc = std::move(pieces[0]);
        for (std::size_t i = 1; i < pieces.size(); ++i) {
            std::unique_ptr<BinaryExpr> node(new BinaryExpr());
            node->span = Span::merge(acc->span, pieces[i]->span);
            node->op = "+";
            node->left = std::move(acc);
            node->right = std::move(pieces[i]);
            acc = std::move(node);
        }
        return acc;
    }

    if (matchKeyword("true") || matchKeyword("false")) {
        const Token& tok = previous();
        std::unique_ptr<LiteralExpr> lit(new LiteralExpr());
        lit->span = tok.span;
        lit->kind = LiteralExpr::Kind::Bool;
        lit->boolValue = tok.lexeme == "true";
        return lit;
    }

    if (matchKeyword("nil")) {
        std::unique_ptr<LiteralExpr> lit(new LiteralExpr());
        lit->span = previous().span;
        lit->kind = LiteralExpr::Kind::Nil;
        return lit;
    }

    if (matchKeyword("this")) {
        std::unique_ptr<ThisExpr> node(new ThisExpr());
        node->span = previous().span;
        return node;
    }

    if (matchKeyword("new")) {
        Token keyword = previous();
        Token name = consume(TokenType::Identifier,
                             "expected a class name after 'new'");
        std::unique_ptr<NewExpr> node(new NewExpr());
        node->className = name.lexeme;
        node->span = keyword.span;
        consume(TokenType::LeftParen, "expected '(' after class name");
        node->arguments = parseArguments();
        return node;
    }

    if (match(TokenType::Identifier)) {
        const Token& tok = previous();
        std::unique_ptr<VariableExpr> node(new VariableExpr());
        node->span = tok.span;
        node->name = tok.lexeme;
        return node;
    }

    if (match(TokenType::LeftParen)) {
        ExprPtr expr = expression();
        consume(TokenType::RightParen, "expected ')' after expression");
        return expr;
    }

    if (match(TokenType::LeftBracket)) {
        Token bracket = previous();
        std::unique_ptr<ArrayExpr> node(new ArrayExpr());
        node->span = bracket.span;
        if (!check(TokenType::RightBracket)) {
            do {
                node->elements.push_back(expression());
            } while (match(TokenType::Comma));
        }
        Token close =
            consume(TokenType::RightBracket, "expected ']' after array elements");
        node->span = Span::merge(node->span, close.span);
        return node;
    }

    error(peek(), "expected an expression");
    throw ParseError{};
}

} // namespace apex3
