# OpenBOF documentation index

Architecture contracts, runtime guides, modding references, and benchmark reports for OpenBOF, a
C++23 game engine and native Breath of Fire III implementation (`MITNC-1.0`, based on CC0
`bof3-decomp` and `bof3-enhanced`). Build and quick-start instructions live in
[`README.md`](../README.md), agent rules in [`AGENTS.md`](../AGENTS.md), and the short project
index in [`llms.txt`](../llms.txt).

## Core architecture contracts

Branch, worktree, and layer-ownership rules live in [`AGENTS.md`](../AGENTS.md). Coding style,
prefix policy, and the C++23 engine / Rust tool boundary live in
[`docs/coding-style.md`](coding-style.md).

| Document                                                                         | Scope                                                                                         |
| -------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------- |
| [`architecture/engine-game-contract.md`](architecture/engine-game-contract.md)   | Engine services, game module interfaces, registry ownership, and reload.                      |
| [`architecture/subsystems.md`](architecture/subsystems.md)                       | Dependencies and boundaries between simulation, platform services, rendering, and audio.      |
| [`architecture/modern-4plane-and-pbr.md`](architecture/modern-4plane-and-pbr.md) | 4-plane data/sim/policy/view architecture, Option D hybrid 3D shadows, and tangent-space PBR. |
| [`architecture/modding-and-assets.md`](architecture/modding-and-assets.md)       | Pack ordering, data and control scripts, supported overrides, and current limits.             |

## Client and media guides

| Document                                           | Scope                                                                                 |
| -------------------------------------------------- | ------------------------------------------------------------------------------------- |
| [`architecture/client.md`](architecture/client.md) | Opening screens, field camera, and host boundaries.                                   |
| [`architecture/media.md`](architecture/media.md)   | Retail disc audio/video indexing, opening movie playback, and media browser behavior. |

## Modding and public SDK

- [`MODDING.md`](MODDING.md): live mod walkthrough, `ui.*` menus, `pack.toml`, Stage 1/2 Luau
  examples, `vanilla_caps`, and headless total conversions.
- [`sdk/abi/README.md`](../sdk/abi/README.md): public C/C++23 SDK headers shared by `games/bof3/`
  and community modules.
- [`sdk/luau/engine.d.luau`](../sdk/luau/engine.d.luau): strict Luau `0.751` type definitions for
  `data`, `events`, `rules`, `systems`, `saves`, `ui`, `log`, and `game`.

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
