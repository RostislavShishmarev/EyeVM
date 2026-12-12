#include "lexer.hpp"

#include <utility>

namespace eyevm::compiler {
namespace {

bool isIdentStart(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool isIdentPart(char c) {
    return isIdentStart(c) || (c >= '0' && c <= '9');
}

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

bool isHexDigit(char c) {
    return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

std::uint64_t hexValue(char c) {
    if (c >= '0' && c <= '9') return static_cast<std::uint64_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<std::uint64_t>(c - 'a' + 10);
    return static_cast<std::uint64_t>(c - 'A' + 10);
}

TokenKind keywordKind(std::string_view word) {
    // Ключевые слова ТЗ 17в + func и имена типов, требуемые грамматикой 17г.
    // Плоский if-chain вместо unordered_map: нет статической инициализации,
    // нет зависимости от поведения string_view-ключей, легко читается в отладке.
    if (word == "const")      return TokenKind::KwConst;
    if (word == "object")     return TokenKind::KwObject;
    if (word == "func")       return TokenKind::KwFunc;
    if (word == "if")         return TokenKind::KwIf;
    if (word == "else")       return TokenKind::KwElse;
    if (word == "while")      return TokenKind::KwWhile;
    if (word == "return")     return TokenKind::KwReturn;
    if (word == "print")      return TokenKind::KwPrint;
    if (word == "print_endl") return TokenKind::KwPrintEndl;
    if (word == "read_int")   return TokenKind::KwReadInt;
    if (word == "read_char")  return TokenKind::KwReadChar;
    if (word == "free")       return TokenKind::KwFree;
    if (word == "true")       return TokenKind::KwTrue;
    if (word == "false")      return TokenKind::KwFalse;
    if (word == "int")        return TokenKind::KwInt;
    if (word == "bool")       return TokenKind::KwBool;
    if (word == "char")       return TokenKind::KwChar;
    if (word == "array")      return TokenKind::KwArray;
    if (word == "string")     return TokenKind::KwString;
    if (word == "void")       return TokenKind::KwVoid;
    return TokenKind::Identifier;
}

} // namespace

Lexer::Lexer(std::string_view source, std::string file_name)
    : source_(source), file_name_(std::move(file_name)) {}

bool Lexer::atEnd() const {
    return this->pos_ >= this->source_.size();
}

char Lexer::peek(std::size_t ahead) const {
    const std::size_t index = this->pos_ + ahead;
    return index < this->source_.size() ? this->source_[index] : '\0';
}

char Lexer::advance() {
    const char c = this->source_[this->pos_++];
    if (c == '\n') {
        ++this->line_;
        this->column_ = 1;
    } else {
        ++this->column_;
    }
    return c;
}

SourceLoc Lexer::loc() const {
    return SourceLoc{this->line_, this->column_};
}

CompileError Lexer::error(std::string message, SourceLoc loc) const {
    return CompileError{ErrorCode::CompileSyntax, std::move(message), this->file_name_,
                        loc.line, loc.column, {}};
}

Token Lexer::makeToken(TokenKind kind, std::string text, SourceLoc loc) const {
    Token t;
    t.kind = kind;
    t.text = std::move(text);
    t.loc = loc;
    return t;
}

std::expected<void, CompileError> Lexer::skipTrivia() {
    while (!this->atEnd()) {
        const char c = this->peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            this->advance();
        } else if (c == '/' && this->peek(1) == '/') {
            while (!this->atEnd() && this->peek() != '\n') {
                this->advance();
            }
        } else if (c == '/' && this->peek(1) == '*') {
            const SourceLoc start = this->loc();
            this->advance();
            this->advance();
            bool closed = false;
            while (!this->atEnd()) {
                if (this->peek() == '*' && this->peek(1) == '/') {
                    this->advance();
                    this->advance();
                    closed = true;
                    break;
                }
                this->advance();
            }
            if (!closed) {
                return std::unexpected(this->error("unterminated block comment", start));
            }
        } else {
            break;
        }
    }
    return {};
}

std::expected<char, CompileError> Lexer::readEscape(SourceLoc start) {
    if (this->atEnd()) {
        return std::unexpected(this->error("unterminated escape sequence", start));
    }
    const char e = this->advance();
    switch (e) {
        case 'n':  return '\n';
        case 't':  return '\t';
        case 'r':  return '\r';
        case '0':  return '\0';
        case '\\': return '\\';
        case '\'': return '\'';
        case '"':  return '"';
        default:
            return std::unexpected(
                this->error(std::string("unknown escape sequence '\\") + e + "'", start));
    }
}

std::expected<Token, CompileError> Lexer::readNumber() {
    const SourceLoc start = this->loc();
    std::uint64_t value = 0;
    std::uint64_t base = 10;
    std::string text;

    if (this->peek() == '0' && (this->peek(1) == 'x' || this->peek(1) == 'X')) {
        text += this->advance();
        text += this->advance();
        base = 16;
        if (!isHexDigit(this->peek())) {
            return std::unexpected(this->error("expected hex digits after '0x'", start));
        }
    }

    while (!this->atEnd()) {
        const char c = this->peek();
        std::uint64_t digit = 0;
        if (base == 10 && isDigit(c)) {
            digit = static_cast<std::uint64_t>(c - '0');
        } else if (base == 16 && isHexDigit(c)) {
            digit = hexValue(c);
        } else {
            break;
        }
        if (value > (UINT64_MAX - digit) / base) {
            return std::unexpected(this->error("integer literal out of range", start));
        }
        value = value * base + digit;
        text += this->advance();
    }

    if (isIdentStart(this->peek())) {
        return std::unexpected(this->error("invalid numeric literal", start));
    }

    Token t = this->makeToken(TokenKind::IntLit, std::move(text), start);
    t.int_value = std::bit_cast<std::int64_t>(value); // модульная семантика 2^64 (ТЗ 9в)
    return t;
}

std::expected<Token, CompileError> Lexer::readString() {
    const SourceLoc start = this->loc();
    this->advance(); // opening quote
    std::string value;
    while (true) {
        if (this->atEnd() || this->peek() == '\n') {
            return std::unexpected(this->error("unterminated string literal", start));
        }
        const char c = this->peek();
        if (c == '"') {
            this->advance();
            break;
        }
        if (c == '\\') {
            this->advance();
            auto escaped = this->readEscape(start);
            if (!escaped) {
                return std::unexpected(escaped.error());
            }
            value += *escaped;
        } else {
            value += this->advance();
        }
    }
    Token t = this->makeToken(TokenKind::StringLit, value, start);
    t.str_value = std::move(value);
    return t;
}

std::expected<Token, CompileError> Lexer::readChar() {
    const SourceLoc start = this->loc();
    this->advance(); // opening quote
    if (this->atEnd() || this->peek() == '\n' || this->peek() == '\'') {
        return std::unexpected(this->error("empty or unterminated character literal", start));
    }
    char value = '\0';
    if (this->peek() == '\\') {
        this->advance();
        auto escaped = this->readEscape(start);
        if (!escaped) {
            return std::unexpected(escaped.error());
        }
        value = *escaped;
    } else {
        value = this->advance();
    }
    if (this->peek() != '\'') {
        return std::unexpected(
            this->error("character literal must contain exactly one character", start));
    }
    this->advance();
    Token t = this->makeToken(TokenKind::CharLit, std::string(1, value), start);
    t.int_value = static_cast<std::int64_t>(static_cast<unsigned char>(value));
    return t;
}

std::expected<std::vector<Token>, CompileError> Lexer::tokenize() {
    std::vector<Token> tokens;
    while (true) {
        auto skipped = this->skipTrivia();
        if (!skipped) {
            return std::unexpected(skipped.error());
        }
        const SourceLoc loc = this->loc();
        if (this->atEnd()) {
            tokens.push_back(this->makeToken(TokenKind::End, "<end of file>", loc));
            break;
        }
        const char c = this->peek();
        if (isIdentStart(c)) {
            std::string word;
            while (!this->atEnd() && isIdentPart(this->peek())) {
                word += this->advance();
            }
            // ВАЖНО: keywordKind вызывается ДО std::move(word).
            // Если написать makeToken(keywordKind(word), std::move(word), loc),
            // порядок вычисления аргументов unspecified — GCC сначала выполнит
            // std::move(word), и keywordKind получит уже пустую строку.
            const TokenKind kind = keywordKind(word);
            tokens.push_back(this->makeToken(kind, std::move(word), loc));
            continue;
        }
        if (isDigit(c)) {
            auto number = this->readNumber();
            if (!number) return std::unexpected(number.error());
            tokens.push_back(std::move(*number));
            continue;
        }
        if (c == '"') {
            auto str = this->readString();
            if (!str) return std::unexpected(str.error());
            tokens.push_back(std::move(*str));
            continue;
        }
        if (c == '\'') {
            auto ch = this->readChar();
            if (!ch) return std::unexpected(ch.error());
            tokens.push_back(std::move(*ch));
            continue;
        }

        // Операторы и пунктуация.
        const char next = this->peek(1);
        TokenKind kind = TokenKind::End;
        std::size_t width = 1;
        switch (c) {
            case '(': kind = TokenKind::LParen; break;
            case ')': kind = TokenKind::RParen; break;
            case '{': kind = TokenKind::LBrace; break;
            case '}': kind = TokenKind::RBrace; break;
            case '[': kind = TokenKind::LBracket; break;
            case ']': kind = TokenKind::RBracket; break;
            case ',': kind = TokenKind::Comma; break;
            case ';': kind = TokenKind::Semicolon; break;
            case ':': kind = TokenKind::Colon; break;
            case '.': kind = TokenKind::Dot; break;
            case '+': kind = TokenKind::Plus; break;
            case '-': kind = TokenKind::Minus; break;
            case '*': kind = TokenKind::Star; break;
            case '/': kind = TokenKind::Slash; break;
            case '%': kind = TokenKind::Percent; break;
            case '^': kind = TokenKind::Caret; break;
            case '~': kind = TokenKind::Tilde; break;
            case '=':
                if (next == '=') { kind = TokenKind::EqEq; width = 2; }
                else { kind = TokenKind::Assign; }
                break;
            case '!':
                if (next == '=') { kind = TokenKind::BangEq; width = 2; }
                else { kind = TokenKind::Bang; }
                break;
            case '<':
                if (next == '=') { kind = TokenKind::Le; width = 2; }
                else { kind = TokenKind::Lt; }
                break;
            case '>':
                if (next == '=') { kind = TokenKind::Ge; width = 2; }
                else { kind = TokenKind::Gt; }
                break;
            case '&':
                if (next == '&') { kind = TokenKind::AmpAmp; width = 2; }
                else { kind = TokenKind::Amp; }
                break;
            case '|':
                if (next == '|') { kind = TokenKind::PipePipe; width = 2; }
                else { kind = TokenKind::Pipe; }
                break;
            default:
                return std::unexpected(
                    this->error(std::string("unexpected character '") + c + "'", loc));
        }
        std::string text;
        for (std::size_t i = 0; i < width; ++i) {
            text += this->advance();
        }
        tokens.push_back(this->makeToken(kind, std::move(text), loc));
    }
    return tokens;
}

} // namespace eyevm::compiler
