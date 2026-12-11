#include "bytecode_builder.hpp"
#include "check.hpp"
#include "vm.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <optional>
#include <random>
#include <sstream>
#include <utility>
#include <vector>

namespace {

std::uint64_t kBits(std::mt19937& engine)
{
    const auto high = static_cast<std::uint64_t>(engine());
    return (high << 32) | engine();
}

std::uint32_t kByte(const std::uint64_t value, const std::uint32_t index)
{
    return static_cast<std::uint8_t>(value >> (index * 8));
}

std::uint64_t kAddBytes(const std::uint64_t left, const std::uint64_t right)
{
    std::uint64_t result{};
    std::uint32_t carry{};
    for (std::uint32_t byte = 0; byte < 8; ++byte) {
        const auto sum = kByte(left, byte) + kByte(right, byte) + carry;
        result |= std::uint64_t{sum & 0xff} << (8 * byte);
        carry = sum >> 8;
    }
    return result;
}

std::uint64_t kNegateBytes(const std::uint64_t value)
{
    return kAddBytes(~value, 1);
}

std::uint64_t kMultiplyBytes(const std::uint64_t left, const std::uint64_t right)
{
    std::uint64_t result{};
    std::uint32_t carry{};
    for (std::uint32_t byte = 0; byte < 8; ++byte) {
        auto sum = carry;
        for (std::uint32_t part = 0; part <= byte; ++part) {
            sum += kByte(left, part) * kByte(right, byte - part);
        }
        result |= std::uint64_t{sum & 0xff} << (8 * byte);
        carry = sum >> 8;
    }
    return result;
}

void kTestFullWidthArithmetic()
{
    constexpr auto SEED = 0xe1e80001u;
    constexpr auto MIN = std::numeric_limits<std::int64_t>::min();
    constexpr auto MAX = std::numeric_limits<std::int64_t>::max();
    constexpr Opcode BINARY[] = {
        Opcode::Add, Opcode::Sub,   Opcode::Mul,   Opcode::Div,   Opcode::Mod,   Opcode::And,   Opcode::Or,
        Opcode::Xor, Opcode::CmpEq, Opcode::CmpNe, Opcode::CmpLt, Opcode::CmpLe, Opcode::CmpGt, Opcode::CmpGe,
    };
    constexpr std::int64_t EDGES[] = {MIN, MIN + 1, -2, -1, 0, 1, 2, MAX - 1, MAX};
    constexpr auto CASES = 1024u;
    std::mt19937 engine(SEED);
    BytecodeBuilder builder;
    builder.kFunction();
    std::vector<std::int64_t> expected;
    for (std::uint32_t i = 0; i < CASES; ++i) {
        const auto left = i < std::size(EDGES) * std::size(EDGES)
                              ? EDGES[i / std::size(EDGES)]
                              : std::bit_cast<std::int64_t>(kBits(engine));
        const auto right = i < std::size(EDGES) * std::size(EDGES)
                               ? EDGES[i % std::size(EDGES)]
                               : std::bit_cast<std::int64_t>(kBits(engine));
        // Sentinel DIV/MOD errors have dedicated assertions in test_vm.
        const auto div_right = right == 0 || (left == MIN && right == -1) ? 1 : right;
        const auto mod_right = right == 0 ? 1 : right;
        const auto a = static_cast<std::uint64_t>(left);
        const auto b = static_cast<std::uint64_t>(right);
        const auto magnitude = [](const std::int64_t value) {
            const auto bits = static_cast<std::uint64_t>(value);
            return value < 0 ? kNegateBytes(bits) : bits;
        };
        const auto quotient = magnitude(left) / magnitude(div_right);
        const auto remainder = magnitude(left) % magnitude(mod_right);
        const auto signed_word = [](const std::uint64_t bits, const bool negative) {
            return std::bit_cast<std::int64_t>(negative ? kNegateBytes(bits) : bits);
        };
        expected.insert(expected.end(),
                        {std::bit_cast<std::int64_t>(kAddBytes(a, b)),
                         std::bit_cast<std::int64_t>(kAddBytes(a, kNegateBytes(b))),
                         std::bit_cast<std::int64_t>(kMultiplyBytes(a, b)),
                         signed_word(quotient, (left < 0) != (div_right < 0)),
                         signed_word(remainder, left < 0), left & right, left | right, left ^ right,
                         left == right, left != right, left<right, left <= right, left> right, left >= right,
                         signed_word(a, true), ~left});
        for (const auto opcode : BINARY) {
            builder.kImm(left);
            builder.kImm(opcode == Opcode::Div ? div_right : opcode == Opcode::Mod ? mod_right : right);
            builder.kOp(opcode);
        }
        builder.kImm(left);
        builder.kOp(Opcode::Neg);
        builder.kImm(left);
        builder.kOp(Opcode::Not);
    }
    builder.kOp(Opcode::Halt);
    EyeVM vm(std::move(builder.program));
    CHECK_SEEDED(vm.run().code == ErrorCode::Ok, SEED, 0);
    const auto stack = vm.stackView();
    CHECK_SEEDED(stack.size() == expected.size(), SEED, 0);
    for (std::size_t index = 0; index < expected.size(); ++index) {
        CHECK_SEEDED(stack[index] == expected[index], SEED, index);
    }
}

void kTestRandomWellFormedControl()
{
    constexpr auto SEED = 0xe1e80002u;
    constexpr Opcode PLAIN[] = {Opcode::Nop,      Opcode::Pop,       Opcode::Dup,      Opcode::Add,
                                Opcode::CmpLt,    Opcode::Alloc,     Opcode::NewArray, Opcode::Free,
                                Opcode::LoadAt,   Opcode::StoreAt,   Opcode::LoadElem, Opcode::StoreElem,
                                Opcode::PrintInt, Opcode::PrintChar, Opcode::ReadInt};
    constexpr Opcode JUMPS[] = {Opcode::Jmp, Opcode::Jz, Opcode::Jnz};
    std::mt19937 engine(SEED);
    for (std::uint32_t iteration = 0; iteration < 2048; ++iteration) {
        BytecodeBuilder builder;
        builder.kFunction("main", 0, 2);
        builder.program.globals_init = {5};
        std::vector<std::uint32_t> starts;
        std::vector<std::uint32_t> jumps;
        for (std::uint32_t slot = 0; slot < 14; ++slot) {
            starts.push_back(builder.kPc());
            switch (engine() % 8) {
            case 0: builder.kImm(static_cast<std::int64_t>(engine() % 33) - 16); break;
            case 1: builder.kImm(std::bit_cast<std::int64_t>(kBits(engine))); break;
            case 2: builder.kOp(Opcode::LoadLocal, engine() % 2); break;
            case 3: builder.kOp(Opcode::StoreLocal, engine() % 2); break;
            case 4: builder.kOp(Opcode::LoadGlobal, 0); break;
            case 5: {
                const auto func = engine() % 2;
                builder.kOp(Opcode::Call, func, static_cast<std::uint16_t>(func));
                break;
            }
            case 6:
                jumps.push_back(builder.kPc());
                builder.kOp(JUMPS[engine() % std::size(JUMPS)], 0);
                break;
            case 7: builder.kOp(PLAIN[engine() % std::size(PLAIN)]); break;
            }
        }
        starts.push_back(builder.kPc());
        builder.kOp(Opcode::Halt);
        for (const auto jump : jumps) {
            builder.kPatch(jump, starts[engine() % starts.size()]);
        }
        builder.kFunction("child", 1, 1);
        builder.kOp(Opcode::LoadLocal, 0);
        builder.kOp(Opcode::Ret);

        std::istringstream input;
        std::istringstream old_input;
        std::ostringstream output;
        std::ostringstream old_output;
        constexpr VmLimits LIMITS{
            .stack_words = 40, .call_depth = 8, .heap_words = 64, .max_instructions = 32};
        auto old_limits = LIMITS;
        old_limits.strict_bytecode = false;
        EyeVM strict(builder.program, IoContext(input, output), LIMITS);
        EyeVM legacy(std::move(builder.program), IoContext(old_input, old_output), old_limits);
        const auto observed = strict.run();
        const auto previous = legacy.run();
        CHECK_SEEDED(observed.code == previous.code && observed.result == previous.result, SEED, iteration);
        CHECK_SEEDED(strict.lastError().pc == legacy.lastError().pc, SEED, iteration);
        CHECK_SEEDED(std::ranges::equal(strict.stackView(), legacy.stackView()), SEED, iteration);
        CHECK_SEEDED(output.str() == old_output.str(), SEED, iteration);
        CHECK_SEEDED(strict.stackView().size() <= LIMITS.stack_words, SEED, iteration);
    }
}

void kTestRandomDamagedControl()
{
    constexpr auto SEED = 0xe1e80003u;
    std::mt19937 engine(SEED);
    for (std::uint32_t iteration = 0; iteration < 1024; ++iteration) {
        BytecodeBuilder builder;
        builder.kFunction();
        builder.kImm(std::bit_cast<std::int64_t>(kBits(engine)));
        const auto jump = builder.kPc();
        builder.kOp(Opcode::Jmp, 0);
        const auto call = builder.kPc();
        builder.kOp(Opcode::Call, 1, 1);
        builder.kOp(Opcode::Halt);
        builder.kPatch(jump, call);
        builder.kFunction("child", 1);
        builder.kOp(Opcode::LoadLocal, 0);
        builder.kOp(Opcode::Ret);

        ErrorCode error{};
        std::uint32_t error_pc{};
        switch (iteration % 5) {
        case 0:
            builder.kPatch(jump, 1 + engine() % 8);
            error = ErrorCode::RunBadPc;
            error_pc = jump;
            break;
        case 1:
            builder.program.functions[1].entry_pc = 1 + engine() % 8;
            error = ErrorCode::LoadBadFunc;
            break;
        case 2:
            builder.program.code.at(call + 5) = static_cast<std::uint8_t>(2 + engine() % 254);
            error = ErrorCode::RunBadArgc;
            error_pc = call;
            break;
        case 3:
            builder.program.functions[1].entry_pc = builder.kPc() + engine() % 16;
            error = ErrorCode::LoadBadFunc;
            error_pc = builder.program.functions[1].entry_pc;
            break;
        case 4:
            builder.kPatch(jump, builder.program.functions[1].entry_pc);
            error = ErrorCode::RunBadPc;
            error_pc = jump;
            break;
        }

        EyeVM vm(std::move(builder.program), VmLimits{.max_instructions = 24});
        CHECK_SEEDED(vm.run().code == error, SEED, iteration);
        CHECK_SEEDED(vm.lastError().pc == error_pc, SEED, iteration);
    }
}

void kTestRandomDormantStaticOperands()
{
    constexpr auto SEED = 0xe1e80007u;
    std::mt19937 engine(SEED);
    for (std::uint32_t iteration = 0; iteration < 640; ++iteration) {
        BytecodeBuilder builder;
        builder.program.globals_init = {41};
        builder.kFunction();
        builder.kOp(Opcode::Halt);
        const auto child = builder.kPc();
        builder.kFunction("child", 0, 1);
        builder.program.constants.emplace_back(std::int64_t{-20});
        builder.kOp(Opcode::Nop);
        auto error_pc = builder.kPc();
        ErrorCode error{};
        std::string_view function = "child";
        switch (iteration % 8) {
        case 0:
            builder.program.functions[1].argc = MAX_ARGUMENTS + 1 + engine() % 100;
            error = ErrorCode::RunBadArgc;
            error_pc = child;
            break;
        case 1:
            builder.program.functions[1].name_const = engine() % 2 == 0 ? 2 : 3 + engine() % 4096;
            error = ErrorCode::LoadBadFunc;
            error_pc = child;
            function = {};
            break;
        case 2: {
            const auto opcode = engine() % 2 == 0 ? Opcode::LoadGlobal : Opcode::StoreGlobal;
            builder.kOp(opcode, 1 + engine() % 4096);
            error = ErrorCode::RunBadAddress;
            break;
        }
        case 3: {
            const auto opcode = engine() % 2 == 0 ? Opcode::LoadLocal : Opcode::StoreLocal;
            builder.kOp(opcode, 1 + engine() % 4096);
            error = ErrorCode::RunBadLocal;
            break;
        }
        case 4:
            builder.kOp(Opcode::PushConst, engine() % 2 == 0 ? 0 : 3 + engine() % 4096);
            error = ErrorCode::RunBadConst;
            break;
        case 5:
            builder.kOp(Opcode::PrintStr, engine() % 2 == 0 ? 2 : 3 + engine() % 4096);
            error = ErrorCode::RunBadConst;
            break;
        case 6:
            builder.kOp(Opcode::Call, 2 + engine() % 4096, 0);
            error = ErrorCode::RunBadAddress;
            break;
        case 7:
            builder.kOp(Opcode::Call, 1, 1 + engine() % MAX_ARGUMENTS);
            error = ErrorCode::RunBadArgc;
            break;
        }
        builder.kOp(Opcode::Halt);
        builder.program.source_lines.emplace(error_pc, 73);
        EyeVM strict(builder.program, VmLimits{.max_instructions = 12});
        CHECK_SEEDED(strict.run().code == error, SEED, iteration);
        CHECK_SEEDED(strict.lastError().pc == error_pc && strict.lastError().function == function, SEED,
                     iteration);
        CHECK_SEEDED(strict.lastError().line == 73 && strict.stackView().empty(), SEED, iteration);
        EyeVM legacy(std::move(builder.program), VmLimits{.max_instructions = 12, .strict_bytecode = false});
        CHECK_SEEDED(legacy.run().code == ErrorCode::Ok, SEED, iteration);
    }
}

struct BlockContents {
    bool array;
    std::vector<std::int64_t> data;
};

void kTestRandomHeapInstructions()
{
    constexpr auto SEED = 0xe1e80004u;
    constexpr auto SLOTS = std::uint16_t{8};
    std::mt19937 engine(SEED);
    for (std::uint32_t iteration = 0; iteration < 256; ++iteration) {
        BytecodeBuilder builder;
        builder.kFunction("main", 0, SLOTS);
        std::array<std::optional<BlockContents>, SLOTS> blocks{};
        std::vector<std::int64_t> expected;
        for (std::uint32_t step = 0; step < 64; ++step) {
            const auto slot = static_cast<std::uint32_t>(engine() % SLOTS);
            const auto action = engine() % 5;
            auto& block = blocks[slot];
            if (!block) {
                const auto words = 1 + engine() % 8;
                const bool array = engine() % 2 == 0;
                builder.kImm(static_cast<std::int64_t>(words));
                builder.kOp(array ? Opcode::NewArray : Opcode::Alloc);
                builder.kOp(Opcode::StoreLocal, slot);
                block.emplace(BlockContents{array, std::vector<std::int64_t>(words)});
            } else if (action == 0) {
                builder.kOp(Opcode::LoadLocal, slot);
                builder.kOp(Opcode::Free);
                block.reset();
            } else {
                const auto index = engine() % block->data.size();
                builder.kOp(Opcode::LoadLocal, slot);
                builder.kImm(static_cast<std::int64_t>(index));
                if (action <= 2) {
                    const auto value = std::bit_cast<std::int64_t>(kBits(engine));
                    builder.kImm(value);
                    builder.kOp(block->array ? Opcode::StoreElem : Opcode::StoreAt);
                    block->data[index] = value;
                } else {
                    builder.kOp(block->array ? Opcode::LoadElem : Opcode::LoadAt);
                    expected.push_back(block->data[index]);
                }
            }
        }

        // Check all surviving words against the typed reference model.
        for (std::uint32_t slot = 0; slot < SLOTS; ++slot) {
            if (const auto& block = blocks[slot]) {
                for (std::size_t index = 0; index < block->data.size(); ++index) {
                    builder.kOp(Opcode::LoadLocal, slot);
                    builder.kImm(static_cast<std::int64_t>(index));
                    builder.kOp(block->array ? Opcode::LoadElem : Opcode::LoadAt);
                    expected.push_back(block->data[index]);
                }
            }
        }

        ErrorCode result = ErrorCode::Ok;
        Opcode terminal = Opcode::Halt;
        switch (iteration % 5) {
        case 0: break;
        case 1: // Deliberately use a freshly freed array before its address can be reused.
            builder.kImm(2);
            builder.kOp(Opcode::NewArray);
            builder.kOp(Opcode::Dup);
            builder.kOp(Opcode::Free);
            builder.kImm(0);
            terminal = Opcode::LoadElem;
            result = ErrorCode::RunBadAddress;
            break;
        case 2:
            builder.kImm(2);
            builder.kOp(Opcode::NewArray);
            builder.kImm(engine() % 2 == 0 ? -1 : 2);
            builder.kImm(21);
            terminal = Opcode::StoreElem;
            result = ErrorCode::RunArrayBounds;
            break;
        case 3:
            builder.kImm(-1 - static_cast<std::int64_t>(engine() % 8));
            terminal = Opcode::NewArray;
            result = ErrorCode::RunArrayBounds;
            break;
        case 4: {
            const auto invalid_address = kBits(engine) | (std::uint64_t{1} << 63);
            builder.kImm(std::bit_cast<std::int64_t>(invalid_address));
            builder.kImm(0);
            terminal = Opcode::LoadAt;
            result = ErrorCode::RunBadAddress;
            break;
        }
        }

        const auto pc = builder.kPc();
        builder.kOp(terminal);
        builder.kOp(Opcode::Halt);
        EyeVM vm(std::move(builder.program),
                 VmLimits{.stack_words = 256, .heap_words = 2048, .max_instructions = 512});
        CHECK_SEEDED(vm.run().code == result, SEED, iteration);
        CHECK_SEEDED(vm.stackView().size() >= SLOTS + expected.size(), SEED, iteration);
        CHECK_SEEDED(std::ranges::equal(vm.stackView().subspan(SLOTS, expected.size()), expected), SEED,
                     iteration);
        if (result != ErrorCode::Ok) {
            CHECK_SEEDED(vm.lastError().pc == pc, SEED, iteration);
        }
    }
}

} // namespace

int main()
{
    kTestFullWidthArithmetic();
    kTestRandomWellFormedControl();
    kTestRandomDamagedControl();
    kTestRandomDormantStaticOperands();
    kTestRandomHeapInstructions();
}
