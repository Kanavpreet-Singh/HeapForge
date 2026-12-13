# Design decisions

Each entry records a choice, the reason and what it costs.

## D1. A radix page map for ownership

**Why:** a free must be able to reject any address without reading it. Scanning region lists is linear in the number of regions, and reading a header from an unknown address can fault.
**Cost:** regions are multiples of 64 KiB, and every lookup takes three loads.

## D2. The arena number lives in the page map entry

**Why:** routing a free to its arena must not read the region header, which another thread may be unmapping after a double free.

## D3. Strategies are single-threaded; `Heap` owns all locking

**Why:** each algorithm can be written and tested on its own, and one mutex design covers all of them.
**Cost:** a virtual call per operation, and no finer-grained locking inside a strategy.

## D4. One block heap, two free indexes

**Why:** free-list and segregated allocators share splitting, coalescing and realloc. Only the search differs, so only the search is pluggable.

## D5. 16-byte boundary tags with a previous-size field

**Why:** constant-time merging in both directions without footers in used blocks, and payloads stay 16-byte aligned.
**Cost:** 16 bytes per object, which is large for tiny ones. The slab strategy avoids it.

## D6. Thread caches are optional and sit in `Heap`

**Why:** they work with every strategy, and switching them off gives exact accounting and full checking.
**Cost:** double-free detection is weaker while they are on.

## D7. Debugging as a wrapper

**Why:** the production path contains no checking branches.
**Cost:** debug mode changes layout and timing, so a bug may behave differently under it.

## D8. Metadata is kept in the managed memory, except debug bookkeeping

**Why:** the allocator must not depend on `malloc` to allocate. Block headers, slab headers and the page map are all in mapped pages.
**Exception:** `Heap`, its arena objects, thread cache objects and the debug tables are ordinary C++ objects.

## D9. Benchmark baselines are preloaded, not linked

**Why:** one harness binary measures glibc, jemalloc and mimalloc through the same `malloc` calls, with no symbol clashes.
