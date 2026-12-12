#ifndef EYEVM_COMPILER_SEMA_HPP
#define EYEVM_COMPILER_SEMA_HPP

#include "ast.hpp"
#include "compiler.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace eyevm::compiler {

struct Symbol {
    Type type;
    bool is_const{false};
    bool is_global{false};
    std::uint32_t slot{0};
    std::int64_t const_value{0};
    std::string const_str;
};

class Sema {
public:
    Sema(Program& program, std::string file_name, bool keep_going,
         std::vector<CompileError>& errors);
    bool run();

private:
    using Scope = std::unordered_map<std::string, Symbol>;

    Program& program_;
    std::string file_name_;
    bool keep_going_;
    std::vector<CompileError>& errors_;

    std::unordered_map<std::string, const ObjectDecl*> objects_;
    std::unordered_map<std::string, std::uint32_t> function_ids_;
    std::unordered_map<std::string, Symbol> globals_;
    std::vector<std::unique_ptr<Scope>> scopes_;

    FunctionDecl* current_function_{nullptr};
    std::uint32_t next_local_{0};
    std::uint32_t next_global_slot_{0};
    std::uint32_t next_type_id_{1};

    void report(ErrorCode code, SourceLoc loc, std::string message);
    bool failed() const;

    void collectObjects();
    void resolveGlobals();
    void collectFunctions();
    void checkMain();
    void checkFunction(FunctionDecl& fn);
    void checkStmt(Stmt& stmt);
    void checkBlock(Stmt& block, bool new_scope);
    void checkVarDecl(VarDecl& decl, bool is_global);
    void checkAssign(Stmt& stmt);
    void checkExpr(Expr& e);
    void checkCall(Expr& e);
    void checkPrint(const Expr& e);
    Type resolveType(const TypeNode& node, bool allow_void);

    const Symbol* lookup(const std::string& name) const;
    void pushScope();
    void popScope();
    void declareLocal(const std::string& name, Symbol sym, SourceLoc loc);
    void declareGlobal(const std::string& name, Symbol sym, SourceLoc loc);
    void requireBool(const Expr& e, std::string_view context);
};

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_SEMA_HPP
