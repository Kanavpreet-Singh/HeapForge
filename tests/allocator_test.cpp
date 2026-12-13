// Behaviour every strategy must share, plus properties specific to each.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "heapforge/block_heap.hpp"

namespace heapforge {
namespace {

using Factory = std::unique_ptr<Allocator> (*)(PageMap&);

struct Strategy {
    const char* label;
    Factory make;
};

std::unique_ptr<Allocator> free_list(PageMap& pages, FitPolicy policy) {
    return std::make_unique<BlockHeap>(pages, std::make_unique<SingleList>(policy), "free-list");
}

void PrintTo(const Strategy& strategy, std::ostream* out) { *out << strategy.label; }

const Strategy kStrategies[] = {
    {"FirstFit", [](PageMap& p) { return free_list(p, FitPolicy::First); }},
    {"BestFit", [](PageMap& p) { return free_list(p, FitPolicy::Best); }},
    {"WorstFit", [](PageMap& p) { return free_list(p, FitPolicy::Worst); }},
    {"Segregated",
     [](PageMap& p) -> std::unique_ptr<Allocator> {
         return std::make_unique<BlockHeap>(p, std::make_unique<SegregatedLists>(), "segregated");
     }},
};

class AnyStrategy : public testing::TestWithParam<Strategy> {
protected:
    PageMap pages;
    std::unique_ptr<Allocator> heap = GetParam().make(pages);

    void expect_consistent() {
        std::string error;
        EXPECT_TRUE(heap->check(error)) << error;
    }
};

TEST_P(AnyStrategy, ReturnsAlignedWritableDistinctMemory) {
    std::vector<std::pair<unsigned char*, std::size_t>> blocks;
    for (std::size_t size : {0u, 1u, 7u, 16u, 17u, 100u, 513u, 4096u, 70000u, 3000000u}) {
        auto* p = static_cast<unsigned char*>(heap->allocate(size));
        ASSERT_NE(p, nullptr) << size;
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p) % kAlignment, 0u);
        EXPECT_GE(heap->usable_size(p), size);
        std::memset(p, static_cast<int>(blocks.size()), size);
        blocks.emplace_back(p, size);
    }
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        for (std::size_t j = 0; j < blocks[i].second; ++j) ASSERT_EQ(blocks[i].first[j], i);
        EXPECT_EQ(heap->deallocate(blocks[i].first), FreeResult::Ok);
    }
    EXPECT_EQ(heap->usage().live_blocks, 0u);
    EXPECT_EQ(heap->usage().allocated, 0u);
    EXPECT_EQ(heap->usage().requested, 0u);
    expect_consistent();
}

TEST_P(AnyStrategy, RejectsDoubleFreeAndForeignPointers) {
    void* a = heap->allocate(64);
    void* b = heap->allocate(64);
    int local = 0;
    EXPECT_EQ(heap->deallocate(&local), FreeResult::InvalidPointer);
    EXPECT_EQ(heap->deallocate(nullptr), FreeResult::InvalidPointer);
    EXPECT_EQ(heap->deallocate(static_cast<char*>(a) + 8), FreeResult::InvalidPointer);
    EXPECT_EQ(heap->deallocate(static_cast<char*>(a) + 16), FreeResult::InvalidPointer);
    EXPECT_EQ(heap->deallocate(a), FreeResult::Ok);
    EXPECT_EQ(heap->deallocate(a), FreeResult::DoubleFree);
    EXPECT_EQ(heap->deallocate(b), FreeResult::Ok);
    EXPECT_NE(heap->deallocate(b), FreeResult::Ok);
    expect_consistent();
}

TEST_P(AnyStrategy, FailsCleanlyOnImpossibleRequests) {
    EXPECT_EQ(heap->allocate(SIZE_MAX), nullptr);
    EXPECT_EQ(heap->allocate(kMaxRequest + 1), nullptr);
    expect_consistent();
}

TEST_P(AnyStrategy, SurvivesRandomChurnWithoutCorruptingContents) {
    std::mt19937 random(12345);
    std::map<unsigned char*, std::pair<std::size_t, unsigned char>> live;
    for (int step = 0; step < 20000; ++step) {
        const bool allocate = live.empty() || (random() % 100 < 55 && live.size() < 600);
        if (allocate) {
            const std::size_t size = random() % 100 == 0 ? random() % 200000 : random() % 700;
            auto* p = static_cast<unsigned char*>(heap->allocate(size));
            ASSERT_NE(p, nullptr);
            const auto tag = static_cast<unsigned char>(random());
            std::memset(p, tag, size);
            ASSERT_TRUE(live.emplace(p, std::pair{size, tag}).second) << "block handed out twice";
        } else {
            auto victim = live.begin();
            std::advance(victim, random() % live.size());
            const auto [size, tag] = victim->second;
            for (std::size_t i = 0; i < size; ++i) ASSERT_EQ(victim->first[i], tag);
            ASSERT_EQ(heap->deallocate(victim->first), FreeResult::Ok);
            live.erase(victim);
        }
        if (step % 1000 == 0) expect_consistent();
    }
    for (auto& [p, info] : live) ASSERT_EQ(heap->deallocate(p), FreeResult::Ok);
    EXPECT_EQ(heap->usage().allocated, 0u);
    EXPECT_LE(heap->usage().reserved, std::size_t{4} << 20) << "empty regions should be returned";
    expect_consistent();
}

INSTANTIATE_TEST_SUITE_P(Strategies, AnyStrategy, testing::ValuesIn(kStrategies),
                         [](const auto& param) { return std::string(param.param.label); });

// Three holes of different sizes, separated by live blocks.
struct Holes {
    void* medium;
    void* small;
    void* large;
};

Holes make_holes(Allocator& heap) {
    Holes holes{};
    holes.medium = heap.allocate(400);
    heap.allocate(16);
    holes.small = heap.allocate(200);
    heap.allocate(16);
    holes.large = heap.allocate(800);
    heap.allocate(16);
    heap.deallocate(holes.medium);
    heap.deallocate(holes.small);
    heap.deallocate(holes.large);
    return holes;
}

TEST(FitPolicies, PickDifferentHoles) {
    PageMap pages;
    {
        auto heap = free_list(pages, FitPolicy::Best);
        const Holes holes = make_holes(*heap);
        EXPECT_EQ(heap->allocate(180), holes.small);
    }
    {
        auto heap = free_list(pages, FitPolicy::Worst);
        const Holes holes = make_holes(*heap);
        void* p = heap->allocate(180);
        // The untouched tail of the region is larger than any hole.
        EXPECT_NE(p, holes.small);
        EXPECT_NE(p, holes.medium);
        EXPECT_NE(p, holes.large);
    }
    {
        auto heap = free_list(pages, FitPolicy::First);
        const Holes holes = make_holes(*heap);
        EXPECT_EQ(heap->allocate(180), holes.large);  // most recently freed
    }
}

TEST(BlockHeapTest, CoalescesNeighboursInEveryOrder) {
    PageMap pages;
    auto heap = free_list(pages, FitPolicy::First);
    void* a = heap->allocate(100);
    void* b = heap->allocate(100);
    void* c = heap->allocate(100);
    heap->allocate(16);
    heap->deallocate(a);
    heap->deallocate(c);
    heap->deallocate(b);
    EXPECT_EQ(heap->deallocate(b), FreeResult::DoubleFree) << "detected even after merging";
    EXPECT_EQ(heap->allocate(350), a);
}

TEST(BlockHeapTest, ResizesInPlaceWhenTheNeighbourAllows) {
    PageMap pages;
    auto heap = free_list(pages, FitPolicy::First);
    void* a = heap->allocate(64);
    void* b = heap->allocate(64);
    heap->allocate(16);
    EXPECT_FALSE(heap->resize(a, 200));
    heap->deallocate(b);
    EXPECT_TRUE(heap->resize(a, 140));
    EXPECT_GE(heap->usable_size(a), 140u);
    EXPECT_TRUE(heap->resize(a, 8));
    EXPECT_EQ(heap->usable_size(a), 16u);
    EXPECT_EQ(heap->usage().requested, 8u + 16u);
    std::string error;
    EXPECT_TRUE(heap->check(error)) << error;
}

TEST(SegregatedListsTest, SizeClassesAreOrdered) {
    EXPECT_EQ(SegregatedLists::class_of(32), 0u);
    EXPECT_EQ(SegregatedLists::class_of(48), 1u);
    EXPECT_EQ(SegregatedLists::class_of(512), SegregatedLists::kExactClasses - 1);
    EXPECT_EQ(SegregatedLists::class_of(528), SegregatedLists::kExactClasses);
    EXPECT_EQ(SegregatedLists::class_of(1024), SegregatedLists::kExactClasses + 1);
    unsigned previous = 0;
    for (std::size_t size = 32; size < (std::size_t{1} << 24); size += 16) {
        const unsigned current = SegregatedLists::class_of(size);
        ASSERT_GE(current, previous);
        ASSERT_LT(current, SegregatedLists::kClasses);
        previous = current;
    }
}

}  // namespace
}  // namespace heapforge
