# Allocator Empirical Benchmarks (`linux-release`)

Measured with `ankerl::nanobench v4.3.11` (`./build/linux-release/benchmarks/openbof3_benchmarks`, GCC 16.2.1, `RelWithDebInfo`).

## 1. Single-Thread Alloc+Free (64 B – 512 B)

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
  - Post-purge RSS: **15,588 KiB** (**40,992 KiB reclaimed immediately** for 512 MiB–1 GiB potato-tier targets).

## 4. Architecture Selection & Rationale

- **Steady-state per-frame hot paths**: `FrameArena` + `ScratchGuard` (`VirtualArena`) achieve **0 heap allocations/frame** (`ZeroFrameAllocations` verified across 120 steady-state frames), removing allocator overhead from the frame loop entirely.
- **Fixed-budget streaming/GPU/audio sub-pools**: `TlsfPool` provides deterministic **30 ns p99** O(1) bounded-latency allocation without OS syscalls or heap fragmentation.
- **Process heap (`OPENBOF3_ALLOCATOR=system|mimalloc|rpmalloc`)**:
  - `rpmalloc` offers the lowest cross-platform general-purpose latency (3.22 ns/op 1T, 0.528 ms 4T).
  - `mimalloc` offers immediate deterministic OS page reclamation (`mi_collect(true)` reclaimed ~40 MiB instantly) and is selectable via `-DOPENBOF3_ALLOCATOR=mimalloc` for low-RAM / potato-tier builds.
  - `system` remains the default in sanitizer/CI builds so ASan/UBSan/TSan interceptors remain 100% active.
