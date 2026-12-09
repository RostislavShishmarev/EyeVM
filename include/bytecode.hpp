#ifndef EYEVM_BYTECODE_HPP
#define EYEVM_BYTECODE_HPP

#include <cstdint>
#include <map>
#include <string>
#include <variant>
#include <vector>

using Constant = std::variant<std::int64_t, std::string>;

struct FunctionMeta {
    std::uint32_t entry_pc{};
    std::uint16_t argc{};
    std::uint16_t nlocals{};
    std::uint32_t name_const{};
};

struct LoadedProgram {
    std::vector<std::uint8_t> code;
    std::vector<Constant> constants;
    std::vector<FunctionMeta> functions;
    std::vector<std::int64_t> globals_init;
    std::uint32_t entry_func{};
    std::map<std::uint32_t, std::uint32_t> source_lines;
};

#endif
