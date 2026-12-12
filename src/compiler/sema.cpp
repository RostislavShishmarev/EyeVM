#include "limits.hpp"
#include "sema.hpp"
#include "bytecode.hpp"

#include <bit>
#include <utility>
#include <unordered_set>

namespace eyevm::compiler {
namespace {

using TK = Type::Kind;


// Модульная арифметика 2^64 без UB (ТЗ 9в).
std::int64_t wrapAdd(std::int64_t a, std::int64_t b) {
    return std::bit_cast<std::int64_t>(std::bit_cast<std::uint64_t>(a) +
                                       std::bit_cast<std::uint64_t>(b));
}
std::int64_t wrapSub(std::int64_t a, std::int64_t b) {
    return std::bit_cast<std::int64_t>(std::bit_cast<std::uint64_t>(a) -
                                       std::bit_cast<std::uint64_t>(b));
}
std::int64_t wrapMul(std::int64_t a, std::int64_t b) {
    return std::bit_cast<std::int64_t>(std::bit_cast<std::uint64_t>(a) *
                                       std::bit_cast<std::uint64_t>(b));
}
std::int64_t wrapNeg(std::int64_t a) {
    return std::bit_cast<std::int64_t>(std::uint64_t{0} - std::bit_cast<std::uint64_t>(a));
}

// Whether control can reach the end of a statement normally. Eye has no break.
// This pass runs after type checking, including on unreachable statements.
bool fallsThrough(const Stmt& stmt) {
    switch (stmt.kind) {
        case Stmt::Kind::Return:
            return false;
        case Stmt::Kind::Block:
            for (const auto& child : stmt.body) {
                if (child && !fallsThrough(*child)) return false;
            }
            return true;
        case Stmt::Kind::If:
            if (stmt.cond && stmt.cond->type.kind == TK::Bool && stmt.cond->is_const) {
                const auto& branch = stmt.cond->const_value != 0 ? stmt.then_body : stmt.else_body;
                return !branch || fallsThrough(*branch);
            }
            return !stmt.then_body || fallsThrough(*stmt.then_body) ||
                   !stmt.else_body || fallsThrough(*stmt.else_body);
        case Stmt::Kind::While:
            return !(stmt.cond && stmt.cond->type.kind == TK::Bool &&
                     stmt.cond->is_const && stmt.cond->const_value != 0);
        default:
            return true;
    }
}

} // namespace

Sema::Sema(Program& program, std::string file_name, bool keep_going,
           std::vector<CompileError>& errors)
    : program_(program), file_name_(std::move(file_name)),
      keep_going_(keep_going), errors_(errors) {}

void Sema::report(ErrorCode code, SourceLoc loc, std::string message) {
    this->errors_.push_back(CompileError{code, std::move(message), this->file_name_,
                                         loc.line, loc.column, {}});
}

bool Sema::failed() const {
    return !this->keep_going_ && !this->errors_.empty();
}

void Sema::pushScope() {
    this->scopes_.push_back(std::make_unique<Scope>());
}

void Sema::popScope() {
    this->scopes_.pop_back();
}

const Symbol* Sema::lookup(const std::string& name) const {
    for (auto it = this->scopes_.rbegin(); it != this->scopes_.rend(); ++it) {
        auto found = (*it)->find(name);
        if (found != (*it)->end()) {
            return &found->second;
        }
    }
    auto found = this->globals_.find(name);
    return found != this->globals_.end() ? &found->second : nullptr;
}

void Sema::declareLocal(const std::string& name, Symbol sym, SourceLoc loc) {
    Scope& scope = *this->scopes_.back();
    if (scope.count(name) != 0) {
        this->report(ErrorCode::CompileType, loc, "redefinition of '" + name + "'");
        return;
    }
    scope.emplace(name, std::move(sym));
}

void Sema::declareGlobal(const std::string& name, Symbol sym, SourceLoc loc) {
    if (this->globals_.count(name) != 0 || this->function_ids_.count(name) != 0 ||
        this->objects_.count(name) != 0) {
        this->report(ErrorCode::CompileType, loc, "redefinition of '" + name + "'");
        return;
    }
    this->globals_.emplace(name, std::move(sym));
}

void Sema::requireBool(const Expr& e, std::string_view context) {
    if (e.type.kind != TK::Bool && e.type.kind != TK::Error) {
        this->report(ErrorCode::CompileType, e.loc,
                      std::string(context) + " requires bool, got '" + typeToString(e.type) + "'");
    }
}

Type Sema::resolveType(const TypeNode& node, bool allow_void) {
    switch (node.kind) {
        case TypeNode::Kind::Int:    return primitiveType(TK::Int);
        case TypeNode::Kind::Bool:   return primitiveType(TK::Bool);
        case TypeNode::Kind::Char:   return primitiveType(TK::Char);
        case TypeNode::Kind::String: return primitiveType(TK::String);
        case TypeNode::Kind::Void:
            if (!allow_void) {
                this->report(ErrorCode::CompileType, node.loc, "type 'void' is not allowed here");
                return primitiveType(TK::Error);
            }
            return primitiveType(TK::Void);
        case TypeNode::Kind::Named: {
            auto it = this->objects_.find(node.name);
            if (it == this->objects_.end()) {
                this->report(ErrorCode::CompileUndefined, node.loc,
                              "unknown type '" + node.name + "'");
                return primitiveType(TK::Error);
            }
            return objectType(node.name);
        }
        case TypeNode::Kind::Array: {
            if (!node.elem || !node.size) {
                return primitiveType(TK::Error);
            }
            Type elem = this->resolveType(*node.elem, false);
            if (elem.kind == TK::Error) {
                return elem;
            }
            if (elem.kind == TK::Void || elem.kind == TK::String) {
                this->report(ErrorCode::CompileType, node.loc, "invalid array element type");
                return primitiveType(TK::Error);
            }
            this->checkExpr(*node.size);
            if (this->failed()) {
                return primitiveType(TK::Error);
            }
            if (!isNumeric(node.size->type) || !node.size->is_const) {
                this->report(ErrorCode::CompileType, node.size->loc,
                              "array length must be a constant integer expression");
                return primitiveType(TK::Error);
            }
            const std::int64_t len = node.size->const_value;
            if (len < 0 || len > MAX_ARRAY_LENGTH) {
                this->report(ErrorCode::CompileType, node.size->loc,
                              "array length out of range [0, " +
                                  std::to_string(MAX_ARRAY_LENGTH) + "]");
                return primitiveType(TK::Error);
            }
            return arrayType(std::move(elem), static_cast<std::uint64_t>(len));
        }
    }
    return primitiveType(TK::Error);
}

void Sema::collectObjects() {
    for (auto& obj : this->program_.objects) {
        if (this->failed()) return;
        if (this->objects_.count(obj->name) != 0 || this->globals_.count(obj->name) != 0) {
            this->report(ErrorCode::CompileType, obj->loc,
                          "redefinition of object '" + obj->name + "'");
            continue;
        }
        obj->type_id = this->next_type_id_++;
        std::unordered_set<std::string_view> field_names;
        for (auto& field : obj->fields) {
            field.type = this->resolveType(*field.type_node, false);
            if (field.type.kind != TK::Error && !isScalar(field.type)) {
                this->report(ErrorCode::CompileType, field.loc,
                              "object fields must be scalar (int/bool/char)");
                field.type = primitiveType(TK::Error);
            }
            if (!field_names.insert(field.name).second) {
                this->report(ErrorCode::CompileType, field.loc,
                              "duplicate field '" + field.name + "'");
            }
        }
        this->objects_.emplace(obj->name, obj.get());
    }
}

void Sema::resolveGlobals() {
    for (auto& decl : this->program_.globals) {
        if (this->failed()) return;
        this->checkVarDecl(*decl, true);
    }
    this->program_.global_count = this->next_global_slot_;
}

void Sema::collectFunctions() {
    for (std::size_t i = 0; i < this->program_.functions.size(); ++i) {
        if (this->failed()) return;
        FunctionDecl& fn = *this->program_.functions[i];
        if (this->function_ids_.count(fn.name) != 0 || this->globals_.count(fn.name) != 0 ||
            this->objects_.count(fn.name) != 0) {
            this->report(ErrorCode::CompileType, fn.loc,
                          "redefinition of '" + fn.name + "'");
            continue;
        }
        if (fn.params.size() > MAX_ARGUMENTS) {
            this->report(ErrorCode::CompileType, fn.loc,
                          "too many parameters (max " + std::to_string(MAX_ARGUMENTS) + ")");
        }
        fn.return_type = this->resolveType(*fn.return_type_node, true);
        if (fn.return_type.kind == TK::String && fn.name != "main") {
            this->report(ErrorCode::CompileType, fn.return_type_node->loc,
                          "string return types are not supported");
            fn.return_type = primitiveType(TK::Error);
        }
        std::unordered_set<std::string_view> param_names;
        for (std::size_t p = 0; p < fn.params.size(); ++p) {
            Param& param = fn.params[p];
            param.type = this->resolveType(*param.type_node, false);
            param.slot = static_cast<std::uint32_t>(p);
            if (param.type.kind == TK::String) {
                this->report(ErrorCode::CompileType, param.loc,
                              "string parameters are not supported");
                param.type = primitiveType(TK::Error);
            }
            if (!param_names.insert(param.name).second) {
                this->report(ErrorCode::CompileType, param.loc,
                              "duplicate parameter '" + param.name + "'");
            }
        }
        fn.func_index = static_cast<std::uint32_t>(i);
        this->function_ids_.emplace(fn.name, fn.func_index);
    }
}

void Sema::checkMain() {
    auto it = this->function_ids_.find("main");
    if (it == this->function_ids_.end()) {
        this->report(ErrorCode::CompileBadMain, SourceLoc{1, 1},
                      "function 'main' is not defined");
        return;
    }
    FunctionDecl& fn = *this->program_.functions[it->second];
    if (!fn.params.empty()) {
        this->report(ErrorCode::CompileBadMain, fn.loc, "main must have no parameters");
    }
    if (fn.return_type.kind != TK::Int && fn.return_type.kind != TK::Error) {
        this->report(ErrorCode::CompileBadMain, fn.loc, "main must return int");
    }
    this->program_.main_index = it->second;
}

bool Sema::run() {
    this->collectObjects();
    this->resolveGlobals();
    this->collectFunctions();
    this->checkMain();
    for (auto& fn : this->program_.functions) {
        if (this->failed()) break;
        this->checkFunction(*fn);
    }
    return this->errors_.empty();
}

void Sema::checkFunction(FunctionDecl& fn) {
    this->current_function_ = &fn;
    this->next_local_ = static_cast<std::uint32_t>(fn.params.size());
    this->pushScope();
    for (const auto& param : fn.params) {
        Symbol sym;
        sym.type = param.type;
        sym.slot = param.slot;
        this->declareLocal(param.name, std::move(sym), param.loc);
    }
    if (fn.body) {
        for (auto& stmt : fn.body->body) {
            if (this->failed()) break;
            if (stmt) this->checkStmt(*stmt);
        }
    }
    if (!this->failed() && fn.body && fn.return_type.kind != TK::Void &&
        fn.return_type.kind != TK::Error && fallsThrough(*fn.body)) {
        this->report(ErrorCode::CompileType, fn.loc,
                     "non-void function '" + fn.name + "' may reach its end without return");
    }
    this->popScope();
    fn.nlocals = this->next_local_ - static_cast<std::uint32_t>(fn.params.size());
    this->current_function_ = nullptr;
}

void Sema::checkBlock(Stmt& block, bool new_scope) {
    if (new_scope) this->pushScope();
    for (auto& stmt : block.body) {
        if (this->failed()) break;
        if (stmt) this->checkStmt(*stmt);
    }
    if (new_scope) this->popScope();
}

void Sema::checkVarDecl(VarDecl& decl, bool is_global) {
    decl.is_global = is_global;
    Type t = this->resolveType(*decl.type_node, false);
    decl.type = t;
    if (t.kind == TK::Error) return;
    if (t.kind == TK::Void) {
        this->report(ErrorCode::CompileType, decl.loc, "variable cannot have type 'void'");
        return;
    }
    if (decl.is_const && !decl.init) {
        this->report(ErrorCode::CompileType, decl.loc,
                      "const variable '" + decl.name + "' requires an initializer");
    }

    // string — только compile-time константа (ТЗ 17б).
    if (t.kind == TK::String) {
        if (!decl.is_const) {
            this->report(ErrorCode::CompileType, decl.loc, "string variables must be const");
        }
        if (!decl.init) {
            this->report(ErrorCode::CompileType, decl.loc, "string requires an initializer");
            return;
        }
        this->checkExpr(*decl.init);
        if (decl.init->type.kind != TK::String || !decl.init->is_const) {
            this->report(ErrorCode::CompileType, decl.loc,
                          "string initializer must be a constant string");
            return;
        }
        Symbol sym;
        sym.type = t;
        sym.is_const = true;
        sym.const_str = decl.init->const_str;
        if (is_global) this->declareGlobal(decl.name, std::move(sym), decl.loc);
        else this->declareLocal(decl.name, std::move(sym), decl.loc);
        return;
    }

    if (is_global) {
        if (t.kind == TK::Array || t.kind == TK::Object) {
            this->report(ErrorCode::CompileType, decl.loc,
                          "global arrays/objects are not supported (declare them locally)");
            return;
        }
        if (decl.is_const) {
            if (!decl.init) return;
            this->checkExpr(*decl.init);
            if (!decl.init->is_const || !isAssignable(t, decl.init->type)) {
                this->report(ErrorCode::CompileType, decl.loc,
                              "const initializer must be a constant expression of matching type");
                return;
            }
            Symbol sym;
            sym.type = t;
            sym.is_const = true;
            sym.const_value = decl.init->const_value;
            this->declareGlobal(decl.name, std::move(sym), decl.loc);
            return;
        }
        if (decl.init) {
            this->checkExpr(*decl.init);
            if (!isAssignable(t, decl.init->type)) {
                this->report(ErrorCode::CompileType, decl.loc,
                              "cannot initialize '" + typeToString(t) + "' with '" +
                                  typeToString(decl.init->type) + "'");
            }
            if (!decl.init->is_const) {
                this->report(ErrorCode::CompileType, decl.loc,
                              "global initializer must be a constant expression");
                return;
            }
            decl.global_init = decl.init->const_value;
        }
        decl.slot = this->next_global_slot_++;
        Symbol sym;
        sym.type = t;
        sym.is_global = true;
        sym.slot = decl.slot;
        this->declareGlobal(decl.name, std::move(sym), decl.loc);
        return;
    }

    // Локальная переменная.
    if (t.kind == TK::Array || t.kind == TK::Object) {
        if (decl.init) {
            if (decl.init->kind == Expr::Kind::InitList) {
                const ObjectDecl* obj =
                    t.kind == TK::Object ? this->program_.findObject(t.object_name) : nullptr;
                const std::size_t expected =
                    t.kind == TK::Array
                        ? static_cast<std::size_t>(t.array_len)
                        : (obj ? obj->fields.size() : 0);
                if (decl.init->items.size() != expected) {
                    this->report(ErrorCode::CompileType, decl.init->loc,
                                  "initializer expects " + std::to_string(expected) +
                                      " values, got " + std::to_string(decl.init->items.size()));
                }
                for (std::size_t i = 0; i < decl.init->items.size(); ++i) {
                    Expr& item = *decl.init->items[i];
                    this->checkExpr(item);
                    Type want = t.kind == TK::Array
                                    ? (t.elem ? *t.elem : primitiveType(TK::Error))
                                    : (obj && i < obj->fields.size()
                                           ? obj->fields[i].type
                                           : primitiveType(TK::Error));
                    if (!isAssignable(want, item.type)) {
                        this->report(ErrorCode::CompileType, item.loc,
                                      "initializer element type mismatch: expected '" +
                                          typeToString(want) + "', got '" +
                                          typeToString(item.type) + "'");
                    }
                }
            } else {
                // Копия ссылки на массив/объект того же типа.
                this->checkExpr(*decl.init);
                if (!typesEqual(t, decl.init->type) &&
                    decl.init->type.kind != TK::Error) {
                    this->report(ErrorCode::CompileType, decl.loc,
                                  "initializer type mismatch for '" + decl.name + "'");
                }
            }
        } else if (t.kind == TK::Object) {
            this->report(ErrorCode::CompileSyntax, decl.loc,
                          "object variable '" + decl.name + "' requires an initializer");
            return;
        }
    } else if (decl.init) {
        this->checkExpr(*decl.init);
        if (!isAssignable(t, decl.init->type)) {
            this->report(ErrorCode::CompileType, decl.loc,
                          "cannot initialize '" + typeToString(t) + "' with '" +
                              typeToString(decl.init->type) + "'");
        }
        if (decl.is_const && !decl.init->is_const) {
            this->report(ErrorCode::CompileType, decl.loc,
                          "const initializer must be a constant expression");
        }
    }

    decl.slot = this->next_local_++;
    const std::uint32_t argc =
        this->current_function_ ? static_cast<std::uint32_t>(this->current_function_->params.size())
                                : 0;
    if (this->next_local_ - argc > MAX_LOCALS) {
        this->report(ErrorCode::CompileType, decl.loc, "too many local variables");
        return;
    }
    Symbol sym;
    sym.type = t;
    sym.is_const = decl.is_const;
    sym.slot = decl.slot;
    if (decl.is_const && decl.init && decl.init->is_const && isScalar(t)) {
        sym.const_value = decl.init->const_value;
    }
    this->declareLocal(decl.name, std::move(sym), decl.loc);
}

void Sema::checkAssign(Stmt& stmt) {
    Expr& target = *stmt.target;
    Expr& value = *stmt.value;
    this->checkExpr(value);
    if (this->failed()) return;

    if (target.kind == Expr::Kind::Name) {
        const Symbol* sym = this->lookup(target.text);
        if (!sym) {
            this->report(ErrorCode::CompileUndefined, target.loc,
                          "undefined identifier '" + target.text + "'");
            target.type = primitiveType(TK::Error);
            return;
        }
        if (sym->is_const) {
            this->report(ErrorCode::CompileType, target.loc,
                          "cannot assign to const '" + target.text + "'");
        }
        target.type = sym->type;
        target.storage = sym->is_global ? Expr::Storage::Global : Expr::Storage::Local;
        target.slot = sym->slot;
        if (!isAssignable(sym->type, value.type)) {
            this->report(ErrorCode::CompileType, target.loc,
                          "cannot assign '" + typeToString(value.type) + "' to '" +
                              typeToString(sym->type) + "'");
        }
        return;
    }

    // Index / Field.
    this->checkExpr(target);
    const Expr* base = target.lhs.get();
    while (base && (base->kind == Expr::Kind::Index || base->kind == Expr::Kind::Field)) {
        base = base->lhs.get();
    }
    if (base && base->kind == Expr::Kind::Name) {
        const Symbol* sym = this->lookup(base->text);
        if (sym && sym->is_const) {
            this->report(ErrorCode::CompileType, target.loc,
                          "cannot modify through const '" + base->text + "'");
        }
    }
    if (!isAssignable(target.type, value.type)) {
        this->report(ErrorCode::CompileType, target.loc,
                      "cannot assign '" + typeToString(value.type) + "' to '" +
                          typeToString(target.type) + "'");
    }
}

void Sema::checkCall(Expr& e) {
    auto it = this->function_ids_.find(e.text);
    if (it == this->function_ids_.end()) {
        this->report(ErrorCode::CompileUndefined, e.loc, "unknown function '" + e.text + "'");
        e.type = primitiveType(TK::Error);
        for (auto& arg : e.items) {
            if (arg) this->checkExpr(*arg);
        }
        return;
    }
    const FunctionDecl& fn = *this->program_.functions[it->second];
    if (e.items.size() != fn.params.size()) {
        this->report(ErrorCode::CompileType, e.loc,
                      "function '" + e.text + "' expects " +
                          std::to_string(fn.params.size()) + " arguments, got " +
                          std::to_string(e.items.size()));
    }
    for (std::size_t i = 0; i < e.items.size(); ++i) {
        if (!e.items[i]) continue;
        this->checkExpr(*e.items[i]);
        if (i < fn.params.size() &&
            !isAssignable(fn.params[i].type, e.items[i]->type)) {
            this->report(ErrorCode::CompileType, e.items[i]->loc,
                          "argument " + std::to_string(i + 1) + " of '" + e.text +
                              "': expected '" + typeToString(fn.params[i].type) + "', got '" +
                              typeToString(e.items[i]->type) + "'");
        }
    }
    e.func_id = it->second;
    e.type = fn.return_type;
}

void Sema::checkPrint(const Expr& e) {
    switch (e.type.kind) {
        case TK::Int:
        case TK::Bool:
        case TK::Char:
        case TK::Error:
            return;
        case TK::String:
            if (!e.is_const) {
                this->report(ErrorCode::CompileType, e.loc,
                              "string argument of print must be a compile-time constant");
            }
            return;
        case TK::Array:
            if (e.type.elem && e.type.elem->kind == TK::Char) {
                return;
            }
            break;
        default:
            break;
    }
    this->report(ErrorCode::CompileType, e.loc,
                  "print does not support type '" + typeToString(e.type) + "'");
}

void Sema::checkExpr(Expr& e) {
    if (this->failed()) return;
    switch (e.kind) {
        case Expr::Kind::IntLit:
            e.type = primitiveType(TK::Int);
            e.is_const = true;
            e.const_value = e.value;
            return;
        case Expr::Kind::BoolLit:
            e.type = primitiveType(TK::Bool);
            e.is_const = true;
            e.const_value = e.value;
            return;
        case Expr::Kind::CharLit:
            e.type = primitiveType(TK::Char);
            e.is_const = true;
            e.const_value = e.value;
            return;
        case Expr::Kind::StringLit:
            e.type = primitiveType(TK::String);
            e.is_const = true;
            e.const_str = e.text;
            return;
        case Expr::Kind::ReadInt:
            e.type = primitiveType(TK::Int);
            return;
        case Expr::Kind::ReadChar:
            e.type = primitiveType(TK::Char);
            return;
        case Expr::Kind::Name: {
            const Symbol* sym = this->lookup(e.text);
            if (!sym) {
                if (this->function_ids_.count(e.text) != 0) {
                    this->report(ErrorCode::CompileType, e.loc,
                                  "function '" + e.text + "' is not a value");
                } else {
                    this->report(ErrorCode::CompileUndefined, e.loc,
                                  "undefined identifier '" + e.text + "'");
                }
                e.type = primitiveType(TK::Error);
                return;
            }
            e.type = sym->type;
            if (sym->is_const && sym->type.kind == TK::String) {
                e.storage = Expr::Storage::ConstString;
                e.is_const = true;
                e.const_str = sym->const_str;
            } else if (sym->is_const && isScalar(sym->type)) {
                e.storage = Expr::Storage::ConstValue;
                e.is_const = true;
                e.const_value = sym->const_value;
            } else {
                e.storage = sym->is_global ? Expr::Storage::Global : Expr::Storage::Local;
                e.slot = sym->slot;
            }
            return;
        }
        case Expr::Kind::Unary: {
            if (!e.lhs) { e.type = primitiveType(TK::Error); return; }
            this->checkExpr(*e.lhs);
            const Type& ot = e.lhs->type;
            if (ot.kind == TK::Error) { e.type = primitiveType(TK::Error); return; }
            if (e.un_op == UnOp::LogNot) {
                this->requireBool(*e.lhs, "operator '!'");
                e.type = primitiveType(TK::Bool);
                if (e.lhs->is_const) {
                    e.is_const = true;
                    e.const_value = e.lhs->const_value == 0 ? 1 : 0;
                }
                return;
            }
            if (!isNumeric(ot)) {
                this->report(ErrorCode::CompileType, e.loc,
                              "unary operator requires int/char operand");
                e.type = primitiveType(TK::Error);
                return;
            }
            e.type = primitiveType(TK::Int);
            if (e.lhs->is_const) {
                e.is_const = true;
                e.const_value = wrapNeg(e.lhs->const_value);
            }
            return;
        }
        case Expr::Kind::Binary: {
            if (!e.lhs || !e.rhs) { e.type = primitiveType(TK::Error); return; }
            this->checkExpr(*e.lhs);
            this->checkExpr(*e.rhs);
            const Type& lt = e.lhs->type;
            const Type& rt = e.rhs->type;
            if (lt.kind == TK::Error || rt.kind == TK::Error) {
                e.type = primitiveType(TK::Error);
                return;
            }
            const bool both_const = e.lhs->is_const && e.rhs->is_const;
            const std::int64_t a = e.lhs->const_value;
            const std::int64_t b = e.rhs->const_value;
            switch (e.bin_op) {
                case BinOp::Add: case BinOp::Sub: case BinOp::Mul:
                case BinOp::Div: case BinOp::Mod: {
                    if (!isNumeric(lt) || !isNumeric(rt)) {
                        this->report(ErrorCode::CompileType, e.loc,
                                      "arithmetic operator requires int/char operands");
                        e.type = primitiveType(TK::Error);
                        return;
                    }
                    e.type = primitiveType(TK::Int);
                    if (!both_const) return;
                    e.is_const = true;
                    switch (e.bin_op) {
                        case BinOp::Add: e.const_value = wrapAdd(a, b); break;
                        case BinOp::Sub: e.const_value = wrapSub(a, b); break;
                        case BinOp::Mul: e.const_value = wrapMul(a, b); break;
                        case BinOp::Div:
                        case BinOp::Mod:
                            if (b == 0) {
                                this->report(ErrorCode::CompileType, e.loc,
                                              "division by zero in constant expression");
                                e.is_const = false;
                                e.type = primitiveType(TK::Error);
                                return;
                            }
                            if (a == INT64_MIN && b == -1) {
                                if (e.bin_op == BinOp::Div) {
                                    this->report(ErrorCode::CompileType, e.loc,
                                                  "integer overflow in constant division");
                                    e.is_const = false;
                                    e.type = primitiveType(TK::Error);
                                    return;
                                }
                                e.const_value = 0;
                                return;
                            }
                            e.const_value = e.bin_op == BinOp::Div ? a / b : a % b;
                            break;
                        default: break; // Other operators handled by the outer switch.
                    }
                    return;
                }
                case BinOp::Eq: case BinOp::Ne: case BinOp::Lt:
                case BinOp::Le: case BinOp::Gt: case BinOp::Ge: {
                    const bool numeric = isNumeric(lt) && isNumeric(rt);
                    const bool bool_eq = lt.kind == TK::Bool && rt.kind == TK::Bool &&
                                         (e.bin_op == BinOp::Eq || e.bin_op == BinOp::Ne);
                    if (!numeric && !bool_eq) {
                        this->report(ErrorCode::CompileType, e.loc,
                                      "comparison operands have incompatible types");
                        e.type = primitiveType(TK::Error);
                        return;
                    }
                    e.type = primitiveType(TK::Bool);
                    if (!both_const) return;
                    e.is_const = true;
                    bool result = false;
                    switch (e.bin_op) {
                        case BinOp::Eq: result = a == b; break;
                        case BinOp::Ne: result = a != b; break;
                        case BinOp::Lt: result = a < b;  break;
                        case BinOp::Le: result = a <= b; break;
                        case BinOp::Gt: result = a > b;  break;
                        default:        result = a >= b; break;
                    }
                    e.const_value = result ? 1 : 0;
                    return;
                }
                case BinOp::LogAnd: case BinOp::LogOr: {
                    this->requireBool(*e.lhs, "logical operator");
                    this->requireBool(*e.rhs, "logical operator");
                    e.type = primitiveType(TK::Bool);
                    if (both_const) {
                        e.is_const = true;
                        const bool la = a != 0;
                        const bool rb = b != 0;
                        e.const_value = (e.bin_op == BinOp::LogAnd ? (la && rb) : (la || rb)) ? 1 : 0;
                    }
                    return;
                }
            }
            e.type = primitiveType(TK::Error);
            return;
        }
        case Expr::Kind::Call:
            this->checkCall(e);
            return;
        case Expr::Kind::Index: {
            if (!e.lhs || !e.rhs) { e.type = primitiveType(TK::Error); return; }
            this->checkExpr(*e.lhs);
            this->checkExpr(*e.rhs);
            const Type& bt = e.lhs->type;
            if (bt.kind == TK::Error) { e.type = primitiveType(TK::Error); return; }
            if (bt.kind != TK::Array) {
                this->report(ErrorCode::CompileType, e.loc,
                              "indexing requires an array, got '" + typeToString(bt) + "'");
                e.type = primitiveType(TK::Error);
                return;
            }
            if (!isNumeric(e.rhs->type) && e.rhs->type.kind != TK::Error) {
                this->report(ErrorCode::CompileType, e.rhs->loc,
                              "array index must be int/char");
            }
            e.type = bt.elem ? *bt.elem : primitiveType(TK::Error);
            return;
        }
        case Expr::Kind::Field: {
            if (!e.lhs) { e.type = primitiveType(TK::Error); return; }
            this->checkExpr(*e.lhs);
            const Type& bt = e.lhs->type;
            if (bt.kind == TK::Error) { e.type = primitiveType(TK::Error); return; }
            if (bt.kind != TK::Object) {
                this->report(ErrorCode::CompileType, e.loc,
                              "field access requires an object, got '" + typeToString(bt) + "'");
                e.type = primitiveType(TK::Error);
                return;
            }
            const ObjectDecl* obj = this->program_.findObject(bt.object_name);
            if (!obj) { e.type = primitiveType(TK::Error); return; }
            for (std::size_t i = 0; i < obj->fields.size(); ++i) {
                if (obj->fields[i].name == e.text) {
                    e.field_offset = static_cast<std::uint32_t>(i + 1); // ТЗ 16б
                    e.type = obj->fields[i].type;
                    return;
                }
            }
            this->report(ErrorCode::CompileUndefined, e.loc,
                          "object '" + bt.object_name + "' has no field '" + e.text + "'");
            e.type = primitiveType(TK::Error);
            return;
        }
        case Expr::Kind::InitList:
            this->report(ErrorCode::CompileType, e.loc,
                          "initializer list is only allowed in variable declarations");
            e.type = primitiveType(TK::Error);
            return;
    }
}

void Sema::checkStmt(Stmt& stmt) {
    if (this->failed()) return;
    switch (stmt.kind) {
        case Stmt::Kind::Block:
            this->checkBlock(stmt, true);
            return;
        case Stmt::Kind::VarDecl:
            if (stmt.decl) this->checkVarDecl(*stmt.decl, false);
            return;
        case Stmt::Kind::Assign:
            if (stmt.target && stmt.value) this->checkAssign(stmt);
            return;
        case Stmt::Kind::ExprStmt:
            if (stmt.value) this->checkExpr(*stmt.value);
            return;
        case Stmt::Kind::If:
        case Stmt::Kind::While:
            if (stmt.cond) {
                this->checkExpr(*stmt.cond);
                this->requireBool(*stmt.cond,
                                   stmt.kind == Stmt::Kind::If ? "if condition" : "while condition");
            }
            if (stmt.then_body) this->checkStmt(*stmt.then_body);
            if (stmt.else_body) this->checkStmt(*stmt.else_body);
            return;
        case Stmt::Kind::Return: {
            if (!this->current_function_) return;
            const Type& rt = this->current_function_->return_type;
            if (rt.kind == TK::Void) {
                if (stmt.value) {
                    this->report(ErrorCode::CompileType, stmt.loc,
                                  "void function cannot return a value");
                }
                return;
            }
            if (!stmt.value) {
                this->report(ErrorCode::CompileType, stmt.loc,
                              "non-void function must return a value");
                return;
            }
            this->checkExpr(*stmt.value);
            if (!isAssignable(rt, stmt.value->type)) {
                this->report(ErrorCode::CompileType, stmt.loc,
                              "cannot return '" + typeToString(stmt.value->type) +
                                  "' from function returning '" + typeToString(rt) + "'");
            }
            return;
        }
        case Stmt::Kind::Print:
            if (stmt.value) {
                this->checkExpr(*stmt.value);
                this->checkPrint(*stmt.value);
            }
            return;
        case Stmt::Kind::PrintEndl:
            return;
        case Stmt::Kind::Free:
            if (stmt.value) {
                this->checkExpr(*stmt.value);
                const TK k = stmt.value->type.kind;
                if (k != TK::Array && k != TK::Object && k != TK::Error) {
                    this->report(ErrorCode::CompileType, stmt.loc,
                                  "free expects an array or object, got '" +
                                      typeToString(stmt.value->type) + "'");
                }
            }
            return;
    }
}

} // namespace eyevm::compiler
