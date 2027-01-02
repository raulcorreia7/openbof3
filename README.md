# OpenBOF

OpenBOF is a C++23 game engine, public SDK, and native Breath of Fire III implementation
(`MITNC-1.0`, based on CC0 `bof3-decomp` and `bof3-enhanced`). It stores game state in plain value
structs and `core::memory::SlotMap` tables driven by `sim::SimRuntime`, with Luau `0.751`
scripting, RmlUi `6.3` interfaces, and SDL3 windowing and audio. OpenBOF removes PlayStation
hardware limits in native C++23 (with an opt-in `vanilla_caps` pack for original PlayStation
limits) and loads game assets at runtime from the user's legally obtained retail PlayStation disc
image or extracted disc folder; no copyrighted assets or retail binaries ship here.

## Visual previews

All captures below are rendered directly from the native engine with user-supplied retail disc
assets (`bof3-previews`, commit `f261c72`):

| Cedar Woods (widescreen and HD-2D shadows)                                                                                                                                                   | Battle arena (actor pigment protection and lighting)                                                                                                                                                    |
| -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| ![Cedar Woods widescreen preview](https://raw.githubusercontent.com/raulcorreia7/bof3-previews/f261c72/public/previews/openbof3-v141-production-hardening/after/cedar-woods-widescreen.webp) | ![Garr vs Angler battle preview](https://raw.githubusercontent.com/raulcorreia7/bof3-previews/f261c72/public/previews/openbof3-v141-production-hardening/after/garr-angler-kyrie.webp)                  |
| **Myria Station (emitter lighting and HDR bloom budget)**                                                                                                                                    | **Native RmlUi overlay (live UTF-8/CJK Japanese localization)**                                                                                                                                         |
| ![Myria Station lasers preview](https://raw.githubusercontent.com/raulcorreia7/bof3-previews/f261c72/public/previews/openbof3-v141-production-hardening/after/myria-station-lasers.webp)     | ![RmlUi classic Japanese localization preview](https://raw.githubusercontent.com/raulcorreia7/bof3-previews/f261c72/public/previews/openbof3-v141-production-hardening/after/rmlui-classic-ja-mod.webp) |

## Start without a disc

Run `make sdk` for a relocatable Linux headless host and Game SDK in `build/sdk`. The
[SDK guide](sdk/abi/README.md) shows how to build a standalone C or C++ module, embed the engine,
or reuse gameplay rules. For the engine, SDK, and example without the game or graphics
dependencies, configure `linux-release` with `-DENGINE_BUILD_BOF3=OFF -DENGINE_BUILD_CLIENT=OFF`.

Run `make gameplay` for the independent C++23 rules library. Link
[OpenBOF::Gameplay](sdk/abi/README.md#standalone-gameplay-rules) for stats, combat, and field
rules. This target uses CMake, Ninja, a C++23 compiler, and cppcheck. It installs the library,
builds an external consumer, and runs the benchmark.

The [portable plugin examples](sdk/abi/README.md#input-drawing-and-state) run with the two
installed C headers. The graphical package includes both compiled modules and their source. Try the
paddle match with `bin/openbof --standalone --game ./lib/libexternal_game_cpp.so` from the
extracted directory.

## Play on Linux

Pass a directory with one USA CUE alongside its BIN tracks, the CUE itself, Track 1 BIN, or an
extracted disc root. The [campaign](docs/architecture/client.md) loads retail disc assets at
runtime into the native C++23 engine. No disc assets ship here.

```sh
make build
build/linux-dev/bin/openbof \
  --disc "$HOME/Downloads/Breath of Fire III (USA)" \
  --save-dir "$HOME/.local/share/openbof-saves" \
  --widescreen on \
  --preset balanced \
  --difficulty balanced \
  --dragon-tier 0 \
  --fps 60 \
  --vsync adaptive
```

You can also launch directly through Make with
`make run DISC="/path/to/game.cue" ARGS="--widescreen on --fullscreen"`. For CI or shell scripts,
`BOF3_DISC` (Make) and `ENGINE_DISC` (direct binary) remain available as fallbacks, and explicit
CLI flags always win. Press T to skip the opening, use WASD or arrows to move, Enter to confirm and
Escape to go back. See the [control map and CLI reference](docs/architecture/client.md) for all buttons and
flags.

Run the [mod menu example](docs/MODDING.md#try-a-live-mod) to try live controls. F10 opens the
menu. Ctrl+F6 reloads the selection, including scripts, UI and shaders. A failed reload keeps the previous selection.
Restart after changing [campaign archives](docs/architecture/modding-and-assets.md#replace-emi-data-in-a-campaign).

| Command             | Result                                                                                                                          |
| ------------------- | ------------------------------------------------------------------------------------------------------------------------------- |
| `make build`        | Build the playable SDL GPU game (`openbof`, `openbof-launcher`, `bof3_game`, `bof3_importer`) for `PRESET` (`linux-dev`).       |
| `make dev`          | Build the fast `linux-dev` preset (`openbof`, `host_headless`, modules, tests).                                                 |
| `make game`         | Build the optimized release game client (`linux-release`).                                                                      |
| `make run`          | Start the native game. Add `ARGS="--profile /path/to/profile"` for separate saves.                                              |
| `make run-dev`      | Launch the `linux-dev` client in `--dev-mode` with `DISC` or `BOF3_DISC`.                                                       |
| `make dev-hot`      | Watch game code, shaders, UI and mods while [running the client](docs/architecture/client.md#reload-while-playing).             |
| `make extract`      | Verify your image and extract it to `build/disc/usa`. Existing files are checked and preserved.                                 |
| `make headless`     | Build `build/linux-dev/bin/host_headless` and modules (pass `CMAKE_ARGS="-DENGINE_RHI_BACKEND=null"` to build without SDL GPU). |
| `make run-headless` | Launch the headless simulation host (`build/linux-dev/bin/host_headless`).                                                      |

Use Shift to dash, Tab for turbo, P to pause, Period to step and F12 to save a screenshot. See
[the pack examples](docs/architecture/client.md#configure-modern-rules-and-classic-caps) for
modern balance rules and classic limits, [menu labels](docs/architecture/client.md#change-menu-labels)
for localized commands, and [texture archives](docs/architecture/client.md#replace-textures)
for replacement textures.

On Linux, use a separate `--profile` directory for each simultaneous campaign. The game and
campaign libraries need a temporary directory that allows executable mappings. If your system
restricts `/tmp`, set `TMPDIR` to a private directory on a filesystem that permits them.

To change one disc asset, try the
[title palette mod](docs/architecture/client.md#recolour-the-title-palette). The example builds a
local pack from your extracted game.

For a loose-file copy, run `make extract` once (CHD input requires `chdman` on `PATH`) and then
`make run DISC=build/disc/usa`. `make distclean` removes the CMake preset directories and keeps
`build/disc` and `build/port`. A PC conversion's `game/DAT` files lack the original boot program
and disc layout. Select the directory containing the CUE instead.
[Disc layouts and source selection](docs/architecture/client.md#disc-sources) explains the
differences.

Each preset stores programs in `bin/`, libraries in `lib/`, test executables in `tests/`, and
screenshots in `captures/`. Run `make help` for the other targets. The
[architecture guide](docs/architecture/subsystems.md) records the runtime contracts and subsystem
boundaries.

### Package a local Linux build

For a local Linux bundle, run `make bundle` with `patchelf` on `PATH`. The output in
`build/openbof-linux` includes the client, native game module, retail importer, SDK, two external
examples, example mods, checksums, and a list of system libraries. Pass a new `BUNDLE_DIR` to
preserve an earlier build. Copy the entire directory to a compatible Linux system and follow
`README.txt`. Supply the original disc separately.

### Build requirements

On Arch, CachyOS, Debian 13, Fedora, or macOS, run these commands from this checkout. `make doctor`
runs a fresh configuration in a temporary directory, reports optional WASM tooling
(`emcc`/`emcmake`), and prints any missing packages. `make setup` asks the package manager to
install missing build dependencies (or prints Windows `vcpkg`/MSYS2 guidance) and configures the
selected preset. Use `make sync` to update submodules and verify vendored checksums. Use
`make run-dev` to launch the client in `--dev-mode` without a disc.

```sh
make doctor
make setup
make build JOBS=4
```

For cross-platform container builds, run `make docker-build TARGET=linux-gcc` (or `linux-clang`,
`linux-sdk`, `wasm`).

For the headless SDK alone, run `make sdk` (or pass
`CMAKE_ARGS="-DENGINE_BUILD_BOF3=OFF -DENGINE_BUILD_CLIENT=OFF"` to `make setup` or `make build`).
It requires neither the game module nor a disc.

The [vendored source libraries](third_party/vendor.toml) are pinned in Git. CMake and pkg-config
[discover installed libraries](cmake/SystemPackages.cmake) without fetching packages during a
normal build. Run `make vendors` to check the pinned files and license notices offline. For
optional upstream archive verification, see [source provenance](docs/PROVENANCE.md). To use an
existing local prefix, set `CMAKE_PREFIX_PATH` and `PKG_CONFIG_PATH`, then run `make doctor` and
`make build` directly.

Other Linux distributions need C++23, CMake 3.28 or newer, Ninja, Git, GNU binutils, Python 3.11 or
newer with PyYAML, pkg-config, spdlog, GLM, zlib, Zstd, opus, and dav1d. The graphical client adds
miniaudio, SDL3 with GPU support, a Vulkan driver, shaderc, HarfBuzz, and FreeType. Install
vorbisfile and opusfile for the corresponding miniaudio decoders. The
[setup script](tools/setup.sh) includes these optional libraries where applicable.

The default build produces the native C++23 `game.so` module, the `openbof-launcher` CLI profile runner
(`hosts/launcher/`), the Android JNI/SAF bridge (`hosts/android/`), and the optional
`bof3_importer.so` retail disc importer and C11 mount/decode provider (`tim`, `adpcm`, `xa`,
`mdec`). Retail disc decoding lives in `games/bof3/assets/formats/`, `games/bof3/assets/import/`,
and `sdk/ffi/`.

To build the modern module without the decomp or PsyZ checkouts, run
`make build CMAKE_ARGS="-DENGINE_BUILD_BOF3_DECOMP=OFF"`. The desktop host and Linux bundle
select `lib/game_modern.so`. For a client-free build, use a separate build directory and pass
your own disc to the headless host.

```sh
cmake --preset linux-dev -B build/native-headless -DENGINE_BUILD_BOF3_DECOMP=OFF -DENGINE_BUILD_CLIENT=OFF
cmake --build build/native-headless --target host_headless bof3_modules
build/native-headless/bin/host_headless --pack games/bof3/packs/base --disc "$BOF3_DISC" \
  --game build/native-headless/lib/game_modern.so --ticks 120
```

If startup reports incompatible campaign modules, run `make game` from the checkout root and check
that `LD_LIBRARY_PATH` does not point at an older campaign build. If disc verification fails, check
that the source is the USA PlayStation release (SLUS-00422).

## Dependency graph

See the [build graph](docs/architecture/subsystems.md#layer-dependency-graph) for the engine, SDK,
hosts, and loadable game modules. Run `make graph` to regenerate the diagrams from CMake.

## Check the build

Run these commands from the checkout root.

```sh
# Include the codec corpus when you have extracted the USA disc.
BOF3_DISC_DIR="$PWD/build/disc/usa" make test

# Configure, build, and run all tests (headless audio/display isolated)
make test

# Format check (clang-format, dprint, ruff)
make format CHECK=1

# Full static analysis gate (layer hygiene, ast-grep, docs links, ruff, clang-tidy)
make lint

# Run the headless test suite under ASan with leaks and UBSan, then separately under TSan
make asan
make tsan

# Run generated operation sequences, or replay a single trial
make fuzz
make fuzz DOMAIN=world SEED=1081 TRIALS=1

# Measure optimized engine paths and optionally a local pack
make bench
make bench ARCHIVE=/path/to/example.zip READERS=4

# Verify every public FILE_SET HEADERS header compiles standalone
make headers
```

`make asan` and `make tsan` use separate builds with the null renderer. Each sanitizer stops the failing test at the first error. The CI jobs run independently. Their QA reports count diagnostics from CTest and the nightly fuzz log. Missing logs block a passing report.

`make fuzz` runs 5,000 deterministic trials per available [domain](tests/properties) under the
sanitizers. The full build checks virtual files, pack ordering, world snapshots, EMI edits,
gameplay, and display output. Each trial starts from its own domain and seed. Failures print a
replay command. Ordinary CTest runs 50 trials per domain. These checks generate structured
operations and compare results with a reference model or an invariant.

`make bench` uses an independent release build. The optional archive measurement includes
decompression, CRC checks, reads, and a sampled checksum. It reports the median of nine runs after
warmup. The job pool limits parallel readers to the smaller of the file count and reported hardware
concurrency. Compare checksums and timings on the same machine and pack.

Set `BOF3_DISC` for the full suite to include the offscreen GPU input and screenshot test.

```sh
make test JOBS=4
```

### Fresh-clone reproducible gate

Verify the full engine, 4-plane simulation and view adapter (`bof3::view` and `ModernGameSession`),
Slang 2026 shaders, and static hygiene checks from a clean checkout with zero disc files required:

```sh
cmake --preset linux-dev
cmake --build --preset linux-dev -j 8
ctest --preset linux-dev -j 4 --output-on-failure
cmake --build --preset linux-dev --target slang_shaders -j 4
cmake -DROOT=. -P cmake/CheckLayerHygiene.cmake
python3 tools/check_docs.py
ast-grep scan
ripwire . --dead-code
```

With your own USA disc supplied via `BOF3_DISC`, run the 4-plane differential oracle suite
end-to-end:

```sh
BOF3_DISC="/path/to/your/disc" build/linux-dev/tests/bof3_view_modern_tests
```

See the [4-plane, hybrid 3D shadow, and PBR architecture guide](docs/architecture/modern-4plane-and-pbr.md)
for the shader contract, gap tracker, and privacy-safe capture commands.

## Architecture

| Layer                  | Directory                                                                             | Responsibility                                                                                                                                                                                                                                                                                                                                                                                                       |
| ---------------------- | ------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Engine Core & Platform | `engine/core/`, `engine/platform/`                                                    | Core libraries (`engine_scalars`, `engine_math`, `engine_paths`, `engine_primitives`, `engine_io`, `engine_archive`, `engine_platform_os`, `engine_platform`, `engine_platform_host`, `engine_core`): virtual filesystem mounts, ZIP reader, scoped memory arenas (`BasicArena<Storage>`, `SlotPool<T>`), `TLSFPool`, UTF-8 string utilities, `SHA256Hasher` (Wuffs), `SaveArchive`, job pool, RNG, and file parsers |
| Engine Sim & Modding   | `engine/sim/`, `engine/modding/`                                                      | `sim::SimRuntime` with `core::memory::SlotMap`, `PhaseScheduler`, `RulePipeline`, `RewindBuffer` (Zstd), `sim::scaling`, `GameHost` for C++ module reload, `LuauHost` for scripts, deterministic 3D `PhysicsWorld`, and pack/modding host                                                                                                                                                                            |
| Engine RHI             | `engine/rhi/`                                                                         | SDL GPU renderer with `shaderc` SPIR-V (`engine_slang`), WebGL2 backend, offscreen readback, and swapchain output. The null backend serves headless tests.                                                                                                                                                                                                                                                           |
| Engine Client          | `engine/client/`                                                                      | `FrameGraph`, decoupled `60..240 Hz` interpolation, widescreen-aware `ViewportProjection`, lock-free 3D audio queue (`SoundWorld`, runtime SIMD + `SDL_AudioStream`), Flexbox UI + TOML UI + `client::settings::SettingsRegistry`, `client::ui::PageRegistry`, `client::VisualFxSystem`/`WeatherParticlePool`, `client::updater`, and 13-language HarfBuzz/FreeType text shaping                                     |
| Hosts                  | `hosts/client/`, `hosts/headless/`, `hosts/launcher/`, `hosts/android/`, `hosts/web/` | Interactive `host_desktop` (`--dev-mode` inspector, console, hot-reload, audio), SDL-free `host_headless` runner for CI, servers, and total conversions, `openbof-launcher` CLI runner, Android JNI/SAF bridge, and WebAssembly host                                                                                                                                                                                 |
| Public SDK             | [`sdk/abi/README.md`](sdk/abi/README.md)                                              | C11 ABI (`EngineServices` / `GameModuleApi`), C++23 `HostServices` view, `engine_editor_ffi` C11 ABI (`abi_version = 1`), `openbof_ffi` C11 ABI (`abi_version = 1`), `pack.toml` resolver, and optional game-independent `sdk/content/` contracts                                                                                                                                                                    |
| Games                  | `games/bof3/{assets,systems,data,sim,view,runtime,bridge}/`                           | Native C++23 4-plane BOF3 data, headless simulation, read-only view adapter (`bof3::view`, `ModernGameSession`), legacy bridge (`game.so`), and optional retail disc importer (`bof3_importer.so`). See [4-plane and PBR architecture](docs/architecture/modern-4plane-and-pbr.md).                                                                                                                                  |

## Documentation

Start with the [documentation index](docs/README.md) for engine contracts, the SDK, and benchmark
reports. The [modding guide](docs/MODDING.md) covers packs, scripts, and extensions. Check
[provenance](docs/PROVENANCE.md) for third-party dependencies. See the [changelog](CHANGELOG.md)
and [agent guide](AGENTS.md).

## Contributing and branch workflow

- Work in your own topic branch and Git worktree; never edit a shared `main` checkout directly.
- Keep boundaries explicit, interfaces shallow, modules small and cohesive, and subsystems
  replaceable at named seams. Model lifecycle with explicit state machines or data tables, validate
  extension points, use simple domain names without unnecessary `Bof3`/`BOF3_` prefixes, and test
  observable behavior deterministically.
- Prefer batched releases: accumulate user-visible changes and cut substantial releases when a
  meaningful batch is ready; avoid one-change minor or patch releases unless urgent (security, data
  loss, or a critical regression). Keep versions and changelogs coherent.

## Credits

OpenBOF builds on the Breath of Fire III decompilation, porting, and reverse-engineering work by
the BOF3 community:

- **Kevin Kline (`@kerokline`)**: 123 matching and Coord frame-analysis commits in `bof3-decomp`,
  Hide Painted Shadows contribution, and `BreathOfFire3PCPort`.
- **`masentow` (`@masentow`)**: 22 matching and naming commits across SLUS, battle, fishing,
  menus, shops, Fairy Village, scenarios, and areas, plus native port work.
- **Landon Hobbs (`@landonhobbs9-bit`)**: 14 commits and research on battle mechanics, stat and
  resistance tables, dragon transforms, skill learning, Influence and Examine flags, party spawn,
  and Myria Station.
- **Foundations and research**: `Xeeynamo/PsyZ`, `GlitchedDragon-dev/BoF3-Data-Doc`,
  `glitch-in-the-herring/bof3-notes`, and `abyssonym/vast_violence`.

## License

MITNC-1.0. See [LICENSE](LICENSE). Third-party dependencies keep their own licenses; see
[docs/PROVENANCE.md](docs/PROVENANCE.md) and [docs/notices/](docs/notices/).
