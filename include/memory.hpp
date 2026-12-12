#ifndef EYEVM_MEMORY_HPP
#define EYEVM_MEMORY_HPP

#include "errors.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <vector>

inline constexpr std::uint64_t GLOBALS_BASE = 0x0000'0000'0000'0000;
inline constexpr std::uint64_t GLOBALS_END = 0x0000'00ff'ffff'ffff;
inline constexpr std::uint64_t STACK_BASE = 0x0001'0000'0000'0000;
inline constexpr std::uint64_t STACK_END = 0x0001'00ff'ffff'ffff;
inline constexpr std::uint64_t HEAP_BASE = 0x0002'0000'0000'0000;
inline constexpr std::uint64_t HEAP_END = 0x0002'ffff'ffff'ffff;
inline constexpr std::uint64_t DEFAULT_HEAP_WORDS = 16'777'216;

class Heap {
  public:
    explicit Heap(std::uint64_t max_words = DEFAULT_HEAP_WORDS) noexcept;
    Heap(const Heap&) = delete;
    Heap& operator=(const Heap&) = delete;
    Heap(Heap&& other) noexcept;
    Heap& operator=(Heap&& other) noexcept;

    std::expected<std::uint64_t, ErrorCode> alloc(std::uint64_t words);
    std::expected<void, ErrorCode> freeBlock(std::uint64_t addr);
    std::expected<std::int64_t, ErrorCode> load(std::uint64_t addr, std::uint64_t offset) const;
    std::expected<void, ErrorCode> store(std::uint64_t addr, std::uint64_t offset, std::int64_t value);
    std::expected<std::uint64_t, ErrorCode> kBlockWords(std::uint64_t addr) const noexcept;

  private:
    friend struct HeapProbe; // Reads allocator metadata outside timed benchmark intervals.

    // SIZE is the logical user size for a live block and physical capacity for a free one.
    static constexpr std::uint64_t HEADER_WORDS = 3;
    static constexpr std::uint64_t SIZE = 0;
    static constexpr std::uint64_t NEXT_FREE = 1;
    static constexpr std::uint64_t FLAGS = 2;
    static constexpr std::uint64_t NO_FREE_BLOCK = std::numeric_limits<std::uint64_t>::max();
    static constexpr std::int64_t FREE = 0;
    static constexpr std::int64_t USED = 1;

    std::expected<std::size_t, ErrorCode> kFindBlock(std::uint64_t addr) const noexcept;
    std::expected<std::size_t, ErrorCode> kDataIndex(std::uint64_t addr, std::uint64_t offset) const noexcept;
    std::uint64_t kNextFree(std::uint64_t start) const noexcept;
    std::size_t kBlockEnd(std::size_t block) const noexcept;
    void kSetFreeLink(std::uint64_t previous, std::uint64_t next) noexcept;
    void kWriteHeader(std::size_t start, std::uint64_t words, std::uint64_t next,
                      std::int64_t flags) noexcept;
    bool kGrow(std::uint64_t extra);
    void kClaim(std::uint64_t start, std::uint64_t words, std::uint64_t allocated_end) noexcept;
    void kSwap(Heap& other) noexcept;

    std::vector<std::int64_t> cells;
    std::vector<std::size_t> block_starts;
    std::vector<bool> retired_starts;
    std::uint64_t free_head{NO_FREE_BLOCK};
    std::uint64_t max_words;
};

#endif
