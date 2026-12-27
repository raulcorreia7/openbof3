# Workspace and boundaries

OpenBOF developer and modder guide. Branch, worktree, upstream and engineering rules live in the [contributor workflow](../README.md#contributing-and-branch-workflow) and the [agent guide](../AGENTS.md#workspace-branches-and-engineering-rules); coding style and interface rules live in [coding-style.md](coding-style.md); the [subsystem architecture](architecture/subsystems.md) owns runtime contracts.

## OpenBOF workspace

- Create a worktree per task: `git worktree add ../openbof3-<topic> -b feat/<topic>`. Build and verify there, then open a PR. Do not edit a shared `main` checkout.
- Keep disc images and memory card test inputs read-only; point tests at temporary copies.
- OpenBOF packs use `pack.toml`; v1 texture packs use `mod.toml`. Keep pack sources and releases in their own directories and test a copy instead of patching an engine branch for one pack.

## Module and folder ownership

| Folder                                          | Owns                                                                                                                                                                                                                                                                                                                       | May depend on                                                                          |
| ----------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------- |
| `engine/core`                                   | Unified targets (`engine_scalars`, `engine_paths`, `engine_primitives`, `engine_io`, `engine_archive`, `engine_platform`, `engine_core`): `vfs/`, `zip/`, `fs/`, `memory/`, `math/`, `random/`, `jobs/`, `format/`, `json/`, `toml/`, `image/`, `video/`, `save/` | Nothing above `engine/core`                                                            |
| `engine/sim`                                    | `world/`, `events/`, `rules/`, `module/`, `script/`, `snapshot/`, `physics/`, `anim/`, `replay.hpp`                                                                                                                                                                                                                        | `engine/core` and the SDK ABI                                                          |
| `engine/rhi`, `engine/slang`                    | `null/`, `sdl_gpu/` backends and shader compilation                                                                                                                                                                                                                                                                        | `engine/core`                                                                          |
| `engine/client`                                 | `platform/` (windows and input), `audio/`, `render/`, `ui/`, `mod/` and `diagnostics/`                                                                                                                                                                                                                                     | `engine/core`, `engine/sim`, RHI, and slang                                            |
| `hosts/`                                        | Composition roots `client/` (graphical window, media, `--dev-mode` overlay), `launcher/` (CLI profile runner), `headless/` (tools, tests and standalone modules), `android/`, and `web/`                                                                                                                                    | `engine/client`, `engine/sim`, `engine/core`, and the SDK                              |
| `sdk/abi`, `sdk/include`                        | Versioned C ABI and public C++23 contracts                                                                                                                                                                                                                                                                                 | Engine contracts only where declared                                                   |
| `sdk/pack`, `sdk/modding`, `sdk/content`        | Pack manifests; modding split into `portable/data`, `portable/package`, `host`, `registry`, `loader`, `runtime`; game-agnostic manifest and text contracts (`sdk::content`, `sdk::l10n`)                                                                                                                                   | Lower SDK layers only; portable code never includes host I/O or game headers           |
| `games/bof3/content/retail`                     | Game-specific retail decoders (`bof3::retail`) under `{archive,audio,graphics,map,script,tables,video,wire}`, font sheet codec, and retail format catalog                                                                                                                                                                  | Isolated from `engine/` and `sdk/content/`; consumed by `importer/` and `sdk/ffi/src/` |
| `games/bof3/include/bof3`                       | Pure rules and value types, including `bof3::dialogue`, party state and battle/field policies                                                                                                                                                                                                                              | Scalar aliases only                                                                    |
| `games/bof3/src`                                | Runtime composition in domain folders (`field`, `battle`, `area`, `menu`, `title`, `ui`, `camera`, `sys/dialogue`, `sys/save`)                                                                                                                                                                                             | Gameplay, story, sim tables and SDK modding                                            |
| `games/bof3/importer`                           | Optional retail disc/EMI/card importer (`bof3_importer`, `bof3::emi`)                                                                                                                                                                                                                                                      | Kept outside portable engine, SDK and gameplay headers                                 |
| `games/bof3/packs`, `games/bof3/tools`, `tools` | Pack data, authoring and replay tools                                                                                                                                                                                                                                                                                      | Public contracts and published files only                                              |

## Working rules

- Dependencies point one way through the table above. Enforce them with `make hygiene` and the dependency graph; never bypass a check to land a change.
- Keep modules small and cohesive, with shallow contracts and deep implementations. Reuse existing components, the standard library or one deep implementation instead of pass-through wrappers, duplicate helpers, flag scatter, global mutable state or new files that split one idea. Model lifecycle with explicit state machines and typed state.
- Use C++23 types internally (`std::span`, `std::string_view`, `std::expected`, `std::optional`, `std::unique_ptr`, `std::function`) and vendor C parsers privately. Keep a C ABI only at real plugin, tool, or platform boundaries. Use the repository scalar aliases (`u32`, `usize`, `bof3/types.hpp`), never raw fixed-width spellings.
- Rust is allowed at the application/consumer layer (CLIs, editors, tools); everything below the application layer is C++ exposing a C ABI (for cross-language/FFI/plugin consumers) or C++ ABI (for native C++ consumers).
- Name files, folders and symbols by their domain (`vfs`, `input`, `audio`, `formats`, `module`), using simple names a game developer would choose. Drop `bof3`/`openbof3` prefixes on generic engine, SDK, and CMake infrastructure; keep `bof3_` strictly for `games/bof3/` and preserve external C11 ABI names (`openbof_ffi`, `engine_game_sdk`).
- **Boy Scout Rule:** after fixing any bug, audit all similar occurrences in the touched path and fix them together with matching regression tests and checks. Leave the touched code cleaner; never expand a fix into a speculative rewrite.
- Keep tests lean and behavioral; prove observable invariants, edge cases and real-client paths without adding parallel test frameworks or throwaway files. Use portable temporary directories and delete scratch output. Record only verified results.

## Quick checks

```sh
make format CHECK=1
make hygiene
make lint PRESET=linux-dev
make test PRESET=linux-dev
make headers
BOF3_DISC="/path/to/Breath of Fire III (USA).cue" make test PRESET=linux-dev JOBS=4
```
