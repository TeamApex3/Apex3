#include "test_framework.h"

#include <string>
#include <vector>

#include "common/Diagnostics.h"
#include "common/Source.h"
#include "lexer/Lexer.h"

using namespace apex3;

namespace {

std::vector<Token> lex(const std::string& code, Diagnostics& diagnostics) {
    Source source("mem.apex3", code);
    Lexer lexer(source, Span(0, static_cast<int>(code.size())), diagnostics);
    return lexer.tokenize();
}

} // namespace

APX_TEST(lexer_basic_statement) {
    Diagnostics diagnostics;
    std::vector<Token> tokens = lex("let x = 42;", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(tokens.size(), static_cast<std::size_t>(6));

    APX_CHECK(tokens[0].type == TokenType::Keyword);
    APX_CHECK(tokens[0].isKeyword("let"));
    APX_CHECK(tokens[1].type == TokenType::Identifier);
    APX_CHECK_EQ(tokens[1].lexeme, std::string("x"));
    APX_CHECK(tokens[2].type == TokenType::Assign);
    APX_CHECK(tokens[3].type == TokenType::Number);
    APX_CHECK(tokens[3].isFloat == false);
    APX_CHECK_EQ(tokens[3].number, 42.0);
    APX_CHECK(tokens[4].type == TokenType::Semicolon);
    APX_CHECK(tokens[5].type == TokenType::EndOfFile);
}

APX_TEST(lexer_float_literal) {
    Diagnostics diagnostics;
    std::vector<Token> tokens = lex("3.5", diagnostics);
    APX_CHECK(tokens[0].type == TokenType::Number);
    APX_CHECK(tokens[0].isFloat);
    APX_CHECK_EQ(tokens[0].number, 3.5);
}

APX_TEST(lexer_compound_assignment_tokens) {
    Diagnostics diagnostics;
    std::vector<Token> tokens =
        lex("x += 1; y -= 2; z *= 3; w /= 4; v %= 5;", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK(tokens[1].type == TokenType::PlusAssign);
    APX_CHECK_EQ(tokens[1].lexeme, std::string("+="));
    APX_CHECK(tokens[5].type == TokenType::MinusAssign);
    APX_CHECK(tokens[9].type == TokenType::StarAssign);
    APX_CHECK(tokens[13].type == TokenType::SlashAssign);
    APX_CHECK(tokens[17].type == TokenType::PercentAssign);
    APX_CHECK_EQ(tokens[17].lexeme, std::string("%="));
}

APX_TEST(lexer_string_interpolation_tokens) {
    Diagnostics diagnostics;
    std::vector<Token> tokens = lex("\"A${x}B\"", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(tokens.size(), static_cast<std::size_t>(5));
    APX_CHECK(tokens[0].type == TokenType::StringOpen);
    APX_CHECK_EQ(tokens[0].text, std::string("A"));
    APX_CHECK(tokens[1].type == TokenType::Identifier);
    APX_CHECK_EQ(tokens[1].lexeme, std::string("x"));
    APX_CHECK(tokens[2].type == TokenType::InterpEnd);
    APX_CHECK(tokens[3].type == TokenType::StringEnd);
    APX_CHECK_EQ(tokens[3].text, std::string("B"));
    APX_CHECK(tokens[4].type == TokenType::EndOfFile);
}

APX_TEST(lexer_string_interpolation_nested_string) {
    Diagnostics diagnostics;
    std::vector<Token> tokens = lex("\"${f(\"in\")}\"", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    // StringOpen("") f ( String("in") ) InterpEnd StringEnd("") EOF
    APX_CHECK_EQ(tokens.size(), static_cast<std::size_t>(8));
    APX_CHECK(tokens[0].type == TokenType::StringOpen);
    APX_CHECK(tokens[1].type == TokenType::Identifier);
    APX_CHECK(tokens[2].type == TokenType::LeftParen);
    APX_CHECK(tokens[3].type == TokenType::String);
    APX_CHECK_EQ(tokens[3].text, std::string("in"));
    APX_CHECK(tokens[4].type == TokenType::RightParen);
    APX_CHECK(tokens[5].type == TokenType::InterpEnd);
    APX_CHECK(tokens[6].type == TokenType::StringEnd);
    APX_CHECK(tokens[7].type == TokenType::EndOfFile);
}

APX_TEST(lexer_string_escapes) {
    Diagnostics diagnostics;
    std::vector<Token> tokens = lex("\"a\\nb\\t\\\"c\\\"\"", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK(tokens[0].type == TokenType::String);
    APX_CHECK_EQ(tokens[0].text, std::string("a\nb\t\"c\""));
}

APX_TEST(lexer_keywords_and_identifiers) {
    Diagnostics diagnostics;
    std::vector<Token> tokens = lex("class lettery true false nil this", diagnostics);
    APX_CHECK(tokens[0].isKeyword("class"));
    APX_CHECK(tokens[1].type == TokenType::Identifier);
    APX_CHECK_EQ(tokens[1].lexeme, std::string("lettery"));
    APX_CHECK(tokens[2].isKeyword("true"));
    APX_CHECK(tokens[3].isKeyword("false"));
    APX_CHECK(tokens[4].isKeyword("nil"));
    APX_CHECK(tokens[5].isKeyword("this"));

    std::vector<Token> flow = lex("for let of switch case default break continue",
                                  diagnostics);
    APX_CHECK(flow[0].isKeyword("for"));
    APX_CHECK(flow[1].isKeyword("let"));
    APX_CHECK(flow[2].isKeyword("of"));
    APX_CHECK(flow[3].isKeyword("switch"));
    APX_CHECK(flow[4].isKeyword("case"));
    APX_CHECK(flow[5].isKeyword("default"));
    APX_CHECK(flow[6].isKeyword("break"));
    APX_CHECK(flow[7].isKeyword("continue"));

    std::vector<Token> cleanup = lex("defer finally try catch", diagnostics);
    APX_CHECK(cleanup[0].isKeyword("defer"));
    APX_CHECK(cleanup[1].isKeyword("finally"));
    APX_CHECK(cleanup[2].isKeyword("try"));
    APX_CHECK(cleanup[3].isKeyword("catch"));
}

APX_TEST(lexer_operators) {
    Diagnostics diagnostics;
    std::vector<Token> tokens = lex("== != <= >= && || < > = ! + - * / %", diagnostics);
    APX_CHECK(tokens[0].type == TokenType::EqualEqual);
    APX_CHECK_EQ(tokens[0].lexeme, std::string("=="));
    APX_CHECK(tokens[1].type == TokenType::BangEqual);
    APX_CHECK_EQ(tokens[1].lexeme, std::string("!="));
    APX_CHECK(tokens[2].type == TokenType::LessEqual);
    APX_CHECK_EQ(tokens[2].lexeme, std::string("<="));
    APX_CHECK(tokens[3].type == TokenType::GreaterEqual);
    APX_CHECK_EQ(tokens[3].lexeme, std::string(">="));
    APX_CHECK(tokens[4].type == TokenType::AndAnd);
    APX_CHECK_EQ(tokens[4].lexeme, std::string("&&"));
    APX_CHECK(tokens[5].type == TokenType::OrOr);
    APX_CHECK_EQ(tokens[5].lexeme, std::string("||"));
    APX_CHECK(tokens[6].type == TokenType::Less);
    APX_CHECK(tokens[7].type == TokenType::Greater);
    APX_CHECK(tokens[8].type == TokenType::Assign);
    APX_CHECK(tokens[9].type == TokenType::Bang);
    APX_CHECK(tokens[10].type == TokenType::Plus);
    APX_CHECK(tokens[11].type == TokenType::Minus);
    APX_CHECK(tokens[12].type == TokenType::Star);
    APX_CHECK(tokens[13].type == TokenType::Slash);
    APX_CHECK(tokens[14].type == TokenType::Percent);
}

APX_TEST(lexer_comments_are_skipped) {
    Diagnostics diagnostics;
    std::vector<Token> tokens = lex("1 // line\n + /* block */ 2", diagnostics);
    APX_CHECK_EQ(diagnostics.count(), static_cast<std::size_t>(0));
    APX_CHECK_EQ(tokens.size(), static_cast<std::size_t>(4));
    APX_CHECK(tokens[0].type == TokenType::Number);
    APX_CHECK(tokens[1].type == TokenType::Plus);
    APX_CHECK(tokens[2].type == TokenType::Number);
}

APX_TEST(lexer_unterminated_string_reports_error) {
    Diagnostics diagnostics;
    lex("\"abc", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
    APX_CHECK_EQ(diagnostics.errorCount(), static_cast<std::size_t>(1));
}

APX_TEST(lexer_block_comment_unterminated_reports_error) {
    Diagnostics diagnostics;
    lex("/* abc", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}

APX_TEST(lexer_unexpected_character_reports_error) {
    Diagnostics diagnostics;
    lex("@", diagnostics);
    APX_CHECK(diagnostics.hasErrors());
}
