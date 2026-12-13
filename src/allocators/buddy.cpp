#include "heapforge/buddy.hpp"

#include <bit>

namespace heapforge {
namespace {

constexpr std::size_t block_bytes(unsigned order) {
    return std::size_t{1} << order;
}

// The arena starts one granule into its mapping, keeping the region header out
// of the power-of-two address space.
constexpr std::size_t kArenaOffset = kGranule;
constexpr std::size_t kArenaMapping = kArenaOffset + block_bytes(BuddyAllocator::kMaxOrder);

}  // namespace

std::uint32_t BuddyAllocator::magic_for(const Header* at) noexcept {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(at) >> 4) * 0x9E3779B1u ^ 0x42554459u;
}

char* BuddyAllocator::arena_base(const Region* region) noexcept {
    return const_cast<char*>(reinterpret_cast<const char*>(region)) + kArenaOffset;
}

bool BuddyAllocator::is_dedicated(const Region* region) noexcept {
    return reinterpret_cast<const Header*>(region + 1)->order == 0 &&
           reinterpret_cast<const Header*>(region + 1)->magic ==
               magic_for(reinterpret_cast<const Header*>(region + 1));
}

unsigned BuddyAllocator::order_for(std::size_t size) noexcept {
    const std::size_t bytes = (size == 0 ? 1 : size) + sizeof(Header);
    const auto order = static_cast<unsigned>(std::bit_width(bytes - 1));
    return order < kMinOrder ? kMinOrder : order;
}

void BuddyAllocator::push(Header* header, unsigned order) noexcept {
    header->magic = magic_for(header);
    header->order = static_cast<std::uint8_t>(order);
    header->used = 0;
    header->requested = 0;
    links(header) = {free_[order], nullptr};
    if (free_[order] != nullptr) links(free_[order]).prev = header;
    free_[order] = header;
}

void BuddyAllocator::unlink(Header* header) noexcept {
    const Links own = links(header);
    if (own.prev != nullptr) links(own.prev).next = own.next;
    else free_[header->order] = own.next;
    if (own.next != nullptr) links(own.next).prev = own.prev;
}

bool BuddyAllocator::add_arena() noexcept {
    Region* region = regions_.create(kArenaMapping);
    if (region == nullptr) return false;
    push(reinterpret_cast<Header*>(arena_base(region)), kMaxOrder);
    ++arenas_;
    return true;
}

void* BuddyAllocator::allocate_dedicated(std::size_t size) noexcept {
    Region* region = regions_.create(sizeof(Region) + sizeof(Header) + size);
    if (region == nullptr) return nullptr;
    auto* header = reinterpret_cast<Header*>(region + 1);
    *header = {magic_for(header), 0, 1, 0, size};
    usage_.allocated += region->bytes;
    usage_.requested += size;
    ++usage_.live_blocks;
    return header + 1;
}

void* BuddyAllocator::allocate(std::size_t size) noexcept {
    if (size > kMaxRequest) return nullptr;
    const unsigned order = order_for(size);
    if (order > kMaxOrder) return allocate_dedicated(size);

    unsigned available = order;
    while (available <= kMaxOrder && free_[available] == nullptr) ++available;
    if (available > kMaxOrder) {
        if (!add_arena()) return nullptr;
        available = kMaxOrder;
    }
    Header* header = free_[available];
    unlink(header);
    while (available > order) {
        --available;
        push(reinterpret_cast<Header*>(reinterpret_cast<char*>(header) + block_bytes(available)), available);
    }
    header->order = static_cast<std::uint8_t>(order);
    header->used = 1;
    header->requested = size;
    usage_.allocated += block_bytes(order);
    usage_.requested += size;
    ++usage_.live_blocks;
    return header + 1;
}

BuddyAllocator::Header* BuddyAllocator::live_header(const void* pointer) const noexcept {
    if (reinterpret_cast<std::uintptr_t>(pointer) % kAlignment != 0) return nullptr;
    Region* region = regions_.find(pointer);
    if (region == nullptr) return nullptr;
    auto* header = const_cast<Header*>(static_cast<const Header*>(pointer)) - 1;
    if (reinterpret_cast<const char*>(header) < reinterpret_cast<const char*>(region + 1)) return nullptr;
    return header->magic == magic_for(header) && header->used == 1 ? header : nullptr;
}

FreeResult BuddyAllocator::deallocate(void* pointer) noexcept {
    Header* header = live_header(pointer);
    if (header == nullptr) {
        Region* region = regions_.find(pointer);
        if (region == nullptr || reinterpret_cast<std::uintptr_t>(pointer) % kAlignment != 0) {
            return FreeResult::InvalidPointer;
        }
        const auto* stale = static_cast<const Header*>(pointer) - 1;
        const bool freed = reinterpret_cast<const char*>(stale) >= reinterpret_cast<const char*>(region + 1) &&
                           stale->magic == magic_for(stale) && stale->used == 0;
        return freed ? FreeResult::DoubleFree : FreeResult::InvalidPointer;
    }

    usage_.requested -= header->requested;
    --usage_.live_blocks;
    Region* region = regions_.find(header);
    if (header->order == 0) {
        usage_.allocated -= region->bytes;
        regions_.destroy(region);
        return FreeResult::Ok;
    }

    unsigned order = header->order;
    usage_.allocated -= block_bytes(order);
    header->used = 0;
    char* base = arena_base(region);
    while (order < kMaxOrder) {
        const auto offset = static_cast<std::size_t>(reinterpret_cast<char*>(header) - base);
        auto* buddy = reinterpret_cast<Header*>(base + (offset ^ block_bytes(order)));
        // The buddy can be taken only if it is free and not itself split.
        if (buddy->magic != magic_for(buddy) || buddy->used != 0 || buddy->order != order) break;
        unlink(buddy);
        if (buddy < header) header = buddy;
        ++order;
    }
    push(header, order);

    if (order == kMaxOrder && arenas_ > 1) {
        unlink(header);
        regions_.destroy(region);
        --arenas_;
    }
    return FreeResult::Ok;
}

std::size_t BuddyAllocator::usable_size(const void* pointer) const noexcept {
    const Header* header = live_header(pointer);
    if (header == nullptr) return 0;
    if (header->order != 0) return block_bytes(header->order) - sizeof(Header);
    return regions_.find(header)->bytes - sizeof(Region) - sizeof(Header);
}

bool BuddyAllocator::resize(void* pointer, std::size_t new_size) noexcept {
    Header* header = live_header(pointer);
    // Only sizes that map to the same block can be served in place.
    if (header == nullptr || header->order == 0 || new_size > kMaxRequest || order_for(new_size) != header->order) {
        return false;
    }
    usage_.requested += new_size - header->requested;
    header->requested = new_size;
    return true;
}

void BuddyAllocator::walk(const BlockVisitor& visit) const {
    for (Region* region = regions_.first(); region != nullptr; region = region->next) {
        if (is_dedicated(region)) {
            const auto* header = reinterpret_cast<const Header*>(region + 1);
            visit({region, header, region->bytes, header->requested, true});
            continue;
        }
        char* base = arena_base(region);
        for (std::size_t offset = 0; offset < block_bytes(kMaxOrder);) {
            const auto* header = reinterpret_cast<const Header*>(base + offset);
            visit({region, header, block_bytes(header->order), header->requested, header->used != 0});
            offset += block_bytes(header->order);
        }
    }
}

bool BuddyAllocator::check(std::string& error) const {
    const auto fail = [&error](const char* what) {
        error = what;
        return false;
    };
    std::size_t free_in_arenas = 0;
    for (Region* region = regions_.first(); region != nullptr; region = region->next) {
        if (is_dedicated(region)) continue;
        char* base = arena_base(region);
        for (std::size_t offset = 0; offset < block_bytes(kMaxOrder);) {
            const auto* header = reinterpret_cast<const Header*>(base + offset);
            if (header->magic != magic_for(header)) return fail("block header overwritten");
            const unsigned order = header->order;
            if (order < kMinOrder || order > kMaxOrder) return fail("block order out of range");
            if (offset % block_bytes(order) != 0) return fail("block not aligned to its size");
            if (header->used == 0) {
                ++free_in_arenas;
                if (order < kMaxOrder) {
                    const auto* buddy = reinterpret_cast<const Header*>(base + (offset ^ block_bytes(order)));
                    if (buddy->used == 0 && buddy->order == order) return fail("free buddies were not merged");
                }
            }
            offset += block_bytes(order);
        }
    }
    std::size_t listed = 0;
    for (unsigned order = kMinOrder; order <= kMaxOrder; ++order) {
        for (Header* header = free_[order]; header != nullptr; header = links(header).next) {
            if (header->order != order || header->used != 0) return fail("free list holds a wrong block");
            ++listed;
        }
    }
    if (listed != free_in_arenas) return fail("free lists disagree with the arenas");
    return true;
}

}  // namespace heapforge
