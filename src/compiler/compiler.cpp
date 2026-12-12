// Драйвер compileFile: чтение исходника -> lexer -> parser -> sema -> codegen -> emit.
#include "compiler.hpp"

#include "codegen.hpp"
#include "emit.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "sema.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace eyevm::compiler {
namespace {

std::string extractLine(const std::string& text, std::uint32_t line) {
    if (line == 0) {
        return {};
    }
    std::uint32_t current = 1;
    std::size_t start = 0;
    while (current < line && start < text.size()) {
        const std::size_t nl = text.find('\n', start);
        if (nl == std::string::npos) {
            return {};
        }
        start = nl + 1;
        ++current;
    }
    const std::size_t end = text.find('\n', start);
    std::string result = text.substr(start, end == std::string::npos ? end : end - start);
    if (!result.empty() && result.back() == '\r') {
        result.pop_back();
    }
    return result;
}

void enrich(CompileError& e, const std::string& text, const CompileOptions& opts) {
    if (opts.debug_info && e.line > 0 && e.source_line.empty()) {
        e.source_line = extractLine(text, e.line);
    }
}

} // namespace

std::string formatCompileError(const CompileError& e) {
    std::string out = "eyecc: " + std::string(kErrorName(e.code)) + " (" +
                      std::to_string(static_cast<std::uint32_t>(e.code)) + ")\n";
    out += "  at " + (e.file.empty() ? std::string("<input>") : e.file) + ":" +
           std::to_string(e.line) + ":" + std::to_string(e.column) + "\n";
    out += "  message: " + e.message + "\n";
    if (!e.source_line.empty()) {
        out += "  | " + e.source_line + "\n  | ";
        for (std::uint32_t i = 1; i < e.column; ++i) {
            out += ' ';
        }
        out += "^\n";
    }
    return out;
}

std::expected<void, CompileError> compileFile(const std::filesystem::path& src,
                                              const std::filesystem::path& out,
                                              const CompileOptions& opts) {
    std::ifstream in(src, std::ios::binary);
    if (!in.is_open()) {
        return std::unexpected(CompileError{ErrorCode::Usage,
                                            "cannot open source file '" + src.string() + "'",
                                            src.string(), 0, 0, {}});
    }
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};

    Lexer lexer(text, src.string());
    auto tokens = lexer.tokenize();
    if (!tokens) {
        CompileError e = tokens.error();
        enrich(e, text, opts);
        return std::unexpected(e);
    }

    std::vector<CompileError> errors;
    Parser parser(std::move(*tokens), src.string(), opts.keep_going, errors);
    auto program = parser.parseProgram();
    if (!errors.empty()) {
        for (auto& e : errors) {
            enrich(e, text, opts);
        }
        if (opts.keep_going) {
            // Контракт: при keep_going все диагностики печатаются здесь (stderr).
            for (const auto& e : errors) {
                std::cerr << formatCompileError(e);
            }
        }
        return std::unexpected(errors.front());
    }

    Sema sema(*program, src.string(), opts.keep_going, errors);
    sema.run();
    if (!errors.empty()) {
        for (auto& e : errors) {
            enrich(e, text, opts);
        }
        if (opts.keep_going) {
            for (const auto& e : errors) {
                std::cerr << formatCompileError(e);
            }
        }
        return std::unexpected(errors.front());
    }

    Codegen codegen(*program);
    auto image = codegen.run();
    if (!image) {
        CompileError e = image.error();
        enrich(e, text, opts);
        return std::unexpected(e);
    }

    auto written = writeEyeb(*image, out);
    if (!written) {
        return std::unexpected(written.error());
    }
    return {};
}

} // namespace eyevm::compiler
