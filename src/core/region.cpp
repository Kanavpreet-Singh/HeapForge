#include "heapforge/region.hpp"

#include <new>

namespace heapforge {

RegionList::~RegionList() {
    while (head_ != nullptr) destroy(head_);
}

Region* RegionList::create(std::size_t bytes) noexcept {
    bytes = align_up(bytes, kGranule);
    void* memory = map_pages(bytes);
    if (memory == nullptr) return nullptr;
    auto* region = ::new (memory) Region{&owner_, head_, nullptr, bytes};
    void* entry = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(region) | arena_);
    if (!pages_.set(memory, bytes, entry)) {
        unmap_pages(memory, bytes);
        return nullptr;
    }
    if (head_ != nullptr) head_->prev = region;
    head_ = region;
    reserved_ += bytes;
    return region;
}

void RegionList::destroy(Region* region) noexcept {
    if (region->prev != nullptr) region->prev->next = region->next;
    else head_ = region->next;
    if (region->next != nullptr) region->next->prev = region->prev;
    const std::size_t bytes = region->bytes;
    reserved_ -= bytes;
    pages_.clear(region, bytes);
    unmap_pages(region, bytes);
}

Region* RegionList::find(const void* address) const noexcept {
    auto* region = region_of(pages_.find(address));
    return region != nullptr && region->owner == &owner_ ? region : nullptr;
}

}  // namespace heapforge
