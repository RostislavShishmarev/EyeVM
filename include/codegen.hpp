#ifndef EYEVM_COMPILER_CODEGEN_HPP
#define EYEVM_COMPILER_CODEGEN_HPP

#include "bytecode.hpp"
#include "ast.hpp"
#include "byteio.hpp"
#include "limits.hpp"
#include "compiler.hpp"
#include "opcodes.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace eyevm::compiler {

class Codegen {
public:
    explicit Codegen(const Program& program, std::string file = {});
    std::expected<LoadedProgram, CompileError> run();

private:
    const Program& program_;
    std::string file_;
    std::vector<std::uint8_t> code_;
    std::vector<Constant> constants_;
    std::vector<FunctionMeta> functions_;
    std::unordered_map<std::int64_t, std::uint32_t> int_consts_;
    std::unordered_map<std::string, std::uint32_t> str_consts_;
    std::uint32_t next_local_{0};
    std::uint32_t current_argc_{0};
    std::optional<std::uint32_t> print_temp_base_;
    std::optional<CompileError> error_;

    void fail(std::string message, SourceLoc loc);
    bool failed() const;

    void op(Opcode opcode);
    void u16(std::uint16_t v);
    void u32(std::uint32_t v);
    void i64(std::int64_t v);
    std::uint32_t here() const;
    std::size_t jump(Opcode opcode);
    void patch(std::size_t pos, std::uint32_t target, SourceLoc loc);
    std::uint32_t internInt(std::int64_t v, SourceLoc loc);
    std::uint32_t internString(const std::string& s, SourceLoc loc);
    void pushInt(std::int64_t v, SourceLoc loc);
    std::uint32_t allocTemp(SourceLoc loc);

    void genFunction(const FunctionDecl& fn);
    void genStmt(const Stmt& stmt);
    void genVarDecl(const VarDecl& decl);
    void genAssign(const Stmt& stmt);
    void genPrint(const Expr& value);
    void genExpr(const Expr& e);
};

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_CODEGEN_HPP
