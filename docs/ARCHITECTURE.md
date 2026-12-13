# Architecture

## Layers

```mermaid
flowchart TD
    API["heapforge::allocate / hf_malloc"] --> H[Heap]
    H --> TC["Thread cache (optional, lock-free)"]
    H --> A["Arenas (one mutex each)"]
    TC -->|refill and flush| A
    A --> D["DebugAllocator (debug mode only)"]
    D --> S
    A --> S["Strategy: free list, segregated, buddy or slab"]
    S --> R[RegionList]
    R --> PM[PageMap]
    R --> OS["mmap / munmap"]
```

| Directory | Contents |
|---|---|
| `src/core` | Mapping memory, the page map, region lists, the public API |
| `src/allocators` | The strategies |
| `src/arenas` | `Heap`: locking, arenas, thread caches |
| `src/diagnostics` | The checking wrapper |
| `src/statistics` | Statistics, snapshots and rendering |

Strategies implement one interface, `Allocator`, and know nothing about threads. Locking lives only in `Heap`.

## Ownership: the page map

Every mapping is aligned to a 64 KiB granule and registered in a three-level radix tree keyed by address. Looking up any pointer takes three loads and never reads the pointer itself, so freeing a stack address or an unmapped address is rejected instead of crashing. The entry's low bits hold the arena number, which routes a free made by any thread to the arena that owns the block.

## Block heap (strategies A and B)

```text
region:  | Region 32 B | block | block | ... | sentinel 16 B |

block:   | size, used, slack : 8 | previous size : 4 | magic : 4 | payload |
free:    |                      header                           | next | prev | ... |
```

- A block knows its own size and its predecessor's, so both neighbours are reached in constant time and free neighbours are merged immediately.
- The header is 16 bytes, which keeps payloads 16-byte aligned. The minimum block is 32 bytes.
- `magic` is derived from the header's address. It separates a block start from arbitrary data. A freed header keeps it with the used bit clear, so double frees are still recognised after merging.
- `realloc` grows into a free successor when it can.

The two strategies differ only in the free index:

| | Single list (first, best, worst fit) | Segregated lists |
|---|---|---|
| Structure | One list, newest first | 64 lists by size class plus a bitmap |
| Find | Linear | Exact classes up to 512 bytes, then search within a power-of-two class |

First fit here means first in free order, not lowest address.

Regions are 1 MiB, or larger for one big request. An empty region is unmapped, except one kept as a spare.

## Buddy (strategy C)

Each arena is 1 MiB and halves recursively down to 32 bytes. A block's partner is at `offset XOR size`, so splitting and merging cost at most 15 steps. Sizes round up to a power of two, including the 16-byte header: a 1009-byte request takes 2048 bytes. Requests above an arena get their own mapping.

## Slab (strategy D)

A slab is one granule cut into equal slots of one of 18 classes from 16 bytes to 8 KiB. Slots have no header; an array at the front of the slab records each slot's requested size, which is also what detects double frees. Free slots form a list through their own memory. Larger requests go to an internal segregated block heap.

The trade-off shows in the statistics: little waste per object, but free memory is scattered over classes, so external fragmentation reads close to 100%.

## Concurrency

- Each arena has one mutex. Threads are assigned to arenas round-robin. Acquisitions that had to wait are counted.
- With thread caches on, blocks up to 512 bytes are parked in per-thread bins, filled 16 at a time and drained by half when full. A hit takes no lock.
- Reading a live block's size without a lock is safe because only the block's owner changes it.
- An exiting thread returns its blocks, if the heap still exists.

Limits of the cache: a double free is caught only if the pointer is still in the same thread's bin. Freeing one block from two threads can go unnoticed until a flush. Debug mode disables caching.

## Debug mode

`DebugAllocator` wraps a strategy, so it costs nothing when off. It adds 16 guard bytes on each side, fills new memory with `0xCD` and freed memory with `0xDD`, holds freed blocks in a 1 MiB quarantine, records live allocations for leak reports and keeps the last 128 events. `realloc` always moves. Overflows are found when the block is freed or when `Heap::check` runs, not at the moment of the write.

Its own tables use `std::unordered_map`, and so the system allocator.

## Fragmentation definitions

| Metric | Definition |
|---|---|
| reserved | Bytes mapped from the kernel |
| allocated | Bytes occupied by live blocks, metadata included |
| requested | Bytes callers asked for |
| free | Sum of all free blocks |
| internal fragmentation | `1 - requested / allocated` |
| external fragmentation | `1 - largest free block / free` |

`reserved - allocated - free` is bookkeeping overhead. A block cannot span regions, so a heap with two empty regions already reports 50% external fragmentation. Peaks are summed over arenas and are therefore upper bounds when there are several.

## Known limitations

- Linux only.
- Not a drop-in `malloc` replacement: no `LD_PRELOAD` shim, no `aligned_alloc`.
- Alignment is fixed at 16 bytes.
- No handling of `fork` in multithreaded processes.
- `statistics()` walks every block and locks each arena while it does.
- A corrupted header is detected by `check`, but the normal build trusts neighbouring headers when merging.
