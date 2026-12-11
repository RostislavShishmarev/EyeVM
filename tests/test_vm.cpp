#include "bytecode_builder.hpp"
#include "check.hpp"
#include "vm.hpp"

#include <algorithm>
#include <bit>
#include <initializer_list>
#include <limits>
#include <random>
#include <sstream>
#include <utility>
#include <vector>

namespace {

void kStack(const EyeVM& vm, const std::initializer_list<std::int64_t> expected)
{
    CHECK(std::ranges::equal(vm.stackView(), expected));
}

void kError(const BytecodeBuilder& builder, const ErrorCode code, const std::uint32_t pc,
            const VmLimits limits = {})
{
    auto program = builder.program;
    if (code != ErrorCode::RunBadPc && code != ErrorCode::RunBadOpcode &&
        code != ErrorCode::LoadBadEntry && code != ErrorCode::LoadBadFunc) {
        program.code.push_back(static_cast<std::uint8_t>(Opcode::Halt));
    }
    EyeVM vm(std::move(program), limits);
    const auto actual = vm.run().code;
    if (actual != code) {
        std::cerr << "pc=" << pc << " expected " << kErrorName(code) << ", got " << formatError(vm.lastError()) << '\n';
    }
    CHECK(actual == code);
    CHECK(vm.lastError().code == code);
    if (vm.lastError().pc != pc) {
        std::cerr << "pc=" << vm.lastError().pc << " expected=" << pc << ' ' << vm.lastError().message
                  << '\n';
    }
    CHECK(vm.lastError().pc == pc);
    CHECK(!vm.lastError().message.empty());
}

void kTestBasics()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.program.constants.emplace_back(std::int64_t{-123});
    builder.kOp(Opcode::Nop);
    builder.kOp(Opcode::PushConst, 1);
    builder.kOp(Opcode::Dup);
    builder.kImm(0x0123456789abcdef);
    builder.kOp(Opcode::Swap);
    builder.kOp(Opcode::Pop);
    builder.kOp(Opcode::Halt);

    EyeVM vm(std::move(builder.program));
    EyeVM moved(std::move(vm));
    CHECK(moved.run().code == ErrorCode::Ok);
    CHECK(moved.run().result == 0);
    kStack(moved, {-123, 0x0123456789abcdef});
}

void kTestDecodeAndStackErrors()
{
    BytecodeBuilder builder;
    builder.kFunction("main", 0, 2);
    kError(builder, ErrorCode::LoadBadEntry, 0);

    builder.kOp(Opcode::Nop);
    kError(builder, ErrorCode::RunBadPc, 1);
    builder.program.code.push_back(0x99);
    builder.program.source_lines.emplace(1, 17);
    EyeVM vm(builder.program);
    CHECK(vm.run().code == ErrorCode::RunBadOpcode);
    CHECK(vm.lastError().function == "main");
    CHECK(vm.lastError().pc == 1);
    CHECK(vm.lastError().line == 17);
    CHECK(vm.lastError().message.contains("0x99"));
    CHECK(vm.run().code == ErrorCode::RunBadOpcode);

    builder.program.code.pop_back();
    builder.kOp(Opcode::PushImm);
    kError(builder, ErrorCode::RunBadPc, 1);
    builder.program.code.pop_back();
    builder.kOp(Opcode::Pop);
    kError(builder, ErrorCode::RunStackUnderflow, 1);
    builder.program.code.pop_back();
    builder.kImm(1);
    kError(builder, ErrorCode::RunStackOverflow, 1, {2, 1024});
    auto& code = builder.program.code;
    code.erase(code.begin() + 1, code.end());
    builder.kOp(Opcode::PushConst, 0);
    kError(builder, ErrorCode::RunBadConst, 1);
    builder.program.entry_func = 1;
    kError(builder, ErrorCode::LoadBadEntry, 0);
}

void kTestArithmetic()
{
    constexpr auto MIN = std::numeric_limits<std::int64_t>::min();
    constexpr auto MAX = std::numeric_limits<std::int64_t>::max();
    struct BinaryCase {
        Opcode opcode;
        std::int64_t left;
        std::int64_t right;
        std::int64_t expected;
    };
    constexpr BinaryCase cases[] = {
        {Opcode::Add, MAX, 1, MIN},   {Opcode::Sub, MIN, 1, MAX},   {Opcode::Mul, MIN, -1, MIN},
        {Opcode::Mul, MAX, 2, -2},    {Opcode::Div, -17, 4, -4},    {Opcode::Mod, -17, 4, -1},
        {Opcode::Mod, MIN, -1, 0},    {Opcode::Mod, MIN, -2, 0},    {Opcode::And, -2, 3, 2},
        {Opcode::Or, 4, 3, 7},        {Opcode::Xor, 6, 3, 5},       {Opcode::CmpEq, -2, -2, 1},
        {Opcode::CmpEq, -2, 2, 0},    {Opcode::CmpNe, -2, 2, 1},    {Opcode::CmpNe, -2, -2, 0},
        {Opcode::CmpLt, MIN, MAX, 1}, {Opcode::CmpLt, 2, 2, 0},     {Opcode::CmpLe, 2, 2, 1},
        {Opcode::CmpLe, 2, -2, 0},    {Opcode::CmpGt, MAX, MIN, 1}, {Opcode::CmpGt, -2, 2, 0},
        {Opcode::CmpGe, -2, -2, 1},   {Opcode::CmpGe, MIN, 2, 0},
        {Opcode::Div, -7, 3, -2},    {Opcode::Mod, -7, 3, -1},   {Opcode::Mod, 7, -3, 1},
    };

    for (const auto& test : cases) {
        BytecodeBuilder builder;
        builder.kFunction();
        builder.kImm(test.left);
        builder.kImm(test.right);
        builder.kOp(test.opcode);
        builder.kOp(Opcode::Halt);
        EyeVM vm(std::move(builder.program));
        CHECK(vm.run().code == ErrorCode::Ok);
        kStack(vm, {test.expected});
    }

    BytecodeBuilder unary;
    unary.kFunction();
    unary.kImm(MIN);
    unary.kOp(Opcode::Neg);
    unary.kImm(-14);
    unary.kOp(Opcode::Neg);
    unary.kImm(0);
    unary.kOp(Opcode::Not);
    unary.kOp(Opcode::Halt);
    EyeVM vm(std::move(unary.program));
    CHECK(vm.run().code == ErrorCode::Ok);
    kStack(vm, {MIN, 14, -1});

    for (const auto opcode : {Opcode::Div, Opcode::Mod}) {
        BytecodeBuilder builder;
        builder.kFunction();
        builder.kImm(MIN);
        builder.kImm(0);
        const auto pc = builder.kPc();
        builder.kOp(opcode);
        kError(builder, ErrorCode::RunDivZero, pc);
        if (opcode == Opcode::Div) {
            builder.program.code.resize(9);
            builder.kImm(-1);
            builder.kOp(opcode);
            kError(builder, ErrorCode::RunDivOverflow, pc);
        }
    }

    BytecodeBuilder builder;
    builder.kFunction();
    builder.kImm(9);
    const auto pc = builder.kPc();
    builder.kOp(Opcode::Mul);
    builder.kOp(Opcode::Halt);
    EyeVM underflow(std::move(builder.program));
    CHECK(underflow.run().code == ErrorCode::RunStackUnderflow);
    CHECK(underflow.lastError().pc == pc);
    kStack(underflow, {9});
}

void kTestRandomArithmetic()
{
    std::mt19937 engine(0xE1E2026u);
    BytecodeBuilder builder;
    builder.kFunction();
    std::vector<std::int64_t> expected;
    for (std::uint32_t iteration = 0; iteration < 400; ++iteration) {
        const auto left = static_cast<std::int64_t>(engine() % 2'000'000'001) - 1'000'000'000;
        const auto right = static_cast<std::int64_t>(engine() % 2'000'000'001) - 1'000'000'000;
        const auto divisor = right == 0 ? 1 : right;
        for (const auto opcode : {Opcode::Add, Opcode::Sub, Opcode::Mul, Opcode::Div, Opcode::Mod}) {
            builder.kImm(left);
            builder.kImm(divisor);
            builder.kOp(opcode);
        }
        expected.insert(expected.end(),
                        {left + divisor, left - divisor, left * divisor, left / divisor, left % divisor});
    }
    builder.kOp(Opcode::Halt);
    EyeVM vm(std::move(builder.program));
    CHECK(vm.run().code == ErrorCode::Ok);
    CHECK(std::ranges::equal(vm.stackView(), expected));
}

void kTestGlobalsAndJumps()
{
    BytecodeBuilder builder;
    builder.program.globals_init = {3};
    builder.kFunction();
    const auto loop = builder.kPc();
    builder.kOp(Opcode::LoadGlobal, 0);
    builder.kOp(Opcode::Dup);
    const auto jz = builder.kPc();
    builder.kOp(Opcode::Jz, 0);
    builder.kImm(1);
    builder.kOp(Opcode::Sub);
    builder.kOp(Opcode::Dup);
    builder.kOp(Opcode::StoreGlobal, 0);
    builder.kOp(Opcode::Jnz, loop);
    builder.kOp(Opcode::Jmp, loop);
    builder.kPatch(jz, builder.kPc());
    builder.kOp(Opcode::LoadGlobal, 0);
    builder.kOp(Opcode::Halt);
    EyeVM vm(std::move(builder.program));
    CHECK(vm.run().code == ErrorCode::Ok);
    kStack(vm, {0, 0});

    BytecodeBuilder invalid;
    invalid.kFunction();
    invalid.kOp(Opcode::LoadGlobal, 0);
    kError(invalid, ErrorCode::RunBadAddress, 0);
    invalid.program.code.clear();
    invalid.kOp(Opcode::Jmp, 5);
    kError(invalid, ErrorCode::RunBadPc, 0);
    invalid.program.code.clear();
    invalid.kImm(0);
    invalid.kOp(Opcode::Jnz, std::numeric_limits<std::uint32_t>::max());
    invalid.kOp(Opcode::Halt);
    kError(invalid, ErrorCode::RunBadPc, 9);
}

void kTestIo()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.program.constants.emplace_back(std::string("output="));
    builder.kOp(Opcode::PrintStr, 1);
    builder.kOp(Opcode::ReadInt);
    builder.kOp(Opcode::PrintInt);
    builder.kOp(Opcode::ReadChar);
    builder.kOp(Opcode::PrintChar);
    builder.kImm(0);
    builder.kOp(Opcode::PrintBool);
    builder.kImm(-8);
    builder.kOp(Opcode::PrintBool);
    builder.kImm(321);
    builder.kOp(Opcode::PrintChar);
    builder.kOp(Opcode::PrintEndl);
    builder.kOp(Opcode::Halt);
    std::istringstream input("-52 ");
    std::ostringstream output;
    EyeVM vm(std::move(builder.program), IoContext(input, output));
    BytecodeBuilder replacement;
    EyeVM moved(std::move(replacement.program));
    moved = std::move(vm);
    CHECK(moved.run().code == ErrorCode::Ok);
    CHECK(output.str() == "output=-52 falsetrueA\n");
    kStack(moved, {});

    BytecodeBuilder invalid;
    invalid.kFunction();
    invalid.kOp(Opcode::PrintStr, 8);
    kError(invalid, ErrorCode::RunBadConst, 0);
    invalid.program.constants.emplace_back(std::int64_t{12});
    invalid.kPatch(0, 1);
    kError(invalid, ErrorCode::RunBadConst, 0);
    invalid.program.code.clear();
    invalid.kOp(Opcode::ReadInt);
    invalid.kOp(Opcode::Halt);
    std::istringstream malformed("oops");
    EyeVM bad_input(invalid.program, IoContext(malformed, output));
    CHECK(bad_input.run().code == ErrorCode::RunIoFormat);
    CHECK(bad_input.lastError().message.contains("READ_INT"));
    kStack(bad_input, {});
    std::istringstream empty;
    EyeVM eof(invalid.program, IoContext(empty, output));
    CHECK(eof.run().code == ErrorCode::RunIoEof);
    CHECK(eof.lastError().pc == 0);
    CHECK(eof.lastError().function == "main");

    invalid.program.code.clear();
    invalid.kImm(17);
    invalid.kOp(Opcode::PrintInt);
    invalid.kOp(Opcode::Halt);
    std::ostringstream failed;
    failed.setstate(std::ios::badbit);
    EyeVM bad_output(invalid.program, IoContext(empty, failed));
    CHECK(bad_output.run().code == ErrorCode::RunIoWrite);
    CHECK(bad_output.lastError().message.contains("PRINT_INT"));
    kStack(bad_output, {17});
}

void kTestCalls()
{
    BytecodeBuilder builder;
    builder.kFunction("main", 0, 1);
    builder.kOp(Opcode::LoadLocal, 0); // Default-initialized local.
    builder.kImm(100);                 // Caller temporary survives both calls.
    builder.kImm(10);
    builder.kImm(7);
    builder.kOp(Opcode::Call, 1, 2);
    builder.kOp(Opcode::Add);
    builder.kOp(Opcode::Add);
    builder.kOp(Opcode::StoreLocal, 0);
    builder.kOp(Opcode::LoadLocal, 0);
    builder.kOp(Opcode::Ret);

    builder.kFunction("difference_plus_one", 2, 1);
    builder.kOp(Opcode::LoadLocal, 0);
    builder.kOp(Opcode::LoadLocal, 1);
    builder.kOp(Opcode::Sub);
    builder.kOp(Opcode::StoreLocal, 2);
    builder.kOp(Opcode::Call, 2, 0);
    builder.kOp(Opcode::LoadLocal, 2);
    builder.kOp(Opcode::Add);
    builder.kOp(Opcode::StoreLocal, 1); // Arguments are writable frame slots.
    builder.kOp(Opcode::LoadLocal, 1);
    builder.kOp(Opcode::Ret);

    builder.kFunction("one");
    builder.kImm(1);
    builder.kOp(Opcode::Ret);

    EyeVM vm(std::move(builder.program));
    const auto result = vm.run();
    CHECK(result.code == ErrorCode::Ok && result.result == 104);
    CHECK(vm.run().result == 104);
    kStack(vm, {104});
}

void kTestRecursion()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kImm(10);
    builder.kOp(Opcode::Call, 1, 1);
    builder.kOp(Opcode::Ret);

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
    const auto recursive_call = builder.kPc();
    builder.kOp(Opcode::Call, 1, 1);
    builder.kOp(Opcode::Mul);
    builder.kOp(Opcode::Ret);

    EyeVM vm(builder.program);
    CHECK(vm.run().result == 3'628'800);
    kStack(vm, {3'628'800});
    EyeVM shallow(std::move(builder.program), VmLimits{DEFAULT_STACK_WORDS, 4});
    CHECK(shallow.run().code == ErrorCode::RunCallStackOverflow);
    CHECK(shallow.lastError().pc == recursive_call);
    CHECK(shallow.lastError().function == "factorial");
}

void kTestCallErrors()
{
    BytecodeBuilder builder;
    builder.kFunction("main", 0, 1);
    builder.kOp(Opcode::Call, 1, 0);
    builder.kOp(Opcode::Halt);
    builder.kFunction("callee", 1, 2);
    builder.kOp(Opcode::Ret);
    kError(builder, ErrorCode::RunBadArgc, 0);
    builder.kPatch(0, 42);
    kError(builder, ErrorCode::RunBadAddress, 0);
    builder.kPatch(0, 1);
    builder.program.code.at(5) = 1;
    kError(builder, ErrorCode::RunStackUnderflow, 0);
    builder.program.code.at(5) = 0xff;
    builder.program.code.at(6) = 0xff;
    builder.program.functions.at(1).argc = 0xffff;
    kError(builder, ErrorCode::RunBadArgc, 0, VmLimits{.strict_bytecode = false});

    builder.program.code.at(5) = 0;
    builder.program.code.at(6) = 0;
    builder.program.functions.at(1).argc = 0;
    const auto callee_pc = builder.program.functions.at(1).entry_pc;
    builder.program.functions.at(1).entry_pc = 100;
    kError(builder, ErrorCode::RunBadPc, 0, VmLimits{.strict_bytecode = false});
    builder.program.functions.at(1).entry_pc = callee_pc;
    kError(builder, ErrorCode::RunStackOverflow, 0, {2, 1024});
    kError(builder, ErrorCode::RunCallStackOverflow, 0, {4, 1});
    kError(builder, ErrorCode::RunCallStackOverflow, 0, {4, 0});
    kError(builder, ErrorCode::RunStackOverflow, 0, {0, 1024});

    builder.program.source_lines.emplace(callee_pc, 19);
    EyeVM vm(builder.program);
    CHECK(vm.run().code == ErrorCode::RunStackUnderflow);
    CHECK(vm.lastError().pc == callee_pc);
    CHECK(vm.lastError().function == "callee");
    CHECK(vm.lastError().line == 19);
    kStack(vm, {0, 0, 0});

    builder.program.code.resize(6);
    builder.program.functions.pop_back();
    kError(builder, ErrorCode::RunBadPc, 0); // Missing the second argc byte.
    builder.program.functions.at(0).argc = 1;
    kError(builder, ErrorCode::RunBadArgc, 0);
    builder.program.functions.at(0).argc = 0;
    builder.program.constants.at(0) = std::string("wrong");
    kError(builder, ErrorCode::LoadBadEntry, 0);
}

void kTestMalformedFunctionName()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kImm(7);
    const auto call = builder.kPc();
    builder.kOp(Opcode::Call, 1, 1);
    builder.kOp(Opcode::Halt);
    builder.kFunction("child", 1, 2);
    builder.kOp(Opcode::Halt);

    for (const auto index : {1u, 2u, std::numeric_limits<std::uint32_t>::max()}) {
        auto malformed = builder.program;
        malformed.constants[1] = std::string{};
        malformed.constants.emplace_back(std::int64_t{314});
        malformed.functions[1].name_const = index;
        malformed.source_lines.emplace(call, 24);

        EyeVM vm(std::move(malformed), VmLimits{.strict_bytecode = false});
        CHECK(vm.run().code == ErrorCode::LoadBadFunc);
        CHECK(vm.lastError().pc == call && vm.lastError().line == 24);
        CHECK(vm.lastError().function == "main");
        CHECK(vm.lastError().message.contains("name constant"));
        kStack(vm, {7});

        EyeVM moved(std::move(vm));
        CHECK(moved.run().code == ErrorCode::LoadBadFunc);
        CHECK(moved.lastError().line == 24);
    }
}

void kTestJumpPaths()
{
    for (const auto opcode : {Opcode::Jz, Opcode::Jnz}) {
        for (const auto condition : {0, -9}) {
            BytecodeBuilder builder;
            builder.kFunction("main", 0, 1);
            builder.kImm(33);
            builder.kImm(condition);
            const auto branch = builder.kPc();
            builder.kOp(opcode, 0);
            builder.kImm(1);
            builder.kOp(Opcode::Halt);
            builder.kPatch(branch, builder.kPc());
            builder.kImm(2);
            builder.kOp(Opcode::Halt);
            EyeVM vm(builder.program);
            CHECK(vm.run().code == ErrorCode::Ok);
            const bool taken = (condition == 0) == (opcode == Opcode::Jz);
            kStack(vm, {0, 33, taken ? 2 : 1});

            builder.kPatch(branch, builder.kPc());
            EyeVM invalid(std::move(builder.program), VmLimits{.strict_bytecode = false});
            CHECK(invalid.run().code == ErrorCode::RunBadPc);
            CHECK(invalid.lastError().pc == branch);
            kStack(invalid, {0, 33, condition});
        }
    }
}

void kTestReturnPastEnd()
{
    BytecodeBuilder builder;
    builder.kFunction("child");
    builder.kImm(5);
    builder.kOp(Opcode::Ret);
    builder.kFunction();
    builder.program.entry_func = 1;
    builder.kOp(Opcode::Call, 0, 0);
    const auto past_end = builder.kPc();

    EyeVM vm(std::move(builder.program), VmLimits{.strict_bytecode = false});
    CHECK(vm.run().code == ErrorCode::RunBadPc);
    CHECK(vm.lastError().pc == past_end && vm.lastError().function == "main");
    kStack(vm, {5});
}

void kTestArgumentLimit()
{
    BytecodeBuilder builder;
    builder.kFunction();
    for (std::uint16_t argument = 0; argument < MAX_ARGUMENTS; ++argument) {
        builder.kImm(argument);
    }
    builder.kOp(Opcode::Call, 1, MAX_ARGUMENTS);
    builder.kOp(Opcode::Ret);
    builder.kFunction("last_arg", MAX_ARGUMENTS);
    builder.kOp(Opcode::LoadLocal, MAX_ARGUMENTS - 1);
    builder.kOp(Opcode::Ret);
    EyeVM vm(std::move(builder.program));
    const auto result = vm.run();
    CHECK(result.code == ErrorCode::Ok && result.result == MAX_ARGUMENTS - 1);
}

void kTestLocalBounds()
{
    BytecodeBuilder builder;
    builder.kFunction("main", 0, 2);
    builder.kOp(Opcode::LoadLocal, 2);
    kError(builder, ErrorCode::RunBadLocal, 0);
    builder.program.code.clear();
    builder.kImm(25);
    builder.kOp(Opcode::StoreLocal, 2);
    kError(builder, ErrorCode::RunBadLocal, 9);
    builder.program.code.clear();
    builder.kOp(Opcode::Ret);
    kError(builder, ErrorCode::RunStackUnderflow, 0);
}

void kTestArraysAndObjects()
{
    BytecodeBuilder builder;
    builder.kFunction("main", 0, 2);
    builder.kImm(2);
    builder.kOp(Opcode::NewArray);
    builder.kOp(Opcode::StoreLocal, 0);
    builder.kOp(Opcode::LoadLocal, 0);
    builder.kOp(Opcode::ArrayLen);
    builder.kOp(Opcode::LoadLocal, 0);
    builder.kImm(0);
    builder.kOp(Opcode::LoadElem);
    builder.kOp(Opcode::LoadLocal, 0);
    builder.kImm(1);
    builder.kImm(-123);
    builder.kOp(Opcode::StoreElem);
    builder.kOp(Opcode::LoadLocal, 0);
    builder.kImm(1);
    builder.kOp(Opcode::LoadElem);

    builder.kImm(3);
    builder.kOp(Opcode::Alloc);
    builder.kOp(Opcode::StoreLocal, 1);
    for (const auto field : {0, 1, 2}) {
        builder.kOp(Opcode::LoadLocal, 1);
        builder.kImm(field);
        builder.kImm(10 + field);
        builder.kOp(Opcode::StoreAt);
    }
    for (const auto field : {0, 1, 2}) {
        builder.kOp(Opcode::LoadLocal, 1);
        builder.kImm(field);
        builder.kOp(Opcode::LoadAt);
    }
    builder.kOp(Opcode::LoadLocal, 1);
    builder.kOp(Opcode::Free);
    builder.kOp(Opcode::LoadLocal, 0);
    builder.kOp(Opcode::Free);

    builder.kImm(0);
    builder.kOp(Opcode::NewArray);
    builder.kOp(Opcode::Dup);
    builder.kOp(Opcode::ArrayLen);
    builder.kOp(Opcode::Swap);
    builder.kOp(Opcode::Free);
    builder.kOp(Opcode::Halt);

    EyeVM vm(std::move(builder.program));
    CHECK(vm.run().code == ErrorCode::Ok);
    kStack(vm, {static_cast<std::int64_t>(HEAP_BASE), static_cast<std::int64_t>(HEAP_BASE + 6), 2, 0, -123,
                10, 11, 12, 0});
}

void kTestArrayFailures()
{
    const auto prefix = [](const std::int64_t size) {
        BytecodeBuilder builder;
        builder.kFunction();
        builder.kImm(size);
        builder.kOp(Opcode::NewArray);
        return builder;
    };
    kError(prefix(-1), ErrorCode::RunArrayBounds, 9);
    kError(prefix(std::numeric_limits<std::int64_t>::max()), ErrorCode::RunHeapOom, 9);
    kError(prefix(2), ErrorCode::RunHeapOom, 9, {DEFAULT_STACK_WORDS, DEFAULT_CALL_DEPTH, 5});

    for (const auto index : {-1, 2, 10}) {
        auto builder = prefix(2);
        builder.kImm(index);
        const auto pc = builder.kPc();
        builder.kOp(Opcode::LoadElem);
        builder.kOp(Opcode::Halt);
        builder.program.source_lines.emplace(pc, 17);
        EyeVM vm(builder.program);
        CHECK(vm.run().code == ErrorCode::RunArrayBounds);
        CHECK(vm.lastError().pc == pc);
        CHECK(vm.lastError().function == "main");
        CHECK(vm.lastError().line == 17);
        CHECK(vm.lastError().message.contains("out of bounds for length 2"));
        kStack(vm, {static_cast<std::int64_t>(HEAP_BASE), index});

        builder.program.code.resize(pc);
        builder.kImm(7);
        builder.kOp(Opcode::StoreElem);
        kError(builder, ErrorCode::RunArrayBounds, pc + 9);
    }

    auto empty = prefix(0);
    empty.kImm(0);
    empty.kOp(Opcode::LoadElem);
    kError(empty, ErrorCode::RunArrayBounds, 19);

    for (const auto written : {-1, 1, 3}) {
        auto corrupted = prefix(2);
        corrupted.kOp(Opcode::Dup);
        corrupted.kImm(0);
        corrupted.kImm(written);
        corrupted.kOp(Opcode::StoreAt);
        const auto pc = corrupted.kPc();
        corrupted.kOp(Opcode::ArrayLen);
        kError(corrupted, ErrorCode::RunArrayBounds, pc);
    }

    auto freed = prefix(2);
    freed.kOp(Opcode::Dup);
    freed.kOp(Opcode::Free);
    const auto pc = freed.kPc();
    freed.kOp(Opcode::ArrayLen);
    kError(freed, ErrorCode::RunBadAddress, pc);

    for (const auto opcode : {Opcode::LoadElem, Opcode::StoreElem}) {
        auto stale = freed;
        stale.program.code.pop_back();
        stale.kImm(0);
        if (opcode == Opcode::StoreElem) {
            stale.kImm(13);
        }
        const auto access_pc = stale.kPc();
        stale.kOp(opcode);
        stale.kOp(Opcode::Halt);
        EyeVM vm(std::move(stale.program));
        CHECK(vm.run().code == ErrorCode::RunBadAddress);
        CHECK(vm.lastError().pc == access_pc);
        const auto heap_base = static_cast<std::int64_t>(HEAP_BASE);
        if (opcode == Opcode::StoreElem) {
            kStack(vm, {heap_base, 0, 13});
        } else {
            kStack(vm, {heap_base, 0});
        }
    }

    BytecodeBuilder invalid;
    invalid.kFunction();
    invalid.kImm(static_cast<std::int64_t>(STACK_BASE));
    invalid.kOp(Opcode::ArrayLen);
    kError(invalid, ErrorCode::RunBadAddress, 9);
}

void kTestHeapInstructions()
{
    const auto prefix = [](const std::int64_t size) {
        BytecodeBuilder builder;
        builder.kFunction();
        builder.kImm(size);
        builder.kOp(Opcode::Alloc);
        return builder;
    };

    auto twice = prefix(3);
    twice.kOp(Opcode::Dup);
    twice.kOp(Opcode::Free);
    const auto second_free = twice.kPc();
    twice.kOp(Opcode::Free);
    kError(twice, ErrorCode::RunDoubleFree, second_free);

    auto invalid_free = prefix(3);
    invalid_free.kImm(1);
    invalid_free.kOp(Opcode::Add);
    const auto invalid_pc = invalid_free.kPc();
    invalid_free.kOp(Opcode::Free);
    kError(invalid_free, ErrorCode::RunBadAddress, invalid_pc);

    for (const auto offset : {-1, 3}) {
        auto access = prefix(3);
        access.kImm(offset);
        auto pc = access.kPc();
        access.kOp(Opcode::LoadAt);
        kError(access, ErrorCode::RunBadAddress, pc);
        access.program.code.pop_back();
        access.kImm(0);
        pc = access.kPc();
        access.kOp(Opcode::StoreAt);
        kError(access, ErrorCode::RunBadAddress, pc);
    }

    auto used_after_free = prefix(3);
    used_after_free.kOp(Opcode::Dup);
    used_after_free.kOp(Opcode::Free);
    used_after_free.kImm(0);
    const auto pc = used_after_free.kPc();
    used_after_free.kOp(Opcode::LoadAt);
    kError(used_after_free, ErrorCode::RunBadAddress, pc);

    kError(prefix(-1), ErrorCode::RunBadAddress, 9);
    kError(prefix(std::numeric_limits<std::int64_t>::min()), ErrorCode::RunBadAddress, 9);
    kError(prefix(std::numeric_limits<std::int64_t>::max()), ErrorCode::RunHeapOom, 9);
    kError(prefix(3), ErrorCode::RunHeapOom, 9, {DEFAULT_STACK_WORDS, DEFAULT_CALL_DEPTH, 5});

    auto zero = prefix(0);
    auto invalid_array = zero;
    invalid_array.kOp(Opcode::ArrayLen);
    kError(invalid_array, ErrorCode::RunArrayBounds, 10);
    zero.kOp(Opcode::Free);
    zero.kOp(Opcode::Halt);
    EyeVM vm(std::move(zero.program));
    CHECK(vm.run().code == ErrorCode::Ok);
    kStack(vm, {});
}

void kTestLifecycleAndDefaultCallLimit()
{
    BytecodeBuilder builder;
    builder.kFunction("helper");
    builder.kImm(-1);
    builder.kOp(Opcode::Halt);
    builder.kFunction("main");
    builder.program.entry_func = 1;
    builder.kOp(Opcode::Call, 0, 0);
    builder.kOp(Opcode::Ret);
    EyeVM vm(std::move(builder.program));
    const auto status = vm.run();
    CHECK(status.code == ErrorCode::Ok && status.result == 0);
    kStack(vm, {-1});

    BytecodeBuilder endless;
    endless.kFunction();
    endless.kOp(Opcode::Call, 0, 0);
    kError(endless, ErrorCode::RunCallStackOverflow, 0);

    BytecodeBuilder returning;
    returning.kFunction();
    returning.kImm(std::numeric_limits<std::int64_t>::min());
    returning.kOp(Opcode::Ret);
    EyeVM result(std::move(returning.program));
    const auto negative_status = result.run();
    CHECK(negative_status.code == ErrorCode::Ok);
    CHECK(negative_status.result == std::numeric_limits<std::int64_t>::min());
}

void kTestDecodingBytes()
{
    const std::uint8_t code[] = {0x60, 0x78, 0x56, 0x34, 0x12, 0xcd, 0xab, 0x11,
                                 0xef, 0xcd, 0xab, 0x89, 0x67, 0x45, 0x23, 0x81};
    const auto call = kDecode(code, 0);
    CHECK(call && call->opcode == Opcode::Call && call->operand == 0x12345678);
    CHECK(call->argc == 0xabcd && call->next_pc == 7);
    const auto push = kDecode(code, call->next_pc);
    CHECK(push && push->opcode == Opcode::PushImm && push->next_pc == 16);
    CHECK(std::bit_cast<std::uint64_t>(push->immediate) == 0x8123456789abcdef);
    const auto end = kDecode(code, push->next_pc);
    CHECK(!end && end.error().code == ErrorCode::RunBadPc);
}

} // namespace

int main()
{
    kTestBasics();
    kTestDecodeAndStackErrors();
    kTestArithmetic();
    kTestRandomArithmetic();
    kTestGlobalsAndJumps();
    kTestIo();
    kTestCalls();
    kTestRecursion();
    kTestCallErrors();
    kTestMalformedFunctionName();
    kTestJumpPaths();
    kTestReturnPastEnd();
    kTestArgumentLimit();
    kTestLocalBounds();
    kTestArraysAndObjects();
    kTestArrayFailures();
    kTestHeapInstructions();
    kTestLifecycleAndDefaultCallLimit();
    kTestDecodingBytes();
}
