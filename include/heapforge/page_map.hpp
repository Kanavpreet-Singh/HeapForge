#pragma once

#include <atomic>
#include <cstddef>

namespace heapforge {

// Maps every granule of a registered range to an owner record. This answers
// "whose pointer is this?" in constant time without reading the pointer itself,
// which is what makes freeing an arbitrary address safe to reject.
//
// A three-level radix tree over 48-bit addresses. Lookups are lock-free;
// concurrent set() calls on different ranges are safe.
class PageMap {
public:
    PageMap() = default;
    ~PageMap();
    PageMap(const PageMap&) = delete;
    PageMap& operator=(const PageMap&) = delete;

    // Returns false if a tree node cannot be allocated.
    bool set(const void* base, std::size_t bytes, void* owner) noexcept;
    void clear(const void* base, std::size_t bytes) noexcept;
    void* find(const void* address) const noexcept;

private:
    static constexpr unsigned kLeafBits = 11;
    static constexpr unsigned kMidBits = 11;
    static constexpr unsigned kRootBits = 10;

    struct Leaf { std::atomic<void*> owner[1u << kLeafBits]; };
    struct Mid { std::atomic<Leaf*> leaf[1u << kMidBits]; };

    std::atomic<void*>* slot(std::size_t granule, bool create) noexcept;

    std::atomic<Mid*> root_[1u << kRootBits]{};
};

}  // namespace heapforge
