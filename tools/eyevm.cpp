// CLI-утилита eyevm (ТЗ, разд. 56 и 13г).
//
//   eyevm run   program.eyeb   загрузить и выполнить программу
//   eyevm check program.eyeb   только проверить, что файл загружается
//   eyevm --version | --help
//
// Коды возврата процесса: 0 успех, 1 ошибка исполнения, 2 ошибка загрузки,
// 3 ошибка компиляции (для eyecc), 4 неверное использование CLI.

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "bytecode.hpp"
#include "errors.hpp"
#include "loader.hpp"
#include "opcodes.hpp"

#ifdef EYEVM_HAS_VM
#include "vm.hpp" // EyeVM, ExitStatus (ответственный: интерпретатор)
#endif

#ifndef EYEVM_VERSION
#define EYEVM_VERSION "0.1.0"
#endif

namespace {

constexpr int CLI_EXIT_RUNTIME = 1;
constexpr int CLI_EXIT_LOAD = 2;
constexpr int CLI_EXIT_USAGE = 4;

constexpr std::uint16_t EYEVM_FORMAT_VERSION_MAJOR = 1;
constexpr std::uint16_t EYEVM_FORMAT_VERSION_MINOR = 0;

// ОТКРЫТЫЙ ВОПРОС к ТЗ: в 17д сказано, что значение, возвращённое main, становится
// кодом завершения, а в 13г код 0 = "успех". Пока выбран вариант 17д.
// Чтобы всегда возвращать 0 при успешном завершении, поставьте false.
constexpr bool MAIN_RETURN_IS_EXIT_CODE = true;

std::string_view constantAsStringView(const Constant& c) noexcept {
    return c.asStringView();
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
    std::cerr << "EyeVM usage error: " << errorName(ErrorCode::Usage) << " ("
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
    const auto& entry = program->functions[program->entry_func];
    std::string_view entry_name = "<invalid>";
    if (entry.name_const < program->constants.size()) {
        entry_name = constantAsStringView(program->constants[entry.name_const]);
    }
    std::cout << "OK: " << file.string() << "\n"
              << "  format version: " << EYEVM_FORMAT_VERSION_MAJOR << "." << EYEVM_FORMAT_VERSION_MINOR
              << "\n"
              << "  entry function: " << entry_name << " (#"
              << program->entry_func << ")\n"
              << "  constants:      " << program->constants.size() << "\n"
              << "  globals:        " << program->globals_init.size() << "\n"
              << "  functions:      " << program->functions.size() << "\n"
              << "  code size:      " << program->code.size() << " bytes\n";
    return 0;
}

int runProgram(const std::filesystem::path& file) {
    auto program = loader::load(file);
    if (!program) {
        std::cerr << loader::formatLoadError(program.error());
        return CLI_EXIT_LOAD;
    }

#ifdef EYEVM_HAS_VM
    // Контракт с интерпретатором (согласовать с его автором, см. docs/SPECIFICATION.md, п. 6.3):
    // ExitStatus::ok   - программа дошла до HALT/RET из main без ошибки
    // ExitStatus::code - значение, возвращённое main (std::int64_t)
    // ExitStatus::error - ErrorState с диагностикой, если ok == false
    EyeVM vm(std::move(*program));
    const ExitStatus status = vm.run();
    std::cout.flush();
    if (!status.ok) {
        std::cerr << formatError(status.error);
        return CLI_EXIT_RUNTIME;
    }
    if (MAIN_RETURN_IS_EXIT_CODE) {
        return static_cast<int>(status.code & 0xFF);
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
        std::cout << "eyevm " << EYEVM_VERSION << " (.eyeb format " << EYEVM_FORMAT_VERSION_MAJOR << "."
                  << EYEVM_FORMAT_VERSION_MINOR << ")\n";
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