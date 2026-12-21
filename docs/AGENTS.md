# Workspace and boundaries

Developer and modder setup for OpenBOF. The [agent guide](../AGENTS.md) owns the verification gate; the [subsystem architecture](architecture/subsystems.md) explains runtime ownership in depth.

## Branches and worktrees

- Do every task in its own Git worktree and topic branch (`git worktree add ../openbof3-<topic> -b feat/<topic>`). Run builds and tests in that worktree; never edit a shared `main` or `enhanced` checkout as a workspace. Open a PR after the worktree passes verification.
- Keep sibling checkouts read-only unless you own an upstream change: `bof3/decomp`, `bof3/enhanced`, `bof3/classic`, `bof3/mods`, `bof3/remaster-assets` and `~/bof3-studio`. Point disc and card tests at temporary copies.
- Mod packs: develop on an Enhanced branch or an Enhanced worktree and test a copy. An OpenBOF pack uses `pack.toml`; an Enhanced media pack uses `mod.toml`. Keep pack sources and public releases in their own repositories; do not patch engine main or Enhanced main for one pack.
- Retail behavior fixes go to `bof3-decomp` `main` as a PR first. After the matching change lands, forward it to `enhanced`, then sync Enhanced, Classic and OpenBOF. Do not keep a retail-only fix only downstream.

## Module and folder ownership

| Folder                                                           | Owns                                                                                                                                                                                          | May depend on                                                                |
| ---------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------- |
| `engine/foundation`                                              | Scalars, bytes, hashing and record framing in `base/`; virtual files and `io/vfs/` (aliases, mount, overlay, text); `archive/`, `host/` and `paths/`                                          | Nothing above foundation                                                     |
| `engine/core`                                                    | `arena/`, `memory/`, `time/`, `random/`, `jobs/`, `text/`, `diagnostics/`, `assets/`, `vfs/`, `dynlib/`, `format/`                                                                            | Foundation only                                                              |
| `engine/sim`                                                     | `world/`, `events/`, `rules/`, `module/`, `script/`, `snapshot/`, `physics/`, `anim/`                                                                                                         | Core, foundation and the SDK ABI                                             |
| `engine/rhi`, `engine/slang`                                     | `bgfx/`, `sdl_gpu/` backends and shader compilation                                                                                                                                           | Core and foundation                                                          |
| `engine/client`                                                  | `platform/` (windows and input), `audio/`, `render/`, `ui/`, `mod/` and `diagnostics/`                                                                                                        | Core, sim, RHI, slang and foundation                                         |
| `engine/hosts`                                                   | Composition roots `client/` (graphical window and media) and `headless/` (tools, tests and standalone modules)                                                                                | Client, sim, foundation and the SDK                                          |
| `sdk/abi`, `sdk/include`                                         | Versioned C ABI and public C++23 contracts                                                                                                                                                    | Engine contracts only where declared                                         |
| `sdk/pack`, `sdk/modding`, `sdk/content`                         | Pack manifests; modding split into `portable/data`, `portable/package`, `host`, `registry`, `loader`, `runtime`; content under `retail/{archive,audio,graphics,map,script,tables,video,wire}` | Lower SDK layers only; portable code never includes host I/O or game headers |
| `games/bof3/include/bof3`                                        | Pure rules and value types, including `bof3::dialogue`, party state and battle/field policies                                                                                                 | Scalar aliases only                                                          |
| `games/bof3/src`                                                 | Runtime composition in domain folders (`field`, `battle`, `area`, `menu`, `title`, `ui`, `camera`, `sys/dialogue`, `sys/save`)                                                                | Gameplay, story, sim tables and SDK modding                                  |
| `games/bof3/transition`, `legacy`, `compat`                      | Private provider boundary, disc/card import and pinned C oracles                                                                                                                              | Kept outside portable engine, SDK and gameplay headers                       |
| `games/bof3/packs`, `games/bof3/tools`, `tools`, `games/sandbox` | Pack data, authoring and replay tools, and the standalone sample game                                                                                                                         | Public contracts and published files only                                    |

## Working rules

- Dependencies point one way through the table above. Enforce them with `make hygiene` and the dependency graph; never bypass a check to land a change. A subsystem is replaceable when it exposes a narrow contract and keeps implementation details private.
- Keep each module small and cohesive. Prefer an existing component, standard library, or one deep implementation over pass-through wrappers, duplicate helpers, flag scatter, global mutable state, and new files that split one idea. Use explicit state machines and typed state.
- Use C++23 types internally (`std::span`, `std::string_view`, `std::expected`, `std::optional`, `std::unique_ptr`, `std::function`) and vendor C parsers privately. Keep a C ABI only at real plugin, tool, decomp or platform boundaries. Use the repository scalar aliases (`u32`, `usize`, `bof3/types.hpp`), never raw fixed-width spellings.
- Name files, folders and symbols by their domain (`vfs`, `input`, `audio`, `formats`, `module`), using simple names a game developer would choose. Keep `openbof3_sdk`/`bof3_` prefixes only where ABI, environment variable or CMake target ownership needs them.
- Keep tests lean and behavioral; prove observable invariants, edge cases and real-client paths without adding parallel test frameworks or throwaway files. Use portable temp directories and delete scratch output. Record only verified results.

## Quick checks

```sh
make format CHECK=1
make hygiene
make lint PRESET=linux-debug
make test PRESET=linux-debug
BOF3_DISC="/home/rcorreia/projects/bof3/decomp/inputs/external/Breath of Fire III (USA).cue" make test PRESET=linux-sdl-gpu JOBS=4
```
