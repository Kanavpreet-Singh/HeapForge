#include "heapforge/statistics.hpp"

#include <cstdio>

namespace heapforge {

std::string to_json(const Statistics& s) {
    std::string out = "{";
    const auto field = [&out](const char* name, unsigned long long value) {
        out += "\"";
        out += name;
        out += "\": " + std::to_string(value) + ", ";
    };
    field("reserved_bytes", s.reserved_bytes);
    field("allocated_bytes", s.allocated_bytes);
    field("requested_bytes", s.requested_bytes);
    field("cached_bytes", s.cached_bytes);
    field("free_bytes", s.free_bytes);
    field("largest_free_block", s.largest_free_block);
    field("free_blocks", s.free_blocks);
    field("live_blocks", s.live_blocks);
    field("allocation_count", s.allocation_count);
    field("deallocation_count", s.deallocation_count);
    field("failed_allocations", s.failed_allocations);
    field("invalid_frees", s.invalid_frees);
    field("double_frees", s.double_frees);
    field("corrupted_frees", s.corrupted_frees);
    field("peak_allocated_bytes", s.peak_allocated_bytes);
    field("peak_reserved_bytes", s.peak_reserved_bytes);
    field("lock_acquisitions", s.lock_acquisitions);
    field("lock_contentions", s.lock_contentions);
    char ratios[96];
    std::snprintf(ratios, sizeof(ratios), "\"internal_fragmentation\": %.4f, \"external_fragmentation\": %.4f}",
                  s.internal_fragmentation(), s.external_fragmentation());
    return out + ratios;
}

}  // namespace heapforge
