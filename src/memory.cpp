#include "memory.hpp"

#include <algorithm>
#include <bit>
#include <new>
#include <span>
#include <utility>

Heap::Heap(const std::uint64_t max_words) noexcept
    : max_words(
          std::min({max_words, HEAP_END - HEAP_BASE + 1, static_cast<std::uint64_t>(this->cells.max_size()),
                    static_cast<std::uint64_t>(this->retired_starts.max_size())}))
{
}

Heap::Heap(Heap&& other) noexcept : Heap(other.max_words)
{
    this->kSwap(other);
}

Heap& Heap::operator=(Heap&& other) noexcept
{
    this->kSwap(other);
    return *this;
}

void Heap::kSwap(Heap& other) noexcept
{
    this->cells.swap(other.cells);
    this->block_starts.swap(other.block_starts);
    this->retired_starts.swap(other.retired_starts);
    std::swap(this->free_head, other.free_head);
    std::swap(this->max_words, other.max_words);
}

std::uint64_t Heap::kNextFree(const std::uint64_t start) const noexcept
{
    return std::bit_cast<std::uint64_t>(this->cells[start + NEXT_FREE]);
}

std::size_t Heap::kBlockEnd(const std::size_t block) const noexcept
{
    const auto next = block + 1;
    return next < this->block_starts.size() ? this->block_starts[next] : this->cells.size();
}

void Heap::kSetFreeLink(const std::uint64_t previous, const std::uint64_t next) noexcept
{
    if (previous == NO_FREE_BLOCK) {
        this->free_head = next;
    } else {
        this->cells[previous + NEXT_FREE] = std::bit_cast<std::int64_t>(next);
    }
}

void Heap::kWriteHeader(const std::size_t start, const std::uint64_t words, const std::uint64_t next,
                        const std::int64_t flags) noexcept
{
    this->cells[start + SIZE] = static_cast<std::int64_t>(words);
    this->cells[start + NEXT_FREE] = std::bit_cast<std::int64_t>(next);
    this->cells[start + FLAGS] = flags;
}

bool Heap::kGrow(const std::uint64_t extra)
{
    const auto start = this->cells.size();
    // Callers check that extra fits within max_words - start.
    const auto end = start + extra;
    try {
        this->retired_starts.resize(end, false);
        this->cells.resize(end, 0);
    } catch (const std::bad_alloc&) {
        // A failed cells.resize leaves cells intact. Drop only the newly added history bits.
        this->retired_starts.resize(start);
        return false;
    }
    return true;
}

void Heap::kClaim(const std::uint64_t start, const std::uint64_t words,
                  const std::uint64_t allocated_end) noexcept
{
    this->kWriteHeader(start, words, NO_FREE_BLOCK, USED);
    std::fill(this->retired_starts.begin() + start, this->retired_starts.begin() + allocated_end, false);
    std::ranges::fill(std::span(this->cells).subspan(start + HEADER_WORDS, words), 0);
}

std::expected<std::uint64_t, ErrorCode> Heap::alloc(const std::uint64_t words)
{
    if (this->max_words < HEADER_WORDS || words > this->max_words - HEADER_WORDS) {
        return std::unexpected(ErrorCode::RunHeapOom);
    }

    auto previous = NO_FREE_BLOCK;
    auto current = this->free_head;
    while (current != NO_FREE_BLOCK) {
        const auto capacity = static_cast<std::uint64_t>(this->cells[current + SIZE]);
        const auto next = this->kNextFree(current);
        if (words <= capacity) {
            const auto payload = current + HEADER_WORDS;
            auto allocated_end = payload + capacity;
            auto replacement = next;
            const auto excess = capacity - words;
            if (excess > HEADER_WORDS) {
                const auto residual = static_cast<std::size_t>(payload + words);
                if (this->block_starts.size() == this->block_starts.max_size()) {
                    return std::unexpected(ErrorCode::RunHeapOom);
                }
                // Insert the only potentially allocating metadata before touching headers or links.
                const auto position = std::ranges::lower_bound(this->block_starts, residual);
                try {
                    this->block_starts.insert(position, residual);
                } catch (const std::bad_alloc&) {
                    return std::unexpected(ErrorCode::RunHeapOom);
                }
                this->kWriteHeader(residual, excess - HEADER_WORDS, next, FREE);
                replacement = residual;
                allocated_end = residual;
            }

            this->kSetFreeLink(previous, replacement);
            this->kClaim(current, words, allocated_end);
            return HEAP_BASE + current;
        }
        previous = current;
        current = next;
    }

    const auto start = this->cells.size();
    if (!this->block_starts.empty()) {
        const auto last = this->block_starts.back();
        if (this->cells[last + FLAGS] == FREE) {
            // First Fit has already ruled out this block at its current physical size.
            const auto last_capacity = start - last - HEADER_WORDS;
            const auto extra = words - last_capacity;
            if (extra <= this->max_words - start) {
                if (!this->kGrow(extra)) {
                    return std::unexpected(ErrorCode::RunHeapOom);
                }

                // Physical offsets remain valid after either vector grows.
                previous = NO_FREE_BLOCK;
                for (auto block = this->free_head; block != last; block = this->kNextFree(block)) {
                    previous = block;
                }
                this->kSetFreeLink(previous, this->kNextFree(last));
                this->kClaim(last, words, this->cells.size());
                return HEAP_BASE + last;
            }
        }
    }

    const auto total = HEADER_WORDS + words;
    if (total > this->max_words - start || this->block_starts.size() == this->block_starts.max_size()) {
        return std::unexpected(ErrorCode::RunHeapOom);
    }
    try {
        this->block_starts.push_back(start);
    } catch (const std::bad_alloc&) {
        return std::unexpected(ErrorCode::RunHeapOom);
    }
    if (!this->kGrow(total)) {
        this->block_starts.pop_back();
        return std::unexpected(ErrorCode::RunHeapOom);
    }

    this->kWriteHeader(start, words, NO_FREE_BLOCK, USED);
    return HEAP_BASE + start;
}

std::expected<std::size_t, ErrorCode> Heap::kFindBlock(const std::uint64_t addr) const noexcept
{
    if (addr < HEAP_BASE || addr > HEAP_END || addr - HEAP_BASE >= this->cells.size()) {
        return std::unexpected(ErrorCode::RunBadAddress);
    }
    const auto start = static_cast<std::size_t>(addr - HEAP_BASE);
    const auto it = std::ranges::lower_bound(this->block_starts, start);
    if (it == this->block_starts.end() || *it != start) {
        return std::unexpected(ErrorCode::RunBadAddress);
    }
    return static_cast<std::size_t>(it - this->block_starts.begin());
}

std::expected<void, ErrorCode> Heap::freeBlock(const std::uint64_t addr)
{
    const auto block = this->kFindBlock(addr);
    if (!block || this->cells[this->block_starts[*block] + FLAGS] != USED) {
        if (addr >= HEAP_BASE && addr - HEAP_BASE < this->retired_starts.size() &&
            this->retired_starts[addr - HEAP_BASE]) {
            return std::unexpected(ErrorCode::RunDoubleFree);
        }
        return std::unexpected(ErrorCode::RunInvalidFree);
    }
    const auto index = *block;
    const auto start = this->block_starts[index];
    const auto right_start = this->kBlockEnd(index);
    const bool merge_left = index != 0 && this->cells[this->block_starts[index - 1] + FLAGS] == FREE;
    const bool merge_right = right_start < this->cells.size() && this->cells[right_start + FLAGS] == FREE;
    const auto first_index = index - merge_left;
    const auto last_index = index + merge_right;
    const auto merged_start = this->block_starts[first_index];
    const auto merged_end = this->kBlockEnd(last_index);

    if (merge_left || merge_right) {
        const auto left = merge_left ? merged_start : NO_FREE_BLOCK;
        const auto right = merge_right ? right_start : NO_FREE_BLOCK;
        auto remaining = static_cast<unsigned>(merge_left) + static_cast<unsigned>(merge_right);
        auto previous = NO_FREE_BLOCK;
        auto current = this->free_head;
        // Both neighbors were free before this call, so each appears once in the list.
        while (remaining != 0) {
            const auto next = this->kNextFree(current);
            if (current == left || current == right) {
                this->kSetFreeLink(previous, next);
                --remaining;
            } else {
                previous = current;
            }
            current = next;
        }
        // The leftmost header survives. Remove only the starts it absorbs.
        const auto begins = this->block_starts.begin();
        this->block_starts.erase(begins + first_index + 1, begins + last_index + 1);
    }

    // The address passed to FREE remains retired even when its header was absorbed.
    this->retired_starts[start] = true;
    const auto words = merged_end - merged_start - HEADER_WORDS;
    this->kWriteHeader(merged_start, words, this->free_head, FREE);
    this->free_head = merged_start;
    return {};
}

std::expected<std::uint64_t, ErrorCode> Heap::kBlockWords(const std::uint64_t addr) const noexcept
{
    const auto block = this->kFindBlock(addr);
    if (!block) {
        return std::unexpected(block.error());
    }
    const auto start = this->block_starts[*block];
    if (this->cells[start + FLAGS] != USED) {
        return std::unexpected(ErrorCode::RunBadAddress);
    }
    return static_cast<std::uint64_t>(this->cells[start + SIZE]);
}

std::expected<std::size_t, ErrorCode> Heap::kDataIndex(const std::uint64_t addr,
                                                      const std::uint64_t offset) const noexcept
{
    const auto words = this->kBlockWords(addr);
    if (!words || offset >= *words) {
        return std::unexpected(ErrorCode::RunBadAddress);
    }
    return static_cast<std::size_t>(addr - HEAP_BASE + HEADER_WORDS + offset);
}

std::expected<std::int64_t, ErrorCode> Heap::load(const std::uint64_t addr, const std::uint64_t offset) const
{
    const auto index = this->kDataIndex(addr, offset);
    if (!index) {
        return std::unexpected(index.error());
    }
    return this->cells[*index];
}

std::expected<void, ErrorCode> Heap::store(const std::uint64_t addr, const std::uint64_t offset,
                                         const std::int64_t value)
{
    const auto index = this->kDataIndex(addr, offset);
    if (!index) {
        return std::unexpected(index.error());
    }
    this->cells[*index] = value;
    return {};
}
