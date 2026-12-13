#include "heapforge/heap.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <utility>

#include "heapforge/block_heap.hpp"
#include "heapforge/buddy.hpp"
#include "heapforge/slab.hpp"

namespace heapforge {

// Small blocks freed by a thread, kept for that thread's next allocations.
// Only the owning thread touches the bins; the counters are read by others.
struct Heap::ThreadCache {
    static constexpr std::size_t kMaxSize = 512;
    static constexpr std::size_t kBins = kMaxSize / kAlignment;
    static constexpr std::size_t kDepth = 32;
    static constexpr std::size_t kRefill = 16;

    struct Bin {
        std::uint32_t count = 0;
        std::array<void*, kDepth> items{};
    };

    std::array<Bin, kBins> bins;
    std::atomic<std::uint64_t> hits{0};   // allocations served without a lock
    std::atomic<std::uint64_t> frees{0};  // frees absorbed without a lock
    std::atomic<std::size_t> bytes{0};

    // Single writer, so a plain load and store is enough and far cheaper than a
    // locked read-modify-write.
    static void bump(std::atomic<std::uint64_t>& counter) {
        counter.store(counter.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }

    static std::size_t bin_of(std::size_t capacity) { return capacity / kAlignment - 1; }

    void put(Bin& bin, void* pointer, std::size_t capacity) {
        bin.items[bin.count++] = pointer;
        bytes.store(bytes.load(std::memory_order_relaxed) + capacity, std::memory_order_relaxed);
    }
    void* take(Bin& bin, std::size_t capacity) {
        bytes.store(bytes.load(std::memory_order_relaxed) - capacity, std::memory_order_relaxed);
        return bin.items[--bin.count];
    }
};

namespace {

// Lets an exiting thread find out whether a heap it cached blocks for still
// exists. Deliberately leaked: thread exit can run after static destructors.
struct Registry {
    std::mutex mutex;
    std::unordered_map<std::uint64_t, Heap*> live;
};
Registry& registry() {
    static Registry* instance = new Registry;
    return *instance;
}

struct CacheSlot {
    std::uint64_t heap_id;
    Heap::ThreadCache* cache;
};

struct ThreadCaches {
    std::vector<CacheSlot> slots;
    ~ThreadCaches() {
        std::lock_guard<std::mutex> guard(registry().mutex);
        for (const CacheSlot& slot : slots) {
            const auto heap = registry().live.find(slot.heap_id);
            if (heap != registry().live.end()) heap->second->retire(*slot.cache);
        }
    }
};
thread_local ThreadCaches t_caches;

std::atomic<std::uint64_t> g_next_heap_id{1};
std::atomic<unsigned> g_next_thread{0};

unsigned thread_index() {
    thread_local const unsigned index = g_next_thread.fetch_add(1, std::memory_order_relaxed);
    return index;
}

void abort_on_error(FreeResult result, const void* pointer) {
    const char* what = result == FreeResult::DoubleFree  ? "double free"
                       : result == FreeResult::Corrupted ? "heap corruption detected while freeing"
                                                         : "free of an invalid pointer";
    std::fprintf(stderr, "heapforge: %s: %p\n", what, pointer);
    std::abort();
}

constexpr unsigned kMaxArenas = 64;

}  // namespace

const char* to_string(Strategy strategy) noexcept {
    switch (strategy) {
        case Strategy::FirstFit: return "first-fit";
        case Strategy::BestFit: return "best-fit";
        case Strategy::WorstFit: return "worst-fit";
        case Strategy::Segregated: return "segregated";
        case Strategy::Buddy: return "buddy";
        case Strategy::Slab: return "slab";
    }
    return "unknown";
}

std::optional<Strategy> strategy_from_string(std::string_view name) noexcept {
    for (Strategy strategy : {Strategy::FirstFit, Strategy::BestFit, Strategy::WorstFit, Strategy::Segregated,
                              Strategy::Buddy, Strategy::Slab}) {
        if (name == to_string(strategy)) return strategy;
    }
    return std::nullopt;
}

std::unique_ptr<Allocator> make_allocator(Strategy strategy, PageMap& pages) {
    const auto fit = [&pages, strategy](FitPolicy policy) {
        return std::make_unique<BlockHeap>(pages, std::make_unique<SingleList>(policy), to_string(strategy));
    };
    switch (strategy) {
        case Strategy::FirstFit: return fit(FitPolicy::First);
        case Strategy::BestFit: return fit(FitPolicy::Best);
        case Strategy::WorstFit: return fit(FitPolicy::Worst);
        case Strategy::Segregated:
            return std::make_unique<BlockHeap>(pages, std::make_unique<SegregatedLists>(), to_string(strategy));
        case Strategy::Buddy: return std::make_unique<BuddyAllocator>(pages);
        case Strategy::Slab: return std::make_unique<SlabAllocator>(pages);
    }
    return nullptr;
}

Heap::Heap(HeapConfig config) : config_(config), id_(g_next_heap_id.fetch_add(1)) {
    config_.arenas = std::clamp(config_.arenas, 1u, kMaxArenas);
    if (config_.on_error == nullptr) config_.on_error = abort_on_error;
    if (config_.debug.enabled) config_.thread_cache = false;  // the checks need to see every call
    for (unsigned i = 0; i < config_.arenas; ++i) {
        auto arena = std::make_unique<Arena>();
        std::unique_ptr<Allocator> allocator = make_allocator(config_.strategy, pages_);
        if (config_.debug.enabled) {
            auto debug = std::make_unique<DebugAllocator>(pages_, std::move(allocator), config_.debug);
            arena->debug = debug.get();
            allocator = std::move(debug);
        }
        allocator->set_arena(i);
        arena->allocator = std::move(allocator);
        arenas_.push_back(std::move(arena));
    }
    std::lock_guard<std::mutex> guard(registry().mutex);
    registry().live.emplace(id_, this);
}

Heap::~Heap() {
    std::lock_guard<std::mutex> guard(registry().mutex);
    registry().live.erase(id_);
}

std::unique_lock<std::mutex> Heap::lock(const Arena& arena) noexcept {
    std::unique_lock<std::mutex> held(arena.mutex, std::try_to_lock);
    const bool contended = !held.owns_lock();
    if (contended) held.lock();
    ++arena.acquisitions;
    arena.contentions += contended;
    return held;
}

Heap::Arena& Heap::home_arena() noexcept {
    return *arenas_[arenas_.size() == 1 ? 0 : thread_index() % arenas_.size()];
}

Heap::Arena* Heap::arena_owning(const void* pointer) const noexcept {
    void* entry = pages_.find(pointer);
    return entry == nullptr ? nullptr : arenas_[arena_of(entry)].get();
}

void* Heap::allocate_locked(Arena& arena, std::size_t size) noexcept {
    void* pointer = arena.allocator->allocate(size);
    if (pointer == nullptr) return nullptr;
    const Usage usage = arena.allocator->usage();
    arena.peak_allocated = std::max(arena.peak_allocated, usage.allocated);
    arena.peak_reserved = std::max(arena.peak_reserved, usage.reserved);
    return pointer;
}

Heap::ThreadCache* Heap::thread_cache() noexcept {
    for (const CacheSlot& slot : t_caches.slots) {
        if (slot.heap_id == id_) return slot.cache;
    }
    auto cache = std::make_unique<ThreadCache>();
    ThreadCache* raw = cache.get();
    {
        std::lock_guard<std::mutex> guard(caches_mutex_);
        caches_.push_back(std::move(cache));
    }
    t_caches.slots.push_back({id_, raw});
    return raw;
}

void* Heap::allocate(std::size_t size) noexcept {
    Arena& arena = home_arena();
    if (config_.thread_cache && size <= ThreadCache::kMaxSize) {
        const std::size_t capacity = arena.allocator->good_size(size);
        if (capacity <= ThreadCache::kMaxSize) {
            ThreadCache& cache = *thread_cache();
            ThreadCache::Bin& bin = cache.bins[ThreadCache::bin_of(capacity)];
            if (bin.count != 0) {
                ThreadCache::bump(cache.hits);
                return cache.take(bin, capacity);
            }
            // Refill in a batch, so the next several requests need no lock.
            const auto held = lock(arena);
            void* result = allocate_locked(arena, capacity);
            if (result == nullptr) {
                ++arena.failures;
                return nullptr;
            }
            ++arena.allocations;
            while (bin.count + 1 < ThreadCache::kRefill) {
                void* extra = allocate_locked(arena, capacity);
                if (extra == nullptr) break;
                cache.put(bin, extra, capacity);
            }
            return result;
        }
    }
    const auto held = lock(arena);
    void* pointer = allocate_locked(arena, size);
    if (pointer == nullptr) ++arena.failures;
    else ++arena.allocations;
    return pointer;
}

void Heap::report(FreeResult result, const void* pointer) noexcept {
    auto& counter = result == FreeResult::DoubleFree  ? double_frees_
                    : result == FreeResult::Corrupted ? corrupted_frees_
                                                      : invalid_frees_;
    counter.fetch_add(1, std::memory_order_relaxed);
    config_.on_error(result, pointer);
}

void Heap::deallocate(void* pointer) noexcept {
    if (pointer == nullptr) return;
    Arena* arena = arena_owning(pointer);
    if (arena == nullptr) return report(FreeResult::InvalidPointer, pointer);

    if (config_.thread_cache) {
        // Reading a live block's size needs no lock: only its owner changes it.
        const std::size_t size = arena->allocator->usable_size(pointer);
        if (size != 0 && size <= ThreadCache::kMaxSize) {
            ThreadCache& cache = *thread_cache();
            const std::size_t index = ThreadCache::bin_of(size);
            ThreadCache::Bin& bin = cache.bins[index];
            const auto end = bin.items.begin() + bin.count;
            if (std::find(bin.items.begin(), end, pointer) != end) return report(FreeResult::DoubleFree, pointer);
            if (bin.count == ThreadCache::kDepth) {
                while (bin.count > ThreadCache::kDepth / 2) {
                    void* evicted = cache.take(bin, size);
                    Arena* home = arena_owning(evicted);
                    FreeResult result;
                    {
                        const auto held = lock(*home);
                        result = home->allocator->deallocate(evicted);
                    }
                    if (result != FreeResult::Ok) report(result, evicted);
                }
            }
            cache.put(bin, pointer, size);
            ThreadCache::bump(cache.frees);
            return;
        }
    }

    FreeResult result;
    {
        const auto held = lock(*arena);
        result = arena->allocator->deallocate(pointer);
        if (result == FreeResult::Ok) ++arena->deallocations;
    }
    if (result != FreeResult::Ok) report(result, pointer);
}

std::size_t Heap::usable_size(const void* pointer) const noexcept {
    const Arena* arena = arena_owning(pointer);
    if (arena == nullptr) return 0;
    const auto held = lock(*arena);
    return arena->allocator->usable_size(pointer);
}

void* Heap::reallocate(void* pointer, std::size_t new_size) noexcept {
    if (pointer == nullptr) return allocate(new_size);
    if (new_size == 0) {
        deallocate(pointer);
        return nullptr;
    }
    Arena* arena = arena_owning(pointer);
    std::size_t old_size = 0;
    if (arena != nullptr) {
        const auto held = lock(*arena);
        old_size = arena->allocator->usable_size(pointer);
        if (old_size != 0 && arena->allocator->resize(pointer, new_size)) {
            arena->peak_allocated = std::max(arena->peak_allocated, arena->allocator->usage().allocated);
            return pointer;
        }
    }
    if (old_size == 0) {
        report(FreeResult::InvalidPointer, pointer);
        return nullptr;
    }
    void* moved = allocate(new_size);
    if (moved == nullptr) return nullptr;
    std::memcpy(moved, pointer, std::min(old_size, new_size));
    deallocate(pointer);
    return moved;
}

void Heap::drain(ThreadCache& cache) noexcept {
    for (ThreadCache::Bin& bin : cache.bins) {
        while (bin.count != 0) {
            void* pointer = bin.items[--bin.count];
            Arena* arena = arena_owning(pointer);
            FreeResult result;
            {
                const auto held = lock(*arena);
                result = arena->allocator->deallocate(pointer);
            }
            if (result != FreeResult::Ok) report(result, pointer);
        }
    }
    cache.bytes.store(0, std::memory_order_relaxed);
}

void Heap::flush_thread_cache() noexcept {
    for (const CacheSlot& slot : t_caches.slots) {
        if (slot.heap_id == id_) drain(*slot.cache);
    }
}

void Heap::retire(ThreadCache& cache) noexcept {
    drain(cache);
    std::lock_guard<std::mutex> guard(caches_mutex_);
    retired_hits_ += cache.hits.load(std::memory_order_relaxed);
    retired_frees_ += cache.frees.load(std::memory_order_relaxed);
    std::erase_if(caches_, [&cache](const auto& owned) { return owned.get() == &cache; });
}

Statistics Heap::statistics() const {
    Statistics total;
    for (const auto& arena : arenas_) {
        const auto held = lock(*arena);
        const Usage usage = arena->allocator->usage();
        total.reserved_bytes += usage.reserved;
        total.allocated_bytes += usage.allocated;
        total.requested_bytes += usage.requested;
        total.allocation_count += arena->allocations;
        total.deallocation_count += arena->deallocations;
        total.failed_allocations += arena->failures;
        total.peak_allocated_bytes += arena->peak_allocated;
        total.peak_reserved_bytes += arena->peak_reserved;
        total.lock_acquisitions += arena->acquisitions;
        total.lock_contentions += arena->contentions;
        arena->allocator->walk([&total](const BlockInfo& block) {
            if (block.used) return;
            total.free_bytes += block.size;
            total.largest_free_block = std::max(total.largest_free_block, block.size);
            ++total.free_blocks;
        });
    }
    {
        std::lock_guard<std::mutex> guard(caches_mutex_);
        total.allocation_count += retired_hits_;
        total.deallocation_count += retired_frees_;
        for (const auto& cache : caches_) {
            total.allocation_count += cache->hits.load(std::memory_order_relaxed);
            total.deallocation_count += cache->frees.load(std::memory_order_relaxed);
            total.cached_bytes += cache->bytes.load(std::memory_order_relaxed);
        }
    }
    total.live_blocks = total.allocation_count - total.deallocation_count;
    total.invalid_frees = invalid_frees_.load(std::memory_order_relaxed);
    total.double_frees = double_frees_.load(std::memory_order_relaxed);
    total.corrupted_frees = corrupted_frees_.load(std::memory_order_relaxed);
    return total;
}

bool Heap::check(std::string& error) const {
    for (const auto& arena : arenas_) {
        const auto held = lock(*arena);
        if (!arena->allocator->check(error)) return false;
    }
    return true;
}

void Heap::walk(const BlockVisitor& visit) const {
    for (const auto& arena : arenas_) {
        const auto held = lock(*arena);
        arena->allocator->walk(visit);
    }
}

std::vector<LiveAllocation> Heap::leaks() const {
    std::vector<LiveAllocation> result;
    for (const auto& arena : arenas_) {
        if (arena->debug == nullptr) continue;
        const auto held = lock(*arena);
        const auto live = arena->debug->live_allocations();
        result.insert(result.end(), live.begin(), live.end());
    }
    return result;
}

}  // namespace heapforge
