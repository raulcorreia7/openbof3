# OpenBOF3

Modern C++23 game engine, public SDK, and ground-up Breath of Fire III reimplementation built on EnTT `v4.0.0`, Luau `0.750`, and SDL3.

## Quickstart

All builds and tests delegate through [`CMakePresets.json`](CMakePresets.json) and the top-level [`Makefile`](Makefile):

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

To run optional retail disc adapter parity tests against your own read-only disc image (zero retail assets are stored in this repository):

```sh
BOF3_DISC="/path/to/Breath of Fire III (USA).cue" make test PRESET=linux-debug
```

## Architecture

| Layer              | Directory                                                                  | Responsibility                                                                                                                                                                           |
| ------------------ | -------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Foundation         | `engine/foundation/`                                                       | Portable types, virtual VFS mounts, zip/PK4 reader, host filesystem                                                                                                                      |
| Engine Core        | `engine/core/`                                                             | 5-tier virtual arenas, TLSF pool, 4-tier UTF-8 strings, RNG hub, job system, async VFS, format adapters (PNG/QOI/KTX2/glTF/MPEG-1/TOML/JSON/CSV)                                         |
| Engine Sim         | `engine/sim/`                                                              | EnTT `v4.0.0` ECS world, `RelationStore`, `PhaseScheduler`, `RulePipeline`, `GameHost` (`< 1 ms` C++ hot reload), `LuauHost` (`< 1 ms` Luau hot reload), deterministic 3D `PhysicsWorld` |
| Engine RHI & Slang | `engine/rhi/`, `engine/slang/`                                             | Link-seam RHI (`null` / Vulkan / DX12) and shader/PSO cache                                                                                                                              |
| Engine Client      | `engine/client/`                                                           | `FrameGraph`, 120+ fps interpolation, lock-free SPSC 3D audio (`HWY_DYNAMIC_DISPATCH` SIMD + `SDL_AudioStream`), Flexbox UI + 13-language HarfBuzz/FreeType shaping                      |
| Headless Host      | `engine/hosts/headless/`                                                   | 100% SDL-free `openbof3_headless` runner for CI, servers, and Total Conversions                                                                                                          |
| Public SDK         | [`sdk/include/openbof3/sdk/README.md`](sdk/include/openbof3/sdk/README.md) | Stable C ABI (`EngineApi` / `GameApi` / `AudioSynthNode`), C++23 SDK headers, `pack.toml` resolver, and optional `sdk/content/` codecs                                                   |
| Games              | `games/sandbox/`, `games/bof3/`, `games/bof3/legacy/`                      | Standalone non-BOF3 Total Conversion proof (`games/sandbox/`), zero-legacy BOF3 game (`libbof3_game.so`), and optional retail disc adapter plugin (`libbof3_legacy.so`)                  |

## Documentation & Reports

- Modding, `.pk4` packages, Luau scripting, and DLCs: [`docs/MODDING.md`](docs/MODDING.md)
- Rewrite parity progress: [`docs/REWRITE.md`](docs/REWRITE.md)
- Third-party provenance & legacy audit: [`docs/PROVENANCE.md`](docs/PROVENANCE.md)
- Empirical benchmarks:
  - [`docs/benchmarks/allocators.md`](docs/benchmarks/allocators.md)
  - [`docs/benchmarks/hot_paths.md`](docs/benchmarks/hot_paths.md)
  - [`docs/benchmarks/simd.md`](docs/benchmarks/simd.md)
  - [`docs/benchmarks/audio_simd.md`](docs/benchmarks/audio_simd.md)
