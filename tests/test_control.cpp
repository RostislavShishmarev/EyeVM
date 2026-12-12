#include "bytecode_builder.hpp"
#include "check.hpp"
#include "vm.hpp"

#include <algorithm>
#include <limits>
#include <sstream>
#include <utility>

namespace {

constexpr VmLimits LEGACY{.strict_bytecode = false};

void kError(EyeVM& vm, const ErrorCode code, const std::uint32_t pc, const std::string_view function)
{
    const auto actual = vm.run().code;
    if (actual != code) {
        std::cerr << "pc=" << pc << " expected " << kErrorName(code) << ", got " << formatError(vm.lastError()) << '\n';
    }
    CHECK(actual == code);
    CHECK(vm.lastError().code == code && vm.lastError().pc == pc);
    CHECK(vm.lastError().function == function);
    CHECK(vm.run().code == code);
}

void kTestOperandTargets()
{
    for (const auto payload : {Opcode::PushImm, Opcode::PushConst, Opcode::Call}) {
        for (const auto jump : {Opcode::Jmp, Opcode::Jz, Opcode::Jnz}) {
            BytecodeBuilder builder;
            builder.kFunction();
            builder.kImm(1);
            const auto branch = builder.kPc();
            builder.kOp(jump, 0);
            const auto value_pc = builder.kPc();
            if (payload == Opcode::PushImm) {
                builder.kImm(1);
            } else if (payload == Opcode::PushConst) {
                builder.kOp(payload, 1);
            } else {
                builder.kOp(payload, 0, 0);
            }
            builder.kOp(Opcode::Halt);
            builder.kPatch(branch, value_pc + 1);
            builder.program.source_lines.emplace(branch, 17);

            EyeVM strict(builder.program, VmLimits{.strict_bytecode = true});
            kError(strict, ErrorCode::RunBadPc, branch, "main");
            CHECK(strict.lastError().line == 17);
            CHECK(strict.stackView().empty());
            if (jump == Opcode::Jmp && payload == Opcode::PushImm) {
                EyeVM legacy(std::move(builder.program), LEGACY);
                CHECK(legacy.run().code == ErrorCode::Ok && legacy.stackView().size() == 1);
            }
        }
    }
}

void kTestUnusedFunctionMetadata()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Halt);
    const auto child = builder.kPc();
    builder.kFunction("child");
    builder.kOp(Opcode::Halt);
    builder.program.source_lines.emplace(child, 31);
    builder.program.functions[1].argc = MAX_ARGUMENTS + 1;
    EyeVM argc(builder.program);
    kError(argc, ErrorCode::RunBadArgc, child, "child");
    CHECK(argc.lastError().line == 31);
    EyeVM legacy_argc(builder.program, LEGACY);
    CHECK(legacy_argc.run().code == ErrorCode::Ok);

    builder.program.functions[1].argc = 0;
    builder.program.functions[1].nlocals = MAX_LOCALS + 1;
    EyeVM locals(builder.program);
    kError(locals, ErrorCode::LoadBadFunc, child, "child");
    builder.program.functions[1].nlocals = MAX_LOCALS;
    EyeVM at_limit(builder.program);
    CHECK(at_limit.run().code == ErrorCode::Ok);
    builder.program.functions[1].nlocals = 0;
    for (const auto index : {1u, 2u, 19u}) {
        auto malformed = builder.program;
        malformed.constants[1] = std::string{};
        malformed.constants.emplace_back(std::int64_t{25});
        malformed.functions[1].name_const = index;
        EyeVM strict(malformed);
        kError(strict, ErrorCode::LoadBadFunc, child, "");
        CHECK(strict.lastError().line == 31);
        CHECK(strict.lastError().message.contains("name constant"));
        EyeVM legacy(std::move(malformed), LEGACY);
        CHECK(legacy.run().code == ErrorCode::Ok);
    }
}

void kTestUnreachableStaticOperands()
{
    struct InvalidOperand {
        Opcode opcode;
        std::uint32_t operand;
        std::uint16_t argc;
        ErrorCode error;
    };
    constexpr InvalidOperand cases[] = {
        {Opcode::PushConst, 0, 0, ErrorCode::RunBadConst},
        {Opcode::PrintStr, 2, 0, ErrorCode::RunBadConst},
        {Opcode::PushConst, 100, 0, ErrorCode::RunBadConst},
        {Opcode::PrintStr, 100, 0, ErrorCode::RunBadConst},
        {Opcode::LoadGlobal, 1, 0, ErrorCode::RunBadAddress},
        {Opcode::StoreGlobal, 1, 0, ErrorCode::RunBadAddress},
        {Opcode::LoadLocal, 1, 0, ErrorCode::RunBadLocal},
        {Opcode::StoreLocal, 1, 0, ErrorCode::RunBadLocal},
        {Opcode::Call, 42, 0, ErrorCode::RunBadAddress},
        {Opcode::Call, 1, 0, ErrorCode::RunBadArgc},
    };
    for (const auto& test : cases) {
        BytecodeBuilder builder;
        builder.program.globals_init = {41};
        builder.kFunction("main", 0, 1);
        // Bad argc is placed in a skipped branch. All other cases follow HALT.
        const bool skipped = test.opcode == Opcode::Call && test.error == ErrorCode::RunBadArgc;
        builder.kOp(skipped ? Opcode::Jmp : Opcode::Halt);
        if (skipped) {
            builder.kBytes(0, 4);
        }
        const auto bad_pc = builder.kPc();
        if (test.opcode == Opcode::Call) {
            builder.kOp(test.opcode, test.operand, test.argc);
        } else {
            builder.kOp(test.opcode, test.operand);
        }
        if (skipped) {
            builder.kPatch(0, builder.kPc());
        }
        builder.kOp(Opcode::Halt);
        builder.kFunction("child", 1);
        builder.kOp(Opcode::LoadLocal, 0);
        builder.kOp(Opcode::Ret);
        builder.program.constants.emplace_back(std::int64_t{25});
        builder.program.source_lines.emplace(bad_pc, 55);

        EyeVM strict(builder.program);
        kError(strict, test.error, bad_pc, "main");
        CHECK(strict.lastError().line == 55 && strict.stackView().empty());
        EyeVM legacy(std::move(builder.program), LEGACY);
        CHECK(legacy.run().code == ErrorCode::Ok);
    }
}

void kTestValidationBeforeOutputAndBudget()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.program.constants.emplace_back(std::string("before"));
    builder.kOp(Opcode::PrintStr, 1);
    builder.kOp(Opcode::Halt);
    const auto dormant = builder.kPc();
    builder.kOp(Opcode::PushConst, 1);
    builder.kOp(Opcode::Halt);

    std::istringstream input;
    std::ostringstream output;
    EyeVM strict(builder.program, IoContext(input, output), VmLimits{.max_instructions = 1});
    kError(strict, ErrorCode::RunBadConst, dormant, "main");
    CHECK(output.str().empty());

    EyeVM legacy(std::move(builder.program), IoContext(input, output),
                 VmLimits{.max_instructions = 1, .strict_bytecode = false});
    kError(legacy, ErrorCode::RunInstructionLimit, 5, "main");
    CHECK(output.str() == "before");
}

void kTestEntryNames()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Halt);
    for (const bool strict : {false, true}) {
        const VmLimits limits{.strict_bytecode = strict};
        EyeVM valid(builder.program, limits);
        CHECK(valid.run().code == ErrorCode::Ok);
        auto invalid = builder.program;
        invalid.constants[0] = std::string("start");
        EyeVM wrong(invalid, limits);
        kError(wrong, ErrorCode::LoadBadEntry, 0, "start");
        invalid.constants[0] = std::string{};
        EyeVM empty(invalid, limits);
        kError(empty, ErrorCode::LoadBadFunc, 0, "");
        invalid.constants[0] = std::int64_t{0};
        EyeVM nonstring(std::move(invalid), limits);
        kError(nonstring, ErrorCode::LoadBadFunc, 0, "");
    }
}

void kTestLastByte()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Jmp, 5);
    builder.kOp(Opcode::Halt);
    EyeVM valid(builder.program);
    CHECK(valid.run().code == ErrorCode::Ok);

    for (const auto target : {6u, std::numeric_limits<std::uint32_t>::max()}) {
        builder.kPatch(0, target);
        EyeVM invalid(builder.program);
        kError(invalid, ErrorCode::RunBadPc, 0, "main");
    }
}

void kTestEntryInsideOperand()
{
    BytecodeBuilder main_inside;
    main_inside.kFunction("before");
    main_inside.kImm(1);
    main_inside.kFunction();
    main_inside.kOp(Opcode::Halt);
    main_inside.program.entry_func = 1;
    main_inside.program.functions[1].entry_pc = 1;
    EyeVM invalid_main(main_inside.program);
    kError(invalid_main, ErrorCode::LoadBadEntry, 0, "before");
    CHECK(invalid_main.lastError().message.contains("crosses"));

    EyeVM legacy(main_inside.program, LEGACY);
    CHECK(legacy.run().code == ErrorCode::Ok);

    BytecodeBuilder child_inside;
    child_inside.kFunction();
    child_inside.kOp(Opcode::Call, 1, 0);
    const auto immediate = child_inside.kPc();
    child_inside.kImm(1);
    child_inside.kFunction("child");
    child_inside.kOp(Opcode::Halt);
    child_inside.program.functions[1].entry_pc = immediate + 1;
    EyeVM invalid_child(child_inside.program);
    kError(invalid_child, ErrorCode::LoadBadFunc, immediate, "main");
    CHECK(invalid_child.stackView().empty());

    EyeVM old_child(std::move(child_inside.program), LEGACY);
    CHECK(old_child.run().code == ErrorCode::Ok);
}

void kTestInvalidLayout()
{
    BytecodeBuilder duplicate;
    duplicate.kFunction();
    duplicate.kOp(Opcode::Halt);
    duplicate.kFunction("child");
    duplicate.kOp(Opcode::Halt);
    duplicate.program.functions[1].entry_pc = 0;
    EyeVM repeated(duplicate.program);
    kError(repeated, ErrorCode::LoadBadFunc, 0, "child");
    CHECK(repeated.lastError().message.contains("duplicate"));

    auto overflowing = duplicate.program;
    overflowing.functions[1].entry_pc = 2;
    EyeVM outside(std::move(overflowing));
    kError(outside, ErrorCode::LoadBadFunc, 2, "child");

    duplicate.program.code.pop_back();
    EyeVM too_many(std::move(duplicate.program));
    kError(too_many, ErrorCode::LoadBadFunc, 0, "main");
    CHECK(too_many.lastError().message.contains("more functions"));

    BytecodeBuilder prefixed;
    prefixed.kOp(Opcode::Nop);
    prefixed.kFunction();
    prefixed.kOp(Opcode::Halt);
    EyeVM gap(std::move(prefixed.program));
    kError(gap, ErrorCode::LoadBadFunc, 0, "");
}

void kTestUnreachableDamage()
{
    for (const auto opcode : {0xffu, static_cast<unsigned>(Opcode::Call)}) {
        BytecodeBuilder builder;
        builder.kFunction();
        builder.kOp(Opcode::Halt);
        const auto bad_pc = builder.kPc();
        builder.kBytes(opcode, 1);
        EyeVM strict(builder.program);
        kError(strict, opcode == 0xff ? ErrorCode::RunBadOpcode : ErrorCode::RunBadPc, bad_pc, "main");
        EyeVM legacy(std::move(builder.program), LEGACY);
        CHECK(legacy.run().code == ErrorCode::Ok);
    }
}

void kTestInterFunctionJumps()
{
    for (const auto opcode : {Opcode::Jmp, Opcode::Jz, Opcode::Jnz}) {
        BytecodeBuilder builder;
        builder.kFunction();
        if (opcode != Opcode::Jmp) {
            builder.kImm(opcode == Opcode::Jz ? 1 : 0); // Untaken is also structurally invalid.
        }
        const auto jump = builder.kPc();
        builder.kOp(opcode, 0);
        builder.kOp(Opcode::Halt);
        builder.kPatch(jump, builder.kPc());
        builder.kFunction("neighbor");
        builder.kImm(42);
        builder.kOp(Opcode::Ret);
        EyeVM strict(builder.program);
        kError(strict, ErrorCode::RunBadPc, jump, "main");
        EyeVM legacy(std::move(builder.program), LEGACY);
        const auto old = legacy.run();
        CHECK(old.code == ErrorCode::Ok && old.result == (opcode == Opcode::Jmp ? 42 : 0));
    }

    BytecodeBuilder backward;
    backward.kFunction("previous");
    backward.kOp(Opcode::Halt);
    backward.kFunction();
    backward.program.entry_func = 1;
    backward.kOp(Opcode::Jmp, 0);
    EyeVM strict(std::move(backward.program));
    kError(strict, ErrorCode::RunBadPc, 1, "main");
}

void kTestFallthrough()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Nop);
    const auto boundary = builder.kPc();
    builder.kFunction("neighbor");
    builder.kImm(42);
    builder.kOp(Opcode::Ret);
    EyeVM strict(builder.program);
    kError(strict, ErrorCode::RunBadPc, boundary, "main");
    CHECK(strict.stackView().empty());
    EyeVM legacy(std::move(builder.program), LEGACY);
    CHECK(legacy.run().code == ErrorCode::Ok && legacy.run().result == 42);
}

void kTestReturnBoundary()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Call, 1, 0); // There is no continuation in main.
    const auto boundary = builder.kPc();
    builder.kFunction("child");
    builder.kImm(21);
    builder.kOp(Opcode::Ret);
    EyeVM invalid(builder.program);
    kError(invalid, ErrorCode::RunBadPc, boundary, "main");
    CHECK(invalid.stackView().empty());

    builder.program.code.back() = static_cast<std::uint8_t>(Opcode::Halt);
    EyeVM strict(builder.program);
    kError(strict, ErrorCode::RunBadPc, boundary, "main");
    EyeVM legacy(std::move(builder.program), LEGACY);
    CHECK(legacy.run().code == ErrorCode::Ok);
}

void kTestUnsortedFunctions()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kImm(7);
    builder.kOp(Opcode::Call, 0, 1);
    builder.kOp(Opcode::Ret);
    builder.kFunction("child", 1);
    builder.kOp(Opcode::LoadLocal, 0);
    builder.kOp(Opcode::Ret);
    std::swap(builder.program.functions[0], builder.program.functions[1]);
    builder.program.entry_func = 1;
    EyeVM vm(std::move(builder.program));
    const auto result = vm.run();
    CHECK(result.code == ErrorCode::Ok && result.result == 7);
}

void kTestInfiniteBudget()
{
    BytecodeBuilder jump;
    jump.kFunction();
    jump.kOp(Opcode::Jmp, 0);
    for (const bool strict : {true, false}) {
        EyeVM loop(jump.program, VmLimits{.max_instructions = 7, .strict_bytecode = strict});
        kError(loop, ErrorCode::RunInstructionLimit, 0, "main");
        CHECK(loop.stackView().empty());
    }

    BytecodeBuilder branch;
    branch.kFunction();
    branch.kImm(1);
    branch.kOp(Opcode::Jnz, 0);
    branch.kOp(Opcode::Halt);
    EyeVM conditional(std::move(branch.program), VmLimits{.max_instructions = 5});
    kError(conditional, ErrorCode::RunInstructionLimit, 9, "main");
    CHECK(conditional.stackView().size() == 1 && conditional.stackView().front() == 1);
}

void kTestBudgetBoundary()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Nop);
    builder.kOp(Opcode::Nop);
    builder.kOp(Opcode::Halt);
    for (const auto limit :
         {std::uint64_t{0}, std::uint64_t{3}, std::uint64_t{4}, std::numeric_limits<std::uint64_t>::max()}) {
        EyeVM vm(builder.program, VmLimits{.max_instructions = limit});
        CHECK(vm.run().code == ErrorCode::Ok && vm.run().code == ErrorCode::Ok);
    }

    EyeVM tight(std::move(builder.program), VmLimits{.max_instructions = 2});
    kError(tight, ErrorCode::RunInstructionLimit, 2, "main");
}

void kTestBudgetAcrossFrames()
{
    BytecodeBuilder builder;
    builder.kFunction();
    builder.kOp(Opcode::Call, 1, 0);
    const auto ret = builder.kPc();
    builder.kOp(Opcode::Ret);
    builder.kFunction("child");
    builder.kImm(17);
    builder.kOp(Opcode::Ret);
    EyeVM limited(builder.program, VmLimits{.max_instructions = 3});
    kError(limited, ErrorCode::RunInstructionLimit, ret, "main");
    CHECK(limited.stackView().size() == 1 && limited.stackView().front() == 17);

    EyeVM exact(std::move(builder.program), VmLimits{.max_instructions = 4});
    const auto result = exact.run();
    CHECK(result.code == ErrorCode::Ok && result.result == 17);
}

} // namespace

int main()
{
    kTestOperandTargets();
    kTestUnusedFunctionMetadata();
    kTestUnreachableStaticOperands();
    kTestValidationBeforeOutputAndBudget();
    kTestEntryNames();
    kTestLastByte();
    kTestEntryInsideOperand();
    kTestInvalidLayout();
    kTestUnreachableDamage();
    kTestInterFunctionJumps();
    kTestFallthrough();
    kTestReturnBoundary();
    kTestUnsortedFunctions();
    kTestInfiniteBudget();
    kTestBudgetBoundary();
    kTestBudgetAcrossFrames();
}
