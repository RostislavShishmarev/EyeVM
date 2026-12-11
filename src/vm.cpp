#include "vm.hpp"
#include "program_validation.hpp"
#include "runtime_diagnostic.hpp"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

EyeVM::EyeVM(LoadedProgram program) : EyeVM(std::move(program), VmLimits{})
{
}

EyeVM::EyeVM(LoadedProgram program, const VmLimits limits) : EyeVM(std::move(program), IoContext{}, limits)
{
}

EyeVM::EyeVM(LoadedProgram program, const IoContext io, const VmLimits limits)
    : program(std::move(program)), limits(limits), io(io), heap(limits.heap_words)
{
    this->limits.stack_words = std::min(this->limits.stack_words, STACK_END - STACK_BASE + 1);
    this->limits.stack_words = std::min<std::uint64_t>(this->limits.stack_words, this->stack.max_size());
}

ExitStatus EyeVM::run()
{
    if (this->status != Status::Ready) {
        return this->exit_status;
    }

    auto instruction_pc = this->pc;
    auto func_id = this->program.entry_func;
    try {
        if (auto entry = this->kCheckEntry(); !entry) {
            this->kFail(this->pc, func_id, std::move(entry.error()));
            return this->exit_status;
        }
        if (this->limits.strict_bytecode && !this->kValidateCode()) {
            return this->exit_status;
        }
        if (auto started = this->kEnterFrame(func_id, 0); !started) {
            this->kFail(this->pc, func_id, std::move(started.error()));
            return this->exit_status;
        }

        auto remaining = this->limits.max_instructions;
        const bool limited = remaining != 0;
        this->status = Status::Running;
        while (this->status == Status::Running) {
            instruction_pc = this->pc;
            func_id = this->call_stack.back().func_id;
            if (limited && remaining == 0) {
                this->kFail(instruction_pc, func_id,
                            kRuntimeError(ErrorCode::RunInstructionLimit, "instruction budget exhausted"));
                break;
            }
            if (this->limits.strict_bytecode && !this->kIsInstructionInFunction(instruction_pc, func_id)) {
                this->kFail(
                    instruction_pc, func_id,
                    kRuntimeError(ErrorCode::RunBadPc, "next PC is outside the current function body"));
                break;
            }
            auto instruction = kDecode(this->program.code, instruction_pc);
            if (!instruction) {
                this->kFail(instruction_pc, func_id, std::move(instruction.error()));
                break;
            }

            if (limited) {
                --remaining;
            }
            this->pc = instruction->next_pc;
            auto executed = this->kExecute(*instruction);
            if (!executed) {
                this->kFail(instruction_pc, func_id, std::move(executed.error()));
            }
        }
    } catch (const std::bad_alloc&) {
        // An allocation failed before a semantic error could be identified.
        const auto failure_pc = this->status == Status::Ready ? this->pc : instruction_pc;
        this->kFail(failure_pc, func_id, RuntimeError{ErrorCode::RunHeapOom, {}});
    }
    return this->exit_status;
}

std::span<const std::int64_t> EyeVM::stackView() const noexcept
{
    return this->stack;
}

const ErrorState& EyeVM::lastError() const noexcept
{
    return this->last_error;
}

std::expected<void, RuntimeError> EyeVM::kCheckEntry()
{
    const auto func_id = this->program.entry_func;
    if (func_id >= this->program.functions.size()) {
        return std::unexpected(
            kRuntimeError(ErrorCode::LoadBadEntry, "entry function {} does not exist", func_id));
    }

    const auto& entry = this->program.functions[func_id];
    this->pc = entry.entry_pc;
    if (this->program.code.size() > std::numeric_limits<std::uint32_t>::max() ||
        this->pc >= this->program.code.size()) {
        return std::unexpected(kRuntimeError(
            ErrorCode::LoadBadEntry, "entry PC 0x{:08x} is invalid for code of {} bytes",
            this->pc, this->program.code.size()));
    }
    const auto name = this->kFunctionName(func_id);
    if (name.empty()) {
        return std::unexpected(kRuntimeError(ErrorCode::LoadBadFunc, "entry function has no valid name constant"));
    }
    if (name != bytecode::ENTRY_NAME) {
        return std::unexpected(
            kRuntimeError(ErrorCode::LoadBadEntry, "entry function must have the name main"));
    }
    if (this->program.globals_init.size() > GLOBALS_END - GLOBALS_BASE + 1) {
        return std::unexpected(
            kRuntimeError(ErrorCode::LoadBadSection, "global initializers exceed the globals segment"));
    }
    if (entry.argc != 0) {
        return std::unexpected(kRuntimeError(ErrorCode::RunBadArgc, "main requires zero arguments"));
    }
    if (entry.nlocals > MAX_LOCALS) {
        return std::unexpected(kRuntimeError(ErrorCode::LoadBadFunc, "entry function exceeds the local variable limit"));
    }
    return {};
}

std::expected<void, RuntimeError> EyeVM::kEnterFrame(const std::uint32_t func_id, const std::uint16_t argc)
{
    if (this->call_stack.size() >= this->limits.call_depth ||
        this->call_stack.size() == this->call_stack.max_size()) {
        return std::unexpected(
            kRuntimeError(ErrorCode::RunCallStackOverflow, "call depth limit is {} frames", this->limits.call_depth));
    }

    const auto& function = this->program.functions[func_id];
    const std::uint64_t sp = this->stack.size();
    if (auto result = this->kResizeStack(sp + function.nlocals); !result) {
        return result;
    }

    const auto return_pc = this->call_stack.empty() ? 0 : this->pc;
    try {
        this->call_stack.push_back(Frame{return_pc, func_id, sp - argc, argc, function.nlocals});
    } catch (const std::bad_alloc&) {
        this->kConsume(function.nlocals);
        return std::unexpected(RuntimeError{ErrorCode::RunCallStackOverflow, {}});
    }
    this->pc = function.entry_pc;
    return {};
}

std::expected<void, RuntimeError> EyeVM::kCall(const std::uint32_t func_id, const std::uint16_t argc)
{
    if (func_id >= this->program.functions.size()) {
        return std::unexpected(
            kRuntimeError(ErrorCode::RunBadAddress, "CALL: function {} does not exist", func_id));
    }
    const auto& target = this->program.functions[func_id];
    if (argc > MAX_ARGUMENTS || argc != target.argc) {
        return std::unexpected(kRuntimeError(
            ErrorCode::RunBadArgc, "CALL: function {} expects {} arguments, got {} (limit {})",
            func_id, target.argc, argc, MAX_ARGUMENTS));
    }
    if (auto available = this->kCheckStack(argc, 0); !available) {
        return available;
    }
    if (target.entry_pc >= this->program.code.size()) {
        return std::unexpected(kRuntimeError(
            ErrorCode::RunBadPc, "CALL: entry PC 0x{:08x} for function {} is outside code",
            target.entry_pc, func_id));
    }
    if (this->kFunctionName(func_id).empty()) {
        return std::unexpected(kRuntimeError(
            ErrorCode::LoadBadFunc, "CALL: function {} has no valid name constant", func_id));
    }
    if (target.nlocals > MAX_LOCALS) {
        return std::unexpected(kRuntimeError(
            ErrorCode::LoadBadFunc, "CALL: function {} exceeds the local variable limit", func_id));
    }
    return this->kEnterFrame(func_id, argc);
}

std::expected<void, RuntimeError> EyeVM::kReturn()
{
    if (auto available = this->kCheckStack(1, 0); !available) {
        return available;
    }
    const auto result = this->kTop();
    const auto frame = this->call_stack.back();
    const auto depth = this->call_stack.size();
    if (this->limits.strict_bytecode && depth > 1 &&
        !this->kIsInstructionInFunction(frame.return_pc, this->call_stack[depth - 2].func_id)) {
        return std::unexpected(kRuntimeError(
            ErrorCode::RunBadPc, "RET: return PC 0x{:08x} is outside the caller's body", frame.return_pc));
    }
    this->stack[frame.base_sp] = result;
    this->stack.resize(frame.base_sp + 1);
    this->call_stack.pop_back();
    if (this->call_stack.empty()) {
        this->exit_status.result = result;
        this->status = Status::Halted;
    } else {
        this->pc = frame.return_pc;
    }
    return {};
}

std::expected<void, RuntimeError> EyeVM::kCheckStack(const std::uint64_t inputs,
                                                     const std::uint64_t outputs) const
{
    const auto& frame = this->call_stack.back();
    const auto floor = frame.base_sp + frame.argc + frame.nlocals;
    const auto sp = this->stack.size();
    const auto temporaries = sp - floor;
    if (inputs > temporaries) {
        return std::unexpected(kRuntimeError(
            ErrorCode::RunStackUnderflow, "instruction needs {} temporaries, frame contains {}", inputs, temporaries));
    }
    if (outputs > this->limits.stack_words - (sp - inputs)) {
        return std::unexpected(
            kRuntimeError(ErrorCode::RunStackOverflow, "value stack limit is {} words", this->limits.stack_words));
    }
    return {};
}

std::expected<void, RuntimeError> EyeVM::kResizeStack(const std::uint64_t words)
{
    if (words > this->limits.stack_words) {
        return std::unexpected(kRuntimeError(
            ErrorCode::RunStackOverflow, "value stack cannot grow to {} words (limit {})", words, this->limits.stack_words));
    }
    try {
        this->stack.resize(words);
    } catch (const std::bad_alloc&) {
        return std::unexpected(RuntimeError{ErrorCode::RunStackOverflow, {}});
    }
    return {};
}

std::expected<void, RuntimeError> EyeVM::kPush(const std::int64_t value)
{
    if (auto result = this->kResizeStack(this->stack.size() + 1); !result) {
        return result;
    }
    this->stack.back() = value;
    return {};
}

std::int64_t EyeVM::kTop(const std::uint64_t depth) const noexcept
{
    return this->stack[this->stack.size() - 1 - depth];
}

void EyeVM::kConsume(const std::uint64_t words) noexcept
{
    this->stack.resize(this->stack.size() - words);
}

void EyeVM::kReplace(const std::uint64_t words, const std::int64_t value) noexcept
{
    this->kConsume(words - 1);
    this->stack.back() = value;
}

std::string_view EyeVM::kFunctionName(const std::uint32_t id) const noexcept
{
    if (id < this->program.functions.size()) {
        return bytecode::functionName(this->program.constants, this->program.functions[id]);
    }
    return {};
}

void EyeVM::kFail(const std::uint32_t instruction_pc, const std::uint32_t func_id,
                  RuntimeError error) noexcept
{
    const auto location = this->program.source_lines.find(instruction_pc);
    this->status = Status::Failed;
    this->exit_status.code = error.code;
    this->last_error.code = error.code;
    this->last_error.pc = instruction_pc;
    this->last_error.line = location == this->program.source_lines.end() ? 0 : location->second;
    this->last_error.message = std::move(error.message);
    try {
        this->last_error.function = this->kFunctionName(func_id);
    } catch (const std::bad_alloc&) {
        this->last_error.function.clear();
    }
}
