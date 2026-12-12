#include "check.hpp"
#include "heap_invariants.hpp"
#include "memory.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <random>
#include <set>
#include <utility>
#include <vector>

namespace {

void kTestSplitAndFirstFit()
{
    Heap heap(106);
    const auto original = heap.alloc(100);
    CHECK(original && *original == HEAP_BASE);
    CHECK(heap.store(*original, 0, 77));
    CHECK(heap.store(*original, 90, 91));
    CHECK(heap.freeBlock(*original));

    const auto first = heap.alloc(20);
    const auto second = heap.alloc(50);
    CHECK(first && *first == *original);
    CHECK(second && *second == *first + 23);
    CHECK(heap.load(*first, 0) == 0 && heap.load(*second, 49) == 0);
    const auto third = heap.alloc(24);
    CHECK(third && *third == *second + 53);
    CHECK(!heap.alloc(1)); // The remaining three words cannot make a one-word block.
    CHECK(heap.kBlockWords(*third) == 24);
    CHECK(!heap.store(*third, 24, 1));

    Heap moved(std::move(heap));
    CHECK(moved.load(*second, 49) == 0);
    CHECK(heap.alloc(0) == HEAP_BASE);
    Heap assigned(3);
    assigned = std::move(moved);
    CHECK(assigned.load(*second, 49) == 0);

    Heap candidates(18);
    const auto bigger = candidates.alloc(6);
    const auto guard = candidates.alloc(1);
    const auto smaller = candidates.alloc(2);
    CHECK(bigger && guard && smaller);
    CHECK(candidates.store(*guard, 0, 313));
    CHECK(candidates.freeBlock(*bigger));
    CHECK(candidates.freeBlock(*smaller));
    CHECK(candidates.alloc(3) == bigger); // The head is too small, skip it.
    CHECK(candidates.alloc(2) == smaller);
    CHECK(candidates.load(*guard, 0) == 313);
}

void kTestSplitThreshold()
{
    for (const auto extra : {0u, 3u, 4u}) {
        Heap heap(6 + extra);
        const auto initial = heap.alloc(3 + extra);
        CHECK(initial && heap.freeBlock(*initial));
        const auto first = heap.alloc(3);
        CHECK(first == initial);
        if (extra == 4) {
            const auto never_issued = heap.freeBlock(*first + 6);
            CHECK(!never_issued && never_issued.error() == ErrorCode::RunBadAddress);
            const auto residual = heap.alloc(1);
            CHECK(residual == *first + 6);
            CHECK(heap.load(*residual, 0) == 0);
        } else {
            CHECK(!heap.alloc(0));
        }
    }

    Heap heap(9);
    const auto initial = heap.alloc(6);
    CHECK(initial && heap.freeBlock(*initial));
    const auto empty = heap.alloc(0);
    const auto residual = heap.alloc(3);
    CHECK(empty == initial && residual == *initial + 3);
    CHECK(!heap.load(*empty, 0));
}

void kTestErrors()
{
    Heap heap(9);
    const auto first = heap.alloc(0);
    CHECK(first == HEAP_BASE);
    CHECK(heap.kBlockWords(*first) == 0);
    CHECK(!heap.load(*first, 0));
    const auto second = heap.alloc(3);
    CHECK(second == HEAP_BASE + 3);
    for (const auto address : {GLOBALS_BASE, STACK_BASE, *first + 1, *second + 3, HEAP_END, HEAP_END + 1}) {
        const auto freed = heap.freeBlock(address);
        CHECK(!freed && freed.error() == ErrorCode::RunBadAddress);
        CHECK(!heap.load(address, 0));
        CHECK(!heap.store(address, 0, 7));
    }
    CHECK(!heap.store(*second, 3, 5));
    CHECK(!heap.load(*second, std::numeric_limits<std::uint64_t>::max()));

    CHECK(heap.freeBlock(*second));
    const auto twice = heap.freeBlock(*second);
    CHECK(!twice && twice.error() == ErrorCode::RunDoubleFree);
    CHECK(!heap.load(*second, 0));
    CHECK(!heap.store(*second, 0, 7));
    CHECK(!heap.kBlockWords(*second));
    CHECK(heap.alloc(3) == second);

    const auto huge = heap.alloc(std::numeric_limits<std::uint64_t>::max());
    CHECK(!huge && huge.error() == ErrorCode::RunHeapOom);
    Heap too_small(2);
    CHECK(!too_small.alloc(0));
}

void kTestCoalesceAndRetirement()
{
    Heap heap(106);
    const auto a = heap.alloc(40);
    const auto b = heap.alloc(60);
    CHECK(a && b);
    CHECK(heap.store(*b, 0, 123));
    CHECK(heap.freeBlock(*a) && heap.freeBlock(*b));
    const auto twice = heap.freeBlock(*b);
    CHECK(!twice && twice.error() == ErrorCode::RunDoubleFree);
    CHECK(!heap.load(*b, 0) && !heap.store(*b, 0, 4) && !heap.kBlockWords(*b));

    const auto wide = heap.alloc(90);
    CHECK(wide == a && heap.load(*wide, 43) == 0);
    const auto inside_live = heap.freeBlock(*b);
    CHECK(!inside_live && inside_live.error() == ErrorCode::RunBadAddress);
    CHECK(heap.freeBlock(*wide));

    const auto first = heap.alloc(40);
    const auto reissued = heap.alloc(60);
    CHECK(first == a && reissued == b && heap.load(*reissued, 0) == 0);
    CHECK(heap.freeBlock(*reissued));
    CHECK(heap.freeBlock(*first));

    // If splitting creates a free header at a retired offset, it is still retired.
    const auto small = heap.alloc(40);
    CHECK(small == a);
    const auto residual = heap.freeBlock(*b);
    CHECK(!residual && residual.error() == ErrorCode::RunDoubleFree);
    CHECK(heap.alloc(60) == b);
}

void kTestCoalesceOrders()
{
    std::array<std::size_t, 3> order{0, 1, 2};
    do {
        Heap heap(36);
        std::array<std::uint64_t, 3> addresses{};
        for (auto& address : addresses) {
            const auto allocated = heap.alloc(6);
            CHECK(allocated);
            address = *allocated;
        }
        const auto guard = heap.alloc(6);
        CHECK(guard && heap.store(*guard, 0, 45) && heap.store(*guard, 5, 95));
        for (const auto index : order) {
            CHECK(heap.freeBlock(addresses[index]));
        }
        for (const auto address : addresses) {
            const auto error = heap.freeBlock(address);
            CHECK(!error && error.error() == ErrorCode::RunDoubleFree);
            CHECK(!heap.load(address, 0));
        }
        CHECK(heap.alloc(24) == HEAP_BASE);
        CHECK(heap.load(*guard, 0) == 45 && heap.load(*guard, 5) == 95);
    } while (std::ranges::next_permutation(order).found);

    Heap empty(9);
    const auto first = empty.alloc(0);
    const auto second = empty.alloc(0);
    const auto third = empty.alloc(0);
    CHECK(first && second && third);
    CHECK(empty.freeBlock(*first) && empty.freeBlock(*third) && empty.freeBlock(*second));
    const auto twice = empty.freeBlock(*second);
    CHECK(!twice && twice.error() == ErrorCode::RunDoubleFree);
    CHECK(empty.alloc(6) == first);

    Heap separated(21);
    const auto a = separated.alloc(5);
    const auto guard = separated.alloc(2);
    const auto b = separated.alloc(5);
    CHECK(a && guard && b);
    CHECK(separated.store(*guard, 0, 8));
    CHECK(separated.freeBlock(*a) && separated.freeBlock(*b));
    const auto fragmented = separated.alloc(6);
    CHECK(!fragmented && fragmented.error() == ErrorCode::RunHeapOom);
    CHECK(separated.load(*guard, 0) == 8);
}

void kTestGrowFreedTail()
{
    Heap heap(100);
    const auto old = heap.alloc(40);
    CHECK(old && heap.store(*old, 0, 75) && heap.store(*old, 39, -21));
    CHECK(heap.freeBlock(*old));

    const auto expanded = heap.alloc(90);
    CHECK(expanded && *expanded == *old);
    CHECK(heap.kBlockWords(*expanded) == 90 && !heap.load(*expanded, 90));
    for (std::uint64_t i = 0; i < 90; ++i) {
        CHECK(heap.load(*expanded, i) == 0);
    }
    CHECK(heap.freeBlock(*expanded));
    const auto twice = heap.freeBlock(*expanded);
    CHECK(!twice && twice.error() == ErrorCode::RunDoubleFree);
    const auto largest = heap.alloc(97);
    CHECK(largest && *largest == *old && heap.store(*largest, 96, 123));
    CHECK(!heap.alloc(0) && heap.load(*largest, 96) == 123);
    CHECK(heap.freeBlock(*largest));
    const auto too_big = heap.alloc(98);
    CHECK(!too_big && too_big.error() == ErrorCode::RunHeapOom);
    CHECK(heap.alloc(97) == HEAP_BASE);
}

void kTestGrowTailListOrder()
{
    Heap heap(100);
    const auto first = heap.alloc(5);
    const auto guard = heap.alloc(4);
    const auto last = heap.alloc(40);
    CHECK(first && guard && last);
    CHECK(heap.store(*guard, 0, 99) && heap.store(*guard, 3, 92));
    CHECK(heap.freeBlock(*last) && heap.freeBlock(*first)); // The tail is not the head.
    const auto too_big = heap.alloc(83);
    CHECK(!too_big && too_big.error() == ErrorCode::RunHeapOom);
    const auto expanded = heap.alloc(82);
    CHECK(expanded && *expanded == *last);
    CHECK(heap.alloc(5) == first);
    CHECK(heap.load(*guard, 0) == 99 && heap.load(*guard, 3) == 92);
    CHECK(heap.load(*expanded, 81) == 0);

    Heap used_tail(100);
    const auto live = used_tail.alloc(40);
    CHECK(live && used_tail.store(*live, 39, 171));
    const auto unavailable = used_tail.alloc(55);
    CHECK(!unavailable && unavailable.error() == ErrorCode::RunHeapOom);
    const auto appended = used_tail.alloc(54);
    CHECK(appended && *appended == *live + 43 && used_tail.load(*live, 39) == 171);

    Heap first_fit(120);
    const auto large = first_fit.alloc(40);
    const auto separator = first_fit.alloc(4);
    const auto small_tail = first_fit.alloc(10);
    CHECK(large && separator && small_tail);
    CHECK(first_fit.freeBlock(*large) && first_fit.freeBlock(*small_tail));
    CHECK(first_fit.alloc(35) == large); // A fitting block takes precedence over extension.
    CHECK(first_fit.alloc(67) == small_tail);
}

void kTestGrowTailAfterReshaping()
{
    Heap merged(100);
    const auto left = merged.alloc(20);
    const auto right = merged.alloc(20);
    CHECK(left && right && merged.freeBlock(*left) && merged.freeBlock(*right));
    const auto retired = merged.freeBlock(*right);
    CHECK(!retired && retired.error() == ErrorCode::RunDoubleFree);
    const auto expanded = merged.alloc(90);
    CHECK(expanded && *expanded == *left);
    const auto inside = merged.freeBlock(*right);
    CHECK(!inside && inside.error() == ErrorCode::RunBadAddress);
    CHECK(!merged.load(*right, 0) && !merged.store(*right, 0, 4));
    CHECK(merged.load(*expanded, 20) == 0 && merged.load(*expanded, 89) == 0);
    CHECK(merged.freeBlock(*expanded));
    const auto prefix = merged.alloc(20);
    const auto residual = merged.alloc(30);
    CHECK(prefix && residual && *prefix == *left && *residual == *right);
    CHECK(merged.freeBlock(*prefix) && merged.freeBlock(*residual));
    CHECK(merged.alloc(97) == left);

    Heap split(100);
    const auto original = split.alloc(60);
    CHECK(original && split.freeBlock(*original));
    const auto kept = split.alloc(20);
    CHECK(kept && split.store(*kept, 19, 51));
    const auto grown_residual = split.alloc(74);
    CHECK(grown_residual && *grown_residual == *kept + 23);
    CHECK(split.load(*grown_residual, 73) == 0 && split.load(*kept, 19) == 51);

    Heap empty(100);
    const auto zero = empty.alloc(0);
    CHECK(zero && empty.freeBlock(*zero));
    const auto nonempty = empty.alloc(97);
    CHECK(nonempty && *nonempty == *zero && empty.load(*nonempty, 96) == 0);
}

void kTestRandomMemory()
{
    struct Block {
        std::size_t begin;
        std::size_t end;
        std::vector<std::int64_t> expected;
    };
    struct Run {
        std::size_t begin;
        std::size_t end;
    };
    constexpr std::array SEEDS{0xe1e2027u,  0xe1e90001u, 0xe1e90002u, 0xe1e90003u,
                               0xe1e90004u, 0xe1e90005u, 0xe1e90006u, 0xe1e90007u};
    constexpr std::size_t LIMIT = 300;
    constexpr std::size_t HEADER = 3;
    constexpr std::uint32_t STEPS = 16000;
    for (const auto seed : SEEDS) {
        Heap heap(LIMIT);
        std::mt19937 engine(seed);
        std::array<bool, LIMIT> occupied{};
        std::size_t backing{};
        std::vector<Block> live;
        std::set<std::size_t> retired;
        std::vector<std::size_t> freed_history;
        const auto check_words = [&heap, &live, seed](const std::uint32_t step) {
            for (const auto& block : live) {
                const auto address = HEAP_BASE + block.begin;
                CHECK_SEEDED(heap.kBlockWords(address) == block.expected.size(), seed, step);
                for (std::size_t i = 0; i < block.expected.size(); ++i) {
                    CHECK_SEEDED(heap.load(address, i) == block.expected[i], seed, step);
                }
            }
        };
        const auto allocate = [&](const std::size_t words, const std::uint32_t step) {
            // Derive maximal free runs from a cell-occupancy model. The model has
            // no headers, links or operations on neighboring block records.
            std::vector<Run> free;
            for (std::size_t i = 0; i < backing;) {
                if (occupied[i]) {
                    ++i;
                    continue;
                }
                const auto begin = i;
                do {
                    ++i;
                } while (i < backing && !occupied[i]);
                free.push_back({begin, i});
            }
            const auto need = words + HEADER;
            const auto fits = [need](const Run& run) { return run.end - run.begin >= need; };
            const bool can_reuse = std::ranges::any_of(free, fits);
            const bool can_expand =
                !free.empty() && free.back().end == backing && need <= LIMIT - free.back().begin;
            const bool can_append = need <= LIMIT - backing;
            const auto address = heap.alloc(words);
            if (!can_reuse && !can_expand && !can_append) {
                CHECK_SEEDED(!address && address.error() == ErrorCode::RunHeapOom, seed, step);
                check_words(step);
                return;
            }

            CHECK_SEEDED(address && *address >= HEAP_BASE && *address < HEAP_BASE + LIMIT, seed, step);
            const auto start = static_cast<std::size_t>(*address - HEAP_BASE);
            auto end = start + need;
            if (can_reuse) {
                const auto run = std::ranges::find(free, start, &Run::begin);
                CHECK_SEEDED(run != free.end() && fits(*run), seed, step);
                if (run->end - end <= HEADER) {
                    end = run->end;
                }
            } else if (can_expand) {
                CHECK_SEEDED(start == free.back().begin && end > backing, seed, step);
            } else {
                CHECK_SEEDED(start == backing, seed, step);
            }
            CHECK_SEEDED(end <= LIMIT && heap.kBlockWords(*address) == words, seed, step);
            for (auto i = start; i < end; ++i) {
                CHECK_SEEDED(!occupied[i], seed, step);
                occupied[i] = true;
            }
            for (std::size_t i = 0; i < words; ++i) {
                CHECK_SEEDED(heap.load(*address, i) == 0, seed, step);
            }
            CHECK_SEEDED(!heap.store(*address, words, 1), seed, step);
            retired.erase(retired.lower_bound(start), retired.lower_bound(end));
            backing = std::max(backing, end);
            live.push_back({start, end, std::vector<std::int64_t>(words)});
        };
        const auto release = [&](const std::size_t index, const std::uint32_t step) {
            const auto& block = live[index];
            const auto address = HEAP_BASE + block.begin;
            CHECK_SEEDED(heap.freeBlock(address), seed, step);
            CHECK_SEEDED(!heap.load(address, 0), seed, step);
            const auto twice = heap.freeBlock(address);
            CHECK_SEEDED(!twice && twice.error() == ErrorCode::RunDoubleFree, seed, step);
            std::fill(occupied.begin() + block.begin, occupied.begin() + block.end, false);
            retired.insert(block.begin);
            freed_history.push_back(block.begin);
            live.erase(live.begin() + index);
        };

        allocate(40, 0);
        release(0, 1);
        allocate(90, 2);
        for (std::uint32_t step = 3; step < STEPS; ++step) {
            const auto action = engine() % 5;
            if (live.empty() || action <= 1) {
                const auto size = engine() % 4 == 0 ? engine() % (LIMIT + 1) : engine() % 32;
                allocate(size, step);
            } else if (action == 2) {
                release(engine() % live.size(), step);
            } else if (action == 3 && !freed_history.empty()) {
                const auto start = freed_history[engine() % freed_history.size()];
                if (std::ranges::find(live, start, &Block::begin) == live.end()) {
                    const auto stale = heap.freeBlock(HEAP_BASE + start);
                    const auto error =
                        retired.contains(start) ? ErrorCode::RunDoubleFree : ErrorCode::RunBadAddress;
                    CHECK_SEEDED(!stale && stale.error() == error, seed, step);
                    CHECK_SEEDED(!heap.load(HEAP_BASE + start, 0), seed, step);
                }
            } else {
                auto& block = live[engine() % live.size()];
                if (!block.expected.empty()) {
                    const auto offset = engine() % block.expected.size();
                    const auto address = HEAP_BASE + block.begin;
                    CHECK_SEEDED(heap.load(address, offset) == block.expected[offset], seed, step);
                    const auto value = static_cast<std::int64_t>(engine());
                    CHECK_SEEDED(heap.store(address, offset, value), seed, step);
                    block.expected[offset] = value;
                }
            }
            CHECK_SEEDED(HeapProbe::valid(heap), seed, step);
        }
        check_words(STEPS);
        while (!live.empty()) {
            release(live.size() - 1, STEPS);
            CHECK_SEEDED(HeapProbe::valid(heap), seed, STEPS);
        }
    }
}

} // namespace

int main()
{
    kTestSplitAndFirstFit();
    kTestSplitThreshold();
    kTestErrors();
    kTestCoalesceAndRetirement();
    kTestCoalesceOrders();
    kTestGrowFreedTail();
    kTestGrowTailListOrder();
    kTestGrowTailAfterReshaping();
    kTestRandomMemory();
}
