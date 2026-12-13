#include "heapforge/block_heap.hpp"

#include <cstdint>
#include <utility>

namespace heapforge {
namespace {

// The first block follows the region header; a zero-sized used "sentinel"
// header closes the region so next() never runs off the end.
constexpr std::size_t kOverhead = sizeof(Region) + sizeof(Block);

std::size_t block_size_for(std::size_t request) {
    const std::size_t size = align_up(request == 0 ? 1 : request, kAlignment) + sizeof(Block);
    return size < kMinBlock ? kMinBlock : size;
}

void set_size(Block* block, std::size_t size, bool used, std::size_t slack = 0) {
    block->word = size | (used ? Block::kUsed : 0) | (std::uint64_t{slack} << Block::kSlackShift);
    block->next()->prev_units = static_cast<std::uint32_t>(size / kAlignment);
}

}  // namespace

BlockHeap::BlockHeap(PageMap& pages, std::unique_ptr<FreeIndex> index, const char* name, std::size_t region_bytes)
    : Allocator(pages), index_(std::move(index)), name_(name), region_bytes_(align_up(region_bytes, kGranule)) {}

Block* BlockHeap::first_block(Region* region) noexcept {
    return reinterpret_cast<Block*>(region + 1);
}

Block* BlockHeap::grow(std::size_t block_size) noexcept {
    const std::size_t wanted = block_size + kOverhead > region_bytes_ ? block_size + kOverhead : region_bytes_;
    Region* region = regions_.create(wanted);
    if (region == nullptr) return nullptr;
    Block* block = first_block(region);
    const std::size_t size = region->bytes - kOverhead;
    block->magic = Block::magic_for(block);
    block->prev_units = 0;
    block->word = size;
    Block* sentinel = block->next();
    sentinel->magic = Block::magic_for(sentinel);
    sentinel->word = Block::kUsed;
    sentinel->prev_units = static_cast<std::uint32_t>(size / kAlignment);
    index_->insert(block);
    return block;
}

void BlockHeap::carve(Block* block, std::size_t size, std::size_t requested) noexcept {
    const std::size_t available = block->size();
    if (available - size >= kMinBlock) {
        set_size(block, size, true, size - sizeof(Block) - requested);
        Block* rest = block->next();
        rest->magic = Block::magic_for(rest);
        rest->prev_units = static_cast<std::uint32_t>(size / kAlignment);
        set_size(rest, available - size, false);
        release(rest);
    } else {
        set_size(block, available, true, available - sizeof(Block) - requested);
    }
}

Block* BlockHeap::release(Block* block) noexcept {
    std::size_t size = block->size();
    Block* next = block->next();
    if (!next->used()) {
        index_->remove(next);
        size += next->size();
    }
    if (Block* previous = block->previous(); previous != nullptr && !previous->used()) {
        index_->remove(previous);
        // The absorbed header keeps its magic with the used bit clear, so a
        // second free of the same pointer is still recognised.
        block->word &= ~Block::kUsed;
        size += previous->size();
        block = previous;
    }
    set_size(block, size, false);
    index_->insert(block);
    return block;
}

void* BlockHeap::allocate(std::size_t size) noexcept {
    if (size > kMaxRequest) return nullptr;
    const std::size_t needed = block_size_for(size);
    Block* block = index_->find(needed);
    if (block == nullptr) block = grow(needed);
    if (block == nullptr) return nullptr;
    index_->remove(block);
    if (spare_ != nullptr && regions_.find(block) == spare_) spare_ = nullptr;
    carve(block, needed, size);
    usage_.allocated += block->size();
    usage_.requested += size;
    ++usage_.live_blocks;
    return block->payload();
}

Block* BlockHeap::live_block(const void* pointer) const noexcept {
    if (reinterpret_cast<std::uintptr_t>(pointer) % kAlignment != 0) return nullptr;
    Region* region = regions_.find(pointer);
    if (region == nullptr) return nullptr;
    Block* block = Block::from_payload(pointer);
    if (block < first_block(region) || block->magic != Block::magic_for(block)) return nullptr;
    return block->used() && block->size() != 0 ? block : nullptr;
}

FreeResult BlockHeap::deallocate(void* pointer) noexcept {
    Block* block = live_block(pointer);
    if (block == nullptr) {
        Region* region = regions_.find(pointer);
        const bool aligned = reinterpret_cast<std::uintptr_t>(pointer) % kAlignment == 0;
        if (region == nullptr || !aligned) return FreeResult::InvalidPointer;
        const Block* stale = Block::from_payload(pointer);
        const bool freed = stale >= first_block(region) && stale->magic == Block::magic_for(stale) && !stale->used();
        return freed ? FreeResult::DoubleFree : FreeResult::InvalidPointer;
    }
    usage_.allocated -= block->size();
    usage_.requested -= block->capacity() - block->slack();
    --usage_.live_blocks;
    block->word &= ~Block::kUsed;
    block = release(block);

    if (block->previous() == nullptr && block->next()->size() == 0) {
        Region* region = regions_.find(block);
        if (region->bytes == region_bytes_ && (spare_ == nullptr || spare_ == region)) {
            spare_ = region;
        } else {
            index_->remove(block);
            regions_.destroy(region);
        }
    }
    return FreeResult::Ok;
}

std::size_t BlockHeap::usable_size(const void* pointer) const noexcept {
    const Block* block = live_block(pointer);
    return block == nullptr ? 0 : block->capacity();
}

bool BlockHeap::resize(void* pointer, std::size_t new_size) noexcept {
    Block* block = live_block(pointer);
    if (block == nullptr || new_size > kMaxRequest) return false;
    const std::size_t needed = block_size_for(new_size);
    const std::size_t old_size = block->size();
    const std::size_t old_requested = block->capacity() - block->slack();
    if (needed > old_size) {
        Block* next = block->next();
        if (next->used() || old_size + next->size() < needed) return false;
        index_->remove(next);
        set_size(block, old_size + next->size(), true);
    }
    carve(block, needed, new_size);
    usage_.allocated += block->size() - old_size;
    usage_.requested += new_size - old_requested;
    return true;
}

void BlockHeap::walk(const BlockVisitor& visit) const {
    for (Region* region = regions_.first(); region != nullptr; region = region->next) {
        for (Block* block = first_block(region); block->size() != 0; block = block->next()) {
            const bool used = block->used();
            visit({region, block, block->size(), used ? block->capacity() - block->slack() : 0, used});
        }
    }
}

bool BlockHeap::check(std::string& error) const {
    const auto fail = [&error](const char* what) {
        error = what;
        return false;
    };
    std::size_t free_blocks = 0;
    std::size_t allocated = 0;
    for (Region* region = regions_.first(); region != nullptr; region = region->next) {
        const char* end = reinterpret_cast<const char*>(region) + region->bytes - sizeof(Block);
        std::size_t previous_size = 0;
        bool previous_free = false;
        Block* block = first_block(region);
        while (true) {
            if (block->magic != Block::magic_for(block)) return fail("block header overwritten");
            if (std::size_t{block->prev_units} * kAlignment != previous_size) {
                return fail("previous-size tag disagrees with the previous block");
            }
            if (block->size() == 0) break;
            if (block->size() < kMinBlock || reinterpret_cast<char*>(block) + block->size() > end) {
                return fail("block size out of range");
            }
            if (!block->used()) {
                if (previous_free) return fail("adjacent free blocks were not coalesced");
                ++free_blocks;
            } else {
                allocated += block->size();
            }
            previous_free = !block->used();
            previous_size = block->size();
            block = block->next();
        }
        if (reinterpret_cast<char*>(block) != end) return fail("blocks do not cover the region");
    }
    if (free_blocks != index_->count()) return fail("free index disagrees with the heap");
    if (allocated != usage_.allocated) return fail("allocated-byte counter drifted");
    return true;
}

}  // namespace heapforge
