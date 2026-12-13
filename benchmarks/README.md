# Benchmarks

Compares HeapForge's strategies with glibc `malloc`, jemalloc and mimalloc. Numbers are in [results/RESULTS.md](results/RESULTS.md) and `results/results.json`.

## Running

```bash
scripts/dev.sh 'cmake -S . -B /build -G Ninja && cmake --build /build && python3 benchmarks/run.py'
```

`--scaling-only` redoes the thread-scaling section of existing results. `/build/bin/micro` runs the Google Benchmark microbenchmarks.

## Workloads

Each thread keeps a fixed number of slots. Every step picks a slot at random and fills it if empty, or frees it. Each new block is written to once per page.

| Name | Block sizes | Slots | Note |
|---|---|---|---|
| `small` | 8 to 128 B | 1,000 | Used for thread scaling |
| `large` | 16 to 256 KiB | 100 | |
| `random` | 1 B to 4 KiB | 4,000 | |
| `churn` | 16 to 512 B | 64 | Short lifetimes |
| `long-lived` | 16 to 1024 B | 8,000 | Half the slots are never freed once filled |
| `mixed` | 8 to 256 B, 2% up to 128 KiB | 4,000 | A tenth of slots are never freed |

## Method

- One process per measurement. jemalloc and mimalloc are loaded with `LD_PRELOAD`.
- One warm-up, then the median of 5 runs, interleaved across allocators.
- Throughput and latency are measured in separate runs, because timing each call slows it down.
- Latency samples include the cost of reading the clock, stated at the top of the results.
- "Peak RSS" is the process's `VmHWM`. It includes the harness's own tables.
- HeapForge gets one arena per thread, except `+shared`, which uses a single arena. `+cache` turns thread caches on.

## Limits

- The recorded run was in Docker under WSL2 on a laptop with a hybrid CPU, without pinning or frequency control, while other containers were running. Ranges are wide; repeated runs differed by up to 3x when the machine was busier. Small differences are meaningless.
- Each step also draws a random number and touches memory, so the figures are not pure allocator cost.
- Threads free only their own blocks, so cross-thread frees are not measured.
- Synthetic uniform size distributions do not resemble real programs.
- Fragmentation is taken at the end of a run, and is only available for HeapForge. With caches on, internal fragmentation is not reported because requests are rounded before the heap sees them.
