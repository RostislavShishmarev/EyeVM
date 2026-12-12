#ifndef EYEVM_LOADER_HPP
#define EYEVM_LOADER_HPP

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "bytecode.hpp"
#include "errors.hpp"

struct LoadError {
    ErrorCode code{};
    std::string message;
    std::string context;
    // Checked before code: host OOM is independent of the .eyeb error codes.
    bool out_of_memory{};
};

namespace loader {

inline constexpr std::string_view LOAD_OUT_OF_MEMORY_MESSAGE = "EyeVM: not enough memory to load the program\n";

std::expected<LoadedProgram, LoadError> load(const std::filesystem::path& file);

std::expected<LoadedProgram, LoadError> loadFromMemory(std::span<const std::byte> bytes);

std::string formatLoadError(const LoadError& error);

}  // namespace loader

#endif
