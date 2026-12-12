// ISA EyeVM. Таблица — 256 записей, индекс = байт опкода (спека 3.1).
#ifndef EYEVM_OPCODES_HPP
#define EYEVM_OPCODES_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace eyevm {

enum class Opcode : std::uint8_t {
    Nop = 0x00, Halt = 0x01,
    PushConst = 0x10, PushImm = 0x11, Pop = 0x12, Dup = 0x13, Swap = 0x14,
    LoadGlobal = 0x20, StoreGlobal = 0x21, LoadLocal = 0x22, StoreLocal = 0x23,
    Add = 0x30, Sub = 0x31, Mul = 0x32, Div = 0x33, Mod = 0x34, Neg = 0x35,
    And = 0x36, Or = 0x37, Xor = 0x38, Not = 0x39,
    CmpEq = 0x40, CmpNe = 0x41, CmpLt = 0x42, CmpLe = 0x43, CmpGt = 0x44, CmpGe = 0x45,
    Jmp = 0x50, Jz = 0x51, Jnz = 0x52,
    Call = 0x60, Ret = 0x61,
    Alloc = 0x70, Free = 0x71, NewArray = 0x72, ArrayLen = 0x73,
    LoadElem = 0x74, StoreElem = 0x75, LoadAt = 0x76, StoreAt = 0x77,
    PrintInt = 0x80, PrintBool = 0x81, PrintChar = 0x82, PrintStr = 0x83,
    PrintEndl = 0x84, ReadInt = 0x85, ReadChar = 0x86,
};

inline constexpr std::size_t OPCODE_COUNT = 47;
inline constexpr std::size_t OPCODE_TABLE_SIZE = 256;
inline constexpr int STACK_DYNAMIC = -1; // CALL/RET: зависит от кадра

enum class OperandKind : std::uint8_t { None, U16, U32, I64 };

struct OpcodeInfo {
    std::string_view mnemonic{};            // пусто => неизвестный опкод
    std::array<OperandKind, 2> operands{};
    std::uint8_t operand_count{0};
    int stack_pop{0};
    int stack_push{0};
};

constexpr std::size_t operandSize(OperandKind kind) {
    switch (kind) {
        case OperandKind::None: return 0;
        case OperandKind::U16:  return 2;
        case OperandKind::U32:  return 4;
        case OperandKind::I64:  return 8;
    }
    return 0;
}

consteval std::array<OpcodeInfo, OPCODE_TABLE_SIZE> kBuildOpcodeTable() {
    std::array<OpcodeInfo, OPCODE_TABLE_SIZE> table{};
    auto set = [&table](Opcode op, std::string_view mn, OperandKind a, OperandKind b,
                        std::uint8_t n, int pop, int push) {
        table[static_cast<std::uint8_t>(op)] = OpcodeInfo{mn, {a, b}, n, pop, push};
    };
    constexpr auto N = OperandKind::None;
    constexpr auto U16 = OperandKind::U16;
    constexpr auto U32 = OperandKind::U32;
    constexpr auto I64 = OperandKind::I64;
    constexpr int D = STACK_DYNAMIC;

    set(Opcode::Nop,         "NOP",          N,   N,   0, 0, 0);
    set(Opcode::Halt,        "HALT",         N,   N,   0, 0, 0);
    set(Opcode::PushConst,   "PUSH_CONST",   U32, N,   1, 0, 1);
    set(Opcode::PushImm,     "PUSH_IMM",     I64, N,   1, 0, 1);
    set(Opcode::Pop,         "POP",          N,   N,   0, 1, 0);
    set(Opcode::Dup,         "DUP",          N,   N,   0, 1, 2);
    set(Opcode::Swap,        "SWAP",         N,   N,   0, 2, 2);
    set(Opcode::LoadGlobal,  "LOAD_GLOBAL",  U32, N,   1, 0, 1);
    set(Opcode::StoreGlobal, "STORE_GLOBAL", U32, N,   1, 1, 0);
    set(Opcode::LoadLocal,   "LOAD_LOCAL",   U32, N,   1, 0, 1);
    set(Opcode::StoreLocal,  "STORE_LOCAL",  U32, N,   1, 1, 0);
    set(Opcode::Add,         "ADD",          N,   N,   0, 2, 1);
    set(Opcode::Sub,         "SUB",          N,   N,   0, 2, 1);
    set(Opcode::Mul,         "MUL",          N,   N,   0, 2, 1);
    set(Opcode::Div,         "DIV",          N,   N,   0, 2, 1);
    set(Opcode::Mod,         "MOD",          N,   N,   0, 2, 1);
    set(Opcode::Neg,         "NEG",          N,   N,   0, 1, 1);
    set(Opcode::And,         "AND",          N,   N,   0, 2, 1);
    set(Opcode::Or,          "OR",           N,   N,   0, 2, 1);
    set(Opcode::Xor,         "XOR",          N,   N,   0, 2, 1);
    set(Opcode::Not,         "NOT",          N,   N,   0, 1, 1);
    set(Opcode::CmpEq,       "CMP_EQ",       N,   N,   0, 2, 1);
    set(Opcode::CmpNe,       "CMP_NE",       N,   N,   0, 2, 1);
    set(Opcode::CmpLt,       "CMP_LT",       N,   N,   0, 2, 1);
    set(Opcode::CmpLe,       "CMP_LE",       N,   N,   0, 2, 1);
    set(Opcode::CmpGt,       "CMP_GT",       N,   N,   0, 2, 1);
    set(Opcode::CmpGe,       "CMP_GE",       N,   N,   0, 2, 1);
    set(Opcode::Jmp,         "JMP",          U32, N,   1, 0, 0);
    set(Opcode::Jz,          "JZ",           U32, N,   1, 1, 0);
    set(Opcode::Jnz,         "JNZ",          U32, N,   1, 1, 0);
    set(Opcode::Call,        "CALL",         U32, U16, 2, D, D);
    set(Opcode::Ret,         "RET",          N,   N,   0, D, D);
    set(Opcode::Alloc,       "ALLOC",        N,   N,   0, 1, 1);
    set(Opcode::Free,        "FREE",         N,   N,   0, 1, 0);
    set(Opcode::NewArray,    "NEW_ARRAY",    N,   N,   0, 1, 1);
    set(Opcode::ArrayLen,    "ARRAY_LEN",    N,   N,   0, 1, 1);
    set(Opcode::LoadElem,    "LOAD_ELEM",    N,   N,   0, 2, 1);
    set(Opcode::StoreElem,   "STORE_ELEM",   N,   N,   0, 3, 0);
    set(Opcode::LoadAt,      "LOAD_AT",      N,   N,   0, 2, 1);
    set(Opcode::StoreAt,     "STORE_AT",     N,   N,   0, 3, 0);
    set(Opcode::PrintInt,    "PRINT_INT",    N,   N,   0, 1, 0);
    set(Opcode::PrintBool,   "PRINT_BOOL",   N,   N,   0, 1, 0);
    set(Opcode::PrintChar,   "PRINT_CHAR",   N,   N,   0, 1, 0);
    set(Opcode::PrintStr,    "PRINT_STR",    U32, N,   1, 0, 0);
    set(Opcode::PrintEndl,   "PRINT_ENDL",   N,   N,   0, 0, 0);
    set(Opcode::ReadInt,     "READ_INT",     N,   N,   0, 0, 1);
    set(Opcode::ReadChar,    "READ_CHAR",    N,   N,   0, 0, 1);
    return table;
}

inline constexpr auto OPCODE_TABLE = kBuildOpcodeTable();

consteval std::size_t countKnownOpcodes(const std::array<OpcodeInfo, OPCODE_TABLE_SIZE>& table) {
    std::size_t count = 0;
    for (const auto& info : table) {
        if (!info.mnemonic.empty()) {
            ++count;
        }
    }
    return count;
}

consteval bool validateOpcodeTable(const std::array<OpcodeInfo, OPCODE_TABLE_SIZE>& table) {
    if (countKnownOpcodes(table) != OPCODE_COUNT) {
        return false;
    }
    for (std::size_t i = 0; i < table.size(); ++i) {
        const auto& info = table[i];
        if (info.mnemonic.empty()) {
            if (info.operand_count != 0) {
                return false;
            }
            continue;
        }
        if (info.operand_count > 2) {
            return false;
        }
        for (std::uint8_t k = info.operand_count; k < 2; ++k) {
            if (info.operands[k] != OperandKind::None) {
                return false;
            }
        }
        for (std::size_t j = i + 1; j < table.size(); ++j) {
            if (!table[j].mnemonic.empty() && table[j].mnemonic == info.mnemonic) {
                return false;
            }
        }
    }
    return true;
}

static_assert(validateOpcodeTable(OPCODE_TABLE), "opcode table is inconsistent");
static_assert(countKnownOpcodes(OPCODE_TABLE) == 47, "EyeVM must define 47 instructions");

consteval bool validateEnumCoverage() {
    constexpr Opcode ALL[] = {
        Opcode::Nop, Opcode::Halt,
        Opcode::PushConst, Opcode::PushImm, Opcode::Pop, Opcode::Dup, Opcode::Swap,
        Opcode::LoadGlobal, Opcode::StoreGlobal, Opcode::LoadLocal, Opcode::StoreLocal,
        Opcode::Add, Opcode::Sub, Opcode::Mul, Opcode::Div, Opcode::Mod, Opcode::Neg,
        Opcode::And, Opcode::Or, Opcode::Xor, Opcode::Not,
        Opcode::CmpEq, Opcode::CmpNe, Opcode::CmpLt, Opcode::CmpLe, Opcode::CmpGt, Opcode::CmpGe,
        Opcode::Jmp, Opcode::Jz, Opcode::Jnz,
        Opcode::Call, Opcode::Ret,
        Opcode::Alloc, Opcode::Free, Opcode::NewArray, Opcode::ArrayLen,
        Opcode::LoadElem, Opcode::StoreElem, Opcode::LoadAt, Opcode::StoreAt,
        Opcode::PrintInt, Opcode::PrintBool, Opcode::PrintChar, Opcode::PrintStr,
        Opcode::PrintEndl, Opcode::ReadInt, Opcode::ReadChar,
    };
    if (std::size(ALL) != OPCODE_COUNT) {
        return false;
    }
    for (Opcode op : ALL) {
        if (OPCODE_TABLE[static_cast<std::uint8_t>(op)].mnemonic.empty()) {
            return false;
        }
    }
    return true;
}

static_assert(validateEnumCoverage(), "opcode enum and table differ");

constexpr const OpcodeInfo& opcodeInfo(Opcode op) {
    return OPCODE_TABLE[static_cast<std::uint8_t>(op)];
}

constexpr std::size_t instructionSize(Opcode op) {
    const auto& info = opcodeInfo(op);
    std::size_t size = 1;
    for (std::uint8_t i = 0; i < info.operand_count; ++i) {
        size += operandSize(info.operands[i]);
    }
    return size;
}

constexpr bool isKnownOpcode(std::uint8_t byte) {
    return !OPCODE_TABLE[byte].mnemonic.empty();
}

static_assert(instructionSize(Opcode::Nop) == 1);
static_assert(instructionSize(Opcode::PushImm) == 9);
static_assert(instructionSize(Opcode::PushConst) == 5);
static_assert(instructionSize(Opcode::Jz) == 5);
static_assert(instructionSize(Opcode::Call) == 7);
static_assert(instructionSize(Opcode::PrintStr) == 5);
static_assert(!isKnownOpcode(0xFF));
static_assert(opcodeInfo(Opcode::StoreElem).stack_pop == 3);

} // namespace eyevm

#endif // EYEVM_OPCODES_HPP
