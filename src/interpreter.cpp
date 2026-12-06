#include "interpreter.hpp"
#include "vm.hpp"

#include <algorithm>
#include <bit>
#include <format>
#include <functional>
#include <limits>
#include <utility>

namespace {

template <typename UInt>
std::expected<UInt, RuntimeError> kReadUnsigned(const std::span<const std::uint8_t> code, std::uint32_t& pc)
{
    // kDecode bounds the span to a representable PC, and advances the cursor
    // only after a successful read.
    if (sizeof(UInt) > code.size() - pc) {
        return std::unexpected(RuntimeError{ErrorCode::RunBadPc, "truncated instruction operands"});
    }
    std::uint64_t bits{};
    for (std::uint32_t index = 0; index < sizeof(UInt); ++index) {
        bits |= std::uint64_t{code[pc + index]} << (8 * index);
    }
    pc += sizeof(UInt);
    return static_cast<UInt>(bits);
}

} // namespace

std::expected<Instruction, RuntimeError> kDecode(const std::span<const std::uint8_t> bytes, std::uint32_t pc)
{
    const auto code_size = std::min<std::uint64_t>(bytes.size(), std::numeric_limits<std::uint32_t>::max());
    const auto code = bytes.first(static_cast<std::size_t>(code_size));
    if (pc >= code.size()) {
        return std::unexpected(RuntimeError{ErrorCode::RunBadPc, "PC is outside the code segment"});
    }
    const auto byte = code[pc++];
    const auto& info = OPCODE_TABLE[byte];
    if (info.mnemonic.empty()) {
        return std::unexpected(
            RuntimeError{ErrorCode::RunBadOpcode, std::format("unknown opcode 0x{:02x}", byte)});
    }

    Instruction instruction{static_cast<Opcode>(byte)};
    if (info.encoding == OperandEncoding::U32 || info.encoding == OperandEncoding::U32U16) {
        auto operand = kReadUnsigned<std::uint32_t>(code, pc);
        if (!operand) {
            return std::unexpected(std::move(operand.error()));
        }
        instruction.operand = *operand;
    }
    if (info.encoding == OperandEncoding::U32U16) {
        auto argc = kReadUnsigned<std::uint16_t>(code, pc);
        if (!argc) {
            return std::unexpected(std::move(argc.error()));
        }
        instruction.argc = *argc;
    }
    if (info.encoding == OperandEncoding::I64) {
        auto bits = kReadUnsigned<std::uint64_t>(code, pc);
        if (!bits) {
            return std::unexpected(std::move(bits.error()));
        }
        instruction.immediate = std::bit_cast<std::int64_t>(*bits);
    }
    instruction.next_pc = pc;
    return instruction;
}

std::expected<std::int64_t, RuntimeError> EyeVM::kArrayLength(const std::uint64_t address) const
{
    const auto words = this->heap.kBlockWords(address);
    if (!words) {
        return std::unexpected(
            RuntimeError{words.error(), std::format("array address 0x{:016x} is not a live block", address)});
    }

    const auto length = this->heap.load(address, 0);
    if (!length || *length < 0 || static_cast<std::uint64_t>(*length) != *words - 1) {
        return std::unexpected(
            RuntimeError{ErrorCode::RunArrayBounds,
                         std::format("invalid array length for a block with {} data words", *words)});
    }
    return *length;
}

std::expected<void, RuntimeError> EyeVM::kExecute(const Instruction& instruction)
{
    const auto opcode = instruction.opcode;
    const auto& info = OPCODE_TABLE[static_cast<std::uint8_t>(opcode)];
    if (auto result = this->kCheckStack(info.inputs, info.outputs); !result) {
        result.error().message.insert(0, std::string(info.mnemonic) + ": ");
        return result;
    }

    const auto binary = [this](const auto operation) -> std::expected<void, RuntimeError> {
        const auto right = this->kTop();
        const auto left = this->kTop(1);
        this->kReplace(2, operation(left, right));
        return {};
    };
    const auto wrap = [&binary](const auto operation) {
        return binary([operation](const std::int64_t left, const std::int64_t right) {
            return std::bit_cast<std::int64_t>(
                operation(std::bit_cast<std::uint64_t>(left), std::bit_cast<std::uint64_t>(right)));
        });
    };
    const auto io_failure = [&info](const IoError& error) {
        return std::unexpected(RuntimeError{error.code, std::format("{}: {}", info.mnemonic, error.message)});
    };

    switch (opcode) {
    case Opcode::Nop: return {};
    case Opcode::Halt:
        this->status = Status::Halted;
        return {};
    case Opcode::PushConst: {
        const auto index = instruction.operand;
        if (index < this->program.constants.size()) {
            if (const auto* value = std::get_if<std::int64_t>(&this->program.constants[index])) {
                return this->kPush(*value);
            }
        }
        return std::unexpected(
            RuntimeError{ErrorCode::RunBadConst, std::format("constant {} is not an integer", index)});
    }
    case Opcode::PushImm: return this->kPush(instruction.immediate);
    case Opcode::Pop:
        this->kConsume(1);
        return {};
    case Opcode::Dup: return this->kPush(this->kTop());
    case Opcode::Swap:
        std::swap(this->stack.back(), this->stack[this->stack.size() - 2]);
        return {};
    case Opcode::LoadGlobal:
    case Opcode::StoreGlobal: {
        const auto index = instruction.operand;
        if (index >= this->program.globals_init.size()) {
            return std::unexpected(RuntimeError{ErrorCode::RunBadAddress,
                                                std::format("global index {} is out of range", index)});
        }
        auto& cell = this->program.globals_init[index];
        if (opcode == Opcode::LoadGlobal) {
            return this->kPush(cell);
        }
        cell = this->kTop();
        this->kConsume(1);
        return {};
    }
    case Opcode::LoadLocal:
    case Opcode::StoreLocal: {
        const auto& frame = this->call_stack.back();
        const auto index = instruction.operand;
        if (index >= frame.argc + frame.nlocals) {
            return std::unexpected(RuntimeError{ErrorCode::RunBadLocal,
                                                std::format("local index {} is outside the {} frame slots",
                                                            index, frame.argc + frame.nlocals)});
        }
        const auto slot = frame.base_sp + index;
        if (opcode == Opcode::LoadLocal) {
            return this->kPush(this->stack[slot]);
        }
        this->stack[slot] = this->kTop();
        this->kConsume(1);
        return {};
    }
    case Opcode::Add: return wrap(std::plus<std::uint64_t>{});
    case Opcode::Sub: return wrap(std::minus<std::uint64_t>{});
    case Opcode::Mul: return wrap(std::multiplies<std::uint64_t>{});
    case Opcode::Div:
    case Opcode::Mod: {
        const auto right = this->kTop();
        const auto left = this->kTop(1);
        if (right == 0) {
            return std::unexpected(
                RuntimeError{ErrorCode::RunDivZero, std::format("{}: divisor is zero", info.mnemonic)});
        }
        if (left == std::numeric_limits<std::int64_t>::min() && right == -1) {
            if (opcode == Opcode::Div) {
                return std::unexpected(
                    RuntimeError{ErrorCode::RunDivOverflow, "DIV: INT64_MIN / -1 exceeds int64 range"});
            }
            this->kReplace(2, 0);
            return {};
        }
        this->kReplace(2, opcode == Opcode::Div ? left / right : left % right);
        return {};
    }
    case Opcode::Neg:
        this->kReplace(
            1, std::bit_cast<std::int64_t>(std::uint64_t{0} - std::bit_cast<std::uint64_t>(this->kTop())));
        return {};
    case Opcode::And: return wrap(std::bit_and<std::uint64_t>{});
    case Opcode::Or: return wrap(std::bit_or<std::uint64_t>{});
    case Opcode::Xor: return wrap(std::bit_xor<std::uint64_t>{});
    case Opcode::Not:
        this->kReplace(1, std::bit_cast<std::int64_t>(~std::bit_cast<std::uint64_t>(this->kTop())));
        return {};
    case Opcode::CmpEq: return binary(std::equal_to<std::int64_t>{});
    case Opcode::CmpNe: return binary(std::not_equal_to<std::int64_t>{});
    case Opcode::CmpLt: return binary(std::less<std::int64_t>{});
    case Opcode::CmpLe: return binary(std::less_equal<std::int64_t>{});
    case Opcode::CmpGt: return binary(std::greater<std::int64_t>{});
    case Opcode::CmpGe: return binary(std::greater_equal<std::int64_t>{});
    case Opcode::Jmp:
    case Opcode::Jz:
    case Opcode::Jnz: {
        const auto target = instruction.operand;
        if (target >= this->program.code.size()) {
            return std::unexpected(RuntimeError{ErrorCode::RunBadPc,
                                                std::format("jump target 0x{:08x} is outside code", target)});
        }
        if (opcode == Opcode::Jmp || ((this->kTop() == 0) == (opcode == Opcode::Jz))) {
            this->pc = target;
        }
        this->kConsume(info.inputs);
        return {};
    }
    case Opcode::Call: return this->kCall(instruction.operand, instruction.argc);
    case Opcode::Ret: return this->kReturn();
    case Opcode::Alloc:
    case Opcode::NewArray: {
        const auto size = this->kTop();
        const bool array = opcode == Opcode::NewArray;
        if (size < 0) {
            return std::unexpected(RuntimeError{array ? ErrorCode::RunArrayBounds : ErrorCode::RunHeapOom,
                                                std::format("{}: negative size {}", info.mnemonic, size)});
        }
        // A nonnegative int64 plus one fits in uint64. Heap checks its capacity
        // before adding the service header or converting the size to a cell index.
        const auto words = static_cast<std::uint64_t>(size) + array;
        const auto address = this->heap.alloc(words);
        if (!address) {
            return std::unexpected(RuntimeError{
                address.error(), std::format("{}: unable to allocate {} words", info.mnemonic, words)});
        }
        if (array) {
            if (const auto stored = this->heap.store(*address, 0, size); !stored) {
                (void)this->heap.freeBlock(*address);
                return std::unexpected(RuntimeError{stored.error(), "NEW_ARRAY: cannot store length"});
            }
        }
        this->kReplace(1, std::bit_cast<std::int64_t>(*address));
        return {};
    }
    case Opcode::Free: {
        const auto address = std::bit_cast<std::uint64_t>(this->kTop());
        if (const auto freed = this->heap.freeBlock(address); !freed) {
            return std::unexpected(
                RuntimeError{freed.error(),
                             std::format("FREE: address 0x{:016x}: {}", address, kErrorName(freed.error()))});
        }
        this->kConsume(1);
        return {};
    }
    case Opcode::ArrayLen: {
        const auto address = std::bit_cast<std::uint64_t>(this->kTop());
        auto length = this->kArrayLength(address);
        if (!length) {
            return std::unexpected(std::move(length.error()));
        }
        this->kReplace(1, *length);
        return {};
    }
    case Opcode::LoadElem:
    case Opcode::StoreElem:
    case Opcode::LoadAt:
    case Opcode::StoreAt: {
        const auto address = std::bit_cast<std::uint64_t>(this->kTop(info.inputs - 1));
        const auto index = this->kTop(info.inputs - 2);
        auto offset = static_cast<std::uint64_t>(index);
        if (opcode == Opcode::LoadElem || opcode == Opcode::StoreElem) {
            auto length = this->kArrayLength(address);
            if (!length) {
                return std::unexpected(std::move(length.error()));
            }
            if (index < 0 || index >= *length) {
                return std::unexpected(
                    RuntimeError{ErrorCode::RunArrayBounds,
                                 std::format("array index {} out of bounds for length {}", index, *length)});
            }
            ++offset; // User offset zero is the stored array length.
        }

        if (info.outputs == 1) {
            const auto value = this->heap.load(address, offset);
            if (value) {
                this->kReplace(info.inputs, *value);
                return {};
            }
        } else {
            const auto stored = this->heap.store(address, offset, this->kTop());
            if (stored) {
                this->kConsume(info.inputs);
                return {};
            }
        }
        return std::unexpected(RuntimeError{
            ErrorCode::RunBadAddress,
            std::format("{}: address 0x{:016x} or offset {} is invalid", info.mnemonic, address, index)});
    }
    case Opcode::PrintInt:
    case Opcode::PrintBool:
    case Opcode::PrintChar:
    case Opcode::PrintStr:
    case Opcode::PrintEndl: {
        std::expected<void, IoError> printed;
        if (opcode == Opcode::PrintInt) {
            printed = this->io.printInt(this->kTop());
        } else if (opcode == Opcode::PrintBool) {
            printed = this->io.printBool(this->kTop() != 0);
        } else if (opcode == Opcode::PrintChar) {
            printed = this->io.printChar(std::bit_cast<char>(static_cast<std::uint8_t>(this->kTop())));
        } else if (opcode == Opcode::PrintEndl) {
            printed = this->io.printEndl();
        } else {
            const auto index = instruction.operand;
            const auto* text = index < this->program.constants.size()
                                   ? std::get_if<std::string>(&this->program.constants[index])
                                   : nullptr;
            if (text == nullptr) {
                return std::unexpected(
                    RuntimeError{ErrorCode::RunBadConst, std::format("constant {} is not a string", index)});
            }
            printed = this->io.printStr(*text);
        }

        if (!printed) {
            return io_failure(printed.error());
        }
        this->kConsume(info.inputs);
        return {};
    }
    case Opcode::ReadInt:
    case Opcode::ReadChar: {
        // Reserve the result slot before consuming an external input byte.
        if (auto reserved = this->kPush(0); !reserved) {
            return reserved;
        }
        const auto value = opcode == Opcode::ReadInt ? this->io.readInt() : this->io.readChar();
        if (!value) {
            this->kConsume(1);
            return io_failure(value.error());
        }
        this->kReplace(1, *value);
        return {};
    }
    }
    return std::unexpected(RuntimeError{ErrorCode::RunBadOpcode, "invalid decoded opcode"});
}
