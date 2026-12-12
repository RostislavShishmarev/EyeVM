#include "ast.hpp"

#include <utility>

namespace eyevm::compiler {

Type primitiveType(Type::Kind kind) {
    Type t;
    t.kind = kind;
    return t;
}

Type arrayType(Type elem, std::uint64_t length) {
    Type t;
    t.kind = Type::Kind::Array;
    t.elem = std::make_shared<const Type>(std::move(elem));
    t.array_len = length;
    return t;
}

Type objectType(std::string name) {
    Type t;
    t.kind = Type::Kind::Object;
    t.object_name = std::move(name);
    return t;
}

bool typesEqual(const Type& a, const Type& b) {
    if (a.kind != b.kind) {
        return false;
    }
    switch (a.kind) {
        case Type::Kind::Array:
            return a.array_len == b.array_len && a.elem && b.elem &&
                   typesEqual(*a.elem, *b.elem);
        case Type::Kind::Object:
            return a.object_name == b.object_name;
        default:
            return true;
    }
}

bool isAssignable(const Type& dst, const Type& src) {
    // Error-тип подавляет каскад ошибок при keep_going.
    if (dst.kind == Type::Kind::Error || src.kind == Type::Kind::Error) {
        return true;
    }
    if (typesEqual(dst, src)) {
        return true;
    }
    // char совместим с int в арифметике/присваивании (ТЗ 17д), обратное — нет.
    return dst.kind == Type::Kind::Int && src.kind == Type::Kind::Char;
}

bool isNumeric(const Type& t) {
    return t.kind == Type::Kind::Int || t.kind == Type::Kind::Char;
}

bool isScalar(const Type& t) {
    return isNumeric(t) || t.kind == Type::Kind::Bool;
}

std::string typeToString(const Type& t) {
    switch (t.kind) {
        case Type::Kind::Int:    return "int";
        case Type::Kind::Bool:   return "bool";
        case Type::Kind::Char:   return "char";
        case Type::Kind::Void:   return "void";
        case Type::Kind::String: return "string";
        case Type::Kind::Array:
            return "array<" + (t.elem ? typeToString(*t.elem) : std::string("?")) + ", " +
                   std::to_string(t.array_len) + ">";
        case Type::Kind::Object: return t.object_name;
        case Type::Kind::Error:  return "<error>";
    }
    return "<unknown>";
}

const ObjectDecl* Program::findObject(std::string_view name) const {
    for (const auto& obj : this->objects) {
        if (obj && obj->name == name) {
            return obj.get();
        }
    }
    return nullptr;
}

} // namespace eyevm::compiler
