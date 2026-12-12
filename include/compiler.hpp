// Публичный интерфейс компилятора Eye (ТЗ 5в).
#ifndef EYEVM_COMPILER_HPP
#define EYEVM_COMPILER_HPP

#include "errors.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace eyevm::compiler {

struct CompileOptions {
    bool debug_info{true};
    bool keep_going{false};
};

struct CompileError {
    ErrorCode code{ErrorCode::Ok};
    std::string message;
    std::string file;
    std::uint32_t line{};
    std::uint32_t column{};
    std::string source_line; // фрагмент исходника (при debug_info)
    std::vector<CompileError> additional{}; // остальные диагностики в порядке обнаружения
    bool out_of_memory{false}; // резервная диагностика без выделения памяти
};

// Сигнатура — точно по ТЗ 5в (camelCase сохранён для совместимости интерфейса).
std::expected<void, CompileError> compileFile(const std::filesystem::path& src,
                                              const std::filesystem::path& out,
                                              const CompileOptions& opts);

std::string formatCompileError(const CompileError& e);

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_HPP