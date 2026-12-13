find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(heapforge_tests
    core_test.cpp
    allocator_test.cpp
    heap_test.cpp
)
target_link_libraries(heapforge_tests PRIVATE heapforge heapforge_options GTest::gtest_main)
gtest_discover_tests(heapforge_tests DISCOVERY_MODE PRE_TEST)

add_executable(heapforge_c_api_test c_api_test.c)
target_link_libraries(heapforge_c_api_test PRIVATE heapforge heapforge_options)
target_compile_options(heapforge_c_api_test PRIVATE -UNDEBUG)  # the test is its asserts
set_target_properties(heapforge_c_api_test PROPERTIES LINKER_LANGUAGE CXX)
add_test(NAME CApi.UsableFromC COMMAND heapforge_c_api_test)
