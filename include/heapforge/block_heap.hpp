#pragma once

#include <memory>

#include "heapforge/allocator.hpp"
#include "heapforge/block.hpp"
#include "heapforge/free_index.hpp"

namespace heapforge {

// Variable-sized blocks with splitting and immediate coalescing. The free index
// decides placement, giving strategies A (single list) and B (segregated).
class BlockHeap final : public Allocator {
public:
    static constexpr std::size_t kRegionBytes = std::size_t{1} << 20;

    BlockHeap(PageMap& pages, std::unique_ptr<FreeIndex> index, const char* name,
              std::size_t region_bytes = kRegionBytes);

    void* allocate(std::size_t size) noexcept override;
    FreeResult deallocate(void* pointer) noexcept override;
    std::size_t usable_size(const void* pointer) const noexcept override;
    bool resize(void* pointer, std::size_t new_size) noexcept override;
    void walk(const BlockVisitor& visit) const override;
    bool check(std::string& error) const override;
    const char* name() const noexcept override { return name_; }
    std::size_t good_size(std::size_t size) const noexcept override {
        return align_up(size == 0 ? 1 : size, kAlignment);
    }

private:
    static Block* first_block(Region* region) noexcept;
    Block* live_block(const void* pointer) const noexcept;
    Block* grow(std::size_t block_size) noexcept;
    // Marks `block` used with `size` bytes, returning any useful remainder to the index.
    void carve(Block* block, std::size_t size, std::size_t requested) noexcept;
    // Coalesces a block that is not in the index with its free neighbours and indexes it.
    Block* release(Block* block) noexcept;

    std::unique_ptr<FreeIndex> index_;
    const char* name_;
    std::size_t region_bytes_;
    Region* spare_ = nullptr;  // one empty region kept to avoid map/unmap churn
};

}  // namespace heapforge
