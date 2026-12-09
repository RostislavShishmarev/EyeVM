#ifndef EYEVM_TEST_BYTECODE_BUILDER_HPP
#define EYEVM_TEST_BYTECODE_BUILDER_HPP

#include "bytecode.hpp"
#include "opcodes.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

struct BytecodeBuilder {
    LoadedProgram program;

    std::uint32_t kPc() const
    {
        return static_cast<std::uint32_t>(this->program.code.size());
    }

    void kFunction(std::string name = "main", const std::uint16_t argc = 0, const std::uint16_t nlocals = 0)
    {
        const auto index = static_cast<std::uint32_t>(this->program.constants.size());
        this->program.constants.emplace_back(std::move(name));
        this->program.functions.push_back({this->kPc(), argc, nlocals, index});
    }

    void kOp(const Opcode op)
    {
        this->program.code.push_back(static_cast<std::uint8_t>(op));
    }

    void kOp(const Opcode op, const std::uint32_t operand)
    {
        this->kOp(op);
        this->kBytes(operand, 4);
    }

    void kOp(const Opcode op, const std::uint32_t operand, const std::uint16_t argc)
    {
        this->kOp(op, operand);
        this->kBytes(argc, 2);
    }

    void kImm(const std::int64_t value)
    {
        this->kOp(Opcode::PushImm);
        this->kBytes(std::bit_cast<std::uint64_t>(value), 8);
    }

    void kPatch(const std::uint32_t instruction_pc, const std::uint32_t value)
    {
        for (std::uint32_t byte = 0; byte < 4; ++byte) {
            this->program.code.at(instruction_pc + 1 + byte) = static_cast<std::uint8_t>(value >> (byte * 8));
        }
    }

    void kBytes(const std::uint64_t value, const std::size_t count)
    {
        for (std::size_t byte = 0; byte < count; ++byte) {
            this->program.code.push_back(static_cast<std::uint8_t>(value >> (byte * 8)));
        }
    }
};

#endif
