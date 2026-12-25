# OpenBOF documentation index

**BOF3 projects:** [Decompilation](https://github.com/raulcorreia7/bof3-decomp) · [Classic](https://github.com/raulcorreia7/bof3-classic) · [Enhanced](https://github.com/raulcorreia7/bof3-enhanced) · [Downloads](https://github.com/raulcorreia7/bof3-downloads)
[Tools](https://github.com/raulcorreia7/bof3-tools) · [Player](https://github.com/raulcorreia7/bof3-player) · [Mod packs](https://github.com/raulcorreia7/bof3-modpacks) · [Mod releases](https://github.com/raulcorreia7/bof3-mods) · [OpenBOF](https://github.com/raulcorreia7/openbof3) · [Wiki](https://github.com/raulcorreia7/bof3-wiki) · [Status](https://github.com/raulcorreia7/bof3-status)

Source-backed architecture contracts, runtime guides, modding references, and benchmark reports for
OpenBOF. Build and quick-start instructions live in [`README.md`](../README.md), agent rules in
[`AGENTS.md`](../AGENTS.md), and the compact LLM index in [`llms.txt`](../llms.txt).

## Core architecture contracts

Developer and modder branch, worktree, and folder rules live in [`docs/AGENTS.md`](AGENTS.md). Coding style, prefix policy, and the authoritative C++23 / `openbof_ffi` vs Rust FFI consumer boundary live in [`docs/coding-style.md`](coding-style.md).

| Document                                                                       | Scope                                                                                    |
| ------------------------------------------------------------------------------ | ---------------------------------------------------------------------------------------- |
| [`architecture/engine-game-contract.md`](architecture/engine-game-contract.md) | Engine services, game module interfaces, registry ownership, and reload.                 |
| [`architecture/subsystems.md`](architecture/subsystems.md)                     | Dependencies and boundaries between simulation, platform services, rendering, and audio. |
| [`architecture/modding-and-assets.md`](architecture/modding-and-assets.md)     | Pack ordering, data and control scripts, supported overrides, and current limits.        |

## Client, retail compatibility, and refactor guides

| Document                                                   | Scope                                                                                     |
| ---------------------------------------------------------- | ----------------------------------------------------------------------------------------- |
| [`architecture/client.md`](architecture/client.md)         | Opening screens, field camera, and host boundaries.                                       |
| [`architecture/media.md`](architecture/media.md)           | Retail disc audio/video indexing, opening movie playback, and media browser behavior.     |
| [`architecture/source-map.md`](architecture/source-map.md) | Enhanced decomp source-map generator (`games/bof3/tools/source_map.py`) and walkthroughs. |

## Modding and public SDK

- [`MODDING.md`](MODDING.md): live mod walkthrough, `ui.*` menus,
  `pack.toml`, Stage 1/2 Luau examples, `vanilla_caps`, and headless Total Conversions.
- [`sdk/abi/README.md`](../sdk/abi/README.md): public C/C++23 SDK
  headers shared by `games/bof3/` and community modules.
- [`sdk/luau/openbof.d.luau`](../sdk/luau/openbof.d.luau): strict Luau `0.750` type definitions
  for `ecs`, `data`, `events`, `rules`, `systems`, `saves`, and `ui`.

## Project status, provenance, and benchmarks

- [`REWRITE.md`](REWRITE.md): master rewrite parity checklist.
- [`PROVENANCE.md`](PROVENANCE.md): third-party provenance and dependency hashes.
- [`benchmarks/perf-architecture.md`](benchmarks/perf-architecture.md): performance architecture,
  allocator/SIMD/GPU benchmarks, and frame-budget analysis.

## Verification

Run from the repository root after editing docs:

```sh
dprint check
python3 tools/check_docs.py
cmake -DROOT=. -P cmake/CheckLayerHygiene.cmake
```
