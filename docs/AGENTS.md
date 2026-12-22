# Workspace and boundaries

OpenBOF developer and modder guide. Branch, worktree, upstream and engineering rules live in the [contributor workflow](../README.md#contributing-and-branch-workflow) and the [agent guide](../AGENTS.md#workspace-branches-and-engineering-rules); coding style and interface rules live in [coding-style.md](coding-style.md); the [subsystem architecture](architecture/subsystems.md) owns runtime contracts.

## OpenBOF workspace

- Create a worktree per task: `git worktree add ../openbof3-<topic> -b feat/<topic>`. Build and verify there, then open a PR. Do not edit a shared `main` or `enhanced` checkout.
- Treat sibling checkouts and inputs as read-only references: `bof3/decomp`, `bof3/enhanced`, `bof3/classic`, `bof3/mods`, `bof3/remaster-assets` and `~/bof3-studio`. Point disc and card tests at temporary copies.
- OpenBOF packs use `pack.toml`; Enhanced media packs use `mod.toml`. Keep pack sources and public releases in their own repositories and test a copy instead of patching an engine branch for one pack.
- Retail behavior fixes land in `bof3-decomp` `main` first, then forward to `enhanced` and sync Enhanced, Classic and OpenBOF. Never keep a retail-only fix only downstream.

## Module and folder ownership

| Folder                                                           | Owns                                                                                                                                                                                          | May depend on                                                                |
| ---------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------- |
| `engine/foundation`                                              | Scalars, bytes, hashing and record framing in `base/`; `io/` and `io/vfs/` (aliases, mount, overlay, text); `archive/`, `host/` and `paths/`                                                  | Nothing above foundation                                                     |
| `engine/core`                                                    | `arena/`, `memory/`, `time/`, `random/`, `jobs/`, `text/`, `diagnostics/`, `assets/`, `vfs/`, `dynlib/`, `format/`                                                                            | Foundation only                                                              |
| `engine/sim`                                                     | `world/`, `events/`, `rules/`, `module/`, `script/`, `snapshot/`, `physics/`, `anim/`                                                                                                         | Core, foundation and the SDK ABI                                             |
| `engine/rhi`, `engine/slang`                                     | `rhi_null.cpp`, `sdl_gpu/` backends and shader compilation                                                                                                                                    | Core and foundation                                                          |
| `engine/client`                                                  | `platform/` (windows and input), `audio/`, `render/`, `ui/`, `mod/` and `diagnostics/`                                                                                                        | Core, sim, RHI, slang and foundation                                         |
| `engine/hosts`                                                   | Composition roots `client/` (graphical window and media) and `headless/` (tools, tests and standalone modules)                                                                                | Client, sim, foundation and the SDK                                          |
| `sdk/abi`, `sdk/include`                                         | Versioned C ABI and public C++23 contracts                                                                                                                                                    | Engine contracts only where declared                                         |
| `sdk/pack`, `sdk/modding`, `sdk/content`                         | Pack manifests; modding split into `portable/data`, `portable/package`, `host`, `registry`, `loader`, `runtime`; content under `retail/{archive,audio,graphics,map,script,tables,video,wire}` | Lower SDK layers only; portable code never includes host I/O or game headers |
| `games/bof3/include/bof3`                                        | Pure rules and value types, including `bof3::dialogue`, party state and battle/field policies                                                                                                 | Scalar aliases only                                                          |
| `games/bof3/src`                                                 | Runtime composition in domain folders (`field`, `battle`, `area`, `menu`, `title`, `ui`, `camera`, `sys/dialogue`, `sys/save`)                                                                | Gameplay, story, sim tables and SDK modding                                  |
| `games/bof3/transition`, `legacy`, `compat`                      | Private provider boundary, disc/card import and pinned C oracles                                                                                                                              | Kept outside portable engine, SDK and gameplay headers                       |
| `games/bof3/packs`, `games/bof3/tools`, `tools`, `games/sandbox` | Pack data, authoring and replay tools, and the standalone sample game                                                                                                                         | Public contracts and published files only                                    |

## Working rules

- Dependencies point one way through the table above. Enforce them with `make hygiene` and the dependency graph; never bypass a check to land a change.
- Keep modules small and cohesive, with shallow contracts and deep implementations. Reuse existing components, the standard library or one deep implementation instead of pass-through wrappers, duplicate helpers, flag scatter, global mutable state or new files that split one idea. Model lifecycle with explicit state machines and typed state.
- Use C++23 types internally (`std::span`, `std::string_view`, `std::expected`, `std::optional`, `std::unique_ptr`, `std::function`) and vendor C parsers privately. Keep a C ABI only at real plugin, tool, decomp or platform boundaries. Use the repository scalar aliases (`u32`, `usize`, `bof3/types.hpp`), never raw fixed-width spellings.
- OpenBOF's C++23 engine (`engine/`, `sdk/`) and C11 `openbof_ffi` SDK (`sdk/ffi/`, `openbof_ffi.pc`, `OpenBOF::FFI`) are the authoritative native engine and format backend. Rust (`bof3-tools` / `bof3-openbof-ffi`) is strictly an application-level FFI consumer over `openbof_ffi`.
- Name files, folders and symbols by their domain (`vfs`, `input`, `audio`, `formats`, `module`), using simple names a game developer would choose. Drop `bof3`/`openbof3` prefixes on generic engine, SDK, and CMake infrastructure; keep `bof3_` strictly for `games/bof3/` and preserve external C11 ABI names (`openbof_ffi`, `openbof_game_sdk`).
- **Boy Scout Rule:** after fixing any game or decomp bug, audit all similar occurrences in the touched path and fix them together with matching parity tests and checks. Leave the touched code cleaner; never expand a fix into a speculative rewrite.
- Keep tests lean and behavioral; prove observable invariants, edge cases and real-client paths without adding parallel test frameworks or throwaway files. Use portable temporary directories and delete scratch output. Record only verified results.

## Quick checks

```sh
make format CHECK=1
make hygiene
make lint PRESET=linux-debug
make test PRESET=linux-debug
BOF3_DISC="/home/rcorreia/projects/bof3/decomp/inputs/external/Breath of Fire III (USA).cue" make test PRESET=linux-sdl-gpu JOBS=4
```
