# OpenBOF

Modern C++23 game engine, public SDK, and ground-up Breath of Fire III reimplementation built on EnTT `v4.0.0`, Luau `0.750`, and SDL3.

For the original campaign and presentation use [disc playback](docs/architecture/compatibility.md). For the C++ port, mods and unlocked developer area use the [native client](docs/architecture/client.md). Both read your own disc.

## Play the Linux build

Use a C++23 toolchain, CMake 3.24 or newer, Ninja, pkg-config, PhysFS, spdlog, GLM, zlib, Zstd, LZ4, json-c, miniaudio, vorbisfile, opus, opusfile, dav1d, SDL3 with GPU support, a Vulkan driver, shaderc, HarfBuzz and FreeType (100% permissive stack; zero FFmpeg). 3D physics uses vendored Box3D (`ENABLE_BOX3D=ON`). Disc STR/MDEC video is decoded natively without external codec libraries. An optional CMake hook exists for Tracy (`ENABLE_TRACY`). The build uses the checked-in [vendor pins](third_party/vendor.toml).

```sh
make run DISC="/path/to/Breath of Fire III (USA).cue"
```

Pass your own local disc image (`.cue`, raw `.bin`/`.img`, or `.iso`), folder containing an image, or extracted PS1 disc folder (including its `BIN/` subfolder) via `DISC=...` (or `BOF3_DISC=...`). The playable executable is **`build/linux-sdl-gpu/bin/openbof`** (with shared modules in `build/linux-sdl-gpu/lib/`). Run it with `--help` for options. Test captures go to `build/linux-sdl-gpu/captures/`. The debug and sanitizer presets build the headless test targets.

Press Tab to skip the disc opening. Choose **New Game** for the opening in Dauna Mine. Choose **Developer Test Area** with a disc to unlock all seven characters, equipment, abilities, Masters and genes. Without a disc this area runs in a limited diagnostic mode. Move with WASD, turn with Q and E, interact with Enter and open the menu with Tab. B starts an encounter or opens enemy selection in the gym. F5 saves the field and F9 restores it.

The [client guide](docs/architecture/client.md) covers controls, tests and what runs today. The native playthrough reaches the Cedar Woods cabin from the opening through three battles and the train escape. Free exploration and chapter previews are also available. Full campaign progression and exact battle and minigame behavior remain incomplete. No retail assets ship here.

## Trace an original routine

The [Enhanced source map](docs/architecture/source-map.md) indexes C functions, IDs, data tables, callback slots and the tests for reviewed ports. The [Trance walkthrough](docs/architecture/source-map.md#trace-a-gene-discovery) follows one area script through the shared event table into the native client.

## Check the build

Run these commands from the checkout root.

```sh
# Configure, build, and run all tests (headless audio/display isolated)
make test PRESET=linux-debug

# Format check (clang-format, dprint, ruff)
make format CHECK=1

# Full static analysis gate (layer hygiene, ast-grep, docs links, ruff, clang-tidy)
make lint PRESET=linux-debug

# Run ASan + UBSan or TSan suites
make asan
make tsan

# Verify every public FILE_SET HEADERS header compiles standalone
cmake --build --preset linux-debug --target all_verify_interface_header_sets
```

With `BOF3_DISC` set, run the GPU suite to include the input and screenshot test.

```sh
make test PRESET=linux-sdl-gpu JOBS=4
```

## Architecture

| Layer              | Directory                                                                  | Responsibility                                                                                                                                                                   |
| ------------------ | -------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Foundation         | `engine/foundation/`                                                       | Portable types, virtual VFS mounts, zip/PK4 reader, host filesystem                                                                                                              |
| Engine Core        | `engine/core/`                                                             | 5-tier virtual arenas, TLSF pool, 4-tier UTF-8 strings, RNG hub, job system, async VFS, format adapters (PNG/QOI/KTX2/glTF/WebM (AV1+Opus)/TOML/JSON/CSV)                        |
| Engine Sim         | `engine/sim/`                                                              | EnTT `v4.0.0` ECS world, `RelationStore`, `PhaseScheduler`, `RulePipeline`, `GameHost` for C++ module reload, `LuauHost` for scripts, deterministic 3D `PhysicsWorld`            |
| Engine RHI & Slang | `engine/rhi/`, `engine/slang/`                                             | SDL GPU with shaderc SPIR-V, offscreen readback and swapchain output. The null backend serves headless tests.                                                                    |
| Engine Client      | `engine/client/`                                                           | `FrameGraph`, 120+ fps interpolation, lock-free SPSC 3D audio (`HWY_DYNAMIC_DISPATCH` SIMD + `SDL_AudioStream`), Flexbox UI + 13-language HarfBuzz/FreeType shaping              |
| Interactive host   | `engine/hosts/client/`                                                     | `openbof3_client` loads the game and optional adapter, presents frames and plays audio                                                                                           |
| Headless Host      | `engine/hosts/headless/`                                                   | 100% SDL-free `openbof3_headless` runner for CI, servers, and Total Conversions                                                                                                  |
| Public SDK         | [`sdk/include/openbof3/sdk/README.md`](sdk/include/openbof3/sdk/README.md) | Stable C ABI (`EngineApi` / `GameApi` / `AudioSynthNode`), C++23 SDK headers, `pack.toml` resolver, and optional `sdk/content/` codecs                                           |
| Games              | `games/sandbox/`, `games/bof3/`, `games/bof3/legacy/`                      | Standalone non-BOF3 Total Conversion proof (`games/sandbox/`), zero-legacy BOF3 game (`libbof3_game.so`), and optional retail disc adapter plugin (`game_legacy.{dll,so,dylib}`) |

## Documentation & Reports

- Modding, `.pk4` packages, Luau scripting, and DLCs: [`docs/MODDING.md`](docs/MODDING.md)
- Rewrite parity progress: [`docs/REWRITE.md`](docs/REWRITE.md)
- Third-party provenance & legacy audit: [`docs/PROVENANCE.md`](docs/PROVENANCE.md)
- Empirical benchmarks:
  - [`docs/benchmarks/allocators.md`](docs/benchmarks/allocators.md)
  - [`docs/benchmarks/hot_paths.md`](docs/benchmarks/hot_paths.md)
  - [`docs/benchmarks/simd.md`](docs/benchmarks/simd.md)
  - [`docs/benchmarks/audio_simd.md`](docs/benchmarks/audio_simd.md)
