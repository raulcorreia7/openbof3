# OpenBOF documentation index

**BOF3 projects:** [Workspace](https://github.com/raulcorreia7/bof3) · [Decompilation](https://github.com/raulcorreia7/bof3-decomp) · [Classic](https://github.com/raulcorreia7/bof3-classic) · [Enhanced](https://github.com/raulcorreia7/bof3-enhanced) · [Downloads](https://github.com/raulcorreia7/bof3-downloads)
[Tools](https://github.com/raulcorreia7/bof3-tools) · [Player](https://github.com/raulcorreia7/bof3-player) · [Studio](https://github.com/raulcorreia7/bof3-studio) · [Mod packs](https://github.com/raulcorreia7/bof3-modpacks) · [Mod releases](https://github.com/raulcorreia7/bof3-mods) · [OpenBOF](https://github.com/raulcorreia7/openbof3) · [Wiki](https://github.com/raulcorreia7/bof3-wiki) · [Status](https://github.com/raulcorreia7/bof3-status) · [Remaster toolkit](https://github.com/raulcorreia7/bof3/tree/main/remaster-assets)

Source-backed architecture contracts, runtime guides, modding references, and benchmark reports for
OpenBOF. Build and quick-start instructions live in [`README.md`](../README.md), agent rules in
[`AGENTS.md`](../AGENTS.md), and the compact LLM index in [`llms.txt`](../llms.txt).

## Core architecture contracts

Developer and modder branch, worktree, and folder rules live in [`docs/AGENTS.md`](AGENTS.md). Coding style, prefix policy, and the authoritative C++23 / `openbof_ffi` vs Rust FFI consumer boundary live in [`docs/coding-style.md`](coding-style.md).

| Document                                                                                           | Scope                                                                                    |
| -------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------- |
| [`architecture/cleanroom-architecture.md`](architecture/cleanroom-architecture.md)                 | Seven-tier pyramid, determinism, registries, `.pk4` v2, saves, and modding contracts.    |
| [`architecture/engine-game-contract.md`](architecture/engine-game-contract.md)                     | Engine services, game module interfaces, registry ownership, and reload.                 |
| [`architecture/subsystems.md`](architecture/subsystems.md)                                         | Dependencies and boundaries between simulation, platform services, rendering, and audio. |
| [`architecture/modding-and-assets.md`](architecture/modding-and-assets.md)                         | Pack ordering, data and control scripts, supported overrides, and current limits.        |
| [`architecture/vertical-slice-and-moddability.md`](architecture/vertical-slice-and-moddability.md) | Act 1 migration goals and acceptance tests for replacing game systems.                   |

## Client, retail compatibility, and refactor guides

| Document                                                         | Scope                                                                                         |
| ---------------------------------------------------------------- | --------------------------------------------------------------------------------------------- |
| [`architecture/client.md`](architecture/client.md)               | Opening screens, field camera, and host boundaries.                                           |
| [`architecture/compatibility.md`](architecture/compatibility.md) | Original disc playback via optional external libretro core.                                   |
| [`architecture/map.md`](architecture/map.md)                     | USA disc field geometry, cell collision, terrain faces, texture pages, and animated textures. |
| [`architecture/media.md`](architecture/media.md)                 | Retail disc audio/video indexing, opening movie playback, and media browser behavior.         |
| [`architecture/source-map.md`](architecture/source-map.md)       | Enhanced decomp source-map generator (`games/bof3/tools/source_map.py`) and walkthroughs.     |

## Modding and public SDK

- [`MODDING.md`](MODDING.md): live mod walkthrough (`games/bof3/packs/astral`), `ui.*` menus,
  `pack.toml`, Stage 1/2 Luau examples, `vanilla_caps`, and headless Total Conversions.
- [`sdk/include/openbof/sdk/README.md`](../sdk/include/openbof/sdk/README.md): public C/C++23 SDK
  headers shared by `games/bof3/`, `games/sandbox/`, and community modules.
- [`sdk/luau/openbof3.d.luau`](../sdk/luau/openbof3.d.luau): strict Luau `0.750` type definitions
  for `ecs`, `data`, `events`, `rules`, `systems`, `saves`, and `ui`.

## Project status, provenance, and benchmarks

- [`plans/full-transparent-port.md`](plans/full-transparent-port.md): runtime ownership map, pinned
  reference build, retirement inventory, and staged behavioral port.
- [`REWRITE.md`](REWRITE.md): master rewrite parity checklist.
- [`PROVENANCE.md`](PROVENANCE.md): third-party provenance and legacy audit.

### Benchmarks and rendering reports

- [`benchmarks/allocators.md`](benchmarks/allocators.md): arena and heap allocator throughput.
- [`benchmarks/hot_paths.md`](benchmarks/hot_paths.md): dense hash map hot-path benchmarks.
- [`benchmarks/simd.md`](benchmarks/simd.md): Highway SIMD benchmarks.
- [`benchmarks/audio_simd.md`](benchmarks/audio_simd.md): audio stereo mixer SIMD report.
- [`benchmarks/sdl_gpu_bringup.md`](benchmarks/sdl_gpu_bringup.md): SDL_GPU and `shaderc` SPIR-V
  bring-up report.
- [`benchmarks/advanced_render.md`](benchmarks/advanced_render.md): HD-2D and GI CPU-reference
  rendering benchmarks.
- [`benchmarks/perf-architecture.md`](benchmarks/perf-architecture.md): performance architecture
  and frame-budget analysis.

## Historical archive

- [`archive/psx-free-refactor.md`](archive/psx-free-refactor.md): pre-`e408c3b` PSX-free native
  refactor ledger.
- [`archive/legacy-audit.md`](archive/legacy-audit.md): pre-merge file-by-file legacy audit of
  retired `engine/` and `reborn/` repositories.

## Verification

Run from the repository root after editing docs:

```sh
dprint check
python3 tools/check_docs.py
cmake -DROOT=. -P cmake/CheckLayerHygiene.cmake
```
