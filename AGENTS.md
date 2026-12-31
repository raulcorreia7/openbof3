# OpenBOF agent guide

OpenBOF is a C++23 engine (`engine/`, `sdk/`, `hosts/`) and an unlocked modern Breath of Fire III
reimplementation (`games/bof3/`). Read [llms.txt](llms.txt),
[docs/coding-style.md](docs/coding-style.md), and
[docs/architecture/engine-game-contract.md](docs/architecture/engine-game-contract.md) before
editing; see [docs/architecture/modern-4plane-and-pbr.md](docs/architecture/modern-4plane-and-pbr.md)
and [docs/MODDING.md](docs/MODDING.md) for rendering and modding internals.

## Architecture and engineering principles

- **Engine vs. game isolation:** Keep `engine/`, `sdk/abi/`, `sdk/content/`, `sdk/cpp/`, and
  `hosts/` strictly game-agnostic with zero BOF3 or OpenBOF branding tokens. EnTT is banned across
  the repository. Communicate across the engine/game boundary exclusively through the flat,
  versioned C11/POD ABI (`sdk/abi/`), preserving shared-library isolation (`bof3_game.so` and
  `host_headless` link cleanly without upward dependencies).
- **Shallow interfaces, deep implementations:** Favor narrow, cohesive module surfaces over wide
  helper sprawl. Keep function cyclomatic complexity at `CCN <= 15` (hard ceiling `< 25`), prefer
  stack or arena-backed storage over gratuitous heap churn, and never leave dead code behind.
- **Zero-sprawl ablation and native tools:** Actively delete redundant, low-value, or duplicate
  tests, scripts, and wrappers whenever touching an area. Use fast native tools (`rg`, `fd`,
  `ast-grep`, `ninja`, `ccache`, `mold`/`lld`, `CMake`, `Makefile`) and vetted third-party
  libraries over custom reimplementations. Keep `third_party/bof3-decomp` and `third_party/psyz`
  read-only; land retail fixes upstream first.
- **Language and WASM discipline:** Write engine and game code in strict C++23 (`-Werror`), mods
  and data scripts in `--!strict` Luau, and all browser code and tooling in strict TypeScript (zero
  tracked `.js`/`.mjs`). Enforce `-Wl,--fatal-warnings` on all Emscripten WASM links so C ABI
  signature mismatches fail the build immediately.
- **Scriptable dev runtime:** Route inspection and automation through `sim::DevCommandRegistry`
  using `--dev-script`, `--dev-ipc` (NDJSON stdin/stdout), `--dev-report`, and `capture_all_spells`
  for deterministic, data-driven diagnostics and spell verification.
- **Bounded caches and streaming:** Use `core::SieveCache` for bounded in-memory caches and
  `io::ChunkedRangeSource` for strict on-demand streaming so large assets stay memory-bounded on
  both desktop and WebAssembly hosts.

## Visual fidelity and modern craft

- **1:1 retail control (`--vanilla`):** Preserve bit-exact PS1 audio and 0-LSB retail color/framing
  under `--vanilla` as the permanent control baseline.
- **Hue-faithful modern craft:** Enforce exact IEC 61966-2-1 sRGB conversion (`<= 0.0001 LSB`),
  zero-toe neutral-shoulder tone mapping (`[0, 0.76]`), nearest-neighbor PS1 texel sampling, and
  PS1 ABR semi-transparent blending parity (`Additive`, `QuarterAdditive` at `0.25` alpha,
  `Subtractive`) bypassing opaque cave lighting and fog so spell VFX retain sRGB brilliance.
- **Crystal material craft:** Render crystals with subtle, reactive, strictly hue-locked
  purple/amethyst emission (`pigment / max(peak, 1e-4)` plus `0.30 Hz` `<10%` organic breathing,
  `hue delta <= 2 deg`, zero green/cyan tint or white blowout) paired with dielectric Fresnel sheen.
- **Full game UI port:** Port all original BOF3 UI, HUD, and menus 1:1 in behavior, look, sound,
  and feel (exact navigation, cursor cadence, authentic SPU menu SFX, real disc textures/CLUTs)
  with modern capabilities cleanly layered on top (`>= 4.5:1` contrast, `>= 18px` handheld,
  `>= 44px` touch).
- **3D scenes and real assets:** Use calibrated cascaded shadow maps (CSM) for outdoor scenes while
  keeping indoor caves neutral with zero cascades. Load real retail disc textures and geometry over
  placeholders at runtime, and never commit retail disc images, memory cards, or copyrighted bytes
  to Git (verified by `tools/check_release_assets.py`).

## Previewing changes and PR previews

- **Local Vulkan preview:** Run `make run-dev DISC="<USA disc or folder>"` (`openbof --dev-mode`
  for live inspection, `--capture-png` for stills, and `--pcm-out` for original engine audio
  capture).
- **Local WebGPU/WASM preview:** Build the `wasm` preset (`hosts/web/` and `web/`) and serve the
  staged root with COOP/COEP headers (`web/static-web-server.toml`), testing both standalone theater
  mode and `?embed=studio` mode.
- **Unified Studio preview:** Run `bof3 studio` or `bof3-studio-server` mounting the published
  `openbof3-web` image under `/engines/openbof3/`.
- **Pure-data `bof3-previews` tracks:** Author OpenBOF3 before/after tracks strictly as JSON and
  media data under `public/previews/<track>/`, `public/previews/catalog.json`, and `public/shorts/`
  with zero source edits in `bof3-previews` `src/`. Pair lossless VP8L WebP stills and 2x crops
  (`4:3` through `21:9`) with matched `>=1280x720`, `-movflags +faststart` H.264/AAC full-arc
  preview videos (`Before -> During -> After` with reactions, `~6-12s`, `<= 8 MB`) using original
  `--pcm-out`/`--audio-out` audio only (`-an` only if genuinely silent; zero GIFs and zero baked
  wipe bars). Never host previews in `bof3-status`.
- **PR previews:** Run `make preview-pr PR=<N>` in `bof3-previews` to build and validate pull
  request `<N>` locally before merging.

## Verification, worktrees, and delivery

### Mandatory verification gate

- Pass `make format CHECK=1`, `dprint check`, `make hygiene`, `python3 tools/check_docs.py`,
  `python3 tools/check_luau.py`, `python3 tools/check_vendor.py`, `ast-grep scan`, and
  `ripwire . --quality-delta` / `--dead-code` (zero new gating rows) before pushing.
- Run `make check-fast` for quick static checks; under parallel agents prefer `linux-dev`,
  `CHANGED=1` lint passes, and bounded `JOBS` to avoid memory contention.
- Verify `linux-dev`, `linux-release`, and `linux-asan` tests, `ldd`/`nm -D` shared-library
  isolation, `slang_shaders` compilation, and hardware Vulkan validation
  (`VK_LAYER_KHRONOS_validation`, `0` VUIDs) for rendering or shader changes.

### Workspace, branches, and engineering rules

- Never edit `main` directly. Use a dedicated topic worktree outside `/tmp`
  (`git worktree add ../openbof3-<topic> -b <topic>`) with `core.fsmonitor=false`, and remove the
  worktree after merge.
- Batch related changes into clean, consolidated PRs. Author commits as the repository owner only
  using Conventional Commits with zero AI co-author trailers, zero em/en dashes, and zero private
  paths or repository names.

### Proof for every pull request

- Use `## Summary`, `## Visual Proof`, and `## Verification`. Embed labeled Before/After images
  directly in the PR body, link the matching `bof3-previews` entry, and verify every media URL
  returns HTTP 200.
- Record both revisions, replay/input sequence, scene, settings, and capture timing, matching
  camera, frame, preset, and resolution across every pair. Label unchanged controls explicitly and
  report the measured result.
