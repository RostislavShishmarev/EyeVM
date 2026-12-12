// Драйвер compileFile: чтение исходника -> lexer -> parser -> sema -> codegen -> emit.
#include "compiler.hpp"

#include "codegen.hpp"
#include "emit.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "sema.hpp"

#include <fstream>
#include <array>
#include <new>
#include <utility>
#include <string>
#include <system_error>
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

std::unexpected<CompileError> collectedErrors(std::vector<CompileError>& errors,
                                              const std::string& text,
                                              const CompileOptions& opts) {
    for (auto& e : errors) {
        enrich(e, text, opts);
    }
    auto first = std::move(errors.front());
    if (opts.keep_going) {
        errors.erase(errors.begin());
        first.additional = std::move(errors);
    }
    return std::unexpected(std::move(first));
}

} // namespace

std::string formatCompileError(const CompileError& e) {
    if (e.out_of_memory) {
        return "eyecc: out of memory\n";
    }
    std::string out = "eyecc: " + std::string(kErrorName(e.code)) + " (" +
                      std::to_string(static_cast<std::uint32_t>(e.code)) + ")\n";
    out += "  at " + (e.file.empty() ? std::string("<input>") : e.file);
    if (e.line > 0 && e.column > 0) {
        out += ":" + std::to_string(e.line) + ":" + std::to_string(e.column);
    } else {
        out += " (source position unavailable)";
    }
    out += "\n";
    out += "  message: " + e.message + "\n";
    if (!e.source_line.empty()) {
        out += "  | " + e.source_line + "\n  | ";
        for (std::uint32_t i = 1; i < e.column; ++i) {
            out += i <= e.source_line.size() && e.source_line[i - 1] == '\t' ? '\t' : ' ';
        }
        out += "^\n";
    }
    for (const auto& extra : e.additional) {
        out += formatCompileError(extra);
    }
    return out;
}

std::expected<void, CompileError> compileFile(const std::filesystem::path& src,
                                              const std::filesystem::path& out,
                                              const CompileOptions& opts) try {
    std::ifstream in(src, std::ios::binary);
    if (!in.is_open()) {
        return std::unexpected(CompileError{ErrorCode::Usage,
                                            "cannot open source file '" + src.string() + "'",
                                            src.string(), 0, 0, {}});
    }
    std::string text;
    std::array<char, 8192> buffer{};
    while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()))) {
        text.append(buffer.data(), buffer.size());
    }
    if (in.bad() || !in.eof()) {
        return std::unexpected(CompileError{ErrorCode::Usage,
                                            "cannot read source file '" + src.string() + "'",
                                            src.string(), 0, 0, {}});
    }
    text.append(buffer.data(), static_cast<std::size_t>(in.gcount()));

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
        return collectedErrors(errors, text, opts);
    }

    Sema sema(*program, src.string(), opts.keep_going, errors);
    sema.run();
    if (!errors.empty()) {
        return collectedErrors(errors, text, opts);
    }

    Codegen codegen(*program, src.string());
    auto image = codegen.run();
    if (!image) {
        CompileError e = image.error();
        enrich(e, text, opts);
        return std::unexpected(e);
    }

    // Check file identity immediately before the emitter can truncate the output.
    // status follows symbolic links; equivalent also detects hard links.
    std::error_code ec;
    const auto output_status = std::filesystem::status(out, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) {
        return std::unexpected(CompileError{ErrorCode::Usage,
                                            "cannot inspect output file '" + out.string() + "'",
                                            out.string(), 0, 0, {}});
    }
    if (std::filesystem::exists(output_status)) {
        const bool same = std::filesystem::equivalent(src, out, ec);
        if (ec || same) {
            return std::unexpected(CompileError{ErrorCode::Usage,
                                                same ? "source and output refer to the same file"
                                                     : "cannot compare source and output files",
                                                out.string(), 0, 0, {}});
        }
    }
    auto written = writeEyeb(*image, out);
    if (!written) {
        auto e = std::move(written.error());
        if (e.file.empty()) {
            e.file = src.string();
        }
        enrich(e, text, opts);
        return std::unexpected(std::move(e));
    }
    return {};
} catch (const std::ios_base::failure&) {
    // Вложенный try сохраняет путь OOM даже при отказе создания диагностики.
    try {
        return std::unexpected(CompileError{ErrorCode::Usage,
                                            "source/output file I/O failure",
                                            src.string(), 0, 0, {}});
    } catch (const std::bad_alloc&) {
        CompileError error;
        error.code = ErrorCode::Usage;
        error.out_of_memory = true;
        return std::unexpected(std::move(error));
    }
} catch (const std::bad_alloc&) {
    CompileError error;
    error.code = ErrorCode::Usage;
    error.out_of_memory = true;
    return std::unexpected(std::move(error));
}

} // namespace eyevm::compiler
