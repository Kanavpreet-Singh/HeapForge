#include "heapforge/debug.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace heapforge {
namespace {

constexpr unsigned char kGuardByte = 0xFD;
constexpr unsigned char kFreshByte = 0xCD;
constexpr unsigned char kFreedByte = 0xDD;

bool all_equal(const unsigned char* bytes, std::size_t count, unsigned char value) {
    return std::all_of(bytes, bytes + count, [value](unsigned char b) { return b == value; });
}

}  // namespace

DebugAllocator::DebugAllocator(PageMap& pages, std::unique_ptr<Allocator> inner, DebugOptions options)
    : Allocator(pages), inner_(std::move(inner)), options_(options) {}

void DebugAllocator::record(EventKind kind, const void* pointer, std::size_t size) noexcept {
    events_[event_count_ % kHistory] = {kind, pointer, size, ++sequence_};
    ++event_count_;
}

void* DebugAllocator::allocate(std::size_t size) noexcept {
    if (size > kMaxRequest) return nullptr;
    auto* base = static_cast<unsigned char*>(inner_->allocate(size + 2 * kGuard));
    if (base == nullptr) return nullptr;
    unsigned char* user = base + kGuard;
    std::memset(base, kGuardByte, kGuard);
    std::memset(user + size, kGuardByte, kGuard);
    if (options_.poison) std::memset(user, kFreshByte, size);
    record(EventKind::Allocate, user, size);
    live_[user] = {size, sequence_};
    requested_ += size;
    return user;
}

bool DebugAllocator::guards_intact(const unsigned char* user, std::size_t size) const noexcept {
    return all_equal(user - kGuard, kGuard, kGuardByte) && all_equal(user + size, kGuard, kGuardByte);
}

bool DebugAllocator::poison_intact(const unsigned char* user, std::size_t size) const noexcept {
    return !options_.poison || all_equal(user, size, kFreedByte);
}

void DebugAllocator::release_oldest() noexcept {
    unsigned char* user = quarantine_.front();
    quarantine_.pop_front();
    const auto entry = quarantined_.find(user);
    const std::size_t size = entry->second.size;
    if (!poison_intact(user, size) || !guards_intact(user, size)) use_after_free_ = true;
    quarantine_held_ -= size;
    quarantined_.erase(entry);
    inner_->deallocate(user - kGuard);
}

FreeResult DebugAllocator::deallocate(void* pointer) noexcept {
    const auto entry = live_.find(pointer);
    if (entry == live_.end()) {
        record(EventKind::RejectedFree, pointer, 0);
        return quarantined_.count(pointer) != 0 ? FreeResult::DoubleFree : FreeResult::InvalidPointer;
    }
    auto* user = static_cast<unsigned char*>(pointer);
    const Record info = entry->second;
    const bool intact = guards_intact(user, info.size);
    live_.erase(entry);
    requested_ -= info.size;
    record(EventKind::Free, pointer, info.size);
    if (!intact) return FreeResult::Corrupted;  // left allocated, for inspection

    if (options_.poison) std::memset(user, kFreedByte, info.size);
    quarantined_[user] = info;
    quarantine_.push_back(user);
    quarantine_held_ += info.size;
    while (!quarantine_.empty() && quarantine_held_ > options_.quarantine_bytes) release_oldest();
    return FreeResult::Ok;
}

std::size_t DebugAllocator::usable_size(const void* pointer) const noexcept {
    // Exactly what was asked for: the next byte is a guard.
    const auto entry = live_.find(pointer);
    if (entry == live_.end()) return 0;
    return entry->second.size == 0 ? 1 : entry->second.size;
}

bool DebugAllocator::check(std::string& error) const {
    if (use_after_free_) {
        error = "memory was written after it was freed";
        return false;
    }
    for (const auto& [pointer, info] : live_) {
        if (!guards_intact(static_cast<const unsigned char*>(pointer), info.size)) {
            error = "guard bytes overwritten: buffer overflow or underflow";
            return false;
        }
    }
    for (const auto& [pointer, info] : quarantined_) {
        if (!poison_intact(static_cast<const unsigned char*>(pointer), info.size)) {
            error = "memory was written after it was freed";
            return false;
        }
    }
    return inner_->check(error);
}

Usage DebugAllocator::usage() const noexcept {
    Usage usage = inner_->usage();
    usage.requested = requested_;
    return usage;
}

std::vector<LiveAllocation> DebugAllocator::live_allocations() const {
    std::vector<LiveAllocation> result;
    result.reserve(live_.size());
    for (const auto& [pointer, info] : live_) result.push_back({pointer, info.size, info.sequence});
    std::sort(result.begin(), result.end(),
              [](const LiveAllocation& a, const LiveAllocation& b) { return a.sequence < b.sequence; });
    return result;
}

std::vector<Event> DebugAllocator::history() const {
    std::vector<Event> result;
    const std::size_t stored = std::min(event_count_, kHistory);
    for (std::size_t i = event_count_ - stored; i < event_count_; ++i) result.push_back(events_[i % kHistory]);
    return result;
}

}  // namespace heapforge
