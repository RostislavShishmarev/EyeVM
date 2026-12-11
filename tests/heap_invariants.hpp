#ifndef EYEVM_TEST_HEAP_INVARIANTS_HPP
#define EYEVM_TEST_HEAP_INVARIANTS_HPP

#include "memory.hpp"

#include <algorithm>

struct HeapProbe {
    static bool valid(const Heap& heap)
    {
        const auto& starts = heap.block_starts;
        const auto size = heap.cells.size();
        if (size != heap.retired_starts.size() || size > heap.max_words ||
            (starts.empty() ? size != 0 : starts.front() != 0)) {
            return false;
        }

        std::size_t free_blocks = 0;
        bool previous_free = false;
        for (std::size_t i = 0; i < starts.size(); ++i) {
            const auto start = starts[i];
            const auto end = heap.kBlockEnd(i);
            if (end > size || end < start || end - start < Heap::HEADER_WORDS) {
                return false;
            }
            const auto words = heap.cells[start + Heap::SIZE];
            const auto flags = heap.cells[start + Heap::FLAGS];
            const auto capacity = end - start - Heap::HEADER_WORDS;
            if (words < 0 || static_cast<std::uint64_t>(words) > capacity) {
                return false;
            }
            if (flags == Heap::FREE) {
                if (previous_free || static_cast<std::uint64_t>(words) != capacity) {
                    return false;
                }
                ++free_blocks;
            } else if (flags != Heap::USED || heap.kNextFree(start) != Heap::NO_FREE_BLOCK ||
                       std::ranges::any_of(heap.retired_starts.begin() + start,
                                           heap.retired_starts.begin() + end, [](bool retired) { return retired; })) {
                return false;
            }
            previous_free = flags == Heap::FREE;
        }

        auto current = heap.free_head;
        for (std::size_t i = 0; i < free_blocks; ++i) {
            if (!std::ranges::binary_search(starts, current) || heap.cells[current + Heap::FLAGS] != Heap::FREE) {
                return false;
            }
            current = heap.kNextFree(current);
        }
        return current == Heap::NO_FREE_BLOCK;
    }
};

#endif
