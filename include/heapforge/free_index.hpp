#pragma once

#include <cstddef>
#include <cstdint>

#include "heapforge/block.hpp"

namespace heapforge {

enum class FitPolicy { First, Best, Worst };

// Which free block should serve a request. Intrusive: no memory of its own.
class FreeIndex {
public:
    virtual ~FreeIndex() = default;
    virtual void insert(Block* block) noexcept = 0;
    virtual void remove(Block* block) noexcept = 0;
    // A free block of at least `size` bytes, still in the index, or nullptr.
    virtual Block* find(std::size_t size) const noexcept = 0;
    virtual std::size_t count() const noexcept = 0;
};

// Strategy A: one unordered list, most recently freed first.
class SingleList final : public FreeIndex {
public:
    explicit SingleList(FitPolicy policy) : policy_(policy) {}
    void insert(Block* block) noexcept override;
    void remove(Block* block) noexcept override;
    Block* find(std::size_t size) const noexcept override;
    std::size_t count() const noexcept override { return count_; }

private:
    FitPolicy policy_;
    Block* head_ = nullptr;
    std::size_t count_ = 0;
};

// Strategy B: one list per size class. Sizes up to 512 bytes have a class each,
// so any block found there fits exactly; larger sizes share power-of-two
// classes. A bitmap finds the next non-empty class without scanning.
class SegregatedLists final : public FreeIndex {
public:
    static constexpr std::size_t kExactLimit = 512;
    static constexpr unsigned kExactClasses = (kExactLimit - 32) / 16 + 1;
    static constexpr unsigned kClasses = 64;

    static unsigned class_of(std::size_t size) noexcept;

    void insert(Block* block) noexcept override;
    void remove(Block* block) noexcept override;
    Block* find(std::size_t size) const noexcept override;
    std::size_t count() const noexcept override { return count_; }

private:
    Block* heads_[kClasses] = {};
    std::uint64_t non_empty_ = 0;
    std::size_t count_ = 0;
};

}  // namespace heapforge
