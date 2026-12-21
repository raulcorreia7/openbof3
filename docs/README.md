# OpenBOF Documentation Index

**BOF3 projects:** [Workspace](https://github.com/raulcorreia7/bof3) · [Decompilation](https://github.com/raulcorreia7/bof3-decomp) · [Classic](https://github.com/raulcorreia7/bof3-classic) · [Enhanced](https://github.com/raulcorreia7/bof3-enhanced) · [Downloads](https://github.com/raulcorreia7/bof3-downloads)
[Tools](https://github.com/raulcorreia7/bof3-tools) · [Player](https://github.com/raulcorreia7/bof3-player) · [Studio](https://github.com/raulcorreia7/bof3-studio) · [Mod packs](https://github.com/raulcorreia7/bof3-modpacks) · [Mod releases](https://github.com/raulcorreia7/bof3-mods) · [OpenBOF](https://github.com/raulcorreia7/openbof3) · [Wiki](https://github.com/raulcorreia7/bof3-wiki) · [Status](https://github.com/raulcorreia7/bof3-status) · [Remaster toolkit](https://github.com/raulcorreia7/bof3/tree/main/remaster-assets)

Source-backed architecture contracts, runtime guides, modding references, and empirical benchmark reports for OpenBOF. Build and quick-start instructions live in the root [`README.md`](../README.md).

## Core Architecture Contracts

Developer and modder branch, worktree and folder rules: [`AGENTS.md`](AGENTS.md).

| Document                                                                                           | Scope                                                                                   |
| -------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------- |
| [`architecture/engine-game-contract.md`](architecture/engine-game-contract.md)                     | Engine services, game module interfaces, registry ownership and reload.                 |
| [`architecture/subsystems.md`](architecture/subsystems.md)                                         | Dependencies and boundaries between simulation, platform services, rendering and audio. |
| [`architecture/modding-and-assets.md`](architecture/modding-and-assets.md)                         | Pack ordering, data and control scripts, supported overrides and current limits.        |
| [`architecture/vertical-slice-and-moddability.md`](architecture/vertical-slice-and-moddability.md) | Act 1 migration goals and acceptance tests for replacing game systems.                  |

## Client, Retail Compatibility & Refactor Guides

| Document                                                         | Scope                                                                                               |
| ---------------------------------------------------------------- | --------------------------------------------------------------------------------------------------- |
| [`architecture/client.md`](architecture/client.md)               | Current opening screens, field camera and host boundaries.                                          |
| [`architecture/compatibility.md`](architecture/compatibility.md) | Original disc playback via optional external libretro core.                                         |
| [`architecture/map.md`](architecture/map.md)                     | USA disc field geometry, cell collision, terrain faces, texture pages, and animated texture copies. |
| [`architecture/media.md`](architecture/media.md)                 | Retail disc audio/video indexing, opening movie playback, and media browser behavior.               |
| [`architecture/source-map.md`](architecture/source-map.md)       | Enhanced decomp source-map generator (`games/bof3/tools/source_map.py`) and walkthroughs.           |

## Modding & Public SDK

- [`MODDING.md`](MODDING.md) — Live mod walkthrough (`games/bof3/packs/astral`), `ui.*` menus, `pack.toml`, Stage 1/2 Luau examples, `vanilla_caps`, and headless Total Conversions.
- [`sdk/include/openbof3/sdk/README.md`](../sdk/include/openbof3/sdk/README.md) — Public C/C++23 SDK headers shared by `games/bof3/`, `games/sandbox/`, and community modules.
- [`sdk/luau/openbof3.d.luau`](../sdk/luau/openbof3.d.luau) — Strict Luau `0.750` type definitions for `ecs`, `data`, `events`, `rules`, `systems`, `saves`, and `ui`.

## Project Status, Provenance & Benchmarks

- [`plans/full-transparent-port.md`](plans/full-transparent-port.md) — Runtime ownership map, pinned reference build, retirement inventory and staged behavioral port.
- [`REWRITE.md`](REWRITE.md) — Master rewrite parity checklist.
- [`PROVENANCE.md`](PROVENANCE.md) — Third-party provenance and legacy audit.

### Benchmarks and rendering reports

- [`benchmarks/allocators.md`](benchmarks/allocators.md) — Arena & heap allocator throughput (`linux-release`).
- [`benchmarks/hot_paths.md`](benchmarks/hot_paths.md) — Dense hash map hot-path benchmarks.
- [`benchmarks/simd.md`](benchmarks/simd.md) — Highway SIMD benchmarks.
- [`benchmarks/audio_simd.md`](benchmarks/audio_simd.md) — Audio stereo mixer SIMD report.
- [`benchmarks/sdl_gpu_bringup.md`](benchmarks/sdl_gpu_bringup.md) — SDL_GPU & `shaderc` SPIR-V bring-up report.
- [`benchmarks/advanced_render.md`](benchmarks/advanced_render.md) — HD-2D & GI CPU-reference rendering benchmarks.
- [`benchmarks/perf-architecture.md`](benchmarks/perf-architecture.md) — Performance architecture and frame-budget analysis.

## Historical Archive

- [`archive/psx-free-refactor.md`](archive/psx-free-refactor.md) — Pre-`e408c3b` PSX-free native refactor ledger.
- [`archive/legacy-audit.md`](archive/legacy-audit.md) — Pre-merge file-by-file legacy audit of retired `engine/` and `reborn/` repositories.

## Verification

Run from the repository root after editing docs:

```sh
dprint check
python3 tools/check_docs.py
cmake -DROOT=. -P cmake/CheckLayerHygiene.cmake
```
