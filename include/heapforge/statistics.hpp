#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace heapforge {

// A snapshot of a heap. Byte counts come from the arenas; block sizes include
// their metadata.
struct Statistics {
    std::size_t reserved_bytes = 0;   // mapped from the kernel
    std::size_t allocated_bytes = 0;  // blocks in use, including those parked in thread caches
    std::size_t requested_bytes = 0;  // what callers asked for
    std::size_t cached_bytes = 0;     // usable bytes parked in thread caches
    std::size_t free_bytes = 0;       // sum of all free blocks
    std::size_t largest_free_block = 0;
    std::size_t free_blocks = 0;
    std::size_t live_blocks = 0;  // allocations not yet freed

    std::uint64_t allocation_count = 0;
    std::uint64_t deallocation_count = 0;
    std::uint64_t failed_allocations = 0;
    std::uint64_t invalid_frees = 0;
    std::uint64_t double_frees = 0;
    std::uint64_t corrupted_frees = 0;

    // Summed per arena, so with several arenas these are upper bounds.
    std::size_t peak_allocated_bytes = 0;
    std::size_t peak_reserved_bytes = 0;

    std::uint64_t lock_acquisitions = 0;
    std::uint64_t lock_contentions = 0;  // acquisitions that had to wait

    // Share of allocated memory that callers did not ask for: headers,
    // alignment padding and size-class rounding.
    double internal_fragmentation() const {
        return allocated_bytes == 0
                   ? 0.0
                   : 1.0 - static_cast<double>(requested_bytes) / static_cast<double>(allocated_bytes);
    }
    // Share of free memory that is not in the largest free block, that is, not
    // usable by one large request. 0 when nothing is free.
    double external_fragmentation() const {
        return free_bytes == 0 ? 0.0
                               : 1.0 - static_cast<double>(largest_free_block) / static_cast<double>(free_bytes);
    }
};

std::string to_json(const Statistics& statistics);

}  // namespace heapforge
