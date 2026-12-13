cmake_minimum_required(VERSION 3.20)
project(HeapForge VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(HEAPFORGE_BUILD_TESTS "Build the test suite" ON)
option(HEAPFORGE_WERROR "Treat compiler warnings as errors" ON)
set(HEAPFORGE_SANITIZE "" CACHE STRING "Sanitizers to enable, e.g. address,undefined or thread")

find_package(Threads REQUIRED)

add_library(heapforge_options INTERFACE)
target_compile_options(heapforge_options INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
if(HEAPFORGE_WERROR)
    target_compile_options(heapforge_options INTERFACE -Werror)
endif()
if(HEAPFORGE_SANITIZE)
    target_compile_options(heapforge_options INTERFACE -fsanitize=${HEAPFORGE_SANITIZE} -fno-omit-frame-pointer -fno-sanitize-recover=all)
    target_link_options(heapforge_options INTERFACE -fsanitize=${HEAPFORGE_SANITIZE})
endif()

add_subdirectory(src)
add_subdirectory(visualization)
add_subdirectory(benchmarks)

if(HEAPFORGE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
