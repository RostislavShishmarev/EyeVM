#ifndef EYEVM_INTERPRETER_HPP
#define EYEVM_INTERPRETER_HPP

#include "errors.hpp"
#include "opcodes.hpp"

#include <cstdint>
#include <expected>
#include <span>
#include <string>

struct RuntimeError {
    ErrorCode code;
    std::string message;
};

struct Instruction {
    Opcode opcode{};
    std::uint32_t operand{};
    std::uint16_t argc{};
    std::int64_t immediate{};
    std::uint32_t next_pc{};
};

std::expected<Instruction, RuntimeError> kDecode(std::span<const std::uint8_t> code, std::uint32_t pc);

#endif
