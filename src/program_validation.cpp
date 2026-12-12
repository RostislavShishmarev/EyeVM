#include "program_validation.hpp"
#include "runtime_diagnostic.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <numeric>
#include <utility>

namespace {

template <typename UInt>
std::expected<UInt, RuntimeError> kReadUnsigned(const std::span<const std::uint8_t> code, std::uint32_t& pc)
{
    // kDecode bounds the span to a representable PC, and advances the cursor
    // only after a successful read.
    if (sizeof(UInt) > code.size() - pc) {
        return std::unexpected(kRuntimeError(ErrorCode::RunBadPc, "truncated instruction operands"));
    }
    UInt value{};
    if constexpr (std::endian::native == std::endian::little ||
                  std::endian::native == std::endian::big) {
        std::memcpy(&value, code.data() + pc, sizeof(value));
        if constexpr (std::endian::native == std::endian::big) {
            value = std::byteswap(value);
        }
    } else {
        for (std::uint32_t index = 0; index < sizeof(UInt); ++index) {
            value |= static_cast<UInt>(std::uint64_t{code[pc + index]} << (8 * index));
        }
    }
    pc += sizeof(UInt);
    return value;
}

} // namespace

std::expected<Instruction, RuntimeError> kDecode(const std::span<const std::uint8_t> bytes, std::uint32_t pc)
{
    const auto code_size = std::min<std::uint64_t>(bytes.size(), std::numeric_limits<std::uint32_t>::max());
    const auto code = bytes.first(static_cast<std::size_t>(code_size));
    if (pc >= code.size()) {
        return std::unexpected(kRuntimeError(ErrorCode::RunBadPc, "PC is outside the code segment"));
    }
    const auto byte = code[pc++];
    const auto& info = OPCODE_TABLE[byte];
    if (info.mnemonic.empty()) {
        return std::unexpected(
            kRuntimeError(ErrorCode::RunBadOpcode, "unknown opcode 0x{:02x}", byte));
    }

    Instruction instruction{static_cast<Opcode>(byte)};
    switch (info.encoding) {
    case OperandEncoding::None:
        break;
    case OperandEncoding::U32:
    case OperandEncoding::U32U16: {
        auto operand = kReadUnsigned<std::uint32_t>(code, pc);
        if (!operand) {
            return std::unexpected(std::move(operand.error()));
        }
        instruction.operand = *operand;
        if (info.encoding == OperandEncoding::U32U16) {
            auto argc = kReadUnsigned<std::uint16_t>(code, pc);
            if (!argc) {
                return std::unexpected(std::move(argc.error()));
            }
            instruction.argc = *argc;
        }
        break;
    }
    case OperandEncoding::I64: {
        auto bits = kReadUnsigned<std::uint64_t>(code, pc);
        if (!bits) {
            return std::unexpected(std::move(bits.error()));
        }
        instruction.immediate = std::bit_cast<std::int64_t>(*bits);
        break;
    }
    }
    instruction.next_pc = pc;
    return instruction;
}

namespace bytecode {

std::string_view functionName(const std::span<const Constant> constants, const FunctionMeta& function) noexcept
{
    if (function.name_const < constants.size()) {
        if (const auto* name = std::get_if<std::string>(&constants[function.name_const])) {
            return *name;
        }
    }
    return {};
}

FunctionIssue functionIssue(const std::span<const Constant> constants, const FunctionMeta& function,
                            const std::size_t code_size) noexcept
{
    if (function.entry_pc >= code_size) {
        return FunctionIssue::EntryPc;
    }
    if (function.argc > MAX_ARGUMENTS) {
        return FunctionIssue::Argc;
    }
    if (function.nlocals > MAX_LOCALS) {
        return FunctionIssue::Locals;
    }
    if (functionName(constants, function).empty()) {
        return FunctionIssue::Name;
    }
    return FunctionIssue::None;
}

bool CodeLayout::contains(const FunctionMeta& function, const std::uint32_t id,
                          const std::uint32_t pc) const noexcept
{
    return pc >= function.entry_pc && pc < this->function_ends[id] && this->instruction_starts[pc];
}

namespace {

std::expected<void, RuntimeError> validateOperands(const LoadedProgram& program, const CodeLayout& layout,
                                                   const Instruction& instruction, const std::uint32_t id,
                                                   const Validation validation)
{
    const auto index = instruction.operand;
    const auto opcode = instruction.opcode;
    const auto mnemonic = OPCODE_TABLE[static_cast<std::uint8_t>(opcode)].mnemonic;
    const bool strict = validation == Validation::Strict;
    switch (opcode) {
    case Opcode::PushConst:
    case Opcode::PrintStr:
        if (strict && (index >= program.constants.size() ||
                       (opcode == Opcode::PushConst
                            ? !std::holds_alternative<std::int64_t>(program.constants[index])
                            : !std::holds_alternative<std::string>(program.constants[index])))) {
            return std::unexpected(kRuntimeError(ErrorCode::RunBadConst,
                                                  "{}: missing or incorrectly typed constant {}", mnemonic, index));
        }
        break;
    case Opcode::LoadGlobal:
    case Opcode::StoreGlobal:
        if (index >= program.globals_init.size()) {
            return std::unexpected(kRuntimeError(ErrorCode::RunBadAddress,
                                                  "{}: global index {} is out of range", mnemonic, index));
        }
        break;
    case Opcode::LoadLocal:
    case Opcode::StoreLocal: {
        const auto& function = program.functions[id];
        if (strict && index >= std::uint32_t{function.argc} + function.nlocals) {
            return std::unexpected(kRuntimeError(ErrorCode::RunBadLocal,
                                                  "{}: local index {} is out of range", mnemonic, index));
        }
        break;
    }
    case Opcode::Call:
        if (index >= program.functions.size()) {
            return std::unexpected(kRuntimeError(ErrorCode::RunBadAddress, "CALL: function {} does not exist", index));
        }
        if (strict && instruction.argc != program.functions[index].argc) {
            return std::unexpected(kRuntimeError(ErrorCode::RunBadArgc,
                                                  "CALL: function {} expects {} arguments, got {}",
                                                  index, program.functions[index].argc, instruction.argc));
        }
        break;
    case Opcode::Jmp:
    case Opcode::Jz:
    case Opcode::Jnz:
        if (!layout.contains(program.functions[id], id, index)) {
            return std::unexpected(kRuntimeError(ErrorCode::RunBadPc,
                                                  "jump target 0x{:08x} is not an instruction in the current function",
                                                  index));
        }
        break;
    default: break;
    }
    return {};
}

} // namespace

std::expected<CodeLayout, CodeError> validateCode(const LoadedProgram& program, const Validation validation)
{
    constexpr auto no_function = std::numeric_limits<std::uint32_t>::max();
    const std::span<const std::uint8_t> code = program.code;
    const auto& functions = program.functions;
    const auto fail = [](const std::uint32_t pc, const std::uint32_t id, RuntimeError error) {
        return std::unexpected(CodeError{pc, id, std::move(error)});
    };

    if (functions.empty() || code.size() > no_function) {
        return fail(0, no_function, kRuntimeError(ErrorCode::LoadBadFunc, "invalid function or code segment size"));
    }
    if (functions.size() > code.size()) {
        return fail(functions[program.entry_func].entry_pc, program.entry_func,
                    kRuntimeError(ErrorCode::LoadBadFunc, "more functions than code bytes"));
    }

    std::vector<std::uint32_t> ids(functions.size());
    std::iota(ids.begin(), ids.end(), std::uint32_t{0});
    std::ranges::sort(ids, {},
                      [&functions](const std::uint32_t id) { return std::pair{functions[id].entry_pc, id}; });
    const auto end = static_cast<std::uint32_t>(code.size());
    CodeLayout layout;
    layout.function_ends.resize(ids.size());

    for (std::size_t index = 0; index < ids.size(); ++index) {
        const auto id = ids[index];
        const auto& function = functions[id];
        const auto begin = function.entry_pc;
        switch (functionIssue(program.constants, function, end)) {
        case FunctionIssue::EntryPc:
            return fail(begin, id, kRuntimeError(ErrorCode::LoadBadFunc, "function entry PC is outside the code segment"));
        case FunctionIssue::Argc:
            return fail(begin, id, kRuntimeError(ErrorCode::RunBadArgc, "function {} has {} arguments (limit {})",
                                                 id, function.argc, MAX_ARGUMENTS));
        case FunctionIssue::Locals:
            return fail(begin, id, kRuntimeError(ErrorCode::LoadBadFunc, "function {} has {} locals (limit {})",
                                                 id, function.nlocals, MAX_LOCALS));
        case FunctionIssue::Name:
            return fail(begin, id, kRuntimeError(ErrorCode::LoadBadFunc, "function {} has no valid name constant", id));
        case FunctionIssue::None: break;
        }
        const auto next = index + 1 < ids.size() ? functions[ids[index + 1]].entry_pc : end;
        if (next == begin) {
            return fail(begin, ids[index + 1],
                        kRuntimeError(ErrorCode::LoadBadFunc, "duplicate function entry: two functions start at the same pc"));
        }
        layout.function_ends[id] = next;
    }
    if (functions[ids.front()].entry_pc != 0) {
        return fail(0, no_function, kRuntimeError(ErrorCode::LoadBadFunc, "code before the first function body"));
    }

    layout.instruction_starts.resize(code.size());
    for (std::size_t index = 0; index < ids.size(); ++index) {
        const auto id = ids[index];
        const auto body_end = layout.function_ends[id];
        auto last = Opcode::Nop;
        for (auto pc = functions[id].entry_pc; pc < body_end;) {
            auto instruction = kDecode(code, pc);
            if (!instruction) {
                return fail(pc, id, std::move(instruction.error()));
            }
            if (instruction->next_pc > body_end) {
                const auto next_id = ids[index + 1];
                const auto error = next_id == program.entry_func ? ErrorCode::LoadBadEntry : ErrorCode::LoadBadFunc;
                return fail(pc, id, kRuntimeError(error, "instruction crosses function entry at 0x{:08x}", body_end));
            }
            layout.instruction_starts[pc] = true;
            last = instruction->opcode;
            pc = instruction->next_pc;
        }
        if (last != Opcode::Ret && last != Opcode::Halt && last != Opcode::Jmp) {
            return fail(body_end, id, kRuntimeError(ErrorCode::RunBadPc,
                                                    "the last instruction must be RET, HALT or JMP"));
        }
    }

    for (const auto id : ids) {
        for (auto pc = functions[id].entry_pc; pc < layout.function_ends[id];) {
            const auto instruction = *kDecode(code, pc);
            if (auto validated = validateOperands(program, layout, instruction, id, validation); !validated) {
                return fail(pc, id, std::move(validated.error()));
            }
            pc = instruction.next_pc;
        }
    }
    return layout;
}

} // namespace bytecode
