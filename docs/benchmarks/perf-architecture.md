# OpenBOF performance architecture and benchmarks

Measured on Linux x86_64 (GCC 16.2.1, `RelWithDebInfo`, `AVX3_ZEN4`) via `./build/linux-release/bin/openbof3_benchmarks` (`ankerl::nanobench`).

## 1. Hot-Path Investigation Summary

Profiling and static inspection across `engine/`, `sdk/`, and `games/bof3/` identified five primary bottlenecks:

1. **Per-frame heap churn & string lookups**: UI draw-list assembly (`std::vector` growth), `HookRegistry::dispatch(StrView)` constructing temporary `Str(hook_name)` keys on every dispatch, and per-frame scene batch rebuilds.
2. **Uncached disc/EMI/LZ77 reads & linear directory lookup**: `DiscCueReader::find_file()` scanned `entries_` linearly, and `read_file()` re-opened the `.bin` image and re-read sectors on every call without bounded memoization or doorway prefetch.
3. **Per-upload GPU transfer buffers & redundant uploads**: `rhi_sdl_gpu.cpp` created and destroyed a new `SDL_GPUTransferBuffer` and submitted a separate `SDL_GPUCommandBuffer` + `SDL_GPUCopyPass` for every `upload_buffer()` and `upload_texture_rgba8()` call; owned RGBA buffers and unchanged static terrain VBs re-uploaded every frame; `0x80` CLUT strip cycles in `field_catalog.cpp` could allocate duplicate atlas slots for identical 16-color strips.
4. **Synchronous 60 Hz presentation & save stalls**: `engine/hosts/client/main.cpp` coupled presentation to the fixed 60 Hz simulation loop without high-Hz interpolation or late-latch input; save snapshots serialized synchronously uncompressed.
5. **Manual-only mod reloads**: Mod scripts, textures, and locales required manual reload triggers rather than an opt-in `/mods/` directory watcher.

## 2. Five-Iteration Redesign & Tradeoff Log

| Iteration | Design Proposal                                                                            | Key Tradeoff / Failure Mode                                                                                                         | Decision |
| --------- | ------------------------------------------------------------------------------------------ | ----------------------------------------------------------------------------------------------------------------------------------- | -------- |
| **1**     | Ad-hoc `thread_local` vectors, unbounded caches, and worker threads inside `games/bof3/`   | Violates 2-level caller-agnostic seams (`CheckLayerHygiene.cmake`), grows RSS/VRAM unboundedly, and leaks async nondeterminism.     | Rejected |
| **2**     | Monolithic `PerfManager` singleton inside `engine/core`                                    | Couples `engine/core` to RHI/UI/game state, causes cross-test state pollution, and breaks header-set isolation.                     | Rejected |
| **3**     | Layered primitives + explicit `RuntimePerfConfig::effective()` deterministic/vanilla clamp | Cleanly isolates game-agnostic primitives (`engine/core`, `engine/sim`, `engine/rhi`, `engine/client`, `sdk/modding`) from `bof3`.  | Adopted  |
| **4**     | Dual-budget memory/VRAM reduction (`BoundedLruCache`, persistent staging ring, CLUT dedup) | Caps RAM/VRAM strictly (16 MiB LRU, single persistent `SDL_GPUTransferBuffer`, CLUT strip content hashing, cached static area VBs). | Adopted  |
| **5**     | Full verification & boundary audit (ASan/UBSan, SDL_GPU, interface header sets, zero-leak) | Zero third-party header leakage in new public headers; zero `libSDL3`/`bof3_importer`/FFmpeg in `game.so`; 100% CTest.              | Final    |

## 3. Architectural components and deterministic safety

All non-vanilla fluidity and background optimizations are gated behind `core::RuntimePerfConfig` ([perf_config.hpp](../../engine/core/perf_config.hpp)) and **forced OFF** whenever `deterministic_mode` (`--offscreen`, tests) or `vanilla_mode` (`--vanilla`) is active:

- **Zero-alloc steady-state hot paths**:
  - `client::ArenaUIDrawList` backed by `FrameArena` ([ui.hpp](../../engine/client/ui/ui.hpp)): **0 heap allocs/frame**.
  - Transparent `StrView` hashing in `openbof::modding::HookRegistry` ([hook_registry.hpp](../../engine/modding/runtime/hook_registry.hpp)): **0 heap allocs per hook dispatch**.
  - `EventQueue::reserve<Event>()` ([events.hpp](../../engine/sim/events.hpp)) preserves ping-pong capacity across flushes.
  - Select `OPENBOF3_ALLOCATOR=system` or `mimalloc` in [`cmake/Vendors.cmake`](../../cmake/Vendors.cmake) (always use `system` under sanitizers).
- **Bounded O(1) LRU + predictive prefetch + off-thread Wuffs PNG decode**:
  - `core::BoundedLRUCache<K, V>` ([lru_cache.hpp](../../engine/core/memory/lru_cache.hpp)): flat contiguous slots + intrusive index list + open-addressed table, enforcing both entry-count and byte budgets with zero per-node heap allocations.
  - `core::AsyncTextureDecoder` ([format_adapters.hpp](../../engine/core/format_adapters.hpp)): off-thread Wuffs PNG decode into a byte-budgeted LRU cache with in-flight deduplication and live-reload `invalidate()`.
  - `bof3::importer::DiscSource` ([disc_source.hpp](../../games/bof3/assets/import/disc_source.hpp)) pins the image for positional reads, indexes paths and caches whole files in a bounded 16 MiB LRU. Deterministic runs skip background `prefetch_files()` jobs.
- **Static area VB caching + VRAM/0x80-CLUT deduplication + coalesced SDL_GPU staging**:
  - `rhi::Device::BeginUploadBatch()` / `EndUploadBatch()` ([rhi.hpp](../../engine/rhi/rhi.hpp), [sdl_gpu/transfers.cpp](../../engine/rhi/sdl_gpu/transfers.cpp)): single persistent `SDL_GPUTransferBuffer` (`cycle=true`), single `SDL_GPUCopyPass`, and `fnv1a64` content-hash deduplication.
  - `engine/client/render/renderer.cpp`: dedicated cached static terrain VB (`scene_static`) + content-hash texture deduplication, compiling GLSL to SPIR-V through `shaderc` (`engine::slang`).
- **High-Hz fluidity, late-latch input, async Zstd saves, and `/mods/` live-reload**:
  - `core::FrameClock` (monotonic wall-clock clamped at 0.25s), `FixedTimestepClock`, `InterpolateCamera()`, and lock-free `sim::LateInputLatch` ([interpolation.hpp](../../engine/client/render/interpolation.hpp), [host_bridge.hpp](../../engine/sim/host_bridge.hpp)), wired to `--fluid` / `--present-hz N` in [main.cpp](../../hosts/client/main.cpp).
  - `AsyncSnapshotSaver` + `SNPZ` Zstd envelope ([snapshot.hpp](../../engine/sim/snapshot.hpp)) and `io::VFSSaveStore` ([vfs_save_store.hpp](../../engine/core/save/vfs_save_store.hpp)), backward-compatible with uncompressed `SNAP`/`DIAR`/`OBSV` saves.
  - Client `MakePollingFileWatcher()` ([platform.hpp](../../engine/client/editor/platform.hpp)) classifying `.luau` scripts, `.png`/`.ktx2` textures, and `locales/*.toml` for clean `/mods/` live-reload.

## 4. Measured Before / After Benchmarks (`linux-release`)

| Workload                                              |           Before (Baseline) |               After (Optimized) |        Speedup / Reduction |
| ----------------------------------------------------- | --------------------------: | ------------------------------: | -------------------------: |
| 64 KiB Archive/LZ77 Fetch (16-area working set)       |     `373,254.15 ns` / fetch |  **`2.37 ns`** / fetch (16 MiB) |        **157,491x faster** |
| 1024 UI Quads / Frame (`ArenaUIDrawList` vs `vector`) |     `983.94 ns` (11 allocs) | **`812.24 ns` (0 heap allocs)** | **1.21x faster, 0 allocs** |
| Steady-State RHI Upload (256x256 Atlas + 64 KiB VB)   | 2 transfer bufs + 2 submits | **0 staging submits, 0 B sent** | **100% GPU upload elided** |
| Snapshot Compression Size (256 entities, `SNPZ` Zstd) |              `30,824 B` raw |  **`4,111 B`** (`13.3%` of raw) |  **7.50x smaller (86.7%)** |
| Snapshot Save Main-Thread Stall (sync vs async Zstd)  |       `22,510.53 ns` / save |      **`5,797.93 ns`** / submit |      **3.88x lower stall** |
| 10k `StrId` Hash Map Lookups (`unordered_dense`)      |      `28,259.38 ns` / batch |      **`12,710.20 ns`** / batch |           **2.22x faster** |
| 64k float32 Transform Lerp (Highway SIMD vs scalar)   |      `22,716.17 ns` / batch |       **`9,269.10 ns`** / batch |           **2.45x faster** |
| 16k Stereo Audio Mix-Add (Highway `AVX3_ZEN4`)        |       `6,544.01 ns` / batch |       **`1,357.40 ns`** / batch |           **4.82x faster** |
| 120 Steady-State Frames (`ZeroFrameAllocations`)      |             `0` heap allocs |             **`0` heap allocs** |    **0 heap allocs/frame** |

## 5. Current Release snapshot (`openbof_benchmarks`)

Measured in `linux-release` with the current `engine/base/` and `SDL3/AVX2` audio runtime dispatch:

| Benchmark                                                     | Measured (`linux-release`)                                               | Notes                 |
| ------------------------------------------------------------- | ------------------------------------------------------------------------ | --------------------- |
| `mix_add_stereo_simd` (`SDL3/AVX2`, 512f)                     | `40.51 ns` vs `69.97 ns` scalar                                          | `1.73x` speedup       |
| `mix_add_stereo_simd` (`SDL3/AVX2`, 16kf)                     | `1,430.85 ns` vs `1,788.99 ns` scalar                                    | `1.25x` speedup       |
| `AudioEngine::render_audio_frames` (8 stereo voices, 0 xruns) | 256f dry `474.39 ns`, 256f reverb `823.84 ns`, 512f reverb `1,480.18 ns` | Zero RT allocations   |
| `SimWorld::tick` (256 entities)                               | `555.72 ns` / tick                                                       | Fixed-step ECS tick   |
| `BasicArena` (`alloc_no_zero` / `alloc` / `free_last`)        | `1.14 ns` / `2.25 ns` / `1.40 ns`                                        | Stack bump arena      |
| `BasicArena` O(1) `realloc_bytes` vs `malloc+realloc+free`    | `3.38 ns` vs `35.21 ns`                                                  | `10.4x` speedup       |
| `make test-rpi3` RSS budget                                   | `192.81 MiB` (single-ICD)                                                | Under 256 MiB ceiling |
| `make test-steamdeck` RSS budget                              | `293.35 MiB` (`GLIBC_MAX_VERSION ?= 2.41`)                               | Under 512 MiB ceiling |
