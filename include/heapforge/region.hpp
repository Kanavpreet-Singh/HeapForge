#pragma once

#include <cstddef>
#include <cstdint>

#include "heapforge/os_memory.hpp"
#include "heapforge/page_map.hpp"

namespace heapforge {

class Allocator;

// Sits at the start of every mapping, so the page map can lead from any
// address back to the allocator responsible for it.
struct alignas(16) Region {
    Allocator* owner;
    Region* next;
    Region* prev;
    std::size_t bytes;
};

// Page map entries are the region address with the arena index in the low bits,
// which are free because regions are granule aligned.
inline Region* region_of(void* entry) {
    return reinterpret_cast<Region*>(reinterpret_cast<std::uintptr_t>(entry) & ~(kGranule - 1));
}
inline unsigned arena_of(void* entry) {
    return static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(entry) & (kGranule - 1));
}

// The mappings belonging to one allocator. Unmaps whatever is left on destruction.
class RegionList {
public:
    RegionList(PageMap& pages, Allocator& owner) : pages_(pages), owner_(owner) {}
    ~RegionList();
    RegionList(const RegionList&) = delete;
    RegionList& operator=(const RegionList&) = delete;

    // `bytes` includes the header and is rounded up to whole granules.
    Region* create(std::size_t bytes) noexcept;
    void destroy(Region* region) noexcept;

    // The region of this list containing `address`, or nullptr.
    Region* find(const void* address) const noexcept;

    Region* first() const noexcept { return head_; }
    std::size_t reserved() const noexcept { return reserved_; }
    void set_arena(unsigned arena) noexcept { arena_ = arena; }

private:
    PageMap& pages_;
    Allocator& owner_;
    Region* head_ = nullptr;
    std::size_t reserved_ = 0;
    unsigned arena_ = 0;
};

}  // namespace heapforge
