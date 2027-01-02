# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

Legacy session releases (`session-33`, `session-35`, `sdk-play-1`) predate this changelog; future
releases use SemVer prerelease tags and sections here.

## [Unreleased]

### Added

- Reload native code, Slang shaders, documents and loose mods with
  [live reload](docs/architecture/client.md#reload-while-playing).
- Choose modern or classic controls, swap gamepad confirm and cancel, and use F1 to see active bindings.
- Inspect mounted fields, the mine opening and seeded battles with the optional
  [direct game module](docs/architecture/modern-4plane-and-pbr.md). The campaign remains the default.
- Run [paused browser previews](docs/architecture/client.md#browser-preview-sessions) from a
  local data track, inspect applied display settings and opt into live input.
- Supply [authored KTX2 mip chains](docs/architecture/modding-and-assets.md) with raw or
  Zstandard-compressed levels, channel swizzles and two-channel normal maps.

### Changed

- Restore the original colors for menus and the hand cursor. Select Neutral theme in Accessibility for monochrome.
- Use Ctrl+F6 to reload content and Ctrl+F7 to reload the game module. F6 opens the pocket guide.
- Project verified dialogue, choices, HUD and menu elements using the original palette and
  layout in RmlUi. Unsupported art, grids and overlapping elements retain native drawing.
- Load the disc catalog through bounded range reads. Reuse unchanged terrain geometry,
  sprite data and overlay textures across frames.

### Fixed

- Anchor spell lighting to visible surfaces and keep field lights attached to their fixtures.
  Correct the viewing direction on vertical surfaces.
- Reject incompatible native snapshots before restoring a running game. Keep profile memory
  cards separate from transient session state.
- Preserve the scripted opening's damage and progression flags when an oversized hit passes
  through the native damage limit.
- High refresh rate playback interpolates field motion and honors high FPS limits with VSync off.
- Character shadows stay grounded on slopes without a second shadow from the sprite plane.
- Settings use the original frame textures and show live values. Open them with F10 on the default keyboard layout.
- The `--diorama` flag adds detail to the current look even on a fresh profile. Use `--preset diorama`
  for the full preset.
- Crystal facets retain their palette hues under additive lighting. Water ripples use the selected
  strength once, including after a warp.

## [1.4.1] - 2026-12-31

### Added

- **Modular BOF3 bridge architecture and shared shader contracts**
  - Reorganized `games/bof3/bridge/` into five acyclic subsystems (`state/`, `scene/`, `video/`,
    `ext/`, and `host/`) enforced by `cmake/CheckLayerHygiene.cmake`, with one canonical 35-boss
    encounter table in `scene_classifier.{hpp,cpp}` shared by scene transitions and the battle UI.
  - Split cooperative Slang shaders into modular headers (`frame_context.slang`,
    `lighting_budget.slang`, `scene_surface.slang`, `water_surface.slang`) paired with std140
    layout contracts in `engine/client/render/shader_contracts.hpp`.
  - Added `EngineUI::draw_text` (`EngineUiTextDraw`) and `EngineServices::active_locale` ABI tail
    fields for UTF-8 translated text rendering and active `--lang` locale forwarding, plus a
    dedicated `mod_widgets.rml` overlay for `gui.*` mod widgets.
  - Added `VramTextureCache` bounded LRU eviction (2,048-slot soft cap with GPU texture ID reuse)
    so long playthroughs never grow texture memory without bound.

### Changed

- **Client crash handling, replay tooling, and HTTP streaming**
  - Separated crash capture (`hosts/client/app/client_crash.cpp`) and golden oracle reporting
    (`hosts/client/app/client_oracle.cpp`) from `client_replay.cpp`, added SIEVE eviction and
    validator-checked HTTP range fetches (`If-Match`/`If-Range`), and expanded Luau prototype tree
    and remote call support (`luau_prototype_tree.cpp`, `luau_commands.cpp`).
  - Updated all architecture documentation links in `docs/architecture/` to match the reorganized
    `games/bof3/bridge/{state,scene,video,ext,host}/` layout.

### Fixed

- **Localization, UI exclusivity, and boss HUD bindings**
  - Kept `TextI18nBridge` in PS1 virtual coordinates (`320x240`) instead of forwarding host window
    dimensions from `UiRmlBridge::SetViewportSize`, restoring accurate `--lang` text placement,
    scale, and line wrapping.
  - Prevented `UiRmlBridge` from auto-hiding host-opened screens (`settings_and_mods`,
    `save_browser`, `title_screen`) and gated `HookSystem::ShouldSuppressNativeUiLayer` strictly
    to screens with complete live bindings (`BattleHud`), preserving native dialogue, camp, shop,
    fishing, fairy village, and save browser rendering.
  - Fixed `UiRmlBridge` boss detection to use the canonical 35-boss encounter list (including
    Dragon Lord and Myria) and reject non-boss encounters.
- **Atomic snapshot and scene restoration**
  - Validated `META`, `CORO`, `IMGS` (bounds-checking overlay counts before allocation), `RBSS`,
    and coroutine warmup in `LoadDecompSnapshot` before mutating `ActiveExtendedState()` or live
    subsystem state, and parsed full `VBP1` payloads into local temporaries in
    `VideoBridge::RestoreScene` before overwriting field environment or display pages.

## [1.4.0] - 2026-12-30

### Added

- **1:1 Breath of Fire III gameplay inside `game.so`**
  - Integrated `bof3-decomp` (`enhanced`) and `psyz` as isolated third-party submodules with a
    dedicated PSX compatibility runtime (`games/bof3/runtime/`) and Vulkan/engine bridge
    (`games/bof3/bridge/`), running authentic original game code, physics, scripts, battles,
    overlays, memory cards, and 44.1 kHz stereo SPU + XA audio inside the dynamically loaded
    `game.so` module.
  - Added build-fingerprinted binary snapshots (`SaveModuleState`/`LoadModuleState` with `META`
    layout checks and cold-boot coroutine warmup) so saved states resume cleanly in a fresh process
    and reject snapshots from mismatched module builds safely.
- **Vulkan HD-2D lighting, grounded shadows, water, and strict `--vanilla` parity**
  - Added Chrysm crystal violet glow and bounce lighting, restrained bloom headroom, horizon
    ambient occlusion, grounded character contact shadows (suppressing painted oval shadows in
    Enhanced mode while keeping them intact in `--vanilla`), pixel-art silhouette anti-aliasing,
    texel-locked ocean and cave water shading, and warm camp hearth lighting across `16:9` and
    `21:9` while preserving crisp `4:3` PS1 parity under `--vanilla`.
- **Deterministic replay, crash bundles, and audio capture**
  - Added scriptable input replay (`--input`, `--record-input`), golden digest verification
    (`--compare-golden`, verified across 4,264/4,264 byte-identical ticks), zero-allocation
    flight-recorder crash bundles with one-command replay (`--replay-crash`), live HUD sync during
    headless capture (`--capture-only`), and raw stereo SPU + XA audio export (`--pcm-out`).
- **Engine-generic localization (`engine/core/i18n/`)**
  - Added BCP-47 locale parsing with fallback chains, CLDR cardinal plural rules, positional and
    named string formatting, multi-pack translation catalogs, UTF-8 text metrics, and CLI `--lang`
    routing into the game module with automatic `--vanilla` bypass.
- **Factorio-style live Luau modding and sprite composition**
  - Bridged 123 generated game hooks and 9 caps to `LuauHost`, `RulePipelines`, and `bof3_game.*`
    with startup `--mod`, live mid-session reload (`reload_mods`), data unfreeze/mutate/refreeze
    lifecycle hooks, mod save persistence, and strict `--vanilla` bypass.
  - Expanded sprite extension packs (schemas 1 and 2) to attach, replace, or hide animated sprite
    parts with flip-aware anchoring, layering, material inheritance, and optional Luau hooks.
- **10 MiB HTTP thin-client streaming**
  - Added 256 KiB chunked HTTP range streaming (`--disc-url`, `--vfs-url`) backed by a shared
    128 MiB LRU cache, bounded sequential read-ahead, lazy Mode 2 probing, and on-demand file
    resolution, booting the real Title Screen over HTTP in 10.0 MiB across 41 requests with zero
    duplicate fetches (down 92.6% from 135.5 MiB).
  - Aligned the web host with the Studio live preview embed protocol.
- **Studio editing, asset cooking, and Linux-hosted Windows builds**
  - Added a pluggable startup asset post-processing pipeline with content-addressed SHA-256 caching
    and warm boots under 100 ms, a non-ECS Studio document store with delta undo/redo, a dual-world
    Play-in-Editor coordinator (`Edit`, `Play`, and `Simulate`), and MinGW-w64 cross-compilation
    presets and Linux-hosted release workflows for Windows packages.

### Changed

- **Replaced synthetic gameplay stubs with the native decomp bridge**
  - Removed 245 superseded synthetic gameplay, story, extras, and software-render files under
    `games/bof3/{extras,story,render,systems}/` (-87,000+ lines) now that `game.so` runs the
    native `bof3-decomp` gameplay bridge directly, while keeping `game.so` strictly isolated so it
    exports only `engine_game_module_get_api`.
  - Updated architecture, coding-style, performance, and agent guides plus generated dependency
    diagrams to match the `games/bof3/{assets,systems,runtime,bridge}` layout.
- **Single-skin classic RmlUi with zero double-UI**
  - Consolidated overlay styling into one game-textured skin (`overlay_skin.rcss`) synchronized
    with live game state through `UiRmlBridge` and `HOOK_UI_SUPPRESS` so only one UI is ever
    active, with zero stacked screens, zero double-UI overlap, clean player-facing labels
    (`Classic`, `Style`, `Zenny`), and automatic bypass in Vanilla mode.
- **Shader optimization, high-refresh pacing, and unlimited mod packs**
  - Compiled Slang shaders at `-O3` with `spirv-opt` and `spirv-val` (23/23 validated, shrinking
    SPIR-V output by 19.5%), added live shader hot reload, tuned VRR pacing for 144 Hz displays,
    and removed artificial size and entry-count limits on mod packs while preserving path-traversal
    and corrupt-archive checks.

### Fixed

- **Rendering, sprite edges, lighting, and water**
  - Fixed horizontally mirrored `POLY_FT4` sprite UV +1 edge offsets so mirrored characters no
    longer bleed a 1-texel sliver from adjacent VRAM frames in Enhanced or `--vanilla` modes.
  - Fixed world-space light coordinates, PS1 near-Z depth mapping, ordering-table bucket
    classification, and water-mask detection so Chrysm glow, ambient occlusion, grounded boot
    shadows, and ocean/cave water shading render cleanly with zero Vulkan validation errors.
  - Fixed dynamic scene mesh batching in `engine/client/render/` so per-draw `DrawMeta` and
    `RenderClass::Actor` tags never merge across distinct world slices or leak stale per-frame
    lights and shadow casters.
- **Snapshots, input mapping, builds, and tooling**
  - Fixed cross-process snapshot restore ordering-table cleanup (`ResetRestoredOrderingTables`) and
    cold-boot coroutine warmup so `--load-snapshot` resumes live gameplay without crashing or
    rebooting.
  - Remapped the `"triangle"` command alias to `InputKeyAuxNorth` (keeping `"start"` on
    `InputKeyMenu`), guarded developer warp and battle commands on frontend screens, and fixed
    Python formatting and lint rules on `disc_catalog.py` and `gen_hook_table.py`.

## [1.3.0] - 2026-12-29

### Added

- **Shadow, lighting, water, and particle overhaul**
  - Fixed world sprite shadow projection by matching `DrawMeta` IDs cleanly, projecting grounded
    actor shadows onto terrain `support_y` with altitude opacity/radius attenuation and ground
    depth ordering, and replacing hard rectangular/trapezoid shadows with smooth 16-segment
    feathered elliptical contact shadows and feathered capsule cast shadows.
  - Added `ShadowTemporalSmoother`, smooth C2 Hermite local-light attenuation, smooth overhead
    light transitions, smooth secondary shadow ramps, viewport-edge/min-size fade ramps, and a
    32-slot shadow caster pool to eliminate walking pop-in, twitching, and jitter.
  - Expanded unified local lights from 3 to 16 with `LightPriorityTier` (`PersistentWorld`
    sovereignty ahead of `SecondaryAccent` transient bounce), windowed inverse-square falloff,
    organic warm micro-flicker, and `SurfaceBiomeDesc` multi-octave water currents, shoreline-clamped
    refraction, dual-layer caustics, animated shoreline foam, and rolling mist.
  - Replaced flat square particles with a deterministic 256x128 8-shape anti-aliased procedural
    SDF particle atlas and added divergence-free 2D curl-noise turbulence to ambient particles.
  - Added general widescreen staged-actor veiling and smooth ease-out reveal (`WidescreenWingRevealTracker`
    and `ENGINE_DRAW_META_FLAG_WIDESCREEN_STAGED`) so off-4:3 corner-staged actors (such as Deis
    Room `area098` and similar interior cutscene rooms) stay subtly hidden in widescreen wings and
    fade in smoothly when revealed.
  - Added strict per-channel linear actor pigment and dark-ink protection, upgraded Filmic Neutral
    grading, 17-tap circular radial Gaussian indoor contact shadows, near-wall lamp occlusion,
    4-corner black RC early-out, deferred HD pipeline prewarm, `SceneContinuityController` phase
    blending, and Live Preview A/B split-screen compare + Apply-Confirm + compact 27% drawer sizing.
- **Studio audio craft, zero-judder pacing, and Game Craft & Feel**
  - Added header-only zero-allocation `core::dsp` mastering primitives (`FirstOrderHighPass`,
    8x oversampled `-1.313 dBTP` 64-frame `StereoLookaheadLimiter`, and `22/100/460 ms`
    `ImpactDucker` with hysteresis), `240.00 Hz` `StudioHdReverb` wet-only low-cut, and
    `AudioMixQuality::StudioFloat32` while keeping `Hardware16` 0-LSB bit-exact.
  - Added `DisplayCadence`, `FramePacer` (`sampled_deadline_sec` motion alpha), and
    `FocusInputGuard` to eliminate CPU wake-up jitter, prevent VRR VBlank drops, and suppress held
    buttons across focus loss, minimize, and same-ID gamepad reconnects.
  - Added Okabe-Ito CVD-safe palettes and particle caps, XAG 118 / WCAG 2.1 flash safety governor,
    3-beat crystalline transform shift choreography (preserving non-luminous Tiamat at zero
    emissive), tiered ms-authored hitstop + smooth Perlin trauma shake, calibrated ERM-safe
    `HapticFeedbackMixer`, and the 212-action / 18-dragon-breath BOF3 spell VFX catalog.
- **BOF3 HUD, light zones, and safety hardening**
  - Added native 2+1 Guardian Party HUD layout with SMPTE ST 2046-1 90% Title Safe / 93% Action
    Safe clamping, 41-pose Gaist curved wing contours with decoupled Wide Boss Framing, BOF3
    outdoor/indoor light zone boundaries, 21 projected lamp mounts, unlit 4-bit lantern culling,
    unified `mask > rule > native` emission precedence, and bounded safety guards across Fairy
    Village, dialogue script evaluation, and dragon gene dispatch.

## [1.2.0] - 2026-12-29

### Added

- **Rendering, lighting, and visual modernization**
  - Added multi-color-target RHI pipelines (`kMaxColorTargets = 4`, `ColorTargetDesc`,
    `sample_count`, and honest `depth_mrt` probing) plus a sampleable `RGBA16Float`
    `scene_receiver` MRT target with an explicit `actor_mask` so character bloom stays strictly
    zero and cosmetic actor lift stays capped.
  - Added size-gated C11 `EngineDrawMeta` tail extensions on `EngineRender` with atomic validation
    in `GameHost::CbSubmitDrawMeta` and per-draw metadata emission for BOF3 terrain and grounded
    actors.
  - Added compute Radiance Cascades (`light_rc.comp`), receiver-aware 2x2 GI, wall-occluded cone
    steering, 18-tap indoor boot contact shadows, 4-axis horizon AO (`light_ao_shadow.frag`), paired
    perspective and affine world UV shaders, AgX/Reinhard/ACES/PbrNeutral/None tonemapping, color
    grades 0 to 8, and SDR/scRGB/PQ output transfer.
  - Raised automatic widescreen support to 4:1 (368 columns per side) with `FitCrt` (128/105 PAR),
    `Stretch`, 48-column guardband, single-phase `RenderExtract(alpha)` forwarding, and wide boss
    framing shifts.
  - Added Enhanced Look (`Vanilla` through `ModernHd` and `Custom`), Scene (Cycle-1 ladder and
    `Diorama`), Audio, Feedback, and Gameplay (`Off` through `Overdrive` and `Custom`) presets with
    live `SettingsRegistry` host binding and reversible `DisplayPreviewSession`.
- **Audio, FMV, and deterministic playback**
  - Added 8-bit mono and stereo XA decoding, a fixed-point Q15 7-phase 29-tap zig-zag FIR
    resampler with 32-sample gain ramp and 64-sample underrun decay, an exact rational NTSC/PAL SPU
    audio clock, atomic full-state SPU snapshots (`SPUS` v1), and FMV 2-VSync cadence tracking with
    strict skip.
  - Added unified `sim::EffectiveLaunchPolicy` enforcement across client and headless hosts,
    deterministic FNV-1a 64 oracle checkpoints with honest `open_domains`, OBSH v3 handover with
    full `GameRandSnapshot` rollback, and rewind capacity-0 / byte-budget eviction.
- **Modding, localization, UI, and input**
  - Unified runtime mod archive limits to 8,192 entries / 256 MiB (`ZipLimits::ModArchive()`),
    added `MountLayerKind::AssetsOnly`, monotonic `StagedMountStack::generation`, `.zip`
    superseding legacy `.pk4`, `MessageTable` precedence (`script > mod > local > language >
    fallback`), `LuauLimits::EnhancedCompat()`, atomic reload rollback, and verified `ModStore`
    installs.
  - Added multi-family and multi-weight TTF/OTF font support in `RmlFontBackend`, canonical
    settings root tabs with safe navigation stack fallback, `InputProfile::Enhanced`, gamepad
    rebinding with `[gamepad]` TOML persistence, `ChordCaptureState`, opposing-direction
    cancellation, and 1000 ms recovery holds.
  - Unified `StepVisualFx` across onscreen and offscreen paths, added weather presets 0 to 11 with
    camera jump guards, 6-slot combat aura selection, event deduplication, and accessibility/focus
    rumble filtering.
- **Gameplay extras, saves, updater, and platform hardening**
  - Added the Dark Chrysm Lab (9 stations, 12 subrooms, Area 190 / `0xFF00` round-trip, lamp banks,
    Gaist duel stage, and `LabExtensionRegistry`) and the `EnemyActionDirector` ticket system.
  - Added portable 10-slot state envelopes with suspend and auto-backup, `SafeBoundaryQueue`,
    Hardcore/Vanilla `IntegrityPolicy`, diagnostic credential redaction, durable-vs-toast
    `AchievementRegistry` separation, and byte-exact 128 KiB memory card copy/move/swap and export
    loss analysis.
  - Added protected user-data path guards and atomic rollback swaps in the updater, Launcher
    `[updates]` policy resolution, Android `system_fonts.cpp` CMake wiring, SAF disc validation,
    and touch pad lifecycle clamping.

### Fixed

- Fixed AgX and ACES tonemap enum ordering, sky-depth Radiance Cascades leakage, `Scene::Rect`
  depth propagation, steady-state heap allocations in `PsxPrimEmitter::FlushToMeshDraws`, and
  duplicate helper and nesting regressions flagged by static analysis.

## [1.1.0] - 2026-12-29

### Changed

- **Architecture, HAL, and module boundaries**
  - Tightened CMake target visibility (`PUBLIC` to `PRIVATE`) and verified every public header
    compiles standalone (`make headers`).
  - Consolidated OS-specific adapters under `engine/platform/{linux,macos,android,posix,win32,emscripten,stub}/`,
    unified software RHI backends (`null` and `webgl2`), and merged `pack` and `pack_planner`
    inside `engine/modding/`.
  - Split oversized files across `engine/`, `sdk/`, `hosts/`, and `games/bof3/` into smaller
    single-responsibility translation units, cutting files over 500 lines from 77 down to 27 while
    removing 44,942 net lines of dead code, duplicated boilerplate, and orphaned fixtures.
  - Replaced heap-allocated and virtual hot-path wrappers (`SHA256Hasher`, `LRUHashTable`,
    `RewindBuffer` snapshots, `EventBus` dispatch) with inline and dense-map implementations,
    cutting LRU cache lookup instructions by 22% with zero regressions across all release
    benchmarks.
- **Build, tests, and documentation**
  - Aligned `Makefile` Docker builds to `make docker-build TARGET=linux-gcc`, preferred plain `.zip`
    mod packs with optional legacy `.pk4` read fallback, simplified regex rules in
    `cmake/CheckLayerHygiene.cmake` and `rules/ast-grep/no-game-leaks-in-engine.yml`, and expanded
    `README.md` contributor credits.
  - Consolidated test fixtures into `tests/fixtures/test_helpers.hpp` and merged redundant test
    suites, cutting test code by 42.9% (-21,660 lines) while keeping all 42 dev and 34 ASan test
    targets passing.
  - Rewrote all 14 documentation files in plain language with up-to-date paths, targets, and
    regenerated dependency graphs.

### Fixed

- Fixed uninitialized struct tail-padding bytes in `renderer_draw_post.cpp` lighting/shadow
  hashing, a dangling `string_view` in `battle_menu.cpp`, `noexcept` exception escapes in combat
  resolvers, and all 716 `clang-tidy` findings across modified production and test files.

## [1.0.0] - 2026-12-28

### Added

- **First stable OpenBOF 1.0.0 release**
  - Ships the clean-room C++23 `SlotMap` engine, C11 `openbof_ffi` SDK with Studio override pack
    export, Factorio-style 3-stage Luau modding, networking, and per-OS platform isolation.
  - Ships the unified Slang 2026 SPIR-V 1.3 world lighting, weather, GI, PBR, water, and
    light-reactive character shadow pipeline, backend-agnostic `IOverlayHost`, TTF/OTF fonts with
    live controller and keyboard glyph auto-switching, adaptive frametime pacing, and SIMD
    micro-kernels.
  - Ships the complete Breath of Fire III reimplementation with 1:1 classic defaults, opt-in modern
    enhancements, and Dragon Trial scaling.

### Changed

- **Release**
  - Promoted OpenBOF from `1.0.0-rc.4` to stable `1.0.0` (`OPENBOF_VERSION_PRERELEASE=""`) and
    enabled stable `v1.0.0` release publishing in `.github/workflows/release.yml`.

## [1.0.0-rc.4] - 2026-12-28

### Added

- **Engine and renderer**
  - Added adaptive frametime pacing, handheld/iGPU `R11G11B10Float` HDR targets, and Dragon AP
    `FormReverted` handling (`#227`).
  - Added networking, Factorio-style 3-stage Luau modding, Editor FFI, Slang 2026 SPIR-V 1.3
    shaders, and expanded Breath of Fire III parity (`#230`).
  - Added C11 Studio override pack export (`engine_editor_export_override_pack`), TTF/OTF font and
    button glyph support, and context-aware overlay visibility (`#232`).
  - Added a backend-agnostic overlay host (`IOverlayHost`/`OverlayHost` encapsulating RmlUi),
    unified world lighting/weather/GI/PBR/water and light-reactive character shadows, and live
    controller/keyboard glyph auto-switching (`#233`).

### Changed

- **Architecture and platform**
  - Replaced ECS with the `SlotMap` runtime, absorbed client subsystems, and completed the OpenBOF
    v1 architecture across `engine/`, `sdk/`, `games/bof3/`, and `hosts/` (`#228`, `#229`).
  - Moved OS adapters into per-OS platform folders
    (`engine/platform/{linux,macos,android,posix,win32,emscripten,stub}/`), pruned low-value tools
    and tests, and consolidated `core::` primitives (`#231`).
  - Isolated `toml++` and `yyjson` codecs behind engine wrappers and deduplicated geometry and
    endian primitives (`#232`).

### Fixed

- **UI and hygiene**
  - Fixed UI layout alignment issues across overlays and menus (`#232`) and added permanent layer
    hygiene guards (`#231`, `#233`).

## [1.0.0-rc.3] - 2026-12-27

### Fixed

- **Engine and CI**
  - Replaced ternary `std::optional<std::string_view>` initialization in
    `engine/modding/data_loader.cpp` with explicit null checks to avoid GCC 14 `-O2`
    `-Wmaybe-uninitialized` false positives.
  - Passed `-DENABLE_STRICT_WARNINGS=OFF` to the release packaging configure step in
    `.github/workflows/release.yml` while keeping `-Werror` strict on PR CI (`check.yml`).

## [1.0.0-rc.2] - 2026-12-27

### Fixed

- **Engine**
  - Stored `EntityView` by value inside `EntityEachRange` returned by `EntityView::each()` in
    `engine/sim/entity_store.hpp`, eliminating a dangling pointer to temporary `EntityView` objects
    in range-for loops under GCC 15 `-O2 -Werror=dangling-pointer=`.

## [1.0.0-rc.1] - 2026-12-27

### Added

- **Engine and SDK**
  - Completed the clean-room C++23 v2 engine architecture with `SlotMap`-backed `sim::EntityStore`,
    strict downward layering (`engine/{core,sim,rhi,platform,client,modding}`, `sdk/`, `games/bof3/`,
    `hosts/`), verified interface header sets (`CMAKE_VERIFY_INTERFACE_HEADER_SETS`), and portable
    C11 ABI (`openbof_ffi`).
  - Added virtual-memory arenas (`VirtualArena`, 2-slot thread-local `ScopedScratch`, bounded
    `ArenaResource`) and eliminated steady-state per-frame heap allocations across UI batching,
    frame graph, and scene rendering.
  - Added runtime-dispatched bit-exact SIMD micro-kernels (SSE2, SSSE3, AVX2, NEON, WASM SIMD128)
    for SPU ADPCM/Gaussian/Studio HD audio mixing, MDEC 2D IDCT, pixel unpacking, and batch math.
  - Added `Hd2dPresetId::Diorama` (`--preset diorama`, `--diorama`), `--reduced-motion`, and
    `--flash-reduction` accessibility options (honored even in `--vanilla` mode), plus friendly
    gamer-first CLI flags across `openbof` and `openbof-launcher`.
  - Added `tools/package_linux.py` staging for `bin/openbof-launcher` alongside `bin/openbof`,
    `bin/host_headless`, `lib/game.so`, `lib/bof3_importer.so`, and standalone SDK examples.
- **Game and modding**
  - Delivered the full Breath of Fire III reimplementation with pure 1:1 classic defaults
    (`ScaleCurve::Off`, `party_limit = 3`, `GameplayFixes::Classic()`, modern overlays opt-in)
    while removing fixed PS1 ceilings (64-bit stats/HP/AP/currency, uncapped party/level/enemy
    packs).
  - Separated opt-in enhanced features into `games/bof3/extras/` (achievements, quick/auto-save,
    toggleable `GameplayFixes`, diegetic 35-boss walk-in Dev Room, ScenePhase-gated HUD overlays)
    and modernized `games/bof3/story/` with data-driven typed IDs, waypoints, fluent action
    builders, and overrideable registries.
  - Wired `sim::scaling` (Dragon Tier 0 to 20, five overlapping curves, adaptive encounter packs,
    anti-sponge regen, unified physical/INT crit catch-up, round-idempotent `DragonApTurnState`,
    and JRPG-adapted Dragon Trial Director with TOML codec) into live battle simulation.

### Changed

- **Build and release**
  - Simplified CMake presets to `linux-dev`, `linux-release`, `linux-asan`, `linux-tsan`,
    `macos-*`, `windows-*`, and `wasm`, with `wild` linker, thin archives, PCH, and `ccache`
    auto-wiring.
  - Updated `CMakeLists.txt` and `.github/workflows/release.yml` to support SemVer prerelease
    identifiers (`OPENBOF_VERSION_PRERELEASE`) for release candidates ahead of v1.0.0 sign-off.

### Fixed

- **Renderer and RHI**
  - Targeted Vulkan 1.1 / SPIR-V 1.3 (`shaderc_env_version_vulkan_1_1`) in `ShaderCache` and bumped
    cache format version to `3` for broad Vulkan 1.1+ and SwiftShader compatibility.
  - Added SwiftShader detection and `max_texture_dim` (`8192` on SwiftShader, `16384` default) with
    `CreateTexture` bounds checks and proportional `ClampRenderExtentToLimit` clamping.
  - Hardened failed render-target recovery (`RetireHdrTargets`, `RetireOffscreenTargets`,
    `Texture::resize` state reset, single-attempt HDR failure latch with graceful LDR fallback, and
    command-list submit-leak prevention).
- **Gameplay**
  - Cleared stale spell VFX programs on plain Attack, Defend, and Item turns in battle execution.
  - Reset transient scenario busy flags and queued actions on `SceneHost::RestoreSnapshot`.

## [0.2.4] - 2026-12-23

### Fixed

- **Game**
  - Replaced the temporary `std::vector` copy inside `bof3::detail::UniqueIds` with a zero-allocation
    `noexcept` pairwise scan in `games/bof3/include/bof3/party_state.hpp`, avoiding a GCC 15
    `-O3` `-Werror=free-nonheap-object` failure on Ubuntu 26.04 release builds.

## [0.2.3] - 2026-12-23

### Fixed

- **Engine**
  - Guarded `simdjson::dom::element_type::BIGINT` behind a dependent C++23 `requires` check in
    `engine/base/src/io/json_parse.cpp` so builds succeed cleanly on both older `simdjson`
    releases (such as Ubuntu 26.04 `libsimdjson-dev`) and `simdjson` 5.x.

## [0.2.2] - 2026-12-23

### Added

- **CI**
  - Added automated Linux x64 release packaging workflow (`.github/workflows/release.yml`) on
    `ubuntu-26.04` for version tags (`v*`) and `workflow_dispatch`, validating `CMakeLists.txt` and
    `CHANGELOG.md`, running `tools/package_linux.py --game`, verifying `SHA256SUMS.txt`, and
    creating a draft GitHub Release with extracted notes.

### Changed

- **Game**
  - Updated the five overlapping scaling formula profiles (`Classic` through `Overdrive`) and
    `kDefaultPartyEdgePct = 10` in `games/bof3/include/bof3/systems/enemy_encounter_tier.hpp` with
    recalibrated curve tuning, updating the matching expectations in
    `games/bof3/tests/enemy_scaling_test.cpp`.

## [0.2.1] - 2026-12-23

### Fixed

- **Game**
  - Synced enemy scaling parity constants in `games/bof3/include/bof3/systems/enemy_scaling.hpp`
    (`kEnemyHpCap = 32767`, `kEnemyApCap = 32767`, `kOpposedAnchor = 120.0`,
    `kMaxTriageUrgencyPct = 15`, `kDefaultBreathHpSoftCap = 1200`,
    `kOverdriveBoostBonusPct = 20.0`, and `kMaxDifficultyRewardPct = 124`).

### Changed

- **Engine**
  - Removed private workspace links and internal sibling path references from `README.md`,
    `docs/README.md`, and `docs/AGENTS.md`.
  - Replaced prose em and en dashes with ASCII punctuation and cleaned documentation under `docs/`.

## [0.2.0] - 2026-12-23

### Added

- **Game**
  - Added five selectable enemy scaling formulas (`Classic`, `Balanced`, `Dynamic`, `Tactical`, and
    `Overdrive`), an optional non-stacking heroic boost toggle (`HeroicBoostActive`), boss scaling
    modes (`Native` default, `LevelMatched`, and `TieredBosses`), and encounter pack-size scaling
    (`Off` default, `Subtle`, `Balanced`, `Swarm`, and `Adaptive`, random normal encounters only).
  - Verified all 56 retail encounter classifications and expanded `EnemyId` overrides across
    `ScriptedEvent`, `MiniBoss`, `MajorBoss`, and `SuperBoss` tiers (with `ScriptedEvent`
    encounters taking precedence over `enemy_type`), plus `EnemyFamily` matching (`None`, `Dragon`,
    `Demon`).
  - Added `HitChanceMode`, `EvalReviveHitChancePct` (`100%` in Modern/Lucky/scaling, `75%` retail
    default), `EvalStatusAbilityHitChancePct` (smooth opposed-INT `[35%, 95%]`, `100%` helpful
    allies, `0%` immune), and `EvalStatChangeDelta` (buffs capped at `+50`, debuffs capped at `-30`
    normal / `-22` boss with `0.70` boss factor).
  - Synced full-spectrum `ScalingFormulaProfile` fields across all five curves (`player_growth_pct`,
    `enemy_stat_mult` with damped Defense, `enemy_reward_mult`, `item_effect_mult`,
    `weapon_effect_mult`, `buff_max_bonus_pct`, `debuff_ratio_scale`, `hit_evade_bias_pct`,
    `status_hit_bias_pct`, `stat_leverage_mult`, `regen_mult`, and `percent_hp_bonus_pct`),
    `ScalePlayerLevelUpGain`, `ItemUseSource`, and party `PercentHp` scaling.
  - Synced restrained Modern/Lucky RNG bonuses (`Hit +2/+4`, `Evade +2/+4`, `Status +4/+7`,
    `SpellCrit +2/+4`, `LuckyExtraEdge +2`) and `EvalDynamicDifficultyCoupling` (`growth +4%`,
    `heal/item +24%`, `buff +12%`, `regen +20%` caps at positive Dragon Trials).
  - Added `PartyChangeMode` (`Off`, `AnywhereJoined`, `AnywhereAll`), `CanSwapPartyMember`, and
    `SwapPartyMemberAnywhere` with optional VFS sprite and palette reload probing.
  - Finalized orthogonal scaling defaults (`#189`): `boss_pressure_mul`
    (`1.00/1.00/1.00/1.04/1.06`), `enemy_stat_mult` (`1.00/1.00/1.00/1.03/1.05`), Tiered-only boss
    trial bonuses (`+0.012` HP / `+0.006` core), `Adaptive` pack scaling as the sole pack-size knob,
    pack-only `EvalEncounterDifficultyPct` (`+6%` per extra pack, `124%` cap), and
    `ResolvePartyAvgLevelForWorldTier` threading across stat, ability, heal, and reward requests.
  - Added unified physical and spell critical hit feedback (flash, banner, camera punch, and audio
    cue `AudioCueKind::CritHit`, deduplicated per cast) and Defend damage halving in
    `BattleController`.
- **Engine**
  - Added VFS-backed `version = 1` TOML localization loading (`[strings]`, `[game.*]`, `[master]`,
    and `[area]` with layer precedence), Unifont `.hex` bitmap font loading, TTF/OTF fallback
    metadata, and atomic VFS hot-reload (`ComputeVFSFingerprint`, `LoadFromVFS`, `PollVFSReload`).
  - Added `LocalizationCatalog::LoadLanguagePackFromVFS` (mirroring the `languages.pk4` layout
    under `assets/localizations/<code>.toml`, `assets/localizations/<code>/*.toml`, and optional
    `.hex` bitmap fonts), ten typed semantic lookup helpers (`ResolveItem` through `ResolveArea`),
    session-scoped `LocalizationCatalog` auto-loading and `DialoguePreview` fallback wiring, and
    the default English pack (`games/bof3/packs/languages/en.toml` and `en/game_data.toml`).
  - Added seven additive C11 functions to the editor host ABI (`sdk/ffi/include/openbof/editor_host.h`)
    while leaving all 21 ABI v1 functions and struct layouts unchanged: `openbof_editor_exec_script`,
    `openbof_editor_spawn_entity`, `openbof_editor_destroy_entity`, `openbof_editor_load_scene`,
    `openbof_editor_get_state_json`, `openbof_editor_set_state_json`, and
    `openbof_editor_set_time_scale` (`[0.0, 16.0]`), covering 12 runtime state domains (`party`,
    `battle`, `inventory`, `scaling`, `atmosphere`, `flags`, `dialogue`, `shop`, `encounters`,
    `camera`, `audio`, and `locale`).

### Changed

- **Engine**
  - Consolidated fragmented doctest executables (`34 -> 18` in `linux-dev`) and CTest fan-out
    (`213 -> 32`) into cohesive per-module suite executables while preserving all `979` doctest test
    cases: merged 11 client allocation tests into `engine_client_alloc_tests`, 3 sim allocation
    tests into `engine_sim_alloc_tests` using the shared `fixtures::AllocationCounter`, folded
    `base_io_tests` into `engine_base_tests`, folded `audio_test.cpp` into `engine_client_tests`,
    and merged `sdk_modding_data_tests` and `sdk_modding_package_tests` into `sdk_modding_tests`.
  - Updated `Makefile` targets (`test-rpi3`, `test-steamdeck`, `tsan`) to invoke consolidated suite
    binaries with `--source-file` filters.
  - Standardized VFS method casing on `LocalizationCatalog` (`ComputeVFSFingerprint`,
    `LoadFromVFS`, `LoadLanguagePackFromVFS`, `PollVFSReload`).
- **Game**
  - Removed 8 unreferenced duplicate exponent aliases (`kBoss*Exponent` in `world_tier.hpp` and
    `kEnemyIntExponent` in `enemy_scaling.hpp`).

### Fixed

- **Game**
  - Fixed Dragon form AP upkeep so it subtracts AP once without unsigned underflow and runs strictly
    before turn-end AP regeneration; AP regen is skipped when a party member is mid-revert.
  - Replaced zero-padding fallback reinforcement placement with strict grid breathing room and
    isometric camera-ray visual separation, scanning unused retail formation slots before spiraling
    and falling back to smaller or different normal area companions (skipping rather than overlapping).
  - Recalibrated enemy scaling with piecewise effective growth levels (`EvalEffectiveGrowthLevel`),
    lowered tier exponents (`Normal` HP `1.08` through `SuperBoss` HP `1.20`), gentler Dragon Trials
    with separate `def_mul`, post-99 logarithmic progression, Tiered-only boss trial bonuses
    (`+0.012` HP, `+0.006` core per tier), and `1.03` non-stacking heroic boost pressure.
  - Capped enemy opposed-stat modifiers at `100%` for physical/hybrid attacks and `112%` for
    magic/dragon/drain while keeping downward mitigation intact.
  - Unified physical hit, 2RN above-50% smoothing, and evasion formulas (`EvalTrueHitAboveHalf`,
    `EvalPhysicalHitChancePct`, `EvalPhysicalEvadeChancePct`) and fixed `ModernRules::CheckHit` so
    player evasion is never halved (adding `IBattleRules::CheckHitWithAttacker`).
  - Unified `EvalAnchoredLevelRatio` across all five curves on `EvalEffectiveGrowthLevel` and kept
    area transition loading (`loading_ticks = 0`) and camp rendering neutral by default.

## [0.1.0] - 2026-12-23

### Added

- **For Players**
  - Added the 17-mode `bof3::GameMode` runtime loop (`Title`, `StartMenu`, `ContinueLoad`,
    `NameEntry`, `Config`, `AreaLoading`, `Field`, `Dialogue`, `FieldMenu`, `BattleTransition`,
    `Battle`, `BattleVictory`, `WorldMap`, `Camp`, `Shop`, `Inn`, `GameOver`) with Save v2
    round-trip and `ReloadHeader` v5 hot-reload persistence (`#181`, `#185`).
  - Added opt-in battle turn HP/AP regeneration (`kTurnRegenBaseBp = 200u`,
    `kTurnRegenApBaseBp = 225u`), boss core target protection (`IsBossCoreBlocked`), side-channel
    spell critical hits (`EvalSpellCritChancePct` and 1.5x `ApplySpellCritDamage`), Examine learn
    pity sync, battle damage FX queueing, and retail formation and reinforcement spacing
    (`s_EncounterEnemyOffsets`, `s_EncounterSpawnOffsets`, `scroll_dir` rotation, two-pass reach
    clearance, no force-spawn) (`#182`).
  - Added field locomotion, uncapped `FieldPartyChain` breadcrumb trails, ladder climb and 5-step
    leader switch modes, opt-in field step HP/AP regeneration (`25u/800u` HP, `20u/550u` AP), the
    `MovieController` state machine (`Idle`, `Playing`, `Skipped`, `Completed`, `Unavailable`) with
    graceful startup and new-game fallback when no disc movie is mounted, and unbounded area ID
    transitions (`#183`, `#185`).
  - Added dialogue session handling with facial rig hooks, a `Classic`/`Modern` UI bridge with a
    disabled zero-cost path, and typed audio cues (`BattleStart`, `BattleVictory`, `DoorWarp`,
    `AreaLoaded`, `MovieSkip`, `GameOver`) with no SDL3 linkage (`#184`, `#185`).
  - Added multi-device widescreen detection (`client::DetectWidescreenLayout`) with exact rational
    safe-area mapping, PAR support, a deadzone above `4:3`, centered `21:9` `hud_safe_rect`, hybrid
    Hor+/Vert+ FOV projection, and live HiDPI, safe-area, and orientation tracking (`#178`).
  - Added empirical SDL 3.4 Vulkan four-profile feature ladder negotiation, GPU capability tiers,
    five-level lighting and AO with four-level experimental FX, six-tab overlay alignment, and the
    playable WebAssembly folder picker (`#161`, `#162`).
- **For Developers**
  - Added the shared git-cliff configuration and changelog baseline.
  - Added the 29 next-gen engine systems (`#164` through `#170`): normal, roughness, emissive, and
    ORM material maps; `DirectionalLight`; `ShadowAtlas`; Virtual Shadow Maps; five-level Radiance
    Cascades GI; volumetric scattering; L2 SH Sky Light with occlusion; lightmaps; depth of field;
    screen-space FX; `FrameGraph` dead-pass culling and aliasing; `DrawBatcher`; linear sampler
    anisotropy clamping; async compute seam; GPU particles; shallow-water and Eulerian fluid
    simulations; HDR smoke and fire simulation; trauma-squared camera shake; ADSR haptics;
    zero-alloc `BehaviorTree` and `Blackboard`; hierarchical state machines (HFSM); skeletal glTF
    2.0 and Rig2D loading with two-bone IK and `AnimGraph`; XPBD cloth; facial animation; and UI
    visual hierarchy, optical alignment, and WCAG AA validation.
  - Added the zero-alloc combat and action ticket coordinator (`sim::TicketCoordinator`) with typed
    extensible pools, AI Director intensity pacing, starvation fairness, deterministic tie-breaking,
    preemption, and `BehaviorTree`/`Blackboard` integration (`#171`), wired into `games/bof3/`
    alongside `bof3::DialogueFacialBridge` and `UIScreenValidator` with `--safe-inset-*` sync
    (`#174`).
  - Added the pay-only-for-what-you-use `client::NextGenPipeline` coordinator with lazy
    `std::unique_ptr` ownership, bitmask gating, single-branch early-outs, and zero steady-state
    allocations (`#173`).
  - Added `engine/base/constants.hpp` with shared named `constexpr` constants and unit tests for all
    11 functions in `games/bof3/include/bof3/rpg_formulas.hpp` (`#175`, `#176`).

### Changed

- **For Players**
  - Lowered all 10 enemy and boss combat scaling exponents by 10% in `enemy_scaling.hpp` and
    `world_tier.hpp` (regular `1.17 / 0.95 / 0.97 / 0.58 / 0.81`, boss
    `1.30 / 1.04 / 1.04 / 0.65 / 0.90`; EXP `2.00` and Zenny `1.60` unchanged) (`#181`).
- **For Developers**
  - Completed cleanroom cutoff and codebase polish (`#163`, `#172`, `#176`, `#177`): standardized on
    PascalCase naming (`#157`), eliminated magic numbers across engine and SDK (`#159`, `#160`),
    grouped scattered mutable globals into state structs (`#175`), refactored `rpg_formulas.hpp`
    with named constants and a lookup table (`#176`), split `skeletal_rig.cpp` below 300 lines
    (`#177`), cleared `lizard -w` warnings, kept production files below 300 lines (excluding the
    frozen C11 ABI header), and cleared `TODO`/`FIXME`/`STUB`/`HACK`/`XXX` markers.
  - Stabilized sanitizer and debug wall-clock test budgets in `advanced_render_test.cpp` and
    `luau_mod_test.cpp` (`#177`, `#178`).
  - Replaced redundant boolean fields on `client::WidescreenLayout` with `constexpr` query methods
    derived solely from `AspectClass` (`#180`).
  - Verified unit and decoder coverage across all game subsystems pending interactive `BOF3_DISC`
    verification (`#181`, `#185`).
  - Updated active architecture and modding docs to drop stale sandbox references and match
    PascalCase naming (`#172`, `#177`).

### Removed

- **For Developers**
  - Removed `games/bof3/include/bof3/domain/scenario/chapter_stub.hpp` and the hardcoded Dauna Mine
    Chrysm crystal placement hack in favor of data-driven area placements (`#181`).
  - Removed legacy PS1/LP64 byte-offset headers and transition-only tests (`#163`, `#176`).
  - Removed remaining `games/sandbox/` and `mods/dev-gym/` remnants and dead `unlock_sandbox_kit`
    fields while keeping Luau VM `luaL_sandbox` security (`#172`).

[0.1.0]: https://github.com/raulcorreia7/openbof3/releases/tag/v0.1.0
[0.2.0]: https://github.com/raulcorreia7/openbof3/compare/v0.1.0...v0.2.0
[0.2.1]: https://github.com/raulcorreia7/openbof3/compare/v0.2.0...v0.2.1
[unreleased]: https://github.com/raulcorreia7/openbof3/compare/v0.2.1...HEAD
