#include "emit.hpp"

#include "byteio.hpp"
#include "limits.hpp"
#include "program_validation.hpp"

#include <array>
#include <fstream>
#include <utility>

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

CompileError emitError(std::string message) {
    return CompileError{ErrorCode::CompileType, std::move(message), {}, 0, 0, {}};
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
    if (bytecode::functionName(program.constants, program.functions[program.entry_func])
        != bytecode::ENTRY_NAME) {
        return std::unexpected(
            CompileError{ErrorCode::CompileBadMain, "entry function must be named main",
                         {}, 0, 0, {}});
    }
    if (auto checked = bytecode::validateCode(program, bytecode::Validation::Strict); !checked) {
        return std::unexpected(emitError("internal: " +
            std::string(kErrorName(checked.error().error.code)) + ": " +
            checked.error().error.message));
    }
    // Compute the exact serialized size before allocating the body.
    std::uint64_t file_size = HEADER_SIZE + std::uint64_t{program.code.size()} +
        std::uint64_t{program.globals_init.size()} * 8 +
        std::uint64_t{program.functions.size()} * FUNC_RECORD_SIZE;
    for (const auto& constant : program.constants) {
        if (const auto* str = std::get_if<std::string>(&constant)) {
            if (str->size() > MAX_STRING_CONST_SIZE) {
                return std::unexpected(emitError("string constant exceeds 1 MiB"));
            }
            file_size += 8 + str->size();
        } else {
            file_size += 12;
        }
        if (file_size > MAX_FILE_SIZE) {
            return std::unexpected(emitError("file exceeds 512 MiB"));
        }
    }
    if (file_size > MAX_FILE_SIZE) {
        return std::unexpected(emitError("file exceeds 512 MiB"));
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
    file.close();
    if (file.fail()) {
        return std::unexpected(CompileError{ErrorCode::Usage,
                                            "failed to close '" + out.string() + "'",
                                            out.string(), 0, 0, {}});
    }
    return {};
}

} // namespace eyevm::compiler
