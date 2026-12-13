#pragma once

#include <array>
#include <cstdint>

#include "heapforge/allocator.hpp"
#include "heapforge/block_heap.hpp"

namespace heapforge {

// Strategy D: slabs. A slab is one granule cut into equal slots of one size
// class, so allocation and free are a list pop and push and slots carry no
// header. Requests above kMaxSlot go to a segregated block heap.
class SlabAllocator final : public Allocator {
public:
    static constexpr std::array<std::size_t, 18> kClasses = {16,   32,   48,   64,   96,   128,  192,  256,  384,
                                                             512,  768,  1024, 1536, 2048, 3072, 4096, 6144, 8192};
    static constexpr std::size_t kMaxSlot = kClasses.back();

    explicit SlabAllocator(PageMap& pages);

    void* allocate(std::size_t size) noexcept override;
    FreeResult deallocate(void* pointer) noexcept override;
    std::size_t usable_size(const void* pointer) const noexcept override;
    bool resize(void* pointer, std::size_t new_size) noexcept override;
    void walk(const BlockVisitor& visit) const override;
    bool check(std::string& error) const override;
    const char* name() const noexcept override { return "slab"; }
    std::size_t good_size(std::size_t size) const noexcept override {
        return size > kMaxSlot ? large_.good_size(size) : kClasses[class_for(size)];
    }
    Usage usage() const noexcept override;
    void set_arena(unsigned arena) noexcept override;

    // Index of the smallest class that holds `size`; size must be <= kMaxSlot.
    static unsigned class_for(std::size_t size) noexcept;

private:
    static constexpr std::uint16_t kFreeSlot = 0xFFFF;
    static constexpr std::uint32_t kNoSlot = 0xFFFFFFFF;

    struct Slab {
        Region region;
        Slab* next_partial;
        Slab* prev_partial;
        std::uint32_t class_index;
        std::uint32_t capacity;
        std::uint32_t used;
        std::uint32_t free_head;
        std::uint32_t first_slot;  // byte offset from the start of the slab
        // Followed by `capacity` uint16 entries: requested size, or kFreeSlot.
        std::uint16_t* requested() { return reinterpret_cast<std::uint16_t*>(this + 1); }
        const std::uint16_t* requested() const { return reinterpret_cast<const std::uint16_t*>(this + 1); }
        std::size_t slot_bytes() const { return kClasses[class_index]; }
        char* slot(std::uint32_t index) { return reinterpret_cast<char*>(this) + first_slot + index * slot_bytes(); }
    };

    Slab* slab_of(const void* pointer) const noexcept;
    // Slot index of a slot start address, or kNoSlot.
    static std::uint32_t slot_index(const Slab* slab, const void* pointer) noexcept;
    Slab* new_slab(unsigned class_index) noexcept;
    void add_partial(Slab* slab) noexcept;
    void remove_partial(Slab* slab) noexcept;

    BlockHeap large_;
    std::array<Slab*, kClasses.size()> partial_{};  // slabs with a free slot
    std::array<std::uint32_t, kClasses.size()> empty_{};  // empty slabs kept per class
};

}  // namespace heapforge
