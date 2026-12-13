#include "heapforge/os_memory.hpp"

#include <sys/mman.h>

#include <cstdint>

namespace heapforge {

void* map_pages(std::size_t bytes) noexcept {
    if (bytes == 0 || bytes > (std::size_t{1} << 46)) return nullptr;
    bytes = align_up(bytes, kGranule);
    // mmap only guarantees page alignment: over-allocate, then trim both ends.
    const std::size_t padded = bytes + kGranule;
    void* raw = ::mmap(nullptr, padded, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) return nullptr;
    const auto start = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = align_up(start, kGranule);
    if (aligned != start) ::munmap(raw, aligned - start);
    const std::size_t tail = start + padded - (aligned + bytes);
    if (tail != 0) ::munmap(reinterpret_cast<void*>(aligned + bytes), tail);
    return reinterpret_cast<void*>(aligned);
}

void unmap_pages(void* base, std::size_t bytes) noexcept {
    if (base != nullptr) ::munmap(base, align_up(bytes, kGranule));
}

}  // namespace heapforge
