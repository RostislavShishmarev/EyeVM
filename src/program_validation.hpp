#ifndef EYEVM_PROGRAM_VALIDATION_HPP
#define EYEVM_PROGRAM_VALIDATION_HPP

#include "bytecode.hpp"
#include "interpreter.hpp"

#include <cstddef>
#include <span>
#include <string_view>

namespace bytecode {

inline constexpr std::string_view ENTRY_NAME = "main";

enum class FunctionIssue { None, EntryPc, Argc, Locals, Name };

std::string_view functionName(std::span<const Constant> constants, const FunctionMeta& function) noexcept;
FunctionIssue functionIssue(std::span<const Constant> constants, const FunctionMeta& function,
                            std::size_t code_size) noexcept;

struct CodeLayout {
    std::vector<std::uint32_t> function_ends;
    std::vector<bool> instruction_starts;

    bool contains(const FunctionMeta& function, std::uint32_t id, std::uint32_t pc) const noexcept;
};

struct CodeError {
    std::uint32_t pc;
    std::uint32_t func_id;
    RuntimeError error;
};

enum class Validation { Structure, Strict };

std::expected<CodeLayout, CodeError> validateCode(const LoadedProgram& program, Validation validation);

} // namespace bytecode

#endif
