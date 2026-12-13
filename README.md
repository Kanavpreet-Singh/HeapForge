# HeapForge

A memory allocator library in C++20 that manages its own memory: four allocation strategies behind one interface, a thread-safe heap with arenas and thread caches, checking tools, and measurements against glibc, jemalloc and mimalloc.

## Contents

- [Quick start](#quick-start)
- [Strategies](#strategies)
- [Architecture](#architecture)
- [Statistics and fragmentation](#statistics-and-fragmentation)
- [Debugging](#debugging)
- [Testing](#testing)
- [Benchmarks](#benchmarks)
- [Building](#building)
- [Repository layout](#repository-layout)
- [Status and limitations](#status-and-limitations)

## Quick start

```cpp
#include "heapforge/heapforge.hpp"

void* p = heapforge::allocate(100);
p = heapforge::reallocate(p, 500);
heapforge::Statistics stats = heapforge::get_statistics();
heapforge::deallocate(p);
```

From C, include `heapforge/heapforge.h` and use `hf_malloc`, `hf_calloc`, `hf_realloc` and `hf_free`.

A private heap with its own settings:

```cpp
heapforge::HeapConfig config;
config.strategy = heapforge::Strategy::Slab;
config.arenas = 4;
config.thread_cache = true;
heapforge::Heap heap(config);
```

The process-wide heap can also be configured from the environment:

| Variable | Values |
|---|---|
| `HEAPFORGE_STRATEGY` | `first-fit`, `best-fit`, `worst-fit`, `segregated` (default), `buddy`, `slab` |
| `HEAPFORGE_ARENAS` | 1 to 64; default is the thread count, at most 8 |
| `HEAPFORGE_THREAD_CACHE` | `0` to disable |
| `HEAPFORGE_DEBUG` | `1` to enable checking |

## Strategies

| Strategy | How it works | Strength | Cost |
|---|---|---|---|
| Free list | One list; first, best or worst fit; split and coalesce | Compact, simple | Search is linear |
| Segregated | A list per size class, found through a bitmap | Fast search | 16-byte header per block |
| Buddy | Power-of-two blocks, merged by address arithmetic | Cheap merging | Up to half a block wasted |
| Slab | Equal slots per size class, no per-object header | Little waste for small objects | Free memory scattered across classes |

## Architecture

```mermaid
flowchart TD
    API[C++ and C API] --> H[Heap]
    H --> TC[Thread caches]
    H --> A[Arenas, one lock each]
    TC -->|refill and flush| A
    A --> D[Debug wrapper, optional]
    D --> S[Strategy]
    A --> S
    S --> R[Region lists]
    R --> PM[Page map]
    R --> OS[mmap]
```

Block layouts and concurrency rules are described in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), and the reasoning behind them in [DESIGN.md](DESIGN.md).

## Statistics and fragmentation

`heapforge-viz` runs a synthetic workload and shows the result:

```text
$ heapforge-viz --strategy segregated --steps 40000
region 0 (1023 KiB, 16384 B per cell) |++++++++++++++++++++++++++++++++++++++++++......................|

reserved                 1048576 bytes
allocated                 424976 bytes in 1770 blocks
requested                 381557 bytes
free                      623552 bytes in 332 blocks
largest free block        367376 bytes
peak allocated            676944 bytes
internal fragmentation   10.2%
external fragmentation   41.1%
```

`#` is used, `.` free, `+` a mix. `--csv` records fragmentation over time and `--json` exports the final block layout.

The same workload and seed, four strategies:

| Strategy | Reserved | Internal | External | Free blocks |
|---|---:|---:|---:|---:|
| first-fit | 1.00 MiB | 10.0% | 80.1% | 933 |
| segregated | 1.00 MiB | 10.2% | 41.1% | 332 |
| buddy | 1.06 MiB | 32.2% | 73.0% | 668 |
| slab | 1.25 MiB | 14.6% | 99.8% | 9315 |

- **Internal fragmentation** is `1 - requested / allocated`.
- **External fragmentation** is `1 - largest free block / total free`. Slab scores near 100% by construction: its free memory is many separate slots.

## Debugging

With `HEAPFORGE_DEBUG=1` or `config.debug.enabled`:

- guard bytes catch overflows and underflows
- freed memory is poisoned and quarantined to catch late writes
- double and invalid frees are identified
- `Heap::leaks()` lists live allocations in order
- `Heap::check()` verifies the whole heap

Invalid and double frees are rejected in every build. The default handler prints a message and aborts; set `HeapConfig::on_error` to change that.

## Testing

- One contract test suite runs against every strategy: alignment, contents under random churn, bad frees, impossible sizes and invariant checks.
- Strategy-specific tests for placement, coalescing, buddy merging and slab reuse.
- Multithreaded stress tests with blocks freed by other threads, with and without caches.
- A C program that uses the C interface.
- CI builds with GCC and Clang and runs everything under AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer.

## Benchmarks

Median throughput in million operations per second, one thread. Intel Core Ultra 5 125H, Docker on WSL2.

| Workload | glibc | jemalloc | mimalloc | first-fit | segregated | segregated+cache | buddy | slab |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| small | 23.82 | 31.68 | 35.79 | 11.75 | 12.36 | 15.42 | 15.64 | 14.28 |
| large | 0.76 | 1.36 | 2.38 | 1.16 | 0.76 | 0.82 | 0.55 | 0.85 |
| random | 9.13 | 17.40 | 18.39 | 7.31 | 4.69 | 3.96 | 12.54 | 9.61 |
| churn | 34.97 | 34.23 | 36.16 | 13.46 | 11.63 | 19.31 | 15.11 | 15.23 |
| long-lived | 12.13 | 12.14 | 15.35 | 6.85 | 3.03 | 3.19 | 9.06 | 7.47 |
| mixed | 15.44 | 19.03 | 17.02 | 7.51 | 10.83 | 12.29 | 13.71 | 11.30 |

Thread scaling on the `small` workload (million operations per second, by thread count):

| Allocator | 1 | 2 | 4 | 8 |
|---|---:|---:|---:|---:|
| glibc | 24.3 | 47.1 | 77.3 | 159.1 |
| jemalloc | 39.2 | 84.4 | 145.3 | 200.0 |
| mimalloc | 37.7 | 92.5 | 118.7 | 223.8 |
| HeapForge segregated | 13.0 | 19.5 | 39.1 | 58.1 |
| HeapForge segregated+shared | 15.2 | 6.9 | 4.6 | 2.5 |
| HeapForge segregated+cache | 18.6 | 18.4 | 40.8 | 67.2 |

What these show:

- **HeapForge is slower than glibc, jemalloc and mimalloc on small objects**, by roughly 1.5 to 3 times on `small` and `churn`.
- It is closer, and in a few cases ahead of glibc, on the `large` and `random` workloads. These come from one session of synthetic loads, so they are not a general claim.
- Thread caches help the segregated strategy on `churn`, where lifetimes are short. They did not help it on `random`.
- One shared arena collapses under contention; one arena per thread scales.
- Best and worst fit are very slow once many blocks are free, because the search is linear. See the [full results](benchmarks/results/RESULTS.md), including latency percentiles and memory use.

Read the [methodology and limits](benchmarks/README.md) first: this machine is noisy.

## Building

**Requirements:** Linux x86-64, CMake 3.20+, GCC 13+ or Clang 18+, GoogleTest. Google Benchmark, jemalloc and mimalloc are optional.

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

On Windows or macOS, use the container:

```bash
scripts/dev.sh
```

| CMake option | Default | Meaning |
|---|---|---|
| `HEAPFORGE_BUILD_TESTS` | `ON` | Build the tests |
| `HEAPFORGE_WERROR` | `ON` | Treat warnings as errors |
| `HEAPFORGE_SANITIZE` | empty | `address,undefined` or `thread` |

ThreadSanitizer on recent kernels may need address randomisation reduced, for example `setarch x86_64 -R`.

## Repository layout

```text
include/heapforge/  public headers
src/core/           mapping, page map, public API
src/allocators/     free list, segregated, buddy, slab
src/arenas/         the thread-safe heap
src/diagnostics/    debug checks
src/statistics/     metrics and snapshots
tests/              GoogleTest suites
benchmarks/         harness, runner, results
visualization/      heapforge-viz
docs/               architecture
```

## Status and limitations

The library, its diagnostics and the benchmarks are complete; see [PROGRESS.md](PROGRESS.md). Not implemented: a web dashboard, an `LD_PRELOAD` replacement for `malloc`, and `aligned_alloc`. HeapForge is an educational project and has not been hardened for production use.

## Related project

[ForgeCC](https://github.com/Kanavpreet-Singh/ForgeCC), a compiler written from scratch.

## License

[MIT](LICENSE)
