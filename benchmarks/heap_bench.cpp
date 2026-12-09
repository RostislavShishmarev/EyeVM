#include "memory.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <random>
#include <string_view>
#include <vector>

constexpr std::uint64_t HEADER = 3;

struct Shape {
    std::uint64_t backing{};
    std::uint64_t metadata{};
    std::uint64_t headers{};
    std::uint64_t external_metadata{};
    std::uint64_t peak_bytes{};
    std::uint64_t tail{};
    std::uint64_t live{};
    std::uint64_t free{};
    std::uint64_t largest{};
    std::uint64_t top_words{};
    bool top_free{};
    std::uint64_t slack{};
    std::size_t blocks{};
};

struct HeapProbe {
    static Shape kShape(const Heap& heap)
    {
        Shape result;
        result.blocks = heap.block_starts.size();
        result.backing = heap.cells.size();
        result.tail = heap.max_words - result.backing;
        auto external = heap.block_starts.capacity() * sizeof(std::size_t);
        external += (heap.retired_starts.capacity() + 7) / 8;
        result.headers = result.blocks * HEADER * sizeof(std::int64_t);
        result.external_metadata = external;
        result.metadata = result.headers + external;
        result.peak_bytes = heap.cells.capacity() * sizeof(std::int64_t) + external;
        for (std::size_t i = 0; i < heap.block_starts.size(); ++i) {
            const auto start = heap.block_starts[i];
            const auto end = i + 1 == heap.block_starts.size() ? heap.cells.size() : heap.block_starts[i + 1];
            const auto capacity = end - start - HEADER;
            if (heap.cells[start + Heap::FLAGS] == Heap::FREE) {
                result.free += capacity;
                result.largest = std::max(result.largest, capacity);
                if (i + 1 == heap.block_starts.size()) {
                    result.top_free = true;
                    result.top_words = capacity;
                }
            } else {
                const auto words = static_cast<std::uint64_t>(heap.cells[start + Heap::SIZE]);
                result.live += words;
                result.slack += capacity - words;
            }
        }
        return result;
    }

    static std::uint64_t kSearch(const Heap& heap, const std::uint64_t words)
    {
        auto current = heap.free_head;
        std::uint64_t inspected{};
        while (current != Heap::NO_FREE_BLOCK) {
            const auto start = current;
            const auto capacity = static_cast<std::uint64_t>(heap.cells[start + Heap::SIZE]);
            ++inspected;
            if (words <= capacity) {
                break;
            }
            current = std::bit_cast<std::uint64_t>(heap.cells[start + Heap::NEXT_FREE]);
        }
        return inspected;
    }
};

namespace {

using Clock = std::chrono::steady_clock;
constexpr std::uint64_t SEED = 0xe1e80006u;
constexpr std::size_t SLOTS = 64;
constexpr std::size_t REPEATS = 5;

struct Event {
    std::size_t slot;
    std::uint64_t words{};
    bool allocation{};
    bool sample{true};
};

struct Trace {
    std::vector<Event> events;
    std::size_t cutoff{};
    std::size_t slots{};
};

Trace kCanonical()
{
    struct Block {
        std::uint64_t capacity;
        std::size_t request;
    };
    Trace trace;
    std::mt19937 engine(SEED);
    std::vector<Block> blocks;
    std::vector<std::size_t> live;
    std::vector<std::size_t> available;
    std::uint64_t grown{};
    for (std::uint32_t operation = 0; operation < 50'000; ++operation) {
        if (!live.empty() && engine() % 100 < 43) {
            const auto slot = engine() % live.size();
            const auto id = live[slot];
            trace.events.push_back({blocks[id].request});
            live.erase(live.begin() + slot);
            available.insert(available.begin(), id);
        } else {
            const auto words = std::uint64_t{1} + (engine() % 4 == 0 ? engine() % 64 : engine() % 8);
            const auto request = trace.slots++;
            trace.events.push_back({request, words, true});
            const auto spot = std::ranges::find_if(
                available, [&blocks, words](const std::size_t id) { return blocks[id].capacity >= words; });
            if (spot != available.end()) {
                const auto id = *spot;
                blocks[id].request = request;
                live.push_back(id);
                available.erase(spot);
            } else if (words + HEADER <= 1024 - grown) {
                live.push_back(blocks.size());
                blocks.push_back({words, request});
                grown += words + HEADER;
            } else {
                // A failed baseline request has no scheduled lifetime. Release it if another
                // allocator succeeds, after sampling the same logical step.
                trace.events.push_back({request, 0, false, false});
            }
        }
    }
    return trace;
}

Trace kTailGrowth()
{
    Trace trace;
    trace.slots = 2;
    trace.events.push_back({0, 120, true}); // Keep a live block before the growing tail.
    trace.events.push_back({1, 40, true});
    trace.events.push_back({1});
    trace.cutoff = trace.events.size();
    constexpr auto CAPACITY = 1024 - (120 + HEADER) - HEADER;
    for (std::uint64_t words = 41; words <= CAPACITY; ++words) {
        trace.events.push_back({1, words, true});
        trace.events.push_back({1});
    }
    return trace;
}

enum class Profile { Uniform, Random, Mixed, Churn, Pinned, Fragmented };

Trace kSized(const std::uint64_t limit, const Profile profile)
{
    Trace trace;
    trace.slots = SLOTS + 1;
    const auto typical = (limit * 88 / 100 - HEADER * SLOTS) / SLOTS;
    std::mt19937 engine(SEED + limit + static_cast<unsigned>(profile));
    for (std::size_t slot = 0; slot < SLOTS; ++slot) {
        auto words = typical;
        if (profile == Profile::Mixed || profile == Profile::Fragmented) {
            // Alternating small guards and larger blocks at approximately 88% occupancy.
            words = slot % 2 == 0 ? 2 * typical - typical / 4 : typical / 4;
        }
        trace.events.push_back({slot, words, true});
    }
    trace.cutoff = trace.events.size();
    const auto request = [&engine, typical, profile]() {
        if (profile == Profile::Uniform) {
            return typical;
        }
        if (profile == Profile::Mixed) {
            return engine() % 5 == 0 ? 3 * typical : std::max(std::uint64_t{1}, typical / 4);
        }
        return std::max(std::uint64_t{1}, (1 + engine() % (2 * typical)));
    };
    const auto rounds = limit >= 1'048'576 ? 500 : 1600;
    for (int round = 0; round < rounds; ++round) {
        if (profile == Profile::Fragmented && round % 25 == 0) {
            for (std::size_t slot = 0; slot < SLOTS; slot += 2) {
                trace.events.push_back({slot});
            }
            trace.events.push_back({SLOTS, typical * 3, true});
            trace.events.push_back({SLOTS});
            for (std::size_t slot = 0; slot < SLOTS; slot += 2) {
                trace.events.push_back(
                    {slot, round % 2 == 0 ? typical / 4 : typical * 2 - typical / 4, true});
            }
        } else if (profile == Profile::Churn) {
            const auto first = engine() % SLOTS;
            for (std::size_t i = 0; i < 4; ++i) {
                trace.events.push_back({(first + i) % SLOTS});
            }
            for (std::size_t i = 0; i < 4; ++i) {
                trace.events.push_back({(first + i) % SLOTS, request(), true});
            }
        } else {
            auto slot = engine() % SLOTS;
            if (profile == Profile::Pinned) {
                slot = (slot / 4) * 4 + 1 + engine() % 3;
            }
            if (profile == Profile::Fragmented) {
                slot -= slot % 2;
            }
            trace.events.push_back({slot});
            trace.events.push_back({slot, request(), true});
        }
    }
    return trace;
}

struct TailEvent {
    std::size_t step;
    std::uint64_t words;
    bool tail_eligible;
    bool grew;
};

struct Result {
    std::uint64_t success{};
    std::uint64_t failed{};
    std::uint64_t fragmented{};
    std::uint64_t fragmented_tail{};
    std::uint64_t reused{};
    std::uint64_t appended{};
    std::uint64_t splits{};
    std::uint64_t merges{};
    std::uint64_t coalesces{};
    std::uint64_t tail_growths{};
    std::uint64_t tail_eligible_failures{};
    std::uint64_t inspected{};
    std::uint64_t frees{};
    std::uint64_t samples{};
    std::uint64_t slack_sum{};
    std::uint64_t max_slack{};
    long double external_sum{};
    long double max_external{};
    std::uint64_t peak_metadata{};
    std::uint64_t peak_headers{};
    std::uint64_t peak_external_metadata{};
    std::uint64_t peak_bytes{};
    std::uint64_t peak_backing{};
    std::uint64_t tail_sum{};
    std::uint64_t free_sum{};
    std::uint64_t prefill_words{};
    std::uint64_t alloc_ns{};
    std::uint64_t free_ns{};
    std::uint64_t checksum{};
    std::vector<TailEvent> tail_events;
};

template <bool MEASURE>
Result kReplay(const Trace& trace, const std::uint64_t limit, const bool record_tail_events = false)
{
    Heap heap(limit);
    std::vector<std::uint64_t> slots(trace.slots);
    Result result;
    std::size_t step{};
    for (const auto& event : trace.events) {
        Shape before;
        if constexpr (!MEASURE) {
            before = HeapProbe::kShape(heap);
        }
        if (event.allocation) {
            if (slots[event.slot] != 0) {
                std::abort();
            }
            Clock::time_point start;
            if constexpr (MEASURE) {
                start = Clock::now();
            } else {
                result.inspected += HeapProbe::kSearch(heap, event.words);
            }
            const auto allocation = heap.alloc(event.words);
            if constexpr (MEASURE) {
                result.alloc_ns +=
                    std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
            }
            if (allocation) {
                ++result.success;
                slots[event.slot] = *allocation;
                if constexpr (!MEASURE) {
                    const auto after = HeapProbe::kShape(heap);
                    if (after.backing > before.backing) {
                        if (before.blocks == after.blocks) {
                            ++result.tail_growths;
                            ++result.reused;
                            if (record_tail_events) {
                                result.tail_events.push_back({step, event.words, true, true});
                            }
                        } else {
                            ++result.appended;
                        }
                    } else {
                        ++result.reused;
                        result.splits += after.blocks > before.blocks;
                    }
                }
            } else {
                if (allocation.error() != ErrorCode::RunHeapOom) {
                    std::abort();
                }
                ++result.failed;
                if constexpr (!MEASURE) {
                    result.fragmented += before.free >= event.words;
                    const auto tail_payload = before.tail >= HEADER ? before.tail - HEADER : 0;
                    result.fragmented_tail += before.free + tail_payload >= event.words;
                    const bool eligible = before.top_free && before.largest < event.words &&
                                          event.words - before.top_words <= before.tail;
                    result.tail_eligible_failures += eligible;
                    if (record_tail_events) {
                        result.tail_events.push_back({step, event.words, eligible, false});
                    }
                }
            }
        } else if (slots[event.slot] != 0) {
            Clock::time_point start;
            if constexpr (MEASURE) {
                start = Clock::now();
            }
            const auto freed = heap.freeBlock(slots[event.slot]);
            if constexpr (MEASURE) {
                result.free_ns +=
                    std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
            }
            if (!freed) {
                std::abort();
            }
            if constexpr (!MEASURE) {
                const auto removed = before.blocks - HeapProbe::kShape(heap).blocks;
                result.merges += removed;
                result.coalesces += removed != 0;
            }
            ++result.frees;
            slots[event.slot] = 0;
        }
        result.checksum = (result.checksum * 1099511628211ULL) ^ (slots[event.slot] + event.slot + step);
        if constexpr (!MEASURE) {
            if (event.sample) {
                const auto after = HeapProbe::kShape(heap);
                const auto external =
                    after.free == 0 ? 0.0L : 1.0L - static_cast<long double>(after.largest) / after.free;
                ++result.samples;
                result.slack_sum += after.slack;
                result.max_slack = std::max(result.max_slack, after.slack);
                result.external_sum += external;
                result.max_external = std::max(result.max_external, external);
                result.peak_metadata = std::max(result.peak_metadata, after.metadata);
                result.peak_headers = std::max(result.peak_headers, after.headers);
                result.peak_external_metadata =
                    std::max(result.peak_external_metadata, after.external_metadata);
                result.peak_bytes = std::max(result.peak_bytes, after.peak_bytes);
                result.peak_backing = std::max(result.peak_backing, after.backing);
                result.tail_sum += after.tail;
                result.free_sum += after.free;
                if (step + 1 == trace.cutoff) {
                    result.prefill_words = after.live;
                }
            }
        }
        ++step;
    }
    return result;
}

void kReport(const std::string_view version, const std::string_view name, const std::uint64_t limit,
             const Trace& trace)
{
    const auto reference = kReplay<false>(trace, limit, name == "canonical" || name == "tail_growth");
    static_cast<void>(kReplay<true>(trace, limit));
    std::array<std::uint64_t, REPEATS> allocation{};
    std::array<std::uint64_t, REPEATS> freeing{};
    for (std::size_t i = 0; i < REPEATS; ++i) {
        const auto timed = kReplay<true>(trace, limit);
        if (timed.checksum != reference.checksum || timed.success != reference.success ||
            timed.failed != reference.failed || timed.frees != reference.frees) {
            std::abort();
        }
        allocation[i] = timed.alloc_ns;
        freeing[i] = timed.free_ns;
    }
    std::ranges::sort(allocation);
    std::ranges::sort(freeing);
    const auto middle = REPEATS / 2;
    const auto speed = [](const std::uint64_t count, const std::uint64_t ns) {
        return ns == 0 ? 0.0L : 1.0e9L * count / ns;
    };
    std::cout << version << ',' << name << ',' << limit << ',' << reference.samples << ','
              << reference.prefill_words << ',' << reference.success << ',' << reference.failed << ','
              << reference.fragmented << ',' << reference.fragmented_tail << ',' << reference.reused << ','
              << reference.appended << ',' << reference.splits << ',' << reference.merges << ','
              << reference.inspected << ',' << reference.frees << ','
              << 1.0L * reference.slack_sum / reference.samples << ',' << reference.max_slack << ','
              << reference.external_sum / reference.samples << ',' << reference.max_external << ','
              << 1.0L * reference.free_sum / reference.samples << ','
              << 1.0L * reference.tail_sum / reference.samples << ',' << reference.peak_metadata << ','
              << reference.peak_bytes << ',' << reference.peak_backing << ',' << allocation.front() << ','
              << allocation[middle] << ',' << allocation.back() << ',' << freeing.front() << ','
              << freeing[middle] << ',' << freeing.back() << ','
              << speed(reference.success + reference.failed, allocation[middle]) << ','
              << speed(reference.frees, freeing[middle]) << ',' << reference.checksum << ','
              << reference.peak_headers << ',' << reference.peak_external_metadata << ','
              << reference.coalesces << ',' << reference.tail_growths << ','
              << reference.tail_eligible_failures << '\n';
    for (const auto& event : reference.tail_events) {
        std::clog << version << ',' << name << ',' << event.step << ',' << event.words << ','
                  << event.tail_eligible << ',' << event.grew << '\n';
    }
}

} // namespace

int main(const int argc, char** argv)
{
    if (argc != 2) {
        return 2;
    }
    std::cout << std::fixed << std::setprecision(6)
              << "variant,scenario,heap_words,samples,prefill_live_words,success,oom,external_oom,"
                 "external_oom_including_tail,reused,appended,splits,merged_boundaries,free_blocks_inspected,"
                 "frees,internal_mean_words,internal_peak_words,external_mean,external_peak,free_mean_words,"
                 "tail_mean_words,peak_metadata_bytes,peak_reserved_bytes,peak_backing_words,alloc_min_ns,"
                 "alloc_median_ns,alloc_max_ns,free_min_ns,free_median_ns,free_max_ns,alloc_per_s,free_per_s,"
                 "checksum,peak_header_bytes,peak_external_metadata_bytes,coalesce_calls,tail_growths,"
                 "tail_eligible_oom\n";
    const std::string_view version = argv[1];
    kReport(version, "canonical", 1024, kCanonical());
    kReport(version, "tail_growth", 1024, kTailGrowth());
    constexpr std::array NAMES{"uniform", "random", "mixed", "churn", "pinned", "fragmented"};
    for (const std::uint64_t kib : {8, 128, 1024, 8192, 131072}) {
        const auto limit = kib * 1024 / sizeof(std::int64_t);
        for (std::size_t i = 0; i < NAMES.size(); ++i) {
            kReport(version, NAMES[i], limit, kSized(limit, static_cast<Profile>(i)));
        }
    }
}
