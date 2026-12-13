#include "heapforge/page_map.hpp"

#include <cstdint>
#include <new>

#include "heapforge/os_memory.hpp"

namespace heapforge {
namespace {

// Freshly mapped pages are zero, which is the empty state of both node types.
template <typename Node>
Node* child(std::atomic<Node*>& slot, bool create) noexcept {
    Node* node = slot.load(std::memory_order_acquire);
    if (node != nullptr || !create) return node;
    void* memory = map_pages(sizeof(Node));
    if (memory == nullptr) return nullptr;
    Node* fresh = ::new (memory) Node;
    if (slot.compare_exchange_strong(node, fresh, std::memory_order_acq_rel)) return fresh;
    unmap_pages(memory, sizeof(Node));  // another thread installed one first
    return node;
}

}  // namespace

PageMap::~PageMap() {
    for (auto& mid_slot : root_) {
        Mid* mid = mid_slot.load(std::memory_order_relaxed);
        if (mid == nullptr) continue;
        for (auto& leaf_slot : mid->leaf) unmap_pages(leaf_slot.load(std::memory_order_relaxed), sizeof(Leaf));
        unmap_pages(mid, sizeof(Mid));
    }
}

std::atomic<void*>* PageMap::slot(std::size_t granule, bool create) noexcept {
    const std::size_t root_index = granule >> (kMidBits + kLeafBits);
    if (root_index >= (1u << kRootBits)) return nullptr;
    Mid* mid = child(root_[root_index], create);
    if (mid == nullptr) return nullptr;
    Leaf* leaf = child(mid->leaf[(granule >> kLeafBits) & ((1u << kMidBits) - 1)], create);
    if (leaf == nullptr) return nullptr;
    return &leaf->owner[granule & ((1u << kLeafBits) - 1)];
}

bool PageMap::set(const void* base, std::size_t bytes, void* owner) noexcept {
    const std::size_t first = reinterpret_cast<std::uintptr_t>(base) >> kGranuleShift;
    const std::size_t count = align_up(bytes, kGranule) >> kGranuleShift;
    for (std::size_t i = 0; i < count; ++i) {
        std::atomic<void*>* entry = slot(first + i, true);
        if (entry == nullptr) {
            clear(base, i * kGranule);
            return false;
        }
        entry->store(owner, std::memory_order_release);
    }
    return true;
}

void PageMap::clear(const void* base, std::size_t bytes) noexcept {
    const std::size_t first = reinterpret_cast<std::uintptr_t>(base) >> kGranuleShift;
    const std::size_t count = align_up(bytes, kGranule) >> kGranuleShift;
    for (std::size_t i = 0; i < count; ++i) {
        if (std::atomic<void*>* entry = slot(first + i, false)) entry->store(nullptr, std::memory_order_release);
    }
}

void* PageMap::find(const void* address) const noexcept {
    const std::size_t granule = reinterpret_cast<std::uintptr_t>(address) >> kGranuleShift;
    std::atomic<void*>* entry = const_cast<PageMap*>(this)->slot(granule, false);
    return entry == nullptr ? nullptr : entry->load(std::memory_order_acquire);
}

}  // namespace heapforge
