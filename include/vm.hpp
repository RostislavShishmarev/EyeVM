#ifndef EYEVM_VM_HPP
#define EYEVM_VM_HPP

#include "bytecode.hpp"
#include "errors.hpp"
#include "interpreter.hpp"
#include "io.hpp"
#include "memory.hpp"

#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

struct Frame {
    std::uint32_t return_pc{};
    std::uint32_t func_id{};
    std::uint64_t base_sp{};
    std::uint32_t argc{};
    std::uint32_t nlocals{};
};

struct ExitStatus {
    ErrorCode code{};
    std::int64_t result{};
};

inline constexpr std::uint64_t DEFAULT_STACK_WORDS = 1'048'576;
inline constexpr std::uint32_t DEFAULT_CALL_DEPTH = 1024;
inline constexpr std::uint16_t MAX_ARGUMENTS = 6700;

struct VmLimits {
    std::uint64_t stack_words{DEFAULT_STACK_WORDS};
    std::uint32_t call_depth{DEFAULT_CALL_DEPTH};
    std::uint64_t heap_words{DEFAULT_HEAP_WORDS};
    std::uint64_t max_instructions{};
    bool strict_bytecode{true};
};

class EyeVM {
  public:
    explicit EyeVM(LoadedProgram program);
    EyeVM(LoadedProgram program, VmLimits limits);
    EyeVM(LoadedProgram program, IoContext io, VmLimits limits = {});

    EyeVM(const EyeVM&) = delete;
    EyeVM& operator=(const EyeVM&) = delete;
    EyeVM(EyeVM&&) noexcept = default;
    EyeVM& operator=(EyeVM&&) noexcept = default;

    ExitStatus run();
    std::span<const std::int64_t> stackView() const noexcept;
    const ErrorState& lastError() const noexcept;

  private:
    enum class Status { Ready, Running, Halted, Failed };

    struct ValidationError {
        std::uint32_t pc;
        std::uint32_t func_id;
        RuntimeError error;
    };

    std::expected<void, RuntimeError> kCheckEntry();
    std::expected<void, ValidationError> kValidateCode();
    std::expected<void, RuntimeError> kValidateOperands(const Instruction& instruction,
                                                        std::uint32_t func_id) const;
    bool kIsInstructionInFunction(std::uint32_t pc, std::uint32_t func_id) const noexcept;
    std::expected<void, RuntimeError> kEnterFrame(std::uint32_t func_id, std::uint16_t argc);
    std::expected<void, RuntimeError> kCall(std::uint32_t func_id, std::uint16_t argc);
    std::expected<void, RuntimeError> kReturn();
    std::expected<std::int64_t, RuntimeError> kArrayLength(std::uint64_t address) const;
    std::expected<void, RuntimeError> kExecute(const Instruction& instruction);
    std::expected<void, RuntimeError> kCheckStack(std::uint64_t inputs, std::uint64_t outputs) const;
    std::expected<void, RuntimeError> kResizeStack(std::uint64_t words);
    std::expected<void, RuntimeError> kPush(std::int64_t value);
    std::int64_t kTop(std::uint64_t depth = 0) const noexcept;
    void kConsume(std::uint64_t words) noexcept;
    void kReplace(std::uint64_t words, std::int64_t value) noexcept;
    std::string_view kFunctionName(std::uint32_t id) const noexcept;
    void kFail(std::uint32_t instruction_pc, std::uint32_t func_id, RuntimeError error) noexcept;

    LoadedProgram program;
    VmLimits limits;
    IoContext io;
    Heap heap;
    std::uint32_t pc{};
    std::vector<std::int64_t> stack;
    std::vector<Frame> call_stack;
    std::vector<bool> instruction_starts;
    std::vector<std::uint32_t> function_ends;
    ErrorState last_error;
    ExitStatus exit_status;
    Status status{Status::Ready};
};

#endif
