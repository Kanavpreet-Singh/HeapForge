#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "heapforge/allocator.hpp"
#include "heapforge/debug.hpp"
#include "heapforge/statistics.hpp"

namespace heapforge {

enum class Strategy { FirstFit, BestFit, WorstFit, Segregated, Buddy, Slab };

const char* to_string(Strategy strategy) noexcept;
std::optional<Strategy> strategy_from_string(std::string_view name) noexcept;
std::unique_ptr<Allocator> make_allocator(Strategy strategy, PageMap& pages);

// Called when a free is rejected. May be called from any thread.
using ErrorHandler = void (*)(FreeResult result, const void* pointer);

struct HeapConfig {
    Strategy strategy = Strategy::Segregated;
    unsigned arenas = 1;        // threads are spread over this many independently locked arenas
    bool thread_cache = false;  // per-thread free lists for small blocks; off in debug mode
    DebugOptions debug;
    ErrorHandler on_error = nullptr;  // null: report on stderr and abort
};

// A thread-safe heap: one strategy instance per arena, each behind its own
// mutex, with optional lock-free thread caches in front.
//
// Destroying a Heap releases all of its memory. No thread may be using it then.
class Heap {
public:
    explicit Heap(HeapConfig config = {});
    ~Heap();
    Heap(const Heap&) = delete;
    Heap& operator=(const Heap&) = delete;

    void* allocate(std::size_t size) noexcept;
    void deallocate(void* pointer) noexcept;  // null is ignored
    // Like realloc: null pointer allocates, size 0 frees, and on failure the old
    // block is left untouched.
    void* reallocate(void* pointer, std::size_t new_size) noexcept;
    std::size_t usable_size(const void* pointer) const noexcept;
    bool owns(const void* pointer) const noexcept { return pages_.find(pointer) != nullptr; }

    Statistics statistics() const;
    // Verifies every arena's invariants.
    bool check(std::string& error) const;
    // Visits every block of every arena while holding that arena's lock.
    void walk(const BlockVisitor& visit) const;
    // Debug mode only; empty otherwise.
    std::vector<LiveAllocation> leaks() const;

    // Returns the calling thread's cached blocks to their arenas.
    void flush_thread_cache() noexcept;

    const HeapConfig& config() const noexcept { return config_; }

    struct ThreadCache;  // internal
    void retire(ThreadCache& cache) noexcept;  // internal: a thread is exiting

private:
    struct alignas(64) Arena {
        mutable std::mutex mutex;
        std::unique_ptr<Allocator> allocator;
        DebugAllocator* debug = nullptr;
        // All guarded by mutex.
        std::uint64_t allocations = 0;
        std::uint64_t deallocations = 0;
        std::uint64_t failures = 0;
        std::size_t peak_allocated = 0;
        std::size_t peak_reserved = 0;
        mutable std::uint64_t acquisitions = 0;
        mutable std::uint64_t contentions = 0;
    };

    static std::unique_lock<std::mutex> lock(const Arena& arena) noexcept;
    Arena& home_arena() noexcept;
    Arena* arena_owning(const void* pointer) const noexcept;
    static void* allocate_locked(Arena& arena, std::size_t size) noexcept;
    void report(FreeResult result, const void* pointer) noexcept;
    ThreadCache* thread_cache() noexcept;
    void drain(ThreadCache& cache) noexcept;

    HeapConfig config_;
    PageMap pages_;
    std::vector<std::unique_ptr<Arena>> arenas_;
    const std::uint64_t id_;

    std::atomic<std::uint64_t> invalid_frees_{0};
    std::atomic<std::uint64_t> double_frees_{0};
    std::atomic<std::uint64_t> corrupted_frees_{0};

    mutable std::mutex caches_mutex_;
    std::vector<std::unique_ptr<ThreadCache>> caches_;
    // Totals of caches whose threads have exited.
    std::uint64_t retired_hits_ = 0;
    std::uint64_t retired_frees_ = 0;
};

}  // namespace heapforge
