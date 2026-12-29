# OpenBOF

An unshackled C++23 game engine, public SDK, standalone sandbox, and Breath of Fire III native refactor (`MITNC-1.0`, grounded in CC0 `bof3-decomp` and `bof3-enhanced`) built on a non-ECS architecture with `core::memory::SlotMap`, `sim::SimRuntime`, Luau `0.751`, RmlUi `6.3`, and SDL3. OpenBOF removes PS1 hardware limits in native C++23 (with an opt-in `vanilla_caps` pack for 1:1 classic parity) and loads game assets at runtime from the user's legally obtained retail PlayStation disc image or extracted disc folder; zero copyrighted assets or retail binaries ship here.

## Start without a disc

Run `make sdk` for a relocatable Linux headless host and Game SDK in `build/sdk`. The [SDK guide](sdk/abi/README.md) shows how to build a standalone C or C++ module, embed the engine or reuse gameplay rules. For the engine, SDK and example without the game or graphics dependencies, configure `linux-release` with `-DENGINE_BUILD_BOF3=OFF -DENGINE_BUILD_CLIENT=OFF`.

Run `make gameplay` for the independent C++23 rules library. Link [OpenBOF::Gameplay](sdk/abi/README.md#standalone-gameplay-rules) for stats, combat and field rules. This target uses CMake, Ninja, a C++23 compiler and cppcheck. It installs the library, builds an external consumer and runs the benchmark.

The [portable plugin examples](sdk/abi/README.md#input-drawing-and-state) run with the two installed C headers. The graphical package includes both compiled modules and their source. Try the paddle match with `bin/openbof --standalone --game ./lib/libexternal_game_cpp.so` from the extracted directory.

## Play on Linux

Pass a directory with one USA CUE alongside its BIN tracks, the CUE itself, Track 1 BIN, or an extracted disc root. The [campaign](docs/architecture/client.md) loads retail disc assets at runtime into the native C++23 engine. No disc assets ship here.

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

You can also launch directly through Make with `make run DISC="/path/to/game.cue" ARGS="--widescreen on --fullscreen"`. For CI or shell scripts, `BOF3_DISC` (Make) and `ENGINE_DISC` (direct binary) remain available as quiet fallbacks, and explicit CLI flags always win. Press Enter to skip the opening, arrows to move, Z to confirm, and X to cancel. See the [control map and CLI reference](docs/architecture/client.md) for all buttons and flags.

Run the [mod menu example](docs/MODDING.md#try-a-live-mod) to try live controls. F10 opens the menu. F6 reloads settings and scripts together. A failed reload keeps the previous selection. Restart after changing [campaign archives](docs/architecture/modding-and-assets.md#replace-emi-data-in-a-campaign).

| Command             | Result                                                                                                                          |
| ------------------- | ------------------------------------------------------------------------------------------------------------------------------- |
| `make build`        | Build the playable SDL GPU game (`openbof`, `openbof-launcher`, `bof3_game`, `bof3_importer`) for `PRESET` (`linux-dev`).       |
| `make dev`          | Build the fast `linux-dev` preset (`openbof`, `host_headless`, modules, tests).                                                 |
| `make game`         | Build the optimized release game client (`linux-release`).                                                                      |
| `make run`          | Start the native game. Add `ARGS="--profile /path/to/profile"` for separate saves.                                              |
| `make run-dev`      | Launch the `linux-dev` client in `--dev-mode` with `DISC` or `BOF3_DISC`.                                                       |
| `make extract`      | Verify your image and extract it to `build/disc/usa`. Existing files are checked and preserved.                                 |
| `make headless`     | Build `build/linux-dev/bin/host_headless` and modules (pass `CMAKE_ARGS="-DENGINE_RHI_BACKEND=null"` to build without SDL GPU). |
| `make run-headless` | Launch the headless simulation host (`build/linux-dev/bin/host_headless`).                                                      |

Use P to pause, Period to step, Left Shift to fast-forward and F12 to save a screenshot. See [the campaign examples](docs/architecture/client.md#change-escape-bonuses) for opt-in rules and [texture archives](docs/architecture/client.md#replace-textures) for replacement textures.

To opt into modern balance rules or strict classic console caps, try `make run ARGS="--mod games/bof3/packs/enhanced_modern"` or `make run ARGS="--mod games/bof3/packs/vanilla_caps"`. Omit both packs to run the uncapped C++23 defaults. To [change menu text](docs/architecture/client.md#change-menu-labels), try `make run ARGS="--mod games/bof3/packs/menu_labels"` and look for **Exit** on the Config screen.

On Linux, use a separate `--profile` directory for each simultaneous campaign. The game and campaign libraries need a temporary directory that allows executable mappings. If your system restricts `/tmp`, set `TMPDIR` to a private directory on a filesystem that permits them.

To change one disc asset, try the [title palette mod](docs/architecture/client.md#recolour-the-title-palette). The example builds a local pack from your extracted game.

For a loose-file copy, run `make extract` once (CHD input requires `chdman` on `PATH`) and then `make run DISC=build/disc/usa`. `make distclean` removes the CMake preset directories and keeps `build/disc` and `build/port`. A PC conversion's `game/DAT` files lack the original boot program and disc layout. Select the directory containing the CUE instead. [Disc layouts and source selection](docs/architecture/client.md#disc-sources) explains the differences.

Each preset stores programs in `bin/`, libraries in `lib/`, test executables in `tests/` and screenshots in `captures/`. Run `make help` for the other targets. The [architecture guide](docs/architecture/subsystems.md) records the runtime contracts and subsystem boundaries.

### Package a local Linux build

For a local Linux bundle, run `make bundle` with `patchelf` on PATH. The output in `build/openbof-linux` includes the client, native game module, retail importer, SDK, two external examples, example mods, checksums and a list of system libraries. Pass a new `BUNDLE_DIR` to preserve an earlier build. Copy the entire directory to a compatible Linux system and follow `README.txt`. Supply the original disc separately.

### Build requirements

On Arch, CachyOS, Debian 13, Fedora, or macOS, run these commands from this checkout. `make doctor` runs a fresh configuration in a temporary directory, reports optional WASM tooling (`emcc`/`emcmake`), and prints any missing packages. `make setup` asks the package manager to install missing build dependencies (or prints Windows `vcpkg`/MSYS2 guidance) and configures the selected preset. Use `make sync` to update submodules and verify vendored checksums. Use `make run-dev` to launch the standalone sandbox in `--dev-mode` without a disc.

```sh
make doctor
make setup
make build JOBS=4
```

For the headless SDK alone, run `make sdk` (or pass `CMAKE_ARGS="-DENGINE_BUILD_BOF3=OFF -DENGINE_BUILD_CLIENT=OFF"` to `make setup` / `make build`). It requires neither the game module nor a disc.

The [vendored source libraries](third_party/vendor.toml) are pinned in Git. CMake and pkg-config [discover installed libraries](cmake/SystemPackages.cmake) without fetching packages during a normal build. Run `make vendors` to check the pinned files and license notices offline. For optional upstream archive verification, see [source provenance](docs/PROVENANCE.md). To use an existing local prefix, set `CMAKE_PREFIX_PATH` and `PKG_CONFIG_PATH`, then run `make doctor` and `make build` directly.

Other Linux distributions need C++23, CMake 3.28 or newer, Ninja, Git, GNU binutils, Python 3.11 or newer with PyYAML, pkg-config, spdlog, GLM, zlib, Zstd, opus and dav1d. The graphical client adds miniaudio, SDL3 with GPU support, a Vulkan driver, shaderc, HarfBuzz and FreeType. Install vorbisfile and opusfile for the corresponding miniaudio decoders. The [setup script](tools/setup.sh) includes these optional libraries where applicable.

The clean tree builds the native C++23 `game.so` module, the slim `openbof-launcher` CLI profile runner (`hosts/launcher/`), the portable Android JNI/SAF bridge (`hosts/android/`), and the optional `bof3_importer.so` retail disc importer and C11 mount/decode provider (`tim`, `adpcm`, `xa`, `mdec`). Retail disc decoding lives solely in `games/bof3/assets/formats/`, `games/bof3/assets/import/`, and `sdk/ffi/`.

If startup reports incompatible campaign modules, run `make game` from the checkout root and check that `LD_LIBRARY_PATH` does not point at an older campaign build. If disc verification fails, check that the source is the USA PlayStation release (SLUS-00422).

## Dependency graph

See the [build graph](docs/architecture/subsystems.md#layer-dependency-graph) for the engine, SDK, hosts and loadable game modules. Run `make graph` to regenerate the diagrams from CMake.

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

# Run ASan, leak detection, UBSan and the threaded test selection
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

`make fuzz` runs 5,000 deterministic trials per available [domain](tests/properties) under the sanitizers. The full build checks virtual files, pack ordering, world snapshots, EMI edits, gameplay and display output. Each trial starts from its own domain and seed. Failures print a replay command. Ordinary CTest runs 50 trials per domain. These checks generate structured operations and compare results with a reference model or an invariant.

`make bench` uses an independent release build. The optional archive measurement includes decompression, CRC checks, reads and a sampled checksum. It reports the median of nine runs after warmup. The job pool limits parallel readers to the smaller of the file count and reported hardware concurrency. Compare checksums and timings on the same machine and pack.

Set `BOF3_DISC` for the full suite to include the offscreen GPU input and screenshot test.

```sh
make test JOBS=4
```

## Architecture

| Layer                  | Directory                                                                             | Responsibility                                                                                                                                                                                                                                                                                                                                                                                                                                              |
| ---------------------- | ------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Engine Core & Platform | `engine/core/`, `engine/platform/`                                                    | Unified targets (`engine_scalars`, `engine_math`, `engine_paths`, `engine_primitives`, `engine_io`, `engine_archive`, `engine_platform_os`, `engine_platform`, `engine_platform_host`, `engine_core`): virtual VFS mounts, ZIP reader, 5-tier arenas (`BasicArena<Storage>`, `SlotPool<T>`), `TLSFPool`, 4-tier UTF-8 strings, `SHA256Hasher` (Wuffs), `SaveArchive`, jobs, RNG, format adapters (PNG/QOI/KTX2/glTF/WebM/TOML/JSON/CSV/Markdown via `md4c`) |
| Engine Sim & Modding   | `engine/sim/`, `engine/modding/`                                                      | Non-ECS `sim::SimRuntime` with `core::memory::SlotMap`, `PhaseScheduler`, `RulePipeline`, `RewindBuffer` (Zstd), `sim::scaling`, `GameHost` for C++ module reload, `LuauHost` for scripts, deterministic 3D `PhysicsWorld`, and modding host                                                                                                                                                                                                                |
| Engine RHI             | `engine/rhi/`                                                                         | SDL GPU with `shaderc` SPIR-V (`engine_slang`), offscreen readback and swapchain output. The null backend serves headless tests.                                                                                                                                                                                                                                                                                                                            |
| Engine Client          | `engine/client/`                                                                      | `FrameGraph`, decoupled `60..240 Hz` interpolation, unified Hor+ `ViewportProjection`, lock-free SPSC 3D audio (`SoundWorld`, runtime SIMD + `SDL_AudioStream`), Flexbox UI + reactive TOML UI + `client::settings::SettingsRegistry`, `client::ui::PageRegistry`, `client::VisualFxSystem`/`WeatherParticlePool`, `client::updater`, and 13-language HarfBuzz/FreeType shaping                                                                             |
| Hosts                  | `hosts/client/`, `hosts/headless/`, `hosts/web/`                                      | Interactive `host_desktop` (`--dev-mode` inspector, console, hot-reload, audio), 100% SDL-free `host_headless` runner for CI/servers/Total Conversions, and WebAssembly host                                                                                                                                                                                                                                                                                |
| Public SDK             | [`sdk/abi/README.md`](sdk/abi/README.md)                                              | C11 ABI (`EngineServices` / `GameModuleApi`), C++23 `HostServices` view, `engine_editor_ffi` C11 ABI v1, `openbof_ffi` C11 ABI v2, `pack.toml` resolver, and optional game-agnostic `sdk/content/` contracts                                                                                                                                                                                                                                                |
| Games                  | `games/bof3/{assets,systems,story,render}/`, `games/bof3/importer/`, `games/sandbox/` | Unshackled C++23 BOF3 game module (`game.so`), optional retail disc importer (`bof3_importer.so`), and standalone sandbox (`games/sandbox/`)                                                                                                                                                                                                                                                                                                                |

## Documentation

Start with the [documentation index](docs/README.md) for engine contracts, the SDK and benchmark reports. The [modding guide](docs/MODDING.md) covers packs, scripts and extensions. Check [provenance](docs/PROVENANCE.md) for third-party dependencies. See the [changelog](CHANGELOG.md) and [agent guide](AGENTS.md).

## Contributing and branch workflow

- Work in your own topic branch and Git worktree; never edit a shared `main` checkout directly.
- Keep boundaries explicit, interfaces shallow, modules small and cohesive, and subsystems
  composable and replaceable at named seams. Model lifecycle with explicit state machines/data
  tables, validate extension points, use simple domain names without unnecessary
  `Bof3`/`BOF3_` prefixes, and test observable behavior deterministically.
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
