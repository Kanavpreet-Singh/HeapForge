#include "heapforge/free_index.hpp"

#include <bit>

namespace heapforge {
namespace {

void push(Block*& head, Block* block) noexcept {
    links(block) = {head, nullptr};
    if (head != nullptr) links(head).prev = block;
    head = block;
}

void unlink(Block*& head, Block* block) noexcept {
    const FreeLinks own = links(block);
    if (own.prev != nullptr) links(own.prev).next = own.next;
    else head = own.next;
    if (own.next != nullptr) links(own.next).prev = own.prev;
}

}  // namespace

void SingleList::insert(Block* block) noexcept {
    push(head_, block);
    ++count_;
}

void SingleList::remove(Block* block) noexcept {
    unlink(head_, block);
    --count_;
}

Block* SingleList::find(std::size_t size) const noexcept {
    Block* chosen = nullptr;
    for (Block* block = head_; block != nullptr; block = links(block).next) {
        if (block->size() < size) continue;
        if (policy_ == FitPolicy::First) return block;
        if (chosen == nullptr || (policy_ == FitPolicy::Best ? block->size() < chosen->size()
                                                             : block->size() > chosen->size())) {
            chosen = block;
            if (policy_ == FitPolicy::Best && block->size() == size) break;
        }
    }
    return chosen;
}

unsigned SegregatedLists::class_of(std::size_t size) noexcept {
    if (size <= kExactLimit) return static_cast<unsigned>((size - 32) / 16);
    // 513..1023 is the first shared class, 1024..2047 the second, and so on.
    const unsigned index = kExactClasses + static_cast<unsigned>(std::bit_width(size)) - 10;
    return index < kClasses ? index : kClasses - 1;
}

void SegregatedLists::insert(Block* block) noexcept {
    const unsigned index = class_of(block->size());
    push(heads_[index], block);
    non_empty_ |= std::uint64_t{1} << index;
    ++count_;
}

void SegregatedLists::remove(Block* block) noexcept {
    const unsigned index = class_of(block->size());
    unlink(heads_[index], block);
    if (heads_[index] == nullptr) non_empty_ &= ~(std::uint64_t{1} << index);
    --count_;
}

Block* SegregatedLists::find(std::size_t size) const noexcept {
    const unsigned index = class_of(size);
    // The request's own class may hold blocks that are too small, so search it.
    for (Block* block = heads_[index]; block != nullptr; block = links(block).next) {
        if (block->size() >= size) return block;
    }
    if (index + 1 >= kClasses) return nullptr;
    const std::uint64_t larger = non_empty_ & (~std::uint64_t{0} << (index + 1));
    return larger == 0 ? nullptr : heads_[std::countr_zero(larger)];
}

}  // namespace heapforge
