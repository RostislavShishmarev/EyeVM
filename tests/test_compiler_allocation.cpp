#include "allocation_fault.hpp"
#include "check.hpp"
#include "compiler.hpp"
#include "eyecc_cli.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
using namespace eyevm::compiler;

void exercise(const std::filesystem::path& src, const std::filesystem::path& out,
              bool valid) {
    const CompileOptions opts{true, true};
    for (int budget = 0; budget < 4096; ++budget) {
        std::expected<void, CompileError> result;
        {
            AllocationFailure fail(budget);
            result = compileFile(src, out, opts);
        }
        if (result) {
            CHECK(valid);
            CHECK(budget > 0);
            std::cout << "success after " << budget << " allocations\n";
            return;
        }
        if (!result.error().out_of_memory) {
            CHECK(!valid);
            CHECK(result.error().code == ErrorCode::CompileType);
            CHECK(result.error().additional.size() >= 2);
            std::cout << "diagnostics after " << budget << " allocations\n";
            return;
        }
        CHECK(result.error().code == ErrorCode::Usage);
        CHECK(result.error().message.empty());
    }
    CHECK(false);
}
// Run the production CLI under the same allocation fault injector. This covers
// both the outer CLI catch and the out_of_memory result from compileFile.
void exerciseCli(const std::filesystem::path& src, const std::filesystem::path& out) {
    auto source = src.string();
    auto output = out.string();
    char executable[] = "eyecc";
    char option[] = "-o";
    char* args[] = {executable, source.data(), option, output.data()};
    for (int budget = 0; budget < 4096; ++budget) {
        int status;
        {
            AllocationFailure fail(budget);
            status = eyecc_cli::run(4, args);
        }
        if (status == 0) {
            CHECK(budget > 1);
            std::cout << "CLI success after " << budget << " allocations\n";
            return;
        }
        CHECK(status == 1);
    }
    CHECK(false);
}
} // namespace

int main() {
    const auto src = std::filesystem::current_path() / "allocation_compiler.eye";
    const auto out = std::filesystem::current_path() / "allocation_compiler.eyeb";
    {
        std::ofstream file(src);
        file << "func main(): int { int a = 1; print(a); return 0; }";
    }
    exercise(src, out, true);
    exerciseCli(src, out);
    {
        std::ofstream file(src);
        file << "func main(): int { int a = true; int b = false; return z; }";
    }
    exercise(src, out, false);
    std::filesystem::remove(src);
    std::filesystem::remove(out);
}
