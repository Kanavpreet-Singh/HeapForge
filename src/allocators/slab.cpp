#include "heapforge/slab.hpp"

#include <algorithm>
#include <cstring>
#include <memory>

namespace heapforge {

SlabAllocator::SlabAllocator(PageMap& pages)
    : Allocator(pages), large_(pages, std::make_unique<SegregatedLists>(), "slab-large") {}

unsigned SlabAllocator::class_for(std::size_t size) noexcept {
    return static_cast<unsigned>(std::lower_bound(kClasses.begin(), kClasses.end(), size) - kClasses.begin());
}

void SlabAllocator::set_arena(unsigned arena) noexcept {
    Allocator::set_arena(arena);
    large_.set_arena(arena);
}

SlabAllocator::Slab* SlabAllocator::slab_of(const void* pointer) const noexcept {
    return reinterpret_cast<Slab*>(regions_.find(pointer));
}

std::uint32_t SlabAllocator::slot_index(const Slab* slab, const void* pointer) noexcept {
    const auto offset = static_cast<std::size_t>(static_cast<const char*>(pointer) -
                                                 reinterpret_cast<const char*>(slab));
    if (offset < slab->first_slot || (offset - slab->first_slot) % slab->slot_bytes() != 0) return kNoSlot;
    const std::size_t index = (offset - slab->first_slot) / slab->slot_bytes();
    return index < slab->capacity ? static_cast<std::uint32_t>(index) : kNoSlot;
}

void SlabAllocator::add_partial(Slab* slab) noexcept {
    Slab*& head = partial_[slab->class_index];
    slab->prev_partial = nullptr;
    slab->next_partial = head;
    if (head != nullptr) head->prev_partial = slab;
    head = slab;
}

void SlabAllocator::remove_partial(Slab* slab) noexcept {
    if (slab->prev_partial != nullptr) slab->prev_partial->next_partial = slab->next_partial;
    else partial_[slab->class_index] = slab->next_partial;
    if (slab->next_partial != nullptr) slab->next_partial->prev_partial = slab->prev_partial;
}

SlabAllocator::Slab* SlabAllocator::new_slab(unsigned class_index) noexcept {
    Region* region = regions_.create(kGranule);
    if (region == nullptr) return nullptr;
    // The region header is the first member, so the two addresses coincide.
    auto* slab = reinterpret_cast<Slab*>(region);
    const std::size_t slot = kClasses[class_index];
    std::size_t capacity = (kGranule - sizeof(Slab)) / (slot + sizeof(std::uint16_t));
    std::size_t first = align_up(sizeof(Slab) + capacity * sizeof(std::uint16_t), kAlignment);
    while (first + capacity * slot > kGranule) {
        --capacity;
        first = align_up(sizeof(Slab) + capacity * sizeof(std::uint16_t), kAlignment);
    }
    slab->class_index = class_index;
    slab->capacity = static_cast<std::uint32_t>(capacity);
    slab->used = 0;
    slab->first_slot = static_cast<std::uint32_t>(first);
    slab->free_head = 0;
    for (std::uint32_t i = 0; i < slab->capacity; ++i) {
        slab->requested()[i] = kFreeSlot;
        const std::uint32_t next = i + 1 < slab->capacity ? i + 1 : kNoSlot;
        std::memcpy(slab->slot(i), &next, sizeof(next));
    }
    add_partial(slab);
    ++empty_[class_index];
    return slab;
}

void* SlabAllocator::allocate(std::size_t size) noexcept {
    if (size > kMaxSlot) return large_.allocate(size);
    const unsigned class_index = class_for(size);
    Slab* slab = partial_[class_index];
    if (slab == nullptr) slab = new_slab(class_index);
    if (slab == nullptr) return nullptr;

    const std::uint32_t index = slab->free_head;
    char* slot = slab->slot(index);
    std::memcpy(&slab->free_head, slot, sizeof(slab->free_head));
    slab->requested()[index] = static_cast<std::uint16_t>(size);
    if (slab->used++ == 0) --empty_[class_index];
    if (slab->used == slab->capacity) remove_partial(slab);

    usage_.allocated += slab->slot_bytes();
    usage_.requested += size;
    ++usage_.live_blocks;
    return slot;
}

FreeResult SlabAllocator::deallocate(void* pointer) noexcept {
    Slab* slab = slab_of(pointer);
    if (slab == nullptr) return large_.deallocate(pointer);
    const std::uint32_t index = slot_index(slab, pointer);
    if (index == kNoSlot) return FreeResult::InvalidPointer;
    const std::uint16_t requested = slab->requested()[index];
    if (requested == kFreeSlot) return FreeResult::DoubleFree;

    slab->requested()[index] = kFreeSlot;
    std::memcpy(pointer, &slab->free_head, sizeof(slab->free_head));
    slab->free_head = index;
    usage_.allocated -= slab->slot_bytes();
    usage_.requested -= requested;
    --usage_.live_blocks;

    if (slab->used-- == slab->capacity) add_partial(slab);
    if (slab->used == 0) {
        if (empty_[slab->class_index] == 0) {
            ++empty_[slab->class_index];
        } else {
            remove_partial(slab);
            regions_.destroy(&slab->region);
        }
    }
    return FreeResult::Ok;
}

std::size_t SlabAllocator::usable_size(const void* pointer) const noexcept {
    const Slab* slab = slab_of(pointer);
    if (slab == nullptr) return large_.usable_size(pointer);
    const std::uint32_t index = slot_index(slab, pointer);
    return index == kNoSlot || slab->requested()[index] == kFreeSlot ? 0 : slab->slot_bytes();
}

bool SlabAllocator::resize(void* pointer, std::size_t new_size) noexcept {
    Slab* slab = slab_of(pointer);
    if (slab == nullptr) return new_size > kMaxSlot && large_.resize(pointer, new_size);
    const std::uint32_t index = slot_index(slab, pointer);
    if (index == kNoSlot || slab->requested()[index] == kFreeSlot) return false;
    if (new_size > kMaxSlot || class_for(new_size) != slab->class_index) return false;
    usage_.requested += new_size - slab->requested()[index];
    slab->requested()[index] = static_cast<std::uint16_t>(new_size);
    return true;
}

void SlabAllocator::walk(const BlockVisitor& visit) const {
    for (Region* region = regions_.first(); region != nullptr; region = region->next) {
        auto* slab = reinterpret_cast<Slab*>(region);
        for (std::uint32_t i = 0; i < slab->capacity; ++i) {
            const std::uint16_t requested = slab->requested()[i];
            const bool used = requested != kFreeSlot;
            visit({region, slab->slot(i), slab->slot_bytes(), used ? std::size_t{requested} : 0, used});
        }
    }
    large_.walk(visit);
}

bool SlabAllocator::check(std::string& error) const {
    const auto fail = [&error](const char* what) {
        error = what;
        return false;
    };
    std::size_t allocated = 0;
    for (Region* region = regions_.first(); region != nullptr; region = region->next) {
        auto* slab = reinterpret_cast<Slab*>(region);
        std::uint32_t used = 0;
        for (std::uint32_t i = 0; i < slab->capacity; ++i) used += slab->requested()[i] != kFreeSlot;
        if (used != slab->used) return fail("slab use count disagrees with its slots");
        std::uint32_t free_slots = 0;
        for (std::uint32_t i = slab->free_head; i != kNoSlot; ++free_slots) {
            if (i >= slab->capacity || slab->requested()[i] != kFreeSlot || free_slots > slab->capacity) {
                return fail("slab free list is corrupt");
            }
            std::memcpy(&i, slab->slot(i), sizeof(i));
        }
        if (free_slots + used != slab->capacity) return fail("slab free list lost slots");
        allocated += used * slab->slot_bytes();
    }
    if (allocated != usage_.allocated) return fail("allocated-byte counter drifted");
    return large_.check(error);
}

Usage SlabAllocator::usage() const noexcept {
    Usage usage = Allocator::usage();
    const Usage large = large_.usage();
    usage.reserved += large.reserved;
    usage.allocated += large.allocated;
    usage.requested += large.requested;
    usage.live_blocks += large.live_blocks;
    return usage;
}

}  // namespace heapforge
