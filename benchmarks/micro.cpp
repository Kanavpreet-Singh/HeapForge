// Google Benchmark microbenchmarks: the cost of one allocate/free pair.
#include <benchmark/benchmark.h>

#include <cstdlib>

#include "heapforge/heap.hpp"

namespace {

void pair_malloc(benchmark::State& state) {
    const auto size = static_cast<std::size_t>(state.range(0));
    for (auto _ : state) {
        void* p = std::malloc(size);
        benchmark::DoNotOptimize(p);
        std::free(p);
    }
}

void pair_heapforge(benchmark::State& state, heapforge::Strategy strategy, bool cache) {
    heapforge::HeapConfig config;
    config.strategy = strategy;
    config.thread_cache = cache;
    heapforge::Heap heap(config);
    const auto size = static_cast<std::size_t>(state.range(0));
    for (auto _ : state) {
        void* p = heap.allocate(size);
        benchmark::DoNotOptimize(p);
        heap.deallocate(p);
    }
}

#define SIZES Arg(16)->Arg(256)->Arg(4096)
BENCHMARK(pair_malloc)->SIZES;
BENCHMARK_CAPTURE(pair_heapforge, first_fit, heapforge::Strategy::FirstFit, false)->SIZES;
BENCHMARK_CAPTURE(pair_heapforge, segregated, heapforge::Strategy::Segregated, false)->SIZES;
BENCHMARK_CAPTURE(pair_heapforge, segregated_cached, heapforge::Strategy::Segregated, true)->SIZES;
BENCHMARK_CAPTURE(pair_heapforge, buddy, heapforge::Strategy::Buddy, false)->SIZES;
BENCHMARK_CAPTURE(pair_heapforge, slab, heapforge::Strategy::Slab, false)->SIZES;

}  // namespace
