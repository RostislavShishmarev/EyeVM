#include "emit.hpp"

#include "byteio.hpp"
#include "limits.hpp"
#include "opcodes.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <fstream>
#include <numeric>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace eyevm::compiler {
namespace {

consteval std::array<std::uint32_t, 256> makeCrcTable() {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1u) != 0 ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        table[i] = c;
    }
    return table;
}

inline constexpr auto CRC_TABLE = makeCrcTable();

constexpr bool isKnownOpcode(std::uint8_t byte) noexcept {
    return !OPCODE_TABLE[byte].mnemonic.empty();
}

constexpr std::size_t operandSize(OperandEncoding enc) noexcept {
    switch (enc) {
        case OperandEncoding::None:   return 0;
        case OperandEncoding::U32:    return 4;
        case OperandEncoding::I64:    return 8;
        case OperandEncoding::U32U16: return 6;
    }
    return 0;
}

constexpr std::size_t instructionSize(Opcode op) noexcept {
    return 1 + operandSize(OPCODE_TABLE[static_cast<std::uint8_t>(op)].encoding);
}

CompileError emitError(std::string message) {
    return CompileError{ErrorCode::CompileType, std::move(message), {}, 0, 0, {}};
}

// Самопроверка структуры кода перед записью (спека 2.6).
std::expected<void, CompileError> verifyStructure(const LoadedProgram& program) {
    if (program.functions.empty()) {
        return std::unexpected(emitError("internal: no functions"));
    }
    std::vector<std::size_t> order(program.functions.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return program.functions[a].entry_pc < program.functions[b].entry_pc;
    });
    if (program.functions[order.front()].entry_pc != 0) {
        return std::unexpected(emitError("internal: code must start at pc 0"));
    }
    const std::span<const std::uint8_t> code(program.code);
    for (std::size_t i = 0; i < order.size(); ++i) {
        const std::uint32_t begin = program.functions[order[i]].entry_pc;
        const std::uint32_t end = (i + 1 < order.size())
                                      ? program.functions[order[i + 1]].entry_pc
                                      : static_cast<std::uint32_t>(program.code.size());
        if (begin >= end) {
            return std::unexpected(emitError("internal: empty or overlapping function body"));
        }
        std::set<std::uint32_t> starts;
        std::vector<std::uint32_t> jumps;
        Opcode last = Opcode::Nop;
        std::uint32_t pc = begin;
        while (pc < end) {
            starts.insert(pc);
            const std::uint8_t byte = program.code[pc];
            if (!isKnownOpcode(byte)) {
                return std::unexpected(emitError("internal: unknown opcode emitted"));
            }
            const auto opcode = static_cast<Opcode>(byte);
            const std::size_t size = instructionSize(opcode);
            if (static_cast<std::size_t>(end - pc) < size) {
                return std::unexpected(emitError("internal: instruction crosses function end"));
            }
            if (opcode == Opcode::Jmp || opcode == Opcode::Jz || opcode == Opcode::Jnz) {
                jumps.push_back(readLeU32(code.subspan(pc + 1, 4)));
            } else if (opcode == Opcode::Call) {
                if (readLeU32(code.subspan(pc + 1, 4)) >= program.functions.size()) {
                    return std::unexpected(emitError("internal: bad CALL target"));
                }
            } else if (opcode == Opcode::LoadGlobal || opcode == Opcode::StoreGlobal) {
                if (readLeU32(code.subspan(pc + 1, 4)) >= program.globals_init.size()) {
                    return std::unexpected(emitError("internal: bad global index"));
                }
            }
            last = opcode;
            pc += static_cast<std::uint32_t>(size);
        }
        if (last != Opcode::Ret && last != Opcode::Halt && last != Opcode::Jmp) {
            return std::unexpected(emitError("internal: function must end with RET/HALT/JMP"));
        }
        for (const std::uint32_t target : jumps) {
            if (target < begin || target >= end || starts.count(target) == 0) {
                return std::unexpected(emitError("internal: jump outside function body"));
            }
        }
    }
    return {};
}

} // namespace

std::uint32_t crc32(std::span<const std::uint8_t> data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const std::uint8_t byte : data) {
        crc = CRC_TABLE[(crc ^ byte) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

std::expected<std::vector<std::uint8_t>, CompileError>
serializeEyeb(const LoadedProgram& program) {
    if (program.constants.size() > MAX_CONST_COUNT) {
        return std::unexpected(emitError("too many constants"));
    }
    if (program.code.size() > MAX_CODE_SIZE) {
        return std::unexpected(emitError("code segment too large"));
    }
    if (program.functions.size() > MAX_FUNC_COUNT) {
        return std::unexpected(emitError("too many functions"));
    }
    if (program.globals_init.size() > MAX_GLOBAL_COUNT) {
        return std::unexpected(emitError("too many globals"));
    }
    if (program.functions.empty() || program.entry_func >= program.functions.size()) {
        return std::unexpected(
            CompileError{ErrorCode::CompileBadMain, "invalid entry point", {}, 0, 0, {}});
    }
    if (program.functions[program.entry_func].argc != 0) {
        return std::unexpected(
            CompileError{ErrorCode::CompileBadMain, "entry function must take no arguments",
                         {}, 0, 0, {}});
    }
    for (const auto& f : program.functions) {
        if (f.entry_pc >= program.code.size() || f.argc > MAX_ARGC || f.nlocals > MAX_LOCALS) {
            return std::unexpected(emitError("internal: bad function metadata"));
        }
        if (f.name_const >= program.constants.size() ||
            !std::holds_alternative<std::string>(program.constants[f.name_const])) {
            return std::unexpected(emitError("internal: bad function name constant"));
        }
    }
    if (auto checked = verifyStructure(program); !checked) {
        return std::unexpected(checked.error());
    }

    std::vector<std::uint8_t> body;
    for (const auto& c : program.constants) {
        if (const auto* v = std::get_if<std::int64_t>(&c)) {
            body.push_back(CONST_TAG_INT);
            body.push_back(0);
            body.push_back(0);
            body.push_back(0);
            appendI64(body, *v);
        } else {
            const auto& s = std::get<std::string>(c);
            if (s.size() > MAX_STRING_CONST_SIZE) {
                return std::unexpected(emitError("string constant exceeds 1 MiB"));
            }
            body.push_back(CONST_TAG_STRING);
            body.push_back(0);
            body.push_back(0);
            body.push_back(0);
            appendU32(body, static_cast<std::uint32_t>(s.size()));
            body.insert(body.end(), s.begin(), s.end());
        }
    }
    for (const std::int64_t g : program.globals_init) {
        appendI64(body, g);
    }
    for (const auto& f : program.functions) {
        appendU32(body, f.entry_pc);
        appendU16(body, f.argc);
        appendU16(body, f.nlocals);
        appendU32(body, f.name_const);
    }
    body.insert(body.end(), program.code.begin(), program.code.end());

    const std::uint32_t checksum = crc32(body);

    std::vector<std::uint8_t> out;
    out.reserve(HEADER_SIZE + body.size());
    out.push_back('E');
    out.push_back('Y');
    out.push_back('E');
    out.push_back('B');
    appendU16(out, FORMAT_VERSION_MAJOR);
    appendU16(out, FORMAT_VERSION_MINOR);
    appendU32(out, program.entry_func);
    appendU32(out, static_cast<std::uint32_t>(program.constants.size()));
    appendU32(out, static_cast<std::uint32_t>(program.globals_init.size()));
    appendU32(out, static_cast<std::uint32_t>(program.functions.size()));
    appendU32(out, static_cast<std::uint32_t>(program.code.size()));
    appendU32(out, checksum);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::expected<void, CompileError>
writeEyeb(const LoadedProgram& program, const std::filesystem::path& out) {
    auto bytes = serializeEyeb(program);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    std::ofstream file(out, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        return std::unexpected(CompileError{ErrorCode::Usage,
                                            "cannot open output file '" + out.string() + "'",
                                            out.string(), 0, 0, {}});
    }
    file.write(reinterpret_cast<const char*>(bytes->data()),
               static_cast<std::streamsize>(bytes->size()));
    file.flush();
    if (!file.good()) {
        return std::unexpected(CompileError{ErrorCode::Usage,
                                            "failed to write '" + out.string() + "'",
                                            out.string(), 0, 0, {}});
    }
    return {};
}

} // namespace eyevm::compiler