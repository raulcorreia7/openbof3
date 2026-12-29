# OpenBOF agent guide

Project guide for OpenBOF: a generic, zero-limitation C++23 engine for any game, a specific
unleashed Breath of Fire III refactor (`MITNC-1.0`, based on CC0 `bof3-decomp` and
`bof3-enhanced`), and a Unity-like seamlessly integrated play-and-develop Studio for non-technical
creators (live Play-in-Editor, visual inspectors, undo/redo, validation guardrails, one-click
hot-reload). Native C++23 removes PlayStation hardware limits while offering an opt-in
`vanilla_caps` pack for original PlayStation limits. Assets load at runtime from the user's legally
obtained retail PlayStation disc image or extracted disc folder; no copyrighted assets or retail
binaries ship here. For coding style, naming, and interface rules, see
[`docs/coding-style.md`](docs/coding-style.md). For a short project index, see
[`llms.txt`](llms.txt).

## Architecture and layer graph

```text
engine/core -> engine/sim -> engine/rhi, engine/client -> sdk/ -> games/bof3
```

- Hosts live in `hosts/client/` (`host_desktop`, output `openbof`), `hosts/headless/`
  (`host_headless`), `hosts/launcher/` (`openbof-launcher`), `hosts/android/`, and `hosts/web/`.
- `games/bof3/assets/` builds the optional retail disc importer shared library (`bof3_importer`,
  output `bof3_importer.{dll,so,dylib}`).
- `engine/` and `sdk/abi/`, `sdk/cpp/`, `sdk/content/` stay independent of any specific game or
  PlayStation format (enforced by `cmake/CheckLayerHygiene.cmake`).
- Public C11 ABI headers live in `sdk/abi/game_api.h` and `sdk/abi/game_api_abi.h`, C++23 SDK
  headers in `sdk/cpp/`, optional content contracts in `sdk/content/`, C11 FFI headers in
  `sdk/ffi/ffi.h` and `sdk/editor_ffi.h`, and Luau declarations in `sdk/luau/engine.d.luau`.
- **Clean C/POD game-vs-engine decoupling:** Game modules (`game.so`) communicate strictly across
  the versioned flat C11/POD ABI in `sdk/abi/` with zero shared globals or engine-private state, so
  game-module hotfixes and engine updates ship independently and rapidly.
- Rust is allowed at the application and tool layer (CLIs, editors, tools); everything below that
  layer is C++ exposing a C ABI (for cross-language/FFI/plugin consumers) or C++ ABI (for native
  C++ consumers). Do not add Rust dependencies to `engine/` or `sdk/`.

## Shared library isolation

- `game.so` and `host_headless` must have zero linkage to and zero headers from `libSDL3`,
  `bof3_importer.{dll,so,dylib}`, FFmpeg (`libav*`), or `STB_GNU_UNIQUE` symbols (compile shared
  and game targets with `-fno-gnu-unique` on non-Apple Unix).
- All retail disc decoding stays in `games/bof3/assets/formats/`, `games/bof3/assets/import/`, and
  `sdk/ffi/`. Retail includes are gated by `cmake/CheckLayerHygiene.cmake`.
- Never place `ffmpeg`/`libav*` tokens in `engine/`, `sdk/`, `games/`, `CMakeLists.txt`,
  `CMakePresets.json`, or `cmake/`.

## C++23, Luau, and runtime discipline

Stack: C++23, `core::memory::SlotMap` and `sim::SimRuntime`, Luau `0.751`, SDL3 platform,
`SDL_GPU` reference graphics backend, `yyjson`, `spdlog`, Google Highway (runtime dispatch; never
pass `-march`, `-mtune`, or `-mavx*`). Client subsystems live in
`client::settings::SettingsRegistry`, `client::ui::PageRegistry`,
`client::VisualFxSystem`/`WeatherParticlePool`, and `client::updater`.

- Use `<engine/core/scalars.hpp>` for C++ widths, sizes, and pointer differences. Gameplay uses
  `games/bof3/systems/core/types.hpp` with `i32`, `u32`, `f32`, `f64`, and related aliases.
  Preserve C types in C headers and the external SDK ABI.
- **Comments and docstrings:** Explain what a system, symbol, or invariant does in domain terms
  (and why where non-obvious).
- **ABI versioning:** Never use `V1`/`V2` suffixes on ABI structs; version with `abi_version` and
  `struct_size` (`rules/ast-grep/no-version-suffix-api.yml`).
- **Containers and JSON:** Use `ankerl::unordered_dense` on hot paths and `yyjson` for JSON
  parsing; never use `std::any` or node-based `std::unordered_map` on hot paths.
- **No hardcoded PlayStation limits:** Keep C++ uncapped (party size, stats, level, gear slots,
  stacks, Zenny). Original PlayStation limits live exclusively in opt-in
  `games/bof3/packs/vanilla_caps/`.
- **Deterministic RNG:** Use `Xoshiro256PlusPlus` and `RNGHub::SplitStream`.
- **Memory arenas:** Use `Scratch()`, `FrameArena`, `AreaArena`, `SlotMap<T>`, and
  `Arena`; avoid per-frame heap allocations.
- **Frame pacing:** Use OS-blocking frame pacing (no busy-wait spin loops).
- **Permissive license stack:** Wuffs `v0.4` for standard images (guarded `stb_image` fallback for
  exotic formats), `dav1d` + `libopus` for WebM (AV1+Opus), built-in STR/MDEC decoder for disc
  video, zero FFmpeg, zero GPL/LGPL codecs.
- **UI:** Native C++ Dear ImGui for debug/inspector overlays; never add `cimgui`. Use RmlUi for
  replaceable player-facing documents behind `client::IOverlayHost`.

## Visuals, audio, transitions, and native UI craft

- **Nostalgic Invisibility:** Every visual, lighting, audio, and UI enhancement must augment and
  complement the original art, mood, and readability without overriding them, aiming for the
  reaction "wait, the original wasn't like this?" rather than flashy or anachronistic effects.
- **Authentic universal Dev Room and Studio sandbox:** Build Dev Room and Studio sandboxes around
  real disc assets, characters, enemies, bosses, spells, retail scenes, live A/B compare, rendering
  diagnostics, and deterministic capture/test hooks with zero generic placeholders.
- **Lighting and shadows:** Persistent world lights stay sovereign in shadow casting and steering
  (smooth continuous penumbra with zero jitter, squariness, or walking pop-in). Transient spell,
  weapon, and attack particles remain localized secondary accents that never evict world lights or
  clear world shadows.
- **Dynamic world and transitions:** Drive water currents, refraction, caustics, foam, Fresnel
  reflections, mist, and curling weather from data-driven surface/biome descriptors. Preserve
  lighting, exposure, aspect, shadow, and weather continuity across overworld, field, battle,
  casting, camp, and menu transitions with zero mid-phase resets. Keep `--vanilla` / `Hardware16`
  audio 0-LSB bit-exact.
- **Non-stretchy, non-boxy native UI and 3-tier resolution independence:** Enforce strict 3-tier
  resolution independence (`game_res != platform_res != client_res`): internal render/simulation
  resolution never scales or distorts UI, HUD, fonts, or overlays, which render at native
  `platform_res` from DPI-aware aspect-independent `client_res`. Keep UI craft calm, subtle,
  reactive, and low-noise/high-information with `>= 18px` body readability on handheld/Steam Deck
  (`1280x800`), WCAG `>= 4.5:1` contrast (plus an AAA option), XAG 101/102 non-color focus
  indicators, SMPTE safe zones, and `<= 100ms` zero-lockout interruptible feel. Preserve 1:1
  uniform square-pixel aspect on typography, icons, radii, and spacing with aspect-aware clamped
  logical bounds across `4:3` to `32:9` so panels never stretch into wide banners. Replace heavy
  nested flat boxes with soft radii, layered translucent surfaces, delicate 1px hairlines, generous
  whitespace, and crisp focus pills, and extract/reuse authentic runtime disc UI textures (9-slice
  window frames, corner ornaments, cursor hand/gem, HP/AP gauges, dividers, icons) via VFS
  `LoadTexture` with optional 4x modernized override packs (zero copyrighted textures in Git).
  Enforce single-authority UI rendering: every RmlUi screen must be game-wired and paired with
  explicit native-draw suppression so only one authoritative UI renders (authentic PS1 or
  game-wired RmlUi, never both), with strict zero-pixel bypass when inactive or in Vanilla/Classic.
- **Curated iterative options:** Always offer multiple live-previewable choices rather than one
  fixed layout: layout density (`Modern`, `Compact`, `Handheld`, `Classic`), themes (`Midnight
  Slate`, `Chrysm Azure`, `Warm Paper`, `High Contrast`), motion feel (`Instant`, `Crisp`, `Fluid`),
  and Live Preview A/B split compare with `Apply? [Yes/No]`.

## Modding and assets

- **Moddable by design (zero one-off C++ workarounds):** Keep general Sprite Composition and
  Override (`media/sprite_extensions/<pack>/extensions.json` schema 1/2: `attach`, `replace`,
  `suppress`, multi-frame animation, flip-aware sub-pixel stitched anchoring, `behind`/`front`/
  `overlay` + `z_bias` Z-order, lighting/shadow/palette/PBR inheritance, and optional Luau hooks),
  lighting/emissives, spell/interaction VFX, battle/field hooks, and RmlUi HUD/UI replacements
  100% declarative and Luau-scriptable so mods can fix or extend anything cleanly without per-boss
  or per-scene C++ hacks.
- **Zero artificial modding or scripting limits:** Never impose arbitrary caps on ZIP archives,
  asset counts, file sizes, custom data, data-driven configs, scripts, native plugins, or asset
  overrides; enforce path-traversal (CWE-22) and structural/corruption safety only.
- **Clear human writing:** Keep all player-facing text, changelogs, commits, PRs, and timelines in
  crisp, plain language with zero unnecessary jargon or filler.
- **Pluggable startup asset post-processing:** Game modules extract user-supplied assets through
  `IGameAssetExtractor` and modular `IAssetPostProcessor` stages into a content-addressed
  incremental cache keyed by `(source_hash, pipeline_version, stage_config_hash)` with a first-run
  progress bar, `<100ms` cached subsequent launch, Studio Inspect/Re-cook controls, and zero bundled
  copyrighted media.

- **Pack manifests:** OpenBOF packs use `pack.toml`; v1 texture packs use `mod.toml`. Keep pack
  sources and releases in their own directories and test a copy instead of patching an engine
  branch for one pack.
- **Two-stage loading:** `data.luau` -> `data-updates.luau` -> `data-final-fixes.luau` ->
  prototype freeze -> `control.luau`.
- **Strict Luau (`tools/check_luau.py`):** Put `--!strict` on line 1 of every `.luau` file; use
  explicit named `type` / `export type` aliases with no anonymous inline table types, untyped
  parameters/returns, or `any` escapes. Keep `sdk/luau/engine.d.luau` and
  `engine/sim/script/luau_dts_emitter.cpp` in sync.
- **Real assets only:** Render and play real retail disc assets (via `BOF3_DISC`) or mod-provided
  cooked assets only.
- **Act 1 play path:** Verify each subsystem on the Act 1 play path
  (`Boot -> Dauna Mine SCENA00 -> Battle -> World Map -> Cedar Woods SCENA01`) before expanding to
  later areas.

## Build, test, format, and lint

- **Presets (`CMakePresets.json`):** `linux-dev`, `linux-release`, `linux-asan`, `linux-tsan` (plus
  `macos-dev`, `macos-release`, `windows-dev`, `windows-release`, `wasm`).
- **Toolchain PATH:** Prepend `PATH="$HOME/.local/share/mise/shims:$PATH"` so `cmake/Format.cmake`
  and `cmake/Lint.cmake` resolve the pinned `clang-format` and `clang-tidy` versions.
- **Explicit disc env vars (no auto-discovery):** Set `BOF3_DISC` to the USA `.cue` sheet and
  `BOF3_DISC_DIR` to the extracted disc root containing `BIN/`.
- **Headless env isolation:** `CMakePresets.json` and `Makefile` set `SDL_AUDIO_DRIVER=dummy`,
  `SDL_AUDIODRIVER=dummy`, `SDL_VIDEO_DRIVER=offscreen`, `SDL_VIDEODRIVER=offscreen`, clear
  `DISPLAY`/`WAYLAND_DISPLAY`, and set `PULSE_SERVER`/`PIPEWIRE_REMOTE` to `/dev/null`.
- **Test layout:** Keep tests under each module's `tests/` tree, shared game fixtures in
  `games/bof3/tests/fixtures/`, cross-module properties in `tests/properties/`, and benchmarks in
  `benchmarks/`. Keep tests focused on observable behavior.

## Mandatory verification gate

Run with `PATH="$HOME/.local/share/mise/shims:$PATH"`:

1. `make format CHECK=1`
2. `make hygiene`, `python3 tools/check_docs.py`, `python3 tools/check_luau.py`,
   `python3 tools/check_vendor.py`, `dprint check`
3. `make lint PRESET=linux-dev`
4. `make headers`
5. `BOF3_DISC="$BOF3_DISC" BOF3_DISC_DIR="$BOF3_DISC_DIR" make test PRESET=linux-dev`
6. `make headless PRESET=linux-dev`
7. `BOF3_DISC="$BOF3_DISC" BOF3_DISC_DIR="$BOF3_DISC_DIR" make asan`
8. Shared-library isolation checks (each must exit 0 with zero matches):
   ```sh
   ! ldd build/linux-dev/lib/game.so build/linux-dev/bin/host_headless \
     | grep -E 'libSDL3|bof3_importer\.so|libav'
   ! nm -D build/linux-dev/lib/game.so build/linux-dev/bin/host_headless \
     | grep -E '^[0-9a-fA-F]+ u '
   ```
9. `make ffi-sdk` and `make game`.

## Workspace, branches, and engineering rules

- Create a worktree per task (`git worktree add ../openbof-<topic> -b feat/<topic>`). Build and
  verify there, then open a PR; never edit a shared `main` checkout directly.
- Keep disc images and memory card test inputs read-only; point tests at temporary copies.
- Name files, folders, and symbols by their domain (`vfs`, `input`, `audio`, `formats`, `module`),
  dropping game-specific prefixes on generic engine, SDK, and CMake infrastructure while keeping
  `bof3_` strictly for `games/bof3/` and preserving external C11 ABI names (`openbof_ffi`,
  `engine_game_sdk`).
- **Clean up nearby issues:** Prefer battle-tested libraries over custom wrappers, and delete dead
  wrappers, parsers, duplicate tests, and bloat whenever touching an area. After fixing a bug, check
  for similar occurrences in the touched path and fix them together with matching regression tests.
- **Shift-left self-attesting quality:** Run `ripwire --quality-delta`, `--dead-code`, and real
  Vulkan validation (`VK_LAYER_KHRONOS_validation`, 0 VUIDs) locally before pushing so regressions
  are caught at commit time.
- **Individual spell and VFX QA:** Every spell and VFX entry must be individually selectable,
  live-animated, previewable, and validated individually in Studio's VFX Inspector and automated
  shift-left QA gates against visual anomalies (stray floating rings, erased shadows, off-target
  spawns, stuck effects, clipped fades).
- **Visual, shader, asset, and UI PR proof:** Every PR touching visuals, shaders, lighting, shadows,
  water, particles, assets, or native UI uses `## Summary`, `## Visual Proof`, and `## Verification`
  sections and embeds HTTP-200 verified `bof3-previews` URLs: before/after lossless WebPs + 2x crops
  across `4:3`..`21:9` plus preset and Vanilla controls, and looping `-movflags +faststart` MP4
  shorts recording real original engine playback audio (`--pcm-out` / `--audio-out`), never fake or
  synthesized audio (keep `-an` cleanly silent when captured headless without audio, zero
  `aevalsrc`), plus companion GIFs using per-frame 256-color palettes (`stats_mode=single`,
  `new=1`, `<= 8 MB`, zero 64-color crunching or truncation). Every motion preview emits clean
  unobstructed full-frame Before and After clips with zero baked wipe bars covering `>= 1` full
  animation cycle with clean lead-in and settle hold.
- Keep boundaries explicit, interfaces shallow, modules small and cohesive, and tests
  deterministic.
