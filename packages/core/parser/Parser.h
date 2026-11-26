#ifndef APEX3_PARSER_PARSER_H
#define APEX3_PARSER_PARSER_H

#include <vector>

#include "ast/Ast.h"
#include "common/Diagnostics.h"
#include "common/Source.h"
#include "lexer/Token.h"

namespace apex3 {

// Recursive-descent parser for a single Apex3 code block.
//
// Recoverable syntax errors are reported through Diagnostics and the parser
// resynchronizes at the next statement boundary, so a single malformed line
// does not hide later problems (live-runtime philosophy).
class Parser {
public:
    Parser(const Source& source, Diagnostics& diagnostics, std::vector<Token> tokens);

    std::vector<StmtPtr> parseProgram();
    ExprPtr parseSingleExpression();

private:
    struct ParseError {};

    // statements
    std::vector<StmtPtr> parseBlock();
    StmtPtr declaration();
    StmtPtr statement();
    StmtPtr letStatement(bool consumeSemicolon);
    StmtPtr constStatement();
    StmtPtr functionStatement();
    StmtPtr classStatement();
    StmtPtr ifStatement();
    StmtPtr whileStatement();
    StmtPtr forStatement();
    StmtPtr forOfStatement(StmtPtr initializer, const Span& keywordSpan);
    StmtPtr returnStatement();
    StmtPtr deferStatement();
    StmtPtr blockStatement();
    StmtPtr expressionStatement();
    StmtPtr importStatement();
    StmtPtr throwStatement();
    StmtPtr tryStatement();
    StmtPtr breakStatement();
    StmtPtr continueStatement();
    StmtPtr switchStatement();
    StmtPtr switchCaseBody(const Span& span);
    MethodDecl parseMethod();

    // expressions
    ExprPtr expression();
    ExprPtr conditional();
    ExprPtr pipeline();
    ExprPtr assignment();
    ExprPtr logicalOr();
    ExprPtr logicalAnd();
    ExprPtr equality();
    ExprPtr bitwiseOr();
    ExprPtr bitwiseXor();
    ExprPtr bitwiseAnd();
    ExprPtr shift();
    ExprPtr comparison();
    ExprPtr range();
    ExprPtr power();
    ExprPtr term();
    ExprPtr factor();
    ExprPtr unary();
    ExprPtr call();
    ExprPtr primary();
    std::vector<ExprPtr> parseArguments();
    void parseArgumentsInto(std::vector<ExprPtr>& arguments,
                            std::vector<bool>& spread);

    // helpers
    bool isAtEnd() const;
    const Token& peek() const;
    const Token& previous() const;
    Token advance();
    bool check(TokenType type) const;
    bool checkKeyword(const char* keyword) const;
    bool match(TokenType type);
    bool matchKeyword(const char* keyword);
    Token consume(TokenType type, const std::string& message);
    Token consumeKeyword(const char* keyword, const std::string& message);
    void error(const Token& token, const std::string& message);
    void synchronize();

    const Source& source_;
    Diagnostics& diagnostics_;
    std::vector<Token> tokens_;
    std::size_t current_;
    int functionDepth_ = 0;
};

} // namespace apex3

#endif // APEX3_PARSER_PARSER_H
