#ifndef APEX3_LEXER_LEXER_H
#define APEX3_LEXER_LEXER_H

#include <vector>

#include "common/Diagnostics.h"
#include "common/Source.h"
#include "lexer/Token.h"

namespace apex3 {

// Converts a range of Apex3 source code into a token stream.
//
// The lexer operates on the full Source text but is bounded by `range`, so that
// token spans map directly onto real file offsets (accurate line/column in
// diagnostics). It never throws: malformed input is reported through
// Diagnostics and lexing continues, matching the live-runtime philosophy.
class Lexer {
public:
    Lexer(const Source& source, const Span& range, Diagnostics& diagnostics);

    std::vector<Token> tokenize();

private:
    char peek(int ahead = 0) const;
    bool atEnd() const;
    char advance();
    bool match(char expected);

    void scanToken();
    void add(TokenType type, int start, int end);
    void identifier(int start);
    void number(int start);
    void string(int start, char quote);
    // Lexes the expression inside `${ ... }` until the closing brace, which is
    // emitted as an InterpEnd token. Nested strings recurse through string().
    void interpolation();
    void lineComment();
    void blockComment(int start);

    void error(int offset, const std::string& message);

    const Source& source_;
    const std::string& text_;
    Diagnostics& diagnostics_;
    int start_;
    int end_;
    int pos_;
    std::vector<Token> tokens_;
};

} // namespace apex3

#endif // APEX3_LEXER_LEXER_H
