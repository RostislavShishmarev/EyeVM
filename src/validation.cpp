#include "vm.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <numeric>
#include <utility>

std::expected<void, EyeVM::ValidationError> EyeVM::kValidateCode()
{
    const std::span<const std::uint8_t> code = this->program.code;
    const auto end = static_cast<std::uint32_t>(code.size());
    const auto& functions = this->program.functions;
    const auto reject = [](const std::uint32_t pc, const std::uint32_t id, const ErrorCode code,
                           std::string message) {
        return std::unexpected(ValidationError{pc, id, {code, std::move(message)}});
    };

    // Distinct nonempty bodies cannot outnumber the bytes in the segment.
    if (functions.size() > code.size()) {
        return reject(this->pc, this->program.entry_func, ErrorCode::LoadBadFunc,
                      "more functions than code bytes");
    }
    std::vector<std::uint32_t> ids(functions.size());
    std::iota(ids.begin(), ids.end(), std::uint32_t{0});
    std::ranges::sort(ids, {},
                      [&functions](const std::uint32_t id) { return std::pair{functions[id].entry_pc, id}; });

    this->function_ends.resize(ids.size());
    for (std::size_t index = 0; index < ids.size(); ++index) {
        const auto id = ids[index];
        const auto& function = functions[id];
        const auto begin = function.entry_pc;
        if (begin >= end) {
            return reject(begin, id, ErrorCode::LoadBadFunc, "function entry PC is outside the code segment");
        }
        const auto next = index + 1 < ids.size() ? functions[ids[index + 1]].entry_pc : end;
        if (next == begin) {
            return reject(begin, ids[index + 1], ErrorCode::LoadBadFunc, "duplicate function entry PC");
        }
        if (function.argc > MAX_ARGUMENTS) {
            return reject(begin, id, ErrorCode::RunBadArgc,
                          std::format("function {} has {} arguments (limit {})", id, function.argc, MAX_ARGUMENTS));
        }
        if (this->kFunctionName(id).empty()) {
            return reject(begin, id, ErrorCode::LoadBadFunc,
                          std::format("function {} has no valid name constant", id));
        }
        this->function_ends[id] = next;
    }
    if (functions[ids.front()].entry_pc != 0) {
        return reject(0, std::numeric_limits<std::uint32_t>::max(), ErrorCode::LoadBadFunc,
                      "code before the first function body");
    }

    this->instruction_starts.resize(code.size());
    for (std::size_t index = 0; index < ids.size(); ++index) {
        const auto id = ids[index];
        const auto body_end = this->function_ends[id];
        for (auto pc = functions[id].entry_pc; pc < body_end;) {
            auto instruction = kDecode(code, pc);
            if (!instruction) {
                return std::unexpected(ValidationError{pc, id, std::move(instruction.error())});
            }
            if (instruction->next_pc > body_end) {
                // A successfully decoded instruction cannot cross the end of code.
                const auto next_id = ids[index + 1];
                const auto error =
                    next_id == this->program.entry_func ? ErrorCode::LoadBadEntry : ErrorCode::LoadBadFunc;
                return reject(pc, id, error,
                              std::format("instruction crosses function entry at 0x{:08x}", body_end));
            }
            this->instruction_starts[pc] = true;
            pc = instruction->next_pc;
        }
    }

    // All starts are now known, including targets of forward jumps.
    for (const auto id : ids) {
        const auto body_end = this->function_ends[id];
        for (auto pc = functions[id].entry_pc; pc < body_end;) {
            const auto instruction = *kDecode(code, pc); // Same immutable bytes as in the first pass.
            if (auto validated = this->kValidateOperands(instruction, id); !validated) {
                return std::unexpected(ValidationError{pc, id, std::move(validated.error())});
            }
            pc = instruction.next_pc;
        }
    }
    return {};
}

std::expected<void, RuntimeError> EyeVM::kValidateOperands(const Instruction& instruction,
                                                           const std::uint32_t func_id) const
{
    const auto opcode = instruction.opcode;
    const auto index = instruction.operand;
    const auto& info = OPCODE_TABLE[static_cast<std::uint8_t>(opcode)];
    switch (opcode) {
    case Opcode::PushConst:
    case Opcode::PrintStr: {
        const auto& constants = this->program.constants;
        if (index >= constants.size() ||
            (opcode == Opcode::PushConst ? !std::holds_alternative<std::int64_t>(constants[index])
                                         : !std::holds_alternative<std::string>(constants[index]))) {
            return std::unexpected(RuntimeError{
                ErrorCode::RunBadConst,
                std::format("{}: missing or incorrectly typed constant {}", info.mnemonic, index)});
        }
        break;
    }
    case Opcode::LoadGlobal:
    case Opcode::StoreGlobal:
        if (index >= this->program.globals_init.size()) {
            return std::unexpected(
                RuntimeError{ErrorCode::RunBadAddress,
                             std::format("{}: global index {} is out of range", info.mnemonic, index)});
        }
        break;
    case Opcode::LoadLocal:
    case Opcode::StoreLocal: {
        const auto& function = this->program.functions[func_id];
        if (index >= std::uint32_t{function.argc} + function.nlocals) {
            return std::unexpected(
                RuntimeError{ErrorCode::RunBadLocal,
                             std::format("{}: local index {} is out of range", info.mnemonic, index)});
        }
        break;
    }
    case Opcode::Call:
        if (index >= this->program.functions.size()) {
            return std::unexpected(RuntimeError{ErrorCode::RunBadAddress,
                                                std::format("CALL: function {} does not exist", index)});
        }
        if (instruction.argc != this->program.functions[index].argc) {
            return std::unexpected(RuntimeError{
                ErrorCode::RunBadArgc, std::format("CALL: function {} expects {} arguments, got {}", index,
                                                   this->program.functions[index].argc, instruction.argc)});
        }
        break;
    case Opcode::Jmp:
    case Opcode::Jz:
    case Opcode::Jnz:
        if (!this->kIsInstructionInFunction(index, func_id)) {
            return std::unexpected(RuntimeError{
                ErrorCode::RunBadPc,
                std::format("jump target 0x{:08x} is not an instruction in the current function", index)});
        }
        break;
    default: break; // Other instructions have no statically checkable operand.
    }
    return {};
}

bool EyeVM::kIsInstructionInFunction(const std::uint32_t pc, const std::uint32_t func_id) const noexcept
{
    return pc >= this->program.functions[func_id].entry_pc && pc < this->function_ends[func_id] &&
           this->instruction_starts[pc];
}
