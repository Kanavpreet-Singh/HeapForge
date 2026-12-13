#pragma once

#include <cstdint>

#include "heapforge/allocator.hpp"

namespace heapforge {

// Strategy C: the binary buddy system. Block sizes are powers of two, so a
// block's partner is found by flipping one bit of its offset and merging needs
// no search. The price is internal fragmentation of up to half a block.
//
// Each region is one arena of 2^kMaxOrder bytes. A request too large for an
// arena gets a mapping of its own.
class BuddyAllocator final : public Allocator {
public:
    static constexpr unsigned kMinOrder = 5;   // 32 bytes
    static constexpr unsigned kMaxOrder = 20;  // 1 MiB

    explicit BuddyAllocator(PageMap& pages) : Allocator(pages) {}

    void* allocate(std::size_t size) noexcept override;
    FreeResult deallocate(void* pointer) noexcept override;
    std::size_t usable_size(const void* pointer) const noexcept override;
    bool resize(void* pointer, std::size_t new_size) noexcept override;
    void walk(const BlockVisitor& visit) const override;
    bool check(std::string& error) const override;
    const char* name() const noexcept override { return "buddy"; }
    std::size_t good_size(std::size_t size) const noexcept override {
        return (std::size_t{1} << order_for(size)) - kAlignment;
    }

    // Smallest order whose block holds `size` payload bytes plus the header.
    static unsigned order_for(std::size_t size) noexcept;

private:
    struct alignas(16) Header {
        std::uint32_t magic;
        std::uint8_t order;  // 0 marks a dedicated mapping
        std::uint8_t used;
        std::uint16_t reserved;
        std::uint64_t requested;
    };
    static_assert(sizeof(Header) == kAlignment);
    struct Links {
        Header* next;
        Header* prev;
    };

    static std::uint32_t magic_for(const Header* at) noexcept;
    static Links& links(Header* header) noexcept { return *reinterpret_cast<Links*>(header + 1); }
    static char* arena_base(const Region* region) noexcept;
    static bool is_dedicated(const Region* region) noexcept;

    Header* live_header(const void* pointer) const noexcept;
    void push(Header* header, unsigned order) noexcept;
    void unlink(Header* header) noexcept;
    bool add_arena() noexcept;
    void* allocate_dedicated(std::size_t size) noexcept;

    Header* free_[kMaxOrder + 1] = {};
    std::size_t arenas_ = 0;
};

}  // namespace heapforge
