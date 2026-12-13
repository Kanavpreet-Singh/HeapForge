// heapforge-viz: run a synthetic workload and show what it does to the heap.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "heapforge/visualize.hpp"

namespace {

void usage() {
    std::puts(
        "usage: heapforge-viz [options]\n"
        "  --strategy NAME  first-fit, best-fit, worst-fit, segregated, buddy, slab\n"
        "  --steps N        operations to run (default 20000)\n"
        "  --max-size N     largest request in bytes (default 2048)\n"
        "  --seed N         random seed (default 1)\n"
        "  --width N        characters per region line (default 64)\n"
        "  --csv FILE       write fragmentation over time\n"
        "  --json FILE      write the final statistics and block layout");
}

bool write_file(const std::string& path, const std::string& text) {
    std::FILE* file = std::fopen(path.c_str(), "w");
    if (file == nullptr) return false;
    const bool ok = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    return std::fclose(file) == 0 && ok;
}

}  // namespace

int main(int argc, char** argv) {
    using namespace heapforge;
    HeapConfig config;
    std::size_t steps = 20000;
    std::size_t max_size = 2048;
    std::size_t width = 64;
    unsigned seed = 1;
    std::string csv_path;
    std::string json_path;

    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        if (option == "--help") return usage(), 0;
        if (i + 1 >= argc) return usage(), 2;
        const char* value = argv[++i];
        if (option == "--strategy") {
            const auto strategy = strategy_from_string(value);
            if (!strategy) return std::fprintf(stderr, "unknown strategy '%s'\n", value), 2;
            config.strategy = *strategy;
        } else if (option == "--steps") {
            steps = std::strtoull(value, nullptr, 10);
        } else if (option == "--max-size") {
            max_size = std::strtoull(value, nullptr, 10);
        } else if (option == "--seed") {
            seed = static_cast<unsigned>(std::strtoul(value, nullptr, 10));
        } else if (option == "--width") {
            width = std::strtoull(value, nullptr, 10);
        } else if (option == "--csv") {
            csv_path = value;
        } else if (option == "--json") {
            json_path = value;
        } else {
            return usage(), 2;
        }
    }
    if (max_size == 0) max_size = 1;

    Heap heap(config);
    std::mt19937 random(seed);
    std::vector<void*> live;
    std::string csv = "step,reserved,allocated,requested,free,largest_free,internal,external\n";
    const std::size_t sample_every = steps / 200 + 1;

    for (std::size_t step = 0; step < steps; ++step) {
        // Alternate phases of growth and decay, which is what fragments a heap.
        const unsigned allocate_percent = (step * 8 / (steps + 1)) % 2 == 0 ? 65 : 40;
        if (live.empty() || random() % 100 < allocate_percent) {
            // Mostly small requests, with a tail up to max_size.
            const std::size_t limit = random() % 10 == 0 ? max_size : max_size / 8 + 1;
            if (void* p = heap.allocate(1 + random() % limit)) live.push_back(p);
        } else {
            const std::size_t pick = random() % live.size();
            heap.deallocate(live[pick]);
            live[pick] = live.back();
            live.pop_back();
        }
        if (step % sample_every == 0) {
            const Statistics s = heap.statistics();
            char row[200];
            std::snprintf(row, sizeof(row), "%zu,%zu,%zu,%zu,%zu,%zu,%.4f,%.4f\n", step, s.reserved_bytes,
                          s.allocated_bytes, s.requested_bytes, s.free_bytes, s.largest_free_block,
                          s.internal_fragmentation(), s.external_fragmentation());
            csv += row;
        }
    }

    const Statistics s = heap.statistics();
    const auto regions = snapshot(heap);
    std::printf("strategy: %s, %zu operations, seed %u\n\n", to_string(config.strategy), steps, seed);
    std::fputs(render_map(regions, width).c_str(), stdout);
    std::printf(
        "\nreserved            %12zu bytes\n"
        "allocated           %12zu bytes in %zu blocks\n"
        "requested           %12zu bytes\n"
        "free                %12zu bytes in %zu blocks\n"
        "largest free block  %12zu bytes\n"
        "peak allocated      %12zu bytes\n"
        "internal fragmentation  %5.1f%%\n"
        "external fragmentation  %5.1f%%\n",
        s.reserved_bytes, s.allocated_bytes, s.live_blocks, s.requested_bytes, s.free_bytes, s.free_blocks,
        s.largest_free_block, s.peak_allocated_bytes, 100 * s.internal_fragmentation(),
        100 * s.external_fragmentation());

    if (!csv_path.empty() && !write_file(csv_path, csv)) {
        return std::fprintf(stderr, "cannot write %s\n", csv_path.c_str()), 1;
    }
    if (!json_path.empty() &&
        !write_file(json_path, "{\"strategy\": \"" + std::string(to_string(config.strategy)) +
                                   "\", \"statistics\": " + to_json(s) + ", \"regions\": " + to_json(regions) + "}\n")) {
        return std::fprintf(stderr, "cannot write %s\n", json_path.c_str()), 1;
    }
    for (void* p : live) heap.deallocate(p);
    return 0;
}
