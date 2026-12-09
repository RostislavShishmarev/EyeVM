#include <cstdint>
#include <filesystem>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "errors.hpp"
#include "loader.hpp"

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

constexpr bool MAIN_RETURN_IS_EXIT_CODE = true;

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

int runCheck(const std::filesystem::path& file) {
    const auto program = loader::load(file);
    if (!program) {
        std::cerr << loader::formatLoadError(program.error());
        return CLI_EXIT_LOAD;
    }
    std::string_view entry_name = "<invalid>";
    if (program->entry_func < program->functions.size()) {
        const auto& entry = program->functions[program->entry_func];
        if (entry.name_const < program->constants.size()) {
            entry_name = constantStringOrFallback(program->constants[entry.name_const], "<invalid>");
        }
    }
    std::cout << "OK: " << file.string() << "\n"
              << "  format version: " << FORMAT_VERSION_MAJOR << "." << FORMAT_VERSION_MINOR << "\n"
              << "  entry function: " << entry_name << " (#"
              << program->entry_func << ")\n"
              << "  constants:      " << program->constants.size() << "\n"
              << "  globals:        " << program->globals_init.size() << "\n"
              << "  functions:      " << program->functions.size() << "\n"
              << "  code size:      " << program->code.size() << " bytes\n";
    return 0;
}

#ifdef EYEVM_HAS_VM
void printVmError(const ExitStatus& status, const ErrorState& err) {
    const ErrorCode effective_code = (status.code != ErrorCode::Ok) ? status.code : err.code;
    const auto code_num = static_cast<std::uint16_t>(effective_code);
    std::cerr << "EyeVM runtime error: " << kErrorName(effective_code) << " (" << code_num << ")\n";
    if (!err.message.empty()) {
        std::cerr << "  message: " << err.message << "\n";
    }
    if (!err.function.empty()) {
        std::cerr << "  function: " << err.function << " at pc=" << err.pc;
        if (err.line > 0) {
            std::cerr << " (line " << err.line << ")";
        }
        std::cerr << "\n";
    } else if (err.line > 0) {
        std::cerr << "  line: " << err.line << " (pc=" << err.pc << ")\n";
    }
}
#endif

int runProgram(const std::filesystem::path& file) {
    auto program = loader::load(file);
    if (!program) {
        std::cerr << loader::formatLoadError(program.error());
        return CLI_EXIT_LOAD;
    }

#ifdef EYEVM_HAS_VM
    EyeVM vm(std::move(*program));
    const ExitStatus status = vm.run();
    std::cout.flush();
    if (status.code != ErrorCode::Ok) {
        printVmError(status, vm.lastError());
        return CLI_EXIT_RUNTIME;
    }
    if (MAIN_RETURN_IS_EXIT_CODE) {
        const auto raw = static_cast<std::uint64_t>(status.result);
        return static_cast<int>(raw & 0xFFU);
    }
    return 0;
#else
    (void)program;
    std::cerr << "eyevm: this build has no interpreter (src/vm.cpp was not found at build time)\n";
    return CLI_EXIT_RUNTIME;
#endif
}

}  // namespace

int main(int argc, char** argv) {
    const std::span<char*> args(argv, static_cast<std::size_t>(argc));

    if (args.size() < 2) {
        return usageError("no command given");
    }

    const std::string_view command = args[1];
    if (command == "--help" || command == "-h") {
        printUsage(std::cout);
        return 0;
    }
    if (command == "--version") {
        std::cout << "eyevm " << EYEVM_VERSION << " (.eyeb format "
                  << FORMAT_VERSION_MAJOR << "." << FORMAT_VERSION_MINOR << ")\n";
        return 0;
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
}