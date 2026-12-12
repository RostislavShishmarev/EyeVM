#include "allocation_fault.hpp"

#include <cstddef>
#include <cstdlib>
#include <new>
#include <utility>

// Replaced allocation is confined to the allocation test executable.
namespace {

int& kAllocationBudget() noexcept
{
    static thread_local int remaining = -1;
    return remaining;
}

} // namespace

AllocationFailure::AllocationFailure(const int remaining) noexcept
    : previous(std::exchange(kAllocationBudget(), remaining))
{
}

AllocationFailure::~AllocationFailure()
{
    kAllocationBudget() = this->previous;
}

void* operator new(const std::size_t count)
{
    auto& remaining = kAllocationBudget();
    if (remaining == 0) {
        throw std::bad_alloc{};
    }
    if (remaining > 0) {
        --remaining;
    }
    if (auto* memory = std::malloc(count == 0 ? 1 : count)) {
        return memory;
    }
    throw std::bad_alloc{};
}

void operator delete(void* memory) noexcept
{
    std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept
{
    ::operator delete(memory);
}
