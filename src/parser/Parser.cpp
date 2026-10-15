#include "parser/Parser.h"

#include <memory>

namespace apex3 {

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
                kw == "if" || kw == "while" || kw == "return") {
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
    if (checkKeyword("throw")) return throwStatement();
    if (checkKeyword("try")) return tryStatement();
    if (check(TokenType::LeftBrace)) return blockStatement();
    return expressionStatement();
}

StmtPtr Parser::throwStatement() {
    Token keyword = consumeKeyword("throw", "expected 'throw'");
    std::unique_ptr<ThrowStmt> stmt(new ThrowStmt());
    stmt->value = expression();
    stmt->span = Span::merge(keyword.span, stmt->value->span);
    consume(TokenType::Semicolon, "expected ';' after throw value");
    return std::move(stmt);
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
    return std::move(stmt);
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
    return std::move(stmt);
}

StmtPtr Parser::importStatement() {
    Token keyword = consumeKeyword("import", "expected 'import'");
    Token path =
        consume(TokenType::String, "expected a module path string after 'import'");

    std::unique_ptr<ImportStmt> stmt(new ImportStmt());
    stmt->path = path.text;
    stmt->span = keyword.span;

    consume(TokenType::Semicolon, "expected ';' after import");
    return std::move(stmt);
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
            Token param =
                consume(TokenType::Identifier, "expected a parameter name");
            fn->params.push_back(param.lexeme);
        } while (match(TokenType::Comma));
    }
    consume(TokenType::RightParen, "expected ')' after parameters");
    consume(TokenType::LeftBrace, "expected '{' before function body");
    fn->body = parseBlock();
    return std::move(fn);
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
    return std::move(cls);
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
    method.body = parseBlock();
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
    return std::move(stmt);
}

StmtPtr Parser::whileStatement() {
    Token keyword = consumeKeyword("while", "expected 'while'");
    std::unique_ptr<WhileStmt> stmt(new WhileStmt());
    stmt->span = keyword.span;

    consume(TokenType::LeftParen, "expected '(' after 'while'");
    stmt->condition = expression();
    consume(TokenType::RightParen, "expected ')' after condition");
    stmt->body = statement();
    return std::move(stmt);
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
    return std::move(stmt);
}

StmtPtr Parser::returnStatement() {
    Token keyword = consumeKeyword("return", "expected 'return'");
    std::unique_ptr<ReturnStmt> stmt(new ReturnStmt());
    stmt->span = keyword.span;

    if (!check(TokenType::Semicolon)) {
        stmt->value = expression();
    }
    consume(TokenType::Semicolon, "expected ';' after return");
    return std::move(stmt);
}

StmtPtr Parser::blockStatement() {
    Token brace = consume(TokenType::LeftBrace, "expected '{'");
    std::unique_ptr<BlockStmt> block(new BlockStmt());
    block->span = brace.span;
    block->statements = parseBlock();
    return std::move(block);
}

StmtPtr Parser::expressionStatement() {
    std::unique_ptr<ExprStmt> stmt(new ExprStmt());
    stmt->expr = expression();
    stmt->span = stmt->expr->span;
    consume(TokenType::Semicolon, "expected ';' after expression");
    return std::move(stmt);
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
        return std::move(n);
    }
    if (const VariableExpr* v = dynamic_cast<const VariableExpr*>(&e)) {
        std::unique_ptr<VariableExpr> n(new VariableExpr());
        n->name = v->name;
        n->span = v->span;
        return std::move(n);
    }
    if (const ThisExpr* v = dynamic_cast<const ThisExpr*>(&e)) {
        std::unique_ptr<ThisExpr> n(new ThisExpr());
        n->span = v->span;
        return std::move(n);
    }
    if (const BinaryExpr* v = dynamic_cast<const BinaryExpr*>(&e)) {
        std::unique_ptr<BinaryExpr> n(new BinaryExpr());
        n->op = v->op;
        n->left = cloneExpr(*v->left);
        n->right = cloneExpr(*v->right);
        n->span = v->span;
        return std::move(n);
    }
    if (const UnaryExpr* v = dynamic_cast<const UnaryExpr*>(&e)) {
        std::unique_ptr<UnaryExpr> n(new UnaryExpr());
        n->op = v->op;
        n->operand = cloneExpr(*v->operand);
        n->span = v->span;
        return std::move(n);
    }
    if (const CallExpr* v = dynamic_cast<const CallExpr*>(&e)) {
        std::unique_ptr<CallExpr> n(new CallExpr());
        n->callee = cloneExpr(*v->callee);
        for (std::size_t i = 0; i < v->arguments.size(); ++i) {
            n->arguments.push_back(cloneExpr(*v->arguments[i]));
        }
        n->span = v->span;
        return std::move(n);
    }
    if (const GetExpr* v = dynamic_cast<const GetExpr*>(&e)) {
        std::unique_ptr<GetExpr> n(new GetExpr());
        n->name = v->name;
        n->object = cloneExpr(*v->object);
        n->span = v->span;
        return std::move(n);
    }
    if (const IndexExpr* v = dynamic_cast<const IndexExpr*>(&e)) {
        std::unique_ptr<IndexExpr> n(new IndexExpr());
        n->object = cloneExpr(*v->object);
        n->index = cloneExpr(*v->index);
        n->span = v->span;
        return std::move(n);
    }
    if (const ArrayExpr* v = dynamic_cast<const ArrayExpr*>(&e)) {
        std::unique_ptr<ArrayExpr> n(new ArrayExpr());
        for (std::size_t i = 0; i < v->elements.size(); ++i) {
            n->elements.push_back(cloneExpr(*v->elements[i]));
        }
        n->span = v->span;
        return std::move(n);
    }
    if (const NewExpr* v = dynamic_cast<const NewExpr*>(&e)) {
        std::unique_ptr<NewExpr> n(new NewExpr());
        n->className = v->className;
        for (std::size_t i = 0; i < v->arguments.size(); ++i) {
            n->arguments.push_back(cloneExpr(*v->arguments[i]));
        }
        n->span = v->span;
        return std::move(n);
    }
    if (const AssignExpr* v = dynamic_cast<const AssignExpr*>(&e)) {
        std::unique_ptr<AssignExpr> n(new AssignExpr());
        n->target = cloneExpr(*v->target);
        n->value = cloneExpr(*v->value);
        n->span = v->span;
        return std::move(n);
    }
    return ExprPtr();
}

} // namespace

ExprPtr Parser::assignment() {
    ExprPtr expr = logicalOr();
    if (match(TokenType::Assign)) {
        Token equals = previous();
        ExprPtr value = assignment();
        if (isAssignableTarget(expr.get())) {
            std::unique_ptr<AssignExpr> node(new AssignExpr());
            node->span = Span::merge(expr->span, value->span);
            node->target = std::move(expr);
            node->value = std::move(value);
            return std::move(node);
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
    if (!compoundOp.empty()) {
        Token equals = previous();
        ExprPtr value = assignment();
        if (!isAssignableTarget(expr.get())) {
            error(equals, "invalid assignment target");
        }
        ExprPtr left = cloneExpr(*expr);
        if (!left) return expr;
        std::unique_ptr<BinaryExpr> combined(new BinaryExpr());
        combined->span = Span::merge(expr->span, value->span);
        combined->op = compoundOp;
        combined->left = std::move(left);
        combined->right = std::move(value);
        std::unique_ptr<AssignExpr> node(new AssignExpr());
        node->span = Span::merge(expr->span, combined->span);
        node->target = std::move(expr);
        node->value = std::move(combined);
        return std::move(node);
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
    ExprPtr expr = equality();
    while (match(TokenType::AndAnd)) {
        std::string op = previous().lexeme;
        ExprPtr right = equality();
        std::unique_ptr<BinaryExpr> node(new BinaryExpr());
        node->span = Span::merge(expr->span, right->span);
        node->op = op;
        node->left = std::move(expr);
        node->right = std::move(right);
        expr = std::move(node);
    }
    return expr;
}

ExprPtr Parser::equality() {
    ExprPtr expr = comparison();
    while (check(TokenType::EqualEqual) || check(TokenType::BangEqual)) {
        std::string op = advance().lexeme;
        ExprPtr right = comparison();
        std::unique_ptr<BinaryExpr> node(new BinaryExpr());
        node->span = Span::merge(expr->span, right->span);
        node->op = op;
        node->left = std::move(expr);
        node->right = std::move(right);
        expr = std::move(node);
    }
    return expr;
}

ExprPtr Parser::comparison() {
    ExprPtr expr = term();
    while (check(TokenType::Less) || check(TokenType::LessEqual) ||
           check(TokenType::Greater) || check(TokenType::GreaterEqual)) {
        std::string op = advance().lexeme;
        ExprPtr right = term();
        std::unique_ptr<BinaryExpr> node(new BinaryExpr());
        node->span = Span::merge(expr->span, right->span);
        node->op = op;
        node->left = std::move(expr);
        node->right = std::move(right);
        expr = std::move(node);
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
    if (check(TokenType::Bang) || check(TokenType::Minus)) {
        Token op = advance();
        ExprPtr operand = unary();
        std::unique_ptr<UnaryExpr> node(new UnaryExpr());
        node->span = Span::merge(op.span, operand->span);
        node->op = op.lexeme;
        node->operand = std::move(operand);
        return std::move(node);
    }
    return call();
}

ExprPtr Parser::call() {
    ExprPtr expr = primary();
    for (;;) {
        if (match(TokenType::LeftParen)) {
            Span calleeSpan = expr->span;
            std::unique_ptr<CallExpr> node(new CallExpr());
            node->callee = std::move(expr);
            node->arguments = parseArguments();
            node->span = Span::merge(calleeSpan, previous().span);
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

std::vector<ExprPtr> Parser::parseArguments() {
    std::vector<ExprPtr> arguments;
    if (!check(TokenType::RightParen)) {
        do {
            arguments.push_back(expression());
        } while (match(TokenType::Comma));
    }
    consume(TokenType::RightParen, "expected ')' after arguments");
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
        return std::move(lit);
    }

    if (match(TokenType::String)) {
        const Token& tok = previous();
        std::unique_ptr<LiteralExpr> lit(new LiteralExpr());
        lit->span = tok.span;
        lit->kind = LiteralExpr::Kind::String;
        lit->stringValue = tok.text;
        return std::move(lit);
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
        return std::move(lit);
    }

    if (matchKeyword("nil")) {
        std::unique_ptr<LiteralExpr> lit(new LiteralExpr());
        lit->span = previous().span;
        lit->kind = LiteralExpr::Kind::Nil;
        return std::move(lit);
    }

    if (matchKeyword("this")) {
        std::unique_ptr<ThisExpr> node(new ThisExpr());
        node->span = previous().span;
        return std::move(node);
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
        return std::move(node);
    }

    if (match(TokenType::Identifier)) {
        const Token& tok = previous();
        std::unique_ptr<VariableExpr> node(new VariableExpr());
        node->span = tok.span;
        node->name = tok.lexeme;
        return std::move(node);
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
        return std::move(node);
    }

    error(peek(), "expected an expression");
    throw ParseError{};
}

} // namespace apex3
