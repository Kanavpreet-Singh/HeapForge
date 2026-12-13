// Runs one workload against one allocator and prints a line of JSON.
//
//   harness <allocator> <workload> [threads] [--latency]
//
// allocator: system, or a HeapForge strategy, optionally followed by "+cache"
// (thread caches) or "+shared" (one arena instead of one per thread).
// "system" means whatever malloc the process has, so jemalloc and mimalloc are
// measured by preloading them (see run.py).
//
// Throughput and latency come from separate runs: timing every operation would
// distort the throughput figure.
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "heapforge/heap.hpp"

namespace {

using Clock = std::chrono::steady_clock;

struct Target {
    std::unique_ptr<heapforge::Heap> heap;  // null: use malloc
    void* allocate(std::size_t size) const { return heap ? heap->allocate(size) : std::malloc(size); }
    void release(void* pointer) const {
        if (heap) heap->deallocate(pointer);
        else std::free(pointer);
    }
};

struct Workload {
    const char* name;
    std::size_t operations;  // per thread
    std::size_t slots;       // blocks a thread keeps alive
    std::size_t min_size;
    std::size_t max_size;
    unsigned rare_percent;  // chance of a request from rare_max instead
    std::size_t rare_max;
    unsigned pinned_percent;  // share of slots that are never freed once filled
};

constexpr Workload kWorkloads[] = {
    {"small", 2000000, 1000, 8, 128, 0, 0, 0},
    {"large", 100000, 100, 16 * 1024, 256 * 1024, 0, 0, 0},
    {"random", 500000, 4000, 1, 4096, 0, 0, 0},
    {"churn", 2000000, 64, 16, 512, 0, 0, 0},
    {"long-lived", 500000, 8000, 16, 1024, 0, 0, 50},
    {"mixed", 500000, 4000, 8, 256, 2, 128 * 1024, 10},
};

struct ThreadResult {
    std::vector<std::uint32_t> allocate_ns;
    std::vector<std::uint32_t> release_ns;
    std::size_t operations = 0;
};

// Writes to every page of a block, as a real program would.
void touch(void* pointer, std::size_t size) {
    auto* bytes = static_cast<volatile char*>(pointer);
    for (std::size_t i = 0; i < size; i += 4096) bytes[i] = 1;
    bytes[size - 1] = 1;
}

// Each step picks a slot: an empty one is filled, a full one is emptied.
void run_thread(const Target& target, const Workload& w, unsigned seed, bool latency, ThreadResult& result,
                std::vector<std::pair<void*, std::size_t>>& slots) {
    std::mt19937 random(seed);
    slots.assign(w.slots, {nullptr, 0});
    const std::size_t pinned = w.slots * w.pinned_percent / 100;
    if (latency) {
        result.allocate_ns.reserve(w.operations);
        result.release_ns.reserve(w.operations);
    }
    const auto timed = [latency](std::vector<std::uint32_t>& samples, auto&& operation) {
        if (!latency) return operation();
        const auto start = Clock::now();
        operation();
        samples.push_back(static_cast<std::uint32_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count()));
    };

    for (std::size_t step = 0; step < w.operations; ++step) {
        const std::size_t index = random() % w.slots;
        auto& [pointer, size] = slots[index];
        if (pointer == nullptr) {
            const bool rare = w.rare_percent != 0 && random() % 100 < w.rare_percent;
            size = rare ? w.min_size + random() % (w.rare_max - w.min_size + 1)
                        : w.min_size + random() % (w.max_size - w.min_size + 1);
            timed(result.allocate_ns, [&] { pointer = target.allocate(size); });
            if (pointer == nullptr) {
                std::fputs("allocation failed\n", stderr);
                std::exit(1);
            }
            touch(pointer, size);
        } else if (index >= pinned) {
            timed(result.release_ns, [&] { target.release(pointer); });
            pointer = nullptr;
        } else {
            continue;
        }
        ++result.operations;
    }
}

double percentile(std::vector<std::uint32_t>& samples, double fraction) {
    if (samples.empty()) return 0;
    const auto at = static_cast<std::ptrdiff_t>(fraction * static_cast<double>(samples.size() - 1));
    std::nth_element(samples.begin(), samples.begin() + at, samples.end());
    return samples[static_cast<std::size_t>(at)];
}

// Resident set size in bytes.
std::size_t resident() {
    std::FILE* file = std::fopen("/proc/self/statm", "r");
    if (file == nullptr) return 0;
    unsigned long total = 0;
    unsigned long pages = 0;
    if (std::fscanf(file, "%lu %lu", &total, &pages) != 2) pages = 0;
    std::fclose(file);
    return pages * static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
}

Target make_target(const std::string& name, unsigned threads) {
    Target target;
    if (name == "system") return target;
    heapforge::HeapConfig config;
    std::string strategy = name;
    bool shared = false;
    if (const auto plus = strategy.find("+shared"); plus != std::string::npos) {
        strategy.erase(plus);
        shared = true;
    }
    if (const auto plus = strategy.find("+cache"); plus != std::string::npos) {
        strategy.erase(plus);
        config.thread_cache = true;
    }
    const auto parsed = heapforge::strategy_from_string(strategy);
    if (!parsed) {
        std::fprintf(stderr, "unknown allocator '%s'\n", name.c_str());
        std::exit(2);
    }
    config.strategy = *parsed;
    config.arenas = shared ? 1 : threads;
    target.heap = std::make_unique<heapforge::Heap>(config);
    return target;
}

// Highest resident set size of this program. getrusage() is not usable here: its
// figure survives exec and so includes the parent process.
std::size_t peak_resident() {
    std::FILE* file = std::fopen("/proc/self/status", "r");
    if (file == nullptr) return 0;
    char line[256];
    unsigned long kib = 0;
    while (std::fgets(line, sizeof(line), file) != nullptr) {
        if (std::sscanf(line, "VmHWM: %lu kB", &kib) == 1) break;
    }
    std::fclose(file);
    return kib * std::size_t{1024};
}

// Cost of reading the clock twice, which every latency sample includes.
double timer_overhead() {
    std::vector<std::uint32_t> samples;
    for (int i = 0; i < 10000; ++i) {
        const auto start = Clock::now();
        samples.push_back(static_cast<std::uint32_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count()));
    }
    return percentile(samples, 0.50);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fputs("usage: harness <allocator> <workload> [threads] [--latency]\n", stderr);
        return 2;
    }
    const Workload* workload = nullptr;
    for (const Workload& w : kWorkloads) {
        if (std::strcmp(w.name, argv[2]) == 0) workload = &w;
    }
    if (workload == nullptr) {
        std::fprintf(stderr, "unknown workload '%s'\n", argv[2]);
        return 2;
    }
    const unsigned threads = argc > 3 ? std::max(1, std::atoi(argv[3])) : 1;
    const bool latency = argc > 4 && std::strcmp(argv[4], "--latency") == 0;

    const Target target = make_target(argv[1], threads);
    std::vector<ThreadResult> results(threads);
    std::vector<std::vector<std::pair<void*, std::size_t>>> slots(threads);

    const std::size_t baseline = resident();
    const auto start = Clock::now();
    std::vector<std::thread> workers;
    for (unsigned t = 0; t < threads; ++t) {
        workers.emplace_back([&, t] { run_thread(target, *workload, 1000 + t, latency, results[t], slots[t]); });
    }
    for (std::thread& worker : workers) worker.join();
    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();

    // Measured while the surviving blocks are still allocated.
    std::size_t live_bytes = 0;
    for (const auto& thread_slots : slots) {
        for (const auto& [pointer, size] : thread_slots) live_bytes += pointer != nullptr ? size : 0;
    }
    const std::size_t end_rss = resident();
    const std::size_t peak = peak_resident();

    std::size_t operations = 0;
    std::vector<std::uint32_t> allocate_ns;
    std::vector<std::uint32_t> release_ns;
    for (ThreadResult& r : results) {
        operations += r.operations;
        allocate_ns.insert(allocate_ns.end(), r.allocate_ns.begin(), r.allocate_ns.end());
        release_ns.insert(release_ns.end(), r.release_ns.begin(), r.release_ns.end());
    }

    std::printf("{\"allocator\": \"%s\", \"workload\": \"%s\", \"threads\": %u", argv[1], argv[2], threads);
    std::printf(", \"ops_per_second\": %.0f", static_cast<double>(operations) / seconds);
    std::printf(", \"live_bytes\": %zu, \"rss_growth\": %zu, \"peak_rss\": %zu", live_bytes,
                end_rss > baseline ? end_rss - baseline : 0, peak);
    if (latency) {
        std::printf(", \"timer_ns\": %.0f", timer_overhead());
        for (auto [label, samples] : {std::pair{"alloc", &allocate_ns}, std::pair{"free", &release_ns}}) {
            std::printf(", \"%s_p50\": %.0f, \"%s_p95\": %.0f, \"%s_p99\": %.0f", label, percentile(*samples, 0.50),
                        label, percentile(*samples, 0.95), label, percentile(*samples, 0.99));
        }
    }
    if (target.heap) {
        const heapforge::Statistics s = target.heap->statistics();
        std::printf(", \"internal_fragmentation\": %.4f, \"external_fragmentation\": %.4f",
                    s.internal_fragmentation(), s.external_fragmentation());
        std::printf(", \"reserved_bytes\": %zu, \"lock_acquisitions\": %llu, \"lock_contentions\": %llu",
                    s.reserved_bytes, static_cast<unsigned long long>(s.lock_acquisitions),
                    static_cast<unsigned long long>(s.lock_contentions));
    }
    std::puts("}");

    for (const auto& thread_slots : slots) {
        for (const auto& [pointer, size] : thread_slots) {
            if (pointer != nullptr) target.release(pointer);
        }
    }
    return 0;
}
