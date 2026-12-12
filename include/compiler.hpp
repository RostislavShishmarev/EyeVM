#pragma once

#include "errors.hpp"

#include <expected>
#include <filesystem>
#include <string>

namespace eyevm::compiler {

struct CompileOptions {
    bool debug_info = true;
    bool keep_going = false;
};

std::string formatCompileError(const CompileError& e);

std::expected<void, CompileError> compileFile(const std::filesystem::path& src,
                                              const std::filesystem::path& out,
                                              const CompileOptions& opts = {});

} // namespace eyevm::compiler