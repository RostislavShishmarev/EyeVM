#ifndef EYEVM_COMPILER_PARSER_HPP
#define EYEVM_COMPILER_PARSER_HPP

#include "ast.hpp"
#include "lexer.hpp"
#include "compiler.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace eyevm::compiler {

class Parser {
public:
    Parser(std::vector<Token> tokens, std::string file_name, bool keep_going,
           std::vector<CompileError>& errors);
    std::unique_ptr<Program> parseProgram();

private:
    std::vector<Token> tokens_;
    std::string file_name_;
    bool keep_going_;
    std::vector<CompileError>& errors_;
    int depth_{0};
    std::size_t pos_{0};
    bool fatal_{false};

    const Token& peek(std::size_t ahead = 0) const;
    const Token& current() const;
    bool check(TokenKind kind) const;
    bool match(TokenKind kind);
    bool expect(TokenKind kind, std::string_view what);
    void advance();
    bool atEnd() const;
    bool fatal() const;
    void report(const Token& tok, std::string message);
    void synchronize();
    // helper'ы для разбора функций в двух стилях — C-style и func-style
    bool looksLikeCFunction() const;
    bool parseParams(FunctionDecl& fn);
    bool parseBody(FunctionDecl& fn);
    std::unique_ptr<FunctionDecl> parseCFunction();

    std::unique_ptr<FunctionDecl> parseFunction();
    std::unique_ptr<ObjectDecl> parseObject();
    std::unique_ptr<VarDecl> parseVarDecl();
    std::unique_ptr<TypeNode> parseType();
    std::unique_ptr<Expr> parseArraySize();
    std::unique_ptr<Stmt> parseBlock();
    std::unique_ptr<Stmt> parseStatement();
    std::unique_ptr<Stmt> parseIf();
    std::unique_ptr<Stmt> parseWhile();
    std::unique_ptr<Expr> parseExpression(int min_prec = 1);
    std::unique_ptr<Expr> parseUnary();
    std::unique_ptr<Expr> parsePostfix();
    std::unique_ptr<Expr> parsePrimary();
    std::unique_ptr<Expr> parseInitList();
    bool parseCallArgs(std::vector<std::unique_ptr<Expr>>& args);
};

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_PARSER_HPP
