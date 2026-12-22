# OpenBOF

**BOF3 projects:** [Workspace](https://github.com/raulcorreia7/bof3) · [Decompilation](https://github.com/raulcorreia7/bof3-decomp) · [Classic](https://github.com/raulcorreia7/bof3-classic) · [Enhanced](https://github.com/raulcorreia7/bof3-enhanced) · [Downloads](https://github.com/raulcorreia7/bof3-downloads)
[Tools](https://github.com/raulcorreia7/bof3-tools) · [Player](https://github.com/raulcorreia7/bof3-player) · [Studio](https://github.com/raulcorreia7/bof3-studio) · [Mod packs](https://github.com/raulcorreia7/bof3-modpacks) · [Mod releases](https://github.com/raulcorreia7/bof3-mods) · [OpenBOF](https://github.com/raulcorreia7/openbof3) · [Wiki](https://github.com/raulcorreia7/bof3-wiki) · [Status](https://github.com/raulcorreia7/bof3-status) · [Remaster toolkit](https://github.com/raulcorreia7/bof3/tree/main/remaster-assets)

A C++23 game engine, public SDK and in-progress Breath of Fire III port built on EnTT `v4.0.0`, Luau `0.750`, and SDL3.

## Start without a disc

Run `make sandbox` for the graphical example. Steer with the arrow keys or WASD, collect all six beacons and press Confirm to reset. Run `make sdk` for a relocatable Linux headless host and Game SDK in `build/sdk`. The [SDK guide](sdk/include/openbof/sdk/README.md) shows how to build a standalone C or C++ module, embed the engine or reuse gameplay rules. For the engine, SDK and example without the campaign or graphics dependencies, run `make test PRESET=linux-sdk`.

Run `make gameplay` for two independent C++23 libraries. Link [OpenBOF::Gameplay](sdk/include/openbof/sdk/README.md#standalone-gameplay-rules) for stats, combat and field rules. Link [OpenBOF::Video](sdk/include/openbof/sdk/README.md#drawing-without-a-host) to draw legacy primitives into RGBA memory. This target uses CMake, Ninja, a C++23 compiler and cppcheck. It installs the libraries, builds an external consumer, tests the drawing surface and runs both benchmarks.

The [portable plugin examples](sdk/include/openbof/sdk/README.md#input-drawing-and-state) run with the two installed C headers. The graphical package includes both compiled modules and their source. Try the paddle match with `bin/openbof --standalone --game ./lib/libexternal_game_cpp.so` from the extracted directory.

## Play on Linux

Pass a directory with one USA CUE alongside its BIN tracks, the CUE itself, Track 1 BIN, or an extracted disc root. The [campaign](docs/architecture/client.md) runs the supplied game code inside OpenBOF while individual systems move to C++23. No disc assets ship here.

```sh
export BOF3_DISC="$HOME/Downloads/Breath of Fire III (USA)"
make run
```

`make run` builds the campaign automatically. To choose a different disc for one launch, use `make run DISC="/path/to/game.cue"`. Press Enter to skip the opening. Use the arrow keys to move, Z to confirm and X to cancel. See the [control map](docs/architecture/client.md) for the other buttons.

Run the [mod menu example](docs/MODDING.md#try-a-live-mod) to try live controls. F10 opens the menu. F6 reloads settings and scripts together. A failed reload keeps the previous selection. Restart after changing [campaign archives](docs/architecture/modding-and-assets.md#replace-emi-data-in-a-campaign).

| Command           | Result                                                                                                              |
| ----------------- | ------------------------------------------------------------------------------------------------------------------- |
| `make build`      | Build `PRESET` (default `linux-debug`), or set `PRESET=linux-game` for `build/linux-game/`.                         |
| `make game`       | Build the campaign client with `game.so` and `game_session.so`.                                                     |
| `make test-game`  | Rebuild the campaign and check the opening, Dauna Mine, train and rasterizer with `DISC` or `BOF3_DISC`.            |
| `make run`        | Start the campaign. Add `ARGS="--profile /path/to/profile"` for separate saves.                                     |
| `make legacy`     | Build the comparison client with `game_legacy.so`.                                                                  |
| `make run-legacy` | Run the native importer, menus and Dauna Mine camera for regression testing. This path stops before field gameplay. |
| `make extract`    | Verify your image and extract it to `build/disc/usa`. Existing files are checked and preserved.                     |
| `make headless`   | Build `build/linux-debug/bin/openbof_headless` for standalone simulation and packs                                  |

Use P to pause, Period to step, Left Shift to fast-forward and F12 to save a screenshot. See [the campaign examples](docs/architecture/client.md#adjust-random-encounters) for opt-in rules and [Studio archives](docs/architecture/client.md#replace-textures) for replacement textures.

To speed up held menu buttons and pay victory rewards immediately, try the [Quick menus pack](docs/architecture/client.md#change-menu-and-reward-timing) with `make run ARGS="--mod games/bof3/packs/quick_menus"`. Omit the pack to keep the original timing. To [change menu text](docs/architecture/client.md#change-menu-labels), try `make run ARGS="--mod games/bof3/packs/menu_labels"` and look for **Exit** on the Config screen.

On Linux, use a separate `--profile` directory for each simultaneous campaign. The game and campaign libraries need a temporary directory that allows executable mappings. If your system restricts `/tmp`, set `TMPDIR` to a private directory on a filesystem that permits them.

To change one disc asset, try the [title palette mod](docs/architecture/client.md#recolour-the-title-palette). The example builds a local pack from your extracted game.

For a loose-file copy, run `make extract` once (CHD input requires `chdman` on `PATH`) and then `make run DISC=build/disc/usa` or `make run-legacy DISC=build/disc/usa`. `make distclean` removes the CMake preset directories and keeps `build/disc` and `build/port`. A PC conversion's `game/DAT` files lack the original boot program and disc layout. Select the directory containing the CUE instead. [Disc layouts and source selection](docs/architecture/client.md#disc-sources) explains the differences.

Each preset stores programs in `bin/`, libraries in `lib/`, test executables in `tests/` and screenshots in `captures/`. Run `make help` for the other targets. The [migration plan](docs/plans/full-transparent-port.md) records the verified campaign routes, open parity issues and removal criteria for the temporary runtime.

To try a [Studio field export](docs/architecture/modding-and-assets.md#import-studio-field-edits) with that extraction, run `make studio-pack STUDIO="/path/to/export.pk4"` and `make run DISC=build/disc/usa ARGS="--mod build/packs/studio"`.

### Package a local Linux build

Run `make bundle` with `patchelf` on PATH. The output in `build/openbof-linux` includes the client, matching campaign libraries, sandbox, SDK, two external examples, seven example mods, the catalog launcher, checksums and a list of system libraries. Pass a new `BUNDLE_DIR` to preserve an earlier build. Copy the entire directory to a compatible Linux system and follow `README.txt`. The transitional provider is for private use. Supply the original disc separately.

For a graphical bundle without campaign dependencies, run the following from the checkout root. The [package tool](tools/package_linux.py) builds the selected hosts and modules together, compiles both examples against the staged SDK and records system libraries and payload hashes. Keep each distribution in its own directory so the C++ engine libraries match their hosts.

```sh
cmake --preset linux-sandbox
python3 tools/package_linux.py build/linux-sandbox build/openbof-standalone --standalone
```

### Rebuild the original PlayStation images

Set `BOF3_DISC` to the USA CUE file. Run `make psx` to check 428 original images or `make psx-disc` to also write verified tracks in `build/psx-rebuilt/`. The [builder](tools/build_psx.py) extracts commit `32ed89c` into `build/psx` from `PSX_SOURCE` (default `../decomp`). It needs the local PSX toolchains, PsyQ files, maspsx and Python environment from a prepared checkout. The matched C build reproduces the original software. The modern engine, SDK plugins and display filters run on the host.

### Build requirements

On Arch, CachyOS, Debian 13, Fedora, or macOS, run these commands from this checkout. `make doctor` runs a fresh configuration in a temporary directory, reports optional WASM tooling (`emcc`/`emcmake`), and prints any missing packages. `make setup` asks the package manager to install missing build dependencies (or prints Windows `vcpkg`/MSYS2 guidance) and configures the selected preset. Use `make sync` to update submodules and verify vendored checksums. Use `make run-dev` to launch the standalone sandbox in `--dev-mode` without a disc.

```sh
make doctor
make setup
make build JOBS=4
```

For the headless SDK alone, use `make setup PRESET=linux-sdk` and `make build PRESET=linux-sdk`. For the standalone graphical example, select `PRESET=linux-sandbox`. Neither requires the campaign sources or a disc.

The [vendored source libraries](third_party/vendor.toml) are pinned in Git. CMake and pkg-config [discover installed libraries](cmake/SystemPackages.cmake) without fetching packages during a normal build. Run `make vendors` to check the pinned files and license notices offline. For optional upstream archive verification, see [source provenance](docs/PROVENANCE.md). To use an existing local prefix, set `CMAKE_PREFIX_PATH` and `PKG_CONFIG_PATH`, then run `make doctor` and `make build` directly.

Other Linux distributions need C++23, CMake 3.28 or newer, Ninja, Git, GNU binutils, Python 3.11 or newer with PyYAML, pkg-config, spdlog, GLM, zlib, Zstd, LZ4, simdjson, opus and dav1d. The graphical client adds miniaudio, SDL3 with GPU support, a Vulkan driver, shaderc, HarfBuzz and FreeType. Install Recast Navigation for mesh pathfinding and vorbisfile and opusfile for the corresponding miniaudio decoders. The [setup script](tools/setup.sh) includes these optional libraries where applicable.

The campaign needs `../enhanced` with its PsyZ submodule initialized and a local decomp repository containing the [pinned enhanced commit](games/bof3/compat/revision.txt). On first configuration CMake checks `.cache/port/decomp.git`, `build/port/decomp.git` and `../decomp` in that order. To use different locations, run the following once before `make run`.

```sh
make configure CMAKE_ARGS="-DBOF3_DECOMP_DIR=/path/to/decomp -DBOF3_ENHANCED_DIR=/path/to/enhanced"
```

If startup reports incompatible campaign modules, run `make game` from the checkout root and check that `LD_LIBRARY_PATH` does not point at an older campaign build. If disc verification fails, check that the source is the USA PlayStation release (SLUS-00422).

## Trace an original routine

See the [build graph](docs/architecture/subsystems.md#layer-dependency-graph) for the engine, SDK, hosts and loadable game modules. Run `make graph` to regenerate the diagrams from CMake.

The [Enhanced source map](docs/architecture/source-map.md) indexes C functions, IDs, data tables, callback slots and the tests for reviewed ports. The [Trance walkthrough](docs/architecture/source-map.md#trace-a-gene-discovery) follows one area script through the shared event table into the native client.

## Check the build

Run these commands from the checkout root.

```sh
# Include the codec corpus when you have extracted the USA disc.
BOF3_DISC_DIR="$PWD/build/disc/usa" make test PRESET=linux-debug

# Configure, build, and run all tests (headless audio/display isolated)
make test PRESET=linux-debug

# Format check (clang-format, dprint, ruff)
make format CHECK=1

# Full static analysis gate (layer hygiene, ast-grep, docs links, ruff, clang-tidy)
make lint PRESET=linux-debug

# Run ASan, leak detection, UBSan and the threaded test selection
make asan
make asan-game
make tsan

# Run generated operation sequences, or replay a single trial
make fuzz
make fuzz DOMAIN=world SEED=1081 TRIALS=1

# Measure optimized engine paths and optionally a local pack
make bench
make bench ARCHIVE=/path/to/example.pk4 READERS=4

# Verify every public FILE_SET HEADERS header compiles standalone
cmake --build --preset linux-debug --target all_verify_interface_header_sets
```

`make fuzz` runs 5,000 deterministic trials per available [domain](tests/properties) under the sanitizers. The full build checks virtual files, pack ordering, world snapshots, EMI edits, gameplay and display output. Each trial starts from its own domain and seed. Failures print a replay command. Ordinary CTest runs 50 trials per domain. These checks generate structured operations and compare results with a reference model or an invariant.

`make bench` uses an independent release build. The optional archive measurement includes decompression, CRC checks, reads and a sampled checksum. It reports the median of nine runs after warmup. The job pool limits parallel readers to the smaller of the file count and reported hardware concurrency. Compare checksums and timings on the same machine and pack.

Set `BOF3_DISC` for `make asan-game` and the GPU suite. The former instruments the separate campaign build, including the C code. The latter includes the input and screenshot test.

```sh
make test PRESET=linux-sdl-gpu JOBS=4
```

## Architecture

| Layer              | Directory                                                                | Responsibility                                                                                                                                                                                                                                                                                                                                                                                                          |
| ------------------ | ------------------------------------------------------------------------ | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Engine Base        | `engine/base/`                                                           | Unified targets (`engine_scalars`, `engine_paths`, `engine_primitives`, `engine_io`, `engine_archive`, `engine_platform`, `engine_base`): virtual VFS mounts, ZIP/PK4 reader, 5-tier arenas (`BasicArena<Storage>`, `SlotPool<T>`), `TLSFPool`, 4-tier UTF-8 strings, `SHA256Hasher` (Wuffs), `IAchievementsHost`, `SaveArchive`, jobs, RNG, format adapters (PNG/QOI/KTX2/glTF/WebM/TOML/JSON/CSV/Markdown via `md4c`) |
| Engine Sim         | `engine/sim/`                                                            | EnTT `v4.0.0` ECS world (`SimWorld`), `RelationStore`, `PhaseScheduler`, `RulePipeline`, `GameHost` for C++ module reload, `LuauHost` for scripts, `ReplaySession` (`"OBRP"` v1), deterministic 3D `PhysicsWorld`                                                                                                                                                                                                       |
| Engine RHI & Slang | `engine/rhi/`, `engine/slang/`                                           | SDL GPU with `shaderc` SPIR-V, offscreen readback and swapchain output. The null backend serves headless tests.                                                                                                                                                                                                                                                                                                         |
| Engine Client      | `engine/client/`                                                         | `FrameGraph`, decoupled `60..240 Hz` interpolation, unified Hor+ `ViewportProjection`, lock-free SPSC 3D audio (`SDL3/AVX2` runtime SIMD + `SDL_AudioStream`), Flexbox UI + `UITextureBank` + reactive TOML UI + 13-language HarfBuzz/FreeType shaping                                                                                                                                                                  |
| Interactive host   | `engine/hosts/client/`                                                   | `openbof_client` loads the game and optional adapter, presents frames, hosts `--dev-mode` (`DevInspector`, `DevConsole`, hot-reload), and plays audio                                                                                                                                                                                                                                                                   |
| Headless Host      | `engine/hosts/headless/`                                                 | 100% SDL-free `openbof_headless` runner for CI, servers, and Total Conversions                                                                                                                                                                                                                                                                                                                                          |
| Public SDK         | [`sdk/include/openbof/sdk/README.md`](sdk/include/openbof/sdk/README.md) | C11 ABI (`EngineServices` / `GameModuleApi`), C++23 `HostServices` view, `openbof_editor_host` C11 ABI v1, `openbof_ffi` C11 ABI v2, `pack.toml` resolver, and optional `sdk/content/` codecs                                                                                                                                                                                                                           |
| Games              | `games/sandbox/`, `games/bof3/`, `games/bof3/legacy/`                    | Standalone non-BOF3 Total Conversion proof (`games/sandbox/`), campaign (`game.so` and `game_session.so`), and native comparison module (`game_legacy.so`)                                                                                                                                                                                                                                                              |

## Documentation

Start with the [documentation index](docs/README.md) for engine contracts, the SDK and benchmark reports. The [modding guide](docs/MODDING.md) covers packs, scripts and extensions. Check [rewrite progress](docs/REWRITE.md) for tested behavior and [provenance](docs/PROVENANCE.md) for dependencies and the archived audit. See the [changelog](CHANGELOG.md) and [agent guide](AGENTS.md).

## Contributing and branch workflow

- Work in your own topic branch and Git worktree; never edit a shared `main` or `enhanced` checkout
  as a workspace. Coordinate active OpenBOF work with its owner (`t3tg`).
- Mods target Enhanced (and OpenBOF where applicable); base hook/mod work on the `enhanced`
  branch or an Enhanced worktree. Pack sources live in `bof3-modpacks`; releases live in
  `bof3-mods`.
- Retail game fixes go to `bof3-decomp` `main` as a pull request first; after matching lands,
  forward-merge into `bof3-decomp` `enhanced`, then propagate/sync into Enhanced, Classic, and
  OpenBOF. Never keep a retail-only fix downstream.
- Keep boundaries explicit, interfaces shallow, modules small and cohesive, and subsystems
  composable and replaceable at named seams. Model lifecycle with explicit state machines/data
  tables, validate extension points, use simple domain names without unnecessary
  `Bof3`/`BOF3_` prefixes, and test observable behavior deterministically.
- Prefer batched releases: accumulate user-visible changes and cut substantial releases when a
  meaningful batch is ready; avoid one-change minor or patch releases unless urgent (security, data
  loss, or a critical regression). Keep versions and changelogs coherent per repository.

## License

MITNC-1.0. See [LICENSE](LICENSE). Third-party dependencies keep their own licenses; see
[docs/PROVENANCE.md](docs/PROVENANCE.md) and [docs/notices/](docs/notices/).
