# Allocator Empirical Benchmarks (`linux-release`)

Measured with `ankerl::nanobench v4.3.11` (`./build/linux-release/benchmarks/openbof3_benchmarks`, GCC 16.2.1, `RelWithDebInfo`).

## Current `BasicArena` measurements (`linux-release`)

Measured with `openbof_benchmarks` against the unified `BasicArena<Storage>` implementation in `engine/base/include/engine/base/arena.hpp`:

| Operation                          | Measured (`ns`) | Comparison                                             |
| ---------------------------------- | --------------: | ------------------------------------------------------ |
| `BasicArena::alloc_no_zero`        |          `1.14` | Uninitialized bump allocation                          |
| `BasicArena::alloc`                |          `2.25` | Zero-initialized bump allocation                       |
| `BasicArena::free_last`            |          `1.40` | LIFO tail rewind                                       |
| `BasicArena::realloc_bytes` (O(1)) |          `3.38` | `10.4x` faster than `malloc+realloc+free` (`35.21 ns`) |

## Historical allocator comparison

## 1. Single-Thread Alloc+Free (64 B to 512 B)

| Allocator                      | ns/op |   op/s | cyc/op |  IPC | p99 latency (ns) |
| ------------------------------ | ----: | -----: | -----: | ---: | ---------------: |
| `system malloc/free` (glibc)   |  2.65 | 377.2M |  11.34 | 6.62 |               20 |
| `rpmalloc 1.4.5`               |  3.22 | 310.6M |  13.76 | 5.26 |               40 |
| `mimalloc v2.1.7`              |  6.03 | 166.0M |  25.85 | 4.49 |               40 |
| `TlsfPool` (O(1) bounded pool) | 19.03 |  52.5M |  80.90 | 6.56 |               30 |

## 2. Multi-Thread Scaling (4 Threads, 400,000 ops total)

| Allocator            | Total Wall Time (ms) |
| -------------------- | -------------------: |
| `system malloc/free` |                0.485 |
| `rpmalloc 1.4.5`     |                0.528 |
| `mimalloc v2.1.7`    |                0.878 |

## 3. OS Page Purge / RSS Reclamation (32 MiB Burst)

- `mimalloc` (`mi_collect(true)` via `engine_purge_memory()`):
  - Peak RSS: **56,580 KiB**
  - Post-purge RSS: **15,588 KiB** (**40,992 KiB reclaimed immediately** for 512 MiB to 1 GiB potato-tier targets).

## 4. Choosing an allocator

Set `OPENBOF3_ALLOCATOR` to `system` or `mimalloc` in [the build configuration](../../cmake/allocators.cmake). Use the system allocator for sanitizer runs. The rpmalloc rows above record an earlier comparison. They are historical measurements.

Use a frame arena for transient UI geometry and a scratch guard for bounded local work. The allocation probe exercises 120 steady frames. Fixed-budget pools use `TlsfPool`. Recheck tail latency on the target hardware before setting a frame budget.
