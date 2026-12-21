# OpenBOF3 Agent Guide

Authoritative guide for `openbof3/` (the parent workspace guide lives at `/home/rcorreia/projects/bof3/AGENTS.md`). For branch/worktree setup and modder workspace rules, see [`docs/AGENTS.md`](docs/AGENTS.md). Read-only retail reference is latest `bof3-decomp` `origin/enhanced` — before each milestone refresh `main` and `enhanced` in an OpenBOF-owned Git cache and read via `git show origin/enhanced:...` (or `/home/rcorreia/projects/bof3/enhanced/third_party/bof3-decomp`; never modify `/home/rcorreia/projects/bof3/decomp/` working tree) plus `/home/rcorreia/projects/bof3/wiki/src/content/docs/`.

## Architecture & Layer DAG

```text
engine/foundation -> engine/core -> engine/sim -> engine/rhi, engine/slang, engine::audio (engine/client), engine/client -> sdk/ -> games/bof3
```

- Thin hosts live in `engine/hosts/client/` (`openbof3_client`, output `openbof`) and `engine/hosts/headless/` (`openbof3_headless`).
- `games/sandbox/` proves the engine boots standalone Total Conversions with zero BOF3 code or assets.
- `games/bof3/legacy/` builds the optional retail adapter shared library (CMake target `bof3_legacy` / `bof3::legacy`, output `game_legacy.{dll,so,dylib}`).
- `engine/` and `sdk/include/` are 100% game-agnostic and PSX-free (enforced by `cmake/CheckLayerHygiene.cmake`).

## Shared Library Isolation

- `game.so` (and its non-Apple Unix compatibility symlink `libbof3_game.so`) and `openbof3_headless` MUST have zero linkage to and zero headers from `libSDL3`, `game_legacy.{dll,so,dylib}` (`bof3_legacy`), FFmpeg (`libav*`), or `STB_GNU_UNIQUE` symbols (compile shared/game targets with `-fno-gnu-unique` on non-Apple Unix, including `bof3_legacy`).
- Zero `bof3::compat` runtime dependency in `bof3_slice` or `bof3_game`; the optional importer currently uses its rendering and cell helpers. Keep compiled oracle definitions test-only.
- The [migration plan](docs/plans/full-transparent-port.md) permits the pinned decomp, Enhanced machine and supplied PsyZ checkout only in the isolated local transition build under `games/bof3/transition/`. Keep its provider headers and mutable state private. Track all compiled units and writable symbols in the generated retirement table. Remove transitional dependencies before final delivery. Wrapped routes earn no Interactive Playable credit.
- All retail disc decoding stays strictly in `game_legacy.{dll,so,dylib}` (`games/bof3/legacy/`), `sdk/content/`, and `tools/cook/openbof_cook.py`. `content/retail/` includes are gated by `cmake/CheckLayerHygiene.cmake`.
- Never place `ffmpeg`/`libav*` tokens in `engine/`, `sdk/`, `games/` C/C++ sources, `CMakeLists.txt`, `CMakePresets.json`, or `cmake/`.

## C++23, EnTT, Luau & Runtime Discipline

Stack: C++23, EnTT `v4.0.0`, Luau `0.750`, SDL3 platform, `SDL_GPU` reference and planned bgfx RHI, Google Highway (runtime dispatch; never pass `-march`, `-mtune`, or `-mavx*`).

- Use `<foundation/base/scalars.hpp>` for C++ widths, sizes and pointer differences. Gameplay imports `<bof3/types.hpp>` and uses `i32`, `u32`, `f32`, `f64` and related aliases. Preserve the C interface types in C headers and the external SDK ABI.
- **No mutable globals:** Zero mutable process-global state in `games/bof3/src/` or `engine/`.
- **Comments & docstrings (C++23/Luau/Python):** Explain WHAT a system, symbol, or invariant does in domain terms (and WHY where non-obvious). Never narrate HOW the code works line-by-line.
- **Math & strings:** Use native floating-point/SI math and UTF-8 strings (`engine/core/strings.hpp`).
- **ABI versioning:** Never use `V1`/`V2` suffixes on ABI structs; version with `abi_version` and `struct_size` (enforced by `rules/ast-grep/no-version-suffix-api.yml`).
- **Containers & types:** Use `ankerl::unordered_dense` on hot paths; never use `std::any` or node-based `std::unordered_map` on hot paths (enforced by `rules/ast-grep/`).
- **No hardcoded retail caps:** Keep C++ uncapped (party size, stats, level, gear slots, stacks, Zenny). Classic PS1 caps live exclusively in opt-in `games/bof3/packs/vanilla_caps/`.
- **Deterministic RNG:** Use `Xoshiro256PlusPlus` and `RngHub::split_stream` (isolated per-domain streams).
- **5-tier virtual arenas:** Use `acquire_scratch()`, `FrameArena`, `AreaArena`, `PoolArena`, and `TlsfPool`; avoid per-frame heap churn.
- **Frame pacing:** Use OS-blocking frame pacing (no busy-wait spin loops).
- **100% permissive license stack:** Wuffs `v0.4` for standard images (PNG/JPEG/BMP/GIF/TGA/WebP/QOI) with strictly guarded `stb_image` fallback for exotic formats; `dav1d` + `libopus` for WebM (AV1+Opus) video; built-in STR/MDEC decoder for disc video; zero FFmpeg and zero GPL/LGPL codecs.
- **Debug UI:** Use native C++ Dear ImGui (`imgui`, `imgui_impl_sdl3`, renderer backend matching the active RHI) directly for any debug/inspector overlay; never add `cimgui`. Use RmlUi for replaceable player-facing documents. See the [ownership and acceptance plan](docs/plans/full-transparent-port.md) for graphics, physics, audio and asset boundaries.

## Modding & Assets

- **Factorio 2-stage loading:** `data.luau` -> `data-updates.luau` -> `data-final-fixes.luau` -> prototype freeze -> `control.luau`.
- **TypeScript-grade strict Luau (enforced by `tools/check_luau.py` in `make lint` & `stylua` in `make format`):**
  - `--!strict` MUST appear on line 1 of every `.luau` file (`sdk/luau/openbof3.d.luau`, `games/bof3/packs/*`, `mods/*`, tests); repo-wide strict defaults live in `.luaurc`, `selene.toml` (`openbof3.yml`), and `stylua.toml`.
  - Use explicit named `type` / `export type` aliases everywhere: ZERO anonymous inline `{ ... }` table types in function signatures or variable annotations, ZERO untyped function parameters or returns, and ZERO `any` escapes.
  - Keep `sdk/luau/openbof3.d.luau`, `engine/sim/src/luau_dts_emitter.cpp`, `mods/dev-gym/`, and `games/bof3/packs/astral/` strictly in sync and passing `luau-lsp analyze --platform=standard --defs=sdk/luau/openbof3.d.luau`, `luau-analyze --mode=strict`, `selene`, and `stylua --check`.
- **Zero synthetic placeholders:** Render and play real retail disc assets (via `BOF3_DISC`) or mod-provided cooked assets only.
- **1:1 retail fidelity + 100% replaceable everything:** Default presentation and mechanics match 1997 PS1 BOF3, while UI layers (`HUD`/`Windows`/`Dialogue`/`Battle`/`Notification`), VFS assets, `PrototypeRegistry` tables, and `--!strict` Luau rules remain declaratively replaceable by mods. Use exact semantic BOF3 domain names (`AreaMap`, `FieldActor`, `ScenarioState`, `BattleParty`, `EnemyBattler`, `DragonGene`, `Master`, `SkillInk`, `EncounterFormation`, `WindowStyle`, `MessageTable`, `FairyJob`, `FishingRod`) adapted into EnTT/Luau subsystems, and prove each subsystem end-to-end on the Act 1 vertical slice (`Boot -> Dauna Mine SCENA00 -> Battle -> World Map -> Cedar Woods SCENA01`) before horizontal expansion (see `docs/architecture/vertical-slice-and-moddability.md`).

## Honest Dual-Track Closure (`decision-007`)

- `docs/rewrite_leaves.json` is the canonical machine ledger. After editing it, run `python3 tools/sync_rewrite_ledger.py` (or `--check` in CI) to regenerate top totals and family/leaf tables in `docs/REWRITE.md` and `docs/REWRITE_LEAVES.md`.
- Always report both `Unit/Decoder` and `Interactive Playable` counts.
- Move a leaf to `Interactive Playable` **only** after all three hold:
  1. Real interactive client execution (`openbof` + `game.so` / `libbof3_game.so` + real USA disc).
  2. Automated E2E test plus visually inspected PNG capture.
  3. Zero-drift unit parity against the retail oracle/reference.

## Build, Test, Format & Lint

- **Presets (`CMakePresets.json`):** `linux-debug`, `linux-release`, `linux-sdl-gpu`, `linux-game`, `linux-bgfx`, `linux-asan`, `linux-tsan`, `linux-static-game`.
- **Toolchain PATH gotcha:** Prepend `PATH="$HOME/.local/share/mise/shims:$PATH"` so `tools/format.py` and `tools/lint.py` resolve `uvx clang-format@20.1.8` and `uvx clang-tidy==20.1.0` instead of drifting against system LLVM. `ruff` lives at `~/.local/bin/ruff`.
- **Explicit disc path (no auto-discovery):**
  ```sh
  BOF3_DISC="/home/rcorreia/projects/bof3/decomp/inputs/external/Breath of Fire III (USA).cue"
  ```
- **Headless env isolation:** `Makefile` sets `SDL_AUDIO_DRIVER=dummy`, `SDL_AUDIODRIVER=dummy`, and `SDL_VIDEODRIVER=dummy` (overridden to `SDL_VIDEODRIVER=offscreen` by the `linux-sdl-gpu` CTest preset), clears `DISPLAY`/`WAYLAND_DISPLAY`, and points `PULSE_SERVER`/`PIPEWIRE_REMOTE` to `/dev/null`.
- **Test layout.** Keep tests, fixtures and test-only generators under the owning module’s `tests/` directory. Put shared game fixtures in `games/bof3/tests/fixtures/`, cross-module properties in `tests/properties/` and standalone timing programs in `benchmarks/`. Production sources cannot include test headers.
- **Lean high-value tests (no test sprawl):** Consolidate unit, parity, and interactive E2E tests into lean, fast, behavioral/invariant suites rather than adding fragmented single-function or mock-heavy test files/targets. Keep 100% real coverage of C ABI/hot-reload, layer hygiene, determinism, zero-drift decomp oracle parity, ASan/UBSan, and real-disc interactive GPU playthroughs.

## Mandatory Verification Gate

Run all 9 steps with `PATH="$HOME/.local/share/mise/shims:$PATH"` (do not skip steps when finishing a change):

1. `make format CHECK=1`
2. `make hygiene`
3. `make lint PRESET=linux-debug`
4. `cmake --build --preset linux-debug --target all_verify_interface_header_sets`
5. `make test PRESET=linux-debug`
6. `make asan`
7. `BOF3_DISC="/home/rcorreia/projects/bof3/decomp/inputs/external/Breath of Fire III (USA).cue" make test PRESET=linux-sdl-gpu JOBS=4`
8. Shared-library isolation checks (each must exit 0 with zero matches; verify `STB_GNU_UNIQUE` is absent via `nm -D` type `u` or `readelf -Ws`):
   ```sh
   ! ldd build/linux-debug/lib/libbof3_game.so build/linux-debug/bin/openbof3_headless \
     | grep -E 'libSDL3|game_legacy\.so|libav'
   ! nm -D build/linux-debug/lib/libbof3_game.so build/linux-debug/bin/openbof3_headless build/linux-debug/lib/game_legacy.so \
     | grep -E '^[0-9a-fA-F]+ u '
   ```
9. When authorized, publish the verified release to `origin/main` only. Leave the retired migration branch deleted.

## Workspace, branches, and engineering rules

- Work in your own topic branch and Git worktree; never edit a shared `main` or `enhanced` checkout
  as a workspace. Coordinate OpenBOF changes with its active owner (`t3tg`).
- Mods target Enhanced (and OpenBOF where applicable); base hook/mod work on the `enhanced`
  branch or an Enhanced worktree. Pack sources live in `bof3-modpacks`, public releases in
  `bof3-mods`.
- Retail game fixes go to `bof3-decomp` `main` as a pull request first; after matching lands,
  forward-merge into `bof3-decomp` `enhanced`, then propagate/sync into Enhanced, Classic, and
  OpenBOF. Never keep a retail-only fix downstream.
- Keep boundaries explicit, interfaces shallow, modules small and cohesive, and subsystems
  composable and replaceable at named seams. Use explicit state machines/data tables, validate
  extension points, use simple domain names without unnecessary `Bof3`/`BOF3_` prefixes, and test
  observable behavior deterministically.
- Boy Scout Rule: after fixing a game or decomp bug, audit similar occurrences in the touched
  path and fix them together with matching parity tests; leave the code cleaner without
  speculative rewrites.
