#ifndef EYEVM_OPCODES_HPP
#define EYEVM_OPCODES_HPP

#include <array>
#include <cstdint>
#include <string_view>

enum class OperandEncoding : std::uint8_t { None, U32, I64, U32U16 };

struct OpcodeInfo {
    std::string_view mnemonic;
    OperandEncoding encoding{};
    std::uint8_t inputs{};
    std::uint8_t outputs{};
};

// CALL and RET check their frame-dependent stack effects in the VM.
#define EYEVM_OPCODE_LIST(X)                                                                                 \
    X(Nop, 0x00, "NOP", None, 0, 0)                                                                          \
    X(Halt, 0x01, "HALT", None, 0, 0)                                                                        \
    X(PushConst, 0x10, "PUSH_CONST", U32, 0, 1)                                                              \
    X(PushImm, 0x11, "PUSH_IMM", I64, 0, 1)                                                                  \
    X(Pop, 0x12, "POP", None, 1, 0)                                                                          \
    X(Dup, 0x13, "DUP", None, 1, 2)                                                                          \
    X(Swap, 0x14, "SWAP", None, 2, 2)                                                                        \
    X(LoadGlobal, 0x20, "LOAD_GLOBAL", U32, 0, 1)                                                            \
    X(StoreGlobal, 0x21, "STORE_GLOBAL", U32, 1, 0)                                                          \
    X(LoadLocal, 0x22, "LOAD_LOCAL", U32, 0, 1)                                                              \
    X(StoreLocal, 0x23, "STORE_LOCAL", U32, 1, 0)                                                            \
    X(Add, 0x30, "ADD", None, 2, 1)                                                                          \
    X(Sub, 0x31, "SUB", None, 2, 1)                                                                          \
    X(Mul, 0x32, "MUL", None, 2, 1)                                                                          \
    X(Div, 0x33, "DIV", None, 2, 1)                                                                          \
    X(Mod, 0x34, "MOD", None, 2, 1)                                                                          \
    X(Neg, 0x35, "NEG", None, 1, 1)                                                                          \
    X(And, 0x36, "AND", None, 2, 1)                                                                          \
    X(Or, 0x37, "OR", None, 2, 1)                                                                            \
    X(Xor, 0x38, "XOR", None, 2, 1)                                                                          \
    X(Not, 0x39, "NOT", None, 1, 1)                                                                          \
    X(CmpEq, 0x40, "CMP_EQ", None, 2, 1)                                                                     \
    X(CmpNe, 0x41, "CMP_NE", None, 2, 1)                                                                     \
    X(CmpLt, 0x42, "CMP_LT", None, 2, 1)                                                                     \
    X(CmpLe, 0x43, "CMP_LE", None, 2, 1)                                                                     \
    X(CmpGt, 0x44, "CMP_GT", None, 2, 1)                                                                     \
    X(CmpGe, 0x45, "CMP_GE", None, 2, 1)                                                                     \
    X(Jmp, 0x50, "JMP", U32, 0, 0)                                                                           \
    X(Jz, 0x51, "JZ", U32, 1, 0)                                                                             \
    X(Jnz, 0x52, "JNZ", U32, 1, 0)                                                                           \
    X(Call, 0x60, "CALL", U32U16, 0, 0)                                                                      \
    X(Ret, 0x61, "RET", None, 0, 0)                                                                          \
    X(Alloc, 0x70, "ALLOC", None, 1, 1)                                                                      \
    X(Free, 0x71, "FREE", None, 1, 0)                                                                        \
    X(NewArray, 0x72, "NEW_ARRAY", None, 1, 1)                                                               \
    X(ArrayLen, 0x73, "ARRAY_LEN", None, 1, 1)                                                               \
    X(LoadElem, 0x74, "LOAD_ELEM", None, 2, 1)                                                               \
    X(StoreElem, 0x75, "STORE_ELEM", None, 3, 0)                                                             \
    X(LoadAt, 0x76, "LOAD_AT", None, 2, 1)                                                                   \
    X(StoreAt, 0x77, "STORE_AT", None, 3, 0)                                                                 \
    X(PrintInt, 0x80, "PRINT_INT", None, 1, 0)                                                               \
    X(PrintBool, 0x81, "PRINT_BOOL", None, 1, 0)                                                             \
    X(PrintChar, 0x82, "PRINT_CHAR", None, 1, 0)                                                             \
    X(PrintStr, 0x83, "PRINT_STR", U32, 0, 0)                                                                \
    X(PrintEndl, 0x84, "PRINT_ENDL", None, 0, 0)                                                             \
    X(ReadInt, 0x85, "READ_INT", None, 0, 1)                                                                 \
    X(ReadChar, 0x86, "READ_CHAR", None, 0, 1)

enum class Opcode : std::uint8_t {
#define EYEVM_ENUM(name, code, mnemonic, encoding, inputs, outputs) name = code,
    EYEVM_OPCODE_LIST(EYEVM_ENUM)
#undef EYEVM_ENUM
};

consteval std::array<OpcodeInfo, 256> kBuildOpcodeTable()
{
    std::array<OpcodeInfo, 256> table{};
    const auto add = [&table](const Opcode opcode, const OpcodeInfo info) {
        auto& slot = table[static_cast<std::uint8_t>(opcode)];
        if (!slot.mnemonic.empty() || info.mnemonic.empty()) {
            throw "invalid opcode table entry";
        }
        slot = info;
    };
#define EYEVM_INFO(name, code, mnemonic, encoding, inputs, outputs)                                          \
    add(Opcode::name, {mnemonic, OperandEncoding::encoding, inputs, outputs});
    EYEVM_OPCODE_LIST(EYEVM_INFO)
#undef EYEVM_INFO
    return table;
}
#undef EYEVM_OPCODE_LIST

inline constexpr auto OPCODE_TABLE = kBuildOpcodeTable();
static_assert([]() consteval {
    std::uint32_t count{};
    for (const auto& entry : OPCODE_TABLE) {
        if (!entry.mnemonic.empty()) {
            ++count;
        }
    }
    return count == 47;
}());

#endif
