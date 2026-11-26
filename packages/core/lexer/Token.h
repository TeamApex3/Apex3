#ifndef APEX3_LEXER_TOKEN_H
#define APEX3_LEXER_TOKEN_H

#include <string>

#include "common/Source.h"

namespace apex3 {

enum class TokenType {
    // literals / identifiers
    Number,
    String,
    Identifier,
    Keyword,

    // string interpolation: "A${expr}B" lexes as
    // StringOpen("A") expr InterpEnd StringEnd("B"); a string starting with
    // the interpolation opens with StringOpen("") as well.
    StringOpen,
    StringEnd,
    InterpEnd,

    // grouping and punctuation
    LeftParen,
    RightParen,
    LeftBrace,
    RightBrace,
    LeftBracket,
    RightBracket,
    Comma,
    Dot,
    Semicolon,

    // operators
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Assign,
    PlusAssign,
    MinusAssign,
    StarAssign,
    SlashAssign,
    PercentAssign,
    Question,
    Colon,
    Arrow,
    EqualEqual,
    StrictEqual,
    BangEqual,
    StrictBangEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    AndAnd,
    OrOr,
    AndAndAssign,
    OrOrAssign,
    Bang,
    Power,
    MatchOp,
    Pipe,
    RangeInclusive,
    RangeExclusive,
    BitAnd,
    BitOr,
    BitXor,
    BitNot,
    ShiftLeft,
    ShiftRight,
    Ellipsis,

    // sentinel
    EndOfFile
};

const char* tokenTypeName(TokenType type);

struct Token {
    TokenType type = TokenType::EndOfFile;
    std::string lexeme; // raw text of the token
    Span span;

    // Number tokens.
    bool isFloat = false;
    double number = 0.0;

    // String tokens hold the decoded value in `text` (quotes and escapes done).
    std::string text;

    bool is(TokenType t) const { return type == t; }
    bool isKeyword(const char* keyword) const;
};

} // namespace apex3

#endif // APEX3_LEXER_TOKEN_H
