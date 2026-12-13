#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>

#include "heapforge/heapforge.h"
#include "heapforge/heapforge.hpp"

namespace heapforge {
namespace {

std::mutex g_setup;
std::optional<HeapConfig> g_config;
std::atomic<Heap*> g_heap{nullptr};

bool flag(const char* name, bool fallback) {
    const char* value = std::getenv(name);
    return value == nullptr ? fallback : std::strcmp(value, "0") != 0;
}

HeapConfig from_environment() {
    HeapConfig config;
    config.arenas = std::min(std::max(std::thread::hardware_concurrency(), 1u), 8u);
    config.thread_cache = flag("HEAPFORGE_THREAD_CACHE", true);
    config.debug.enabled = flag("HEAPFORGE_DEBUG", false);
    if (const char* name = std::getenv("HEAPFORGE_STRATEGY")) {
        config.strategy = strategy_from_string(name).value_or(config.strategy);
    }
    if (const char* count = std::getenv("HEAPFORGE_ARENAS")) {
        config.arenas = static_cast<unsigned>(std::strtoul(count, nullptr, 10));
    }
    return config;
}

}  // namespace

bool configure(const HeapConfig& config) {
    std::lock_guard<std::mutex> guard(g_setup);
    if (g_heap.load(std::memory_order_acquire) != nullptr) return false;
    g_config = config;
    return true;
}

Heap& default_heap() {
    Heap* heap = g_heap.load(std::memory_order_acquire);
    if (heap != nullptr) return *heap;
    std::lock_guard<std::mutex> guard(g_setup);
    heap = g_heap.load(std::memory_order_relaxed);
    if (heap == nullptr) {
        // Never destroyed: blocks may be freed by static destructors.
        heap = new Heap(g_config ? *g_config : from_environment());
        g_heap.store(heap, std::memory_order_release);
    }
    return *heap;
}

void* allocate(std::size_t size) noexcept { return default_heap().allocate(size); }
void deallocate(void* pointer) noexcept { default_heap().deallocate(pointer); }
void* reallocate(void* pointer, std::size_t new_size) noexcept { return default_heap().reallocate(pointer, new_size); }
Statistics get_statistics() { return default_heap().statistics(); }

}  // namespace heapforge

extern "C" {

void* hf_malloc(size_t size) { return heapforge::allocate(size); }

void* hf_calloc(size_t count, size_t size) {
    if (size != 0 && count > SIZE_MAX / size) return nullptr;
    void* pointer = heapforge::allocate(count * size);
    // Reused blocks hold old data, so zero explicitly.
    if (pointer != nullptr) std::memset(pointer, 0, count * size);
    return pointer;
}

void* hf_realloc(void* pointer, size_t size) { return heapforge::reallocate(pointer, size); }
void hf_free(void* pointer) { heapforge::deallocate(pointer); }
size_t hf_usable_size(const void* pointer) { return heapforge::default_heap().usable_size(pointer); }

void hf_get_statistics(hf_statistics* out) {
    const heapforge::Statistics s = heapforge::get_statistics();
    *out = {s.reserved_bytes,   s.allocated_bytes,  s.requested_bytes,    s.free_bytes,
            s.largest_free_block, s.live_blocks,    s.allocation_count,   s.deallocation_count,
            s.failed_allocations};
}

}  // extern "C"
