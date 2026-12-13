#pragma once

#include <cstddef>
#include <functional>
#include <string>

#include "heapforge/page_map.hpp"
#include "heapforge/region.hpp"

namespace heapforge {

// Every pointer handed out is aligned to this.
inline constexpr std::size_t kAlignment = 16;
// Requests above this fail immediately; it also keeps size arithmetic from overflowing.
inline constexpr std::size_t kMaxRequest = std::size_t{1} << 40;

enum class FreeResult { Ok, InvalidPointer, DoubleFree, Corrupted };

struct BlockInfo {
    const void* region;
    const void* address;
    std::size_t size;       // bytes the block occupies, metadata included
    std::size_t requested;  // bytes the caller asked for; 0 when free
    bool used;
};
using BlockVisitor = std::function<void(const BlockInfo&)>;

// Running totals, maintained on every operation so reading them is cheap.
struct Usage {
    std::size_t reserved = 0;   // mapped from the kernel
    std::size_t allocated = 0;  // occupied by live blocks
    std::size_t requested = 0;  // asked for by live blocks
    std::size_t live_blocks = 0;
};

// An allocation strategy. Implementations are not thread safe; Heap adds locking.
class Allocator {
public:
    explicit Allocator(PageMap& pages) : regions_(pages, *this) {}
    virtual ~Allocator() = default;
    Allocator(const Allocator&) = delete;
    Allocator& operator=(const Allocator&) = delete;

    // Returns nullptr when the request cannot be satisfied. Size 0 is treated as 1.
    virtual void* allocate(std::size_t size) noexcept = 0;
    // Rejects, without touching anything, pointers that are not live blocks here.
    virtual FreeResult deallocate(void* pointer) noexcept = 0;
    // Bytes usable at `pointer`, or 0 if it is not a live block of this allocator.
    virtual std::size_t usable_size(const void* pointer) const noexcept = 0;
    // Grows or shrinks a live block without moving it, if possible.
    virtual bool resize(void* pointer, std::size_t new_size) noexcept = 0;
    // Visits every block, used and free, region by region.
    virtual void walk(const BlockVisitor& visit) const = 0;
    // Verifies internal invariants; on failure describes the first violation.
    virtual bool check(std::string& error) const = 0;
    virtual const char* name() const noexcept = 0;
    // The capacity a request of `size` bytes would normally be given.
    virtual std::size_t good_size(std::size_t size) const noexcept = 0;

    virtual Usage usage() const noexcept {
        Usage usage = usage_;
        usage.reserved = regions_.reserved();
        return usage;
    }
    // Tags regions so that a pointer can be routed back to the arena that owns it.
    virtual void set_arena(unsigned arena) noexcept { regions_.set_arena(arena); }

protected:
    RegionList regions_;
    Usage usage_;
};

}  // namespace heapforge
