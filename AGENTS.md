# OpenBOF agent guide

Project guide for OpenBOF: a generic, zero-limitation C++23 engine for any game, an unlocked
Breath of Fire III refactor (`MITNC-1.0`, based on CC0 `bof3-decomp` and `bof3-enhanced`), and an
integrated Creator Studio (live Play-in-Editor, visual inspectors, undo/redo, validation guardrails,
one-click hot-reload). Native C++23 removes PlayStation hardware limits while offering an opt-in
`vanilla_caps` pack for original limits. Assets load at runtime from a user-supplied retail disc
or extracted folder; no retail assets or disc binaries ship here. For coding style, see
[`docs/coding-style.md`](docs/coding-style.md); for a short project index, see
[`llms.txt`](llms.txt).

## Architecture and layer graph

```text
engine/core -> engine/sim -> engine/rhi, engine/client -> sdk/ -> games/bof3
```

- Hosts live in `hosts/client/` (`host_desktop`, output `openbof`), `hosts/headless/`
  (`host_headless`), `hosts/launcher/` (`openbof-launcher`), `hosts/android/`, and `hosts/web/`.
- `games/bof3/assets/` builds the optional retail disc importer shared library (`bof3_importer`,
  output `bof3_importer.{dll,so,dylib}`). `games/bof3/data/` (Plane 1 `bof3::data`),
  `games/bof3/sim/` (Plane 2 headless `bof3::sim_{rules,party,world,battle,minigames,field}`), and
  `games/bof3/view/` (Plane 4 read-only `bof3::view` and `ModernGameSession`) form the 4-plane
  modern architecture documented in
  [`docs/architecture/modern-4plane-and-pbr.md`](docs/architecture/modern-4plane-and-pbr.md).
  `games/bof3/runtime/` isolates the PSX compatibility runtime and GPU primitive layer, and
  `games/bof3/bridge/` hosts native `bof3-decomp` gameplay and the Vulkan `VideoBridge` inside
  `game.so`.
- `engine/` and `sdk/{abi,cpp,content}/` stay independent of any specific game or PlayStation format
  (enforced by `cmake/CheckLayerHygiene.cmake`).
- Public C11 ABI headers live in `sdk/abi/game_api.h` and `sdk/abi/game_api_abi.h`, C++23 SDK
  headers in `sdk/cpp/`, optional content contracts in `sdk/content/`, C11 FFI headers in
  `sdk/ffi/ffi.h` and `sdk/editor_ffi.h`, and Luau declarations in `sdk/luau/engine.d.luau`.
- **Clean C/POD decoupling:** Game modules (`game.so`) communicate strictly across the versioned
  flat C11/POD ABI in `sdk/abi/` with zero shared globals or engine-private state so game hotfixes
  and engine updates ship independently. Check both includes and link dependencies. Keep adapters
  and game rules in the owning layer. Fix violations at their source without widening allowlists.
  Follow the [ABI and ownership rules](docs/coding-style.md#interfaces-and-layer-boundaries).
- Rust is allowed at the application and tool layer (CLIs, editors, tools); everything below is C++
  exposing a C or C++ ABI. Do not add Rust dependencies to `engine/` or `sdk/`.

## SIEVE cache

Fast verified lookup map of high-traffic seams and targets (refresh when moving ownership):

- **4-plane game stack:** Plane 1 `games/bof3/data/` (`bof3::data`: `PrototypeCatalog`,
  `DiscContentCompiler`); Plane 2 `games/bof3/sim/` (`bof3::sim_{rules,party,world,battle,minigames,field}`);
  Plane 3 `bof3::view::EnhancementPolicy` + `sim::LuauHost` + `sim::SimRuntime`; Plane 4
  `games/bof3/view/` (`bof3::view`: `SceneProjector`, `ShadowProjector`, `AudioUiProjector`,
  `ModernGameSession`).
- **Slang 2026 cooperative shaders (`engine/client/shaders/slang/`):** `color_space.slang`,
  `pbr_brdf.slang`, `scene_surface.slang`, `lighting_budget.slang`, `frame_context.slang`,
  `stylized_shading.slang`, `water_surface.slang`, `combat_aura_fx.slang`, `shadow_map_pbr.slang`
  (cascaded/orthographic soft PCF shadows + `ISurfaceMaterial` tangent-space PBR). Build target:
  `slang_shaders` (validates Vulkan 1.1 SPIR-V via `spirv-val --target-env vulkan1.1`).
- **Differential oracle suites (`games/bof3/tests/oracle/`):** `bof3_oracle_tests`,
  `bof3_party_world_oracle_tests`, `bof3_battle_minigames_oracle_tests`,
  `bof3_field_scenario_oracle_tests`, `bof3_view_modern_tests` (zero-disc CTest + optional
  `BOF3_DISC`).
- **Static & structural gates:** `cmake -DROOT=. -P cmake/CheckLayerHygiene.cmake`,
  `cmake/CheckDependencyGraph.cmake` (runs during configure), `python3 tools/check_docs.py`,
  `ast-grep scan`, `ripwire . --dead-code`, `clang-format --dry-run --Werror`, `git diff --check`.

## Shared library isolation

- `game.so` and `host_headless` must have zero linkage to and zero headers from `libSDL3`,
  `bof3_importer.{dll,so,dylib}`, FFmpeg (`libav*`), or `STB_GNU_UNIQUE` symbols (compile shared and
  game targets with `-fno-gnu-unique` on non-Apple Unix, and export only
  `engine_game_module_get_api` from `game.so` via `games/bof3/bridge/game_module.ver`).
- All retail disc decoding stays in `games/bof3/assets/{formats,import}/` and `sdk/ffi/`, gated by
  `cmake/CheckLayerHygiene.cmake`.
- Never place `ffmpeg`/`libav*` tokens in `engine/`, `sdk/`, `games/`, `CMakeLists.txt`,
  `CMakePresets.json`, or `cmake/`.

## C++23, Luau, and runtime discipline

Stack: C++23, `core::memory::SlotMap` and `sim::SimRuntime`, Luau `0.751`, SDL3 platform, `SDL_GPU`
reference graphics backend, `yyjson`, `spdlog`, Google Highway (runtime dispatch; never pass
`-march`, `-mtune`, or `-mavx*`). Client subsystems live in `client::settings::SettingsRegistry`,
`client::ui::PageRegistry`, `client::VisualFxSystem`/`WeatherParticlePool`, and `client::updater`.

- **Scalars and ABI:** Use `<engine/core/scalars.hpp>` (`i32`, `u32`, `f32`, `f64`, `usize`) in C++
  and `games/bof3/assets/schema/types.hpp` in gameplay; preserve standard C types in C ABI headers.
  Never add `V1`/`V2` suffixes to ABI structs; version with `abi_version` and `struct_size`.
- **Containers, memory, RNG, pacing:** Use `ankerl::unordered_dense` on hot paths and `yyjson` for
  JSON (never `std::any` or `std::unordered_map`). Keep C++ gameplay uncapped (original limits live
  strictly in `games/bof3/packs/vanilla_caps/`). Use `Xoshiro256PlusPlus` + `RNGHub::SplitStream`,
  `Scratch()`/`FrameArena`/`AreaArena`/`SlotMap<T>` (avoid per-frame heap allocs), and OS-blocking
  frame pacing (no spin loops).
- **Permissive media and UI stack:** Wuffs `v0.4` for standard images (guarded `stb_image` fallback
  for exotic formats), `dav1d` + `libopus` for WebM (AV1+Opus), built-in STR/MDEC decoder for disc
  video, zero FFmpeg, zero GPL/LGPL codecs. Use native C++ Dear ImGui for debug overlays (never
  `cimgui`) and RmlUi behind `client::IOverlayHost` for replaceable player UI.
- **Thin-client HTTP VFS and disc streaming:** `--disc-url <http://host[:port]>` and
  `--vfs-url <http://host[:port]>` stream bytes strictly on demand via HTTP range requests backed by
  an O(1) 256 KiB LRU chunk cache (`ChunkedRangeSource` / `RemoteRangeDiscSource` /
  `RemoteVfsMount`). Remote mode skips full-CD startup scans while lazily hydrating area enemy art,
  catalogs, and audio/XA tracks on demand.
- **Deterministic replay and crash reproduction:** Both `openbof` and `host_headless` support
  `--input <file>` (`# openbof-replay-v1` and `# bof3-replay-v1` routes), `--record-input <file>`,
  `--frames <N>`, `--mcr <file>`, `--load-save <file>`, `--load-snapshot <file>`,
  `--save-snapshot <file>`, `--digest-log <file>`, `--compare-golden <path>` (exits non-zero on
  first diverging tick), `--crash-dir <dir>`, and one-command `--replay-crash <dir>` backed by the
  zero-allocation ring-buffer `core::FlightRecorder` (`input.txt`, `snapshot.obsv`, `backtrace.txt`,
  `log.txt`, `replay.txt`).

## Visuals, audio, transitions, and native UI craft

- **Nostalgic Invisibility:** Enhancements must complement original art, mood, and readability
  without anachronistic flash. Prefer real game textures from the user's disc or extracted assets
  wherever available. Check the existing importer, VFS and override packs before creating a
  substitute. Build Dev Room and Studio sandboxes strictly from real disc assets with live A/B
  compare and zero generic placeholders. Keep retail assets out of source control.
- **Lighting, shadows, and world continuity:** Persistent world lights stay sovereign in shadow
  casting and steering (smooth penumbra, zero jitter, squariness, or walking pop-in). Transient
  spell/weapon particles remain localized secondary accents that never evict world lights or clear
  world shadows. Drive water and weather from data-driven descriptors, preserve lighting/shadow
  continuity across all scene transitions, and keep `--vanilla`/`Hardware16` audio 0-LSB bit-exact.
- **Native UI craft and 3-tier resolution independence:** Keep `game_res`, `platform_res`, and
  `client_res` independent so internal render scale never distorts UI, fonts, or overlays. Maintain
  `>= 18px` handheld readability (`1280x800`), WCAG `>= 4.5:1` contrast (with AAA option), non-color
  focus cues, SMPTE safe zones, `<= 100ms` interruptible feel, and 1:1 uniform square-pixel aspect
  across `4:3` to `32:9`. Reuse runtime disc UI textures via VFS `LoadTexture` with optional 4x
  override packs (zero retail textures in Git). Enforce single-authority rendering (authentic
  PS1 or game-wired RmlUi, never both, zero-pixel bypass when inactive or in Vanilla/Classic) with
  live-previewable density, theme, and motion presets.

## Modding and assets

- **Moddable by design:** Keep sprite composition/overrides
  (`media/sprite_extensions/<pack>/extensions.json`), lighting/emissives, spell/interaction VFX,
  battle/field hooks, and RmlUi screens 100% declarative and Luau-scriptable with zero per-scene C++
  workarounds and zero artificial size/count caps (enforce CWE-22 path-traversal and structural
  safety only).
- **Pluggable startup asset post-processing:** Extract user-supplied assets via
  `IGameAssetExtractor` and modular `IAssetPostProcessor` stages into a content-addressed cache
  keyed by `(source_hash, pipeline_version, stage_config_hash)` with `<100ms` warm launches and zero
  bundled retail media.
- **Packs and strict Luau:** OpenBOF packs use `pack.toml` (v1 texture packs use `mod.toml`) with
  two-stage loading (`data.luau` -> `data-updates.luau` -> `data-final-fixes.luau` -> prototype
  freeze -> `control.luau`). Put `--!strict` on line 1 of every `.luau` file (`tools/check_luau.py`)
  with explicit named `type`/`export type` aliases and no `any` escapes; keep
  `sdk/luau/engine.d.luau` and `engine/sim/script/luau_dts_emitter.cpp` in sync.
- **Real assets and Act 1 path:** Verify changes with real disc assets (`BOF3_DISC`) or cooked packs
  on the Act 1 path (`Boot -> Dauna Mine SCENA00 -> Battle -> World Map -> Cedar Woods SCENA01`).

## Build, CI, test, format, and lint

- **Presets (`CMakePresets.json`):** `linux-dev`, `linux-release`, `linux-asan`, `linux-tsan`,
  `macos-dev`, `macos-release`, `windows-dev`, `windows-release`, `wasm`.
- **Linux-hosted CI with MinGW cross-compilation:** Prefer Linux-hosted CI runners for builds,
  tests, and packaging, using MinGW cross-compilation for Windows artifacts rather than slow Windows
  runners whenever possible.
- **Toolchain and env:** Prepend `PATH="$HOME/.local/share/mise/shims:$PATH"` for pinned
  `clang-format`/`clang-tidy`. Pass `BOF3_DISC` (`.cue`) and `BOF3_DISC_DIR` (extracted root with
  `BIN/`) explicitly; never auto-discover discs. Presets and `Makefile` isolate headless runs
  (`SDL_VIDEODRIVER=offscreen`, `SDL_AUDIODRIVER=dummy`, cleared `DISPLAY`/`WAYLAND_DISPLAY`).
- **Test layout:** Keep unit tests under each module's `tests/`, shared game fixtures in
  `games/bof3/tests/fixtures/`, properties in `tests/properties/`, replay routes in `tests/routes/`,
  and benchmarks in `benchmarks/`.

## Mandatory verification gate

Run with `PATH="$HOME/.local/share/mise/shims:$PATH"`:

1. `make format CHECK=1`
2. `make hygiene`, `python3 tools/check_docs.py`, `python3 tools/check_luau.py`,
   `python3 tools/check_vendor.py`, `dprint check`
3. `make lint PRESET=linux-dev` and `make headers`
4. `BOF3_DISC="$BOF3_DISC" BOF3_DISC_DIR="$BOF3_DISC_DIR" make test PRESET=linux-dev`
5. `make headless PRESET=linux-dev`
6. `BOF3_DISC="$BOF3_DISC" BOF3_DISC_DIR="$BOF3_DISC_DIR" make asan`
7. Shared-library isolation checks (each must exit 0 with zero matches):
   ```sh
   ! ldd build/linux-dev/lib/game.so build/linux-dev/bin/host_headless \
     | grep -E 'libSDL3|bof3_importer\.so|libav'
   ! nm -D build/linux-dev/lib/game.so build/linux-dev/bin/host_headless \
     | grep -E '^[0-9a-fA-F]+ u '
   ```
8. `make ffi-sdk` and `make game`.

## Workspace, branches, and engineering rules

- **Worktrees and disk discipline:** Always create a dedicated worktree per task outside `/tmp`
  (`git worktree add ../openbof-<topic> -b feat/<topic>`); never edit a shared `main` checkout
  directly. Never place git worktrees or build directories under `/tmp` (Linux tmpfs exhausts RAM
  and triggers OOM under parallel builds). Disable fsmonitor in every worktree
  (`git -C ../openbof-<topic> config --local core.fsmonitor false`) and remove worktrees after merge.
- **Zero sprawl.** Extend the owning module, test suite and build targets first. Remove dead
  code, redundant wrappers and duplicate tests in the touched path. Preserve unique coverage. Check
  sibling call sites for the same bug and add a focused regression case. Keep disc images and
  memory card fixtures read-only.
- **Native tooling.** Prefer `rg`, `fd`, `ast-grep`, Git and existing Make or Ninja targets. Use
  compiler caches and fast linkers where supported. Avoid new scripts for work an existing command
  handles. Bound parallel jobs to available memory and account for other running builds.
- **Prose and commit hygiene:** Keep player-facing text, docs, commits, and PRs in crisp plain
  language with sentence-case headings. Never add AI co-author trailers to commits. Never use em
  dashes, en dashes, or spaced double-hyphen separators in prose.
- **Shift-left self-attesting quality:** Run `ripwire --quality-delta`, `ripwire . --dead-code`,
  individual spell/VFX validation, and hardware Vulkan validation (`VK_LAYER_KHRONOS_validation`, 0
  VUIDs) locally before pushing.

## Proof for every pull request

- Use `## Summary`, `## Visual Proof` and `## Verification`. Embed labeled Before and After images
  directly in the PR body so reviewers can compare them without following links. Link the matching
  clips and the corresponding published Before and After entry in `bof3-previews`. Verify that the
  entry and each media URL return HTTP 200 and that the images render in the PR. Keep related PRs
  in chronological order across repositories. Never host previews in `bof3-status`.
- Record both revisions, the replay or input sequence, scene, settings and capture timing. Match
  the camera, frame, preset and resolution across each pair. When output should stay unchanged,
  label the comparison as a control and report the measured result. Include the checks that prove
  the actual change.
- Include lossless WebP stills and 2x crops from `4:3` through `21:9`, plus preset and Vanilla
  controls. Pair full-frame H.264 MP4 clips at `>=1280x720` and `<=3.5 MB` each with
  `-movflags +faststart`. Match their durations and include a lead-in, at least one complete
  animation cycle and a settle hold. Keep the frames unobstructed. Omit baked wipe bars and GIFs.
- Encode only the original engine audio from each take as AAC. Use `--audio-out` where supported.
  The desktop client exposes `--pcm-out` for the same capture purpose. For genuinely silent
  headless captures, use `-an` and label them silent. Never add replacement audio.
