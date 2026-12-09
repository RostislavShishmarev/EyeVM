#ifndef EYEVM_LOADER_HPP
#define EYEVM_LOADER_HPP

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "bytecode.hpp"
#include "errors.hpp"

struct LoadedProgram {
    std::vector<std::uint8_t> code;
    std::vector<Constant> constants;
    std::vector<FunctionMeta> functions;
    std::vector<std::int64_t> globals_init;
    std::uint32_t entry_func{};
};

struct LoadError {
    ErrorCode code{};
    std::string message;
    std::string context;
};

namespace loader {

std::expected<LoadedProgram, LoadError> load(const std::filesystem::path& file);

std::expected<LoadedProgram, LoadError> loadFromMemory(std::span<const std::byte> bytes);

std::string formatLoadError(const LoadError& error);

}  // namespace loader

#endif