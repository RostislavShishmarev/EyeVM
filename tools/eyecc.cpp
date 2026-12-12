// CLI eyecc (ТЗ 5б, 13г): коды возврата 0 / 1 / 3 / 4.
#include "compiler.hpp"
#include "eyecc_cli.hpp"
#include "cli_output.hpp"

#include <cstdio>
#include <filesystem>
#include <new>
#include <iostream>
#include <string_view>

namespace {

constexpr const char* EYECC_VERSION = "eyecc 1.0.0 (EyeVM compiler, .eyeb format 1.0)";

void printUsage(std::ostream& os) {
    os << "Usage: eyecc <source.eye> [-o <output.eyeb>] [--keep-going] [--no-debug]\n"
       << "       eyecc --version | --help\n"
       << "\n"
       << "Compiles an Eye source file (.eye/.eyl) into EyeVM bytecode (.eyeb).\n"
       << "  -o <file>    output file (default: source name with .eyeb extension)\n"
       << "  --keep-going report multiple errors instead of stopping at the first\n"
       << "  --no-debug   omit source excerpts from diagnostics\n";
}

} // namespace

int eyecc_cli::run(int argc, char** argv) try {
    eyevm::compiler::CompileOptions opts;
    std::filesystem::path src;
    std::filesystem::path out;
    bool have_src = false;
    bool have_out = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--help") {
            return cli_output::write("eyecc", printUsage);
        }
        if (arg == "--version") {
            return cli_output::write("eyecc", [](std::ostream& out) {
                out << EYECC_VERSION << "\n";
            });
        }
        if (arg == "--keep-going") {
            opts.keep_going = true;
            continue;
        }
        if (arg == "--no-debug") {
            opts.debug_info = false;
            continue;
        }
        if (arg == "-o") {
            if (i + 1 >= argc) {
                std::cerr << "eyecc: error: -o requires a file argument\n";
                printUsage(std::cerr);
                return 4;
            }
            out = argv[++i];
            have_out = true;
            continue;
        }
        if (!arg.empty() && arg.front() == '-') {
            std::cerr << "eyecc: error: unknown option '" << arg << "'\n";
            printUsage(std::cerr);
            return 4;
        }
        if (have_src) {
            std::cerr << "eyecc: error: multiple source files are not supported\n";
            return 4;
        }
        src = arg;
        have_src = true;
    }

    if (!have_src) {
        std::cerr << "eyecc: error: no source file given\n";
        printUsage(std::cerr);
        return 4;
    }
    if (!have_out) {
        out = src;
        out.replace_extension(".eyeb");
    }

    auto result = eyevm::compiler::compileFile(src, out, opts);
    if (!result) {
        const auto& err = result.error();
        if (err.out_of_memory) {
            std::fputs("eyecc: out of memory\n", stderr);
            return 1;
        }
        std::cerr << eyevm::compiler::formatCompileError(err);
        return err.code == ErrorCode::Usage ? 4 : 3;
    }
    return 0;
} catch (const std::bad_alloc&) {
    std::fputs("eyecc: out of memory\n", stderr);
    return 1;
} catch (const std::ios_base::failure&) {
    std::fputs("eyecc: I/O failure\n", stderr);
    return 4;
}

#ifndef EYECC_NO_CLI_ENTRY
int main(int argc, char** argv) {
    return eyecc_cli::run(argc, argv);
}
#endif
