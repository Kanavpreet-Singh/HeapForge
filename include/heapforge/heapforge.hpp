#pragma once

#include <cstddef>

#include "heapforge/heap.hpp"
#include "heapforge/statistics.hpp"

// The process-wide heap.
//
// It is created on first use. Unless configure() is called before then, it is
// set up from the environment:
//   HEAPFORGE_STRATEGY      first-fit, best-fit, worst-fit, segregated (default), buddy, slab
//   HEAPFORGE_ARENAS        number of arenas (default: hardware threads, at most 8)
//   HEAPFORGE_THREAD_CACHE  0 to disable
//   HEAPFORGE_DEBUG         1 to enable checking
namespace heapforge {

// Returns false, changing nothing, if the heap already exists.
bool configure(const HeapConfig& config);
Heap& default_heap();

void* allocate(std::size_t size) noexcept;
void deallocate(void* pointer) noexcept;
void* reallocate(void* pointer, std::size_t new_size) noexcept;
Statistics get_statistics();

}  // namespace heapforge
