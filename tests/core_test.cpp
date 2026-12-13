#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>

#include "heapforge/os_memory.hpp"
#include "heapforge/page_map.hpp"

namespace heapforge {
namespace {

TEST(OsMemory, MapsAlignedZeroedWritableMemory) {
    auto* memory = static_cast<unsigned char*>(map_pages(100));
    ASSERT_NE(memory, nullptr);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(memory) % kGranule, 0u);
    for (std::size_t i = 0; i < kGranule; ++i) ASSERT_EQ(memory[i], 0);
    std::memset(memory, 0xAB, kGranule);
    unmap_pages(memory, 100);
}

TEST(OsMemory, RejectsImpossibleSizes) {
    EXPECT_EQ(map_pages(0), nullptr);
    EXPECT_EQ(map_pages(SIZE_MAX), nullptr);
}

TEST(PageMapTest, FindsOwnerForEveryByteOfARange) {
    PageMap map;
    auto* memory = static_cast<char*>(map_pages(3 * kGranule));
    ASSERT_NE(memory, nullptr);
    int owner = 0;
    ASSERT_TRUE(map.set(memory, 3 * kGranule, &owner));
    EXPECT_EQ(map.find(memory), &owner);
    EXPECT_EQ(map.find(memory + 3 * kGranule - 1), &owner);
    EXPECT_EQ(map.find(memory + 3 * kGranule), nullptr);
    map.clear(memory, 3 * kGranule);
    EXPECT_EQ(map.find(memory), nullptr);
    unmap_pages(memory, 3 * kGranule);
}

TEST(PageMapTest, ForeignPointersHaveNoOwner) {
    PageMap map;
    int local = 0;
    EXPECT_EQ(map.find(&local), nullptr);
    EXPECT_EQ(map.find(nullptr), nullptr);
    EXPECT_EQ(map.find(reinterpret_cast<void*>(~std::uintptr_t{0})), nullptr);
}

}  // namespace
}  // namespace heapforge
