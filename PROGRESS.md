# Progress

Only items that build and have passing tests are marked done.

## Done
- [x] CMake, development container, CI with ASan, UBSan and TSan
- [x] Mapped memory, page map, region lists
- [x] Free list (first, best, worst fit), segregated lists, buddy, slab
- [x] Arenas, thread caches, contention counters
- [x] C++ and C APIs, including `realloc`
- [x] Statistics and fragmentation metrics
- [x] Debug mode: guards, poisoning, quarantine, leaks, history
- [x] Layout snapshots, map rendering, CSV and JSON export
- [x] Workload harness, microbenchmarks, comparison with other allocators
- [x] Architecture and design documentation

## Pending
- [ ] Web dashboard over the exported JSON and CSV
- [ ] `malloc` replacement through `LD_PRELOAD`
- [ ] `aligned_alloc`
- [ ] Performance work on the uncached paths
