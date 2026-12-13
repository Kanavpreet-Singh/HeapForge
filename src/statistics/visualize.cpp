#include "heapforge/visualize.hpp"

#include <algorithm>
#include <map>

namespace heapforge {

std::vector<SnapshotRegion> snapshot(const Heap& heap) {
    std::map<const void*, SnapshotRegion> regions;  // ordered by address
    heap.walk([&regions](const BlockInfo& block) {
        const auto offset = static_cast<std::size_t>(static_cast<const char*>(block.address) -
                                                     static_cast<const char*>(block.region));
        regions[block.region].blocks.push_back({offset, block.size, block.requested, block.used});
    });
    std::vector<SnapshotRegion> result;
    result.reserve(regions.size());
    for (auto& [address, region] : regions) result.push_back(std::move(region));
    return result;
}

std::string render_map(const std::vector<SnapshotRegion>& regions, std::size_t width) {
    std::string out;
    width = std::max<std::size_t>(width, 1);
    for (std::size_t r = 0; r < regions.size(); ++r) {
        const auto& blocks = regions[r].blocks;
        if (blocks.empty()) continue;
        const std::size_t extent = blocks.back().offset + blocks.back().size;
        const std::size_t cell = (extent + width - 1) / width;
        std::vector<char> line(width, ' ');
        for (const SnapshotBlock& block : blocks) {
            for (std::size_t i = block.offset / cell; i <= (block.offset + block.size - 1) / cell && i < width; ++i) {
                const char mark = block.used ? '#' : '.';
                line[i] = line[i] == ' ' || line[i] == mark ? mark : '+';
            }
        }
        out += "region " + std::to_string(r) + " (" + std::to_string(extent / 1024) + " KiB, " +
               std::to_string(cell) + " B per cell) |" + std::string(line.begin(), line.end()) + "|\n";
    }
    return out;
}

std::string to_json(const std::vector<SnapshotRegion>& regions) {
    std::string out = "[";
    for (const SnapshotRegion& region : regions) {
        out += out.size() > 1 ? ",[" : "[";
        for (std::size_t i = 0; i < region.blocks.size(); ++i) {
            const SnapshotBlock& b = region.blocks[i];
            out += (i != 0 ? ",[" : "[") + std::to_string(b.offset) + "," + std::to_string(b.size) + "," +
                   std::to_string(b.requested) + "," + (b.used ? "1]" : "0]");
        }
        out += "]";
    }
    return out + "]";
}

}  // namespace heapforge
