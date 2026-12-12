#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "errors.hpp"
#include "loader.hpp"
#include "eyevm_cli.hpp"
#include "cli_output.hpp"

#ifdef EYEVM_HAS_VM
#include "vm.hpp"
#endif

#ifndef EYEVM_VERSION
#define EYEVM_VERSION "0.1.0"
#endif

namespace {

constexpr int CLI_EXIT_RUNTIME = 1;
constexpr int CLI_EXIT_LOAD = 2;
constexpr int CLI_EXIT_USAGE = 4;

constexpr std::uint16_t FORMAT_VERSION_MAJOR = 1;
constexpr std::uint16_t FORMAT_VERSION_MINOR = 0;

std::string_view constantStringOrFallback(const Constant& c, std::string_view fallback) noexcept {
    if (const auto* s = std::get_if<std::string>(&c)) {
        return *s;
    }
    return fallback;
}

void printUsage(std::ostream& out) {
    out << "Usage:\n"
           "  eyevm run   <program.eyeb>   load and run a program\n"
           "  eyevm check <program.eyeb>   only check that the file loads\n"
           "  eyevm --version              print the version\n"
           "  eyevm --help                 print this help\n"
           "\n"
           "Exit codes: 0 success (or the value returned by main), 1 runtime error,\n"
           "            2 load error, 4 usage error.\n";
}

int usageError(const std::string& message) {
    const auto code_num = static_cast<std::uint16_t>(ErrorCode::Usage);
    std::cerr << "EyeVM usage error: " << kErrorName(ErrorCode::Usage) << " ("
              << code_num << ")\n"
              << "  message: " << message << "\n"
              << "Try 'eyevm --help'.\n";
    return CLI_EXIT_USAGE;
}

int reportLoadError(const LoadError& error) {
    if (error.out_of_memory) {
        std::fputs(loader::LOAD_OUT_OF_MEMORY_MESSAGE.data(), stderr);
        return CLI_EXIT_RUNTIME;
    }
    std::cerr << loader::formatLoadError(error);
    return CLI_EXIT_LOAD;
}

#ifdef EYEVM_HAS_VM
void reportRuntimeSummary(const ErrorCode code, const char* message) {
    const auto name = kErrorName(code);
    std::fprintf(stderr, "EyeVM runtime error: %.*s (%u)\n  message: %s\n",
                 static_cast<int>(name.size()), name.data(), static_cast<unsigned>(code), message);
}

void reportRuntimeError(const ErrorState& error) {
    try {
        const auto text = formatError(error);
        std::fwrite(text.data(), 1, text.size(), stderr);
        std::fputc('\n', stderr);
    } catch (const std::bad_alloc&) {
        reportRuntimeSummary(error.code, "not enough memory for detailed diagnostics");
    }
}
#endif

int runCheck(const std::filesystem::path& file) {
    const auto program = loader::load(file);
    if (!program) {
        return reportLoadError(program.error());
    }
    std::string_view entry_name = "<invalid>";
    if (program->entry_func < program->functions.size()) {
        const auto& entry = program->functions[program->entry_func];
        if (entry.name_const < program->constants.size()) {
            entry_name = constantStringOrFallback(program->constants[entry.name_const], "<invalid>");
        }
    }
    return cli_output::write("eyevm", [&](std::ostream& out) {
        out << "OK: " << file.string() << "\n"
              << "  format version: " << FORMAT_VERSION_MAJOR << "." << FORMAT_VERSION_MINOR << "\n"
              << "  entry function: " << entry_name << " (#"
              << program->entry_func << ")\n"
              << "  constants:      " << program->constants.size() << "\n"
              << "  globals:        " << program->globals_init.size() << "\n"
              << "  functions:      " << program->functions.size() << "\n"
              << "  code size:      " << program->code.size() << " bytes\n";
    });
}

int runProgram(const std::filesystem::path& file) {
    auto program = loader::load(file);
    if (!program) {
        return reportLoadError(program.error());
    }

#ifdef EYEVM_HAS_VM
    IoContext io;
    EyeVM vm(std::move(*program), io);
    const ExitStatus status = vm.run();
    const auto flushed = io.flush();
    if (status.code != ErrorCode::Ok) {
        reportRuntimeError(vm.lastError());
        return CLI_EXIT_RUNTIME;
    }
    if (!flushed) {
        reportRuntimeSummary(flushed.error().code, flushed.error().message.data());
        return CLI_EXIT_RUNTIME;
    }
    const auto raw = static_cast<std::uint64_t>(status.result);
    return static_cast<int>(raw & 0xFFU);
#else
    (void)program;
    std::cerr << "eyevm: this build has no interpreter\n";
    return CLI_EXIT_RUNTIME;
#endif
}

}  // namespace

int eyevm_cli::run(int argc, char** argv) try {
    const std::span<char*> args(argv, static_cast<std::size_t>(argc));

    if (args.size() < 2) {
        return usageError("no command given");
    }

    const std::string_view command = args[1];
    if (command == "--help" || command == "-h") {
        return cli_output::write("eyevm", printUsage);
    }
    if (command == "--version") {
        return cli_output::write("eyevm", [](std::ostream& out) {
            out << "eyevm " << EYEVM_VERSION << " (.eyeb format "
                << FORMAT_VERSION_MAJOR << "." << FORMAT_VERSION_MINOR << ")\n";
        });
    }
    if (command == "run" || command == "check") {
        if (args.size() < 3) {
            return usageError("command '" + std::string(command) + "' needs a file argument");
        }
        if (args.size() > 3) {
            return usageError("too many arguments for '" + std::string(command) + "'");
        }
        const std::filesystem::path file = args[2];
        return command == "run" ? runProgram(file) : runCheck(file);
    }
    return usageError("unknown command '" + std::string(command) + "'");
} catch (const std::bad_alloc&) {
    std::fputs("EyeVM: not enough memory to complete the command\n", stderr);
    return CLI_EXIT_RUNTIME;
}

#ifndef EYEVM_NO_CLI_ENTRY
int main(int argc, char** argv) {
    return eyevm_cli::run(argc, argv);
}
#endif
