#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>

#include "heapforge/allocator.hpp"

namespace heapforge {

struct DebugOptions {
    bool enabled = false;
    bool poison = true;  // fill new memory with 0xCD and freed memory with 0xDD
    // Freed blocks are held back this long, so late writes and frees are caught.
    std::size_t quarantine_bytes = std::size_t{1} << 20;
};

struct LiveAllocation {
    const void* pointer;
    std::size_t size;
    std::uint64_t sequence;  // order of allocation, starting at 1
};

enum class EventKind { Allocate, Free, RejectedFree };
struct Event {
    EventKind kind;
    const void* pointer;
    std::size_t size;
    std::uint64_t sequence;
};

// Wraps any strategy with checking: guard bytes on both sides of each block,
// poisoning, a quarantine, leak tracking and a short history. It is only put in
// the path when debugging is on, so normal builds pay nothing for it.
//
// Its own bookkeeping uses the C++ standard allocator, never the heap it checks.
class DebugAllocator final : public Allocator {
public:
    static constexpr std::size_t kGuard = 16;
    static constexpr std::size_t kHistory = 128;

    DebugAllocator(PageMap& pages, std::unique_ptr<Allocator> inner, DebugOptions options);

    void* allocate(std::size_t size) noexcept override;
    FreeResult deallocate(void* pointer) noexcept override;
    std::size_t usable_size(const void* pointer) const noexcept override;
    // Always refuses, so that every realloc moves and stale pointers show up.
    bool resize(void*, std::size_t) noexcept override { return false; }
    void walk(const BlockVisitor& visit) const override { inner_->walk(visit); }
    bool check(std::string& error) const override;
    const char* name() const noexcept override { return inner_->name(); }
    std::size_t good_size(std::size_t size) const noexcept override { return size; }
    Usage usage() const noexcept override;
    void set_arena(unsigned arena) noexcept override { inner_->set_arena(arena); }

    // Blocks still allocated, oldest first.
    std::vector<LiveAllocation> live_allocations() const;
    // The most recent events, oldest first.
    std::vector<Event> history() const;

private:
    struct Record {
        std::size_t size;
        std::uint64_t sequence;
    };

    bool guards_intact(const unsigned char* user, std::size_t size) const noexcept;
    bool poison_intact(const unsigned char* user, std::size_t size) const noexcept;
    void record(EventKind kind, const void* pointer, std::size_t size) noexcept;
    void release_oldest() noexcept;

    std::unique_ptr<Allocator> inner_;
    DebugOptions options_;
    std::unordered_map<const void*, Record> live_;
    std::unordered_map<const void*, Record> quarantined_;
    std::deque<unsigned char*> quarantine_;
    std::size_t quarantine_held_ = 0;
    std::size_t requested_ = 0;
    std::uint64_t sequence_ = 0;
    std::array<Event, kHistory> events_{};
    std::size_t event_count_ = 0;
    bool use_after_free_ = false;
};

}  // namespace heapforge
