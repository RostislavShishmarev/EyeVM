#ifndef EYEVM_OPCODES_HPP
#define EYEVM_OPCODES_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

enum class Opcode : std::uint8_t {
    Nop = 0x00,
    Halt = 0x01,

    PushConst = 0x10,
    PushImm = 0x11,
    Pop = 0x12,
    Dup = 0x13,
    Swap = 0x14,

    LoadGlobal = 0x20,
    StoreGlobal = 0x21,
    LoadLocal = 0x22,
    StoreLocal = 0x23,

    Add = 0x30,
    Sub = 0x31,
    Mul = 0x32,
    Div = 0x33,
    Mod = 0x34,
    Neg = 0x35,
    And = 0x36,
    Or = 0x37,
    Xor = 0x38,
    Not = 0x39,

    CmpEq = 0x40,
    CmpNe = 0x41,
    CmpLt = 0x42,
    CmpLe = 0x43,
    CmpGt = 0x44,
    CmpGe = 0x45,

    Jmp = 0x50,
    Jz = 0x51,
    Jnz = 0x52,

    Call = 0x60,
    Ret = 0x61,

    Alloc = 0x70,
    Free = 0x71,
    NewArray = 0x72,
    ArrayLen = 0x73,
    LoadElem = 0x74,
    StoreElem = 0x75,
    LoadAt = 0x76,
    StoreAt = 0x77,

    PrintInt = 0x80,
    PrintBool = 0x81,
    PrintChar = 0x82,
    PrintStr = 0x83,
    PrintEndl = 0x84,
    ReadInt = 0x85,
    ReadChar = 0x86,
};


enum class OperandKind : std::uint8_t {
    None,              // операндов нет
    ConstIndex,        // u32: индекс константы
    StringConstIndex,  // u32: индекс строковой константы (PRINT_STR)
    Imm64,             // i64: непосредственное значение
    GlobalIndex,       // u32: индекс глобальной переменной
    LocalIndex,        // u32: индекс локальной переменной или аргумента
    JumpTarget,        // u32: абсолютный PC в кодовом сегменте
    Call,              // u32 func_id + u16 argc
};

struct OpcodeInfo {
    Opcode code{};
    std::string_view name;
    OperandKind operands{};
    std::uint8_t operand_bytes{};
};

inline constexpr std::size_t OPCODE_COUNT = 47;

namespace opcodes_detail {

constexpr std::uint8_t expectedOperandBytes(OperandKind kind) {
    switch (kind) {
        case OperandKind::None: return 0;
        case OperandKind::ConstIndex: return 4;
        case OperandKind::StringConstIndex: return 4;
        case OperandKind::Imm64: return 8;
        case OperandKind::GlobalIndex: return 4;
        case OperandKind::LocalIndex: return 4;
        case OperandKind::JumpTarget: return 4;
        case OperandKind::Call: return 6;
    }
    throw "unknown OperandKind";
}

constexpr OpcodeInfo make(Opcode code, std::string_view name, OperandKind kind) {
    return OpcodeInfo{code, name, kind, expectedOperandBytes(kind)};
}

consteval std::array<OpcodeInfo, OPCODE_COUNT> buildTable() {
    using K = OperandKind;
    const std::array<OpcodeInfo, OPCODE_COUNT> table{{
        make(Opcode::Nop, "NOP", K::None),
        make(Opcode::Halt, "HALT", K::None),
        make(Opcode::PushConst, "PUSH_CONST", K::ConstIndex),
        make(Opcode::PushImm, "PUSH_IMM", K::Imm64),
        make(Opcode::Pop, "POP", K::None),
        make(Opcode::Dup, "DUP", K::None),
        make(Opcode::Swap, "SWAP", K::None),
        make(Opcode::LoadGlobal, "LOAD_GLOBAL", K::GlobalIndex),
        make(Opcode::StoreGlobal, "STORE_GLOBAL", K::GlobalIndex),
        make(Opcode::LoadLocal, "LOAD_LOCAL", K::LocalIndex),
        make(Opcode::StoreLocal, "STORE_LOCAL", K::LocalIndex),
        make(Opcode::Add, "ADD", K::None),
        make(Opcode::Sub, "SUB", K::None),
        make(Opcode::Mul, "MUL", K::None),
        make(Opcode::Div, "DIV", K::None),
        make(Opcode::Mod, "MOD", K::None),
        make(Opcode::Neg, "NEG", K::None),
        make(Opcode::And, "AND", K::None),
        make(Opcode::Or, "OR", K::None),
        make(Opcode::Xor, "XOR", K::None),
        make(Opcode::Not, "NOT", K::None),
        make(Opcode::CmpEq, "CMP_EQ", K::None),
        make(Opcode::CmpNe, "CMP_NE", K::None),
        make(Opcode::CmpLt, "CMP_LT", K::None),
        make(Opcode::CmpLe, "CMP_LE", K::None),
        make(Opcode::CmpGt, "CMP_GT", K::None),
        make(Opcode::CmpGe, "CMP_GE", K::None),
        make(Opcode::Jmp, "JMP", K::JumpTarget),
        make(Opcode::Jz, "JZ", K::JumpTarget),
        make(Opcode::Jnz, "JNZ", K::JumpTarget),
        make(Opcode::Call, "CALL", K::Call),
        make(Opcode::Ret, "RET", K::None),
        make(Opcode::Alloc, "ALLOC", K::None),
        make(Opcode::Free, "FREE", K::None),
        make(Opcode::NewArray, "NEW_ARRAY", K::None),
        make(Opcode::ArrayLen, "ARRAY_LEN", K::None),
        make(Opcode::LoadElem, "LOAD_ELEM", K::None),
        make(Opcode::StoreElem, "STORE_ELEM", K::None),
        make(Opcode::LoadAt, "LOAD_AT", K::None),
        make(Opcode::StoreAt, "STORE_AT", K::None),
        make(Opcode::PrintInt, "PRINT_INT", K::None),
        make(Opcode::PrintBool, "PRINT_BOOL", K::None),
        make(Opcode::PrintChar, "PRINT_CHAR", K::None),
        make(Opcode::PrintStr, "PRINT_STR", K::StringConstIndex),
        make(Opcode::PrintEndl, "PRINT_ENDL", K::None),
        make(Opcode::ReadInt, "READ_INT", K::None),
        make(Opcode::ReadChar, "READ_CHAR", K::None),
    }};

    // Таблица заполнена целиком, коды и имена не повторяются
    for (std::size_t i = 0; i < table.size(); ++i) {
        if (table[i].name.empty()) {
            throw "opcode table has an empty entry (wrong OPCODE_COUNT?)";
        }
        for (std::size_t j = i + 1; j < table.size(); ++j) {
            if (table[i].code == table[j].code) {
                throw "duplicate opcode value in the opcode table";
            }
            if (table[i].name == table[j].name) {
                throw "duplicate opcode name in the opcode table";
            }
        }
    }
    return table;
}

consteval std::array<std::uint8_t, 256> buildIndex() {
    std::array<std::uint8_t, 256> index{};
    const auto table = buildTable();
    for (std::size_t i = 0; i < table.size(); ++i) {
        index[static_cast<std::uint8_t>(table[i].code)] = static_cast<std::uint8_t>(i + 1);
    }
    return index;
}

} 

inline constexpr std::array<OpcodeInfo, OPCODE_COUNT> OPCODE_TABLE = opcodes_detail::buildTable();
inline constexpr std::array<std::uint8_t, 256> OPCODE_INDEX = opcodes_detail::buildIndex();


constexpr const OpcodeInfo* findOpcode(std::uint8_t raw) noexcept {
    const std::uint8_t slot = OPCODE_INDEX[raw];
    return slot == 0 ? nullptr : &OPCODE_TABLE[static_cast<std::size_t>(slot) - 1];
}


constexpr std::size_t instructionSize(const OpcodeInfo& info) noexcept {
    return 1 + static_cast<std::size_t>(info.operand_bytes);
}

#endif 
