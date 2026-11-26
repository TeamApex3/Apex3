#include "lexer/Lexer.h"

#include <cctype>
#include <cstdlib>

namespace apex3 {

namespace {

bool isIdentStart(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool isIdentPart(char c) {
    return isIdentStart(c) || (c >= '0' && c <= '9');
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

bool isKeywordText(const std::string& s) {
    return s == "let" || s == "fn" || s == "if" || s == "else" ||
           s == "while" || s == "for" || s == "return" || s == "class" ||
           s == "new" || s == "this" || s == "true" || s == "false" ||
           s == "nil" || s == "extends" || s == "import" ||
           s == "try" || s == "catch" || s == "throw" ||
           s == "break" || s == "continue" || s == "switch" || s == "case" ||
           s == "default" || s == "in" || s == "of" ||
           s == "finally" || s == "const" || s == "typeof" || s == "instanceof" ||
           s == "defer";
}

} // namespace

const char* tokenTypeName(TokenType type) {
    switch (type) {
    case TokenType::Number: return "number";
    case TokenType::String: return "string";
    case TokenType::StringOpen: return "string";
    case TokenType::StringEnd: return "string";
    case TokenType::InterpEnd: return "}";
    case TokenType::Identifier: return "identifier";
    case TokenType::Keyword: return "keyword";
    case TokenType::LeftParen: return "(";
    case TokenType::RightParen: return ")";
    case TokenType::LeftBrace: return "{";
    case TokenType::RightBrace: return "}";
    case TokenType::LeftBracket: return "[";
    case TokenType::RightBracket: return "]";
    case TokenType::Comma: return ",";
    case TokenType::Dot: return ".";
    case TokenType::Semicolon: return ";";
    case TokenType::Plus: return "+";
    case TokenType::Minus: return "-";
    case TokenType::Star: return "*";
    case TokenType::Slash: return "/";
    case TokenType::Percent: return "%";
    case TokenType::Assign: return "=";
    case TokenType::PlusAssign: return "+=";
    case TokenType::MinusAssign: return "-=";
    case TokenType::StarAssign: return "*=";
    case TokenType::SlashAssign: return "/=";
    case TokenType::PercentAssign: return "%=";
    case TokenType::Question: return "?";
    case TokenType::Colon: return ":";
    case TokenType::Arrow: return "=>";
    case TokenType::EqualEqual: return "==";
    case TokenType::StrictEqual: return "===";
    case TokenType::BangEqual: return "!=";
    case TokenType::StrictBangEqual: return "!==";
    case TokenType::Less: return "<";
    case TokenType::LessEqual: return "<=";
    case TokenType::Greater: return ">";
    case TokenType::GreaterEqual: return ">=";
    case TokenType::AndAnd: return "&&";
    case TokenType::OrOr: return "||";
    case TokenType::AndAndAssign: return "&&=";
    case TokenType::OrOrAssign: return "||=";
    case TokenType::Bang: return "!";
    case TokenType::Power: return "**";
    case TokenType::MatchOp: return "~=";
    case TokenType::Pipe: return "|>";
    case TokenType::RangeInclusive: return "..";
    case TokenType::RangeExclusive: return "..<";
    case TokenType::BitAnd: return "&";
    case TokenType::BitOr: return "|";
    case TokenType::BitXor: return "^";
    case TokenType::BitNot: return "~";
    case TokenType::ShiftLeft: return "<<";
    case TokenType::ShiftRight: return ">>";
    case TokenType::Ellipsis: return "...";
    case TokenType::EndOfFile: return "end of file";
    }
    return "?";
}

bool Token::isKeyword(const char* keyword) const {
    return type == TokenType::Keyword && lexeme == keyword;
}

Lexer::Lexer(const Source& source, const Span& range, Diagnostics& diagnostics)
    : source_(source), text_(source.text()), diagnostics_(diagnostics),
      start_(range.start), end_(range.end), pos_(range.start) {
    if (start_ < 0) start_ = 0;
    if (end_ > static_cast<int>(text_.size())) end_ = static_cast<int>(text_.size());
    if (end_ < start_) end_ = start_;
    // Skip a UTF-8 BOM at the very start of a file (Windows editors add it).
    if (start_ == 0 && end_ - start_ >= 3 &&
        static_cast<unsigned char>(text_[0]) == 0xEF &&
        static_cast<unsigned char>(text_[1]) == 0xBB &&
        static_cast<unsigned char>(text_[2]) == 0xBF) {
        start_ = 3;
        if (pos_ < start_) pos_ = start_;
    }
}

char Lexer::peek(int ahead) const {
    int index = pos_ + ahead;
    if (index < start_ || index >= end_) return '\0';
    return text_[static_cast<std::size_t>(index)];
}

bool Lexer::atEnd() const { return pos_ >= end_; }

char Lexer::advance() {
    return text_[static_cast<std::size_t>(pos_++)];
}

bool Lexer::match(char expected) {
    if (atEnd()) return false;
    if (text_[static_cast<std::size_t>(pos_)] != expected) return false;
    ++pos_;
    return true;
}

void Lexer::add(TokenType type, int start, int end) {
    Token token;
    token.type = type;
    token.lexeme = text_.substr(static_cast<std::size_t>(start),
                                static_cast<std::size_t>(end - start));
    token.span = Span(start, end);
    tokens_.push_back(token);
}

void Lexer::error(int offset, const std::string& message) {
    diagnostics_.report(Severity::Error, source_, Span(offset, offset + 1), message);
}

void Lexer::identifier(int start) {
    while (isIdentPart(peek())) advance();
    int finish = pos_;
    Token token;
    token.lexeme = text_.substr(static_cast<std::size_t>(start),
                                static_cast<std::size_t>(finish - start));
    token.span = Span(start, finish);
    token.type = isKeywordText(token.lexeme) ? TokenType::Keyword
                                             : TokenType::Identifier;
    tokens_.push_back(token);
}

void Lexer::number(int start) {
    while (isDigit(peek())) advance();

    bool isFloat = false;
    if (peek() == '.' && isDigit(peek(1))) {
        isFloat = true;
        advance();
        while (isDigit(peek())) advance();
    }

    int finish = pos_;
    Token token;
    token.type = TokenType::Number;
    token.lexeme = text_.substr(static_cast<std::size_t>(start),
                                static_cast<std::size_t>(finish - start));
    token.span = Span(start, finish);
    token.isFloat = isFloat;
    token.number = std::strtod(token.lexeme.c_str(), nullptr);
    tokens_.push_back(token);
}

void Lexer::string(int start, char quote) {
    std::string value;
    bool interpolated = false;
    for (;;) {
        while (!atEnd() && peek() != quote) {
            char c = advance();
            if (c == '\\' && !atEnd()) {
                char escaped = advance();
                switch (escaped) {
                case 'n': value.push_back('\n'); break;
                case 't': value.push_back('\t'); break;
                case 'r': value.push_back('\r'); break;
                case '0': value.push_back('\0'); break;
                case '\\': value.push_back('\\'); break;
                case '\'': value.push_back('\''); break;
                case '"': value.push_back('"'); break;
                default: value.push_back(escaped); break;
                }
            } else if (c == '$' && peek() == '{') {
                advance(); // consume '{'
                // Emit the literal collected so far as an opening part and
                // lex the embedded expression (\\${ stays a literal "$").
                Token token;
                token.type = TokenType::StringOpen;
                token.lexeme = text_.substr(static_cast<std::size_t>(start),
                                            static_cast<std::size_t>(pos_ - start));
                token.span = Span(start, pos_);
                token.text = value;
                tokens_.push_back(token);
                interpolated = true;
                value.clear();
                interpolation();
                start = pos_; // the next literal part starts after '}'
            } else {
                value.push_back(c);
            }
        }

        if (atEnd()) {
            error(start, "unterminated string literal");
            return;
        }
        advance(); // closing quote
        int finish = pos_;

        Token token;
        token.type = interpolated ? TokenType::StringEnd : TokenType::String;
        token.lexeme = text_.substr(static_cast<std::size_t>(start),
                                    static_cast<std::size_t>(finish - start));
        token.span = Span(start, finish);
        token.text = value;
        tokens_.push_back(token);
        return;
    }
}

void Lexer::interpolation() {
    while (!atEnd()) {
        // tokenize() skips whitespace itself, so replicate it here because
        // interpolation() feeds scanToken() directly.
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance();
            continue;
        }
        if (c == '}') {
            int closeStart = pos_;
            advance();
            add(TokenType::InterpEnd, closeStart, pos_);
            return;
        }
        scanToken();
    }
    error(pos_ - 1 < 0 ? 0 : pos_ - 1, "unterminated string interpolation");
}

void Lexer::lineComment() {
    while (!atEnd() && peek() != '\n') advance();
}

void Lexer::blockComment(int start) {
    while (!atEnd()) {
        if (peek() == '*' && peek(1) == '/') {
            advance();
            advance();
            return;
        }
        advance();
    }
    error(start, "unterminated block comment");
}

void Lexer::scanToken() {
    int start = pos_;
    char c = advance();

    switch (c) {
    case '(': add(TokenType::LeftParen, start, pos_); return;
    case ')': add(TokenType::RightParen, start, pos_); return;
    case '{': add(TokenType::LeftBrace, start, pos_); return;
    case '}': add(TokenType::RightBrace, start, pos_); return;
    case '[': add(TokenType::LeftBracket, start, pos_); return;
    case ']': add(TokenType::RightBracket, start, pos_); return;
    case ',': add(TokenType::Comma, start, pos_); return;
    case '.':
        if (peek() == '.' && peek(1) == '.') {
            advance(); advance(); // consume the remaining two dots
            add(TokenType::Ellipsis, start, pos_);
            return;
        }
        if (peek() == '.') {
            advance();
            if (match('<')) {
                add(TokenType::RangeExclusive, start, pos_);
            } else {
                add(TokenType::RangeInclusive, start, pos_);
            }
            return;
        }
        add(TokenType::Dot, start, pos_);
        return;
    case ';': add(TokenType::Semicolon, start, pos_); return;
    case '+':
        if (match('=')) { add(TokenType::PlusAssign, start, pos_); return; }
        add(TokenType::Plus, start, pos_);
        return;
    case '-':
        if (match('=')) { add(TokenType::MinusAssign, start, pos_); return; }
        add(TokenType::Minus, start, pos_);
        return;
    case '*':
        if (match('*')) { add(TokenType::Power, start, pos_); return; }
        if (match('=')) { add(TokenType::StarAssign, start, pos_); return; }
        add(TokenType::Star, start, pos_);
        return;
    case '%':
        if (match('=')) { add(TokenType::PercentAssign, start, pos_); return; }
        add(TokenType::Percent, start, pos_);
        return;

    case '/':
        if (match('/')) {
            lineComment();
            return;
        }
        if (match('*')) {
            blockComment(start);
            return;
        }
        if (match('=')) { add(TokenType::SlashAssign, start, pos_); return; }
        add(TokenType::Slash, start, pos_);
        return;

    case '=': {
        if (match('>')) { add(TokenType::Arrow, start, pos_); return; }
        if (match('=')) {
            TokenType type = match('=') ? TokenType::StrictEqual
                                        : TokenType::EqualEqual;
            add(type, start, pos_);
            return;
        }
        add(TokenType::Assign, start, pos_);
        return;
    }
    case '?': {
        add(TokenType::Question, start, pos_);
        return;
    }
    case ':': {
        add(TokenType::Colon, start, pos_);
        return;
    }
    case '!': {
        if (match('=')) {
            TokenType type = match('=') ? TokenType::StrictBangEqual
                                        : TokenType::BangEqual;
            add(type, start, pos_);
            return;
        }
        add(TokenType::Bang, start, pos_);
        return;
    }
    case '<': {
        if (match('<')) { add(TokenType::ShiftLeft, start, pos_); return; }
        TokenType type = match('=') ? TokenType::LessEqual : TokenType::Less;
        add(type, start, pos_);
        return;
    }
    case '>': {
        if (match('>')) { add(TokenType::ShiftRight, start, pos_); return; }
        TokenType type = match('=') ? TokenType::GreaterEqual : TokenType::Greater;
        add(type, start, pos_);
        return;
    }
    case '&':
        if (match('&')) {
            TokenType type = match('=') ? TokenType::AndAndAssign
                                        : TokenType::AndAnd;
            add(type, start, pos_);
            return;
        }
        add(TokenType::BitAnd, start, pos_);
        return;
    case '|':
        if (match('|')) {
            TokenType type = match('=') ? TokenType::OrOrAssign
                                        : TokenType::OrOr;
            add(type, start, pos_);
            return;
        }
        if (match('>')) { add(TokenType::Pipe, start, pos_); return; }
        add(TokenType::BitOr, start, pos_);
        return;
    case '~':
        if (match('=')) { add(TokenType::MatchOp, start, pos_); return; }
        add(TokenType::BitNot, start, pos_);
        return;
    case '^': add(TokenType::BitXor, start, pos_); return;

    default:
        break;
    }

    if (isIdentStart(c)) {
        identifier(start);
        return;
    }
    if (isDigit(c)) {
        number(start);
        return;
    }
    if (c == '"' || c == '\'') {
        string(start, c);
        return;
    }

    error(start, std::string("unexpected character '") + c + "'");
}

std::vector<Token> Lexer::tokenize() {
    while (!atEnd()) {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance();
            continue;
        }
        scanToken();
    }

    Token eof;
    eof.type = TokenType::EndOfFile;
    eof.lexeme = "";
    eof.span = Span(end_, end_);
    tokens_.push_back(eof);
    return tokens_;
}

} // namespace apex3
