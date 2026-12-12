#include "parser.hpp"

#include <utility>

namespace eyevm::compiler {
namespace {

constexpr int MAX_PARSE_DEPTH = 256;

class DepthGuard {
public:
    explicit DepthGuard(int& depth) : depth_(depth) { ++this->depth_; }
    ~DepthGuard() { --this->depth_; }
    DepthGuard(const DepthGuard&) = delete;
    DepthGuard& operator=(const DepthGuard&) = delete;
private:
    int& depth_;
};

std::unique_ptr<Expr> makeExpr(Expr::Kind kind, SourceLoc loc) {
    auto e = std::make_unique<Expr>();
    e->kind = kind;
    e->loc = loc;
    return e;
}

std::unique_ptr<Stmt> makeStmt(Stmt::Kind kind, SourceLoc loc) {
    auto s = std::make_unique<Stmt>();
    s->kind = kind;
    s->loc = loc;
    return s;
}

bool isTypeStart(TokenKind kind) {
    switch (kind) {
        case TokenKind::KwInt:
        case TokenKind::KwBool:
        case TokenKind::KwChar:
        case TokenKind::KwArray:
        case TokenKind::KwString:
        case TokenKind::KwVoid:
            return true;
        default:
            return false;
    }
}

int binaryPrec(TokenKind kind) {
    switch (kind) {
        case TokenKind::PipePipe: return 1;
        case TokenKind::AmpAmp:   return 2;
        case TokenKind::EqEq:
        case TokenKind::BangEq:   return 3;
        case TokenKind::Lt:
        case TokenKind::Le:
        case TokenKind::Gt:
        case TokenKind::Ge:       return 4;
        case TokenKind::Pipe:     return 5;
        case TokenKind::Caret:    return 6;
        case TokenKind::Amp:      return 7;
        case TokenKind::Plus:
        case TokenKind::Minus:    return 8;
        case TokenKind::Star:
        case TokenKind::Slash:
        case TokenKind::Percent:  return 9;
        default:                  return -1;
    }
}

BinOp binOpFromToken(TokenKind kind) {
    switch (kind) {
        case TokenKind::Plus:     return BinOp::Add;
        case TokenKind::Minus:    return BinOp::Sub;
        case TokenKind::Star:     return BinOp::Mul;
        case TokenKind::Slash:    return BinOp::Div;
        case TokenKind::Percent:  return BinOp::Mod;
        case TokenKind::Amp:      return BinOp::BitAnd;
        case TokenKind::Pipe:     return BinOp::BitOr;
        case TokenKind::Caret:    return BinOp::BitXor;
        case TokenKind::EqEq:     return BinOp::Eq;
        case TokenKind::BangEq:   return BinOp::Ne;
        case TokenKind::Lt:       return BinOp::Lt;
        case TokenKind::Le:       return BinOp::Le;
        case TokenKind::Gt:       return BinOp::Gt;
        case TokenKind::Ge:       return BinOp::Ge;
        case TokenKind::AmpAmp:   return BinOp::LogAnd;
        case TokenKind::PipePipe: return BinOp::LogOr;
        default:                  return BinOp::Add; // недостижимо
    }
}

} // namespace

Parser::Parser(std::vector<Token> tokens, std::string file_name, bool keep_going,
               std::vector<CompileError>& errors)
    : tokens_(std::move(tokens)), file_name_(std::move(file_name)),
      keep_going_(keep_going), errors_(errors) {}

const Token& Parser::peek(std::size_t ahead) const {
    const std::size_t index = this->pos_ + ahead;
    return index < this->tokens_.size() ? this->tokens_[index] : this->tokens_.back();
}

const Token& Parser::current() const {
    return this->peek(0);
}

bool Parser::check(TokenKind kind) const {
    return this->current().kind == kind;
}

bool Parser::match(TokenKind kind) {
    if (this->check(kind)) {
        this->advance();
        return true;
    }
    return false;
}

void Parser::advance() {
    if (this->pos_ + 1 < this->tokens_.size()) {
        ++this->pos_;
    }
}

bool Parser::atEnd() const {
    return this->current().kind == TokenKind::End;
}

bool Parser::fatal() const {
    return this->fatal_;
}

void Parser::report(const Token& tok, std::string message) {
    this->errors_.push_back(CompileError{ErrorCode::CompileSyntax, std::move(message),
                                         this->file_name_, tok.loc.line, tok.loc.column, {}});
    if (!this->keep_going_) {
        this->fatal_ = true;
    }
}

bool Parser::expect(TokenKind kind, std::string_view what) {
    if (this->match(kind)) {
        return true;
    }
    this->report(this->current(),
                  "expected " + std::string(what) + ", got '" + this->current().text + "'");
    return false;
}

void Parser::synchronize() {
    while (!this->atEnd() && !this->fatal()) {
        if (this->match(TokenKind::Semicolon)) {
            return;
        }
        if (this->check(TokenKind::RBrace)) {
            return;
        }
        this->advance();
    }
}

// "Type Ident (" — C-style function declaration/definition.
// Аккуратно пропускаем array<...> иначе `array<int, 5> foo()` не распознается.
bool Parser::looksLikeCFunction() const {
    if (!isTypeStart(this->current().kind)) {
        return false;
    }
    std::size_t i = 1;
    if (this->current().kind == TokenKind::KwArray) {
        if (this->peek(i).kind != TokenKind::Lt) {
            return false;
        }
        int depth = 0;
        while (i < 256) {
            const TokenKind k = this->peek(i).kind;
            if (k == TokenKind::End) {
                return false;
            }
            if (k == TokenKind::Lt) {
                ++depth;
            } else if (k == TokenKind::Gt) {
                --depth;
                if (depth == 0) {
                    ++i;
                    break;
                }
            }
            ++i;
        }
    }
    if (this->peek(i).kind != TokenKind::Identifier) {
        return false;
    }
    ++i;
    return this->peek(i).kind == TokenKind::LParen;
}

std::unique_ptr<Program> Parser::parseProgram() {
    auto program = std::make_unique<Program>();
    while (!this->atEnd() && !this->fatal()) {        bool ok = false;
        if (this->check(TokenKind::KwFunc)) {
            auto fn = this->parseFunction();
            if (fn) {
                program->functions.push_back(std::move(fn));
                ok = true;
            }
        } else if (this->check(TokenKind::KwObject)) {
            auto obj = this->parseObject();
            if (obj) {
                program->objects.push_back(std::move(obj));
                ok = true;
            }
        } else if (this->check(TokenKind::KwConst) || isTypeStart(this->current().kind) ||
                   (this->check(TokenKind::Identifier) &&
                    this->peek(1).kind == TokenKind::Identifier)) {
            if (this->looksLikeCFunction()) {
                auto fn = this->parseCFunction();
                if (fn) {
                    program->functions.push_back(std::move(fn));
                    ok = true;
                }
            } else {
                auto decl = this->parseVarDecl();
                if (decl) {
                    program->globals.push_back(std::move(decl));
                    ok = true;
                }
            }
        } else {
            this->report(this->current(),
                          "expected top-level declaration, got '" + this->current().text + "'");
        }
        if (!ok && !this->fatal()) {
            // Гарантируем прогресс: иначе при RBrace на верхнем уровне
            // (synchronize возвращается без advance) получим вечный цикл.
            const std::size_t before = this->pos_;
            this->synchronize();
            if (this->pos_ == before && !this->atEnd()) {
                this->advance();
            }
        }
    }
    return program;
}

std::unique_ptr<TypeNode> Parser::parseType() {
    const Token& tok = this->current();
    auto node = std::make_unique<TypeNode>();
    node->loc = tok.loc;
    switch (tok.kind) {
        case TokenKind::KwInt:    node->kind = TypeNode::Kind::Int;    this->advance(); return node;
        case TokenKind::KwBool:   node->kind = TypeNode::Kind::Bool;   this->advance(); return node;
        case TokenKind::KwChar:   node->kind = TypeNode::Kind::Char;   this->advance(); return node;
        case TokenKind::KwVoid:   node->kind = TypeNode::Kind::Void;   this->advance(); return node;
        case TokenKind::KwString: node->kind = TypeNode::Kind::String; this->advance(); return node;
        case TokenKind::KwArray: {
            this->advance();
            node->kind = TypeNode::Kind::Array;
            if (!this->expect(TokenKind::Lt, "'<'")) return nullptr;
            node->elem = this->parseType();
            if (!node->elem) return nullptr;
            if (!this->expect(TokenKind::Comma, "','")) return nullptr;
            node->size = this->parseArraySize();
            if (!node->size) return nullptr;
            if (!this->expect(TokenKind::Gt, "'>'")) return nullptr;
            return node;
        }
        case TokenKind::Identifier:
            node->kind = TypeNode::Kind::Named;
            node->name = tok.text;
            this->advance();
            return node;
        default:
            this->report(tok, "expected type, got '" + tok.text + "'");
            return nullptr;
    }
}

std::unique_ptr<Expr> Parser::parseArraySize() {
    const Token& tok = this->current();
    if (this->match(TokenKind::LParen)) {
        auto e = this->parseExpression();
        if (!e) return nullptr;
        if (!this->expect(TokenKind::RParen, "')'")) return nullptr;
        return e;
    }
    if (tok.kind == TokenKind::IntLit) {
        auto e = makeExpr(Expr::Kind::IntLit, tok.loc);
        e->value = tok.int_value;
        this->advance();
        return e;
    }
    if (tok.kind == TokenKind::Identifier) {
        auto e = makeExpr(Expr::Kind::Name, tok.loc);
        e->text = tok.text;
        this->advance();
        return e;
    }
    if (tok.kind == TokenKind::Minus) {
        this->advance();
        auto operand = this->parseArraySize();
        if (!operand) return nullptr;
        auto e = makeExpr(Expr::Kind::Unary, tok.loc);
        e->un_op = UnOp::Neg;
        e->lhs = std::move(operand);
        return e;
    }
    this->report(tok, "array length must be a constant integer expression");
    return nullptr;
}

std::unique_ptr<VarDecl> Parser::parseVarDecl() {
    auto decl = std::make_unique<VarDecl>();
    decl->loc = this->current().loc;
    decl->is_const = this->match(TokenKind::KwConst);
    decl->type_node = this->parseType();
    if (!decl->type_node) return nullptr;
    if (!this->check(TokenKind::Identifier)) {
        this->report(this->current(), "expected variable name");
        return nullptr;
    }
    decl->name = this->current().text;
    this->advance();
    if (this->match(TokenKind::Assign)) {
        if (this->check(TokenKind::LBrace)) {
            decl->init = this->parseInitList();
        } else {
            decl->init = this->parseExpression();
        }
        if (!decl->init) return nullptr;
    }
    if (!this->expect(TokenKind::Semicolon, "';'")) return nullptr;
    return decl;
}

bool Parser::parseParams(FunctionDecl& fn) {
    if (!this->expect(TokenKind::LParen, "'('")) return false;
    if (!this->check(TokenKind::RParen)) {
        while (!this->fatal()) {
            Param param;
            param.loc = this->current().loc;
            param.type_node = this->parseType();
            if (!param.type_node) return false;
            if (!this->check(TokenKind::Identifier)) {
                this->report(this->current(), "expected parameter name");
                return false;
            }
            param.name = this->current().text;
            this->advance();
            fn.params.push_back(std::move(param));
            if (!this->match(TokenKind::Comma)) {
                break;
            }
        }
    }
    return this->expect(TokenKind::RParen, "')'");
}

bool Parser::parseBody(FunctionDecl& fn) {
    fn.body = this->parseBlock();
    if (!fn.body) return false;
    return true;
}

std::unique_ptr<FunctionDecl> Parser::parseFunction() {
    // func name(params) : ret { body }
    auto fn = std::make_unique<FunctionDecl>();
    fn->loc = this->current().loc;
    this->advance(); // func
    if (!this->check(TokenKind::Identifier)) {
        this->report(this->current(), "expected function name");
        return nullptr;
    }
    fn->name = this->current().text;
    this->advance();
    if (!this->parseParams(*fn)) return nullptr;
    if (!this->expect(TokenKind::Colon, "':'")) return nullptr;
    fn->return_type_node = this->parseType();
    if (!fn->return_type_node) return nullptr;
    if (!this->parseBody(*fn)) return nullptr;
    return fn;
}

std::unique_ptr<FunctionDecl> Parser::parseCFunction() {
    // ret name(params) { body }
    auto fn = std::make_unique<FunctionDecl>();
    fn->loc = this->current().loc;
    fn->return_type_node = this->parseType();
    if (!fn->return_type_node) return nullptr;
    if (!this->check(TokenKind::Identifier)) {
        this->report(this->current(), "expected function name");
        return nullptr;
    }
    fn->name = this->current().text;
    this->advance();
    if (!this->parseParams(*fn)) return nullptr;
    if (!this->parseBody(*fn)) return nullptr;
    return fn;
}

std::unique_ptr<ObjectDecl> Parser::parseObject() {
    auto obj = std::make_unique<ObjectDecl>();
    obj->loc = this->current().loc;
    this->advance(); // object
    if (!this->check(TokenKind::Identifier)) {
        this->report(this->current(), "expected object name");
        return nullptr;
    }
    obj->name = this->current().text;
    this->advance();
    if (!this->expect(TokenKind::LBrace, "'{'")) return nullptr;
    while (!this->check(TokenKind::RBrace) && !this->atEnd() && !this->fatal()) {
        Field field;
        field.loc = this->current().loc;
        field.type_node = this->parseType();
        if (!field.type_node) return nullptr;
        if (!this->check(TokenKind::Identifier)) {
            this->report(this->current(), "expected field name");
            return nullptr;
        }
        field.name = this->current().text;
        this->advance();
        if (!this->expect(TokenKind::Semicolon, "';'")) return nullptr;
        obj->fields.push_back(std::move(field));
    }
    if (!this->expect(TokenKind::RBrace, "'}'")) return nullptr;
    return obj;
}

std::unique_ptr<Stmt> Parser::parseBlock() {
    if (this->depth_ >= MAX_PARSE_DEPTH) {
        this->report(this->current(), "block nesting too deep");
        return nullptr;
    }
    DepthGuard guard(this->depth_);
    auto block = makeStmt(Stmt::Kind::Block, this->current().loc);
    if (!this->expect(TokenKind::LBrace, "'{'")) return nullptr;
    while (!this->check(TokenKind::RBrace) && !this->atEnd() && !this->fatal()) {        auto stmt = this->parseStatement();
        if (stmt) {
            block->body.push_back(std::move(stmt));
        } else if (!this->fatal()) {
            this->synchronize();
        }
    }
    if (!this->expect(TokenKind::RBrace, "'}'")) return nullptr;
    return block;
}

std::unique_ptr<Stmt> Parser::parseIf() {
    auto stmt = makeStmt(Stmt::Kind::If, this->current().loc);
    this->advance(); // if
    if (!this->expect(TokenKind::LParen, "'('")) return nullptr;
    stmt->cond = this->parseExpression();
    if (!stmt->cond) return nullptr;
    if (!this->expect(TokenKind::RParen, "')'")) return nullptr;
    stmt->then_body = this->parseBlock();
    if (!stmt->then_body) return nullptr;
    if (this->match(TokenKind::KwElse)) {
        if (this->check(TokenKind::KwIf)) {
            stmt->else_body = this->parseIf();
        } else {
            stmt->else_body = this->parseBlock();
        }
        if (!stmt->else_body) return nullptr;
    }
    return stmt;
}

std::unique_ptr<Stmt> Parser::parseWhile() {
    auto stmt = makeStmt(Stmt::Kind::While, this->current().loc);
    this->advance(); // while
    if (!this->expect(TokenKind::LParen, "'('")) return nullptr;
    stmt->cond = this->parseExpression();
    if (!stmt->cond) return nullptr;
    if (!this->expect(TokenKind::RParen, "')'")) return nullptr;
    stmt->then_body = this->parseBlock();
    if (!stmt->then_body) return nullptr;
    return stmt;
}

std::unique_ptr<Stmt> Parser::parseStatement() {
    const Token& tok = this->current();
    switch (tok.kind) {
        case TokenKind::LBrace: {
            auto block = this->parseBlock();
            return block;
        }
        case TokenKind::KwIf: {
            auto stmt = this->parseIf();
            return stmt;
        }
        case TokenKind::KwWhile: {
            auto stmt = this->parseWhile();
            return stmt;
        }
        case TokenKind::KwReturn: {
            auto stmt = makeStmt(Stmt::Kind::Return, tok.loc);
            this->advance();
            if (!this->check(TokenKind::Semicolon)) {
                stmt->value = this->parseExpression();
                if (!stmt->value) return nullptr;
            }
            if (!this->expect(TokenKind::Semicolon, "';'")) return nullptr;
            return stmt;
        }
        case TokenKind::KwPrint:
        case TokenKind::KwFree: {
            const bool is_print = tok.kind == TokenKind::KwPrint;
            auto stmt = makeStmt(is_print ? Stmt::Kind::Print : Stmt::Kind::Free, tok.loc);
            this->advance();
            if (!this->expect(TokenKind::LParen, "'('")) return nullptr;
            stmt->value = this->parseExpression();
            if (!stmt->value) return nullptr;
            if (!this->expect(TokenKind::RParen, "')'")) return nullptr;
            if (!this->expect(TokenKind::Semicolon, "';'")) return nullptr;
            return stmt;
        }
        case TokenKind::KwPrintEndl: {
            auto stmt = makeStmt(Stmt::Kind::PrintEndl, tok.loc);
            this->advance();
            if (!this->expect(TokenKind::LParen, "'('")) return nullptr;
            if (!this->expect(TokenKind::RParen, "')'")) return nullptr;
            if (!this->expect(TokenKind::Semicolon, "';'")) return nullptr;
            return stmt;
        }
        default:
            break;
    }

    if (this->check(TokenKind::KwConst) || isTypeStart(tok.kind) ||
        (tok.kind == TokenKind::Identifier && this->peek(1).kind == TokenKind::Identifier)) {
        auto stmt = makeStmt(Stmt::Kind::VarDecl, tok.loc);
        stmt->decl = this->parseVarDecl();
        if (!stmt->decl) return nullptr;
        return stmt;
    }

    auto expr = this->parseExpression();
    if (!expr) return nullptr;
    if (this->match(TokenKind::Assign)) {
        if (expr->kind != Expr::Kind::Name && expr->kind != Expr::Kind::Index &&
            expr->kind != Expr::Kind::Field) {
            this->report(tok, "invalid assignment target");
            return nullptr;
        }
        auto stmt = makeStmt(Stmt::Kind::Assign, tok.loc);
        stmt->target = std::move(expr);
        stmt->value = this->parseExpression();
        if (!stmt->value) return nullptr;
        if (!this->expect(TokenKind::Semicolon, "';'")) return nullptr;
        return stmt;
    }
    if (expr->kind != Expr::Kind::Call) {
        this->report(tok, "only function calls may be used as statements");
        return nullptr;
    }
    auto stmt = makeStmt(Stmt::Kind::ExprStmt, tok.loc);
    stmt->value = std::move(expr);
    if (!this->expect(TokenKind::Semicolon, "';'")) return nullptr;
    return stmt;
}

std::unique_ptr<Expr> Parser::parseInitList() {
    auto list = makeExpr(Expr::Kind::InitList, this->current().loc);
    this->advance(); // '{'
    if (!this->check(TokenKind::RBrace)) {
        while (!this->fatal()) {
            auto item = this->parseExpression();
            if (!item) return nullptr;
            list->items.push_back(std::move(item));
            if (!this->match(TokenKind::Comma)) {
                break;
            }
            if (this->check(TokenKind::RBrace)) {
                break;
            }
        }
    }
    if (!this->expect(TokenKind::RBrace, "'}'")) return nullptr;
    return list;
}

bool Parser::parseCallArgs(std::vector<std::unique_ptr<Expr>>& args) {
    if (!this->expect(TokenKind::LParen, "'('")) return false;
    if (!this->check(TokenKind::RParen)) {
        while (!this->fatal()) {
            auto arg = this->parseExpression();
            if (!arg) return false;
            args.push_back(std::move(arg));
            if (!this->match(TokenKind::Comma)) {
                break;
            }
        }
    }
    return this->expect(TokenKind::RParen, "')'");
}

std::unique_ptr<Expr> Parser::parseExpression(int min_prec) {
    auto lhs = this->parseUnary();
    if (!lhs) return nullptr;
    while (!this->fatal()) {
        const int prec = binaryPrec(this->current().kind);
        if (prec < min_prec) {
            break;
        }
        const Token op_tok = this->current();
        this->advance();
        auto rhs = this->parseExpression(prec + 1);
        if (!rhs) return nullptr;
        auto bin = makeExpr(Expr::Kind::Binary, op_tok.loc);
        bin->bin_op = binOpFromToken(op_tok.kind);
        bin->lhs = std::move(lhs);
        bin->rhs = std::move(rhs);
        lhs = std::move(bin);
    }
    return lhs;
}

std::unique_ptr<Expr> Parser::parseUnary() {
    if (this->depth_ >= MAX_PARSE_DEPTH) {
        this->report(this->current(), "expression nesting too deep");
        return nullptr;
    }
    DepthGuard guard(this->depth_);
    const Token& tok = this->current();
    if (tok.kind == TokenKind::Minus || tok.kind == TokenKind::Bang ||
        tok.kind == TokenKind::Tilde) {
        this->advance();
        auto operand = this->parseUnary();
        if (!operand) return nullptr;
        auto e = makeExpr(Expr::Kind::Unary, tok.loc);
        e->un_op = tok.kind == TokenKind::Minus ? UnOp::Neg
                 : tok.kind == TokenKind::Bang  ? UnOp::LogNot
                                                : UnOp::BitNot;
        e->lhs = std::move(operand);
        return e;
    }
    return this->parsePostfix();
}

std::unique_ptr<Expr> Parser::parsePostfix() {
    auto base = this->parsePrimary();
    if (!base) return nullptr;
    while (!this->fatal()) {
        const Token& tok = this->current();
        if (tok.kind == TokenKind::LParen) {
            if (base->kind != Expr::Kind::Name) {
                this->report(tok, "only named function calls are supported");
                return nullptr;
            }
            auto call = makeExpr(Expr::Kind::Call, base->loc);
            call->text = base->text;
            if (!this->parseCallArgs(call->items)) return nullptr;
            base = std::move(call);
        } else if (tok.kind == TokenKind::LBracket) {
            this->advance();
            auto index = makeExpr(Expr::Kind::Index, tok.loc);
            index->lhs = std::move(base);
            index->rhs = this->parseExpression();
            if (!index->rhs) return nullptr;
            if (!this->expect(TokenKind::RBracket, "']'")) return nullptr;
            base = std::move(index);
        } else if (tok.kind == TokenKind::Dot) {
            this->advance();
            if (!this->check(TokenKind::Identifier)) {
                this->report(this->current(), "expected field name after '.'");
                return nullptr;
            }
            auto field = makeExpr(Expr::Kind::Field, tok.loc);
            field->text = this->current().text;
            this->advance();
            field->lhs = std::move(base);
            base = std::move(field);
        } else {
            break;
        }
    }
    return base;
}

std::unique_ptr<Expr> Parser::parsePrimary() {
    const Token& tok = this->current();
    switch (tok.kind) {
        case TokenKind::IntLit: {
            auto e = makeExpr(Expr::Kind::IntLit, tok.loc);
            e->value = tok.int_value;
            this->advance();
            return e;
        }
        case TokenKind::CharLit: {
            auto e = makeExpr(Expr::Kind::CharLit, tok.loc);
            e->value = tok.int_value;
            this->advance();
            return e;
        }
        case TokenKind::KwTrue:
        case TokenKind::KwFalse: {
            auto e = makeExpr(Expr::Kind::BoolLit, tok.loc);
            e->value = tok.kind == TokenKind::KwTrue ? 1 : 0;
            this->advance();
            return e;
        }
        case TokenKind::StringLit: {
            auto e = makeExpr(Expr::Kind::StringLit, tok.loc);
            e->text = tok.str_value;
            this->advance();
            return e;
        }
        case TokenKind::Identifier: {
            auto e = makeExpr(Expr::Kind::Name, tok.loc);
            e->text = tok.text;
            this->advance();
            return e;
        }
        case TokenKind::KwReadInt:
        case TokenKind::KwReadChar: {
            auto e = makeExpr(tok.kind == TokenKind::KwReadInt ? Expr::Kind::ReadInt
                                                               : Expr::Kind::ReadChar,
                               tok.loc);
            this->advance();
            if (!this->expect(TokenKind::LParen, "'('")) return nullptr;
            if (!this->expect(TokenKind::RParen, "')'")) return nullptr;
            return e;
        }
        case TokenKind::LParen: {
            this->advance();
            auto e = this->parseExpression();
            if (!e) return nullptr;
            if (!this->expect(TokenKind::RParen, "')'")) return nullptr;
            return e;
        }
        default:
            this->report(tok, "expected expression, got '" + tok.text + "'");
            return nullptr;
    }
}

} // namespace eyevm::compiler
