add_executable(heapforge-viz main.cpp)
target_link_libraries(heapforge-viz PRIVATE heapforge heapforge_options)
set_target_properties(heapforge-viz PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/bin)
