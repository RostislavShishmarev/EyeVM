#ifndef EYEVM_COMPILER_AST_HPP
#define EYEVM_COMPILER_AST_HPP

#include "source.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace eyevm::compiler {

struct Type {
    enum class Kind : std::uint8_t { Int, Bool, Char, Void, String, Array, Object, Error };
    Kind kind{Kind::Error};
    std::shared_ptr<const Type> elem; // элемент массива
    std::uint64_t array_len{0};
    std::string object_name;
};

Type primitiveType(Type::Kind kind);
Type arrayType(Type elem, std::uint64_t length);
Type objectType(std::string name);
bool typesEqual(const Type& a, const Type& b);
bool isAssignable(const Type& dst, const Type& src); // равенство + char -> int
bool isNumeric(const Type& t);                       // int | char
bool isScalar(const Type& t);                        // int | bool | char
std::string typeToString(const Type& t);

enum class BinOp : std::uint8_t {
    Add, Sub, Mul, Div, Mod,
    Eq, Ne, Lt, Le, Gt, Ge,
    LogAnd, LogOr,
};

enum class UnOp : std::uint8_t { Neg, LogNot };

struct Expr {
    enum class Kind : std::uint8_t {
        IntLit, BoolLit, CharLit, StringLit, Name,
        Unary, Binary, Call, Index, Field, InitList,
        ReadInt, ReadChar,
    };
    enum class Storage : std::uint8_t { Unresolved, Local, Global, ConstValue, ConstString };

    Kind kind{Kind::IntLit};
    SourceLoc loc;
    std::int64_t value{0};   // литералы int/bool/char
    std::string text;        // StringLit текст; Name/Call имя; Field имя поля
    UnOp un_op{UnOp::Neg};
    BinOp bin_op{BinOp::Add};
    std::unique_ptr<Expr> lhs; // операнд унарного; левый бинарного; база Index/Field
    std::unique_ptr<Expr> rhs; // правый бинарного; индекс Index
    std::vector<std::unique_ptr<Expr>> items; // аргументы Call / элементы InitList

    // Глубина поддерева, вычисляемая парсером до передачи в sema.
    std::uint32_t parse_depth{1};

    // Аннотации sema:
    Type type;
    bool is_const{false};
    std::int64_t const_value{0};
    std::string const_str;
    Storage storage{Storage::Unresolved};
    std::uint32_t slot{0};
    std::uint32_t func_id{0};
    std::uint32_t field_offset{0};
};

struct TypeNode {
    enum class Kind : std::uint8_t { Int, Bool, Char, Void, String, Array, Named };
    Kind kind{Kind::Int};
    SourceLoc loc;
    std::unique_ptr<TypeNode> elem; // Array
    std::unique_ptr<Expr> size;     // длина массива (константное выражение)
    std::string name;               // Named (объект)
};

struct VarDecl {
    SourceLoc loc;
    bool is_const{false};
    std::unique_ptr<TypeNode> type_node;
    std::string name;
    std::unique_ptr<Expr> init; // может быть null
    // Аннотации sema:
    Type type;
    std::uint32_t slot{0};
    bool is_global{false};
    std::int64_t global_init{0};
};

struct Stmt {
    enum class Kind : std::uint8_t {
        Block, VarDecl, Assign, ExprStmt, If, While, Return, Print, PrintEndl, Free,
    };
    Kind kind{Kind::Block};
    SourceLoc loc;
    std::vector<std::unique_ptr<Stmt>> body; // Block
    std::unique_ptr<VarDecl> decl;           // VarDecl
    std::unique_ptr<Expr> target;            // Assign
    std::unique_ptr<Expr> value;             // Assign/Return/Print/Free/ExprStmt
    std::unique_ptr<Expr> cond;              // If/While
    std::unique_ptr<Stmt> then_body;         // If/While
    std::unique_ptr<Stmt> else_body;         // If
};

struct Param {
    SourceLoc loc;
    std::string name;
    std::unique_ptr<TypeNode> type_node;
    Type type;
    std::uint32_t slot{0};
};

struct Field {
    SourceLoc loc;
    std::string name;
    std::unique_ptr<TypeNode> type_node;
    Type type;
};

struct ObjectDecl {
    SourceLoc loc;
    std::string name;
    std::vector<Field> fields;
    std::uint32_t type_id{0};
};

struct FunctionDecl {
    SourceLoc loc;
    std::string name;
    std::vector<Param> params;
    std::unique_ptr<TypeNode> return_type_node;
    Type return_type;
    std::unique_ptr<Stmt> body;
    std::uint32_t func_index{0};
    std::uint32_t nlocals{0};
};

struct Program {
    std::vector<std::unique_ptr<VarDecl>> globals;
    std::vector<std::unique_ptr<ObjectDecl>> objects;
    std::vector<std::unique_ptr<FunctionDecl>> functions;
    std::uint32_t global_count{0};
    std::uint32_t main_index{0};

    const ObjectDecl* findObject(std::string_view name) const;
};

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_AST_HPP
