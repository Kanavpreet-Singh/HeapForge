#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "heapforge/heap.hpp"

namespace heapforge {

struct SnapshotBlock {
    std::size_t offset;  // from the start of its region
    std::size_t size;
    std::size_t requested;
    bool used;
};
struct SnapshotRegion {
    std::vector<SnapshotBlock> blocks;  // in address order
};

// A copy of every block in the heap, regions in address order.
std::vector<SnapshotRegion> snapshot(const Heap& heap);

// One line per region, `width` characters wide: '#' used, '.' free, '+' both,
// blank for metadata.
std::string render_map(const std::vector<SnapshotRegion>& regions, std::size_t width = 64);

std::string to_json(const std::vector<SnapshotRegion>& regions);

}  // namespace heapforge
