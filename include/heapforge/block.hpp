#pragma once

#include <cstddef>
#include <cstdint>

#include "heapforge/allocator.hpp"

namespace heapforge {

// Boundary-tag header. A block knows its own size and its predecessor's, so both
// neighbours can be reached in constant time when coalescing.
//
//   | word: slack(16) size(47) used(1) | prev_units | magic | payload ...
struct alignas(16) Block {
    static constexpr std::uint64_t kUsed = 1;
    static constexpr unsigned kSlackShift = 48;
    static constexpr std::uint64_t kSizeMask = ((std::uint64_t{1} << kSlackShift) - 1) & ~std::uint64_t{15};

    std::uint64_t word;
    std::uint32_t prev_units;  // size of the block before, in 16-byte units
    std::uint32_t magic;

    std::size_t size() const { return word & kSizeMask; }
    bool used() const { return (word & kUsed) != 0; }
    std::size_t slack() const { return word >> kSlackShift; }
    std::size_t capacity() const { return size() - sizeof(Block); }

    static std::uint32_t magic_for(const Block* at) {
        return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(at) >> 4) * 0x9E3779B1u ^ 0x48465247u;
    }

    void* payload() { return this + 1; }
    static Block* from_payload(const void* pointer) {
        return const_cast<Block*>(static_cast<const Block*>(pointer)) - 1;
    }
    Block* next() { return reinterpret_cast<Block*>(reinterpret_cast<char*>(this) + size()); }
    Block* previous() {
        return prev_units == 0 ? nullptr
                               : reinterpret_cast<Block*>(reinterpret_cast<char*>(this) - std::size_t{prev_units} * 16);
    }
};
static_assert(sizeof(Block) == kAlignment);

// List links live in the payload of free blocks, which sets the minimum block size.
struct FreeLinks {
    Block* next;
    Block* prev;
};
inline FreeLinks& links(Block* block) { return *static_cast<FreeLinks*>(block->payload()); }

inline constexpr std::size_t kMinBlock = sizeof(Block) + sizeof(FreeLinks);
static_assert(kMinBlock == 32);

}  // namespace heapforge
