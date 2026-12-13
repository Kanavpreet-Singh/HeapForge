#pragma once

#include <cstddef>

namespace heapforge {

// Mappings are aligned to, and sized in multiples of, one granule.
inline constexpr std::size_t kGranuleShift = 16;
inline constexpr std::size_t kGranule = std::size_t{1} << kGranuleShift;

constexpr std::size_t align_up(std::size_t value, std::size_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

// Returns zeroed, granule-aligned memory from the kernel, or nullptr.
// `bytes` is rounded up to a whole number of granules.
void* map_pages(std::size_t bytes) noexcept;
void unmap_pages(void* base, std::size_t bytes) noexcept;

}  // namespace heapforge
