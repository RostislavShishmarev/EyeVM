#include "codegen.hpp"

#include <utility>

namespace eyevm::compiler {

Codegen::Codegen(const Program& program, std::string file)
    : program_(program), file_(std::move(file)) {}

void Codegen::fail(std::string message, SourceLoc loc) {
    if (!this->error_) {
        this->error_ = CompileError{ErrorCode::CompileType, std::move(message),
                                    this->file_, loc.line, loc.column, {}};
    }
}

bool Codegen::failed() const {
    return this->error_.has_value();
}

void Codegen::op(Opcode opcode) {
    this->code_.push_back(static_cast<std::uint8_t>(opcode));
}

void Codegen::u16(std::uint16_t v) { appendU16(this->code_, v); }
void Codegen::u32(std::uint32_t v) { appendU32(this->code_, v); }
void Codegen::i64(std::int64_t v) { appendI64(this->code_, v); }

std::uint32_t Codegen::here() const {
    return static_cast<std::uint32_t>(this->code_.size());
}

std::size_t Codegen::jump(Opcode opcode) {
    this->op(opcode);
    const std::size_t pos = this->code_.size();
    this->u32(0);
    return pos;
}

void Codegen::patch(std::size_t pos, std::uint32_t target, SourceLoc loc) {
    if (target > this->code_.size() || pos + 4 > this->code_.size()) {
        this->fail("internal: jump target out of code segment", loc);
        return;
    }
    for (unsigned i = 0; i < 4; ++i) {
        this->code_[pos + i] = static_cast<std::uint8_t>((target >> (8u * i)) & 0xFFu);
    }
}

std::uint32_t Codegen::internInt(std::int64_t v, SourceLoc loc) {
    auto it = this->int_consts_.find(v);
    if (it != this->int_consts_.end()) {
        return it->second;
    }
    if (this->constants_.size() >= MAX_CONST_COUNT) {
        this->fail("constant pool limit exceeded", loc);
        return 0;
    }
    const auto index = static_cast<std::uint32_t>(this->constants_.size());
    this->constants_.emplace_back(std::in_place_type<std::int64_t>, v);
    this->int_consts_.emplace(v, index);
    return index;
}

std::uint32_t Codegen::internString(const std::string& s, SourceLoc loc) {
    auto it = this->str_consts_.find(s);
    if (it != this->str_consts_.end()) {
        return it->second;
    }
    if (s.size() > MAX_STRING_CONST_SIZE) {
        this->fail("string constant exceeds 1 MiB", loc);
        return 0;
    }
    if (this->constants_.size() >= MAX_CONST_COUNT) {
        this->fail("constant pool limit exceeded", loc);
        return 0;
    }
    const auto index = static_cast<std::uint32_t>(this->constants_.size());
    this->constants_.emplace_back(std::in_place_type<std::string>, s);
    this->str_consts_.emplace(s, index);
    return index;
}

void Codegen::pushInt(std::int64_t v, SourceLoc loc) {
    if (v >= INT32_MIN && v <= INT32_MAX) {
        this->op(Opcode::PushImm);
        this->i64(v);
    } else {
        this->op(Opcode::PushConst);
        this->u32(this->internInt(v, loc));
    }
}

std::uint32_t Codegen::allocTemp(SourceLoc loc) {
    const std::uint32_t slot = this->next_local_++;
    if (this->next_local_ - this->current_argc_ > MAX_LOCALS) {
        this->fail("too many locals (including compiler temporaries)", loc);
    }
    return slot;
}

std::expected<LoadedProgram, CompileError> Codegen::run() {
    LoadedProgram image;
    image.globals_init.assign(this->program_.global_count, 0);
    for (const auto& g : this->program_.globals) {
        if (!g->is_const && isScalar(g->type) && g->slot < image.globals_init.size()) {
            image.globals_init[g->slot] = g->global_init;
        }
    }
    for (const auto& fn : this->program_.functions) {
        if (this->failed()) {
            break;
        }
        this->genFunction(*fn);
    }
    if (this->failed()) {
        return std::unexpected(*this->error_);
    }
    image.code = std::move(this->code_);
    image.constants = std::move(this->constants_);
    image.functions = std::move(this->functions_);
    image.entry_func = this->program_.main_index;
    return image;
}

void Codegen::genFunction(const FunctionDecl& fn) {
    FunctionMeta meta;
    meta.entry_pc = this->here();
    meta.argc = static_cast<std::uint16_t>(fn.params.size());
    meta.name_const = this->internString(fn.name, fn.loc);
    this->current_argc_ = meta.argc;
    this->next_local_ = static_cast<std::uint32_t>(meta.argc) + fn.nlocals;
    this->print_temp_base_.reset();

    if (fn.body) {
        this->genStmt(*fn.body);
    }
    // Void uses one dummy result word. A non-void function has no reachable
    // fallthrough (checked by Sema); HALT is an unreachable structural target
    // for patched branches and satisfies the required final opcode.
    if (fn.return_type.kind == Type::Kind::Void) {
        this->pushInt(0, fn.loc);
        this->op(Opcode::Ret);
    } else {
        this->op(Opcode::Halt);
    }

    if (this->next_local_ - this->current_argc_ > MAX_LOCALS) {
        this->fail("too many locals in function '" + fn.name + "'", fn.loc);
        return;
    }
    meta.nlocals = static_cast<std::uint16_t>(this->next_local_ - this->current_argc_);
    this->functions_.push_back(meta);
    if (this->code_.size() > MAX_CODE_SIZE) {
        this->fail("code size limit exceeded", fn.loc);
    }
}

void Codegen::genStmt(const Stmt& stmt) {
    if (this->failed()) {
        return;
    }
    switch (stmt.kind) {
        case Stmt::Kind::Block:
            for (const auto& s : stmt.body) {
                if (s) {
                    this->genStmt(*s);
                }
            }
            return;
        case Stmt::Kind::VarDecl:
            if (stmt.decl) {
                this->genVarDecl(*stmt.decl);
            }
            return;
        case Stmt::Kind::Assign:
            this->genAssign(stmt);
            return;
        case Stmt::Kind::ExprStmt:
            if (stmt.value) {
                this->genExpr(*stmt.value);
                this->op(Opcode::Pop);
            }
            return;
        case Stmt::Kind::If: {
            this->genExpr(*stmt.cond);
            const std::size_t jz = this->jump(Opcode::Jz);
            this->genStmt(*stmt.then_body);
            if (stmt.else_body) {
                const std::size_t jend = this->jump(Opcode::Jmp);
                this->patch(jz, this->here(), stmt.loc);
                this->genStmt(*stmt.else_body);
                this->patch(jend, this->here(), stmt.loc);
            } else {
                this->patch(jz, this->here(), stmt.loc);
            }
            return;
        }
        case Stmt::Kind::While: {
            const std::uint32_t loop_start = this->here();
            this->genExpr(*stmt.cond);
            const std::size_t jz = this->jump(Opcode::Jz);
            this->genStmt(*stmt.then_body);
            this->op(Opcode::Jmp);
            this->u32(loop_start);
            this->patch(jz, this->here(), stmt.loc);
            return;
        }
        case Stmt::Kind::Return:
            if (stmt.value) {
                this->genExpr(*stmt.value);
            } else {
                this->pushInt(0, stmt.loc);
            }
            this->op(Opcode::Ret);
            return;
        case Stmt::Kind::Print:
            if (stmt.value) {
                this->genPrint(*stmt.value);
            }
            return;
        case Stmt::Kind::PrintEndl:
            this->op(Opcode::PrintEndl);
            return;
        case Stmt::Kind::Free:
            if (stmt.value) {
                this->genExpr(*stmt.value);
                this->op(Opcode::Free);
            }
            return;
    }
}

void Codegen::genVarDecl(const VarDecl& decl) {
    if (decl.is_global || decl.type.kind == Type::Kind::String) {
        return;
    }
    using TK = Type::Kind;
    if (decl.type.kind == TK::Array) {
        if (decl.init && decl.init->kind != Expr::Kind::InitList) {
            this->genExpr(*decl.init);
            this->op(Opcode::StoreLocal);
            this->u32(decl.slot);
            return;
        }
        this->pushInt(static_cast<std::int64_t>(decl.type.array_len), decl.loc);
        this->op(Opcode::NewArray);
        if (decl.init) {
            for (std::size_t i = 0; i < decl.init->items.size(); ++i) {
                this->op(Opcode::Dup);
                this->pushInt(static_cast<std::int64_t>(i), decl.loc);
                this->genExpr(*decl.init->items[i]);
                this->op(Opcode::StoreElem);
            }
        }
        this->op(Opcode::StoreLocal);
        this->u32(decl.slot);
        return;
    }
    if (decl.type.kind == TK::Object) {
        if (decl.init && decl.init->kind != Expr::Kind::InitList) {
            this->genExpr(*decl.init);
            this->op(Opcode::StoreLocal);
            this->u32(decl.slot);
            return;
        }
        const ObjectDecl* obj = this->program_.findObject(decl.type.object_name);
        if (!obj || !decl.init) {
            this->fail("internal: object initializer missing", decl.loc);
            return;
        }
        // Спека 4.7: data[0] = type_id, поля со смещений 1..N.
        this->pushInt(static_cast<std::int64_t>(obj->fields.size() + 1), decl.loc);
        this->op(Opcode::Alloc);
        this->op(Opcode::Dup);
        this->pushInt(0, decl.loc);
        this->pushInt(static_cast<std::int64_t>(obj->type_id), decl.loc);
        this->op(Opcode::StoreAt);
        for (std::size_t i = 0; i < decl.init->items.size(); ++i) {
            this->op(Opcode::Dup);
            this->pushInt(static_cast<std::int64_t>(i + 1), decl.loc);
            this->genExpr(*decl.init->items[i]);
            this->op(Opcode::StoreAt);
        }
        this->op(Opcode::StoreLocal);
        this->u32(decl.slot);
        return;
    }
    if (decl.init) {
        this->genExpr(*decl.init);
    } else {
        this->pushInt(0, decl.loc);
    }
    this->op(Opcode::StoreLocal);
    this->u32(decl.slot);
}

void Codegen::genAssign(const Stmt& stmt) {
    const Expr& target = *stmt.target;
    switch (target.kind) {
        case Expr::Kind::Name:
            this->genExpr(*stmt.value);
            this->op(target.storage == Expr::Storage::Global ? Opcode::StoreGlobal
                                                             : Opcode::StoreLocal);
            this->u32(target.slot);
            return;
        case Expr::Kind::Index:
            this->genExpr(*target.lhs);
            this->genExpr(*target.rhs);
            this->genExpr(*stmt.value);
            this->op(Opcode::StoreElem);
            return;
        case Expr::Kind::Field:
            this->genExpr(*target.lhs);
            this->pushInt(static_cast<std::int64_t>(target.field_offset), target.loc);
            this->genExpr(*stmt.value);
            this->op(Opcode::StoreAt);
            return;
        default:
            this->fail("internal: invalid assignment target", target.loc);
            return;
    }
}

void Codegen::genPrint(const Expr& value) {
    using TK = Type::Kind;
    switch (value.type.kind) {
        case TK::Int:
            this->genExpr(value);
            this->op(Opcode::PrintInt);
            return;
        case TK::Bool:
            this->genExpr(value);
            this->op(Opcode::PrintBool);
            return;
        case TK::Char:
            this->genExpr(value);
            this->op(Opcode::PrintChar);
            return;
        case TK::String:
            this->op(Opcode::PrintStr);
            this->u32(this->internString(value.const_str, value.loc));
            return;
        case TK::Array: {
            // The print loop owns these slots only until it finishes. Calls
            // made while evaluating the operand use independent VM frames.
            if (!this->print_temp_base_) {
                this->print_temp_base_ = this->allocTemp(value.loc);
                this->allocTemp(value.loc);
                if (this->failed()) {
                    return;
                }
            }
            const std::uint32_t t_addr = *this->print_temp_base_;
            const std::uint32_t t_i = t_addr + 1;
            this->genExpr(value);
            this->op(Opcode::StoreLocal);
            this->u32(t_addr);
            this->pushInt(0, value.loc);
            this->op(Opcode::StoreLocal);
            this->u32(t_i);
            const std::uint32_t loop = this->here();
            this->op(Opcode::LoadLocal);
            this->u32(t_i);
            this->op(Opcode::LoadLocal);
            this->u32(t_addr);
            this->op(Opcode::ArrayLen);
            this->op(Opcode::CmpLt);
            const std::size_t jz = this->jump(Opcode::Jz);
            this->op(Opcode::LoadLocal);
            this->u32(t_addr);
            this->op(Opcode::LoadLocal);
            this->u32(t_i);
            this->op(Opcode::LoadElem);
            this->op(Opcode::PrintChar);
            this->op(Opcode::LoadLocal);
            this->u32(t_i);
            this->pushInt(1, value.loc);
            this->op(Opcode::Add);
            this->op(Opcode::StoreLocal);
            this->u32(t_i);
            this->op(Opcode::Jmp);
            this->u32(loop);
            this->patch(jz, this->here(), value.loc);
            return;
        }
        default:
            this->fail("internal: unsupported print type", value.loc);
            return;
    }
}

void Codegen::genExpr(const Expr& e) {
    if (this->failed()) {
        return;
    }
    if (e.is_const && isScalar(e.type)) {
        this->pushInt(e.const_value, e.loc);
        return;
    }
    switch (e.kind) {
        case Expr::Kind::IntLit:
        case Expr::Kind::BoolLit:
        case Expr::Kind::CharLit:
            this->pushInt(e.value, e.loc);
            return;
        case Expr::Kind::Name:
            switch (e.storage) {
                case Expr::Storage::Local:
                    this->op(Opcode::LoadLocal);
                    this->u32(e.slot);
                    return;
                case Expr::Storage::Global:
                    this->op(Opcode::LoadGlobal);
                    this->u32(e.slot);
                    return;
                case Expr::Storage::ConstValue:
                    this->pushInt(e.const_value, e.loc);
                    return;
                default:
                    this->fail("internal: string/unresolved value in expression", e.loc);
                    return;
            }
        case Expr::Kind::Unary:
            this->genExpr(*e.lhs);
            if (e.un_op == UnOp::Neg) {
                this->op(Opcode::Neg);
            } else {
                // !a -> PUSH_IMM 0; CMP_EQ (спека 3.8: NOT побитовый)
                this->pushInt(0, e.loc);
                this->op(Opcode::CmpEq);
            }
            return;
        case Expr::Kind::Binary:
            // Спека 3.8: оба операнда вычисляются всегда, ленивости нет.
            this->genExpr(*e.lhs);
            this->genExpr(*e.rhs);
            switch (e.bin_op) {
                case BinOp::Add:    this->op(Opcode::Add); break;
                case BinOp::Sub:    this->op(Opcode::Sub); break;
                case BinOp::Mul:    this->op(Opcode::Mul); break;
                case BinOp::Div:    this->op(Opcode::Div); break;
                case BinOp::Mod:    this->op(Opcode::Mod); break;
                case BinOp::Eq:     this->op(Opcode::CmpEq); break;
                case BinOp::Ne:     this->op(Opcode::CmpNe); break;
                case BinOp::Lt:     this->op(Opcode::CmpLt); break;
                case BinOp::Le:     this->op(Opcode::CmpLe); break;
                case BinOp::Gt:     this->op(Opcode::CmpGt); break;
                case BinOp::Ge:     this->op(Opcode::CmpGe); break;
                case BinOp::LogAnd: this->op(Opcode::And); break;
                case BinOp::LogOr:  this->op(Opcode::Or); break;
            }
            return;
        case Expr::Kind::Call:
            for (const auto& arg : e.items) {
                this->genExpr(*arg);
            }
            this->op(Opcode::Call);
            this->u32(e.func_id);
            this->u16(static_cast<std::uint16_t>(e.items.size()));
            return;
        case Expr::Kind::Index:
            this->genExpr(*e.lhs);
            this->genExpr(*e.rhs);
            this->op(Opcode::LoadElem);
            return;
        case Expr::Kind::Field:
            this->genExpr(*e.lhs);
            this->pushInt(static_cast<std::int64_t>(e.field_offset), e.loc);
            this->op(Opcode::LoadAt);
            return;
        case Expr::Kind::ReadInt:
            this->op(Opcode::ReadInt);
            return;
        case Expr::Kind::ReadChar:
            this->op(Opcode::ReadChar);
            return;
        case Expr::Kind::StringLit:
        case Expr::Kind::InitList:
            this->fail("internal: unsupported expression in codegen", e.loc);
            return;
    }
}

} // namespace eyevm::compiler
