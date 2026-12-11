#include "vm.hpp"
#include "program_validation.hpp"

#include <utility>

bool EyeVM::kValidateCode()
{
    auto layout = bytecode::validateCode(this->program, bytecode::Validation::Strict);
    if (!layout) {
        auto& failure = layout.error();
        this->kFail(failure.pc, failure.func_id, std::move(failure.error));
        return false;
    }
    this->function_ends = std::move(layout->function_ends);
    this->instruction_starts = std::move(layout->instruction_starts);
    return true;
}

bool EyeVM::kIsInstructionInFunction(const std::uint32_t pc, const std::uint32_t func_id) const noexcept
{
    return pc >= this->program.functions[func_id].entry_pc && pc < this->function_ends[func_id] &&
           this->instruction_starts[pc];
}
