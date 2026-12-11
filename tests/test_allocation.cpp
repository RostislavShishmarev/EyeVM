#include "allocation_fault.hpp"
#include "bytecode_builder.hpp"
#include "check.hpp"
#include "eyevm_cli.hpp"
#include "heap_invariants.hpp"
#include "loader.hpp"
#include "memory.hpp"
#include "vm.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <new>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace {

void kTestHeapRollback()
{
    for (const int budget : {0, 1, 2}) {
        Heap heap(100);
        const auto first = heap.alloc(1);
        CHECK(first && *first == HEAP_BASE);
        CHECK(heap.store(*first, 0, 29));

        std::expected<std::uint64_t, ErrorCode> failed;
        {
            const AllocationFailure fault(budget);
            failed = heap.alloc(90);
        }
        CHECK(!failed && failed.error() == ErrorCode::RunHeapOom);
        CHECK(HeapProbe::valid(heap));
        CHECK(heap.load(*first, 0) == 29);
        CHECK(!heap.freeBlock(HEAP_BASE + 4));

        const auto second = heap.alloc(90);
        CHECK(second == HEAP_BASE + 4);
        CHECK(heap.load(*second, 4) == 0);
        CHECK(heap.load(*first, 0) == 29);
    }
}

void kTestSplitRollbackAndAllocationFreeCoalesce()
{
    Heap heap(106);
    const auto original = heap.alloc(100);
    CHECK(original);
    const auto guard = heap.alloc(0);
    CHECK(guard && heap.freeBlock(*original));

    std::expected<std::uint64_t, ErrorCode> failed;
    {
        const AllocationFailure fault(0);
        failed = heap.alloc(20);
    }
    CHECK(!failed && failed.error() == ErrorCode::RunHeapOom);
        CHECK(HeapProbe::valid(heap));
    const auto double_free = heap.freeBlock(*original);
    CHECK(!double_free && double_free.error() == ErrorCode::RunDoubleFree);
    CHECK(heap.kBlockWords(*guard) == 0);
    const auto left = heap.alloc(20);
    const auto right = heap.alloc(50);
    CHECK(left && right && *left == *original && *right == *left + 23);

    {
        const AllocationFailure fault(0);
        CHECK(heap.freeBlock(*left));
        CHECK(heap.freeBlock(*guard));
        CHECK(heap.freeBlock(*right)); // Merges the two adjacent free extents.
    }
    const auto whole = heap.alloc(103);
    CHECK(whole == original);
}

void kTestTailGrowthRollback()
{
    for (const int budget : {0, 1}) {
        Heap heap(120);
        const auto spare = heap.alloc(5);
        const auto guard = heap.alloc(7);
        const auto left = heap.alloc(20);
        const auto right = heap.alloc(20);
        CHECK(spare && guard && left && right);
        CHECK(heap.store(*guard, 6, 567) && heap.store(*right, 19, 785));
        CHECK(heap.freeBlock(*left) && heap.freeBlock(*right));
        CHECK(heap.freeBlock(*spare)); // Precedes the tail on the free list.

        std::expected<std::uint64_t, ErrorCode> failed;
        {
            const AllocationFailure fault(budget);
            failed = heap.alloc(80);
        }
        CHECK(!failed && failed.error() == ErrorCode::RunHeapOom);
        CHECK(HeapProbe::valid(heap));
        CHECK(heap.kBlockWords(*guard) == 7 && heap.load(*guard, 6) == 567);
        for (const auto address : {*spare, *left, *right}) {
            const auto twice = heap.freeBlock(address);
            CHECK(!twice && twice.error() == ErrorCode::RunDoubleFree);
            CHECK(!heap.load(address, 0) && !heap.store(address, 0, 17));
        }

        const auto retry = heap.alloc(80);
        CHECK(retry && *retry == *left && heap.kBlockWords(*retry) == 80);
        CHECK(heap.load(*retry, 42) == 0 && heap.load(*retry, 79) == 0);
        CHECK(heap.load(*guard, 6) == 567);
        const auto inside = heap.freeBlock(*right);
        CHECK(!inside && inside.error() == ErrorCode::RunBadAddress);
        CHECK(heap.alloc(5) == spare);
        CHECK(heap.freeBlock(*retry));
        CHECK(heap.alloc(99) == left);
        CHECK(HeapProbe::valid(heap));
    }
}

ExitStatus kRunWithFailure(EyeVM& vm, const int budget)
{
    bool escaped = false;
    ExitStatus result;
    {
        const AllocationFailure fault(budget);
        try {
            result = vm.run();
        } catch (const std::bad_alloc&) {
            escaped = true;
        }
    }
    CHECK(!escaped);
    return result;
}

void kTestStackAndFrameFailure()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::ReadChar);
    builder.kOp(Opcode::Ret);
    std::istringstream input("a");
    std::ostringstream output;

    EyeVM frame(builder.program, IoContext(input, output), VmLimits{.strict_bytecode = false});
    CHECK(kRunWithFailure(frame, 0).code == ErrorCode::RunCallStackOverflow);
    CHECK(frame.lastError().code == ErrorCode::RunCallStackOverflow);
    CHECK(frame.lastError().pc == 0);
    CHECK(frame.run().code == ErrorCode::RunCallStackOverflow);
    CHECK(frame.stackView().empty());

    EyeVM stack(builder.program, IoContext(input, output), VmLimits{.strict_bytecode = false});
    CHECK(kRunWithFailure(stack, 1).code == ErrorCode::RunStackOverflow);
    CHECK(stack.lastError().code == ErrorCode::RunStackOverflow);
    CHECK(stack.lastError().pc == 0);
    CHECK(stack.run().code == ErrorCode::RunStackOverflow);
    CHECK(stack.stackView().empty());
    CHECK(input.peek() == 'a');
    const auto diagnostic = formatError(stack.lastError());
    CHECK(diagnostic.contains("RunStackOverflow (202)"));
    CHECK(diagnostic.contains("detailed diagnostic unavailable"));
}

void kTestFrameRollback()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kImm(7);
    builder.kOp(Opcode::Call, 1, 1);
    builder.kOp(Opcode::Halt);
    builder.kFunction("child", 1, 5);
    builder.kOp(Opcode::Halt);

    // Initial frame, one temporary word, extra local slots, then second frame.
    for (const int budget : {2, 3}) {
        EyeVM vm(builder.program, VmLimits{.strict_bytecode = false});
        const auto expected = budget == 2 ? ErrorCode::RunStackOverflow : ErrorCode::RunCallStackOverflow;
        CHECK(kRunWithFailure(vm, budget).code == expected);
        CHECK(vm.lastError().pc == 9 && vm.lastError().function == "main");
        CHECK(vm.stackView().size() == 1 && vm.stackView().front() == 7);
    }
}

void kTestValidationAllocationFailure()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Halt);
    for (const int budget : {0, 1, 2}) {
        EyeVM vm(builder.program);
        CHECK(kRunWithFailure(vm, budget).code == ErrorCode::RunHeapOom);
        CHECK(vm.lastError().pc == 0 && vm.lastError().function == "main");
        CHECK(vm.stackView().empty());
        CHECK(vm.run().code == ErrorCode::RunHeapOom);
    }
}

void kTestStartupDiagnosticFailure()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Nop);
    builder.program.functions[0].entry_pc = 100;
    EyeVM vm(std::move(builder.program));
    CHECK(kRunWithFailure(vm, 0).code == ErrorCode::LoadBadEntry);
    CHECK(vm.lastError().pc == 100 && vm.lastError().code == ErrorCode::LoadBadEntry);
    CHECK(vm.lastError().message.empty());
    CHECK(vm.run().code == ErrorCode::LoadBadEntry);
}

void kTestDiagnosticFailure()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Call, 1, 0);
    builder.kOp(Opcode::Halt);
    const std::string name(128, 'x');
    builder.kFunction(name);
    const auto failing_pc = builder.kPc();
    builder.program.source_lines.emplace(failing_pc, 41);
    builder.kBytes(0xff, 1);

    bool saw_fallback = false;
    bool saw_original_without_name = false;
    for (int budget = 2; budget < 32; ++budget) {
        EyeVM vm(builder.program, VmLimits{.strict_bytecode = false});
        const auto result = kRunWithFailure(vm, budget);
        CHECK(result.code == ErrorCode::RunBadOpcode);
        CHECK(vm.lastError().code == result.code);
        CHECK(vm.lastError().pc == failing_pc && vm.lastError().line == 41);
        CHECK(vm.run().code == result.code);
        saw_fallback |= vm.lastError().message.empty();
        saw_original_without_name |=
            result.code == ErrorCode::RunBadOpcode && vm.lastError().function.empty();
        CHECK(vm.lastError().function.empty() || vm.lastError().function == name);
    }
    CHECK(saw_fallback && saw_original_without_name);
}

void kTestAllocationFailuresOnRuntimeErrors()
{
    constexpr auto MIN = std::numeric_limits<std::int64_t>::min();
    struct FaultCase {
        Opcode opcode;
        std::initializer_list<std::int64_t> stack;
        ErrorCode error;
        std::uint32_t operand{};
    };
    const FaultCase cases[] = {
        {Opcode::PushConst, {}, ErrorCode::RunBadConst, 1},
        {Opcode::Div, {7, 0}, ErrorCode::RunDivZero},
        {Opcode::Div, {MIN, -1}, ErrorCode::RunDivOverflow},
        {Opcode::Free, {10}, ErrorCode::RunBadAddress},
        {Opcode::LoadAt, {10, 0}, ErrorCode::RunBadAddress},
        {Opcode::PrintStr, {}, ErrorCode::RunBadConst, 1},
        {Opcode::LoadGlobal, {}, ErrorCode::RunBadAddress, 7},
        {Opcode::LoadLocal, {}, ErrorCode::RunBadLocal, 7},
        {Opcode::Alloc, {-1}, ErrorCode::RunBadAddress},
        {Opcode::Add, {1}, ErrorCode::RunStackUnderflow},
        {Opcode::ReadInt, {}, ErrorCode::RunIoEof},
        {Opcode::Jmp, {}, ErrorCode::RunBadPc, 99},
        {Opcode::Call, {}, ErrorCode::RunBadAddress, 7},
    };

    for (const auto& test : cases) {
        BytecodeBuilder builder;
        builder.kFunction();
        for (const auto value : test.stack) {
            builder.kImm(value);
        }
        const auto error_pc = builder.kPc();
        const auto encoding = OPCODE_TABLE[static_cast<std::uint8_t>(test.opcode)].encoding;
        if (encoding == OperandEncoding::U32U16) {
            builder.kOp(test.opcode, test.operand, 0);
        } else if (encoding == OperandEncoding::U32) {
            builder.kOp(test.opcode, test.operand);
        } else {
            builder.kOp(test.opcode);
        }
        bool complete = false;
        bool fallback = false;
        for (int budget = 0; budget < 32; ++budget) {
            std::istringstream input;
            std::ostringstream output;
            EyeVM vm(builder.program, IoContext(input, output), VmLimits{.strict_bytecode = false});
            const auto code = kRunWithFailure(vm, budget).code;
            CHECK(vm.run().code == code && vm.lastError().code == code);
            if (code == test.error) {
                complete |= !vm.lastError().message.empty();
                fallback |= vm.lastError().message.empty();
            } else {
                CHECK(code == ErrorCode::RunStackOverflow || code == ErrorCode::RunCallStackOverflow);
                continue;
            }

            CHECK(vm.lastError().pc == error_pc);
            CHECK(std::ranges::equal(vm.stackView(), test.stack));
            CHECK(output.str().empty());
            if (complete) {
                break;
            }
        }
        CHECK(complete && fallback);
    }
}

void kTestAllocationFailureFormattingArrayBounds()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kImm(2);
    builder.kOp(Opcode::NewArray);
    builder.kImm(2);
    const auto error_pc = builder.kPc();
    builder.kOp(Opcode::LoadElem);

    bool saw_fallback = false;
    bool saw_bounds_error = false;
    for (int budget = 0; budget < 32; ++budget) {
        EyeVM vm(builder.program, VmLimits{.strict_bytecode = false});
        const auto code = kRunWithFailure(vm, budget).code;
        if (vm.lastError().pc != error_pc) {
            CHECK(code == ErrorCode::RunHeapOom || code == ErrorCode::RunStackOverflow ||
                  code == ErrorCode::RunCallStackOverflow);
            continue;
        }

        CHECK(code == ErrorCode::RunArrayBounds);
        CHECK(vm.stackView().size() == 2 && vm.stackView().back() == 2);
        CHECK(vm.stackView().front() == static_cast<std::int64_t>(HEAP_BASE));
        saw_fallback |= vm.lastError().message.empty();
        saw_bounds_error |= !vm.lastError().message.empty();
        if (saw_bounds_error) {
            break;
        }
    }
    CHECK(saw_fallback && saw_bounds_error);
}

void kTestAllocationFailuresOnControlErrors()
{
    const auto exercise = [](const LoadedProgram& program, const ErrorCode expected, const std::uint32_t pc,
                             const std::initializer_list<std::int64_t> stack, const VmLimits limits = {}) {
        bool saw_fallback = false;
        bool saw_expected = false;
        for (int budget = 0; budget < 32; ++budget) {
            EyeVM vm(program, limits);
            const auto code = kRunWithFailure(vm, budget).code;
            CHECK(vm.run().code == code && vm.lastError().code == code);
            if (code == expected) {
                CHECK(vm.lastError().pc == pc);
                CHECK(std::ranges::equal(vm.stackView(), stack));
                saw_fallback |= vm.lastError().message.empty();
                saw_expected |= !vm.lastError().message.empty();
                if (saw_expected) {
                    break;
                }
            } else {
                CHECK(code == ErrorCode::RunHeapOom || code == ErrorCode::RunStackOverflow ||
                      code == ErrorCode::RunCallStackOverflow);
            }
        }
        CHECK(saw_fallback && saw_expected);
    };

    BytecodeBuilder jump;
    jump.kFunction();
    jump.kOp(Opcode::Jmp, 1);
    exercise(jump.program, ErrorCode::RunBadPc, 0, {});

    BytecodeBuilder entry;
    entry.kFunction();
    entry.kImm(1);
    entry.kFunction("child");
    entry.kOp(Opcode::Halt);
    entry.program.functions[1].entry_pc = 1;
    exercise(entry.program, ErrorCode::LoadBadFunc, 0, {});

    BytecodeBuilder returning;
    returning.kFunction();
    returning.kOp(Opcode::Call, 1, 0);
    const auto boundary = returning.kPc();
    returning.kFunction("child");
    returning.kImm(9);
    returning.kOp(Opcode::Ret);
    exercise(returning.program, ErrorCode::RunBadPc, boundary, {});

    BytecodeBuilder limited;
    limited.kFunction();
    limited.kOp(Opcode::Nop);
    limited.kOp(Opcode::Halt);
    exercise(limited.program, ErrorCode::RunInstructionLimit, 1, {}, VmLimits{.max_instructions = 1});
}

void kTestLoaderAllocationFailures(const std::filesystem::path& file)
{
    const auto size = std::filesystem::file_size(file);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    std::ifstream input(file, std::ios::binary);
    CHECK(input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));

    const auto exercise = [](const auto& load) {
        int failures = 0;
        for (int budget = 0; budget < 64; ++budget) {
            const auto result = [&] {
                const AllocationFailure fault(budget);
                return load();
            }();
            if (result) {
                CHECK(failures > 1);
                return;
            }
            CHECK(result.error().out_of_memory);
            CHECK(result.error().message.empty() && result.error().context.empty());
            ++failures;
        }
        CHECK(false);
    };
    exercise([&] { return loader::load(file); });
    exercise([&] { return loader::loadFromMemory(bytes); });
}

int kTestCliOom(char** argv, const bool during_load)
{
    int allocations = 0;
    if (during_load) {
        for (; allocations < 32; ++allocations) {
            try {
                const AllocationFailure fault(allocations);
                const std::filesystem::path file(argv[2]);
                CHECK(!file.empty());
                break;
            } catch (const std::bad_alloc&) {
            }
        }
        CHECK(allocations > 0 && allocations < 32);
    }

    char command[] = "run";
    char* args[] = {argv[0], command, argv[2]};
    const AllocationFailure fault(allocations);
    return eyevm_cli::run(3, args);
}

class FlushFailureBuffer : public std::stringbuf {
  public:
    unsigned calls{};

  private:
    int sync() override
    {
        ++this->calls;
        return -1;
    }
};

int kTestCliFlush(char** argv)
{
    FlushFailureBuffer output;
    auto* const previous = std::cout.rdbuf(&output);
    char command[] = "run";
    char* args[] = {argv[0], command, argv[2]};
    const auto result = eyevm_cli::run(3, args);
    std::cout.rdbuf(previous);
    CHECK(output.str() == "42");
    CHECK(output.calls == 1);
    return result;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 3) {
        const std::string_view mode = argv[1];
        if (mode == "--loader-oom") {
            kTestLoaderAllocationFailures(argv[2]);
            return 0;
        }
        if (mode == "--cli-oom" || mode == "--cli-load-oom") {
            return kTestCliOom(argv, mode == "--cli-load-oom");
        }
        if (mode == "--cli-flush") {
            return kTestCliFlush(argv);
        }
    }
    CHECK(argc == 1);
    kTestHeapRollback();
    kTestTailGrowthRollback();
    kTestSplitRollbackAndAllocationFreeCoalesce();
    kTestStackAndFrameFailure();
    kTestFrameRollback();
    kTestValidationAllocationFailure();
    kTestStartupDiagnosticFailure();
    kTestDiagnosticFailure();
    kTestAllocationFailuresOnRuntimeErrors();
    kTestAllocationFailureFormattingArrayBounds();
    kTestAllocationFailuresOnControlErrors();
}
