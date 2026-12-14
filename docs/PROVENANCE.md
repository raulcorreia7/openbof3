# OpenBOF3 Source Provenance

Initial unified `openbof3/` tree (`decision-006`) populated from read-only local repositories and verified pinned upstream dependencies:

| Destination | Source | Commit / Tag | Hash / License |
|---|---|---|---|
| `engine/foundation/`, `third_party/libzip/`, `docs/notices/libzip.txt` | `libs/` | `9d17397fc4` (`main`) | libzip `1.12.1` (BSD-3-Clause, `docs/notices/libzip.txt`) |
| `engine/core/` (`clock.hpp`, `clock.cpp`, `tests/clock.cpp`) | `engine/` | `74dd43d` (`main`) | Internal OpenBOF3 seed |
| `sdk/content/` | `content/` | `e93cecb` (`main`) | Internal OpenBOF3 seed (deprecated `bof3/` compat shims removed) |
| `third_party/entt/`, `docs/notices/entt.txt` | `https://codeload.github.com/skypjack/entt/tar.gz/85c6bba014049b5de8fad49d25424df2f1f6a8c1` | `v4.0.0` (`85c6bba014049b5de8fad49d25424df2f1f6a8c1`) | Archive SHA-256 `1160aaa50e9f28dc0e250079d6bc507e1566a9ee6db5f4f968a29d357ef17a00`, MIT (`docs/notices/entt.txt`) |
| `third_party/tomlplusplus/`, `docs/notices/tomlplusplus.txt` | `port/third_party/tomlplusplus/` | `f01322e6168e5f64474dd2168ba52837d28726b4` | Tree SHA-256 `2c704241b011512c9b07d824c738415696c74f65ffaf13376f72d4c8927c1130`, MIT (`docs/notices/tomlplusplus.txt`) |
| `third_party/luau/`, `docs/notices/luau.txt` | `port/third_party/luau/` | `0.750` | Archive SHA-256 `a9606cd79527923a1c9fb05678e81bee8fa4b3acc7e15085b965ebfbec2bf99c`, Tree SHA-256 `013d6e22745c9e2810b6bfa46dc3990d1ac732099442c13aade79638a92a18ac`, MIT (`docs/notices/luau.txt`) |
| `third_party/unordered_dense/`, `docs/notices/unordered_dense.txt` | `martinus/unordered_dense` | `v4.5.0` (`73f3cbb237e8`) | SHA-256 `b5f67c6895a58e059273cf24bae16cb07e6c72f0e3f88bbebecaddd987b102b3`, MIT |
| `third_party/nanobench/`, `docs/notices/nanobench.txt` | `martinus/nanobench` | `v4.3.11` (`a5a50c2b33ee`) | SHA-256 `7d20cc0daed3f56341ccd9b5c4b1b25b2f064d76638a5ba0304a5795a32cc1b6`, MIT |
| `third_party/stb/`, `docs/notices/stb.txt` | `port/third_party/stb` + `stb_image.h` | pinned | MIT / Unlicense |
| `third_party/qoi/`, `docs/notices/qoi.txt` | `phoboslab/qoi` | `ffb2d2cb74a1` | SHA-256 `7de6fca1a285b1c20d38f2723dec8b774eb9f144edb9710800a95feeea09375a`, MIT |
| `third_party/cgltf/`, `docs/notices/cgltf.txt` | `jkuhlmann/cgltf` | `v1.15` (`360db1a95480`) | SHA-256 `e378a21c084bf1f288bb799de827bb26906efb024255f1ecf1705ea13f11c6ec`, MIT |
| `third_party/pl_mpeg/`, `docs/notices/pl_mpeg.txt` | `phoboslab/pl_mpeg` | `c871f2be022e` | SHA-256 `3a8cb30c83c2a1147719c30fe0c8b93da2987aa43140077c575b39aaa75fc2c9`, MIT |
| `third_party/vma/`, `docs/notices/vma.txt` | `GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator` | `v3.2.1` (`c788c52156f3`) | SHA-256 `1869d860b9713dda74f9d226d85b3a16c1c360b5430e56b5a54131c4d9fdf168`, MIT |
| `third_party/rpmalloc/`, `docs/notices/rpmalloc.txt` | `mjansson/rpmalloc` | `1.4.5` (`e4393ff85585`) | SHA-256 `f9005d0e75ab052063ed8f574661557df56c161dba75277e700f1aee445a222a`, Unlicense / MIT |
| `third_party/mimalloc/`, `docs/notices/mimalloc.txt` | `microsoft/mimalloc` | `v2.1.7` (`8c532c32c3c9`) | Archive SHA-256 `5b419de5ed9273f63b8537d26ff9d49549808224036f483589ed8524a56461f7`, MIT |

---

# OpenBOF3 Complete File-by-File Legacy Audit (`engine/` & `reborn/`)

Normative audit per owner directive (*complete refactor and full rewrite*, `decision-006`).
Every tracked file in the retired `engine/` and `reborn/` repositories is audited below into **Reuse**, **Port** (onto EnTT `v4.0.0`, arenas, `JobSystem`, `AsyncVfs`, and `sdk/` with all console/fixed limits removed), or **Drop** (superseded or compat shim). Nothing useful is left behind; nothing is carried over without being fitted to the OpenBOF3 architecture.

> **Mirroring note**: This table is maintained here in `plans/openbof3/LEGACY_AUDIT.md` and mirrored into `openbof3/docs/PROVENANCE.md` after `BOF-237` lands so `openbof-worker` is not interrupted mid-card.

## Summary

| Legacy Member | Audited Commit | Total Files | Reuse | Port | Drop | Archive Readiness |
| --- | --- | ---: | ---: | ---: | ---: | --- |
| `engine/` | `74dd43d` | 145 | 3 | 68 | 74 | Propose archive after `BOF-238..240` ports land |
| `reborn/` | `edbb679` | 61 | 0 | 49 | 12 | Propose archive after `BOF-241` + `REWRITE.md` ports land |
| **Total (`engine/` + `reborn/`)** | — | **206** | **3** | **117** | **86** | **206/206 files accounted for (0 omitted)** |
| `libs/` (retained in root for Track A SBOM) | `9d17397` | — | Foundation + `libzip` reused in `engine/foundation/` | — | — | Kept read-only for Track A |
| `content/` | `e93cecb` | 112 | C++23 codecs reused in `sdk/content/` | Tests wired in `BOF-240` (`sdk_content_retail`) | Rust bindings & `bof3::` compat shims dropped | Propose archive after `BOF-240` |
| `studio/` | `f9e2f38` | 48 | — | Inspector panel specs ported to C++23 PIE editor (`BOF-250`) | Rust/egui codebase dropped (zero Rust in OpenBOF3) | Propose archive after `BOF-250` |

## 1. Legacy `engine/` (`74dd43d` — 145 / 145 files)

| File | Lines | Disposition | Target in `openbof3/` | Reason / Architectural Notes |
| --- | ---: | --- | --- | --- |
| `.github/workflows/ci.yml` | 52 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `.gitignore` | 4 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `CMakeLists.txt` | 49 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `CMakePresets.json` | 48 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `README.md` | 52 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `cmake/CheckIndependence.cmake` | 97 | **Port** | `cmake/CheckLayerHygiene.cmake` | Evolved into unified `CheckLayerHygiene.cmake` enforcing zero BOF3 tokens in `engine/` and `sdk/` (already integrated). |
| `docs/api.md` | 22 | **Drop** | `— (superseded by doc-001 + decision-005/006)` | Superseded by OpenBOF3 normative architecture and EnTT/SDK decisions. |
| `docs/architecture.md` | 72 | **Drop** | `— (superseded by doc-001 + decision-005/006)` | Superseded by OpenBOF3 normative architecture and EnTT/SDK decisions. |
| `docs/dependencies.md` | 7 | **Drop** | `— (superseded by doc-001 + decision-005/006)` | Superseded by OpenBOF3 normative architecture and EnTT/SDK decisions. |
| `docs/input.md` | 11 | **Drop** | `— (superseded by doc-001 + decision-005/006)` | Superseded by OpenBOF3 normative architecture and EnTT/SDK decisions. |
| `examples/sandbox/CMakeLists.txt` | 2 | **Port** | `games/sandbox/ (BOF-240)` | Port standalone non-BOF3 sandbox proof onto `sdk/` + `pack.toml` (`type = total_conversion`) + `openbof3_headless`. |
| `examples/sandbox/main.cpp` | 39 | **Port** | `games/sandbox/ (BOF-240)` | Port standalone non-BOF3 sandbox proof onto `sdk/` + `pack.toml` (`type = total_conversion`) + `openbof3_headless`. |
| `include/engine/assets/font.hpp` | 41 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `include/engine/assets/id.hpp` | 35 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `include/engine/assets/pack.hpp` | 12 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `include/engine/assets/sound.hpp` | 34 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `include/engine/assets/texture.hpp` | 37 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `include/engine/audio.hpp` | 18 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/audio/mixer.hpp` | 95 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `include/engine/audio/sequence.hpp` | 33 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `include/engine/audio_device.hpp` | 8 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/audio_headless.hpp` | 8 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/audio_sequence.hpp` | 11 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/canvas.hpp` | 11 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/collision.hpp` | 16 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/core/clock.hpp` | 23 | **Reuse** | `engine/core/{include/engine/core/clock.hpp,src/clock.cpp,tests/clock.cpp}` | Reused as `FixedStepClock` (already integrated in BOF-233). |
| `include/engine/fixed_step_clock.hpp` | 8 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/pack.hpp` | 8 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/physics/collision.hpp` | 59 | **Port** | `engine/sim/physics (BOF-239)` | Port collision test cases & walkability semantics onto deterministic 3D `PhysicsWorld` (capsule/heightfield/mesh) in `engine/sim`. |
| `include/engine/platform/canvas.hpp` | 39 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `include/engine/platform/headless/audio.hpp` | 29 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `include/engine/platform/headless/render.hpp` | 16 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `include/engine/platform/pixels.hpp` | 46 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `include/engine/platform/playback.hpp` | 26 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `include/engine/platform/sdl3/audio.hpp` | 45 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `include/engine/platform/sdl3/gpu.hpp` | 39 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `include/engine/platform/sdl3/render.hpp` | 35 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `include/engine/render.hpp` | 4 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/render/animation.hpp` | 19 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `include/engine/render/field.hpp` | 55 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `include/engine/render/gpu.hpp` | 41 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `include/engine/render/presenter.hpp` | 32 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `include/engine/render/raster.hpp` | 109 | **Drop** | `— (superseded by BOF-238 link-seam engine/rhi + FrameGraph)` | CPU software rasterizer (with 4096px/fixed-buffer limits) replaced by link-seam `engine/rhi` (`null`/Vulkan/DX12) and `FrameGraph`. |
| `include/engine/render/text.hpp` | 34 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `include/engine/render/viewport.hpp` | 24 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `include/engine/render_animation.hpp` | 4 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/render_headless.hpp` | 10 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/render_presenter.hpp` | 4 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/render_text.hpp` | 4 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/rhi/device.hpp` | 26 | **Port** | `engine/rhi/ (BOF-238)` | Port RHI abstraction onto non-virtual link-seam `engine/rhi` (`null`/Vulkan/DX12) with uncapped bindless resource pools. |
| `include/engine/scene.hpp` | 10 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `include/engine/scene/graph.hpp` | 52 | **Drop** | `— (superseded by BOF-235 EnTT SimWorld + Parent/Children)` | Old 4096-node fixed scene graph & non-ECS world replaced by uncapped EnTT `v4.0.0` `SimWorld`, `Parent`/`Children`, and `PhaseScheduler`. |
| `include/engine/ui/dialogue.hpp` | 45 | **Port** | `engine/client/ui (BOF-239)` | Port dialogue box & widget test invariants onto scriptable Flexbox UI + 13-language HarfBuzz/FreeType shaping + `sdk/ui.hpp`. |
| `include/engine/ui/widgets.hpp` | 46 | **Port** | `engine/client/ui (BOF-239)` | Port dialogue box & widget test invariants onto scriptable Flexbox UI + 13-language HarfBuzz/FreeType shaping + `sdk/ui.hpp`. |
| `include/engine/world.hpp` | 41 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `shaders/compile.cmake` | 51 | **Drop** | `— (superseded by BOF-238 engine/slang shaders)` | Old GLSL compute shaders & checked-in `.spv` blobs replaced by single-source Slang shaders + PSO disk cache. |
| `shaders/resolve.comp` | 59 | **Drop** | `— (superseded by BOF-238 engine/slang shaders)` | Old GLSL compute shaders & checked-in `.spv` blobs replaced by single-source Slang shaders + PSO disk cache. |
| `shaders/resolve.metal.spv` | 16 | **Drop** | `— (superseded by BOF-238 engine/slang shaders)` | Old GLSL compute shaders & checked-in `.spv` blobs replaced by single-source Slang shaders + PSO disk cache. |
| `shaders/resolve.spv` | 16 | **Drop** | `— (superseded by BOF-238 engine/slang shaders)` | Old GLSL compute shaders & checked-in `.spv` blobs replaced by single-source Slang shaders + PSO disk cache. |
| `shaders/scene.comp` | 109 | **Drop** | `— (superseded by BOF-238 engine/slang shaders)` | Old GLSL compute shaders & checked-in `.spv` blobs replaced by single-source Slang shaders + PSO disk cache. |
| `shaders/scene.spv` | 15 | **Drop** | `— (superseded by BOF-238 engine/slang shaders)` | Old GLSL compute shaders & checked-in `.spv` blobs replaced by single-source Slang shaders + PSO disk cache. |
| `src/assets/CMakeLists.txt` | 7 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/assets/font.cpp` | 83 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `src/assets/pack.cpp` | 244 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `src/assets/sound.cpp` | 70 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `src/assets/texture.cpp` | 85 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `src/assets/wire.hpp` | 89 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `src/audio/CMakeLists.txt` | 22 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/audio/mixer.cpp` | 156 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `src/audio/sequence.cpp` | 62 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `src/audio/stream.cpp` | 40 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `src/core/CMakeLists.txt` | 4 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/core/clock.cpp` | 42 | **Reuse** | `engine/core/{include/engine/core/clock.hpp,src/clock.cpp,tests/clock.cpp}` | Reused as `FixedStepClock` (already integrated in BOF-233). |
| `src/physics/collision.cpp` | 176 | **Port** | `engine/sim/physics (BOF-239)` | Port collision test cases & walkability semantics onto deterministic 3D `PhysicsWorld` (capsule/heightfield/mesh) in `engine/sim`. |
| `src/platform/CMakeLists.txt` | 9 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/platform/canvas_layout.cpp` | 25 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `src/platform/canvas_layout.hpp` | 37 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `src/platform/headless/audio.cpp` | 18 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `src/platform/headless/render.cpp` | 35 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `src/platform/sdl3/CMakeLists.txt` | 5 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/platform/sdl3/audio.cpp` | 89 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `src/platform/sdl3/canvas.cpp` | 719 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `src/platform/sdl3/gpu.cpp` | 222 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `src/platform/sdl3/render.cpp` | 164 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `src/render/CMakeLists.txt` | 39 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/render/animation.cpp` | 28 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `src/render/blend.hpp` | 7 | **Drop** | `— (superseded by BOF-238 link-seam engine/rhi + FrameGraph)` | CPU software rasterizer (with 4096px/fixed-buffer limits) replaced by link-seam `engine/rhi` (`null`/Vulkan/DX12) and `FrameGraph`. |
| `src/render/draw.cpp` | 58 | **Drop** | `— (superseded by BOF-238 link-seam engine/rhi + FrameGraph)` | CPU software rasterizer (with 4096px/fixed-buffer limits) replaced by link-seam `engine/rhi` (`null`/Vulkan/DX12) and `FrameGraph`. |
| `src/render/draw.hpp` | 41 | **Drop** | `— (superseded by BOF-238 link-seam engine/rhi + FrameGraph)` | CPU software rasterizer (with 4096px/fixed-buffer limits) replaced by link-seam `engine/rhi` (`null`/Vulkan/DX12) and `FrameGraph`. |
| `src/render/field.cpp` | 137 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `src/render/gpu/CMakeLists.txt` | 33 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/render/gpu/renderer.cpp` | 186 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `src/render/presenter.cpp` | 98 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `src/render/raster.cpp` | 131 | **Drop** | `— (superseded by BOF-238 link-seam engine/rhi + FrameGraph)` | CPU software rasterizer (with 4096px/fixed-buffer limits) replaced by link-seam `engine/rhi` (`null`/Vulkan/DX12) and `FrameGraph`. |
| `src/render/text.cpp` | 101 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `src/render/triangle.cpp` | 67 | **Drop** | `— (superseded by BOF-238 link-seam engine/rhi + FrameGraph)` | CPU software rasterizer (with 4096px/fixed-buffer limits) replaced by link-seam `engine/rhi` (`null`/Vulkan/DX12) and `FrameGraph`. |
| `src/render/viewport.cpp` | 65 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `src/rhi/device.cpp` | 26 | **Port** | `engine/rhi/ (BOF-238)` | Port RHI abstraction onto non-virtual link-seam `engine/rhi` (`null`/Vulkan/DX12) with uncapped bindless resource pools. |
| `src/runtime/CMakeLists.txt` | 7 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/scene/graph.cpp` | 229 | **Drop** | `— (superseded by BOF-235 EnTT SimWorld + Parent/Children)` | Old 4096-node fixed scene graph & non-ECS world replaced by uncapped EnTT `v4.0.0` `SimWorld`, `Parent`/`Children`, and `PhaseScheduler`. |
| `src/ui/CMakeLists.txt` | 10 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/ui/dialogue.cpp` | 94 | **Port** | `engine/client/ui (BOF-239)` | Port dialogue box & widget test invariants onto scriptable Flexbox UI + 13-language HarfBuzz/FreeType shaping + `sdk/ui.hpp`. |
| `src/ui/widgets.cpp` | 140 | **Port** | `engine/client/ui (BOF-239)` | Port dialogue box & widget test invariants onto scriptable Flexbox UI + 13-language HarfBuzz/FreeType shaping + `sdk/ui.hpp`. |
| `src/world/CMakeLists.txt` | 19 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `src/world/world.cpp` | 87 | **Drop** | `— (superseded by BOF-235 EnTT SimWorld + Parent/Children)` | Old 4096-node fixed scene graph & non-ECS world replaced by uncapped EnTT `v4.0.0` `SimWorld`, `Parent`/`Children`, and `PhaseScheduler`. |
| `tests/CMakeLists.txt` | 68 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `tests/assets/pack.cpp` | 180 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `tests/assets/resources.cpp` | 199 | **Drop** | `— (superseded by BOF-234 AsyncVfs + AssetStore + sdk_pack)` | Legacy synchronous POSIX pack (`8 MiB` / fixed-table caps) replaced by async Zstd `AsyncVfs`, `FormatAdapterRegistry`, uncapped `AssetStore`, and `pack.toml`. |
| `tests/audio/CMakeLists.txt` | 28 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `tests/audio/check.hpp` | 10 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `tests/audio/device.cpp` | 76 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `tests/audio/headless.cpp` | 28 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `tests/audio/layers.cpp` | 35 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `tests/audio/mixer.cpp` | 87 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `tests/audio/sequence.cpp` | 69 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `tests/audio/stream.cpp` | 89 | **Port** | `engine/client/audio (BOF-239)` | Port mixer/sequence/stream concepts & test invariants onto lock-free RT audio graph + `AudioSynthNodeV1` C hook, removing old 64-voice limit. |
| `tests/compat.cpp` | 21 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `tests/core/clock.cpp` | 74 | **Reuse** | `engine/core/{include/engine/core/clock.hpp,src/clock.cpp,tests/clock.cpp}` | Reused as `FixedStepClock` (already integrated in BOF-233). |
| `tests/language.cpp` | 11 | **Drop** | `— (deprecated umbrella/compat shims)` | Legacy forwarding shims replaced by clean `engine/*` and `sdk/include/openbof3/sdk/*` public headers. |
| `tests/physics/layers.cpp` | 6 | **Port** | `engine/sim/physics (BOF-239)` | Port collision test cases & walkability semantics onto deterministic 3D `PhysicsWorld` (capsule/heightfield/mesh) in `engine/sim`. |
| `tests/platform/sdl3/canvas_input.cpp` | 162 | **Port** | `engine/client/platform/ (BOF-238 / BOF-239)` | Port headless & SDL3 window/input/audio drivers onto `engine/client` with mandatory dummy audio/video CI isolation. |
| `tests/render/animation.cpp` | 38 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render/check.hpp` | 19 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render/draw.cpp` | 44 | **Drop** | `— (superseded by BOF-238 link-seam engine/rhi + FrameGraph)` | CPU software rasterizer (with 4096px/fixed-buffer limits) replaced by link-seam `engine/rhi` (`null`/Vulkan/DX12) and `FrameGraph`. |
| `tests/render/field.cpp` | 44 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render/headless.cpp` | 28 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render/layers.cpp` | 27 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render/presenter.cpp` | 46 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render/raster.cpp` | 42 | **Drop** | `— (superseded by BOF-238 link-seam engine/rhi + FrameGraph)` | CPU software rasterizer (with 4096px/fixed-buffer limits) replaced by link-seam `engine/rhi` (`null`/Vulkan/DX12) and `FrameGraph`. |
| `tests/render/text.cpp` | 30 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render/triangle.cpp` | 52 | **Drop** | `— (superseded by BOF-238 link-seam engine/rhi + FrameGraph)` | CPU software rasterizer (with 4096px/fixed-buffer limits) replaced by link-seam `engine/rhi` (`null`/Vulkan/DX12) and `FrameGraph`. |
| `tests/render/viewport.cpp` | 44 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render_gpu/CMakeLists.txt` | 15 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `tests/render_gpu/clear.cpp` | 28 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render_gpu/draw.cpp` | 56 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render_gpu/hdr.cpp` | 51 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/render_gpu/scale.cpp` | 43 | **Port** | `engine/client/ (BOF-238)` | Port viewport/field/animation/presenter/HDR concepts & test assertions onto `FrameGraph` + HD-2D + `PrevTransform`/`Teleported` 120+ fps interpolation, dropping all fixed caps. |
| `tests/scene/layers.cpp` | 6 | **Drop** | `— (superseded by BOF-235 EnTT SimWorld + Parent/Children)` | Old 4096-node fixed scene graph & non-ECS world replaced by uncapped EnTT `v4.0.0` `SimWorld`, `Parent`/`Children`, and `PhaseScheduler`. |
| `tests/ui/CMakeLists.txt` | 7 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `tests/ui/dialogue.cpp` | 77 | **Port** | `engine/client/ui (BOF-239)` | Port dialogue box & widget test invariants onto scriptable Flexbox UI + 13-language HarfBuzz/FreeType shaping + `sdk/ui.hpp`. |
| `tests/ui/widgets.cpp` | 61 | **Port** | `engine/client/ui (BOF-239)` | Port dialogue box & widget test invariants onto scriptable Flexbox UI + 13-language HarfBuzz/FreeType shaping + `sdk/ui.hpp`. |
| `tests/world/CMakeLists.txt` | 7 | **Drop** | `— (superseded by root CMakeLists.txt + CMakePresets.json + Makefile)` | Superseded by unified modern CMake (`FILE_SET HEADERS`, `openbof3::warnings`, v6 presets). |
| `tests/world/collision.cpp` | 89 | **Port** | `engine/sim/physics (BOF-239)` | Port collision test cases & walkability semantics onto deterministic 3D `PhysicsWorld` (capsule/heightfield/mesh) in `engine/sim`. |
| `tests/world/scene.cpp` | 54 | **Drop** | `— (superseded by BOF-235 EnTT SimWorld + Parent/Children)` | Old 4096-node fixed scene graph & non-ECS world replaced by uncapped EnTT `v4.0.0` `SimWorld`, `Parent`/`Children`, and `PhaseScheduler`. |
| `tests/world/world.cpp` | 60 | **Drop** | `— (superseded by BOF-235 EnTT SimWorld + Parent/Children)` | Old 4096-node fixed scene graph & non-ECS world replaced by uncapped EnTT `v4.0.0` `SimWorld`, `Parent`/`Children`, and `PhaseScheduler`. |

## 2. Legacy `reborn/` (`edbb679` — 61 / 61 files)

| File | Lines | Disposition | Target in `openbof3/` | Reason / Architectural Notes |
| --- | ---: | --- | --- | --- |
| `.gitignore` | 4 | **Drop** | `— (superseded by unified openbof3/ build)` | Standalone `reborn/` repo scaffolding retired per `decision-006`; unified into `openbof3/games/bof3/`. |
| `CMakeLists.txt` | 92 | **Drop** | `— (superseded by unified openbof3/ build)` | Standalone `reborn/` repo scaffolding retired per `decision-006`; unified into `openbof3/games/bof3/`. |
| `CMakePresets.json` | 51 | **Drop** | `— (superseded by unified openbof3/ build)` | Standalone `reborn/` repo scaffolding retired per `decision-006`; unified into `openbof3/games/bof3/`. |
| `README.md` | 46 | **Drop** | `— (superseded by unified openbof3/ build)` | Standalone `reborn/` repo scaffolding retired per `decision-006`; unified into `openbof3/games/bof3/`. |
| `app/crossing.hpp` | 18 | **Drop** | `— (superseded by engine/hosts/ + games/bof3/pack.toml)` | Hardcoded standalone prototype app replaced by data-driven `openbof3_headless` / desktop host loading `games/bof3/libbof3_game.so`. |
| `app/main.cpp` | 96 | **Drop** | `— (superseded by engine/hosts/ + games/bof3/pack.toml)` | Hardcoded standalone prototype app replaced by data-driven `openbof3_headless` / desktop host loading `games/bof3/libbof3_game.so`. |
| `app/meadow.cpp` | 142 | **Drop** | `— (superseded by engine/hosts/ + games/bof3/pack.toml)` | Hardcoded standalone prototype app replaced by data-driven `openbof3_headless` / desktop host loading `games/bof3/libbof3_game.so`. |
| `ci/check.sh` | 13 | **Drop** | `— (superseded by unified openbof3/ build)` | Standalone `reborn/` repo scaffolding retired per `decision-006`; unified into `openbof3/games/bof3/`. |
| `src/battle/battle.cpp` | 172 | **Port** | `games/bof3/src/battle/ + games/bof3/tests/ (BOF-241+)` | Port battle flow & unit test invariants onto EnTT components + `RulePipeline` (`DamageFormulaPipeline`, `TurnOrderPipeline`) with zero stat/party caps. |
| `src/battle/battle.hpp` | 98 | **Port** | `games/bof3/src/battle/ + games/bof3/tests/ (BOF-241+)` | Port battle flow & unit test invariants onto EnTT components + `RulePipeline` (`DamageFormulaPipeline`, `TurnOrderPipeline`) with zero stat/party caps. |
| `src/field/meadow.cpp` | 22 | **Port** | `games/bof3/src/field/ (BOF-241+)` | Port field movement & terrain traversal onto EnTT `Transform`/`PrevTransform` + deterministic `PhysicsWorld` + `games/bof3/legacy/` area streaming. |
| `src/field/meadow.hpp` | 17 | **Port** | `games/bof3/src/field/ (BOF-241+)` | Port field movement & terrain traversal onto EnTT `Transform`/`PrevTransform` + deterministic `PhysicsWorld` + `games/bof3/legacy/` area streaming. |
| `src/field/terrain.hpp` | 44 | **Port** | `games/bof3/src/field/ (BOF-241+)` | Port field movement & terrain traversal onto EnTT `Transform`/`PrevTransform` + deterministic `PhysicsWorld` + `games/bof3/legacy/` area streaming. |
| `src/game/crest.hpp` | 64 | **Drop** | `— (replaced by CheckLayerHygiene.cmake + sdk/ui.hpp)` | Prototype-specific crest/compat stubs replaced by unified `sdk/` and `CheckLayerHygiene.cmake`. |
| `src/game/game.cpp` | 375 | **Port** | `games/bof3/src/game.cpp (BOF-241+)` | Port game-state orchestration onto `GameApiV1` + EnTT `SimWorld` + `sdk/` pack loader, dropping `reborn::` naming and hardcoded prototype flows. |
| `src/game/game.hpp` | 31 | **Port** | `games/bof3/src/game.cpp (BOF-241+)` | Port game-state orchestration onto `GameApiV1` + EnTT `SimWorld` + `sdk/` pack loader, dropping `reborn::` naming and hardcoded prototype flows. |
| `src/game/save.cpp` | 167 | **Port** | `games/bof3/src/save/ (BOF-241+)` | Port semantic save validation & checkpoint recovery invariants onto `entt::snapshot` + `saves.mods[mod_id]` (zero fixed slot/size caps). |
| `src/game/save.hpp` | 50 | **Port** | `games/bof3/src/save/ (BOF-241+)` | Port semantic save validation & checkpoint recovery invariants onto `entt::snapshot` + `saves.mods[mod_id]` (zero fixed slot/size caps). |
| `src/inventory/inventory.cpp` | 81 | **Port** | `games/bof3/src/inventory/ (BOF-241+)` | Port inventory/shop/equipment logic & tests onto uncapped `uint64_t` prototype IDs + `int64_t` counts/zenny + `ShopStockPipeline`/`ShopPricePipeline`. |
| `src/inventory/inventory.hpp` | 91 | **Port** | `games/bof3/src/inventory/ (BOF-241+)` | Port inventory/shop/equipment logic & tests onto uncapped `uint64_t` prototype IDs + `int64_t` counts/zenny + `ShopStockPipeline`/`ShopPricePipeline`. |
| `src/localization/catalog.hpp` | 35 | **Port** | `sdk/include/openbof3/sdk/localization.hpp (BOF-239/241)` | Port string-catalog concept onto UTF-8 `AsyncVfs` pack tables + 13-language HarfBuzz/FreeType shaping. |
| `src/presentation/meadow.cpp` | 118 | **Port** | `games/bof3/src/presentation/ (BOF-238/241)` | Port presentation/settings state onto `engine/client` `FrameGraph` + data-driven config pack. |
| `src/presentation/meadow.hpp` | 29 | **Port** | `games/bof3/src/presentation/ (BOF-238/241)` | Port presentation/settings state onto `engine/client` `FrameGraph` + data-driven config pack. |
| `src/presentation/settings.cpp` | 20 | **Port** | `games/bof3/src/presentation/ (BOF-238/241)` | Port presentation/settings state onto `engine/client` `FrameGraph` + data-driven config pack. |
| `src/presentation/settings.hpp` | 25 | **Port** | `games/bof3/src/presentation/ (BOF-238/241)` | Port presentation/settings state onto `engine/client` `FrameGraph` + data-driven config pack. |
| `src/progression/progression.cpp` | 141 | **Port** | `games/bof3/src/progression/ (BOF-241+)` | Port XP/level/stat-growth invariants onto EnTT `ActorStats` (`int64_t`, uncapped Lv) + opt-in `vanilla_caps.luau`. |
| `src/progression/progression.hpp` | 74 | **Port** | `games/bof3/src/progression/ (BOF-241+)` | Port XP/level/stat-growth invariants onto EnTT `ActorStats` (`int64_t`, uncapped Lv) + opt-in `vanilla_caps.luau`. |
| `src/scenario/CMakeLists.txt` | 12 | **Drop** | `— (superseded by unified openbof3/ build)` | Standalone `reborn/` repo scaffolding retired per `decision-006`; unified into `openbof3/games/bof3/`. |
| `src/scenario/dialogue.cpp` | 47 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `src/scenario/dialogue.hpp` | 54 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `src/scenario/events.cpp` | 80 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `src/scenario/events.hpp` | 65 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `src/scenario/script.cpp` | 72 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `src/scenario/script.hpp` | 53 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `src/scenario/travel.cpp` | 80 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `src/scenario/travel.hpp` | 71 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `src/ui/duel.cpp` | 110 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `src/ui/duel.hpp` | 30 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `src/ui/menu.cpp` | 77 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `src/ui/menu.hpp` | 28 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `src/ui/panel.cpp` | 66 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `src/ui/panel.hpp` | 18 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `src/ui/play.cpp` | 168 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `src/ui/play.hpp` | 12 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `src/ui/scene.cpp` | 720 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `src/ui/scene.hpp` | 18 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `tests/battle.cpp` | 124 | **Port** | `games/bof3/src/battle/ + games/bof3/tests/ (BOF-241+)` | Port battle flow & unit test invariants onto EnTT components + `RulePipeline` (`DamageFormulaPipeline`, `TurnOrderPipeline`) with zero stat/party caps. |
| `tests/dialogue.cpp` | 50 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `tests/duel.cpp` | 34 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `tests/events.cpp` | 63 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `tests/field.cpp` | 41 | **Port** | `games/bof3/src/field/ (BOF-241+)` | Port field movement & terrain traversal onto EnTT `Transform`/`PrevTransform` + deterministic `PhysicsWorld` + `games/bof3/legacy/` area streaming. |
| `tests/game.cpp` | 240 | **Port** | `games/bof3/src/game.cpp (BOF-241+)` | Port game-state orchestration onto `GameApiV1` + EnTT `SimWorld` + `sdk/` pack loader, dropping `reborn::` naming and hardcoded prototype flows. |
| `tests/inventory.cpp` | 77 | **Port** | `games/bof3/src/inventory/ (BOF-241+)` | Port inventory/shop/equipment logic & tests onto uncapped `uint64_t` prototype IDs + `int64_t` counts/zenny + `ShopStockPipeline`/`ShopPricePipeline`. |
| `tests/layers.cpp` | 17 | **Drop** | `— (replaced by CheckLayerHygiene.cmake + sdk/ui.hpp)` | Prototype-specific crest/compat stubs replaced by unified `sdk/` and `CheckLayerHygiene.cmake`. |
| `tests/menu.cpp` | 47 | **Port** | `games/bof3/ui/ (RmlUi/Flexbox + Luau, BOF-239/241+)` | Port menu/panel/duel UI state machines & test cases onto scriptable Flexbox UI (`sdk/ui.hpp`) supporting 4:3..32:9. |
| `tests/progression.cpp` | 69 | **Port** | `games/bof3/src/progression/ (BOF-241+)` | Port XP/level/stat-growth invariants onto EnTT `ActorStats` (`int64_t`, uncapped Lv) + opt-in `vanilla_caps.luau`. |
| `tests/save.cpp` | 81 | **Port** | `games/bof3/src/save/ (BOF-241+)` | Port semantic save validation & checkpoint recovery invariants onto `entt::snapshot` + `saves.mods[mod_id]` (zero fixed slot/size caps). |
| `tests/script.cpp` | 69 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `tests/settings.cpp` | 46 | **Port** | `games/bof3/src/presentation/ (BOF-238/241)` | Port presentation/settings state onto `engine/client` `FrameGraph` + data-driven config pack. |
| `tests/travel.cpp` | 70 | **Port** | `games/bof3/src/scenario/ + Luau ScenarioIR (BOF-240/241+)` | Port dialogue, story choices, event flags, script steps & area transitions onto Luau Stage 1/2 + EnTT `EventQueue` + ScenarioIR. |
| `tests/ui_compat.cpp` | 9 | **Drop** | `— (replaced by CheckLayerHygiene.cmake + sdk/ui.hpp)` | Prototype-specific crest/compat stubs replaced by unified `sdk/` and `CheckLayerHygiene.cmake`. |
