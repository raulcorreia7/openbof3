# Performance architecture and benchmarks

Run the benchmark suite with `make bench PRESET=linux-release` (binary at
`build/linux-release/benchmarks/benchmarks`, using `ankerl::nanobench`).

## Performance controls and deterministic mode

Optional frame-smoothing and background optimizations are controlled by `core::RuntimePerfConfig`
([perf_config.hpp](../../engine/core/perf_config.hpp)) and disabled whenever `deterministic_mode`
(`--offscreen`, tests) or `vanilla_mode` (`--vanilla`) is active:

- **Allocation-free frame loops:** `client::ArenaUIDrawList` uses `FrameArena`
  ([ui.hpp](../../engine/client/ui/ui.hpp)) so steady-state UI rendering makes zero heap allocations
  per frame. `EventQueue::reserve<Event>()` ([runtime.hpp](../../engine/sim/runtime.hpp)) keeps
  buffer capacity across flushes. Allocator selection (`system` or `mimalloc`) lives in
  [`cmake/Vendors.cmake`](../../cmake/Vendors.cmake) and always uses `system` under sanitizers.
- **Bounded LRU cache and worker decoding:** `core::BoundedLRUCache<K, V>`
  ([lru_cache.hpp](../../engine/core/memory/lru_cache.hpp)) enforces entry-count and byte limits
  without per-node heap allocations. `core::AsyncTextureDecoder`
  ([format_adapters.hpp](../../engine/core/format_adapters.hpp)) decodes PNG textures on worker
  threads with in-flight deduplication. `bof3::importer::DiscSource`
  ([disc_source.hpp](../../games/bof3/assets/import/disc_source.hpp)) indexes paths and caches whole
  files in a 16 MiB LRU cache, skipping background `PrefetchFiles()` in deterministic mode.
- **Batched GPU uploads and buffer caching:** `rhi::Device::BeginUploadBatch()` and
  `EndUploadBatch()` ([rhi.hpp](../../engine/rhi/rhi.hpp),
  [sdl_gpu/transfers.cpp](../../engine/rhi/sdl_gpu/transfers.cpp)) reuse a persistent
  `SDL_GPUTransferBuffer` with `fnv1a64` content-hash deduplication.
  [renderer.cpp](../../engine/client/render/renderer.cpp) caches static terrain vertex buffers.
- **High-refresh presentation, compressed snapshots, and live reload:** `core::FrameClock`,
  `FixedTimestepClock`, `InterpolateCamera()`, and `sim::LateInputLatch`
  ([interpolation.hpp](../../engine/client/render/interpolation.hpp),
  [host_bridge.hpp](../../engine/sim/host_bridge.hpp)) drive `--fluid` and `--present-hz N` in
  [main.cpp](../../hosts/client/main.cpp). `RewindBuffer`
  ([rewind.hpp](../../engine/sim/rewind.hpp)) and `io::SaveArchive`
  ([archive.hpp](../../engine/core/save/archive.hpp)) use Zstd compression, while `DecompGameHost`
  packs CRC-checked binary snapshots through `psx::SnapshotArchive`
  ([snapshot.h](../../games/bof3/runtime/compat/state/snapshot.h)).
  `MakePollingFileWatcher()` ([platform.hpp](../../engine/client/editor/platform.hpp)) watches
  `/mods/` for live reload.

## Reference budgets

- Steady-state rendering (`ZeroFrameAllocations`): 0 heap allocations per frame.
- Compact Linux targets: under 256 MiB RSS for low-memory boards and under 512 MiB RSS for handheld PCs.
