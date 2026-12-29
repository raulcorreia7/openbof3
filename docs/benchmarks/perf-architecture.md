# OpenBOF performance architecture and benchmarks

Run the microbenchmark suite with `make bench PRESET=linux-release` (binary at
`build/linux-release/benchmarks/benchmarks`, powered by `ankerl::nanobench`).

## Architectural components and deterministic safety

All non-vanilla fluidity and background optimizations are gated behind `core::RuntimePerfConfig`
([perf_config.hpp](../../engine/core/perf_config.hpp)) and forced off whenever `deterministic_mode`
(`--offscreen`, tests) or `vanilla_mode` (`--vanilla`) is active:

- **Zero-alloc steady-state hot paths:** `client::ArenaUIDrawList` backed by `FrameArena`
  ([ui.hpp](../../engine/client/ui/ui.hpp)) achieves 0 heap allocations per frame;
  `EventQueue::reserve<Event>()` ([runtime.hpp](../../engine/sim/runtime.hpp)) preserves ping-pong
  capacity across flushes. Allocator selection (`system` or `mimalloc`) lives in
  [`cmake/Vendors.cmake`](../../cmake/Vendors.cmake) (always `system` under sanitizers).
- **Bounded O(1) LRU and off-thread decode:** `core::BoundedLRUCache<K, V>`
  ([lru_cache.hpp](../../engine/core/memory/lru_cache.hpp)) enforces entry-count and byte budgets
  with zero per-node heap allocations; `core::AsyncTextureDecoder`
  ([format_adapters.hpp](../../engine/core/format_adapters.hpp)) runs off-thread Wuffs PNG decode
  with in-flight deduplication; `bof3::importer::DiscSource`
  ([disc_source.hpp](../../games/bof3/assets/import/disc_source.hpp)) indexes paths and caches whole
  files in a 16 MiB LRU (skipping background `PrefetchFiles()` in deterministic mode).
- **Coalesced GPU staging and VB/CLUT dedup:** `rhi::Device::BeginUploadBatch()` /
  `EndUploadBatch()` ([rhi.hpp](../../engine/rhi/rhi.hpp),
  [sdl_gpu/transfers.cpp](../../engine/rhi/sdl_gpu/transfers.cpp)) reuse a persistent
  `SDL_GPUTransferBuffer` with `fnv1a64` content-hash deduplication;
  [renderer.cpp](../../engine/client/render/renderer.cpp) caches static terrain vertex buffers.
- **High-Hz presentation, compressed snapshots, and live-reload:** `core::FrameClock`,
  `FixedTimestepClock`, `InterpolateCamera()`, and `sim::LateInputLatch`
  ([interpolation.hpp](../../engine/client/render/interpolation.hpp),
  [host_bridge.hpp](../../engine/sim/host_bridge.hpp)) wire `--fluid` / `--present-hz N` in
  [main.cpp](../../hosts/client/main.cpp). `RewindBuffer`
  ([rewind.hpp](../../engine/sim/rewind.hpp)), `world_snapshot`
  ([world_snapshot.hpp](../../games/bof3/systems/save/world_snapshot.hpp)), and `io::SaveArchive`
  ([archive.hpp](../../engine/core/save/archive.hpp)) use Zstd compression, and
  `MakePollingFileWatcher()` ([platform.hpp](../../engine/client/editor/platform.hpp)) watches
  `/mods/` for live reload.

## Reference budgets

- `make test-rpi3` RSS budget: under 256 MiB ceiling (single-ICD).
- `make test-steamdeck` RSS budget: under 512 MiB ceiling (`GLIBC_MAX_VERSION ?= 2.41`).
- Steady-state rendering (`ZeroFrameAllocations`): 0 heap allocations per frame.
