#include "bytecode_builder.hpp"
#include "vm.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <utility>

namespace {

using Clock = std::chrono::steady_clock;
constexpr std::size_t REPEATS = 7;

enum class Work { Loop, Arithmetic, Bits, Compare, Locals, Call, Recursion, Heap, Array, Object };

struct Program {
    LoadedProgram program;
    std::uint64_t instructions;
    std::int64_t result;
};

void kStore(BytecodeBuilder& builder, const std::int64_t offset, const bool array)
{
    builder.kOp(Opcode::LoadLocal, 2);
    builder.kImm(offset);
    builder.kOp(Opcode::LoadLocal, 1);
    builder.kOp(array ? Opcode::StoreElem : Opcode::StoreAt);
}

void kLoadIncrement(BytecodeBuilder& builder, const std::int64_t offset, const bool array)
{
    builder.kOp(Opcode::LoadLocal, 2);
    builder.kImm(offset);
    builder.kOp(array ? Opcode::LoadElem : Opcode::LoadAt);
    builder.kImm(1);
    builder.kOp(Opcode::Add);
    builder.kOp(Opcode::StoreLocal, 1);
}

Program kProgram(const Work work)
{
    constexpr auto BIT_MASK = std::uint64_t{0x5ff15a5aa7fe1000};
    const std::uint64_t iterations =
        work == Work::Recursion
            ? 1500
            : (work == Work::Array || work == Work::Object || work == Work::Heap ? 12000 : 30000);
    BytecodeBuilder builder;
    builder.kFunction("main", 0, 3);
    builder.kImm(static_cast<std::int64_t>(iterations));
    builder.kOp(Opcode::StoreLocal, 0);
    builder.kImm(7);
    builder.kOp(Opcode::StoreLocal, 1);

    const auto loop = builder.kPc();
    std::uint64_t body{};
    std::uint64_t checksum = 7;
    switch (work) {
    case Work::Loop: checksum = 0; break;
    case Work::Arithmetic:
        builder.kOp(Opcode::LoadLocal, 1);
        builder.kImm(3);
        builder.kOp(Opcode::Add);
        builder.kImm(5);
        builder.kOp(Opcode::Mul);
        builder.kOp(Opcode::StoreLocal, 1);
        body = 6;
        for (std::uint64_t i = 0; i < iterations; ++i) {
            checksum = (checksum + 3) * 5;
        }
        break;
    case Work::Bits:
        builder.kOp(Opcode::LoadLocal, 1);
        builder.kImm(std::bit_cast<std::int64_t>(BIT_MASK));
        builder.kOp(Opcode::Xor);
        builder.kImm(0xff);
        builder.kOp(Opcode::Or);
        builder.kImm(0x7fff'ffff);
        builder.kOp(Opcode::And);
        builder.kOp(Opcode::Not);
        builder.kOp(Opcode::StoreLocal, 1);
        body = 9;
        for (std::uint64_t i = 0; i < iterations; ++i) {
            checksum = ~(((checksum ^ BIT_MASK) | 0xff) & 0x7fff'ffff);
        }
        break;
    case Work::Compare:
        builder.kOp(Opcode::LoadLocal, 1);
        builder.kImm(25);
        builder.kOp(Opcode::CmpLt);
        builder.kOp(Opcode::LoadLocal, 1);
        builder.kOp(Opcode::Add);
        builder.kOp(Opcode::StoreLocal, 1);
        body = 6;
        checksum = 25;
        break;
    case Work::Locals:
        builder.kOp(Opcode::LoadLocal, 1);
        builder.kOp(Opcode::StoreLocal, 2);
        builder.kOp(Opcode::LoadLocal, 2);
        builder.kOp(Opcode::StoreLocal, 1);
        body = 4;
        break;
    case Work::Call:
        builder.kOp(Opcode::LoadLocal, 1);
        builder.kOp(Opcode::Call, 1, 1);
        builder.kOp(Opcode::StoreLocal, 1);
        body = 3 + 4; // Caller plus child.
        checksum += iterations;
        break;
    case Work::Recursion:
        builder.kImm(10);
        builder.kOp(Opcode::Call, 1, 1);
        builder.kOp(Opcode::StoreLocal, 1);
        body = 3 + 9 * (4 + 7) + 6;
        checksum = 3'628'800;
        break;
    case Work::Heap:
        builder.kImm(24);
        builder.kOp(Opcode::Alloc);
        builder.kOp(Opcode::Free);
        body = 3;
        break;
    case Work::Array:
    case Work::Object: {
        const bool array = work == Work::Array;
        const auto offset = array ? 3 : 2;
        builder.kImm(array ? 8 : 3);
        builder.kOp(array ? Opcode::NewArray : Opcode::Alloc);
        builder.kOp(Opcode::StoreLocal, 2);
        if (!array) {
            builder.kOp(Opcode::LoadLocal, 2);
            builder.kImm(0);
            builder.kImm(17);
            builder.kOp(Opcode::StoreAt); // type_id
            body += 4;
        }
        kStore(builder, offset, array);
        kLoadIncrement(builder, offset, array);
        builder.kOp(Opcode::LoadLocal, 2);
        builder.kOp(Opcode::Free);
        body += 3 + 4 + 6 + 2;
        checksum += iterations;
        break;
    }
    }

    builder.kOp(Opcode::LoadLocal, 0);
    builder.kImm(1);
    builder.kOp(Opcode::Sub);
    builder.kOp(Opcode::Dup);
    builder.kOp(Opcode::StoreLocal, 0);
    builder.kOp(Opcode::Jnz, loop);
    builder.kOp(Opcode::LoadLocal, work == Work::Loop ? 0 : 1);
    builder.kOp(Opcode::Ret);

    if (work == Work::Call) {
        builder.kFunction("add_one", 1);
        builder.kOp(Opcode::LoadLocal, 0);
        builder.kImm(1);
        builder.kOp(Opcode::Add);
        builder.kOp(Opcode::Ret);
    }
    if (work == Work::Recursion) {
        builder.kFunction("factorial", 1);
        builder.kOp(Opcode::LoadLocal, 0);
        builder.kImm(1);
        builder.kOp(Opcode::CmpGt);
        const auto branch = builder.kPc();
        builder.kOp(Opcode::Jnz, 0);
        builder.kImm(1);
        builder.kOp(Opcode::Ret);
        builder.kPatch(branch, builder.kPc());
        builder.kOp(Opcode::LoadLocal, 0);
        builder.kOp(Opcode::Dup);
        builder.kImm(1);
        builder.kOp(Opcode::Sub);
        builder.kOp(Opcode::Call, 1, 1);
        builder.kOp(Opcode::Mul);
        builder.kOp(Opcode::Ret);
    }
    return {std::move(builder.program), 4 + iterations * (body + 6) + 2,
            std::bit_cast<std::int64_t>(checksum)};
}

std::uint64_t kRun(const Program& workload, const VmLimits limits)
{
    EyeVM vm(workload.program, limits);
    const auto start = Clock::now();
    const auto result = vm.run();
    const auto elapsed = Clock::now() - start;
    if (result.code != ErrorCode::Ok || result.result != workload.result || vm.stackView().size() != 1 ||
        vm.stackView().front() != workload.result) {
        std::cerr << "unexpected VM result " << kErrorName(result.code) << ' ' << result.result << '\n';
        std::abort();
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
}

} // namespace

int main(const int argc, char** argv)
{
    if (argc != 2) {
        return 2;
    }
    constexpr std::array NAMES{"loop",     "arithmetic", "bitwise",    "comparison", "locals",
                               "call_ret", "recursion",  "alloc_free", "array",      "object"};
    std::cout << std::fixed << std::setprecision(3)
              << "variant,workload,strict,budget,instructions,min_ns,median_ns,max_ns,instructions_per_s,"
                 "checksum\n";
    for (std::size_t i = 0; i < NAMES.size(); ++i) {
        const auto workload = kProgram(static_cast<Work>(i));
        for (const bool strict : {false, true}) {
            EyeVM one_short(workload.program, VmLimits{.max_instructions = workload.instructions - 1,
                                                       .strict_bytecode = strict});
            if (one_short.run().code != ErrorCode::RunInstructionLimit) {
                std::abort();
            }
            for (const bool budget : {false, true}) {
                const VmLimits limits{.max_instructions = budget ? workload.instructions : 0,
                                      .strict_bytecode = strict};
                for (int warmup = 0; warmup < 2; ++warmup) {
                    static_cast<void>(kRun(workload, limits));
                }
                std::array<std::uint64_t, REPEATS> values{};
                for (auto& sample : values) {
                    sample = kRun(workload, limits);
                }
                std::ranges::sort(values);
                const auto median = values[REPEATS / 2];
                std::cout << argv[1] << ',' << NAMES[i] << ',' << strict << ',' << budget << ','
                          << workload.instructions << ',' << values.front() << ',' << median << ','
                          << values.back() << ',' << (1.0e9L * workload.instructions / median) << ','
                          << workload.result << '\n';
            }
        }
    }
}
