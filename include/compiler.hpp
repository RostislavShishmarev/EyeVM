#pragma once

#include "errors.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace eyevm::compiler {

struct CompileError {
    ::ErrorCode code{::ErrorCode::Ok};
    std::string message;
    std::string file;
    std::uint32_t line{0};
    std::uint32_t column{0};
    std::string source_line;
    std::vector<CompileError> additional{};
};

struct CompileOptions {
    bool debug_info = true;
    bool keep_going = false;
};

std::string formatCompileError(const CompileError& e);

std::expected<void, CompileError> compileFile(const std::filesystem::path& src,
                                              const std::filesystem::path& out,
                                              const CompileOptions& opts = {});

} // namespace eyevm::compiler