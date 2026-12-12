
#ifndef EYEVM_COMPILER_EMIT_HPP
#define EYEVM_COMPILER_EMIT_HPP

#include "bytecode.hpp"
#include "compiler.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <vector>

namespace eyevm::compiler {

// CRC-32 (IEEE 802.3), как zlib; обязана совпадать с crc32 из src/loader.cpp.
std::uint32_t crc32(std::span<const std::uint8_t> data);

std::expected<std::vector<std::uint8_t>, CompileError>
serializeEyeb(const LoadedProgram& program);

std::expected<void, CompileError>
writeEyeb(const LoadedProgram& program, const std::filesystem::path& out);

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_EMIT_HPP
