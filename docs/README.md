# OpenBOF Documentation Index

Source-backed architecture contracts, runtime guides, modding references, and empirical benchmark reports for OpenBOF. Build and quick-start instructions live in the root [`README.md`](../README.md).

## Core Architecture Contracts

| Document                                                                                           | Scope                                                                                                                                                                      |
| -------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| [`architecture/engine-game-contract.md`](architecture/engine-game-contract.md)                     | `EngineApi`/`GameApi` → `EngineServices`/`GameModuleApi` C ABI, hot-reload quiesce & schema migration, `.dll`/`.so`/`.dylib` rules, 5-tier arenas, zero-global EnTT state. |
| [`architecture/subsystems.md`](architecture/subsystems.md)                                         | Layer DAG, engine subsystems (`core`, `rhi`, `audio`, `vfs`, `logging`, `events`, `scripting`), `games/bof3` subsystems, and CI-enforced dependency rules.                 |
| [`architecture/modding-and-assets.md`](architecture/modding-and-assets.md)                         | Factorio two-stage Data/Control Luau modding, unlimited `PrototypeDb` → `PrototypeRegistry`, typed Hook/Trigger registries, source assets → `openbof_cook` `.pk4` packs.   |
| [`architecture/vertical-slice-and-moddability.md`](architecture/vertical-slice-and-moddability.md) | 1:1 retail look + 100% replaceable declarative UI/rules/assets, Act 1 vertical-slice parity gate, and ubiquitous BOF3 domain vocabulary on EnTT/Luau.                      |

## Client, Retail Compatibility & Refactor Guides

| Document                                                                 | Scope                                                                                                          |
| ------------------------------------------------------------------------ | -------------------------------------------------------------------------------------------------------------- |
| [`architecture/client.md`](architecture/client.md)                       | Native client controls, Dauna Mine opening, Developer Test Area, and runtime host/adapter boundaries.          |
| [`architecture/compatibility.md`](architecture/compatibility.md)         | Original disc playback via optional external libretro core.                                                    |
| [`architecture/map.md`](architecture/map.md)                             | USA disc field geometry, cell collision, terrain faces, texture pages, and animated texture copies.            |
| [`architecture/media.md`](architecture/media.md)                         | Retail disc audio/video indexing, opening movie playback, and media browser behavior.                          |
| [`architecture/source-map.md`](architecture/source-map.md)               | Enhanced decomp source-map generator (`games/bof3/tools/source_map.py`) and walkthroughs.                      |
| [`architecture/psx-free-refactor.md`](architecture/psx-free-refactor.md) | Ledger tracking remaining PSX fixed-point/packed structures in `games/bof3/` and native float/EnTT milestones. |

## Modding & Public SDK

- [`MODDING.md`](MODDING.md) — Live mod walkthrough (`games/bof3/packs/astral`), `ui.*` menus, `pack.toml`, Stage 1/2 Luau examples, `vanilla_caps`, and headless Total Conversions.
- [`sdk/include/openbof3/sdk/README.md`](../sdk/include/openbof3/sdk/README.md) — Public C/C++23 SDK headers shared by `games/bof3/`, `games/sandbox/`, and community modules.
- [`sdk/luau/openbof3.d.luau`](../sdk/luau/openbof3.d.luau) — Strict Luau `0.750` type definitions for `ecs`, `data`, `events`, `rules`, `systems`, `saves`, and `ui`.

## Project Status, Provenance & Benchmarks

- [`plans/full-transparent-port.md`](plans/full-transparent-port.md) — Extended goal and 7-pass transparent 1:1 retail port roadmap anchored on latest `bof3-decomp` `origin/enhanced` and `bof3-enhanced`.
- [`REWRITE.md`](REWRITE.md) — Master rewrite parity checklist.
- [`PROVENANCE.md`](PROVENANCE.md) — Third-party provenance and legacy audit.
- Empirical benchmarks:
  - [`benchmarks/allocators.md`](benchmarks/allocators.md) — Arena & heap allocator throughput (`linux-release`).
  - [`benchmarks/hot_paths.md`](benchmarks/hot_paths.md) — Dense hash map hot-path benchmarks.
  - [`benchmarks/simd.md`](benchmarks/simd.md) — Highway SIMD benchmarks.
  - [`benchmarks/audio_simd.md`](benchmarks/audio_simd.md) — Audio stereo mixer SIMD report.
  - [`benchmarks/sdl_gpu_bringup.md`](benchmarks/sdl_gpu_bringup.md) — SDL_GPU & `shaderc` SPIR-V bring-up report.
  - [`benchmarks/advanced_render.md`](benchmarks/advanced_render.md) — HD-2D & GI CPU-reference rendering benchmarks.

## Verification

Run from the repository root after editing docs:

```sh
dprint check
python3 tools/check_docs.py
cmake -DROOT=. -P cmake/CheckLayerHygiene.cmake
```
