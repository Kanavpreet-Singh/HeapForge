// The thread-safe heap: statistics, realloc, thread caches and debug checks.
#include <gtest/gtest.h>

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "heapforge/heap.hpp"
#include "heapforge/visualize.hpp"

namespace heapforge {
namespace {

std::vector<FreeResult> g_errors;
std::mutex g_errors_mutex;
void collect(FreeResult result, const void*) {
    std::lock_guard<std::mutex> guard(g_errors_mutex);
    g_errors.push_back(result);
}

HeapConfig config(Strategy strategy, unsigned arenas = 1, bool cache = false, bool debug = false) {
    HeapConfig c;
    c.strategy = strategy;
    c.arenas = arenas;
    c.thread_cache = cache;
    c.debug.enabled = debug;
    c.on_error = collect;
    return c;
}

void expect_consistent(const Heap& heap) {
    std::string error;
    EXPECT_TRUE(heap.check(error)) << error;
}

TEST(StrategyNames, RoundTrip) {
    for (Strategy s : {Strategy::FirstFit, Strategy::BestFit, Strategy::WorstFit, Strategy::Segregated,
                       Strategy::Buddy, Strategy::Slab}) {
        EXPECT_EQ(strategy_from_string(to_string(s)), s);
    }
    EXPECT_FALSE(strategy_from_string("jemalloc").has_value());
}

TEST(HeapStatistics, CountsAndFragmentation) {
    Heap heap(config(Strategy::Segregated));
    void* a = heap.allocate(100);
    void* b = heap.allocate(200);
    void* c = heap.allocate(100);
    Statistics s = heap.statistics();
    EXPECT_EQ(s.allocation_count, 3u);
    EXPECT_EQ(s.live_blocks, 3u);
    EXPECT_EQ(s.requested_bytes, 400u);
    EXPECT_EQ(s.allocated_bytes, 128u + 224u + 128u);
    EXPECT_GE(s.reserved_bytes, s.allocated_bytes + s.free_bytes);
    EXPECT_EQ(s.external_fragmentation(), 0.0) << "one free block at the end";
    EXPECT_NEAR(s.internal_fragmentation(), 1.0 - 400.0 / 480.0, 1e-9);

    heap.deallocate(b);
    s = heap.statistics();
    EXPECT_EQ(s.free_blocks, 2u);
    EXPECT_GT(s.external_fragmentation(), 0.0);
    EXPECT_EQ(s.peak_allocated_bytes, 480u);

    EXPECT_EQ(heap.allocate(kMaxRequest + 1), nullptr);
    EXPECT_EQ(heap.statistics().failed_allocations, 1u);
    EXPECT_NE(to_json(heap.statistics()).find("\"live_blocks\": 2,"), std::string::npos);
    heap.deallocate(a);
    heap.deallocate(c);
}

TEST(HeapRealloc, PreservesContentsAcrossGrowthAndShrinking) {
    for (Strategy strategy : {Strategy::FirstFit, Strategy::Segregated, Strategy::Buddy, Strategy::Slab}) {
        SCOPED_TRACE(to_string(strategy));
        Heap heap(config(strategy));
        auto* p = static_cast<unsigned char*>(heap.reallocate(nullptr, 40));
        ASSERT_NE(p, nullptr);
        for (int i = 0; i < 40; ++i) p[i] = static_cast<unsigned char>(i);
        for (std::size_t size : {41u, 500u, 9000u, 3000000u, 64u, 40u}) {
            p = static_cast<unsigned char*>(heap.reallocate(p, size));
            ASSERT_NE(p, nullptr);
            for (int i = 0; i < 40; ++i) ASSERT_EQ(p[i], i) << size;
        }
        EXPECT_EQ(heap.reallocate(p, kMaxRequest + 1), nullptr);
        EXPECT_EQ(p[39], 39) << "a failed realloc leaves the block alone";
        EXPECT_EQ(heap.reallocate(p, 0), nullptr);
        EXPECT_EQ(heap.statistics().live_blocks, 0u);
        expect_consistent(heap);
    }
}

TEST(HeapErrors, ReportsBadFreesThroughTheHandler) {
    g_errors.clear();
    Heap heap(config(Strategy::Segregated, 2));
    int local = 0;
    heap.deallocate(nullptr);
    heap.deallocate(&local);
    void* p = heap.allocate(32);
    heap.deallocate(p);
    heap.deallocate(p);
    EXPECT_EQ(heap.reallocate(&local, 10), nullptr);
    EXPECT_EQ(g_errors, (std::vector{FreeResult::InvalidPointer, FreeResult::DoubleFree, FreeResult::InvalidPointer}));
    EXPECT_EQ(heap.statistics().invalid_frees, 2u);
    EXPECT_EQ(heap.statistics().double_frees, 1u);
}

TEST(HeapThreadCache, ReusesBlocksWithoutLocking) {
    g_errors.clear();
    Heap heap(config(Strategy::Segregated, 1, true));
    void* p = heap.allocate(64);
    const auto locks = heap.statistics().lock_acquisitions;
    heap.deallocate(p);
    EXPECT_EQ(heap.allocate(64), p);
    // Only the two statistics() calls themselves took the lock.
    EXPECT_EQ(heap.statistics().lock_acquisitions, locks + 1);
    heap.deallocate(p);
    heap.deallocate(p);
    EXPECT_EQ(g_errors, std::vector{FreeResult::DoubleFree});
    heap.flush_thread_cache();
    const Statistics s = heap.statistics();
    EXPECT_EQ(s.cached_bytes, 0u);
    EXPECT_EQ(s.allocated_bytes, 0u);
    EXPECT_EQ(s.live_blocks, 0u);
    expect_consistent(heap);
}

struct Shared {
    std::mutex mutex;
    std::vector<std::pair<unsigned char*, std::size_t>> blocks;
};

// Threads allocate, fill, hand blocks to each other and free what they receive.
void stress(Heap& heap) {
    Shared shared;
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&heap, &shared, t] {
            std::mt19937 random(static_cast<unsigned>(t + 1));
            for (int step = 0; step < 3000; ++step) {
                const std::size_t size = 1 + random() % (random() % 50 == 0 ? 20000 : 400);
                auto* p = static_cast<unsigned char*>(heap.allocate(size));
                ASSERT_NE(p, nullptr);
                std::memset(p, static_cast<int>(size & 0xFF), size);
                std::pair<unsigned char*, std::size_t> other{nullptr, 0};
                {
                    std::lock_guard<std::mutex> guard(shared.mutex);
                    shared.blocks.emplace_back(p, size);
                    if (shared.blocks.size() > 64) {
                        const std::size_t pick = random() % shared.blocks.size();
                        other = shared.blocks[pick];
                        shared.blocks[pick] = shared.blocks.back();
                        shared.blocks.pop_back();
                    }
                }
                if (other.first != nullptr) {
                    ASSERT_TRUE(std::all_of(other.first, other.first + other.second,
                                            [&](unsigned char b) { return b == (other.second & 0xFF); }));
                    heap.deallocate(other.first);
                }
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
    for (auto& [p, size] : shared.blocks) heap.deallocate(p);
}

TEST(HeapThreads, SurvivesCrossThreadFrees) {
    for (Strategy strategy : {Strategy::Segregated, Strategy::BestFit, Strategy::Buddy, Strategy::Slab}) {
        for (bool cache : {false, true}) {
            SCOPED_TRACE(std::string(to_string(strategy)) + (cache ? " cached" : ""));
            g_errors.clear();
            Heap heap(config(strategy, 4, cache));
            stress(heap);
            heap.flush_thread_cache();
            const Statistics s = heap.statistics();
            EXPECT_EQ(s.allocation_count, s.deallocation_count);
            EXPECT_EQ(s.allocated_bytes, 0u) << "exiting threads return their caches";
            EXPECT_TRUE(g_errors.empty());
            expect_consistent(heap);
        }
    }
}

TEST(HeapThreads, AThreadMayOutliveAHeapItCachedFor) {
    std::mutex mutex;
    std::condition_variable changed;
    int stage = 0;
    auto heap = std::make_unique<Heap>(config(Strategy::Segregated, 1, true));
    std::thread thread([&] {
        heap->deallocate(heap->allocate(32));
        std::unique_lock<std::mutex> lock(mutex);
        stage = 1;
        changed.notify_all();
        changed.wait(lock, [&] { return stage == 2; });
    });
    {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [&] { return stage == 1; });
        heap.reset();
        stage = 2;
        changed.notify_all();
    }
    thread.join();
}

class HeapDebug : public testing::TestWithParam<Strategy> {
protected:
    void SetUp() override { g_errors.clear(); }
    Heap heap{config(GetParam(), 1, false, true)};
};

TEST_P(HeapDebug, FindsOverflowAndUnderflow) {
    auto* a = static_cast<unsigned char*>(heap.allocate(10));
    auto* b = static_cast<unsigned char*>(heap.allocate(10));
    a[10] = 0;
    std::string error;
    EXPECT_FALSE(heap.check(error));
    EXPECT_NE(error.find("guard"), std::string::npos);
    heap.deallocate(a);
    b[-1] = 0;
    heap.deallocate(b);
    EXPECT_EQ(g_errors, (std::vector{FreeResult::Corrupted, FreeResult::Corrupted}));
}

TEST_P(HeapDebug, FindsWritesAfterFreeAndDoubleFree) {
    auto* p = static_cast<unsigned char*>(heap.allocate(32));
    EXPECT_EQ(p[0], 0xCD) << "new memory is poisoned";
    heap.deallocate(p);
    EXPECT_EQ(p[0], 0xDD) << "freed memory is poisoned";
    heap.deallocate(p);
    EXPECT_EQ(g_errors, std::vector{FreeResult::DoubleFree});
    expect_consistent(heap);
    p[5] = 1;
    std::string error;
    EXPECT_FALSE(heap.check(error));
    EXPECT_NE(error.find("after it was freed"), std::string::npos);
}

TEST_P(HeapDebug, ListsLeaksInAllocationOrder) {
    void* a = heap.allocate(11);
    void* b = heap.allocate(22);
    void* c = heap.allocate(33);
    heap.deallocate(b);
    const auto leaks = heap.leaks();
    ASSERT_EQ(leaks.size(), 2u);
    EXPECT_EQ(leaks[0].pointer, a);
    EXPECT_EQ(leaks[0].size, 11u);
    EXPECT_EQ(leaks[1].pointer, c);
    EXPECT_LT(leaks[0].sequence, leaks[1].sequence);
    heap.deallocate(a);
    heap.deallocate(c);
    EXPECT_TRUE(heap.leaks().empty());
}

TEST_P(HeapDebug, WorksUnderThreads) {
    stress(heap);
    EXPECT_TRUE(g_errors.empty());
    EXPECT_TRUE(heap.leaks().empty());
    expect_consistent(heap);
}

INSTANTIATE_TEST_SUITE_P(Strategies, HeapDebug,
                         testing::Values(Strategy::Segregated, Strategy::Buddy, Strategy::Slab),
                         [](const auto& param) {
                             std::string name = to_string(param.param);
                             std::erase(name, '-');
                             return name;
                         });

TEST(Visualization, SnapshotAndMapReflectUsedAndFreeBlocks) {
    Heap heap(config(Strategy::Segregated));
    void* a = heap.allocate(200000);
    void* b = heap.allocate(200000);
    heap.deallocate(a);
    const auto regions = snapshot(heap);
    ASSERT_EQ(regions.size(), 1u);
    ASSERT_EQ(regions[0].blocks.size(), 3u);
    EXPECT_FALSE(regions[0].blocks[0].used);
    EXPECT_TRUE(regions[0].blocks[1].used);
    EXPECT_EQ(regions[0].blocks[1].requested, 200000u);
    const std::string map = render_map(regions, 10);
    EXPECT_NE(map.find('#'), std::string::npos);
    EXPECT_NE(map.find('.'), std::string::npos);
    EXPECT_EQ(to_json(regions).front(), '[');
    heap.deallocate(b);
}

}  // namespace
}  // namespace heapforge
