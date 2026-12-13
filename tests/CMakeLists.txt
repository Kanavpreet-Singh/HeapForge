find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(heapforge_tests
    core_test.cpp
    allocator_test.cpp
    heap_test.cpp
)
target_link_libraries(heapforge_tests PRIVATE heapforge heapforge_options GTest::gtest_main)
gtest_discover_tests(heapforge_tests DISCOVERY_MODE PRE_TEST)
