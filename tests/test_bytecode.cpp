#include "bytecode_builder.hpp"
#include "check.hpp"
#include "interpreter.hpp"
#include "vm.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct IsaEntry {
    std::uint8_t wire;
    Opcode opcode;
    std::string_view mnemonic;
    OperandEncoding encoding;
    std::uint8_t inputs;
    std::uint8_t outputs;
};

// Independent wire fixtures from §9b. An enum/table pair can agree internally
// while still changing the wire representation.
constexpr IsaEntry EXPECTED_ISA[] = {
    {0x00, Opcode::Nop, "NOP", OperandEncoding::None, 0, 0},
    {0x01, Opcode::Halt, "HALT", OperandEncoding::None, 0, 0},
    {0x10, Opcode::PushConst, "PUSH_CONST", OperandEncoding::U32, 0, 1},
    {0x11, Opcode::PushImm, "PUSH_IMM", OperandEncoding::I64, 0, 1},
    {0x12, Opcode::Pop, "POP", OperandEncoding::None, 1, 0},
    {0x13, Opcode::Dup, "DUP", OperandEncoding::None, 1, 2},
    {0x14, Opcode::Swap, "SWAP", OperandEncoding::None, 2, 2},
    {0x20, Opcode::LoadGlobal, "LOAD_GLOBAL", OperandEncoding::U32, 0, 1},
    {0x21, Opcode::StoreGlobal, "STORE_GLOBAL", OperandEncoding::U32, 1, 0},
    {0x22, Opcode::LoadLocal, "LOAD_LOCAL", OperandEncoding::U32, 0, 1},
    {0x23, Opcode::StoreLocal, "STORE_LOCAL", OperandEncoding::U32, 1, 0},
    {0x30, Opcode::Add, "ADD", OperandEncoding::None, 2, 1},
    {0x31, Opcode::Sub, "SUB", OperandEncoding::None, 2, 1},
    {0x32, Opcode::Mul, "MUL", OperandEncoding::None, 2, 1},
    {0x33, Opcode::Div, "DIV", OperandEncoding::None, 2, 1},
    {0x34, Opcode::Mod, "MOD", OperandEncoding::None, 2, 1},
    {0x35, Opcode::Neg, "NEG", OperandEncoding::None, 1, 1},
    {0x36, Opcode::And, "AND", OperandEncoding::None, 2, 1},
    {0x37, Opcode::Or, "OR", OperandEncoding::None, 2, 1},
    {0x38, Opcode::Xor, "XOR", OperandEncoding::None, 2, 1},
    {0x39, Opcode::Not, "NOT", OperandEncoding::None, 1, 1},
    {0x40, Opcode::CmpEq, "CMP_EQ", OperandEncoding::None, 2, 1},
    {0x41, Opcode::CmpNe, "CMP_NE", OperandEncoding::None, 2, 1},
    {0x42, Opcode::CmpLt, "CMP_LT", OperandEncoding::None, 2, 1},
    {0x43, Opcode::CmpLe, "CMP_LE", OperandEncoding::None, 2, 1},
    {0x44, Opcode::CmpGt, "CMP_GT", OperandEncoding::None, 2, 1},
    {0x45, Opcode::CmpGe, "CMP_GE", OperandEncoding::None, 2, 1},
    {0x50, Opcode::Jmp, "JMP", OperandEncoding::U32, 0, 0},
    {0x51, Opcode::Jz, "JZ", OperandEncoding::U32, 1, 0},
    {0x52, Opcode::Jnz, "JNZ", OperandEncoding::U32, 1, 0},
    {0x60, Opcode::Call, "CALL", OperandEncoding::U32U16, 0, 0},
    {0x61, Opcode::Ret, "RET", OperandEncoding::None, 0, 0},
    {0x70, Opcode::Alloc, "ALLOC", OperandEncoding::None, 1, 1},
    {0x71, Opcode::Free, "FREE", OperandEncoding::None, 1, 0},
    {0x72, Opcode::NewArray, "NEW_ARRAY", OperandEncoding::None, 1, 1},
    {0x73, Opcode::ArrayLen, "ARRAY_LEN", OperandEncoding::None, 1, 1},
    {0x74, Opcode::LoadElem, "LOAD_ELEM", OperandEncoding::None, 2, 1},
    {0x75, Opcode::StoreElem, "STORE_ELEM", OperandEncoding::None, 3, 0},
    {0x76, Opcode::LoadAt, "LOAD_AT", OperandEncoding::None, 2, 1},
    {0x77, Opcode::StoreAt, "STORE_AT", OperandEncoding::None, 3, 0},
    {0x80, Opcode::PrintInt, "PRINT_INT", OperandEncoding::None, 1, 0},
    {0x81, Opcode::PrintBool, "PRINT_BOOL", OperandEncoding::None, 1, 0},
    {0x82, Opcode::PrintChar, "PRINT_CHAR", OperandEncoding::None, 1, 0},
    {0x83, Opcode::PrintStr, "PRINT_STR", OperandEncoding::U32, 0, 0},
    {0x84, Opcode::PrintEndl, "PRINT_ENDL", OperandEncoding::None, 0, 0},
    {0x85, Opcode::ReadInt, "READ_INT", OperandEncoding::None, 0, 1},
    {0x86, Opcode::ReadChar, "READ_CHAR", OperandEncoding::None, 0, 1},
};

std::uint32_t kWidth(const OperandEncoding encoding)
{
    switch (encoding) {
    case OperandEncoding::None: return 1;
    case OperandEncoding::U32: return 5;
    case OperandEncoding::I64: return 9;
    case OperandEncoding::U32U16: return 7;
    }
    std::abort();
}

void kTestWireContract()
{
    std::array<bool, 256> used{};
    for (const auto& entry : EXPECTED_ISA) {
        CHECK(!used[entry.wire]);
        used[entry.wire] = true;
        CHECK(static_cast<std::uint8_t>(entry.opcode) == entry.wire);
        const auto& info = OPCODE_TABLE[entry.wire];
        CHECK(info.mnemonic == entry.mnemonic && info.encoding == entry.encoding);
        CHECK(info.inputs == entry.inputs && info.outputs == entry.outputs);

        // A nonzero start PC tests reading an instruction at an unaligned byte.
        const std::uint8_t bytes[] = {0, entry.wire, 0x78, 0x56, 0x34, 0x12, 0xcd, 0xab, 0x09, 0x81};
        const auto width = kWidth(entry.encoding);
        const auto decoded = kDecode(std::span(bytes).first(width + 1), 1);
        CHECK(decoded && decoded->opcode == entry.opcode);
        CHECK(decoded->next_pc == width + 1);
        if (entry.encoding == OperandEncoding::U32 || entry.encoding == OperandEncoding::U32U16) {
            CHECK(decoded->operand == 0x12345678);
        }
        if (entry.encoding == OperandEncoding::U32U16) {
            CHECK(decoded->argc == 0xabcd);
        }
        if (entry.encoding == OperandEncoding::I64) {
            CHECK(std::bit_cast<std::uint64_t>(decoded->immediate) == 0x8109abcd12345678);
        }

        for (std::uint32_t prefix = 0; prefix < width; ++prefix) {
            const auto incomplete = kDecode(std::span(bytes).first(prefix + 1), 1);
            CHECK(!incomplete && incomplete.error().code == ErrorCode::RunBadPc);
        }
    }

    for (std::uint16_t wire = 0; wire < used.size(); ++wire) {
        if (!used[wire]) {
            CHECK(OPCODE_TABLE[wire].mnemonic.empty());
            const std::uint8_t bytes[] = {static_cast<std::uint8_t>(wire)};
            const auto decoded = kDecode(bytes, 0);
            CHECK(!decoded && decoded.error().code == ErrorCode::RunBadOpcode);
        }
    }

    const auto outside = kDecode({}, std::numeric_limits<std::uint32_t>::max());
    CHECK(!outside && outside.error().code == ErrorCode::RunBadPc);
}

void kTestRandomDecoder()
{
    constexpr auto SEED = 0xe1e7a011u;
    std::mt19937 engine(SEED);
    std::array<std::uint8_t, 64> bytes{};
    for (std::uint32_t iteration = 0; iteration < 16384; ++iteration) {
        const auto size = engine() % (bytes.size() + 1);
        auto code = std::span(bytes).first(size);
        for (auto& byte : code) {
            byte = static_cast<std::uint8_t>(engine());
        }
        const auto pc = static_cast<std::uint32_t>(engine() % (size + 2));
        const auto decoded = kDecode(code, pc);
        if (pc >= size) {
            CHECK_SEEDED(!decoded && decoded.error().code == ErrorCode::RunBadPc, SEED, iteration);
            continue;
        }
        const auto* entry = std::ranges::find(EXPECTED_ISA, code[pc], &IsaEntry::wire);
        if (entry == std::end(EXPECTED_ISA)) {
            CHECK_SEEDED(!decoded && decoded.error().code == ErrorCode::RunBadOpcode, SEED, iteration);
        } else if (kWidth(entry->encoding) > size - pc) {
            CHECK_SEEDED(!decoded && decoded.error().code == ErrorCode::RunBadPc, SEED, iteration);
        } else {
            CHECK_SEEDED(decoded && decoded->opcode == entry->opcode, SEED, iteration);
            CHECK_SEEDED(decoded->next_pc == pc + kWidth(entry->encoding), SEED, iteration);
        }
    }
}

void kTestMutatedOperands()
{
    constexpr auto SEED = 0xe1e80005u;
    std::mt19937 engine(SEED);
    constexpr std::array OPCODES{Opcode::PushImm, Opcode::PushConst, Opcode::Call};
    constexpr std::array WIDTHS{9u, 5u, 7u};
    for (std::uint32_t iteration = 0; iteration < 2048; ++iteration) {
        const auto form = iteration % OPCODES.size();
        const auto width = WIDTHS[form];
        std::array<std::uint8_t, 9> bytes{};
        bytes[0] = static_cast<std::uint8_t>(OPCODES[form]);
        for (std::uint32_t byte = 1; byte < width; ++byte) {
            bytes[byte] = static_cast<std::uint8_t>(engine());
        }
        const auto code = std::span(bytes).first(width);
        const auto before = kDecode(code, 0);
        CHECK_SEEDED(before && before->next_pc == width, SEED, iteration);
        const auto position = 1 + engine() % (width - 1);
        const auto delta = static_cast<std::uint8_t>(1 + engine() % 255);
        bytes[position] ^= delta;
        const auto after = kDecode(code, 0);
        CHECK_SEEDED(after && after->opcode == before->opcode && after->next_pc == width, SEED, iteration);
        if (form == 0) {
            const auto changed = std::bit_cast<std::uint64_t>(before->immediate) ^
                                 std::bit_cast<std::uint64_t>(after->immediate);
            CHECK_SEEDED(changed == (std::uint64_t{delta} << (8 * (position - 1))), SEED, iteration);
        } else if (position <= 4) {
            CHECK_SEEDED((before->operand ^ after->operand) == (std::uint32_t{delta} << (8 * (position - 1))),
                         SEED, iteration);
            CHECK_SEEDED(before->argc == after->argc, SEED, iteration);
        } else {
            CHECK_SEEDED((before->argc ^ after->argc) == (int{delta} << (8 * (position - 5))), SEED,
                         iteration);
            CHECK_SEEDED(before->operand == after->operand, SEED, iteration);
        }
        const auto cutoff = engine() % width;
        const auto truncated = kDecode(code.first(cutoff), 0);
        CHECK_SEEDED(!truncated && truncated.error().code == ErrorCode::RunBadPc, SEED, iteration);
    }
}

void kTestBoundedMutations()
{
    constexpr auto BAD_INDEX_MIN = std::uint32_t{0x80000000};
    constexpr Opcode INDEXED[] = {Opcode::PushConst, Opcode::PrintStr, Opcode::LoadGlobal, Opcode::LoadLocal,
                                  Opcode::Call};
    constexpr ErrorCode INDEX_ERRORS[] = {ErrorCode::RunBadConst, ErrorCode::RunBadConst,
                                          ErrorCode::RunBadAddress, ErrorCode::RunBadLocal,
                                          ErrorCode::RunBadAddress};
    constexpr Opcode TRUNCATED[] = {Opcode::PushImm, Opcode::LoadGlobal, Opcode::Call};
    constexpr std::uint32_t OPERAND_BYTES[] = {8, 4, 6};
    constexpr auto SEED = 0xe1e7f022u;
    std::mt19937 engine(SEED);

    // Every prefix only pushes values. The one mutated terminal instruction
    // either fails to decode, or fails an index/target check without branching.
    for (std::uint32_t iteration = 0; iteration < 2048; ++iteration) {
        BytecodeBuilder builder;
        builder.kFunction();
        std::vector<std::int64_t> expected;
        const auto prefix = engine() % 9;
        for (std::uint32_t word = 0; word < prefix; ++word) {
            const auto high = std::uint64_t{engine()};
            const auto bits = (high << 32) | std::uint64_t{engine()};
            expected.push_back(std::bit_cast<std::int64_t>(bits));
            builder.kImm(expected.back());
        }

        const auto bad_pc = builder.kPc();
        const auto bad_index = BAD_INDEX_MIN | static_cast<std::uint32_t>(engine());
        ErrorCode error{};
        switch (iteration % 4) {
        case 0:
            builder.kBytes(0x87 + engine() % (0x100 - 0x87), 1);
            error = ErrorCode::RunBadOpcode;
            break;
        case 1: {
            const auto index = engine() % std::size(TRUNCATED);
            builder.kOp(TRUNCATED[index]);
            const auto remaining = engine() % OPERAND_BYTES[index];
            builder.kBytes(engine(), remaining);
            error = ErrorCode::RunBadPc;
            break;
        }
        case 2: {
            const auto slot = engine() % std::size(INDEXED);
            builder.kOp(INDEXED[slot], bad_index);
            if (INDEXED[slot] == Opcode::Call) {
                builder.kBytes(engine(), 2);
            }
            error = INDEX_ERRORS[slot];
            break;
        }
        case 3:
            builder.kOp(Opcode::Jmp, bad_index);
            error = ErrorCode::RunBadPc;
            break;
        }

        EyeVM vm(std::move(builder.program), VmLimits{.strict_bytecode = false});
        CHECK_SEEDED(vm.run().code == error, SEED, iteration);
        CHECK_SEEDED(vm.lastError().code == error, SEED, iteration);
        CHECK_SEEDED(vm.lastError().pc == bad_pc && vm.lastError().function == "main", SEED, iteration);
        CHECK_SEEDED(std::ranges::equal(vm.stackView(), expected), SEED, iteration);
    }
}

} // namespace

int main()
{
    kTestWireContract();
    kTestRandomDecoder();
    kTestMutatedOperands();
    kTestBoundedMutations();
}
