add_library(heapforge STATIC
    core/os_memory.cpp
    core/page_map.cpp
    core/region.cpp
    core/api.cpp
    arenas/heap.cpp
    diagnostics/debug.cpp
    statistics/statistics.cpp
    statistics/visualize.cpp
    allocators/block_heap.cpp
    allocators/buddy.cpp
    allocators/free_index.cpp
    allocators/slab.cpp
)
target_include_directories(heapforge PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(heapforge PUBLIC Threads::Threads PRIVATE heapforge_options)
