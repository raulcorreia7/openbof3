# OpenBOF documentation index

Source-backed architecture contracts, runtime guides, modding references, and benchmark reports for
OpenBOF, an unshackled C++23 engine and Breath of Fire III native refactor (`MITNC-1.0`, grounded in
CC0 `bof3-decomp` and `bof3-enhanced`). Build and
quick-start instructions live in [`README.md`](../README.md), agent rules in
[`AGENTS.md`](../AGENTS.md), and the compact LLM index in [`llms.txt`](../llms.txt).

## Core architecture contracts

Developer and modder branch, worktree, and folder rules live in [`docs/AGENTS.md`](AGENTS.md). Coding style, prefix policy, and the authoritative C++23 / `openbof_ffi` vs Rust FFI consumer boundary live in [`docs/coding-style.md`](coding-style.md).

| Document                                                                       | Scope                                                                                    |
| ------------------------------------------------------------------------------ | ---------------------------------------------------------------------------------------- |
| [`architecture/engine-game-contract.md`](architecture/engine-game-contract.md) | Engine services, game module interfaces, registry ownership, and reload.                 |
| [`architecture/subsystems.md`](architecture/subsystems.md)                     | Dependencies and boundaries between simulation, platform services, rendering, and audio. |
| [`architecture/modding-and-assets.md`](architecture/modding-and-assets.md)     | Pack ordering, data and control scripts, supported overrides, and current limits.        |

## Client and media guides

| Document                                           | Scope                                                                                 |
| -------------------------------------------------- | ------------------------------------------------------------------------------------- |
| [`architecture/client.md`](architecture/client.md) | Opening screens, field camera, and host boundaries.                                   |
| [`architecture/media.md`](architecture/media.md)   | Retail disc audio/video indexing, opening movie playback, and media browser behavior. |

## Modding and public SDK

- [`MODDING.md`](MODDING.md): live mod walkthrough, `ui.*` menus,
  `pack.toml`, Stage 1/2 Luau examples, `vanilla_caps`, and headless Total Conversions.
- [`sdk/abi/README.md`](../sdk/abi/README.md): public C/C++23 SDK
  headers shared by `games/bof3/` and community modules.
- [`sdk/luau/engine.d.luau`](../sdk/luau/engine.d.luau): strict Luau `0.751` type definitions
  for `data`, `events`, `rules`, `systems`, `saves`, `ui`, `log`, and `game`.

## Provenance and benchmarks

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
