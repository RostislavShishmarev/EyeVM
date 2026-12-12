#ifndef EYEVM_COMPILER_LEXER_HPP
#define EYEVM_COMPILER_LEXER_HPP

#include "compiler.hpp"
#include "source.hpp"

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace eyevm::compiler {

enum class TokenKind : std::uint8_t {
    End, Identifier, IntLit, StringLit, CharLit,
    KwConst, KwObject, KwFunc, KwIf, KwElse, KwWhile, KwReturn,
    KwPrint, KwPrintEndl, KwReadInt, KwReadChar, KwFree, KwTrue, KwFalse,
    KwInt, KwBool, KwChar, KwArray, KwString, KwVoid,
    LParen, RParen, LBrace, RBrace, LBracket, RBracket,
    Comma, Semicolon, Colon, Dot, Assign,
    Plus, Minus, Star, Slash, Percent,
    EqEq, BangEq, Lt, Le, Gt, Ge,
    AmpAmp, PipePipe, Bang, Amp, Pipe, Caret, Tilde,
};

struct Token {
    TokenKind kind{TokenKind::End};
    std::string text;
    std::int64_t int_value{0};
    std::string str_value;
    SourceLoc loc;
};

class Lexer {
public:
    Lexer(std::string_view source, std::string file_name);
    std::expected<std::vector<Token>, CompileError> tokenize();

private:
    std::string_view source_;
    std::string file_name_;
    std::size_t pos_{0};
    std::uint32_t line_{1};
    std::uint32_t column_{1};

    bool atEnd() const;
    char peek(std::size_t ahead = 0) const;
    char advance();
    SourceLoc loc() const;
    CompileError error(std::string message, SourceLoc loc) const;
    std::expected<void, CompileError> skipTrivia();
    std::expected<char, CompileError> readEscape(SourceLoc start);
    std::expected<Token, CompileError> readNumber();
    std::expected<Token, CompileError> readString();
    std::expected<Token, CompileError> readChar();
    Token makeToken(TokenKind kind, std::string text, SourceLoc loc) const;
};

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_LEXER_HPP
